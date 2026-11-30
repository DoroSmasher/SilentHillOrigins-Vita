"""The PS2 Travis's finger tracks in the in-engine cutscenes. Travis is the first block of every IGC stream that
has him (nodes 0..52 PS2, 0..42 PSP; igcblocks.py). On the PSP the game plays a cutscene on Travis as an
animation of type 0x1108 with 86 keys (43 nodes x 2) whose duration is his part's length: the driver knows the
cutscene by it. Output igc_fingers.pkl: [{name, game_dur, dur, tracks[finger] = [(t, q w x y z, p)]}]."""
import sys, re, pickle
import anims, scanarc
F = pickle.load(open('fingers.pkl', 'rb'))['fingers']
psp = {}
for name, d in scanarc.entries('../psp/SH.ARC', '../psp_list.json'):
    for a in anims.anim_chunks(d):
        if a['type'] != 0x1108 or a['nfr'] != 86: continue
        m = re.search(rb'[A-Za-z0-9_]{4,}', d[a['at'] + 20: a['at'] + 84])
        if m: psp.setdefault(m.group().decode(), set()).add(round(a['dur'], 4))
R = pickle.load(open('igc_records.pkl', 'rb'))
out = []
for sname in sorted(R):
    name = sname.split('.')[0]
    if name not in psp: print('no PSP Travis animation', name); continue
    durs = psp[name]
    if len(durs) != 1: print('several durations', name, durs); continue
    gd = durs.pop()
    tr = [x for x in R[sname]['ps2'] if x[0] < 53]
    if not tr: print('no Travis in the PS2 stream', name); continue
    dur = max(x[1] for x in tr)
    tracks = []
    for f in F:
        ks = {}
        for node, t, q, p in tr:
            if node == f: ks[round(t, 5)] = (t, q, p)
        tracks.append([ks[k] for k in sorted(ks)])
    if any(not t for t in tracks): print('missing finger keys', name); continue
    if abs(dur - gd) > 0.1: print('different length, skipped', name, gd, dur); continue
    out.append({'name': name, 'game_dur': gd, 'dur': dur, 'tracks': tracks})
    print(name, 'game %.4f ps2 %.4f keys %d' % (gd, dur, sum(len(t) for t in tracks)))
pickle.dump(out, open('igc_fingers.pkl', 'wb'))
gds = [round(x['game_dur'], 3) for x in out]
print('cutscenes', len(out), 'distinct durations', len(set(gds)))
