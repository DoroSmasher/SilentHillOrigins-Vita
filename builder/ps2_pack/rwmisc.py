"""RenderWare 3.7 helpers for the PS2 pack (offline, standard library only): HAnim nodes and their parents, skins'
inverse bind matrices (PS2 native, PSP native, plain), DMorph targets, Climax animations (PS2 0x1103, PSP 0x1101),
clumps of a package, frames, bounding spheres, affine matrix maths (RenderWare: rows right / up / at / pos, a point is
a row vector). Taken from builder/ps2_travis (hanim.py, dmorph.py, anims.py, export.py) and the 2026-11-30 inventory
(tmp/ps2chars/tools: rwps2.py, scan.py, bones.py), made into functions of (bytes, offset)."""
import struct, math
import rwps2

STAMP = 0x1C020065


# ---------------- chunks, clumps ----------------
def okv(v): return (v >> 16) == 0x1C02


def find_chunks(d, typ):
    """every chunk of type typ whose first child is a struct (as scan.py finds them): (offset, size)"""
    pat = struct.pack('<I', typ); i = 0; out = []
    while True:
        i = d.find(pat, i)
        if i < 0 or i + 24 > len(d): return out
        t, s, v = struct.unpack_from('<III', d, i)
        if okv(v) and i + 12 + s <= len(d):
            t2, s2, v2 = struct.unpack_from('<III', d, i + 12)
            if t2 == 1 and v2 == v and s2 <= s:
                out.append((i, s)); i += 12 + s; continue
        i += 1


def hanim(b, off):
    """the clump's HAnim node lists: [(frame index, hierarchy id, [(node id, index, flags)])]"""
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


def skeleton(b, off):
    """the clump's skeleton: node ids in order (the skin's bone k = node k), or [] when it has none"""
    h = [x for x in hanim(b, off) if x[2]]
    return h[0][2] if h else []


def parents(nodes):
    """RW HAnim flags: 1 = POP (last child), 2 = PUSH (more siblings follow); -> parent node index per node"""
    par = []; stack = []; cur = -1
    for i, (nid, idx, fl) in enumerate(nodes):
        par.append(cur)
        if fl & 2: stack.append(cur)
        cur = i
        if fl & 1: cur = stack.pop() if stack else -1
    return par


def clumps(d):
    """the package's clumps: [{'at', 'clump' (rwps2.read_clump), 'nodes', 'skinned', 'textured', 'tris'}]"""
    out = []
    for i, s in find_chunks(d, 0x10):
        try: c = rwps2.read_clump(d, i)
        except Exception: continue
        nodes = skeleton(d, i)
        out.append({'at': i, 'clump': c, 'nodes': len(nodes), 'skinned': any(g.get('skin') for g in c['geoms']),
                    'textured': any(m['tex'] for g in c['geoms'] for m in g['mats']), 'tris': sum(g['ntri'] for g in c['geoms'])})
    return out


def main_clump(d, skinned=True):
    """the model's clump as the inventory picked it (report_chars.main_clump): the first skinned clump with HAnim
    nodes and textures (characters); skinned=False: the first textured clump (rigid items)"""
    cs = clumps(d)
    if skinned:
        sk = [c for c in cs if c['nodes'] >= 2 and c['skinned']]
        tex = [c for c in sk if c['textured']]
        r = (tex or sk)
    else:
        r = [c for c in cs if c['textured']]
    return r[0] if r else None


def geometry_chunks(b, off):
    """(data offset, size) of each geometry chunk of the clump at off, in order"""
    t, s, v = struct.unpack_from('<III', b, off)
    gl, gls = rwps2.one(b, off + 12, off + 12 + s, 0x1A)
    return rwps2.find(b, gl, gl + gls, 0x0F)


def ext_chunk(b, gp, gs, typ):
    ep, es = rwps2.one(b, gp, gp + gs, 0x03)
    if ep is None: return None, 0
    return rwps2.one(b, ep, ep + es, typ)


def clump_texture_users(d):
    """cam6: every clump of a package, lightly (no meshes decoded): per geometry its material texture names and its
    skin's bone count (0 = no skin) -> [(set of names, [(name, bones)])]"""
    out = []
    for at, s in find_chunks(d, 0x10):
        uses = []; names = set()
        try:
            for gp, gs in geometry_chunks(d, at):
                sp, _ = rwps2.one(d, gp, gp + gs, 0x01)
                native = bool(struct.unpack_from('<I', d, sp)[0] & 0x01000000)
                sk, sks = ext_chunk(d, gp, gs, 0x116)
                bones = 0
                if sk is not None:
                    t0, s0, v0 = struct.unpack_from('<III', d, sk)
                    q = sk + 12 if t0 == 1 and okv(v0) else sk
                    bones = d[q + 4] if native else d[q]
                ml, mls = rwps2.one(d, gp, gp + gs, 0x08)
                if ml is None: continue
                for mp, ms in rwps2.find(d, ml, ml + mls, 0x07):
                    tp, ts = rwps2.one(d, mp, mp + ms, 0x06)
                    if tp is None: continue
                    nm = [d[q:q + n].split(bytes(1))[0].decode('latin1').lower() for q, n in rwps2.find(d, tp, tp + ts, 0x02)]
                    if nm and nm[0]: uses.append((nm[0], bones)); names.add(nm[0])
        except (struct.error, IndexError, TypeError):
            continue
        out.append((names, uses))
    return out


def env_map_textures(b, off):
    """cam5: the textures of the clump's materials with a MatFX environment map (material extension 0x120, effect 2):
    on the PS2 their alpha is the reflection's mask (PS2 RenderWare MatFX), the material is drawn opaque"""
    out = set()
    for gp, gs in geometry_chunks(b, off):
        ml, mls = rwps2.one(b, gp, gp + gs, 0x08)
        if ml is None: continue
        for mp, ms in rwps2.find(b, ml, ml + mls, 0x07):
            tp, ts = rwps2.one(b, mp, mp + ms, 0x06)
            names = [b[q:q + n].split(b'\0')[0].decode('latin1') for q, n in rwps2.find(b, tp, tp + ts, 0x02)] if tp else []
            ex = [x for x in rwps2.chunks(b, mp, mp + ms) if x[0] == 0x03]
            for t, q, s in (rwps2.chunks(b, ex[-1][1], ex[-1][1] + ex[-1][2]) if ex else []):
                if t == 0x120 and s >= 8 and 2 in struct.unpack_from('<2I', b, q) and names: out.add(names[0])
    return out


def sphere(b, gp, gs):
    """a native geometry's bounding sphere (x, y, z, r): its morph target 0 right after the struct's 16 bytes"""
    sp, ss = rwps2.one(b, gp, gp + gs, 0x01)
    fmt = struct.unpack_from('<I', b, sp)[0]
    if not fmt & 0x01000000: return None
    return struct.unpack_from('<4f', b, sp + 16)


# ---------------- skins ----------------
def inverse_binds(b, off, ps2):
    """per geometry of the clump: its skin's inverse bind matrices (16 floats each) or None. PS2 native: platform,
    bones, used, max weights, used list, matrices (rwps2.read_skin); PSP native (platform 0xA): platform, bones,
    used, max weights, pad, then the matrices right away (w column 0); plain: after the vertices' indices and
    weights (export.py read the PSP Travis's face this way)."""
    out = []
    for gp, gs in geometry_chunks(b, off):
        g = rwps2.read_geometry(b, gp, gs)
        sk, sks = ext_chunk(b, gp, gs, 0x116)
        if sk is None: out.append(None); continue
        t0, s0, v0 = struct.unpack_from('<III', b, sk)
        sp = sk + 12 if t0 == 1 and okv(v0) else sk
        if g['native']:
            plat = struct.unpack_from('<I', b, sp)[0]
            nb, nu, mw, _ = b[sp + 4:sp + 8]
            if ps2:
                o = sp + 8 + nu
            else:
                if plat != 0xA: raise ValueError('PSP skin platform %x' % plat)
                o = sp + 8
            out.append([struct.unpack_from('<16f', b, o + 64 * k) for k in range(nb)])
        else:
            nb, nu, mw, _ = b[sp:sp + 4]; nv = g['nvert']
            o = sp + 4 + nu + nv * 20
            out.append([struct.unpack_from('<16f', b, o + 64 * k) for k in range(nb)])
    return out


def plain_skin_vertices(b, g):
    """a plain geometry's per vertex bone indices (4 bytes) and weights (4 floats)"""
    o = g['skin']['at']; nv = g['nvert']
    bi = [b[o + 4 * k:o + 4 * k + 4] for k in range(nv)]; o += 4 * nv
    bw = [struct.unpack_from('<4f', b, o + 16 * k) for k in range(nv)]
    return bi, bw


# ---------------- DMorph (0x122) ----------------
def dmorph_targets(b, at):
    """RW DMorph geometry data (as the game reads it, 089478D4): u32 count; per target: u32 name length, name, u32
    flags (2 positions, 0x10 normals, 8 colours, 4 uv), u32 ?, u32 rle bytes, u32 vertex count, rle, the deltas by
    flags, the bounding sphere (16 bytes)"""
    o = at; n = struct.unpack_from('<I', b, o)[0]; o += 4; out = []
    for k in range(n):
        ln = struct.unpack_from('<I', b, o)[0]; o += 4
        name = b[o:o + ln].split(b'\0')[0].decode('latin1'); o += ln
        fl, x, rl, nv = struct.unpack_from('<4I', b, o); o += 16
        rle = b[o:o + rl]; o += rl
        pos = nrm = None
        if nv:
            if fl & 2: pos = [struct.unpack_from('<3f', b, o + 12 * i) for i in range(nv)]; o += 12 * nv
            if fl & 0x10: nrm = [struct.unpack_from('<3f', b, o + 12 * i) for i in range(nv)]; o += 12 * nv
            if fl & 8: o += 4 * nv
            if fl & 4: o += 8 * nv
        o += 16
        out.append({'name': name, 'flags': fl, 'rle': rle, 'nv': nv, 'pos': pos, 'nrm': nrm})
    return out


def dmorph_vertices(t, nv):
    """the geometry vertices a target moves, in its delta order (the RLE: 0x80 = a run of moved vertices)"""
    r = t['rle']
    if sum(x & 0x7F for x in r) != nv: raise ValueError('dmorph rle does not cover the geometry')
    verts = []; k = 0
    for x in r:
        if x & 0x80: verts += range(k, k + (x & 0x7F))
        k += x & 0x7F
    if len(verts) != t['nv']: raise ValueError('dmorph rle count')
    return verts


# ---------------- animations ----------------
def anim_chunks(b):
    out = []; i = 0
    while True:
        i = b.find(struct.pack('<I', STAMP), i + 1)
        if i < 0: break
        if i < 8: continue
        t, s = struct.unpack_from('<II', b, i - 8)
        if t == 0x1B and i + 24 <= len(b):
            ver, typ, nfr, flags, dur = struct.unpack_from('<iiiif', b, i + 4)
            out.append({'at': i + 4, 'size': s, 'type': typ, 'nfr': nfr, 'flags': flags, 'dur': dur})
    return out


def climax_keys(b, a):
    """PS2 type 0x1103 (Psycrow101 Blender-3D-RW-Anm-plugin vendors/climax.py): 24 bytes position offset / scale,
    (prev u32, time f32) a key, then 12 bytes a key (12-bit quaternion x4, u16 position x3)"""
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


def psp_anim_nodes(b, a):
    """PSP type 0x1101: u32 size, then the node count (anim_native.inc)"""
    return struct.unpack_from('<I', b, a['at'] + 24)[0]


# ---------------- matrices (affine, 4 rows of 3: right, up, at, pos; row vectors) ----------------
def m43(m16):
    return [m16[0], m16[1], m16[2], m16[4], m16[5], m16[6], m16[8], m16[9], m16[10], m16[12], m16[13], m16[14]]


def mul(a, b):
    """a x b (row vectors: a first)"""
    r = []
    for i in range(4):
        x, y, z = a[3 * i], a[3 * i + 1], a[3 * i + 2]
        for c in range(3):
            r.append(x * b[c] + y * b[3 + c] + z * b[6 + c] + (b[9 + c] if i == 3 else 0.0))
    return r


def inv(m):
    a, b, c, d, e, f, g, h, i = m[:9]
    A = e * i - f * h; B = f * g - d * i; C = d * h - e * g
    det = a * A + b * B + c * C
    if abs(det) < 1e-12: raise ValueError('singular matrix')
    s = 1.0 / det
    o = [A * s, (c * h - b * i) * s, (b * f - c * e) * s,
         B * s, (a * i - c * g) * s, (c * d - a * f) * s,
         C * s, (b * g - a * h) * s, (a * e - b * d) * s]
    x, y, z = m[9:12]
    o += [-(x * o[k] + y * o[3 + k] + z * o[6 + k]) for k in range(3)]
    return o


IDENT = [1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0, 0, 0, 0]


def xform(p, m):
    return (p[0] * m[0] + p[1] * m[3] + p[2] * m[6] + m[9], p[0] * m[1] + p[1] * m[4] + p[2] * m[7] + m[10],
            p[0] * m[2] + p[1] * m[5] + p[2] * m[8] + m[11])


def xdir(n, m):
    return (n[0] * m[0] + n[1] * m[3] + n[2] * m[6], n[0] * m[1] + n[1] * m[4] + n[2] * m[7], n[0] * m[2] + n[1] * m[5] + n[2] * m[8])


def key_local(q, p):
    """vrw_own.c key_local: quaternion (w, x, y, z) and position -> the local matrix"""
    w, x, y, z = q
    return [1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y),
            2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
            2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), p[0], p[1], p[2]]


def quat_of(m):
    """the inverse of key_local's rotation (orthonormalised first): (w, x, y, z)"""
    # orthonormalise the rows (bind matrices carry float noise)
    r = [list(m[0:3]), list(m[3:6]), list(m[6:9])]
    for i in range(3):
        for j in range(i):
            d = sum(r[i][k] * r[j][k] for k in range(3)); r[i] = [r[i][k] - d * r[j][k] for k in range(3)]
        l = math.sqrt(sum(x * x for x in r[i])) or 1.0; r[i] = [x / l for x in r[i]]
    a = r  # a[row][col] = key_local's o[3 row + col]
    tr = a[0][0] + a[1][1] + a[2][2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2; w = 0.25 * s
        x = (a[1][2] - a[2][1]) / s; y = (a[2][0] - a[0][2]) / s; z = (a[0][1] - a[1][0]) / s
    elif a[0][0] > a[1][1] and a[0][0] > a[2][2]:
        s = math.sqrt(1.0 + a[0][0] - a[1][1] - a[2][2]) * 2; x = 0.25 * s
        w = (a[1][2] - a[2][1]) / s; y = (a[0][1] + a[1][0]) / s; z = (a[0][2] + a[2][0]) / s
    elif a[1][1] > a[2][2]:
        s = math.sqrt(1.0 + a[1][1] - a[0][0] - a[2][2]) * 2; y = 0.25 * s
        w = (a[2][0] - a[0][2]) / s; x = (a[0][1] + a[1][0]) / s; z = (a[1][2] + a[2][1]) / s
    else:
        s = math.sqrt(1.0 + a[2][2] - a[0][0] - a[1][1]) * 2; z = 0.25 * s
        w = (a[0][1] - a[1][0]) / s; x = (a[0][2] + a[2][0]) / s; y = (a[1][2] + a[2][1]) / s
    n = math.sqrt(w * w + x * x + y * y + z * z) or 1.0
    return (w / n, x / n, y / n, z / n)


def frame_ltms(c):
    """the clump's frames' matrices in the clump's space (its root frame = identity space)"""
    F = c['frames']; out = [None] * len(F)
    for k, f in enumerate(F):
        loc = list(f['rot']) + list(f['pos'])
        out[k] = loc if f['parent'] < 0 else mul(loc, out[f['parent']])
    return out
