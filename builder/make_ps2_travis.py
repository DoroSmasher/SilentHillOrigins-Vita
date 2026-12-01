"""Builder option: Travis from the PS2 version (model, textures, animations with fingers, face morphs) -> travis.bin.

    python builder/make_ps2_travis.py --psp-iso <PSP USA ULUS10285 .iso> --ps2-iso <PS2 Europe SLES-55147 .iso>
                                      --work <folder> --out <travis.bin> [--python <python with numpy, Pillow>]

The Vita reads ux0:data/sho_native/ps2/travis.bin; without it the game draws its own PSP Travis. Supported PS2 image:
the European release SLES-55147 only (the one the converter was made and checked with).

Steps: both images' SH.ARC (and IGC.ARC, read in place), the archive listings from their A2.0 headers, the two
CPlayerBehaviour.Travis packages, the PS2 package's 8-bit textures (GS PSMT8 unswizzled, CSM1 palette, PS2 alpha
0x80 = opaque), then the converter (builder/ps2_travis: convert, anims, igcblocks, igc_fingers, export).
Everything derived from the games stays under --work.
"""
from pathlib import Path
import argparse, json, os, shutil, struct, subprocess, sys, zlib

HERE = Path(__file__).resolve().parent
TOOLS = HERE / 'ps2_travis'
PYLIB = HERE.parent / 'pylib'   # the players' pack: numpy and Pillow (the embeddable Python ignores PYTHONPATH)
if PYLIB.is_dir(): sys.path.insert(0, str(PYLIB))
GUARDED = ('convert', 'anims', 'export')   # their work is in main(); igcblocks and igc_fingers run on import
sys.path.insert(0, str(TOOLS))
import isols   # noqa: E402  (ISO9660 listing: path, lba, size)


def fail(msg):
    print('ERROR: ' + msg, flush=True)
    raise SystemExit(1)


def iso_entry(iso, suffix):
    e = [x for x in isols.ls(str(iso)) if x[0].upper().endswith(suffix.upper())]
    return e[0] if e else None


def iso_read(iso, entry, dst=None):
    path, lba, size = entry
    with open(iso, 'rb') as f:
        f.seek(lba * 2048)
        if dst is None: return f.read(size)
        with open(dst, 'wb') as o:
            left = size
            while left:
                b = f.read(min(left, 8 << 20)); o.write(b); left -= len(b)


def arc_list(path):
    with open(path, 'rb') as f:
        magic, count, _, npos, nsize = struct.unpack('<4s4I', f.read(20))
        if magic != b'A2.0': fail('%s is not an A2.0 archive' % path)
        t = f.read(16 * count); f.seek(npos); names = f.read(nsize)
    out = []
    for k in range(count):
        no, off, st, raw = struct.unpack_from('<4I', t, 16 * k)
        out.append({'name': names[no:names.index(b'\0', no)].decode('latin1'), 'offset': off, 'stored': st, 'raw': raw})
    return out


def arc_get(path, listing, name):
    e = next((x for x in listing if x['name'] == name), None)
    if not e: fail('%s has no %s' % (path, name))
    with open(path, 'rb') as f:
        f.seek(e['offset']); d = f.read(e['stored'])
    if e['stored'] != e['raw']:
        try: d = zlib.decompress(d)
        except zlib.error: d = zlib.decompress(d, -15)
    return d


def swizzle(x, y, logw):
    X = lambda n: (x >> n) & 1
    Y = lambda n: (y >> n) & 1
    x ^= (Y(1) ^ Y(2)) << 2
    nx = (x & 7) | ((x >> 1) & ~7); ny = (y & 1) | ((y >> 1) & ~1)
    return (Y(1) | X(3) << 1) | nx << 2 | ny << (logw - 1 + 2)


def ps2_textures(b):
    """The package's PS2 native textures with 8-bit pixels: {name: (w, h, rgba bytes)}. Data layout per texture:
    80-byte GS transfer header, w*h pixel bytes (PSMT8, swizzled), 80-byte header, 256 x RGBA palette (CSM1)."""
    out, i = {}, 0
    while True:
        i = b.find(b'PS2\x00', i)
        if i < 0: return out
        if i >= 24 and struct.unpack_from('<I', b, i - 12)[0] == 1 and struct.unpack_from('<I', b, i - 24)[0] == 0x15:
            p = i + 8
            _, l, _ = struct.unpack_from('<3I', b, p); name = b[p + 12:p + 12 + l].split(b'\0')[0].decode('latin1'); p += 12 + l
            _, l, _ = struct.unpack_from('<3I', b, p); p += 12 + l          # mask
            p += 12                                                          # raster struct
            _, l2, _ = struct.unpack_from('<3I', b, p); p += 12              # raster header (0x40)
            w, h, depth = struct.unpack_from('<3I', b, p)
            _, ld, _ = struct.unpack_from('<3I', b, p + l2); at = p + l2 + 12
            if depth == 8 and ld == 80 + w * h + 80 + 1024:
                px = b[at + 80:at + 80 + w * h]
                pal = b[at + 80 + w * h + 80:at + 80 + w * h + 80 + 1024]
                P = [pal[(k & ~0x18 | (k & 8) << 1 | (k & 0x10) >> 1) * 4:][:4] for k in range(256)]   # CSM1
                logw = (w - 1).bit_length(); mask = (1 << (logw + 2)) - 1; lin = bytearray(w * h)
                for y in range(0, h, 4):
                    tmp = px[y << logw:(y << logw) + 4 * w]
                    for r in range(4):
                        for x in range(w): lin[((y + r) << logw) + x] = tmp[swizzle(x, y + r, logw) & mask]
                rgba = bytearray()
                for c in lin:
                    q = P[c]; rgba += bytes((q[0], q[1], q[2], min(255, q[3] * 2)))
                out[name] = (w, h, bytes(rgba))
        i += 4


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--psp-iso', required=True); ap.add_argument('--ps2-iso', required=True)
    ap.add_argument('--work', required=True); ap.add_argument('--out', required=True)
    ap.add_argument('--python', default=sys.executable)
    a = ap.parse_args()
    psp, ps2, W = Path(a.psp_iso).resolve(), Path(a.ps2_iso).resolve(), Path(a.work).resolve() / 'ps2'

    cnf = iso_entry(ps2, 'SYSTEM.CNF')
    if not cnf or b'SLES_551.47' not in iso_read(ps2, cnf):
        fail('the PS2 image must be the European Silent Hill Origins, SLES-55147 (SYSTEM.CNF names SLES_551.47).')
    if W.exists(): shutil.rmtree(W)
    (W / 'psp').mkdir(parents=True); (W / 'tex_CPlayerBehaviour.Travis').mkdir()
    for iso, suffix, dst in ((ps2, 'SH.ARC', W / 'SH.ARC'), (psp, '/PSP_GAME/USRDIR/SH.ARC', W / 'psp' / 'SH.ARC')):
        e = iso_entry(iso, suffix)
        if not e: fail('%s has no %s' % (iso.name, suffix))
        iso_read(iso, e, dst)
    for arc, lst, side in ((W / 'SH.ARC', W / 'ps2_list.json', 'ps2'), (W / 'psp' / 'SH.ARC', W / 'psp_list.json', 'psp')):
        L = arc_list(arc); lst.write_text(json.dumps(L), encoding='utf-8')
        (W / (side + '_CPlayerBehaviour.Travis.bin')).write_bytes(arc_get(arc, L, 'CPlayerBehaviour.Travis'))
    print('archives and Travis packages ready', flush=True)

    from PIL import Image
    tex = ps2_textures((W / 'ps2_CPlayerBehaviour.Travis.bin').read_bytes())
    for name, (w, h, rgba) in tex.items():
        Image.frombytes('RGBA', (w, h), rgba).save(W / 'tex_CPlayerBehaviour.Travis' / ('ps2_%s.png' % name))
    print('textures', len(tex), flush=True)

    shutil.copytree(TOOLS, W / 'tools', ignore=shutil.ignore_patterns('__pycache__'))
    env = dict(os.environ, SHO_PSP_ISO=str(psp), SHO_PS2_ISO=str(ps2), PYTHONDONTWRITEBYTECODE='1')
    for script in ('convert.py', 'anims.py', 'igcblocks.py', 'igc_fingers.py', 'export.py'):
        log = W / (script + '.log')
        with open(log, 'wb') as f:
            cmd = [a.python, script]
            if not (W / 'tools' / script).is_file():   # the players' pack: the tool compiled (Nuitka), no .py
                name = script[:-3]
                cmd = [a.python, '-c', 'import sys;sys.path[:0]=[%r,%r];sys.argv[0]=%r;import %s%s' % (
                    str(PYLIB), str(W / 'tools'), script, name, (';%s.main()' % name) if name in GUARDED else '')]
            r = subprocess.run(cmd, cwd=W / 'tools', env=env, stdout=f, stderr=subprocess.STDOUT)
        if r.returncode: fail('%s failed:\n%s' % (script, log.read_text(errors='replace')[-2500:]))
        print(script, 'done', flush=True)
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(W / 'tools' / 'travis.bin', a.out)
    print('travis.bin', Path(a.out).stat().st_size, 'bytes', flush=True)


if __name__ == '__main__':
    main()
