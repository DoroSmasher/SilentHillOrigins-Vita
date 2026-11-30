/* The Vita GXM backend: texture descriptors, the swizzled draw copy, sampling (vrw_backend.h).
 * Moved from vrw/vrw_texture.c (gxm_format, gxm_texture, swizzled_copy) and vrw/vrw_draw.c
 * (address, sampler_of) without changing what they do.
 *
 * vrwb_texdesc on the Vita: the SceGxmTexture in its first 16 bytes, the rest 0 (vrw_gxm.h).
 *
 * The plain descriptor: sides 2^n (width at least 8) with rows exactly the natural row (the
 * texels' bytes rounded up to 4) are a plain linear texture, which the GPU repeats / mirrors
 * itself; other sizes are linear strided (the GPU only clamps them: the draw then repeats in
 * its program). P4 / P8 sample their palette (RGBA8888 entries). */
#include <stdint.h>
#include <string.h>
#include <psp2/gxm.h>
#include "vrw_backend.h"
#include "vrw_gxm.h"

static uint32_t log2u(uint32_t v){ uint32_t n = 0; while (v > 1u) { v >>= 1; n++; } return n; }
static int pow2(uint32_t v){ return v && !(v & (v - 1u)); }

/* bytes of the texels of one row (P4: two texels a byte), 0 = not a format of ours */
static uint32_t texel_row(uint8_t f, uint32_t w){
    switch (f) {
    case VRW_TEX_P4: return (w + 1u) / 2u;
    case VRW_TEX_P8: case VRW_TEX_P8_SWZ: return w;
    case VRW_TEX_RGBA8888: return w * 4u;
    case VRW_TEX_RGB888: return w * 3u;
    case VRW_TEX_RGBA5551: case VRW_TEX_RGB565: case VRW_TEX_RGBA4444: return w * 2u;
    default: return 0u;
    }
}
/* the Vita's natural row (GXM linear: a multiple of 4 bytes, at least 4) */
static uint32_t vita_row(uint8_t f, uint32_t w){ const uint32_t b = texel_row(f, w); return b ? (b + 3u) & ~3u : 0u; }

/* the driver's formats -> GXM (red in the low bits; the old gxm_format) */
static int gxm_format(uint8_t f, SceGxmTextureFormat *out){
    switch (f) {
    case VRW_TEX_P4: *out = SCE_GXM_TEXTURE_FORMAT_P4_ABGR; return 1;
    case VRW_TEX_P8: case VRW_TEX_P8_SWZ: *out = SCE_GXM_TEXTURE_FORMAT_P8_ABGR; return 1;
    case VRW_TEX_RGBA5551: *out = SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR; return 1;
    case VRW_TEX_RGB565: *out = SCE_GXM_TEXTURE_FORMAT_U5U6U5_BGR; return 1;
    case VRW_TEX_RGBA4444: *out = SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ABGR; return 1;
    case VRW_TEX_RGB888: *out = SCE_GXM_TEXTURE_FORMAT_U8U8U8_BGR; return 1;
    case VRW_TEX_RGBA8888: *out = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR; return 1;
    default: return 0;
    }
}

/* level 0 only: GXM linear strided textures have no mip chain */
int vrwb_texture_init(vrwb_texdesc *out, const vrwb_image *img){
    memset(out, 0, sizeof *out);
    SceGxmTextureFormat fmt;
    if (!img || !img->texels || !img->w || !img->h || !gxm_format(img->format, &fmt)) return 0;
    SceGxmTexture *t = vrw_gxm_tex(out);
    /* sizes 2^n (width at least 8): a plain linear texture, whose rows are exactly ours there; the
     * GPU repeats / mirrors it itself (a strided texture only clamps: the shader then repeats
     * with frac(), a dependent texture read on every pixel; vrw16d at the truck: 95% of 3D
     * draws, the GPU the frame's limit). Other sizes stay strided. */
    const int pot = img->w >= 8u && pow2(img->w) && pow2(img->h) && img->stride == vita_row(img->format, img->w);
    if (img->format == VRW_TEX_P8_SWZ) {   /* vrw103: the core wrote it swizzled */
        if (img->w != img->h || !pow2(img->w) || sceGxmTextureInitSwizzled(t, img->texels, fmt, img->w, img->h, 0) < 0) return 0;
    }
    else if (pot) { if (sceGxmTextureInitLinear(t, img->texels, fmt, img->w, img->h, 0) < 0) return 0; }
    else if (sceGxmTextureInitLinearStrided(t, img->texels, fmt, img->w, img->h, img->stride) < 0) return 0;
    /* as before the split: a paletted raster whose palette the driver does not hold yet is
     * described without one (the palette is set once it is stored) */
    if (img->palette && sceGxmTextureSetPalette(t, img->palette) < 0) return 0;
    return 1;
}

/* vrw22: the draw copy. A texture of 2^n sides (8..512) in P4, P8 or 8888 (rows exactly the
 * natural row) is drawn from a copy in 32-bit RGBA (the palette's colours, red in the low byte:
 * what the GPU read from the palette before) laid out in the GPU's swizzled order, which its
 * texture cache reads far better than rows (the old renderer did the same: fab47g). The core
 * keeps its own texels as they were and asks for the copy again after every change of the
 * texels or the palette. Swizzled order (checked on the console by the old renderer's
 * self-test, ngx_bench.inc): within a square of the shorter side, y in the even bits and x in
 * the odd bits of the index; the squares follow each other along the longer side. */
#define SWZ_MAX 512u
/* vrw22c: made in tiles of t x t texels (t = the shorter side, at most 32): an aligned tile of
 * 2^n sides is one contiguous run of the swizzled order, so a 4 KB scratch holds it (vrw22's 1 MB
 * scratch took the last free memory: the mesh pool, then the movie player failed) */
#define SWZ_TILE 32u
uint32_t vrwb_texture_copy_bytes(const vrwb_image *img){
    if (!img || !img->texels) return 0u;
    const uint32_t w = img->w, h = img->h;
    const int p4 = img->format == VRW_TEX_P4, p8 = img->format == VRW_TEX_P8;
    if (p4 || p8) { if (!img->palette) return 0u; }
    else if (img->format != VRW_TEX_RGBA8888) return 0u;
    if (w < 8u || h < 8u || w > SWZ_MAX || h > SWZ_MAX || !pow2(w) || !pow2(h)) return 0u;
    if (img->stride != vita_row(img->format, w)) return 0u;   /* the old path made the copy only for a plain linear texture */
    return w * h * 4u;
}

int vrwb_texture_copy(void *dst, const vrwb_image *img, vrwb_texdesc *out){
    const uint32_t bytes = vrwb_texture_copy_bytes(img);
    if (!dst || !bytes) return 0;
    const uint32_t w = img->w, h = img->h;
    const int p4 = img->format == VRW_TEX_P4, p8 = img->format == VRW_TEX_P8;
    const uint8_t *texels = (const uint8_t *)img->texels;
    uint8_t *to = (uint8_t *)dst;
    static uint32_t tx[SWZ_MAX], ty[SWZ_MAX];
    const uint32_t s = w < h ? w : h, k = log2u(s), ss = s * s;
    for (uint32_t x = 0; x < w; x++) {
        uint32_t m = 0; const uint32_t lo = x & (s - 1u);
        for (uint32_t b = 0; b < k; b++) m |= ((lo >> b) & 1u) << (2u * b + 1u);
        tx[x] = m + (w > h ? (x >> k) * ss : 0u);
    }
    for (uint32_t y = 0; y < h; y++) {
        uint32_t m = 0; const uint32_t lo = y & (s - 1u);
        for (uint32_t b = 0; b < k; b++) m |= ((lo >> b) & 1u) << (2u * b);
        ty[y] = m + (w > h ? 0u : (y >> k) * ss);
    }
    /* the texels may be in memory uncached for the CPU (CDRAM): the palette and each row piece
     * are read in one block copy, a tile is written in one */
    static uint8_t pal[1024], row[SWZ_TILE * 4u];
    static uint32_t tile[SWZ_TILE * SWZ_TILE];
    if (p4 || p8) memcpy(pal, img->palette, p8 ? 1024u : 64u);
    const uint32_t t = s < SWZ_TILE ? s : SWZ_TILE;
    const uint32_t piece = p8 ? t : p4 ? t / 2u : t * 4u;
    for (uint32_t y0 = 0; y0 < h; y0 += t) for (uint32_t x0 = 0; x0 < w; x0 += t) {
        const uint32_t base = tx[x0] + ty[y0], skip = p8 ? x0 : p4 ? x0 / 2u : x0 * 4u;
        for (uint32_t y = 0; y < t; y++) {
            memcpy(row, texels + (y0 + y) * img->stride + skip, piece);
            const uint32_t r = ty[y0 + y] - ty[y0];
            for (uint32_t x = 0; x < t; x++) {
                uint32_t c;
                if (p8) memcpy(&c, pal + 4u * row[x], 4);
                else if (p4) memcpy(&c, pal + 4u * (x & 1u ? row[x >> 1] >> 4 : row[x >> 1] & 15u), 4);   /* the first texel in the low nibble */
                else memcpy(&c, row + 4u * x, 4);
                tile[tx[x0 + x] - tx[x0] + r] = c;
            }
        }
        memcpy(to + 4u * base, tile, t * t * 4u);
    }
    vrwb_texdesc d; memset(&d, 0, sizeof d);
    if (sceGxmTextureInitSwizzled(vrw_gxm_tex(&d), dst, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 0) < 0) return 0;   /* out kept: the plain one */
    *out = d;   /* no palette: its colours are in the copy */
    return 1;
}

/* the driver's addressing -> GXM (the old address(): border keeps no border colour, clamps) */
static SceGxmTextureAddrMode address(unsigned v){
    switch (v) {
    case VRW_ADDR_WRAP: return SCE_GXM_TEXTURE_ADDR_REPEAT;
    case VRW_ADDR_MIRROR: return SCE_GXM_TEXTURE_ADDR_MIRROR;
    default: return SCE_GXM_TEXTURE_ADDR_CLAMP;   /* VRW_ADDR_CLAMP, VRW_ADDR_BORDER */
    }
}
/* the sampler of a texture from a filter and U / V addressing (the old sampler_of): a mode GXM
 * refuses (REPEAT / MIRROR on a strided texture) becomes CLAMP; a refused repeat is returned
 * (bit 0 U, bit 1 V: the draw's program repeats), a refused mirror or border counted in *lost */
unsigned vrwb_texture_sampler(vrwb_texdesc *d, unsigned filter, unsigned addr_u, unsigned addr_v, unsigned *lost){
    SceGxmTexture *t = vrw_gxm_tex(d);
    const SceGxmTextureFilter f = filter == VRW_FILTER_NEAREST ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR;   /* one level */
    sceGxmTextureSetMinFilter(t, f); sceGxmTextureSetMagFilter(t, f);
    unsigned wrap = 0, lost_here = 0;
    if (sceGxmTextureSetUAddrMode(t, address(addr_u)) < 0) {
        sceGxmTextureSetUAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
        if (addr_u == VRW_ADDR_WRAP) wrap |= 1u;
        if (addr_u == VRW_ADDR_MIRROR || addr_u == VRW_ADDR_BORDER) lost_here++;
    }
    if (sceGxmTextureSetVAddrMode(t, address(addr_v)) < 0) {
        sceGxmTextureSetVAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
        if (addr_v == VRW_ADDR_WRAP) wrap |= 2u;
        if (addr_v == VRW_ADDR_MIRROR || addr_v == VRW_ADDR_BORDER) lost_here++;
    }
    if (lost) *lost += lost_here;
    return wrap;
}

void vrwb_texture_info(const vrwb_texdesc *d, uint32_t *w, uint32_t *h, int *pal){
    const SceGxmTexture *t = vrw_gxm_ctex(d);
    if (w) *w = sceGxmTextureGetWidth(t);
    if (h) *h = sceGxmTextureGetHeight(t);
    if (pal) {
        const uint32_t bf = (uint32_t)sceGxmTextureGetFormat(t) & 0xFF000000u;   /* the base format (gxm.h: its top byte) */
        *pal = bf == SCE_GXM_TEXTURE_BASE_FORMAT_P4 || bf == SCE_GXM_TEXTURE_BASE_FORMAT_P8;
    }
}
