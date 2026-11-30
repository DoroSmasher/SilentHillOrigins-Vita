"""IGC.ARC inside a disc image, read in place (A2.0, arc_tool.py layout): list and get."""
import struct, zlib, sys
import isols
class IsoArc:
    def __init__(s, iso, path='IGC.ARC'):
        e = [x for x in isols.ls(iso) if x[0].upper().endswith(path)][0]
        s.f = open(iso, 'rb'); s.base = e[1] * 2048
        s.f.seek(s.base); h = s.f.read(20)
        magic, count, ds, npos, nsize = struct.unpack('<4s4I', h); assert magic == b'A2.0'
        s.f.seek(s.base + 20); t = s.f.read(16 * count)
        s.f.seek(s.base + npos); names = s.f.read(nsize)
        s.ent = {}
        for k in range(count):
            no, off, st, raw = struct.unpack_from('<4I', t, 16 * k)
            nm = names[no:names.index(b'\0', no)].decode('latin1') if no < len(names) else '?%d' % k
            s.ent[nm] = (off, st, raw)
    def get(s, nm):
        off, st, raw = s.ent[nm]; s.f.seek(s.base + off); d = s.f.read(st)
        return zlib.decompress(d) if raw else d
if __name__ == '__main__':
    a = IsoArc(sys.argv[1]); names = sorted(a.ent)
    print(len(names)); print([n for n in names if len(sys.argv) < 3 or sys.argv[2].lower() in n.lower()][:60])
