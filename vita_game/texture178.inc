/* Claude 178: CLUT textures without needless re-decodes (renderer.c).
 *
 * c78d census at the Alchemilla entrance: 7 CLUT4 textures re-decoded every
 * frame, every time for "clut changed" (texels and entries unchanged), about
 * 14.7 ms per frame; their palettes are 64 bytes each, packed four to a
 * 256-byte write granule (08E48010..08E481D0).
 *
 * 1. tex178_clut_same: a cache entry whose texels are unchanged but whose
 *    palette granules were written is a hit when the palette bytes the decode
 *    reads ([addr, ((start|mask)+1) * entry bytes), the c72 range) equal the
 *    copy kept at its last decode: the decode would produce the same texels.
 * 2. tex178_decode: CLUT4/CLUT8 decode by swizzle block through a raw-value
 *    lookup table, the alpha bounds from the raw values actually present.
 *    Only when the texture and palette ranges are fully mapped (the old path
 *    would pad nothing); anything else returns 0 for psp_render_decode_*.
 * tests/texture178_test.c compares both with repo/src/render.c. Flag:
 * tex178_enabled. */
#include <psprecomp/os.h>
int tex178_enabled = 1;
static uint8_t tex178_clut[128][1024];
static uint16_t tex178_clut_len[128];
static uint64_t tex178_same, tex178_diff, tex178_fast, tex178_fast_texels, tex178_fast_us;

static uint32_t tex178_expand16(uint32_t p, int fmt) {   /* render.c expand16 */
    uint32_t r, g, b, a;
    switch (fmt) {
    case 0: r = p & 0x1F; r = (r << 3) | (r >> 2); g = (p >> 5) & 0x3F; g = (g << 2) | (g >> 4);
            b = (p >> 11) & 0x1F; b = (b << 3) | (b >> 2); a = 0xFF; break;
    case 1: r = p & 0x1F; r = (r << 3) | (r >> 2); g = (p >> 5) & 0x1F; g = (g << 3) | (g >> 2);
            b = (p >> 10) & 0x1F; b = (b << 3) | (b >> 2); a = (p >> 15) ? 0xFF : 0x00; break;
    default: r = p & 0xF; r = (r << 4) | r; g = (p >> 4) & 0xF; g = (g << 4) | g;
            b = (p >> 8) & 0xF; b = (b << 4) | b; a = (p >> 12) & 0xF; a = (a << 4) | a; break;
    }
    return (a << 24) | (b << 16) | (g << 8) | r;
}

static uint32_t tex178_clut_range(const psp_clut_state *c) {
    if (!c->addr || c->mask < 0 || c->mask > 255 || c->start < 0) return 0;
    const uint64_t n = ((uint64_t)((uint32_t)c->start | (uint32_t)c->mask) + 1u) * (c->fmt == 3 ? 4u : 2u);
    return n <= sizeof tex178_clut[0] ? (uint32_t)n : 0u;
}
static int tex178_clut_same(unsigned slot, const psp_clut_state *c, uint64_t *clut_generation, uint64_t now) {
    if (!tex178_enabled || slot >= 128) return 0;
    const uint32_t n = tex178_clut_range(c);
    if (!n || tex178_clut_len[slot] != n) return 0;
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(c->addr, n);
    if (!p || psp_mem_mapped_span(c->addr) < n) return 0;
    if (memcmp(p, tex178_clut[slot], n)) { tex178_diff++; return 0; }
    *clut_generation = now; tex178_same++;
    return 1;
}
static void tex178_clut_save(unsigned slot, const psp_clut_state *c) {
    if (slot >= 128) return;
    tex178_clut_len[slot] = 0;
    const uint32_t n = tex178_clut_range(c);
    const uint8_t *p = n ? (const uint8_t *)psp_mem_ptr(c->addr, n) : NULL;
    if (!p || psp_mem_mapped_span(c->addr) < n) return;
    memcpy(tex178_clut[slot], p, n); tex178_clut_len[slot] = (uint16_t)n;
}

/* render.c swizzled_byte for one texture. */
static uint32_t tex178_off(int swz, uint32_t bx, uint32_t y, uint32_t pitch) {
    if (!swz || pitch < 16) return y * pitch + bx;
    return ((y / 8) * (pitch / 16) + (bx / 16)) * 128u + (y % 8) * 16u + (bx % 16);
}
static size_t tex178_decode(const psp_tex_state *t, const psp_clut_state *c, uint32_t *out, size_t cap,
                            int *out_w, int *out_h, float *alpha_lo, float *alpha_hi) {
    if (!tex178_enabled || (t->fmt != 4 && t->fmt != 5)) return 0;
    const int w = t->w, h = t->h;
    if (w <= 0 || h <= 0 || (size_t)w * (size_t)h > cap || (int)t->stride <= 0) return 0;
    if (c->mask < 0 || c->mask > 255 || c->shift < 0 || c->shift > 31 || c->start < 0) return 0;
    const uint64_t at = psp_os_mono_ns();
    const uint32_t hb = t->fmt == 4 ? 1u : 2u, pitch = (uint32_t)t->stride * hb / 2u;
    const int swz = t->swizzled != 0;
    const uint64_t need = (uint64_t)tex178_off(swz, (uint32_t)(w - 1) * hb / 2u, (uint32_t)h - 1u, pitch) + 1u;
    if (need > psp_mem_mapped_span(t->addr)) return 0;
    const uint8_t *src = (const uint8_t *)psp_mem_ptr(t->addr, (uint32_t)need);
    const uint32_t cb = c->fmt == 3 ? 4u : 2u;
    const uint64_t cn = ((uint64_t)((uint32_t)c->start | (uint32_t)c->mask) + 1u) * cb;
    if (!src || !c->addr || cn > psp_mem_mapped_span(c->addr)) return 0;
    const uint8_t *cp = (const uint8_t *)psp_mem_ptr(c->addr, (uint32_t)cn);
    if (!cp) return 0;
    /* lut: raw texel value -> colour, as decode_bulk computes it */
    uint32_t lut[256]; const unsigned raws = t->fmt == 4 ? 16u : 256u;
    for (unsigned r = 0; r < raws; r++) {
        const unsigned k = (r >> c->shift) & (unsigned)c->mask;
        uint32_t raw = 0; memcpy(&raw, cp + (size_t)(k | (unsigned)c->start) * cb, cb);
        lut[r] = cb == 4 ? raw : tex178_expand16(raw, c->fmt);
    }
    uint8_t seen[256] = {0};
    for (int y = 0; y < h; y++) {
        uint32_t *o = out + (size_t)y * (size_t)w;
        if (t->fmt == 4) {
            for (int x = 0; x < w; x += 2) {
                const uint8_t b = src[tex178_off(swz, (uint32_t)x / 2u, (uint32_t)y, pitch)];
                o[x] = lut[b & 15u]; seen[b & 15u] = 1;
                if (x + 1 < w) { o[x + 1] = lut[b >> 4]; seen[b >> 4] = 1; }
            }
        } else {
            for (int x = 0; x < w; x++) {
                const uint8_t b = src[tex178_off(swz, (uint32_t)x, (uint32_t)y, pitch)];
                o[x] = lut[b]; seen[b] = 1;
            }
        }
    }
    float lo = 1, hi = 0;
    for (unsigned r = 0; r < raws; r++) if (seen[r]) {
        const float a = (lut[r] >> 24) / 255.f;
        if (a < lo) lo = a;
        if (a > hi) hi = a;
    }
    *alpha_lo = lo; *alpha_hi = hi; *out_w = w; *out_h = h;
    tex178_fast++; tex178_fast_texels += (uint64_t)w * (uint64_t)h; tex178_fast_us += (psp_os_mono_ns() - at) / 1000u;
    return (size_t)w * (size_t)h;
}
static void tex178_report(uint64_t frame) {
    if (tex178_same || tex178_diff || tex178_fast)
        fprintf(stderr, "PERF TEX178 frame=%llu clut_same=%llu clut_diff=%llu fast_decodes=%llu fast_texels=%llu fast_ms=%.3f enabled=%d\n",
                (unsigned long long)frame, (unsigned long long)tex178_same, (unsigned long long)tex178_diff,
                (unsigned long long)tex178_fast, (unsigned long long)tex178_fast_texels, tex178_fast_us / 1000.0, tex178_enabled);
    tex178_same = tex178_diff = tex178_fast = tex178_fast_texels = tex178_fast_us = 0;
}
