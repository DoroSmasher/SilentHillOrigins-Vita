"""Own eastern hemlock, v6 (2026-11-17): the chosen look (hemlock_gen v2: bare branches, lacy flat sprays
drooping) built from FEW DENSE cut-out cards, the Golden Abyss way: each branch carries one or two big cards whose
texture is a whole cluster of sprays (most texels solid, lace only round the outline), so the GPU pays for few
empty pixels and few layers. The cost of a cut-out is its covered area times its layers (every covered pixel is
shaded, the empty ones too); the original cards are 63 % empty, 4.5 layers.
Same contract as spruce_gen: model space crown bottom y = 0, tip y = 1, widest radius 1;
gen() -> dict(core=(V,N,T,C,I) opaque bare branches, fringe=(V,N,T,C,I) the cards); texture() the bark,
fringe_texture() the cluster atlas."""
import sys, os, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hemlock_gen as h2

SEED = 11
OLIVE = h2.OLIVE
Mesh = h2.Mesh
leader, branch_point = h2.leader, h2.branch_point

def card(fr, at, d, length, width, lit, rng, tilt=0.0, droop=0.15):
    """One cluster card: from `at` along d, `length` long, `width` wide at its far end (a fan), nearly level,
    the far end drooping; 2 x 2 quads (bent once along its length)."""
    side = np.array([-d[2], 0.0, d[0]]); up = np.array([0, 1, 0])
    n = up + side * tilt
    col = OLIVE * lit * rng.uniform(0.92, 1.08)
    def p(v, x):   # v 0..1 along, x -0.5..0.5 across (the near end narrower)
        w = width * (0.35 + 0.65 * v)
        return at + d * (v * length) + side * (x * w) - up * (droop * length * v * v) + up * (tilt * x * w)
    ids = {}
    for vi, v in enumerate((0.0, 0.55, 1.0)):
        for xi, x in enumerate((-0.5, 0.0, 0.5)):
            ids[vi, xi] = fr.v(p(v, x), n, (x + 0.5, v), col)
    for vi in range(2):
        for xi in range(2):
            a, b, c, e = ids[vi, xi], ids[vi, xi + 1], ids[vi + 1, xi], ids[vi + 1, xi + 1]
            fr.I += [(a, c, e), (a, e, b)]

def gen(branches=30, per_branch=2, size=1.0, seed=SEED):
    rng = np.random.default_rng(seed)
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
        h2.twig(core, base, tip, 0.005 + 0.004 * length, OLIVE * 0.8)
        bare = 0.22 + 0.10 * rng.random()
        for j in range(per_branch):
            s0 = bare + (1.0 - bare) * j / per_branch * 0.85
            p = branch_point(base, d, length, droop, s0)
            seg = (1.0 - s0) * length * (1.05 if j == per_branch - 1 else 0.75)
            sd = 1.0 if j % 2 == 0 else -1.0
            fd = d * 0.92 + side * sd * 0.25 * (j < per_branch - 1); fd /= np.linalg.norm(fd)
            card(fr, p, fd, seg * (0.8 + 0.4 * size), (0.30 + 0.95 * seg) * size, lit, rng, tilt=0.2 * rng.standard_normal(), droop=0.12)
    card(fr, leader(0.90) + np.array([0, 0.90, 0]), np.array([1.0, 0, 0]), 0.12, 0.09, 1.1, rng, droop=0.3)   # the nodding leader
    return dict(core=core.done(), fringe=fr.done())

texture = h2.texture

def fringe_texture(w=128, h=128):
    """A cluster of hemlock sprays seen from above, filling a fan (near end at v = 0, narrow): several v2 sprays
    rotated and overlapped on a dark underlayer; solid inside, lacy only round the outline."""
    rng = np.random.default_rng(21)
    spray = h2.fringe_texture(64, 64).astype(float) / 255.0
    img = np.zeros((h, w, 4))
    yy, xx = np.mgrid[0:h, 0:w]
    v = (yy + 0.5) / h; x = (xx + 0.5) / w - 0.5
    half = 0.5 * (0.35 + 0.65 * v)                         # the fan's half-width at v (as the card)
    inside = np.abs(x) < half * 0.78
    img[inside, :3] = OLIVE * 0.38 * (0.85 + 0.3 * rng.random((int(inside.sum()), 1))); img[inside, 3] = 1
    for _ in range(26):   # sprays stamped over it, pointing outwards / forwards
        cy = rng.uniform(0.05, 0.95); cx = rng.uniform(-1, 1) * half_at(cy) * 0.9
        ang = math.atan2(1.0, cx * 2.5) + rng.normal(0, 0.25)
        sc = rng.uniform(0.35, 0.55) * w
        stamp(img, spray, cx * w + w / 2, cy * h, ang, sc, rng.uniform(0.85, 1.2))
    return (np.clip(img, 0, 1) * 255).astype(np.uint8)

def half_at(v): return 0.5 * (0.35 + 0.65 * v)

def stamp(img, spr, cx, cy, ang, size, bright):
    """Draw the spray texture rotated (its stem along `ang`, its root at cx, cy) over img, alpha 1 where solid."""
    h, w = img.shape[:2]; sh, sw = spr.shape[:2]
    ca, sa = math.cos(ang), math.sin(ang)
    r = int(size) + 2
    for py in range(max(0, int(cy - r)), min(h, int(cy + r))):
        for px in range(max(0, int(cx - r)), min(w, int(cx + r))):
            dx, dy = px + 0.5 - cx, py + 0.5 - cy
            u = (dx * sa - dy * ca) / size + 0.5      # across the stem
            vv = (dx * ca + dy * sa) / size            # along the stem
            if 0 <= u < 1 and 0 <= vv < 1:
                t = spr[int(vv * sh), int(u * sw)]
                if t[3] > 0.5: img[py, px, :3] = t[:3] * bright; img[py, px, 3] = 1

if __name__ == '__main__':
    m = gen()
    for k, (V, N, T, C, I) in m.items(): print(k, 'verts', len(V), 'tris', len(I))
    t = fringe_texture(); print('cluster texels solid %.0f %%' % (100 * (t[..., 3] > 128).mean()))
