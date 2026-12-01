"""The cutscene characters (CIGCCharacter.*: Lisa, Dahlia, Alessa, Kaufman, Dr Grady, young Travis) for the PS2 pack
(make_ps2_pack.py, group cutscene). Found and checked offline (2026-11-30):
- a cutscene's cast = its level package's 0x1108 animations in order (one per character, frames = 2 x the character's
  PSP nodes, the duration = its block's length); the IGC stream holds their node blocks in that order (sizes add up
  to the stream's node count in all 35 cutscenes, both versions); stream node = block start + skeleton index, the
  bones paired by HAnim id.
- time: the PS2 block plays on the PSP block's time line unscaled (RingBell, HouseCollapse: 0.2 / 0.05 deg mean
  unscaled, 3.3 / 5.6 deg scaled); a PS2 block shorter or longer than the PSP one is another edit, not a slower one.
- palette: the re-rigged PS2 characters want the game's palette as it is (no correction) and the extra bones' parents
  at bind_ps2 x palette (h2_binds): Lisa 0.6 mm mean / 7 mm max from the PS2 game's own pose, against 7.5 mm / 10 cm
  with Travis's correction.
- faces: "<cutscene>.Face[.who].dma" DMorph animations in the level packages; interpolator k drives the face's target
  k (PS2 order), on the body's time line; each belongs to the character whose spawner lists it (face_owners).
Animations: one per cutscene block of the character (layer 2), keyed by the PSP (frames, duration), dur = game_dur
(the Vita's time scale 1), the extra bones' keys reduced (reduce_qp), plus the face's weight tracks (pack.py v7)."""
import math, re, struct
import rwmisc, anim

TOL_DEG = 0.25     # key reduction: rotation error allowed at a dropped key
TOL_POS = 0.0005   # and position error (model units ~ metres)
TOL_W = 0.005      # face weight error

def blocks(cast):
    out = []; b = 0
    for n, d in cast:
        out.append((b, n, d)); b += n
    return out


# ---------------- key reduction ----------------
def _nlerp(a, b, u):
    if sum(x * y for x, y in zip(a, b)) < 0: b = tuple(-x for x in b)
    q = tuple(x + (y - x) * u for x, y in zip(a, b)); n = math.sqrt(sum(x * x for x in q)) or 1.0
    return tuple(x / n for x in q)


def _qerr(a, b):
    return math.degrees(2 * math.acos(min(1.0, abs(sum(x * y for x, y in zip(a, b))))))


def reduce_qp(keys, tol_deg=TOL_DEG, tol_pos=TOL_POS):
    """drop keys the Vita's blend of their neighbours (track_qp: nlerp, linear position) reproduces within tolerance"""
    if len(keys) <= 2: return list(keys)
    out = [keys[0]]; i = 0; n = len(keys)
    while i < n - 1:
        j = i + 1
        while j + 1 < n:
            ok = True; a = keys[i]; b = keys[j + 1]
            for k in range(i + 1, j + 1):
                c = keys[k]; u = (c[0] - a[0]) / (b[0] - a[0]) if b[0] > a[0] else 0.0
                if _qerr(_nlerp(a[1], b[1], u), c[1]) > tol_deg or math.dist([x + (y - x) * u for x, y in zip(a[2], b[2])], c[2]) > tol_pos:
                    ok = False; break
            if not ok: break
            j += 1
        out.append(keys[j]); i = j
    return out


def reduce_w(keys, tol=TOL_W):
    if len(keys) <= 2: return list(keys)
    out = [keys[0]]; i = 0; n = len(keys)
    while i < n - 1:
        j = i + 1
        while j + 1 < n:
            a = keys[i]; b = keys[j + 1]; ok = True
            for k in range(i + 1, j + 1):
                c = keys[k]; u = (c[0] - a[0]) / (b[0] - a[0]) if b[0] > a[0] else 0.0
                if abs(a[1] + (b[1] - a[1]) * u - c[1]) > tol: ok = False; break
            if not ok: break
            j += 1
        out.append(keys[j]); i = j
    return out


# ---------------- face animations (*.Face*.dma) ----------------
def _parse_face(level, s):
    """the DMorph animation resource whose type string is at s -> (resource name, [[(start, end, duration, next)]])
    or None. Layout (checked offline): name, GUID, type, paths, RW chunk 0x1E > struct: u32 0x100, u32 0,
    u32 interpolators, u32 frames; per interpolator u32 count, frames of 20 bytes {start, end, duration, 1/duration,
    next} (RpDMorphAnimFrame; the game's player 089485BC)"""
    nm = re.findall(rb'([A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)*\.(?:dma|anm))\x00', level[max(0, s - 120):s])
    j = level.find(b'\x1e\x00\x00\x00', s, s + 600)
    while j >= 0:
        t, sz, v = struct.unpack_from('<III', level, j)
        if (v >> 16) == 0x1C02 and struct.unpack_from('<I', level, j + 12)[0] == 1: break
        j = level.find(b'\x1e\x00\x00\x00', j + 1, s + 600)
    if j < 0: return None
    o = j + 24
    ver, zero, ni, nf = struct.unpack_from('<4I', level, o); o += 16
    ints = []; tot = 0
    for k in range(ni):
        c = struct.unpack_from('<I', level, o)[0]; o += 4; fr = []
        for f in range(c):
            a, b, du, rc, nx = struct.unpack_from('<4fI', level, o); o += 20; fr.append((a, b, du, nx))
        ints.append(fr); tot += c
    if tot != nf or any(x[3] >= len(fr) for fr in ints for x in fr): return None
    return (nm[-1].decode() if nm else '?'), ints


def face_anims(level):
    """[(resource name, [[(start, end, duration, next)]])] of the DMorph animations in a level package, in order"""
    return [f for f in (_parse_face(level, m.start()) for m in re.finditer(rb'rwID_DMORPHANIMATION', level)) if f]


_OWNER = re.compile(rb'CPlayerSpawner\x00|CGenericSpawner\x00.{0,12}?([A-Z][A-Za-z0-9]+\.[A-Za-z0-9_]+)\x00', re.S)


def face_owners(level):
    """the face animations of a level with their owners from the game's data. A resource's GUID (the 16 bytes before
    its type string; the same as the {GUID}.dma of its path) is listed in the resource list (after CSystemCommands)
    of the spawner entity (chunk 0x704) that makes the character: CGenericSpawner + the spawned package
    ('CIGCCharacter.YoungTravis'), or CPlayerSpawner (Travis: 'PLAYER'). The character takes its resources (0882374C:
    a rwID_DMORPHANIMATION goes to its face list, 08809CDC, up to 10) and the cutscene's message plays the one named
    like the cutscene (088249E0 -> 0880A7B4 / 0880A588: the name up to the first '.').
    -> [(resource name, guid hex, [owners], interpolators)]"""
    out = []
    for m in re.finditer(rb'rwID_DMORPHANIMATION', level):
        f = _parse_face(level, m.start())
        if not f: continue
        guid = level[m.start() - 20:m.start() - 4]; owners = []
        for r in re.finditer(re.escape(guid), level):
            if r.start() == m.start() - 20: continue
            mo = _OWNER.search(level, r.end(), r.end() + 24 * 16 + 64)   # past the rest of the list (24 bytes an item)
            if mo: owners.append(mo.group(1).decode() if mo.group(1) else 'PLAYER')
        out.append((f[0], guid.hex(), sorted(set(owners)), f[1]))
    return out


def weight_keys(frames, horizon):
    """one interpolator: frame 0 along 'next' (the game's player 089485BC: start + elapsed x (end - start) / duration)
    as linear keys (t, w) up to horizon seconds; a frame of zero or negative duration jumps"""
    keys = []; t = 0.0; i = 0; seen = set()
    while i not in seen and t <= horizon:
        seen.add(i); a, b, du, nx = frames[i]
        if du > 0:
            if keys and abs(keys[-1][1] - a) > 1e-6: keys.append((t, a))
            elif not keys: keys.append((t, a))
            keys.append((t + du, b)); t += du
        i = nx
    return keys


# ---------------- per character ----------------
def character_anims(M, n1, n2, casts1, casts2, ps2_records_of, face_of, keys, report):
    """the model's cutscene animations: every cutscene with a block of (len(n1) PSP, len(n2) PS2) nodes.
    casts1 / casts2: scan_levels' casts of each side; ps2_records_of(cutscene) -> the PS2 stream's records;
    face_of(cutscene, keys) -> the interpolators of the character's PS2 face animation (face_owners) or None.
    -> [{'psp_nfr', 'psp_dur', 'dur', 'ps2', 'layer', 'tracks', 'weights', 'name', 'block', 'ps2_dur'}]"""
    out = []; notes = []; raw = 0
    for cs in sorted(casts1):
        c1 = casts1[cs]; c2 = casts2.get(cs)
        if not c2 or len(c1) != len(c2): notes.append('%s: casts differ' % cs); continue
        mine = [k for k, ((a1, b1), (a2, b2)) in enumerate(zip(c1, c2)) if a1 == len(n1) and a2 == len(n2)]
        if len(mine) > 1: notes.append('%s: %d blocks of this skeleton, the first taken' % (cs, len(mine)))
        if not mine: continue
        k = mine[0]; f1, m1, d1 = blocks(c1)[k]; f2, m2, d2 = blocks(c2)[k]
        recs = [x for x in ps2_records_of(cs) if f2 <= x[0] < f2 + m2]
        tracks = []; enodes = {e['node'] for e in M['extra']}
        for e in M['extra']:
            ks = {}
            for node, t, q, p in recs:
                if node - f2 == e['node'] and t <= d1 + 0.05: ks[round(t, 5)] = (t, q, p)
            tr = [ks[x] for x in sorted(ks)]
            tracks.append(reduce_qp(tr) if tr else [(0.0, e['q'], e['p'])])   # no keys: the rest pose
        raw += sum(1 for x in recs if x[0] - f2 in enodes and x[1] <= d1 + 0.05)
        weights = []
        face = face_of(cs, keys)
        if face is not None:
            if len(face) > len(M['morphs']): notes.append('%s: a face of %d interpolators > %d targets: not used' % (cs, len(face), len(M['morphs'])))
            else: weights = [reduce_w(weight_keys(fr, d1)) or [(0.0, 0.0)] for fr in face]   # the Vita refuses a track without keys
        out.append({'psp_nfr': 2 * m1, 'psp_dur': d1, 'dur': d1, 'ps2': 1000 + len(out), 'layer': anim.LAYER_CUTSCENE,
                    'tracks': tracks, 'weights': weights, 'name': cs, 'block': k, 'ps2_dur': d2})
    report['cutscene_notes'] = notes; report['cutscene_keys_raw'] = raw
    report['cutscene_keys_kept'] = sum(len(t) for a in out for t in a['tracks'])
    report['cutscenes'] = [(a['name'], a['block'], a['psp_nfr'], round(a['psp_dur'], 4), round(a['ps2_dur'], 4),
                            sum(len(t) for t in a['tracks']), len(a['weights'])) for a in out]
    return out


def h2_binds(M, inv2):
    """the re-rigged characters (checked offline against the PS2 game's own pose): the game's palette as it is (correction =
    identity) and a bone's world = the PS2 bind of the same HAnim id x the palette (the extra bones' parents)"""
    i2 = {n[0]: k for k, n in enumerate(M['n2'])}
    M['corr'] = [list(rwmisc.IDENT) for _ in M['n1']]
    M['bind'] = [rwmisc.inv(inv2[i2[n[0]]]) if n[0] in i2 else b for n, b in zip(M['n1'], M['bind'])]


ARM_ROOTS = (6, 13)   # HAnim ids of the clavicles (right, left)


def arm_overrides(M, inv2, report):
    """arms (2026-12-01): the arm bones (a clavicle and every PSP bone below it) as 'override' entries, posed from the
    PS2 cutscene keys like the extra bones (local key x the parent's world, x the PS2 inverse bind): the PSP stream of
    IGC_7 turns Kaufman's clavicles 33-49 deg up and his shoulders back (checked offline, 2026-12-01), which
    the PS2 mesh shows. -> entries in parent-first order (their parents: a main bone or an earlier entry)"""
    n1, n2 = M['n1'], M['n2']; par1 = rwmisc.parents(n1); par2 = rwmisc.parents(n2)
    i2 = {n[0]: k for k, n in enumerate(n2)}
    arm = set()
    for s in range(len(n1)):
        b = s
        while b >= 0 and n1[b][0] not in ARM_ROOTS: b = par1[b]
        if b >= 0: arm.add(s)
    out = []; skipped = []
    for s in sorted(arm):
        hid = n1[s][0]; p1 = par1[s]
        if hid not in i2 or p1 < 0: skipped.append(hid); continue
        k = i2[hid]; p2 = par2[k]
        if p2 < 0 or n2[p2][0] != n1[p1][0]: skipped.append(hid); continue   # the same parent on both skeletons
        local = rwmisc.mul(rwmisc.inv(inv2[k]), inv2[p2])
        out.append({'node': k, 'slot': s, 'parent': p1, 'inv': inv2[k], 'q': rwmisc.quat_of(local), 'p': tuple(local[9:12])})
    report['arm_overrides'] = [n1[e['slot']][0] for e in out]; report['arm_skipped'] = skipped
    return out


def scan_levels(entries):
    """(name, bytes) of one SH.ARC -> {'casts': {cutscene: [(nodes, duration)]}, 'faces': {(cutscene, owner):
    {guid: interpolators}}}: what the converter needs from the levels; a level is dropped once scanned"""
    casts = {}; faces = {}
    for name, d in entries:
        if b'\x08\x11\x00\x00' in d:
            for a in rwmisc.anim_chunks(d):
                if a['type'] != 0x1108: continue
                m = re.search(rb'[A-Za-z0-9_]{4,}', d[a['at'] + 20: a['at'] + 84])
                if m: casts.setdefault(m.group().decode(), {}).setdefault(name, []).append((a['nfr'] // 2, a['dur']))
        if b'rwID_DMORPHANIMATION' in d:
            for rname, guid, owners, ints in face_owners(d):
                for o in owners: faces.setdefault((rname.split('.')[0], o), {})[guid] = ints
    return {'casts': {cs: next(iter(v.values())) for cs, v in casts.items()},
            'casts_differ': sorted(cs for cs, v in casts.items() if len({tuple(x) for x in v.values()}) > 1), 'faces': faces}
