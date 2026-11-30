"""PS2 Travis animations (Climax keyframe type 0x1103, decoded as Psycrow101/Blender-3D-RW-Anm-plugin
vendors/climax.py does) -> the finger tracks; pairing with the PSP animations (type 0x1101) by order and duration.
Output fingers.pkl: per PS2 animation its duration, the PSP animation it pairs with (numFrames, duration),
and for the 10 finger nodes their keys (time, quaternion w x y z, translation)."""
import struct, pickle, math
import hanim, convert

def anim_chunks(b):
    out = []; i = 0
    while True:
        i = b.find(struct.pack('<I', 0x1C020065), i + 1)
        if i < 0: break
        t, s = struct.unpack_from('<II', b, i - 8)
        if t == 0x1B:
            ver, typ, nfr, flags, dur = struct.unpack_from('<iiiif', b, i + 4)
            out.append({'at': i + 4, 'size': s, 'type': typ, 'nfr': nfr, 'flags': flags, 'dur': dur})
    return out

def climax_keys(b, a):
    o = a['at'] + 20; n = a['nfr']
    off = struct.unpack_from('<3f', b, o); sc = struct.unpack_from('<3f', b, o + 12); o += 24
    keys = []; bone = -1
    for k in range(n):
        prev, t = struct.unpack_from('<If', b, o + 8 * k)
        if prev & 0x3F000000: bone = bone + 1 if t == 0.0 else 0
        else: bone = keys[k - prev // 20]['bone']
        keys.append({'t': t, 'bone': bone})
    o += 8 * n
    for k in range(n):
        c1, c2 = struct.unpack_from('<IH', b, o); px, py, pz = struct.unpack_from('<3H', b, o + 6); o += 12
        qx = ((c1 >> 20) - 2048.0) / 2047.0; qy = (((c1 >> 8) & 0xFFF) - 2048.0) / 2047.0
        qz = ((((c1 * 16) & 0xFFF) | (c2 >> 12)) - 2048.0) / 2047.0; qw = ((c2 & 0xFFF) - 2048.0) / 2047.0
        nq = math.sqrt(qw * qw + qx * qx + qy * qy + qz * qz) or 1.0
        keys[k]['q'] = (qw / nq, qx / nq, qy / nq, qz / nq)
        keys[k]['p'] = (px / 65535.0 * sc[0] + off[0], py / 65535.0 * sc[1] + off[1], pz / 65535.0 * sc[2] + off[2])
    return keys

def main():
    b2 = open(convert.PS2, 'rb').read(); b1 = open(convert.PSP, 'rb').read()
    n2 = [x for x in hanim.hanim(b2, convert.PS2_OFF) if x[2]][0][2]
    n1 = [x for x in hanim.hanim(b1, convert.PSP_OFF) if x[2]][0][2]
    psp_ids = {n[0] for n in n1}
    fingers = [i for i, n in enumerate(n2) if n[0] not in psp_ids]
    A2 = [a for a in anim_chunks(b2) if a['type'] == 0x1103]
    A1 = [a for a in anim_chunks(b1) if a['type'] == 0x1101]
    print('ps2 anims', len(A2), 'psp anims', len(A1), 'finger nodes', fingers, [n2[i][0] for i in fingers])
    out = []; bad = 0
    for k, a in enumerate(A2):
        keys = climax_keys(b2, a)
        nodes = max(x['bone'] for x in keys) + 1
        if nodes != len(n2): bad += 1
        tracks = {f: [(x['t'], x['q'], x['p']) for x in keys if x['bone'] == f] for f in fingers}
        p = A1[k] if k < len(A1) else None
        out.append({'dur': a['dur'], 'nodes': nodes, 'psp': (p['nfr'], p['dur']) if p else None, 'tracks': tracks})
    pickle.dump({'fingers': fingers, 'finger_ids': [n2[i][0] for i in fingers], 'anims': out}, open('fingers.pkl', 'wb'))
    print('anims with 53 nodes', len(A2) - bad, 'of', len(A2))
    pairs = sum(1 for x in out if x['psp'] and abs(x['psp'][1] - x['dur']) < 1e-3)
    print('paired by order with equal duration', pairs, 'of', len(out))
    f0 = out[0]['tracks'][fingers[0]]
    print('anim 0 finger 0 keys', len(f0), 'first', f0[0], 'last t', f0[-1][0])
    moving = sum(1 for x in out for f in fingers if len(x['tracks'][f]) > 2)
    print('finger tracks with more than 2 keys', moving, 'of', len(out) * len(fingers))

if __name__ == '__main__': main()

def psp_keys(b, a):
    """PSP type 0x1101 (anim_native.inc, 088E4CB4): u32 size, header (nodes, dequant bytes, stream bytes, ?),
    per node (offset[3], scale[3]), then the u16 stream"""
    o = a['at'] + 20
    size, nodes, dqb, sb = struct.unpack_from('<4I', b, o)
    deq = [struct.unpack_from('<6f', b, o + 20 + 24 * k) for k in range(nodes)]
    sp = o + 20 + dqb; at = 0
    def half():
        nonlocal at
        h = struct.unpack_from('<H', b, sp + at)[0]; at += 2; return h
    keys = []; slot_of = []; cur = [None] * nodes; tab = [[0, 0, 0, 0, 0, 0] for _ in range(nodes)]
    time = 0.0; back = 0; dur = a['dur']
    for i in range(a['nfr']):
        fl = half()
        if fl & 1:
            h = half(); time = dur if h == 0xFFFF else h / 65535.0 * dur
        if fl & 2: back = struct.unpack('<h', struct.pack('<H', half()))[0]
        if i < nodes: s = i
        else: s = slot_of[i - back]
        slot_of.append(s)
        for bit, j in ((4, 0), (8, 1), (0x10, 2)):
            if fl & bit: tab[s][j] = struct.unpack('<h', struct.pack('<H', half()))[0]
        for bit, j in ((0x40, 3), (0x80, 4), (0x100, 5)):
            if fl & bit: tab[s][j] = half()
        x, y, z = (tab[s][j] / 32767.0 for j in range(3))
        w = math.sqrt(max(1 - (x * x + y * y + z * z), 0.0))
        if fl & 0x20: w = -w
        n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
        d = deq[s]
        p = tuple(tab[s][3 + j] / 65535.0 * d[3 + j] + d[j] for j in range(3))
        keys.append({'t': time, 'bone': s, 'q': (w / n, x / n, y / n, z / n), 'p': p})
    return keys, nodes
