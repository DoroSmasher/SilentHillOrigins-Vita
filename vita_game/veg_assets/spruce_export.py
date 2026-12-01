"""Bakes our spruce (gen.py) into a C header for the driver core: vrw_mvtx vertices (model space: crown
bottom y 0, tip y 1, radius 1), uint16 triangle indices, two RGBA8 textures. Vertex colour = shade (grey):
the texture carries the colour, the draw's colour the original tree's light."""
import sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spruce_gen as gen

def arr_mvtx(name, V, N, T, C):
    out = ['static const vrw_mvtx %s[%d] = {' % (name, len(V))]
    for v, n, t, c in zip(V, N, T, C):
        out.append('    { %.5ff, %.5ff, %.5ff, %.4ff, %.4ff, { %d, %d, %d, %d }, { %.4ff, %.4ff, %.4ff } },' % (v[0], v[1], v[2], t[0], t[1], c[0], c[1], c[2], c[3], n[0], n[1], n[2]))
    out.append('};'); return out

def arr_u16(name, I):
    f = I.reshape(-1); out = ['static const uint16_t %s[%d] = {' % (name, len(f))]
    for k in range(0, len(f), 24): out.append('    ' + ', '.join(str(int(x)) for x in f[k:k + 24]) + ',')
    out.append('};'); return out

def arr_u8(name, img):
    f = img.reshape(-1); out = ['static const uint8_t %s[%d] = {' % (name, len(f))]
    for k in range(0, len(f), 32): out.append('    ' + ','.join(str(int(x)) for x in f[k:k + 32]) + ',')
    out.append('};'); return out

def shade(C):
    g = C[:, :3].astype(float) / 255.0 / gen.OLIVE * 0.9   # the olive taken out: what is left is light and shade
    g = np.clip(g.mean(1, keepdims=True), 0, 1)
    return np.concatenate([(np.repeat(g, 3, 1) * 255).astype(np.uint8), np.full((len(C), 1), 255, np.uint8)], 1)

if __name__ == '__main__':
    m = gen.gen()
    V, N, T, C, I = m['core']; FV, FN, FT, FC, FI = m['fringe']
    tex = gen.texture().astype(float); tex[..., :3] *= 1.25; tex = np.clip(tex, 0, 255).astype(np.uint8)
    ftex = gen.fringe_texture().astype(float); ftex[..., :3] *= 1.25; ftex = np.clip(ftex, 0, 255).astype(np.uint8)
    L = ['/* vrw95: our own spruce (generated offline; no game data). Model space: crown bottom',
         ' * y 0, tip y 1, widest radius 1. The core is opaque; the fringe (the skirts\' needle edges) is cut out. */',
         '#define VEG_SPRUCE_TEX_W %d' % tex.shape[1], '#define VEG_SPRUCE_TEX_H %d' % tex.shape[0],
         '#define VEG_SPRUCE_FTEX_W %d' % ftex.shape[1], '#define VEG_SPRUCE_FTEX_H %d' % ftex.shape[0]]
    L += arr_mvtx('veg_spruce_core_v', V, N, T, shade(C)); L += arr_u16('veg_spruce_core_i', I)
    L += arr_mvtx('veg_spruce_fringe_v', FV, FN, FT, shade(FC)); L += arr_u16('veg_spruce_fringe_i', FI)
    L += arr_u8('veg_spruce_tex', tex); L += arr_u8('veg_spruce_ftex', ftex)
    open(sys.argv[1], 'w', newline='\n').write('\n'.join(L) + '\n')
    print('core', len(V), 'verts', len(I), 'tris; fringe', len(FV), 'verts', len(FI), 'tris')
