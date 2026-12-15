"""Builder prototype (2026-11-24): the player's image -> a ready Vita package, in one command, nothing else needed.

    python builder/sho_builder.py --iso <Silent Hill Origins.iso> --work <empty folder> --zig <zig.exe> [--sdk <vitasdk>]

Steps (each prints one line; a failure stops with a plain message):
 1. the image: a PSP UMD image with PARAM.SFO DISC_ID ULUS10285 (USA)
 2. the game's code as C from the image's BOOT.BIN (make_game_code.py), boot.elf
 3. the movie table from the image's PMF movies (make_movie_table.py)
 4. the debug menu's zone tables from the image's SH.ARC (extract_debug_zones.py)
 5. the build (vita_game/build.py) in builder mode: no dev gates, no p278 base, inputs from steps 2-4
 6. FOR_VITA: SilentHillOrigins.vpk (eboot.bin, boot.elf, shaders, LiveArea) + ux0/data/sho_native/game.iso
Option --ps2-iso <PS2 Europe SLES-55147 or USA SLUS-21731 image>: models from the PS2 version (Travis and his costumes, Travis with
Alessa, the nurses, Momma, the straight jackets, Flauros, Ariel, the guns and some hand weapons: meshes, textures,
Travis's fingers and face) as ux0/data/sho_native/ps2/ps2pack.bin (make_ps2_pack.py, standard library only).
Without it: the PSP models. Option --ps2 <groups> (default travis,monsters,cutscene): which PS2 models, travis = PS2
Travis and weapons, monsters = the PS2 monsters, cutscene = the PS2 cutscene characters (Lisa, Dahlia, Alessa,
Kaufman, Dr Grady, young Travis: with their fingers and faces); the others stay the PSP models.
Option --art <livearea_art.zip> (default: livearea_art.zip next to this repository's README, if it is there): the
LiveArea pictures (pic0.png, livearea/contents/bg0.png, livearea/contents/startup.png). The archive is kept apart
from the sources; without it the package gets our placeholder pictures.
Two versions: by default the release candidate (SHO_RELEASE: debug menu = teleport, cheats, items and weapons;
boot.log = the start line and errors only); --internal = our internal build (every log line, the full debug menu).
Nothing of the game is stored with the builder: everything game-derived is made here, under <work>.
"""
from pathlib import Path
import argparse, hashlib, json, os, shutil, struct, subprocess, sys, time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / 'research'))
from inspect_origins_assets import iso_files

# the clean ULUS10285 disc: its program (/PSP_GAME/SYSDIR/BOOT.BIN), that program's code alone (code_id) and its archive
BOOT_BIN_SHA256 = '0803dbfc05cdf9e46530e1dcc42d2e2430eee5ffa2f23ffe02abc1c8f5fe7006'
BOOT_CODE_ID = '8b32e021737498cc6ae06292708028387e6b74e4ba862e49b9cecbf9b6b825eb'
SH_ARC_SHA256 = 'f90fa05c6974a3a46f741f3478a49b239dd61bb8389fcf7bdd0d33f880d1ebdb'
ELF_MAGIC = b'\x7fELF'
PROGRAM_DATA = ('.rodata', '.data', '.linkonce.d')   # texts, tables, pointers to them: a translation may change these
ENV = HERE / 'release_env.json'   # the build switches of the release (taken from the device-checked profile)


def fail(msg):
    print('\nERROR: ' + msg, flush=True)
    raise SystemExit(1)


def step(n, text):
    print('[%d/6] %s' % (n, text), flush=True)


def sfo_disc_id(data):
    magic, version, keys, values, count = struct.unpack_from('<4sIIII', data, 0)
    if magic != b'\0PSF': return None
    for i in range(count):
        ko, fmt, length, maxlen, vo = struct.unpack_from('<HHIII', data, 20 + i * 16)
        key = data[keys + ko:data.index(b'\0', keys + ko)].decode('ascii', 'replace')
        if key == 'DISC_ID': return data[values + vo:values + vo + length].rstrip(b'\0').decode('ascii', 'replace')
    return None


def read_file(iso, path):
    with open(iso, 'rb') as f:
        e = next((x for x in iso_files(f) if x['path'].upper() == path), None)
        if not e: return None
        f.seek(e['offset']); return f.read(e['size'])


def code_id(elf):
    """A hash of everything in the program but the contents of its data sections: the same number = the same code at the
    same addresses, whatever texts it holds. None = not a program with section headers."""
    try:
        shoff, = struct.unpack_from('<I', elf, 32)
        phoff, = struct.unpack_from('<I', elf, 28)
        phsize, phnum, shsize, shnum, names = struct.unpack_from('<5H', elf, 42)
        sections = [struct.unpack_from('<10I', elf, shoff + i * shsize) for i in range(shnum)]
        h = hashlib.sha256(elf[24:28] + elf[phoff:phoff + phsize * phnum])
        for name, kind, flags, addr, offset, size, *_ in sections:
            at = sections[names][4] + name
            label = elf[at:elf.index(b'\0', at)].decode('latin1')
            h.update(('%s %x %x %x %x %x\n' % (label, kind, flags, addr, offset, size)).encode())
            if label not in PROGRAM_DATA and kind != 8: h.update(elf[offset:offset + size])   # 8: no bytes in the file
        return h.hexdigest()
    except (struct.error, IndexError, ValueError):
        return None


def game_program(iso):
    """(the program, what differs from the clean USA disc): None = nothing, 'data' = only texts and tables, 'code' = the
    code too. The program is None when the image holds no readable one. A disc carries it twice: EBOOT.BIN is what the PSP
    runs, encrypted on the clean disc, with BOOT.BIN the same program in the open; an image with a decrypted EBOOT.BIN has
    its changes there."""
    for name in ('EBOOT.BIN', 'BOOT.BIN'):
        program = read_file(iso, '/PSP_GAME/SYSDIR/' + name)
        if program and program[:4] == ELF_MAGIC: break
    else: return None, None
    if hashlib.sha256(program).hexdigest() == BOOT_BIN_SHA256: return program, None
    return program, 'data' if code_id(program) == BOOT_CODE_ID else 'code'


def extract_file(iso, path, dst):
    with open(iso, 'rb') as f:
        e = next((x for x in iso_files(f) if x['path'].upper() == path), None)
        if not e: return False
        f.seek(e['offset']); left = e['size']
        with open(dst, 'wb') as o:
            while left:
                b = f.read(min(left, 8 << 20)); o.write(b); left -= len(b)
    return True


def script(path):
    """A builder step as its own process: the .py in our tree, or, in the players' pack (no .py, only the module
    compiled by Nuitka), the same module imported and its main() called (build.py: SHO_BUILD_MAIN)."""
    path = Path(path)
    if path.is_file(): return [sys.executable, str(path)]
    name = path.stem
    code = 'import sys;sys.path.insert(0,%r);sys.argv[0]=%r;import %s' % (str(path.parent), str(path), name)
    return [sys.executable, '-X', 'faulthandler', '-c', code + ('' if name == 'build' else ';%s.main()' % name)]


def run(cmd, log, env=None, cwd=None):
    with open(log, 'wb') as f:
        r = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env, cwd=cwd)
    if r.returncode:
        tail = Path(log).read_text(errors='replace')[-3000:]
        fail('a step failed (exit code 0x%08X, log: %s)\n%s' % (r.returncode & 0xFFFFFFFF, log, tail))


def check_folder(path):
    # the Vita compiler takes paths in the Windows code page only (2026-11-25: folders with other letters failed with
    # "can't create ...o"): said before the build, not in the middle of it
    if sys.platform != 'win32': return
    try: str(path).encode('mbcs', 'strict')
    except UnicodeEncodeError:
        fail('the folder name has letters the Vita compiler cannot use on this Windows:\n  %s\n'
             'Use a folder with English letters only, for example C:\\SHO.' % path)


def unpack_data():
    """The players' pack keeps our headers inside builder/sho_data (compile_pack.py): written into the pack for the
    build and removed when the builder ends (also after an error). In our tree there is no sho_data: nothing to do."""
    try: import sho_data
    except ImportError: return
    import atexit, zlib
    blob, at, written = zlib.decompress(sho_data.DATA), 0, []
    while at < len(blob):
        end = blob.index(b'\0', at); name = blob[at:end].decode(); n = int.from_bytes(blob[end + 1:end + 5], 'little')
        path = ROOT / name; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(blob[end + 5:end + 5 + n])
        written.append(path); at = end + 5 + n
    atexit.register(lambda: [p.unlink() for p in written if p.exists()])


ART_FILES = ('pic0.png', 'livearea/contents/bg0.png', 'livearea/contents/startup.png')


def unpack_art(zpath, dst):
    """The LiveArea pictures from the separate archive: only the three known names, PNG only."""
    import zipfile
    if dst.exists(): shutil.rmtree(dst)
    got = []
    try:
        with zipfile.ZipFile(zpath) as z:
            for name in ART_FILES:
                if name not in z.namelist(): continue
                data = z.read(name)
                if data[:8] != b'\x89PNG\r\n\x1a\n': fail('%s in %s is not a PNG picture' % (name, zpath.name))
                (dst / name).parent.mkdir(parents=True, exist_ok=True); (dst / name).write_bytes(data); got.append(name)
    except zipfile.BadZipFile:
        fail('%s is not a zip archive' % zpath)
    if not got: fail('%s holds none of: %s' % (zpath.name, ', '.join(ART_FILES)))
    print('      LiveArea: %d pictures from %s' % (len(got), zpath.name), flush=True)
    return dst


def main():
    ap = argparse.ArgumentParser(description='Silent Hill Origins for PS Vita: build the game from your own image.')
    ap.add_argument('--iso', required=True); ap.add_argument('--work', required=True)
    ap.add_argument('--zig', help='zig.exe (builds the recompiler from our sources; not with --pack)')
    ap.add_argument('--pack', help='the builder pack (pack_builder.py): prebuilt recompiler and objects, no sources')
    ap.add_argument('--audit', help='ours: write every file of the tree the build reads to this file (SHO_AUDIT_ROOT_READS)')
    ap.add_argument('--sdk', default=os.environ.get('VITASDK', str(ROOT / 'tools/vita-native/vitasdk')))
    ap.add_argument('--label', default='vrw283')
    ap.add_argument('--allow-modified', action='store_true', help='build from a USA image whose game code was changed'
                    ' (some translations and patches): the result may not work')
    ap.add_argument('--internal', action='store_true', help='our internal build: every log line, the full debug menu')
    ap.add_argument('--ps2-iso', help='optional: the PS2 version (Europe SLES-55147 or USA SLUS-21731): models from the PS2 version')
    ap.add_argument('--ps2-python', default=sys.executable, help='the Python for --ps2-iso (no extra modules needed)')
    ap.add_argument('--ps2', default='travis,monsters,cutscene', help='with --ps2-iso: travis (PS2 Travis and weapons),'
                    ' monsters (PS2 monsters), cutscene (PS2 cutscene characters), or several: travis,monsters,cutscene')
    ap.add_argument('--art', help='the LiveArea pictures archive (default: livearea_art.zip in the repository folder)')
    a = ap.parse_args()
    ps2_groups = [g for g in a.ps2.split(',') if g]
    if not ps2_groups or any(g not in ('travis', 'monsters', 'cutscene') for g in ps2_groups):
        ap.error('--ps2: one or more of travis, monsters, cutscene (comma separated)')
    if not a.pack and (ROOT / 'build_record.json').is_file(): a.pack = str(ROOT)   # the players' package is a pack itself
    if not a.pack and not a.zig: ap.error('--zig is needed without a pack')
    iso, work = Path(a.iso).resolve(), Path(a.work).resolve()
    check_folder(ROOT); check_folder(work)
    unpack_data()
    t0 = time.time()
    work.mkdir(parents=True, exist_ok=True)
    tmp = work / 'tmp'; tmp.mkdir(exist_ok=True)   # the compiler's temporary files: not in the user's profile folder
    os.environ['TMP'] = os.environ['TEMP'] = str(tmp)
    logs = work / 'logs'; logs.mkdir(exist_ok=True)

    step(1, 'checking the image')
    if not iso.is_file(): fail('the image file does not exist: %s' % iso)
    try:
        sfo = read_file(iso, '/PSP_GAME/PARAM.SFO')
    except Exception:
        sfo = None
    if not sfo: fail('this is not a PSP game image (no /PSP_GAME/PARAM.SFO). Use an .iso of the UMD (not .cso).')
    disc = sfo_disc_id(sfo)
    if disc != 'ULUS10285': fail('this image is %s; only the USA version ULUS10285 is supported.' % disc)
    # our code replaces functions of the USA program by address: a changed text is fine, changed code may not fit
    program, changed = game_program(iso)
    if not program: fail('this image has no readable game program (BOOT.BIN is missing and EBOOT.BIN is encrypted).')
    if changed == 'code' and not a.allow_modified:
        fail("the code of this image's game program is not the original one (a translation or a patch). It may not build or\n"
             'may not work. To try anyway, add --allow-modified.')
    print('      ULUS10285, %.1f MB' % (iso.stat().st_size / 1e6), flush=True)
    if changed == 'data': print('      a modified image: other texts or tables in the game program, the same code', flush=True)
    if changed == 'code': print('      WARNING: a modified image, the game code is changed: it may not work', flush=True)

    step(2, "making the game's code from the image (several minutes)")
    game = work / 'game'
    run([*script(HERE / 'make_game_code.py'), '--iso', str(iso), '--out', str(game),
         *(['--tools', str(Path(a.pack).resolve() / 'tools')] if a.pack else ['--cc', a.zig])],
        logs / 'game-code.log')

    step(3, 'reading the movies')
    table = work / 'movie_table.h'
    run([*script(HERE / 'make_movie_table.py'), '--iso', str(iso), '--out', str(table)], logs / 'movies.log')

    step(4, "reading the debug menu's zones")
    arc = work / 'SH.ARC'
    if not extract_file(iso, '/PSP_GAME/USRDIR/SH.ARC', arc): fail('the image has no SH.ARC')
    zones = work / 'zones'   # the tables stay in the work folder, never in our source tree
    run([*script(ROOT / 'extract_debug_zones.py'), str(arc), '--out', str(zones)], logs / 'zones.log')
    with open(arc, 'rb') as f: files_changed = hashlib.file_digest(f, 'sha256').hexdigest() != SH_ARC_SHA256
    arc.unlink()

    step(5, 'building (the longest step: 10-40 minutes)')
    env = {k: v for k, v in os.environ.items() if not k.startswith('SHO_')}
    env.update(json.loads(ENV.read_text(encoding='utf-8')))
    out = work / 'out'
    if not a.internal: env['SHO_RELEASE'] = '1'   # release candidate: debug menu = teleport, cheats, items; boot.log = start line + errors
    env.update({'SHO_BUILDER': '1', 'SHO_BUILD_LABEL': a.label, 'SHO_BUILD_OUT': str(out),
                'SHO_GAME_CODE': str(game), 'SHO_GAME_ISO': str(iso), 'SHO_BOOT_ELF': str(game / 'inputs/BOOT.fixed.elf'),
                'SHO_MOVIE_TABLE': str(table), 'SHO_VITASDK': str(Path(a.sdk).resolve()), 'SHO_DEBUG_ZONES': str(zones),
                'SHO_JOBS': str(max(1, min(16, (os.cpu_count() or 4) - 1)))})
    differs = (['files'] if files_changed else []) + (['program ' + changed] if changed else [])
    if differs: env['SHO_IMAGE_CHANGED'] = ', '.join(differs)   # named in boot.log, for bug reports
    if a.pack: env['SHO_PLAYER_PACK'] = str(Path(a.pack).resolve())   # build.py: the game's code only, our objects prebuilt
    if a.audit: env['SHO_AUDIT_ROOT_READS'] = str(Path(a.audit).resolve())
    art = Path(a.art).resolve() if a.art else ROOT / 'livearea_art.zip'
    if art.is_file(): env['SHO_LIVEAREA_ART'] = str(unpack_art(art, work / 'livearea_art'))
    elif a.art: fail('the LiveArea pictures archive does not exist: %s' % art)
    else: print('      LiveArea: placeholder pictures (no livearea_art.zip)', flush=True)
    out.mkdir(exist_ok=True)
    env['SHO_BUILD_MAIN'] = '1'   # the compiled build module runs its build when imported
    run(script(ROOT / 'vita_game/build.py'), logs / 'build.log', env=env, cwd=str(ROOT))

    step(6, 'putting the files for the Vita together')
    vpk = out / 'SHO_Native_Game.vpk'
    if not vpk.is_file(): fail('the build finished without a package')
    ready = work / 'FOR_VITA'
    if ready.exists(): shutil.rmtree(ready)
    data = ready / 'ux0' / 'data' / 'sho_native'
    data.mkdir(parents=True)
    shutil.copyfile(vpk, ready / 'SilentHillOrigins.vpk')
    try: os.link(iso, data / 'game.iso')          # same drive: no copy
    except OSError: shutil.copyfile(iso, data / 'game.iso')
    (ready / 'HOW_TO_INSTALL.txt').write_text(
        'Before you start: the Vita needs the file ur0:data/libshacccg.suprx (the console'"'"'s shader compiler). The game does not\n'
        'start without it. If you do not have it, run the homebrew ShaRKBR33D on the Vita once: it puts the file there.\n\n'
        '1. Copy SilentHillOrigins.vpk to the Vita and install it with VitaShell.\n'
        '2. Copy the folder ux0/data/sho_native (it holds game.iso, your own game image) to ux0:data/ on the Vita,\n'
        '   so that the file is ux0:data/sho_native/game.iso. This is a plain copy, nothing to install.\n'
        '3. Start the game from its LiveArea bubble.\n'
        'An update later is only a new SilentHillOrigins.vpk; game.iso stays where it is.\n'
        '\nImages: the PSP game, USA, ULUS10285, as .iso (not .cso). Optional, for models from the PS2 version:\n'
        'the PS2 game, Europe (SLES-55147) or USA (SLUS-21731), as .iso. No other version works.\n'
        '\nA bug or a crash? Send these files from the Vita:\n'
        '  ux0:data/sho_native/boot.log, boot.1.log, boot.2.log (this run and the two before it)\n'
        '  and, after a crash, the newest .psp2dmp file in ux0:data/ (the console writes it itself).\n'
        'The logs hold the game version, the firmware, the places you went, the frame rate once a minute and\n'
        'the errors; nothing about you (no account, no network address, no name).\n', encoding='utf-8')
    if a.ps2_iso:   # optional: models from the PS2 version (Europe or USA)
        print('      models from the PS2 version: %s (a minute)' % ' + '.join(
            {'travis': 'Travis and weapons', 'monsters': 'monsters', 'cutscene': 'cutscene characters'}[g] for g in ps2_groups), flush=True)
        run([a.ps2_python] + script(HERE / 'make_ps2_pack.py')[1:] + ['--psp-iso', str(iso), '--ps2-iso', a.ps2_iso,
             '--work', str(work / 'ps2'), '--out', str(data / 'ps2' / 'ps2pack.bin'), '--groups', ','.join(ps2_groups)],
            logs / 'ps2-pack.log')
    print('\nDONE in %d min: %s\n  SilentHillOrigins.vpk %.1f MB, ux0/data/sho_native/game.iso, HOW_TO_INSTALL.txt'
          % ((time.time() - t0) / 60, ready, (ready / 'SilentHillOrigins.vpk').stat().st_size / 1e6), flush=True)


if __name__ == '__main__':
    main()
