"""One PS2 model -> the pack's model (offline). Generalised from builder/ps2_travis (convert.py, export.py) to any
character package, skinned item or rigid item.

Skinned (characters, skinned weapons): the PS2 clump's vertices (native PS2 meshes: DMA/VIF, rwps2.native_mesh; plain
geometry with a plain skin: the face) with their bones renumbered to the PSP skeleton by HAnim id; a PS2 bone the PSP
skeleton has not gets its own slot after the PSP's ("extra": the PS2 Travis's fingers, the two of Travis with
Alessa), moved on the Vita as its parent's world x a local pose (its animation's key, or its rest pose). Per PSP bone
a correction from the PSP bind pose to the PS2 one: invbind_ps2 x inverse(invbind_psp) (export.corrections). The
face's DMorph targets driven by the PSP face's weights, matched by name.
Rigid (the guns AK47 / Shotgun / Rifle: no skin): the PS2 vertices in the PSP atomic's frame space (PS2 frame
matrix, then the inverse of the PSP atomic's frame matrix; the clumps' rest frames)."""
import struct
import rwps2, rwmisc, ps2tex

MAX_PIECE_BONES = 8


class Fail(Exception): pass


def flt_bits(f): return struct.unpack('<I', struct.pack('<f', f))[0]
def bits_flt(u): return struct.unpack('<f', struct.pack('<I', u))[0]


def strip_tris(idx):
    out = []
    for k in range(len(idx) - 2):
        a, b_, c = idx[k], idx[k + 1], idx[k + 2]
        if a == b_ or b_ == c or a == c: continue
        out.append((a, b_, c) if k % 2 == 0 else (b_, a, c))
    return out


def real_tris(seq):
    """a strip's triangles once equal vertices are one (what the model would draw)"""
    key = {}
    return len(strip_tris([key.setdefault(tuple(v_norm(x)), len(key)) for x in seq]))


def v_norm(v):
    """export / convert.v_norm: equal bones merged, the 4 biggest kept, weights to 1"""
    pos, nr, uv, col, wi = v
    d = {}
    for bn, w in wi: d[bn] = d.get(bn, 0.0) + w
    wi = sorted(d.items(), key=lambda x: -x[1])[:4]
    s = sum(w for _, w in wi) or 1.0
    wi = tuple((bn, round(w / s, 4)) for bn, w in wi)
    return (tuple(pos), tuple(nr), tuple(uv), tuple(col), wi)


class Builder:
    def __init__(s): s.verts = []; s.key = {}; s.tris = {}
    def add(s, v):
        k = tuple(round(x, 5) if isinstance(x, float) else x for x in v)
        if k not in s.key: s.key[k] = len(s.verts); s.verts.append(v)
        return s.key[k]


def bone_map(n2, n1):
    """PS2 node index -> pack bone slot: the PSP node with the same HAnim id, else an extra slot after the PSP's"""
    psp_of = {nid: i for i, (nid, _, _) in enumerate(n1)}
    m = []; extra = []
    for i, (nid, _, _) in enumerate(n2):
        if nid in psp_of: m.append(psp_of[nid])
        else: m.append(len(n1) + len(extra)); extra.append(i)
    return m, extra


def decode_native(b, g, bmap, rigid_m=None, report=None):
    """a native PS2 geometry -> [(texture, [vertex])] per mesh, a vertex (pos, normal, uv, rgba, [(slot, w)])"""
    out = []
    for m in g['meshes']:
        tex = g['mats'][m['mat']]['tex']
        seq = []
        for bi, batch in enumerate(rwps2.native_mesh(m['raw'])):
            A = {}
            for addr, comps, bits, num, data, usn in batch:
                A[addr] = rwps2.decode_unpack(data, comps, bits, num, signed=not usn)
            n = len(A[0]); first = 0 if bi == 0 else 2
            if rigid_m is None and n > 42: raise Fail('a batch of %d vertices' % n)
            for k in range(first, n):
                pos = A[0][k]; uv = A[1][k][:2] if 1 in A else (0.0, 0.0)
                col = A[2][k] if 2 in A else (128, 128, 128, 128)
                nr = A[3][k] if 3 in A else (0, 0, 127)
                nr = (nr[0] / 128.0, nr[1] / 128.0, nr[2] / 128.0)
                wi = []
                if rigid_m is not None:
                    pos = rwmisc.xform(pos, rigid_m); nr = rwmisc.xdir(nr, rigid_m)
                elif 4 in A:
                    for w in A[4][k]:
                        u = flt_bits(w); wt = bits_flt(u & ~0x3FF); bone = (u & 0x3FF) >> 2
                        if bone: bone -= 1
                        if wt > 0: wi.append((bmap[bone], wt))
                else:
                    # GUESS: a skinned mesh without a weights block (3 of the 599 PS2 meshes): its skin's one used bone
                    used = g['skin']['used'] if g.get('skin') else []
                    if len(used) != 1: raise Fail('a skinned mesh without weights and %d used bones' % len(used))
                    wi = [(bmap[used[0]], 1.0)]
                    if report is not None: report['no_weight_meshes'] = report.get('no_weight_meshes', 0) + 1
                seq.append((tuple(pos), nr, tuple(uv), tuple(col), wi))
        if len(seq) != m['nidx']: raise Fail('mesh vertices %d, BinMesh %d' % (len(seq), m['nidx']))
        out.append((tex, seq))
    return out


def ps2_textures_for(d2, names, masks=()):
    """the model's textures from its PS2 package, by name (any case) -> ({name: (texture, cutout)}, missing names);
    masks: names whose alpha is an environment map's mask (rwmisc.env_map_textures)"""
    T = ps2tex.package_textures(d2)
    out = {}; missing = []
    for n in names:
        t = T.get(n.lower())
        if not t: missing.append(n); continue
        out[n] = ps2tex.finish(t, alpha_is_mask=n.lower() in {x.lower() for x in masks})
    return out, missing


def psp_morph_names(d1, c1):
    """the PSP face's DMorph target names in order (the game's weights come in this order), [] = none"""
    for gp, gs in rwmisc.geometry_chunks(d1, c1['at']):
        mp, ms = rwmisc.ext_chunk(d1, gp, gs, 0x122)
        if mp is not None: return [t['name'] for t in rwmisc.dmorph_targets(d1, mp)]
    return []


MORPH_ALIAS = {'slsmile': 'smile'}


def morph_key(name):
    n = name.lower()
    n = n.split('_', 1)[1] if '_' in n else n
    return MORPH_ALIAS.get(n, n)


def frame_ids(d, c):
    """frame index -> its HAnim id (frames with the HAnim plugin)"""
    return {fi: nid for fi, nid, _ in rwmisc.hanim(d, c['at'])}


def convert_skinned(d2, c2, d1, c1, report):
    """-> model dict (see pack.write_model)"""
    n2 = rwmisc.skeleton(d2, c2['at']); n1 = rwmisc.skeleton(d1, c1['at'])
    if not n2 or not n1: raise Fail('no skeleton')
    par2 = rwmisc.parents(n2)
    bmap, extra = bone_map(n2, n1)
    if any(bmap[par2[i]] >= bmap[i] for i in extra if par2[i] >= 0): raise Fail('an extra bone before its parent')
    report['bones_psp'] = len(n1); report['bones_ps2'] = len(n2); report['extra'] = [n2[i][0] for i in extra]
    report['psp_only'] = [x[0] for x in n1 if x[0] not in {y[0] for y in n2}]
    # inverse binds: every geometry's equal (checked), the first one's used
    inv2s = [x for x in rwmisc.inverse_binds(d2, c2['at'], True) if x]
    inv1s = [x for x in rwmisc.inverse_binds(d1, c1['at'], False) if x]
    if not inv2s or not inv1s: raise Fail('no skin')
    if any(len(x) != len(n2) for x in inv2s) or any(len(x) != len(n1) for x in inv1s): raise Fail('skin bone count != skeleton')
    def spread(L): return max(abs(a - b) for x in L for m, r in zip(x, L[0]) for a, b in zip(rwmisc.m43(m), rwmisc.m43(r)))
    report['invbind_spread_ps2'] = spread(inv2s); report['invbind_spread_psp'] = spread(inv1s)
    # the PSP atomics' palettes must be one (the driver corrects any of them the same way): their inverse binds equal
    if report['invbind_spread_psp'] > 1e-3: raise Fail('the PSP geometries have different inverse binds (%.3f): one correction can not serve them' % report['invbind_spread_psp'])
    inv2 = [rwmisc.m43(m) for m in inv2s[0]]; inv1 = [rwmisc.m43(m) for m in inv1s[0]]
    i2 = {n[0]: k for k, n in enumerate(n2)}
    corr = []; bind1 = []
    for k, n in enumerate(n1):
        b1 = rwmisc.inv(inv1[k]); bind1.append(b1)
        corr.append(rwmisc.mul(inv2[i2[n[0]]], b1) if n[0] in i2 else list(rwmisc.IDENT))
    report['corr_max_offset'] = max(abs(c[i]) for c in corr for i in (9, 10, 11))
    # extra bones: slot, parent slot, PS2 inverse bind, rest local pose
    ex = []
    for i in extra:
        p = par2[i]
        if p < 0: raise Fail('an extra root bone')
        local = rwmisc.mul(rwmisc.inv(inv2[i]), inv2[p])
        q = rwmisc.quat_of(local)
        back = rwmisc.key_local(q, local[9:12])
        err = max(abs(a - b) for a, b in zip(back[:9], local[:9]))
        report['extra_rest_err'] = max(report.get('extra_rest_err', 0.0), err)
        ex.append({'node': i, 'slot': bmap[i], 'parent': bmap[p], 'inv': inv2[i], 'q': q, 'p': tuple(local[9:12])})
    # vertices
    B = Builder(); face = {}   # face: (geometry index, vertex) -> builder vertex
    geoms = c2['clump']['geoms']; mats_tex = set()
    fid = frame_ids(d2, c2)
    for gi, g in enumerate(geoms):
        if not g.get('skin'):
            # a rigid atomic of the skinned clump (a hat, a lamp...): on the bone of its frame (or the nearest frame up
            # with a HAnim id), its vertices put in the bone's bind space: v x frame-to-bone (rest) x bind
            atoms = [a for a in c2['clump']['atoms'] if a['geom'] == gi]
            if len(atoms) != 1 or not g['native']: raise Fail('geometry %d without a skin, %d atomics' % (gi, len(atoms)))
            f = atoms[0]['frame']; chain = list(rwmisc.IDENT)
            while f >= 0 and fid.get(f) not in i2:
                fr = c2['clump']['frames'][f]; chain = rwmisc.mul(chain, list(fr['rot']) + list(fr['pos'])); f = fr['parent']
            if f < 0: raise Fail('geometry %d: no bone above its frame' % gi)
            node = i2[fid[f]]; m = rwmisc.mul(chain, rwmisc.inv(inv2[node]))
            for tex, seq in decode_native(d2, g, None, rigid_m=m, report=report):
                if not tex: report['untextured_tris_dropped'] = report.get('untextured_tris_dropped', 0) + real_tris(seq); continue
                seq = [(p, n, uv, col, [(bmap[node], 1.0)]) for p, n, uv, col, _ in seq]
                idx = [B.add(v_norm(v)) for v in seq]
                B.tris.setdefault(tex, []).extend(strip_tris(idx)); mats_tex.add(tex)
            report.setdefault('rigid_parts', []).append((gi, fid[f]))
            continue
        if g['native']:
            for tex, seq in decode_native(d2, g, bmap, report=report):
                if not tex: report['untextured_tris_dropped'] = report.get('untextured_tris_dropped', 0) + real_tris(seq); continue
                idx = [B.add(v_norm(v)) for v in seq]
                B.tris.setdefault(tex, []).extend(strip_tris(idx)); mats_tex.add(tex)
        else:
            bi_, bw_ = rwmisc.plain_skin_vertices(d2, g)
            verts = []
            for k in range(g['nvert']):
                wi = [(bmap[bi_[k][j]], bw_[k][j]) for j in range(4) if bw_[k][j] > 0]
                col = tuple(g['prelit'][k]) if 'prelit' in g else (128, 128, 128, 128)
                verts.append((g['pos'][k], g['nrm'][k] if g['nrm'] else (0, 0, 1), g['uv'][0][k], col, wi))
            vidx = [B.add(v_norm(v)) for v in verts]
            for k, v in enumerate(vidx): face[(gi, k)] = v
            for m in g['meshes']:
                tex = g['mats'][m['mat']]['tex']
                if not tex: report['untextured_tris_dropped'] = report.get('untextured_tris_dropped', 0) + (len(strip_tris(list(m['idx']))) if g['strip'] else len(m['idx']) // 3); continue
                mats_tex.add(tex); idx = [vidx[i] for i in m['idx']]
                B.tris.setdefault(tex, []).extend(strip_tris(idx) if g['strip'] else [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)])
    report['tris'] = sum(len(t) for t in B.tris.values()); report['tris_geometry'] = sum(g['ntri'] for g in geoms)
    report['verts'] = len(B.verts); report['verts_geometry'] = sum(g['nvert'] for g in geoms)
    used_slots = {bn for v in B.verts for bn, w in v[4]}
    report['bones_used'] = len(used_slots)
    report['bones_unmapped'] = sorted(s for s in used_slots if s >= len(n1) + len(ex))
    report['weights_sum_err'] = max(abs(sum(w for _, w in v[4]) - 1.0) for v in B.verts)
    # morphs (the plain geometries' DMorph targets)
    psp_names = psp_morph_names(d1, c1); slot_of = {}
    for k, n in enumerate(psp_names): slot_of.setdefault(morph_key(n), k)
    morphs = []
    for gi, g in enumerate(geoms):
        if g['native']: continue
        gp, gs = rwmisc.geometry_chunks(d2, c2['at'])[gi]
        mp, ms = rwmisc.ext_chunk(d2, gp, gs, 0x122)
        if mp is None: continue
        for t in rwmisc.dmorph_targets(d2, mp):
            vs = rwmisc.dmorph_vertices(t, g['nvert'])
            ent = []
            for j, fv in enumerate(vs):
                dp = t['pos'][j] if t['pos'] else (0.0, 0.0, 0.0); dn = t['nrm'][j] if t['nrm'] else (0.0, 0.0, 0.0)
                ent.append((face[(gi, fv)], tuple(dp), tuple(dn)))
            morphs.append({'name': t['name'], 'slot': slot_of.get(morph_key(t['name']), -1), 'entries': ent})
    report['morphs'] = [(m['name'], m['slot']) for m in morphs]; report['psp_morphs'] = psp_names
    return {'rigid': False, 'nbones': len(n1), 'corr': corr, 'bind': bind1, 'extra': ex, 'verts': B.verts, 'tris': B.tris,
            'morphs': morphs, 'n2': n2, 'n1': n1, 'par2': par2, 'bmap': bmap, 'mat_textures': sorted(t for t in mats_tex if t)}


def convert_rigid(d2, c2, d1, c1, report):
    """a rigid item: one PSP atomic; every PS2 atomic's vertices into that atomic's frame space"""
    a1 = c1['clump']['atoms']
    if len(a1) != 1: raise Fail('rigid: %d PSP atomics' % len(a1))
    L1 = rwmisc.frame_ltms(c1['clump']); L2 = rwmisc.frame_ltms(c2['clump'])
    to_psp = rwmisc.inv(L1[a1[0]['frame']])
    B = Builder(); mats_tex = set(); geoms = c2['clump']['geoms']
    for a in c2['clump']['atoms']:
        g = geoms[a['geom']]
        if g.get('skin') or not g['native']: raise Fail('rigid: a skinned or plain PS2 geometry')
        m = rwmisc.mul(L2[a['frame']], to_psp)
        for tex, seq in decode_native(d2, g, None, rigid_m=m, report=report):
            if not tex: report['untextured_tris_dropped'] = report.get('untextured_tris_dropped', 0) + real_tris(seq); continue
            idx = [B.add(v_norm(v)) for v in seq]
            B.tris.setdefault(tex, []).extend(strip_tris(idx)); mats_tex.add(tex)
    report['tris'] = sum(len(t) for t in B.tris.values()); report['tris_geometry'] = sum(geoms[a['geom']]['ntri'] for a in c2['clump']['atoms'])
    report['verts'] = len(B.verts); report['verts_geometry'] = sum(geoms[a['geom']]['nvert'] for a in c2['clump']['atoms'])
    # check: the PS2 vertices' bounding box against the PSP geometry's bounding sphere (the same space)
    gp, gs = rwmisc.geometry_chunks(d1, c1['at'])[a1[0]['geom']]
    sph = rwmisc.sphere(d1, gp, gs)
    lo = [min(v[0][k] for v in B.verts) for k in range(3)]; hi = [max(v[0][k] for v in B.verts) for k in range(3)]
    ctr = [(lo[k] + hi[k]) / 2 for k in range(3)]
    if sph:
        far = max(sum((v[0][k] - sph[k]) ** 2 for k in range(3)) ** 0.5 for v in B.verts)
        report['psp_sphere'] = tuple(round(x, 4) for x in sph); report['ps2_box_centre'] = tuple(round(x, 4) for x in ctr)
        report['ps2_farthest_from_psp_centre'] = round(far, 4)
    return {'rigid': True, 'nbones': 0, 'corr': [], 'bind': [], 'extra': [], 'verts': B.verts, 'tris': B.tris, 'morphs': [],
            'mat_textures': sorted(t for t in mats_tex if t)}


def psp_spheres(d1, c1):
    """the PSP clump's geometries' bounding spheres (model space at the bind pose): [(x, y, z, r)]"""
    out = []
    for gp, gs in rwmisc.geometry_chunks(d1, c1['at']):
        s = rwmisc.sphere(d1, gp, gs)
        if s and s[3] > 0: out.append(s)
    return out


def outside(points, spheres):
    """how far the farthest point is outside every sphere (0 = all inside one of them)"""
    if not spheres: return None
    worst = 0.0
    for p in points:
        o = min(((p[0] - s[0]) ** 2 + (p[1] - s[1]) ** 2 + (p[2] - s[2]) ** 2) ** 0.5 - s[3] for s in spheres)
        worst = max(worst, o)
    return worst


def bind_pose_check(M, d2, c2):
    """the PS2 model at the PSP skeleton's bind pose (palette = identity, the Vita's bones = the corrections): how far
    each vertex lands from where it is at the PS2 bind pose (0 = the bind poses agree; a wrong bone map shows as
    big moves). -> (mean, max) distance, in the model's units"""
    if M['rigid']: return 0.0, 0.0
    pal = list(M['corr'])
    # extra bones at rest: world = rest local x parent's world (the PSP parent's world = its bind), palette = inv x world
    world = {k: M['bind'][k] for k in range(M['nbones'])}
    for e in M['extra']:
        w = rwmisc.mul(rwmisc.key_local(e['q'], e['p']), world[e['parent']])
        world[e['slot']] = w; pal.append(rwmisc.mul(e['inv'], w))
    tot = 0.0; mx = 0.0; M['moved'] = []
    for v in M['verts']:
        p = v[0]; acc = [0.0, 0.0, 0.0]
        for bn, w in v[4]:
            q = rwmisc.xform(p, pal[bn])
            for k in range(3): acc[k] += w * q[k]
        dd = sum((acc[k] - p[k]) ** 2 for k in range(3)) ** 0.5; M['moved'].append(acc)
        tot += dd; mx = max(mx, dd)
    return tot / max(1, len(M['verts'])), mx
