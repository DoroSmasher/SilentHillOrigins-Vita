"""The two disc images, read in place (nothing of the game is written out): ISO9660 listing, A2.0 archives (SH.ARC,
IGC.ARC) and their entries (zlib). After builder/make_ps2_travis.py (iso_entry, arc_list, arc_get) and
builder/ps2_travis/igcarc.py, without copying the archives to disk."""
import struct, zlib


def iso_ls(path):
    """[(path, lba, size)] of every file of the image"""
    f = open(path, 'rb')
    def sector(n, k=1): f.seek(n * 2048); return f.read(2048 * k)
    pvd = sector(16)
    if pvd[1:6] != b'CD001': raise ValueError('%s is not an ISO 9660 image' % path)
    root = pvd[156:156 + 34]; out = []
    def walk(rec, pre):
        lba, size = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
        d = sector(lba, (size + 2047) // 2048); o = 0
        while o < size:
            l = d[o]
            if l == 0: o = (o // 2048 + 1) * 2048; continue
            r = d[o:o + l]; nl = r[32]; name = r[33:33 + nl].decode('latin1').split(';')[0]
            fl = r[25]; elba, esz = struct.unpack_from('<I', r, 2)[0], struct.unpack_from('<I', r, 10)[0]
            if name not in ('\x00', '\x01'):
                if fl & 2: walk(r, pre + name + '/')
                else: out.append((pre + name, elba, esz))
            o += l
    walk(root, '/')
    f.close()
    return out


class Archive:
    """an A2.0 archive inside an image: .names, .get(name) -> bytes"""
    def __init__(s, iso, suffix):
        e = [x for x in iso_ls(iso) if x[0].upper().endswith(suffix.upper())]
        if not e: raise ValueError('%s has no %s' % (iso, suffix))
        s.f = open(iso, 'rb'); s.base = e[0][1] * 2048
        s.f.seek(s.base); magic, count, _, npos, nsize = struct.unpack('<4s4I', s.f.read(20))
        if magic != b'A2.0': raise ValueError('%s is not an A2.0 archive' % suffix)
        s.f.seek(s.base + 20); t = s.f.read(16 * count)
        s.f.seek(s.base + npos); names = s.f.read(nsize)
        s.ent = {}
        for k in range(count):
            no, off, st, raw = struct.unpack_from('<4I', t, 16 * k)
            nm = names[no:names.index(b'\0', no)].decode('latin1') if no < len(names) else '?%d' % k
            s.ent[nm] = (off, st, raw)
        s.names = sorted(s.ent)

    def get(s, nm):
        off, st, raw = s.ent[nm]
        s.f.seek(s.base + off); d = s.f.read(st)
        if raw and st != raw:   # make_ps2_travis.arc_get: stored != raw = compressed
            try: return zlib.decompress(d)
            except zlib.error: return zlib.decompress(d, -15)
        if raw and d[:1] == b'\x78':   # igcarc.get decompressed every entry with a raw size
            try: return zlib.decompress(d)
            except zlib.error: pass
        return d


def ps2_disc_ok(iso):
    """the European (SLES-55147) or the USA release (SLUS-21731): their models give the same pack, byte for byte"""
    e = [x for x in iso_ls(iso) if x[0].upper().endswith('SYSTEM.CNF')]
    if not e: return False
    with open(iso, 'rb') as f:
        f.seek(e[0][1] * 2048); cnf = f.read(e[0][2])
    return b'SLES_551.47' in cnf or b'SLUS_217.31' in cnf
