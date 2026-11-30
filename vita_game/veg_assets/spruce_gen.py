"""Own spruce asset (no game data), v4: opaque drooping skirts (notched star edges, olive, dark undersides)
plus a narrow cut-out fringe along each skirt's edge (the only transparent part).
Model space: crown bottom y = 0, tip y = 1, widest radius 1 (the driver scales it per tree).
gen() -> dict(core=(V,N,T,C,I), fringe=(V,N,T,C,I)); texture() opaque needles; fringe_texture() needles with alpha."""
import numpy as np, math

TIERS = 8
STAR = 10
SEED = 7
OLIVE = np.array([0.36, 0.38, 0.24])   # the original's needle colour (texel mean 77 81 51 / 255 ~ 0.30 0.32 0.20, a little lifted)

class Mesh:
    def __init__(s): s.V, s.N, s.T, s.C, s.I = [], [], [], [], []
    def v(s, p, n, uv, c):
        s.V.append(np.asarray(p, float)); n = np.asarray(n, float); s.N.append(n / (np.linalg.norm(n) + 1e-9)); s.T.append(uv)
        s.C.append(np.clip(np.asarray(c, float), 0, 1)); return len(s.V) - 1
    def done(s):
        V = np.array(s.V); N = np.array(s.N); T = np.array(s.T, float)
        C = (np.array(s.C) * 255).astype(np.uint8); C = np.concatenate([C, np.full((len(C), 1), 255, np.uint8)], 1)
        I = np.array(s.I, int)
        for k, (a, b, c) in enumerate(I):   # front = counter-clockwise seen from where the normal points
            if np.cross(V[b] - V[a], V[c] - V[a]) @ (N[a] + N[b] + N[c]) < 0: I[k] = (a, c, b)
        return V, N, T, C, I

def gen(tiers=TIERS, star=STAR):
    rng = np.random.default_rng(SEED)
    core, fr = Mesh(), Mesh()
    for k in range(tiers):
        t = k / (tiers - 1)
        y_top = 0.22 + 0.72 * t                       # where the skirt leaves the trunk
        r = 0.98 - 0.80 * t
        drop = 0.20 * (1.0 - 0.4 * t)
        y_edge = max(0.02, y_top - drop)
        rot = rng.uniform(0, 2 * math.pi)
        lit = 0.80 + 0.30 * t
        n = 2 * star
        top, mid, out, und, uo = [], [], [], [], []
        for s in range(n):
            a = rot + math.pi * s / star + 0.08 * rng.standard_normal()
            point = s % 2 == 0
            rr = r * (1.0 if point else 0.55) * (0.9 + 0.2 * rng.random())   # deep notches between branch ends
            ye = y_edge + (0.0 if point else 0.35 * drop) + 0.015 * rng.standard_normal()
            ca, sa = math.cos(a), math.sin(a); d = np.array([ca, 0, sa])
            u = s / n * 5.0
            inner = 0.05
            up = (ca * 0.5, 1.0, sa * 0.5)
            top.append(core.v(inner * d + (0, y_top, 0), up, (u, 0.0), OLIVE * 0.55 * lit))
            mid.append(core.v(0.55 * rr * d + (0, y_top - 0.40 * (y_top - ye) + 0.02, 0), up, (u, 0.55), OLIVE * 0.85 * lit))
            out.append(core.v(rr * d + (0, ye, 0), (ca, 0.4, sa), (u, 1.0), OLIVE * (1.05 if point else 0.9) * lit))
            uo.append(core.v(rr * d + (0, ye, 0), (ca * 0.6, -1.0, sa * 0.6), (u, 1.0), OLIVE * 0.45 * lit))
            und.append(core.v(inner * d + (0, ye + 0.5 * (y_top - ye), 0), (ca * 0.3, -1.0, sa * 0.3), (u, 0.0), OLIVE * 0.30 * lit))
        for s in range(n):
            q = (s + 1) % n
            for A, B in ((top, mid), (mid, out)):
                core.I += [(A[s], B[s], B[q]), (A[s], B[q], A[q])]
            core.I += [(uo[s], und[s], und[q]), (uo[s], und[q], uo[q])]
            # the fringe: a narrow band hanging outward from the edge segment s..q (needles, cut out)
            p0, p1 = core.V[out[s]], core.V[out[q]]
            for p, uu in ((p0, 0.0), (p1, 1.0)):
                pass
            d0 = p0 * (1, 0, 1); d0 /= np.linalg.norm(d0) + 1e-9; d1 = p1 * (1, 0, 1); d1 /= np.linalg.norm(d1) + 1e-9
            w = 0.16 * r + 0.03
            nrm = ((d0 + d1) / 2 + (0, 0.6, 0))
            col = OLIVE * 1.0 * lit
            i0 = fr.v(p0 - 0.35 * w * d0 + (0, 0.01, 0), nrm, (0.0, 0.0), col); i1 = fr.v(p1 - 0.35 * w * d1 + (0, 0.01, 0), nrm, (1.0, 0.0), col)
            o0 = fr.v(p0 + w * d0 - (0, 0.35 * w, 0), nrm, (0.0, 1.0), col); o1 = fr.v(p1 + w * d1 - (0, 0.35 * w, 0), nrm, (1.0, 1.0), col)
            fr.I += [(i0, o0, o1), (i0, o1, i1)]
    # the top: a spire
    c = OLIVE * 1.1
    for s in range(4):
        a = math.pi * s / 2; d = np.array([math.cos(a), 0, math.sin(a)])
        p0 = core.v((0, 0.86, 0) + 0.07 * d, d + (0, 0.3, 0), (0, 1), c); p1 = core.v((0, 0.86, 0) - 0.07 * d, -d + (0, 0.3, 0), (1, 1), c)
        p2 = core.v((0, 1.0, 0), (0, 1, 0), (0.5, 0), c)
        core.I += [(p0, p2, p1), (p0, p1, p2)]
    return dict(core=core.done(), fringe=fr.done())

def _needles(w, h, rng, n, base_alpha):
    img = np.zeros((h, w, 4)); img[..., :3] = OLIVE * 0.55; img[..., 3] = base_alpha
    for _ in range(n):
        x = rng.uniform(0, w); y = rng.uniform(0, h); ln = rng.uniform(3, 9); sl = rng.uniform(-0.5, 0.5)
        col = OLIVE * rng.uniform(0.7, 1.4)
        for k in range(int(ln * 2)):
            xx = (x + sl * k * 0.5) % w; yy = y + k * 0.5
            if 0 <= yy < h: img[int(yy), int(xx), :3] = col; img[int(yy), int(xx), 3] = 1
    return img

def texture(w=64, h=64):
    rng = np.random.default_rng(3)
    img = _needles(w, h, rng, 700, 1.0)
    img[..., :3] *= 0.9 + 0.2 * rng.random((h, w, 1))
    return (np.clip(img, 0, 1) * 255).astype(np.uint8)

def fringe_texture(w=64, h=32):
    """Needle tips hanging down: solid at the top row (v = 0, where it meets the skirt), ragged to v = 1."""
    rng = np.random.default_rng(5)
    img = np.zeros((h, w, 4)); img[..., :3] = OLIVE * 0.6
    for x in range(w):
        reach = int(h * (0.35 + 0.65 * rng.random() ** 0.7))
        img[:reach, x, 3] = 1
        img[:reach, x, :3] = OLIVE * rng.uniform(0.6, 1.3)
    img[: h // 5, :, 3] = 1
    return (np.clip(img, 0, 1) * 255).astype(np.uint8)

if __name__ == '__main__':
    m = gen()
    for k, (V, N, T, C, I) in m.items(): print(k, 'verts', len(V), 'tris', len(I))
