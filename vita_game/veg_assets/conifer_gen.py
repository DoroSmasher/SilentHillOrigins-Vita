"""Own dense Maine conifers (2026-11-17) on the vrw95 spruce's recipe: opaque drooping skirts
(notched star edges, dark undersides) plus a narrow cut-out fringe along each skirt's edge (the only transparent
part). Parameterised for the two dense trees of Maine's spruce-fir woods:
- 'balsam_fir'  (Abies balsamea): a narrow spire, branches down to the ground, dark blue-green, nearly solid;
- 'red_spruce'  (Picea rubens): a fuller cone, the lowest branches a little higher, yellow-green.
Same contract as spruce_gen: model space crown bottom y = 0, tip y = 1, widest radius 1;
gen(kind) -> dict(core=(V,N,T,C,I), fringe=(V,N,T,C,I)); texture(kind), fringe_texture(kind)."""
import numpy as np, math, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spruce_gen as sg

KINDS = {
    #                tiers star  first  r0    taper  drop  notch  colour (needle mean)               radius x (placement)
    'spruce_vrw95': dict(tiers=8,  star=10, first=0.22, r0=0.98, taper=0.80, drop=0.20, notch=0.55, colour=(0.36, 0.38, 0.24), width=1.00),
    'balsam_fir':   dict(tiers=11, star=7,  first=0.03, r0=0.95, taper=0.88, drop=0.14, notch=0.62, colour=(0.20, 0.27, 0.19), width=0.68),
    'red_spruce':   dict(tiers=10, star=8,  first=0.08, r0=0.98, taper=0.84, drop=0.18, notch=0.58, colour=(0.27, 0.31, 0.18), width=0.90),
}

def gen(kind='balsam_fir', seed=7):
    k = KINDS[kind]; C = np.array(k['colour'])
    rng = np.random.default_rng(seed)
    core, fr = sg.Mesh(), sg.Mesh()
    T, star = k['tiers'], k['star']
    for i in range(T):
        t = i / (T - 1)
        y_top = k['first'] + (0.94 - k['first']) * t
        r = k['r0'] - k['taper'] * t
        drop = k['drop'] * (1.0 - 0.4 * t)
        y_edge = max(0.0, y_top - drop)
        rot = rng.uniform(0, 2 * math.pi)
        lit = 0.80 + 0.30 * t
        n = 2 * star
        top, mid, out, und, uo = [], [], [], [], []
        for s in range(n):
            a = rot + math.pi * s / star + 0.08 * rng.standard_normal()
            point = s % 2 == 0
            rr = r * (1.0 if point else k['notch']) * (0.9 + 0.2 * rng.random())
            ye = y_edge + (0.0 if point else 0.35 * drop) + 0.015 * rng.standard_normal()
            ca, sa = math.cos(a), math.sin(a); d = np.array([ca, 0, sa])
            u = s / n * 5.0
            inner = 0.05
            up = (ca * 0.5, 1.0, sa * 0.5)
            top.append(core.v(inner * d + (0, y_top, 0), up, (u, 0.0), C * 0.55 * lit))
            mid.append(core.v(0.55 * rr * d + (0, y_top - 0.40 * (y_top - ye) + 0.02, 0), up, (u, 0.55), C * 0.85 * lit))
            out.append(core.v(rr * d + (0, ye, 0), (ca, 0.4, sa), (u, 1.0), C * (1.05 if point else 0.9) * lit))
            uo.append(core.v(rr * d + (0, ye, 0), (ca * 0.6, -1.0, sa * 0.6), (u, 1.0), C * 0.45 * lit))
            und.append(core.v(inner * d + (0, ye + 0.5 * (y_top - ye), 0), (ca * 0.3, -1.0, sa * 0.3), (u, 0.0), C * 0.30 * lit))
        for s in range(n):
            q = (s + 1) % n
            for A, B in ((top, mid), (mid, out)):
                core.I += [(A[s], B[s], B[q]), (A[s], B[q], A[q])]
            core.I += [(uo[s], und[s], und[q]), (uo[s], und[q], uo[q])]
            p0, p1 = core.V[out[s]], core.V[out[q]]
            d0 = p0 * (1, 0, 1); d0 /= np.linalg.norm(d0) + 1e-9; d1 = p1 * (1, 0, 1); d1 /= np.linalg.norm(d1) + 1e-9
            w = 0.16 * r + 0.03
            nrm = ((d0 + d1) / 2 + (0, 0.6, 0))
            col = C * lit
            i0 = fr.v(p0 - 0.35 * w * d0 + (0, 0.01, 0), nrm, (0.0, 0.0), col); i1 = fr.v(p1 - 0.35 * w * d1 + (0, 0.01, 0), nrm, (1.0, 0.0), col)
            o0 = fr.v(p0 + w * d0 - (0, 0.35 * w, 0), nrm, (0.0, 1.0), col); o1 = fr.v(p1 + w * d1 - (0, 0.35 * w, 0), nrm, (1.0, 1.0), col)
            fr.I += [(i0, o0, o1), (i0, o1, i1)]
    c = C * 1.1
    for s in range(4):
        a = math.pi * s / 2; d = np.array([math.cos(a), 0, math.sin(a)])
        p0 = core.v((0, 0.90, 0) + 0.05 * d, d + (0, 0.3, 0), (0, 1), c); p1 = core.v((0, 0.90, 0) - 0.05 * d, -d + (0, 0.3, 0), (1, 1), c)
        p2 = core.v((0, 1.0, 0), (0, 1, 0), (0.5, 0), c)
        core.I += [(p0, p2, p1), (p0, p1, p2)]
    return dict(core=core.done(), fringe=fr.done())

def _with_colour(f, kind):
    keep = sg.OLIVE.copy(); sg.OLIVE[:] = KINDS[kind]['colour']
    try: return f()
    finally: sg.OLIVE[:] = keep

def texture(kind='balsam_fir'): return _with_colour(sg.texture, kind)
def fringe_texture(kind='balsam_fir'): return _with_colour(sg.fringe_texture, kind)

if __name__ == '__main__':
    for kd in KINDS:
        m = gen(kd)
        print(kd, {k: len(v[4]) for k, v in m.items()})
