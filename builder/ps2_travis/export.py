"""travis_ps2.pkl -> travis.bin, the file the Vita reads (vrw_own.c). Little endian.
  header: 'SHT2', version 3 (vrw108: per animation u32 frames, f32 game duration, f32 duration, i32 ps2 + 1, u32 layer
  0 whole body / 1 upper body / 2 cutscene; then per finger the key count and the keys t, q w x y z, p x y z), nbones, ntex, npieces, nverts, nidx
  nbones x 12 floats: the bone's correction (rows right, up, at, pos): invbind_ps2 x inverse(invbind_psp)
  ntex x { u32 w, h, flags (1 = cut-out), w x h RGBA }
  npieces x { u32 tex, first_vertex, nverts, first_index, nidx, nb; u16 bone[8] }
  nverts x vrw_msvtx { f32 x, y, z, u, v; u8 rgba[4]; f32 n[3]; f32 w[8] }   (w: the piece's bones)
  nidx x u16 (from the piece's first vertex)"""
import sys, struct, pickle
pass   # builder: numpy and Pillow come with the builder's Python
import numpy as np
from PIL import Image
import rwps2, hanim, convert
UPPER_FIRST = 12   # vrw108: the upper body subtree's first node, both skeletons

TEX = '../tex_CPlayerBehaviour.Travis/ps2_%s.png'
CUTOUT = {'Travis_Transparency'}

def affine(m16):
    a = np.eye(4); r = np.array(m16, float).reshape(4, 4)
    a[:, :3] = r[:, :3]; return a

def corrections():
    b1 = open(convert.PSP, 'rb').read(); b2 = open(convert.PS2, 'rb').read()
    n1 = [x for x in hanim.hanim(b1, convert.PSP_OFF) if x[2]][0][2]
    n2 = [x for x in hanim.hanim(b2, convert.PS2_OFF) if x[2]][0][2]
    g1 = rwps2.read_geometry(b1, 0x24da2 + 12, 37719)   # the PSP face: a plain skin, all 43 inverse binds
    nv = g1['nvert']; sk = 0x2c373 + 12
    nb, nu = b1[sk], b1[sk + 1]; o = sk + 4 + nu + nv * 4 + nv * 16
    inv1 = [struct.unpack_from('<16f', b1, o + 64 * k) for k in range(nb)]
    c2 = rwps2.read_clump(b2, convert.PS2_OFF); inv2 = c2['geoms'][5]['skin']['inv']
    i2 = {n[0]: k for k, n in enumerate(n2)}
    out = []
    for k, n in enumerate(n1):
        C = affine(inv2[i2[n[0]]]) @ np.linalg.inv(affine(inv1[k]))
        out.append(C[:, :3].reshape(-1))   # rows right, up, at, pos: 3 each
    return out, len(n1)

def finger_data(nb):
    """per PSP animation: its (numFrames, duration), the PS2 animation it pairs with (same order and duration, else
    the one unpaired PS2 animation of that duration) and per finger the keys (time, q w x y z, position)"""
    import anims as A_
    b1 = open(convert.PSP, 'rb').read(); b2 = open(convert.PS2, 'rb').read()
    bmap, n2, n1, par = convert.bone_map()
    g1 = rwps2.read_geometry(b1, 0x24da2 + 12, 37719); nv = g1['nvert']; sk = 0x2c373 + 12
    o = sk + 4 + b1[sk + 1] + nv * 20
    inv1 = [affine(struct.unpack_from('<16f', b1, o + 64 * k)) for k in range(nb)]
    bind = [np.linalg.inv(m)[:, :3].reshape(-1) for m in inv1]
    c2 = rwps2.read_clump(b2, convert.PS2_OFF); inv2 = c2['geoms'][5]['skin']['inv']
    fingers = []; fnode = []
    for i, s in enumerate(bmap):
        if s >= nb:
            fingers.append((s, bmap[par[i]], affine(inv2[i])[:, :3].reshape(-1))); fnode.append(i)
    assert [f[0] for f in fingers] == list(range(nb, nb + len(fingers)))
    assert all(p < s for s, p, _ in fingers)
    A1 = [a for a in A_.anim_chunks(b1) if a['type'] == 0x1101]; A2 = [a for a in A_.anim_chunks(b2) if a['type'] == 0x1103]
    # vrw107: by order (the same 147 animations in the same order; full ones 43 <-> 53 nodes, partial 24 <-> 34;
    # checked by the body's motion, pairing.py); the PS2 duration may differ: the time is scaled (vrw_own.c)
    assert len(A1) == len(A2)
    pair = [k for k in range(len(A1))]
    out = []
    for k, a in enumerate(A1):
        j = pair[k]; tracks = [[] for _ in fnode]
        if j >= 0:
            keys = A_.climax_keys(b2, A2[j])
            # vrw108: a partial (upper body) animation plays on the player's second hierarchy, the subtree from
            # node 12 (34 PS2 nodes, 24 PSP; the fingers are in it): its bone b is the skeleton's node 12 + b
            layer = 0 if max(x['bone'] for x in keys) + 1 == len(n2) else 1
            base = 0 if layer == 0 else UPPER_FIRST
            for fi, node in enumerate(fnode): tracks[fi] = [(x['t'], x['q'], x['p']) for x in keys if x['bone'] == node - base]
            if any(not t for t in tracks): j = -1; tracks = [[] for _ in fnode]   # an animation without the fingers
        out.append({'psp_nfr': a['nfr'], 'psp_dur': a['dur'], 'dur': A2[j]['dur'] if j >= 0 else 0.0, 'ps2': j, 'layer': layer, 'tracks': tracks})
    # vrw108: the in-engine cutscenes (igc_fingers.py): the PSP plays them on Travis as an animation of 86 keys
    for c in pickle.load(open('igc_fingers.pkl', 'rb')):
        out.append({'psp_nfr': 86, 'psp_dur': c['game_dur'], 'dur': c['dur'], 'ps2': 1000 + len(out), 'layer': 2, 'tracks': c['tracks']})
    return {'fingers': fingers, 'bind_psp': bind, 'anims': out}

# vrw109: the face's morph targets (RW DMorph, dmorph.py): the PS2 face's 12, driven by the PSP face's 6 weights
# (the game's, per frame) by name; the PS2 ones the PSP has not stay 0
DMORPH_AT = 0x58710          # the PS2 face geometry's 0x122 chunk
PSP_TARGETS = ['travis_slsmile', 'travis_frown', 'travis_blink', 'travis_oat', 'travis_fave', 'travis_cage']   # the PSP order
PS2_FROM_PSP = {'Travis_Smile': 0, 'Travis_Frown': 1, 'Travis_Blink': 2, 'Travis_Oat': 3, 'Travis_Fave': 4, 'Travis_Cage': 5}

def face_morphs(V, outmap):
    """per PS2 target: (PSP weight slot or -1, [(output vertex, dx, dy, dz, dnx, dny, dnz)])"""
    import dmorph
    bmap, n2, n1, par = convert.bone_map()
    b = open(convert.PS2, 'rb').read(); c = rwps2.read_clump(b, convert.PS2_OFF)
    g = [g for g in c['geoms'] if not g['native']]; assert len(g) == 1; g = g[0]
    o = g['skin']['at']; nv = g['nvert']
    bi_ = [b[o + 4 * k:o + 4 * k + 4] for k in range(nv)]; o += 4 * nv
    bw_ = [struct.unpack_from('<4f', b, o + 16 * k) for k in range(nv)]
    key = {v: i for i, v in enumerate(V)}
    face = []
    for k in range(nv):
        wi = [(bmap[bi_[k][j]], bw_[k][j]) for j in range(4) if bw_[k][j] > 0]
        col = tuple(g['prelit'][k]) if 'prelit' in g else (128, 128, 128, 128)
        face.append(key.get(convert.v_norm((g['pos'][k], g['nrm'][k] if g['nrm'] else (0, 0, 1), g['uv'][0][k], col, wi))))
    assert sum(1 for x in face if x is None) == 0, 'face vertices not found'
    T, _ = dmorph.targets(b, DMORPH_AT + 12)
    out = []
    for t in T:
        r = t['rle']; assert sum(x & 0x7F for x in r) == nv
        verts = []; k = 0
        for x in r:
            if x & 0x80: verts += range(k, k + (x & 0x7F))
            k += x & 0x7F
        assert len(verts) == t['nv']
        ent = {}
        for j, fv in enumerate(verts):
            d = t['pos'][j]; dn = t['nrm'][j] if t['nrm'] else (0.0, 0.0, 0.0)
            for ov in outmap.get(face[fv], []):
                if ov not in ent: ent[ov] = (ov,) + tuple(d) + tuple(dn)
        out.append((PS2_FROM_PSP.get(t['name'], -1), t['name'], sorted(ent.values())))
    return out

def pieces(model):
    V = model['verts']; out = []
    for tex, tris in model['tris'].items():
        open_ = []
        for t in tris:
            bs = set(b for i in t for b, w in V[i][4])
            best = None
            for p in open_:
                u = p['bones'] | bs
                if len(u) <= 8 and (best is None or len(u) < len(best['bones'] | bs)): best = p
            if best is None: best = {'tex': tex, 'bones': set(), 'tris': []}; open_.append(best)
            best['bones'] |= bs; best['tris'].append(t)
        out += open_
    return out

def main():
    M = pickle.load(open('travis_ps2.pkl', 'rb')); V = M['verts']
    corr, nbones = corrections()
    texnames = list(M['tris'].keys()); texid = {n: i for i, n in enumerate(texnames)}
    P = pieces(M)
    vbytes = bytearray(); ibytes = bytearray(); head = bytearray(); nv = ni = 0; outmap = {}; pstarts = []
    for p in P:
        bones = sorted(p['bones']); slot = {b: k for k, b in enumerate(bones)}
        local = {}; idx = []
        for t in p['tris']:
            for i in t:
                if i not in local:
                    local[i] = len(local)
                    pos, nr, uv, col, wi = V[i]
                    w = [0.0] * 8
                    for b, ww in wi: w[slot[b]] += ww
                    vbytes += struct.pack('<5f4B3f8f', pos[0], pos[1], pos[2], uv[0], uv[1], 255, 255, 255, 255, nr[0], nr[1], nr[2], *w)
                idx.append(local[i])
        for i, l in local.items(): outmap.setdefault(i, []).append(nv + l)   # vrw109: the model's vertex -> the file's
        head += struct.pack('<6I8H', texid[p['tex']], nv, len(local), ni, len(idx), len(bones), *(bones + [0] * (8 - len(bones))))
        ibytes += struct.pack('<%dH' % len(idx), *idx)
        pstarts.append((nv, len(local)))
        nv += len(local); ni += len(idx)
    # vrw106: the fingers (own bones after the PSP's) and the PS2 animations' finger tracks
    fx = finger_data(nbones)
    out = bytearray(b'SHT2') + struct.pack('<10I', 4, nbones, len(texnames), len(P), nv, ni, len(fx['fingers']), len(fx['anims']), 0, 0)
    for c in corr: out += struct.pack('<12f', *c)
    for m in fx['bind_psp']: out += struct.pack('<12f', *m)
    for slot, pslot, inv in fx['fingers']: out += struct.pack('<2I12f', slot, pslot, *inv)
    for n in texnames:
        im = Image.open(TEX % n).convert('RGBA')
        out += struct.pack('<3I', im.width, im.height, 1 if n in CUTOUT else 0) + im.tobytes()
    out += head + vbytes + ibytes
    while len(out) % 4: out += bytes(1)
    for a in fx['anims']:
        out += struct.pack('<IffiI', a['psp_nfr'], a['psp_dur'], a['dur'], a['ps2'] + 1, a['layer'])   # vrw108: version 3, the layer
        out += struct.pack('<%dI' % len(a['tracks']), *[len(t) for t in a['tracks']])
        for t in a['tracks']:
            for tt, q, p in t: out += struct.pack('<8f', tt, *q, *p)
    # vrw109 (version 4): the face's morph targets: u32 first vertex, vertex count (the pieces they are in), target
    # count; per target i32 the game's weight slot (-1 none), u32 entries, entries x (u32 vertex, f32 dpos[3], dnormal[3])
    M_ = face_morphs(V, outmap)
    used = sorted({e[0] for _, _, es in M_ for e in es})
    ps = [(o_, n_) for o_, n_ in pstarts if any(o_ <= u < o_ + n_ for u in used)]
    m0 = min(o_ for o_, n_ in ps); m1 = max(o_ + n_ for o_, n_ in ps)
    out += struct.pack('<3I', m0, m1 - m0, len(M_))
    for slot, name, es in M_:
        out += struct.pack('<iI', slot, len(es))
        for e in es: out += struct.pack('<I6f', *e)
        print('morph', name, 'slot', slot, 'vertices', len(es))
    print('morph range', m0, m1 - m0)
    open('travis.bin', 'wb').write(out)
    print('fingers', [(s_, p_) for s_, p_, _ in fx['fingers']], 'anims', len(fx['anims']), 'paired', sum(1 for a in fx['anims'] if a['ps2'] >= 0))
    print('bones', nbones, 'textures', [(n, Image.open(TEX % n).size) for n in texnames])
    print('pieces', len(P), 'per texture', {n: sum(1 for p in P if p['tex'] == n) for n in texnames}, 'verts', nv, 'indices', ni, 'bytes', len(out))
    print('max corr offset', max(abs(c[i]) for c in corr for i in (9, 10, 11)))

if __name__ == '__main__': main()
