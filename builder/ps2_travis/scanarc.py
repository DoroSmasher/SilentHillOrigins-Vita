"""All Travis-skeleton animations in both archives: PSP 0x1101 with 43 nodes, PS2 0x1103 with 53 (or partial).
Output arcanims.pkl: {name: {'psp': [(nfr, dur, nodes)], 'ps2': [...]}} for entries that hold any."""
import json, zlib, struct, pickle, sys
import anims
def entries(arc, lst):
    L = json.load(open(lst)); f = open(arc, 'rb')
    for e in L:
        f.seek(e['offset']); d = f.read(e['stored'])
        if e['stored'] != e['raw']:
            try: d = zlib.decompress(d)
            except Exception:
                try: d = zlib.decompress(d, -15)
                except Exception: continue
        yield e['name'], d
out = {}
for side, arc, lst, typ in (('psp', '../psp/SH.ARC', '../psp_list.json', 0x1101), ('ps2', '../SH.ARC', '../ps2_list.json', 0x1103)):
    n = 0
    for name, d in entries(arc, lst):
        A = [a for a in anims.anim_chunks(d) if a['type'] == typ]
        if not A: continue
        rows = []
        for a in A:
            try:
                nodes = anims.psp_keys(d, a)[1] if side == 'psp' else max(k['bone'] for k in anims.climax_keys(d, a)) + 1
            except Exception: nodes = -1
            rows.append((a['nfr'], round(a['dur'], 4), nodes))
        out.setdefault(name, {})[side] = rows; n += len(A)
    print(side, 'anims', n)
pickle.dump(out, open('arcanims.pkl', 'wb'))
both = {k: v for k, v in out.items() if 'psp' in v and 'ps2' in v}
print('entries with anims', len(out), 'in both', len(both))
for k, v in sorted(both.items()):
    p = [r for r in v['psp'] if r[2] == 43]; q = [r for r in v['ps2'] if r[2] == 53]
    if p or q: print(k, 'psp43', len(p), 'ps2_53', len(q), 'counts', len(v['psp']), len(v['ps2']))
hit = [(k, r) for k, v in out.items() for r in v.get('psp', []) if r[0] == 86 and abs(r[1] - 44.6667) < 1e-3]
print('the unknown 86/44.6667 is in', hit)
