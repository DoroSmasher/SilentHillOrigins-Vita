"""Bakes our hemlock v5a (hemlock4_gen.gen_budget(32, 3, 2, 1)) into a C header
for the driver core (vrw/vrw_veg_hemlock.h): vrw_mvtx vertices (model space: crown bottom y 0, tip y 1, radius 1),
uint16 triangle indices, one RGBA8 texture (an atlas: needles, a bark patch). Opaque only: no fringe, no alpha test.
Vertex colour = shade (grey); the texture carries the colour, the draw's colour the original tree's light."""
import sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hemlock4_gen as gen
from spruce_export import arr_mvtx, arr_u16, arr_u8

BUDGET = (32, 3, 2, 1)   # v5a: 32 branches, 3 sprays along each + 1 at its end, 2 teeth a side, 1 bark plane

def shade(C):
    g = C[:, :3].astype(float) / 255.0 / gen.OLIVE * 0.9
    g = np.clip(g.mean(1, keepdims=True), 0, 1)
    return np.concatenate([(np.repeat(g, 3, 1) * 255).astype(np.uint8), np.full((len(C), 1), 255, np.uint8)], 1)

if __name__ == '__main__':
    m = gen.gen_budget(*BUDGET)
    V, N, T, C, I = m['core']
    assert len(V) < 65536
    tex = gen.texture().astype(float); tex[..., :3] *= 1.25; tex = np.clip(tex, 0, 255).astype(np.uint8)
    L = ['/* vrw118: our own hemlock v5a (veg_assets/hemlock4_gen.py gen_budget%s + hemlock_export.py; no game data).' % (BUDGET,),
         ' * Model space: crown bottom y 0, tip y 1, widest radius 1. All opaque: no cut-out (the GPU keeps its hidden-surface removal). */',
         '#define VEG_HEMLOCK_TEX_W %d' % tex.shape[1], '#define VEG_HEMLOCK_TEX_H %d' % tex.shape[0]]
    L += arr_mvtx('veg_hemlock_core_v', V, N, T, shade(C)); L += arr_u16('veg_hemlock_core_i', I)
    L += arr_u8('veg_hemlock_tex', tex)
    open(sys.argv[1], 'w', newline='\n').write('\n'.join(L) + '\n')
    print('hemlock', len(V), 'verts', len(I), 'tris; texture', tex.shape)
