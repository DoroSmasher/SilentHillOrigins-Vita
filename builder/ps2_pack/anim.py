"""The extra bones' animations (bones the PSP skeleton has not: the PS2 Travis's fingers, the 2 of Travis with Alessa),
generalised from builder/ps2_travis (export.finger_data, igc_fingers.py).

Per PSP skeletal animation (0x1101) of the package, in order: the PS2 one at the same place (0x1103; both packages
hold the same animations in the same order, checked for Travis by pairing.py), its layer (0 whole body: all the PS2
nodes; 1 a part: the subtree whose size is the animation's node count, e.g. Travis's upper body from node 12) and per
extra bone its keys. The Vita knows an animation by the PSP one's (frames, duration). An extra bone without keys in
an animation: the animation is stored without tracks (the bone keeps its last pose).
Cutscenes (Travis's skeleton only: the finger ids 36..45): IGC streams, Travis = the first 53 nodes of the PS2 stream;
the PSP plays his part as a 0x1108 animation of 86 keys whose duration is the part's length (igc_fingers.py)."""
import re, struct
import rwmisc

LAYER_BODY, LAYER_PART, LAYER_CUTSCENE = 0, 1, 2


def subtree_sizes(par):
    n = len(par); size = [1] * n
    for i in range(n - 1, -1, -1):
        if par[i] >= 0: size[par[i]] += size[i]
    return size


def package_anims(d2, d1, M, report):
    """-> [{'psp_nfr', 'psp_dur', 'dur', 'ps2', 'layer', 'tracks'}] for the model M (convert_skinned's)"""
    if not M['extra']: return []
    A2 = [a for a in rwmisc.anim_chunks(d2) if a['type'] == 0x1103]
    A1 = [a for a in rwmisc.anim_chunks(d1) if a['type'] == 0x1101]
    report['anims_ps2'] = len(A2); report['anims_psp'] = len(A1)
    if len(A1) != len(A2): report['anims_note'] = 'counts differ: animations not paired'; return []
    n2 = M['n2']; par2 = M['par2']; size = subtree_sizes(par2)
    full = len(n2); out = []; bad = 0; base_used = set()
    for k, (a1, a2) in enumerate(zip(A1, A2)):
        try: keys = rwmisc.climax_keys(d2, a2)
        except Exception: keys = None
        tracks = [[] for _ in M['extra']]; j = k; layer = LAYER_BODY
        if keys:
            nodes = max(x['bone'] for x in keys) + 1
            if nodes == full: base = 0
            else:
                c = [i for i in range(full) if size[i] == nodes]
                if len(c) != 1: base = None
                else: base = c[0]; layer = LAYER_PART; base_used.add(base)
            if base is not None:
                for fi, e in enumerate(M['extra']):
                    node = e['node']
                    if base and not (base <= node < base + nodes): continue
                    tracks[fi] = [(x['t'], x['q'], x['p']) for x in keys if x['bone'] == node - base]
            if base is None or any(not t for t in tracks): j = -1; tracks = [[] for _ in M['extra']]
        else: j = -1; bad += 1
        out.append({'psp_nfr': a1['nfr'], 'psp_dur': a1['dur'], 'dur': a2['dur'] if j >= 0 else 0.0, 'ps2': j, 'layer': layer, 'tracks': tracks})
    report['anims_paired'] = sum(1 for a in out if a['ps2'] >= 0); report['anims_unread'] = bad
    report['part_roots'] = sorted(base_used)
    return out


# ---------------- cutscenes (IGC streams) ----------------
def igc_records(d):
    """IGC stream: audio packets (u32 0x0400A000 + 1024 bytes) between records of 36 bytes {u16 node, u16 0x20, f32
    time, quat x y z w, pos x y z} (igcstream.py)"""
    m = []; i = -1
    while True:
        i = d.find(b'\x00\xa0\x00\x04', i + 1)
        if i < 0: break
        m.append(i)
    s = bytearray(d[0x50:m[0] if m else len(d)])
    for k, p in enumerate(m):
        s += d[p + 4 + 1024:m[k + 1] if k + 1 < len(m) else len(d)]
    out = []; o = 0
    while o + 36 <= len(s):
        node, mk = struct.unpack_from('<HH', s, o)
        if mk == 0x20 and node < 256:
            t = struct.unpack_from('<f', s, o + 4)[0]
            q = struct.unpack_from('<4f', s, o + 8); p = struct.unpack_from('<3f', s, o + 24)
            n = sum(x * x for x in q)
            if 0 <= t < 3600 and 0.98 < n < 1.02:
                out.append((node, t, (q[3], q[0], q[1], q[2]), p)); o += 36; continue
        o += 1
    return out


def psp_cutscene_durations(psp_entries):
    """{cutscene name: {duration}} of the PSP 0x1108 animations of 86 keys (the name inside the chunk)"""
    psp = {}
    for name, d in psp_entries:
        if b'\x08\x11\x00\x00' not in d: continue
        for a in rwmisc.anim_chunks(d):
            if a['type'] != 0x1108 or a['nfr'] != 86: continue
            m = re.search(rb'[A-Za-z0-9_]{4,}', d[a['at'] + 20: a['at'] + 84])
            if m: psp.setdefault(m.group().decode(), set()).add(round(a['dur'], 4))
    return psp


def cutscene_tracks(ps2_igc, psp_durs, finger_nodes, travis_nodes=53):
    """per cutscene (the PS2 IGC stream with Travis): [{'name', 'game_dur', 'dur', 'tracks'}] (igc_fingers.py)"""
    out = []; notes = []
    for sname, d in sorted(ps2_igc.items()):
        name = sname.split('.')[0]
        if name not in psp_durs: notes.append('no PSP Travis animation ' + name); continue
        durs = psp_durs[name]
        if len(durs) != 1: notes.append('several durations ' + name); continue
        gd = next(iter(durs))
        tr = [x for x in igc_records(d) if x[0] < travis_nodes]
        if not tr: continue
        dur = max(x[1] for x in tr)
        tracks = []
        for f in finger_nodes:
            ks = {}
            for node, t, q, p in tr:
                if node == f: ks[round(t, 5)] = (t, q, p)
            tracks.append([ks[k] for k in sorted(ks)])
        if any(not t for t in tracks): notes.append('missing finger keys ' + name); continue
        if abs(dur - gd) > 0.1: notes.append('different length ' + name); continue
        out.append({'name': name, 'game_dur': gd, 'dur': dur, 'tracks': tracks})
    return out, notes
