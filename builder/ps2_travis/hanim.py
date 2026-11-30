import struct, rwps2
def hanim(b, off):
    t, s, v = struct.unpack_from('<III', b, off); p, end = off + 12, off + 12 + s
    fl, fls = rwps2.one(b, p, end, 0x0E)
    out = []; fi = -1
    for tt, q, ss in rwps2.chunks(b, fl, fl + fls):
        if tt != 0x03: continue
        fi += 1
        for t2, q2, s2 in rwps2.chunks(b, q, q + ss):
            if t2 == 0x11E:
                ver, nid, nn = struct.unpack_from('<iii', b, q2)
                nodes = [struct.unpack_from('<iii', b, q2 + 20 + 12 * k) for k in range(nn)] if nn else []
                out.append((fi, nid, nodes))
    return out
if __name__ == '__main__':
    for fn, off in (('../ps2_CPlayerBehaviour.Travis.bin', 0x4ed8c), ('../psp_CPlayerBehaviour.Travis.bin', 0x1e8f0)):
        b = open(fn, 'rb').read(); h = hanim(b, off)
        root = [x for x in h if x[2]][0]
        print(fn, 'frames with hanim', len(h), 'nodes', len(root[2]))
        print(' ids', [n[0] for n in root[2]])
        print(' flags', [n[2] for n in root[2]])
