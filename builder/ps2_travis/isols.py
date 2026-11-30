"""Minimal ISO9660 listing (path, lba, size)."""
import struct, sys
def ls(path):
    f = open(path, 'rb')
    def sector(n, k=1): f.seek(n * 2048); return f.read(2048 * k)
    pvd = sector(16); root = pvd[156:156 + 34]
    out = []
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
    return out
if __name__ == '__main__':
    for p, l, s in ls(sys.argv[1]):
        if len(sys.argv) < 3 or sys.argv[2].lower() in p.lower(): print(p, l, s)
