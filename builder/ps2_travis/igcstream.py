"""IGC stream (IGC.ARC *.IGCStream): audio packets (u32 0x0400A000 + 1024 bytes) interleaved with the animation:
records of 36 bytes {u16 node, u16 0x20, f32 time, quat x y z w, pos x y z} after small packet headers."""
import struct
def records(d):
    m = []; i = -1
    while True:
        i = d.find(b'\x00\xa0\x00\x04', i + 1)
        if i < 0: break
        m.append(i)
    s = bytearray(d[0x50:m[0] if m else len(d)])
    for k, p in enumerate(m):
        s += d[p + 4 + 1024:m[k + 1] if k + 1 < len(m) else len(d)]
    out = []; o = 0; skipped = 0
    while o + 36 <= len(s):
        node, mk = struct.unpack_from('<HH', s, o)
        if mk == 0x20 and node < 256:
            t = struct.unpack_from('<f', s, o + 4)[0]
            q = struct.unpack_from('<4f', s, o + 8); p = struct.unpack_from('<3f', s, o + 24)
            n = sum(x * x for x in q)
            if 0 <= t < 3600 and 0.98 < n < 1.02:
                out.append((node, t, (q[3], q[0], q[1], q[2]), p)); o += 36; continue
        o += 1; skipped += 1   # byte steps: a packet may leave the records off a 4-byte boundary (PS2)
    return out, skipped
if __name__ == '__main__':
    import sys
    from collections import Counter
    for side in sys.argv[1:]:
        d = open(side, 'rb').read()
        r, sk = records(d); c = Counter(x[0] for x in r)
        print(side, 'records', len(r), 'skipped words', sk, 'nodes', len(c), 'per node min/max', min(c.values()), max(c.values()), 'tmax', max(x[1] for x in r))
