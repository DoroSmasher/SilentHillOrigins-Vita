"""PS2 Travis -> our skinned model (offline). Vertices: pos, normal, uv, rgba, 4 bone indices (PSP skeleton
numbering, fingers folded into their hand) + weights. Triangles per material. Usage: convert.py -> travis_ps2.pkl"""
import struct, pickle, sys
import rwps2, hanim

PS2 = '../ps2_CPlayerBehaviour.Travis.bin'; PS2_OFF = 0x4ed8c
PSP = '../psp_CPlayerBehaviour.Travis.bin'; PSP_OFF = 0x1e8f0

def parents(nodes):
    par = []; stack = []; prev = -1
    for i, (nid, idx, fl) in enumerate(nodes):
        par.append(prev)
        if fl & 2: stack.append(prev)   # PUSH: the next sibling goes back to this parent
        if fl & 1: prev = stack.pop() if stack else -1   # POP
        else: prev = i
        if fl & 1 and False: pass
    return par

def bone_map():
    b2 = open(PS2, 'rb').read(); b1 = open(PSP, 'rb').read()
    n2 = [x for x in hanim.hanim(b2, PS2_OFF) if x[2]][0][2]
    n1 = [x for x in hanim.hanim(b1, PSP_OFF) if x[2]][0][2]
    psp_of_id = {nid: i for i, (nid, _, _) in enumerate(n1)}
    # hierarchy: RW HAnim flags 1 = POP (last child), 2 = PUSH (more siblings follow)
    par = []; stack = []; cur = -1
    for i, (nid, idx, fl) in enumerate(n2):
        par.append(cur)
        if fl & 2: stack.append(cur)
        cur = i
        if fl & 1: cur = stack.pop() if stack else -1
    m = []
    nf = 0
    for i, (nid, idx, fl) in enumerate(n2):
        if nid in psp_of_id: m.append(psp_of_id[nid])
        elif FOLD_FINGERS:
            j = i
            while n2[j][0] not in psp_of_id: j = par[j]
            m.append(psp_of_id[n2[j][0]])
        else: m.append(len(n1) + nf); nf += 1   # vrw106: a finger keeps its own bone, slots after the PSP's
    return m, n2, n1, par

FOLD_FINGERS = False

def strip_tris(idx):
    out = []
    for k in range(len(idx) - 2):
        a, b_, c = idx[k], idx[k + 1], idx[k + 2]
        if a == b_ or b_ == c or a == c: continue
        out.append((a, b_, c) if k % 2 == 0 else (b_, a, c))
    return out

class Builder:
    def __init__(s): s.verts = []; s.key = {}; s.tris = {}
    def add(s, v):
        k = tuple(round(x, 5) if isinstance(x, float) else x for x in v)
        if k not in s.key: s.key[k] = len(s.verts); s.verts.append(v)
        return s.key[k]

def flt_bits(f): return struct.unpack('<I', struct.pack('<f', f))[0]
def bits_flt(u): return struct.unpack('<f', struct.pack('<I', u))[0]

def main():
    bmap, n2, n1, par = bone_map()
    b = open(PS2, 'rb').read()
    c = rwps2.read_clump(b, PS2_OFF)
    B = Builder()
    for gi, g in enumerate(c['geoms']):
        sk = g.get('skin')
        if g['native']:
            for m in g['meshes']:
                tex = g['mats'][m['mat']]['tex']
                seq = []
                for bi, batch in enumerate(rwps2.native_mesh(m['raw'])):
                    A = {}
                    for addr, comps, bits, num, data, usn in batch:
                        A[addr] = rwps2.decode_unpack(data, comps, bits, num, signed=not usn)
                    n = len(A[0]); first = 0 if bi == 0 else 2
                    for k in range(first, n):
                        pos = A[0][k]; uv = A[1][k]; col = A[2][k]; nr = A[3][k]
                        wi = []
                        for w in A[4][k]:
                            u = flt_bits(w); wt = bits_flt(u & ~0x3FF); bone = (u & 0x3FF) >> 2
                            if bone: bone -= 1
                            if wt > 0: wi.append((bmap[bone], wt))
                        seq.append((pos, (nr[0] / 128.0, nr[1] / 128.0, nr[2] / 128.0), uv, col, wi))
                    assert n <= 42
                assert len(seq) == m['nidx'], (gi, len(seq), m['nidx'])
                idx = [B.add(v_norm(v)) for v in seq]
                B.tris.setdefault(tex, []).extend(strip_tris(idx))
        else:
            # plain RW geometry with a plain skin (the face)
            o = sk['at']; nv = g['nvert']
            bi_ = [b[o + 4 * k:o + 4 * k + 4] for k in range(nv)]; o += 4 * nv
            bw_ = [struct.unpack_from('<4f', b, o + 16 * k) for k in range(nv)]
            verts = []
            for k in range(nv):
                wi = [(bmap[bi_[k][j]], bw_[k][j]) for j in range(4) if bw_[k][j] > 0]
                col = tuple(g['prelit'][k]) if 'prelit' in g else (128, 128, 128, 128)
                verts.append((g['pos'][k], g['nrm'][k] if g['nrm'] else (0, 0, 1), g['uv'][0][k], col, wi))
            for m in g['meshes']:
                tex = g['mats'][m['mat']]['tex']
                idx = [B.add(v_norm(verts[i])) for i in m['idx']]
                B.tris.setdefault(tex, []).extend(strip_tris(idx) if g['strip'] else [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)])
    model = {'verts': B.verts, 'tris': B.tris, 'psp_bones': len(n1)}
    pickle.dump(model, open('travis_ps2.pkl', 'wb'))
    print('verts', len(B.verts), 'tris', sum(len(t) for t in B.tris.values()), {k: len(v) for k, v in B.tris.items()})
    print('bone map ps2->psp', bmap)

def v_norm(v):
    pos, nr, uv, col, wi = v
    # merge equal bones, keep 4 biggest, weights to 1
    d = {}
    for bn, w in wi: d[bn] = d.get(bn, 0.0) + w
    wi = sorted(d.items(), key=lambda x: -x[1])[:4]
    s = sum(w for _, w in wi) or 1.0
    wi = tuple((bn, round(w / s, 4)) for bn, w in wi)
    return (tuple(pos), tuple(nr), tuple(uv), tuple(col), wi)

if __name__ == '__main__': main()
