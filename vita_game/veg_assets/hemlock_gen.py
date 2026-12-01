"""Own eastern hemlock (Tsuga canadensis) asset, v2, no game data. Replaces the spruce for the IntroRoad conifer
(texture In_road_Tree06x: drooping boughs with flat lacy sprays, not a spruce's bottle-brush).
v1 was plates growing from the trunk, stacked round it (it looked wrong). v2 is built like the tree:
- a bare branch (thin, opaque, dark) from the trunk outwards, level then drooping;
- foliage only on its outer half: small flat sprays (fans of twigs, cut out) along it and at its end,
  the side ones angled forward, all of them nearly level;
- branches of uneven length, gaps between them, a nodding leader.
The spray texture is dense (most texels opaque) so the cut-out pays for few empty pixels (the Golden Abyss lesson).
Same contract as spruce_gen: model space crown bottom y = 0, tip y = 1, widest radius 1;
gen() -> dict(core=(V,N,T,C,I), fringe=(V,N,T,C,I)); texture() for the core (bark), fringe_texture() the sprays."""
import numpy as np, math

SEED = 11
OLIVE = np.array([0.33, 0.36, 0.22])   # the original's needles (texel mean 0.30 0.32 0.20), a little lifted
BARK = np.array([0.20, 0.17, 0.14])
SIZE = 0.72    # v3: sprays 0.72x (cut-out area down to the original's)
LAYER2 = False # v3: no second layer on top

class Mesh:
    def __init__(s): s.V, s.N, s.T, s.C, s.I = [], [], [], [], []
    def v(s, p, n, uv, c):
        s.V.append(np.asarray(p, float)); n = np.asarray(n, float); s.N.append(n / (np.linalg.norm(n) + 1e-9)); s.T.append(uv)
        s.C.append(np.clip(np.asarray(c, float), 0, 1)); return len(s.V) - 1
    def done(s):
        V = np.array(s.V); N = np.array(s.N); T = np.array(s.T, float)
        C = (np.array(s.C) * 255).astype(np.uint8); C = np.concatenate([C, np.full((len(C), 1), 255, np.uint8)], 1)
        I = np.array(s.I, int)
        for k, (a, b, c) in enumerate(I):
            if np.cross(V[b] - V[a], V[c] - V[a]) @ (N[a] + N[b] + N[c]) < 0: I[k] = (a, c, b)
        return V, N, T, C, I

def leader(y):
    t = max(0.0, (y - 0.82) / 0.18)
    return np.array([0.09 * t * t, 0.0, 0.0])

def branch_point(base, d, length, droop, s):
    """A point s (0..1) along a branch: level from the trunk, the outer part drooping."""
    return base + d * length * s + np.array([0, 0.03 * length * math.sin(math.pi * s * 0.6) - droop * s ** 2.5, 0])

def twig(core, a, b, r, col):
    """A thin branch a..b: two crossed quads (cheap, opaque), both faces."""
    ax = b - a; ax /= np.linalg.norm(ax) + 1e-9
    s1 = np.cross(ax, [0, 1, 0]); s1 /= np.linalg.norm(s1) + 1e-9
    s2 = np.cross(ax, s1)
    for sd in (s1, s2):
        for nn in (sd, -sd):
            i0 = core.v(a - sd * r, nn, (0, 0), col); i1 = core.v(a + sd * r, nn, (1, 0), col)
            i2 = core.v(b - sd * r * 0.4, nn, (0, 1), col); i3 = core.v(b + sd * r * 0.4, nn, (1, 1), col)
            core.I += [(i0, i1, i3), (i0, i3, i2)]

def spray(fr, at, d, size, lit, rng, tilt=0.0):
    """One flat spray: a quad lying nearly level, pointing along d (its stem at the near edge), drooping a little
    at the far end; the texture is a fan of twigs."""
    side = np.array([-d[2], 0.0, d[0]])
    up = np.array([0, 1, 0])
    L, Wd = size, size * 0.75
    n = up + side * tilt
    near_l = at - side * Wd * 0.25; near_r = at + side * Wd * 0.25
    far_l = at + d * L - side * Wd * 0.5 - up * (0.18 * L) - up * tilt * Wd * 0.5
    far_r = at + d * L + side * Wd * 0.5 - up * (0.18 * L) + up * tilt * Wd * 0.5
    col = OLIVE * lit * rng.uniform(0.9, 1.1)
    i0 = fr.v(near_l, n, (0.0, 0.0), col); i1 = fr.v(near_r, n, (1.0, 0.0), col)
    i2 = fr.v(far_l, n, (0.0, 1.0), col); i3 = fr.v(far_r, n, (1.0, 1.0), col)
    fr.I += [(i0, i2, i3), (i0, i3, i1)]

def gen(branches=44):
    rng = np.random.default_rng(SEED)
    core, fr = Mesh(), Mesh()
    golden = math.pi * (3.0 - math.sqrt(5.0))
    for k in range(branches):
        t = (k + 0.7 * rng.random()) / branches
        y = 0.06 + 0.84 * t
        env = min(1.0, 0.75 + 2.0 * t) * (1.0 - t) ** 1.2 + 0.05
        length = env * (0.75 + 0.40 * rng.random())
        droop = (0.04 + 0.08 * length) * (1.1 - 0.5 * t)
        ang = k * golden + 0.30 * rng.standard_normal()
        d = np.array([math.cos(ang), 0.0, math.sin(ang)]); side = np.array([-d[2], 0.0, d[0]])
        base = leader(y) + np.array([0, y, 0])
        lit = 0.80 + 0.30 * t
        tip = branch_point(base, d, length, droop, 1.0)
        twig(core, base, tip, 0.005 + 0.004 * length, OLIVE * 0.8)   # shade only: the colour is the bark texture's
        bare = 0.18 + 0.12 * rng.random()                   # the inner part of the branch has no foliage
        nspr = max(2, int(3 + 7 * length))
        for j in range(nspr):
            s = bare + (1.0 - bare) * (j + 0.5 * rng.random()) / nspr
            p = branch_point(base, d, length, droop, s)
            size = SIZE * (0.20 + 0.28 * length) * (0.8 + 0.4 * rng.random())
            sd = -1.0 if j % 2 else 1.0
            fd = d * 0.6 + side * sd * 0.8; fd /= np.linalg.norm(fd)   # side sprays angled forward
            spray(fr, p, fd, size, lit, rng, tilt=0.25 * rng.standard_normal())
            if LAYER2 and j % 3 == 0: spray(fr, p + np.array([0, 0.025, 0]), d, size * 0.8, lit * 1.05, rng, tilt=0.2 * rng.standard_normal())   # a second layer on top
        spray(fr, tip - d * 0.05 * length, d, (0.18 + 0.25 * length), lit * 1.05, rng)   # the end of the branch
    spray(fr, leader(0.92) + np.array([0, 0.92, 0]), np.array([1.0, 0, 0]), 0.10, 1.1, rng)   # nodding leader
    return dict(core=core.done(), fringe=fr.done())

def texture(w=16, h=16):
    """The branches' bark: dark, a little noise (vertex colour carries the bark's tone)."""
    rng = np.random.default_rng(3)
    img = np.ones((h, w, 4)); img[..., :3] = BARK * (0.85 + 0.3 * rng.random((h, w, 1)))
    return (np.clip(img, 0, 1) * 255).astype(np.uint8)

def fringe_texture(w=64, h=64):
    """A hemlock spray seen from above: the stem from the near edge (v = 0) up the middle, side twigs
    alternating outwards and forwards, each with short flat needles in two rows. Dense: little empty space
    inside the fan, ragged only at its outline."""
    rng = np.random.default_rng(5)
    img = np.zeros((h, w, 4)); img[..., :3] = OLIVE * 0.5
    def stroke(x0, y0, ang, ln, needle):
        ca, sa = math.cos(ang), math.sin(ang)
        for k in range(int(ln * 2)):
            x, y = x0 + ca * k * 0.5, y0 + sa * k * 0.5
            for side in (-1, 1):
                for j in range(1, needle + 1):
                    xx, yy = int(x - sa * side * j), int(y + ca * side * j)
                    if 0 <= xx < w and 0 <= yy < h:
                        img[yy, xx, :3] = OLIVE * rng.uniform(0.85, 1.35) * (0.92 if j == needle else 1.0); img[yy, xx, 3] = 1
            if 0 <= int(x) < w and 0 <= int(y) < h: img[int(y), int(x), :3] = OLIVE * 0.55; img[int(y), int(x), 3] = 1
    cx = w / 2
    yy, xx = np.mgrid[0:h, 0:w]
    fan = np.abs(xx + 0.5 - cx) < (w * 0.46) * np.sin(np.pi * np.minimum(1.0, (yy + 0.5) / h * 0.9 + 0.15)) * (0.75 + 0.25 * rng.random((h, w)))
    img[fan, 3] = 1; img[fan, :3] = OLIVE * 0.42 * (0.8 + 0.4 * rng.random((int(fan.sum()), 1)))   # the shaded inside of the spray
    stroke(cx, 0, math.pi / 2, h * 0.95, 2)                     # the stem
    for k in range(1, 12):
        y = k * h / 12.5
        for side in (-1, 1):
            if (k + (side > 0)) % 2: continue
            reach = (w * 0.48) * math.sin(math.pi * min(1.0, y / h * 0.9 + 0.15)) * rng.uniform(0.8, 1.0)
            ang = math.pi / 2 - side * (1.05 - 0.25 * y / h)        # outwards and forwards
            stroke(cx, y, ang, reach, 2)
            for m in range(2):                                    # small twigs off the side twigs
                f = rng.uniform(0.3, 0.8)
                x1, y1 = cx + math.cos(ang) * reach * f, y + math.sin(ang) * reach * f
                stroke(x1, y1, ang - side * 0.6 * (1 if m else -1), reach * 0.35, 1)
    return (np.clip(img, 0, 1) * 255).astype(np.uint8)

if __name__ == '__main__':
    m = gen()
    for k, (V, N, T, C, I) in m.items(): print(k, 'verts', len(V), 'tris', len(I))
    t = fringe_texture(); print('spray texels opaque %.0f %%' % (100 * (t[..., 3] > 128).mean()))
