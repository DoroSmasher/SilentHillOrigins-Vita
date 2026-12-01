"""Bakes our two Maine conifers (conifer_gen: balsam fir, red spruce; mixed in
the forest) into a C header for the driver core (vrw/vrw_veg_conifers.h): per kind vrw_mvtx vertices (model space:
crown bottom y 0, tip y 1, radius 1), uint16 triangle indices, an opaque core texture and a cut-out fringe texture,
and the kind's width (the crown's radius against the original tree's). Vertex colour = shade (grey); the textures
carry the colour, the draw's colour the original tree's light."""
import sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import conifer_gen as cg
from spruce_export import arr_mvtx, arr_u16, arr_u8

KINDS = (('fir', 'balsam_fir'), ('rsp', 'red_spruce'))
TARGET = 0.29   # the crown's mean brightness (the original needles: 0.300)

def shade(C, colour):
    g = C[:, :3].astype(float) / 255.0 / np.array(colour) * 0.9
    g = np.clip(g.mean(1, keepdims=True), 0, 1)
    return np.concatenate([(np.repeat(g, 3, 1) * 255).astype(np.uint8), np.full((len(C), 1), 255, np.uint8)], 1)

if __name__ == '__main__':
    L = ['/* vrw121: our own Maine conifers (veg_assets/conifer_gen.py + conifer_export.py; no game data): balsam fir (fir) and',
         ' * red spruce (rsp), mixed. Model space: crown bottom y 0, tip y 1, widest radius 1 (times VEG_<K>_WIDTH). The core is',
         ' * opaque; the fringe (the skirts\' needle edges) is cut out. */']
    for p, kind in KINDS:
        k = cg.KINDS[kind]; m = cg.gen(kind)
        V, N, T, C, I = m['core']; FV, FN, FT, FC, FI = m['fringe']
        assert len(V) < 65536 and len(FV) < 65536
        # the textures' gain: the crown's mean brightness (texture x the vertex shade) as the original needles' (lum 0.30;
        # TARGET a little under it: no sky shows through ours). vrw121: without it the fir was at 47 %, the spruce 55 %.
        sh = shade(C, k['colour'])[:, 0].astype(float).mean() / 255.0
        tex0 = cg.texture(kind).astype(float) / 255.0
        lum = (np.clip(tex0[..., :3], 0, 1).mean((0, 1)) * sh) @ np.array([0.299, 0.587, 0.114])
        gain = TARGET / max(lum, 1e-6)
        tex = cg.texture(kind).astype(float); tex[..., :3] *= gain; tex = np.clip(tex, 0, 255).astype(np.uint8)
        ftex = cg.fringe_texture(kind).astype(float); ftex[..., :3] *= gain; ftex = np.clip(ftex, 0, 255).astype(np.uint8)
        got = (tex[..., :3].astype(float).mean((0, 1)) / 255.0 * sh) @ np.array([0.299, 0.587, 0.114])
        print(kind, 'texture gain %.2f, crown brightness %.3f (original 0.300)' % (gain, got))
        P = p.upper()
        L += ['#define VEG_%s_WIDTH %.3ff' % (P, k['width']),
              '#define VEG_%s_TEX_W %d' % (P, tex.shape[1]), '#define VEG_%s_TEX_H %d' % (P, tex.shape[0]),
              '#define VEG_%s_FTEX_W %d' % (P, ftex.shape[1]), '#define VEG_%s_FTEX_H %d' % (P, ftex.shape[0])]
        L += arr_mvtx('veg_%s_core_v' % p, V, N, T, shade(C, k['colour'])); L += arr_u16('veg_%s_core_i' % p, I)
        L += arr_mvtx('veg_%s_fringe_v' % p, FV, FN, FT, shade(FC, k['colour'])); L += arr_u16('veg_%s_fringe_i' % p, FI)
        L += arr_u8('veg_%s_tex' % p, tex); L += arr_u8('veg_%s_ftex' % p, ftex)
        print(kind, 'core', len(I), 'tris, fringe', len(FI), 'tris')
    open(sys.argv[1], 'w', newline='\n').write('\n'.join(L) + '\n')
