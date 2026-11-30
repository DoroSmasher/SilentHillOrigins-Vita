"""Per IGC stream (both discs): runs of nodes with the same key time range -> the characters' blocks."""
import os, sys, pickle
import igcarc, igcstream
ISO = {'psp': os.environ['SHO_PSP_ISO'], 'ps2': os.environ['SHO_PS2_ISO']}   # builder: the player's two images
out = {}
for side in ('psp', 'ps2'):
    a = igcarc.IsoArc(ISO[side], '/PSP_GAME/USRDIR/IGC.ARC' if side == 'psp' else 'IGC.ARC')
    for n in sorted(a.ent):
        r = igcstream.records(a.get(n))[0]
        out.setdefault(n, {})[side] = r
pickle.dump(out, open('igc_records.pkl', 'wb'))
for n in sorted(out):
    line = [n]
    for side in ('psp', 'ps2'):
        r = out[n][side]; rng = {}
        for node, t, q, p in r:
            lo, hi, c = rng.get(node, (t, t, 0)); rng[node] = (min(lo, t), max(hi, t), c + 1)
        runs = []; prev = None
        for k in sorted(rng):
            key = (round(rng[k][0], 2), round(rng[k][1], 2))
            if runs and key == runs[-1][2] and k == runs[-1][1] + 1: runs[-1][1] = k
            else: runs.append([k, k, key])
        line.append(side + ' ' + ' '.join('%d-%d:%s-%s' % (a_, b_, kk[0], kk[1]) for a_, b_, kk in runs))
    print('\n  '.join(line))
