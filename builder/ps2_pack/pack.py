"""The PS2 pack: ux0:data/sho_native/ps2/ps2pack.bin, read by the Vita driver (vrw/vrw_own.c). Little endian.

Container ('SHP1', version 1):
  header 48 bytes: 'SHP1', u32 version 1, nmodels, nnames, nclaims, dir_off, names_off, claims_off, strings_off,
                   strings_bytes, index_bytes (the part read at start: everything before the first model), file_bytes
  dir: nmodels x 32 bytes { u32 key (string offset: the game's package names, ';'-separated), flags (1 rigid, 2 the player's: no flashlight shadow),
                            psp_bones (the game's palette size this model replaces; 0 rigid), blob_off, blob_bytes,
                            gpu_bytes (what it takes loaded), claim_first, claim_count }
  names: nnames x 32 bytes, the PSP texture names (lowercase, NUL padded) of the meshes the models replace
  claims: nclaims x u16 name index (a model's claims: its PSP meshes' textures); + 0x8000: the name is on a rigid PSP
          part of the skinned model (a costume's torch: such a mesh draws nothing while the model is drawn as ours); + 0x4000
          (cam6): the name is decisive: no other PSP clump of that skin size draws it (make_ps2_pack.decisive_names); a
          mesh with a shared name follows the model drawn at the same place
  strings: NUL-terminated
  model blobs, 16-byte aligned.
A texture name may be claimed by several models (a costume's shared Travis_Torch, nurse_08): the driver picks among
them by the palette size, then by the model whose own (single-claim) texture the game loaded last.

Model blob ('SHM5', version 6 (cam5; 5 = the same with 68-byte rigid vertices, refused for rigid models); travis.bin's version 4 layout with paletted textures, a rest pose per extra bone,
flags):
  header 48 bytes: 'SHM5', u32 6, nbones, ntex, npieces, nverts, nidx, nextra, nanims, flags (1 rigid, 2 player), part_root
                   (the node a part animation starts at; Travis 12), reserved
  nbones x 12 f32: correction (rows right, up, at, pos) = invbind_ps2 x inverse(invbind_psp)
  nbones x 12 f32: the PSP bind matrix (inverse of its inverse bind)
  nextra x { u32 slot, u32 parent slot, 12 f32 the PS2 inverse bind, 4 f32 rest q (w x y z), 3 f32 rest p }  (84 bytes)
  ntex x { u16 w, u16 h, u8 depth (4, 8, 32), u8 flags (1 cut-out), u16 0, palette (depth 4: 16 x RGBA,
           8: 256 x RGBA), texels (rows packed; depth 4 two a byte, the first in the low nibble), padding to 4 }
  npieces x { u32 tex, first_vertex, nverts, first_index, nidx, nb; u16 bone[8] }
  nverts x vrw_msvtx { f32 x, y, z, u, v; u8 rgba[4]; f32 n[3]; f32 w[8] } (68 bytes; w: the piece's bones); a rigid
           model: vrw_mvtx { f32 x, y, z, u, v; u8 rgba[4]; f32 n[3] } (36 bytes, the driver's unskinned layout)
  nidx x u16 (from the piece's first vertex); padding to 4
  nanims x { u32 frames, f32 game duration, f32 duration, i32 ps2 + 1, u32 layer; nextra x u32 key count;
             keys (t, q w x y z, p x y z);
             version 7 only: u32 weight tracks (0, or at most the target count: track k drives morph target k, the
             cutscene's PS2 face animation), their key counts, keys (t, w) }
  Version 7 (2026-11-30, the cutscene characters) = version 6 + the weight tracks; written only for a model whose
  animations carry them, every other model stays version 6 (the same bytes as before).
  morphs: u32 first vertex, vertex count, target count; per target i32 the game's weight slot (-1 none), u32
          entries, entries x (u32 vertex, f32 dpos[3], dnormal[3])"""
import struct

VTX = 68
VTX_RIGID = 36
PIECE = 40
EXTRA = 84
OWN_TEXTURES = 64
OWN_PIECES = 128
OWN_BONES = 64
OWN_EXTRA = 48   # the cutscene characters: Lisa +25, Dahlia +22, Alessa +21, + their arm overrides (vrw_own.c OWN_EXTRA)
OWN_ANIMS = 256
OWN_MORPHS = 16
OWN_WEIGHTS = 8
NAME_BYTES = 32


def pieces(M, face_first=False):
    """export.pieces: per texture, triangles into pieces of at most 8 bones (greedy, the smallest union).
    face_first (the cutscene characters): the triangles of the face's morph vertices in their own pieces, first: the
    Vita's face copy (the vertex range of the pieces holding morph vertices, x OWN_RING + 2) stays the face's size
    (Lisa: 2913 -> 571 vertices). Off for the other models: their bytes stay as they were."""
    V = M['verts']; out = []
    if face_first:
        fv = {bv for m in M.get('morphs', []) for bv, dp, dn in m['entries']}
        groups = [(0, tex, [t for t in tris if any(i in fv for i in t)]) for tex, tris in M['tris'].items()]
        groups += [(1, tex, [t for t in tris if not any(i in fv for i in t)]) for tex, tris in M['tris'].items()]
    else: groups = [(0, tex, tris) for tex, tris in M['tris'].items()]
    for _, tex, tris in groups:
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


def tex_bytes(t, cut):
    w, h, dep = t['w'], t['h'], t['depth']
    import ps2tex
    b = struct.pack('<HHBBH', w, h, dep, 1 if cut else 0, 0)
    if dep in (4, 8): b += t['palette']
    b += ps2tex.packed_texels(t)
    while len(b) % 4: b += b'\0'
    return b


def write_model(M, textures, anims, part_root=0, player=False, face_first=False):
    """M: model.convert_*; textures: {name: (texture, cutout)} -> (blob bytes, stats)"""
    V = M['verts']
    texnames = [n for n in M['tris'] if n in textures]
    if len(texnames) != len(M['tris']): raise ValueError('a texture is missing: %s' % [n for n in M['tris'] if n not in textures])
    texid = {n: i for i, n in enumerate(texnames)}
    P = pieces(M, face_first)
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
                    if M['rigid']: vbytes += struct.pack('<5f4B3f', pos[0], pos[1], pos[2], uv[0], uv[1], 255, 255, 255, 255, nr[0], nr[1], nr[2])
                    else: vbytes += struct.pack('<5f4B3f8f', pos[0], pos[1], pos[2], uv[0], uv[1], 255, 255, 255, 255, nr[0], nr[1], nr[2], *w)
                idx.append(local[i])
        if len(local) > 65536: raise ValueError('a piece of more than 65536 vertices')
        for i, l in local.items(): outmap.setdefault(i, []).append(nv + l)
        head += struct.pack('<6I8H', texid[p['tex']], nv, len(local), ni, len(idx), len(bones), *(bones + [0] * (8 - len(bones))))
        ibytes += struct.pack('<%dH' % len(idx), *idx)
        pstarts.append((nv, len(local)))
        nv += len(local); ni += len(idx)
    ex = M['extra']; nb = M['nbones']
    nov = M.get('n_override', 0)   # arms: the first nov entries pose main bones (version 8)
    if nb + len(ex) - nov > OWN_BONES or len(ex) > OWN_EXTRA or len(texnames) > OWN_TEXTURES or len(P) > OWN_PIECES or len(anims) > OWN_ANIMS:
        raise ValueError('over the driver limits: bones %d+%d textures %d pieces %d anims %d' % (nb, len(ex), len(texnames), len(P), len(anims)))
    ver = 7 if any('weights' in a for a in anims) else 6   # v7: per animation the face's weight tracks (the cutscene characters)
    if nov: ver = 8   # v8 = v7 + header word 11: the number of override entries at the start of the extra list
    out = bytearray(b'SHM5') + struct.pack('<11I', ver, nb, len(texnames), len(P), nv, ni, len(ex), len(anims), (1 if M['rigid'] else 0) | (2 if player else 0), part_root, nov)
    for c in M['corr']: out += struct.pack('<12f', *c)
    for m in M['bind']: out += struct.pack('<12f', *m)
    for e in ex: out += struct.pack('<2I12f4f3f', e['slot'], e['parent'], *e['inv'], *e['q'], *e['p'])
    texb = 0
    for n in texnames:
        t, cut = textures[n]; b = tex_bytes(t, cut); out += b; texb += len(b)
    out += head + vbytes + ibytes
    while len(out) % 4: out += b'\0'
    for a in anims:
        out += struct.pack('<IffiI', a['psp_nfr'], a['psp_dur'], a['dur'], a['ps2'] + 1, a['layer'])
        out += struct.pack('<%dI' % len(a['tracks']), *[len(t) for t in a['tracks']])
        for t in a['tracks']:
            for tt, q, p in t: out += struct.pack('<8f', tt, *q, *p)
        if ver >= 7:   # u32 weight tracks (0, or <= the model's target count: track k drives target k), key counts, keys (t, w)
            W = a.get('weights') or []
            out += struct.pack('<I', len(W)) + struct.pack('<%dI' % len(W), *[len(w) for w in W])
            for w in W:
                for tt, x in w: out += struct.pack('<2f', tt, x)
    # morphs: the output vertices of the face's vertices, the range of the pieces they are in
    MM = []
    for m in M['morphs']:
        ent = {}
        for bv, dp, dn in m['entries']:
            for ov in outmap.get(bv, []):
                if ov not in ent: ent[ov] = (ov,) + tuple(dp) + tuple(dn)
        MM.append((m['slot'], m['name'], sorted(ent.values())))
    if len(MM) > OWN_MORPHS: raise ValueError('too many morph targets')
    used = sorted({e[0] for _, _, es in MM for e in es})
    if used:
        ps = [(o_, n_) for o_, n_ in pstarts if any(o_ <= u < o_ + n_ for u in used)]
        m0 = min(o_ for o_, n_ in ps); m1 = max(o_ + n_ for o_, n_ in ps)
    else: m0 = m1 = 0; MM = []
    out += struct.pack('<3I', m0, m1 - m0, len(MM))
    for slot, name, es in MM:
        out += struct.pack('<iI', slot, len(es))
        for e in es: out += struct.pack('<I6f', *e)
    while len(out) % 16: out += b'\0'
    vb = nv * (VTX_RIGID if M['rigid'] else VTX) + ni * 2
    face = (m1 - m0) * VTX * 6 if MM else 0   # vrw_own.c: OWN_RING = 4 GPU copies + 2 host copies
    host = len(out) - 48 - (vb)               # what the CPU keeps (animations, morphs; textures are freed after upload)
    stats = {'bytes': len(out), 'out_verts': nv, 'indices': ni, 'pieces': len(P), 'ntextures': len(texnames), 'tex_bytes': texb,
             'gpu_bytes': vb + texb + face, 'anims': len(anims), 'morph_targets': len(MM), 'morph_range': (m0, m1 - m0),
             'piece_bones_max': max(len(p['bones']) for p in P) if P else 0}
    return bytes(out), stats


def write_pack(models):
    """models: [{'keys': [package names], 'rigid', 'psp_bones', 'claims': [PSP texture names], 'blob', 'gpu_bytes'}]"""
    names = []; nid = {}
    for m in models:
        for c in m['claims']:
            k = c.lower()
            if len(k.encode('latin1')) >= NAME_BYTES: raise ValueError('texture name too long: ' + c)
            if k not in nid: nid[k] = len(names); names.append(k)
    strings = bytearray(); soff = []
    for m in models:
        soff.append(len(strings)); strings += (';'.join(m['keys'])).encode('latin1') + b'\0'
    while len(strings) % 4: strings += b'\0'
    claims = []; cfirst = []; ccount = []
    for m in models:
        parts = {c.lower() for c in m.get('parts', [])}; dec = {c.lower() for c in m.get('decisive', [])}
        ids = sorted({nid[c.lower()] | (0x8000 if c.lower() in parts else 0) | (0x4000 if c.lower() in dec else 0) for c in m['claims']})
        cfirst.append(len(claims)); ccount.append(len(ids)); claims += ids
    nm = len(models); hdr = 48
    dir_off = hdr; names_off = dir_off + 32 * nm; claims_off = names_off + NAME_BYTES * len(names)
    strings_off = claims_off + 2 * len(claims); strings_off = (strings_off + 3) & ~3
    index_bytes = (strings_off + len(strings) + 15) & ~15
    blobs = bytearray(); boff = []
    for m in models:
        boff.append(index_bytes + len(blobs)); blobs += m['blob']
        while len(blobs) % 16: blobs += b'\0'
    total = index_bytes + len(blobs)
    out = bytearray(b'SHP1') + struct.pack('<11I', 1, nm, len(names), len(claims), dir_off, names_off, claims_off, strings_off, len(strings), index_bytes, total)
    for k, m in enumerate(models):
        out += struct.pack('<8I', soff[k], (1 if m['rigid'] else 0) | (2 if m.get('player') else 0), m['psp_bones'], boff[k], len(m['blob']), m['gpu_bytes'], cfirst[k], ccount[k])
    for n in names: out += n.encode('latin1').ljust(NAME_BYTES, b'\0')
    out += struct.pack('<%dH' % len(claims), *claims)
    while len(out) < strings_off: out += b'\0'
    out += strings
    while len(out) < index_bytes: out += b'\0'
    out += blobs
    assert len(out) == total
    return bytes(out)


# ---------------- reading back (the checks the Vita loader makes, vrw_own.c) ----------------
def le32(b, o): return struct.unpack_from('<I', b, o)[0]


def read_pack(f):
    if f[:4] != b'SHP1' or le32(f, 4) != 1: raise ValueError('not a pack')
    nm, nn, nc, dir_off, names_off, claims_off, strings_off, sbytes, index_bytes, total = struct.unpack_from('<10I', f, 8)
    if total != len(f): raise ValueError('size')
    names = [f[names_off + NAME_BYTES * k:names_off + NAME_BYTES * (k + 1)].split(b'\0')[0].decode('latin1') for k in range(nn)]
    claims = struct.unpack_from('<%dH' % nc, f, claims_off)
    models = []
    for k in range(nm):
        key, flags, bones, boff, bbytes, gpu, cf, cn = struct.unpack_from('<8I', f, dir_off + 32 * k)
        if boff < index_bytes or boff + bbytes > total or cf + cn > nc: raise ValueError('directory entry %d' % k)
        keys = f[strings_off + key:f.index(b'\0', strings_off + key)].decode('latin1')
        models.append({'keys': keys, 'flags': flags, 'psp_bones': bones, 'blob': f[boff:boff + bbytes], 'gpu_bytes': gpu,
                       'claims': [names[c & 0x3FFF] for c in claims[cf:cf + cn]], 'parts': [names[c & 0x3FFF] for c in claims[cf:cf + cn] if c & 0x8000],
                       'decisive': [names[c & 0x3FFF] for c in claims[cf:cf + cn] if c & 0x4000]})
    return {'names': names, 'models': models, 'index_bytes': index_bytes}


def check_model(f):
    """the loader's checks (vrw_own.c model_parse) in Python -> summary dict; raises on a refusal"""
    if f[:4] != b'SHM5' or le32(f, 4) not in (6, 7, 8): raise ValueError('not a model (version 6, 7 or 8)')
    ver = le32(f, 4)
    nb, nt, np_, nv, ni, nf, na, flags, part_root, nov = struct.unpack_from('<10I', f, 8)
    if ver < 8: nov = 0
    if nov > nf or nb + nf - nov > OWN_BONES or nf > OWN_EXTRA or not nt or nt > OWN_TEXTURES or not np_ or np_ > OWN_PIECES or not nv or nv > 65536 * 4 or not ni or ni > 262144 * 2 or na > OWN_ANIMS:
        raise ValueError('bad counts')
    if (flags & 1) and (nb or nf or na): raise ValueError('rigid with bones')
    o = 48 + nb * 96
    for k in range(nf):
        slot, par = struct.unpack_from('<2I', f, o)
        if k < nov:   # arms: an override of a main bone, after its parent
            if slot >= nb or par >= slot: raise ValueError('override order')
        elif slot != nb + k - nov or par >= slot: raise ValueError('extra bone order')
        o += EXTRA
    tex = []
    for t in range(nt):
        w, h, dep, fl, _ = struct.unpack_from('<HHBBH', f, o); o += 8
        if not w or not h or w > 1024 or h > 1024 or dep not in (4, 8, 32): raise ValueError('texture %d' % t)
        pal = 64 if dep == 4 else 1024 if dep == 8 else 0
        tb = ((w + 1) // 2) * h if dep == 4 else w * h if dep == 8 else 4 * w * h
        o += pal + tb; o = (o + 3) & ~3
        tex.append((w, h, dep, fl))
    if o + np_ * PIECE > len(f): raise ValueError('pieces')
    P = []
    for p in range(np_):
        tx, fv, pv, fi, pn, pb = struct.unpack_from('<6I', f, o); bones = struct.unpack_from('<8H', f, o + 24); o += PIECE
        if tx >= nt or pb > 8 or fv + pv > nv or fi + pn > ni or pn % 3: raise ValueError('piece %d' % p)
        if any(bones[k] >= nb + nf - nov for k in range(pb)): raise ValueError('piece %d bone' % p)
        P.append((tx, fv, pv, fi, pn, pb))
    vo = o; o += nv * (VTX_RIGID if flags & 1 else VTX)
    idx = struct.unpack_from('<%dH' % ni, f, o); o += ni * 2; o = (o + 3) & ~3
    for tx, fv, pv, fi, pn, pb in P:
        if max(idx[fi:fi + pn]) >= pv: raise ValueError('index outside its piece')
    for a in range(na):
        frames, gd, dur, ps2, layer = struct.unpack_from('<IffiI', f, o); o += 20
        if layer > 2: raise ValueError('layer')
        nk = struct.unpack_from('<%dI' % nf, f, o); o += 4 * nf
        o += 32 * sum(nk)
        if ver >= 7:
            nw = le32(f, o); o += 4
            if nw > OWN_MORPHS: raise ValueError('animation %d: weight tracks' % a)
            wk = struct.unpack_from('<%dI' % nw, f, o); o += 4 * nw; o += 8 * sum(wk)
        if o > len(f): raise ValueError('animation %d' % a)
    m0, mn, nm = struct.unpack_from('<3I', f, o); o += 12
    if nm > OWN_MORPHS or (nm and (not mn or m0 + mn > nv)): raise ValueError('morph range')
    for t in range(nm):
        slot, cnt = struct.unpack_from('<iI', f, o); o += 8
        if slot >= OWN_WEIGHTS: raise ValueError('morph slot')
        for e in range(cnt):
            v = le32(f, o + 28 * e)
            if v < m0 or v >= m0 + mn: raise ValueError('morph vertex outside the range')
        o += 28 * cnt
    if o > len(f): raise ValueError('past the end')
    return {'bones': nb, 'extra': nf, 'textures': tex, 'pieces': np_, 'verts': nv, 'indices': ni, 'anims': na, 'morphs': nm, 'rigid': bool(flags & 1)}
