"""Own eastern hemlock, v4 (2026-11-17): the chosen look (hemlock_gen v2: bare branches, flat sprays on
their outer part, drooping) with NO cut-out at all: every spray is an opaque polygon whose toothed outline is
the lace (side twigs pointing forward), so the GPU keeps its hidden-surface removal and shades each visible
pixel once. The original tree's cards (alpha test) cost 2.94 ms at the truck (vrw84d).
Budget: about 3 000 triangles a tree, one face each (the driver draws ours unculled) (fans of 10 triangles, fewer and bigger sprays than v2).
Same contract as spruce_gen: model space crown bottom y = 0, tip y = 1, widest radius 1;
gen() -> dict(core=(V,N,T,C,I), fringe=(empty)); texture() is an atlas: the needles, a bark patch in the corner."""
import numpy as np, math
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hemlock_gen as h2

SEED = 11
OLIVE = h2.OLIVE
BARK_UV = (0.97, 0.97)     # the atlas's bark texel block (bottom right)
TEETH = 3                  # side twigs a side of a spray

Mesh = h2.Mesh
leader, branch_point = h2.leader, h2.branch_point

def twig(core, a, b, r, col):
    ax = b - a; ax /= np.linalg.norm(ax) + 1e-9
    s1 = np.cross(ax, [0, 1, 0]); s1 /= np.linalg.norm(s1) + 1e-9
    s2 = np.cross(ax, s1)
    for sd in (s1, s2):
        for nn in (sd,):   # one face: the driver draws ours with no culling
            i0 = core.v(a - sd * r, nn, BARK_UV, col); i1 = core.v(a + sd * r, nn, BARK_UV, col)
            i2 = core.v(b - sd * r * 0.4, nn, BARK_UV, col); i3 = core.v(b + sd * r * 0.4, nn, BARK_UV, col)
            core.I += [(i0, i1, i3), (i0, i3, i2)]

def spray(core, at, d, size, lit, rng, tilt=0.0):
    """An opaque fan: root at `at`, stem along d, a toothed outline (TEETH twig tips a side, pointing forward,
    notches between), the far end drooping. A triangle fan from the root; both faces (seen from below too)."""
    side = np.array([-d[2], 0.0, d[0]]); up = np.array([0, 1, 0])
    L = size
    def prof(v): return 0.46 * math.sin(math.pi * min(1.0, v * 0.9 + 0.15))   # the half-width (in L) along the stem
    pts = []   # (v along, x across) in units of L
    for sgn in (-1.0, 1.0):
        row = []
        for k in range(TEETH):
            v0 = (k + 0.5) / (TEETH + 0.5)
            tipv = min(1.0, v0 + 0.12)                         # the twig's tip a little forward of where it leaves
            row.append((tipv, sgn * prof(tipv) * rng.uniform(0.85, 1.05)))
            nv = (k + 1.0) / (TEETH + 0.5)
            row.append((nv, sgn * prof(nv) * 0.45))           # the notch
        pts.append(row)
    outline = [(0.02, -0.06)] + pts[0] + [(1.0, 0.0)] + pts[1][::-1] + [(0.02, 0.06)]
    def place(v, x):
        return at + d * (v * L) + side * (x * L) - up * (0.18 * L * v * v) + up * (tilt * x * L)
    n = up + side * tilt
    col_root = OLIVE * lit * 0.70; col_out = OLIVE * lit * rng.uniform(0.95, 1.12)
    for face in (1,):   # one face: the driver draws ours with no culling (vrw_veg.c)
        nn = n * face
        r = core.v(place(0.0, 0.0), nn, (0.5, 0.0), col_root)
        ids = [core.v(place(v, x), nn, (0.5 + x, v * 0.94), col_out) for v, x in outline]
        for a, b in zip(ids, ids[1:]):
            core.I.append((r, a, b) if face > 0 else (r, b, a))

def gen(branches=44):
    rng = np.random.default_rng(SEED)
    core = Mesh()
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
        twig(core, base, tip, 0.005 + 0.004 * length, OLIVE * 0.8)
        bare = 0.18 + 0.12 * rng.random()
        nspr = max(2, int(2 + 3 * length))
        for j in range(nspr):
            s = bare + (1.0 - bare) * (j + 0.5 * rng.random()) / nspr
            p = branch_point(base, d, length, droop, s)
            size = (0.30 + 0.36 * length) * (0.8 + 0.4 * rng.random())
            sd = -1.0 if j % 2 else 1.0
            fd = d * 0.6 + side * sd * 0.8; fd /= np.linalg.norm(fd)
            spray(core, p, fd, size, lit, rng, tilt=0.25 * rng.standard_normal())
        spray(core, tip - d * 0.08 * length, d, (0.26 + 0.32 * length), lit * 1.05, rng)
    spray(core, leader(0.92) + np.array([0, 0.92, 0]), np.array([1.0, 0, 0]), 0.12, 1.1, rng)
    empty = (np.zeros((0, 3)), np.zeros((0, 3)), np.zeros((0, 2)), np.zeros((0, 4), np.uint8), np.zeros((0, 3), int))
    return dict(core=core.done(), fringe=empty)

def texture(w=64, h=64):
    """Opaque atlas: v2's spray pattern with every texel solid (the gaps filled with the shaded inside colour),
    the bottom-right 4x4 texels bark."""
    t = h2.fringe_texture(w, h).astype(float) / 255.0
    rng = np.random.default_rng(9)
    hole = t[..., 3] < 0.5
    t[hole, :3] = OLIVE * 0.40 * (0.8 + 0.4 * rng.random((int(hole.sum()), 1)))
    t[..., 3] = 1.0
    t[-4:, -4:, :3] = h2.BARK / OLIVE.mean() * OLIVE.mean()
    return (np.clip(t, 0, 1) * 255).astype(np.uint8)

def fringe_texture(w=8, h=8):
    return np.zeros((h, w, 4), np.uint8)

if __name__ == '__main__':
    m = gen()
    for k, (V, N, T, C, I) in m.items(): print(k, 'verts', len(V), 'tris', len(I))

def gen_budget(branches, sides, teeth, planes, seed=SEED):
    """v5 (2026-11-17, the triangle budget): `branches` branches, each with `sides` sprays along it (alternating
    left / right) plus one at its end, `teeth` twig tips a side of a spray (4 * teeth + 2 triangles), the bare
    branch as `planes` crossed quads (2 triangles each). The sprays grow when there are fewer of them (the
    crown's covered area stays about the same: it costs nothing while opaque)."""
    global TEETH
    keep = TEETH; TEETH = teeth
    rng = np.random.default_rng(seed)
    core = Mesh()
    golden = math.pi * (3.0 - math.sqrt(5.0))
    grow = math.sqrt((44.0 * 4.0) / (branches * (sides + 1)))   # v4 had ~44 x 4 sprays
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
        ax = tip - base; ax /= np.linalg.norm(ax) + 1e-9
        s1 = np.cross(ax, [0, 1, 0]); s1 /= np.linalg.norm(s1) + 1e-9; s2 = np.cross(ax, s1)
        r = 0.005 + 0.004 * length
        for sd in (s1, s2)[:planes]:
            i0 = core.v(base - sd * r, sd, BARK_UV, OLIVE * 0.8); i1 = core.v(base + sd * r, sd, BARK_UV, OLIVE * 0.8)
            i2 = core.v(tip - sd * r * 0.4, sd, BARK_UV, OLIVE * 0.8); i3 = core.v(tip + sd * r * 0.4, sd, BARK_UV, OLIVE * 0.8)
            core.I += [(i0, i1, i3), (i0, i3, i2)]
        bare = 0.25 + 0.12 * rng.random()
        for j in range(sides):
            s = bare + (0.92 - bare) * (j + 0.5 + 0.3 * (rng.random() - 0.5)) / sides
            p = branch_point(base, d, length, droop, s)
            size = min(0.9 * length + 0.1, grow * (0.30 + 0.36 * length)) * (0.85 + 0.3 * rng.random())
            sd = -1.0 if j % 2 else 1.0
            fd = d * 0.6 + side * sd * 0.8; fd /= np.linalg.norm(fd)
            spray(core, p, fd, size, lit, rng, tilt=0.25 * rng.standard_normal())
        spray(core, tip - d * 0.10 * length, d, min(0.9 * length + 0.1, grow * (0.26 + 0.32 * length)), lit * 1.05, rng)
    spray(core, leader(0.92) + np.array([0, 0.92, 0]), np.array([1.0, 0, 0]), 0.12, 1.1, rng)
    TEETH = keep
    empty = (np.zeros((0, 3)), np.zeros((0, 3)), np.zeros((0, 2)), np.zeros((0, 4), np.uint8), np.zeros((0, 3), int))
    return dict(core=core.done(), fringe=empty)
