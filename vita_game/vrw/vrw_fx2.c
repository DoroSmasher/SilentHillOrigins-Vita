/* The Vita RenderWare driver: screen effects, part 2 (postfx, step 1). Rules: VRW_RULES_RU.md.
 * The interface: vrw_fx2.h. What it adds to vrw29's passes (vrw_draw.c):
 *
 *  - effect images: a texture the caller computed (RGBA, 2^n sides), copied once into the
 *    driver's GPU-readable memory and described by the backend as any texture (a plain linear
 *    texture of 2^n sides: the GPU repeats it itself);
 *  - effect draws: triangles recorded in the frame's order like an Im2D draw, but with their own
 *    blend and none of the render states (no depth, no alpha test, no stencil, no cull), positions
 *    0..1 of the current pass's target (the same clip space for the picture, the screen and an
 *    effect target), sampling the effect source / program state of vrw_draw.c, an image, or
 *    nothing;
 *  - the frame so far as a source. A frame's draws before its first pass are its picture, which
 *    the passes can sample. After a screen pass started, what it holds can not be sampled: an
 *    effect that reads the screen then gets that screen pass sent into an effect target instead
 *    (the pass is only a record until the frame is drawn: its draws are clip space, the same in
 *    any target), and a new screen pass starts with that target copied. Two targets in turn: a
 *    pass never reads the target it writes. A pass sent there loses depth (effect targets have
 *    none): its 3D draws are counted (snap_3d). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"

#define SAME(a, b) ((int)(a) == (int)(b))   /* two enumerations: compared as numbers */
_Static_assert(SAME(VRW_FXB_ZERO, VRW_BLEND_ZERO) && SAME(VRW_FXB_ONE, VRW_BLEND_ONE) && SAME(VRW_FXB_SRC_COLOUR, VRW_BLEND_SRC_COLOUR) &&
               SAME(VRW_FXB_ONE_MINUS_SRC_COLOUR, VRW_BLEND_ONE_MINUS_SRC_COLOUR) && SAME(VRW_FXB_SRC_ALPHA, VRW_BLEND_SRC_ALPHA) &&
               SAME(VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_BLEND_ONE_MINUS_SRC_ALPHA) && SAME(VRW_FXB_DST_COLOUR, VRW_BLEND_DST_COLOUR) &&
               SAME(VRW_FXB_ONE_MINUS_DST_COLOUR, VRW_BLEND_ONE_MINUS_DST_COLOUR) && SAME(VRW_FXB_DST_ALPHA, VRW_BLEND_DST_ALPHA) &&
               SAME(VRW_FXB_ONE_MINUS_DST_ALPHA, VRW_BLEND_ONE_MINUS_DST_ALPHA), "vrw_fx2.h blend factors = vrw_job.h's");
_Static_assert(SAME(VRW_FXE_ADD, VRW_EQ_ADD) && SAME(VRW_FXE_SUBTRACT, VRW_EQ_SUBTRACT) && SAME(VRW_FXE_REVERSE_SUBTRACT, VRW_EQ_REVERSE_SUBTRACT),
               "vrw_fx2.h equations = vrw_job.h's");
_Static_assert(SAME(VRW_FXS_NEAREST, VRW_FILTER_NEAREST) && SAME(VRW_FXS_LINEAR, VRW_FILTER_LINEAR) && SAME(VRW_FXS_WRAP, VRW_ADDR_WRAP) &&
               SAME(VRW_FXS_MIRROR, VRW_ADDR_MIRROR) && SAME(VRW_FXS_CLAMP, VRW_ADDR_CLAMP), "vrw_fx2.h sampling = vrw_job.h's");
_Static_assert(SAME(VRW_FXP_LUT_RGB, VRW_FX_LUT_RGB) && SAME(VRW_FXP_LUT_CHANNEL, VRW_FX_LUT_CHANNEL) && SAME(VRW_FXP_CONST, VRW_FX_CONST) && SAME(VRW_FXP_NOISE, VRW_FX_NOISE) && SAME(VRW_FXP_FOG_SLICE, VRW_FX_FOG_SLICE),
               "vrw_fx2.h programs = vrw_job.h's");

#undef SAME

enum { MAX_FXV = 64u, MAX_FXI = 192u };
static struct { vrwb_mem mem; vrwb_texdesc tex; int ready; uint8_t live, fmt, locked; uint32_t w, h, pal_bytes; } IMG[VRW_FX_IMAGES];   /* live: written in place (vrw_fx_image_lock) */
/* the snapshot targets; this frame: the screen pass this file started last and what it copied */
static struct { unsigned a, b; uint32_t w, h; int ready; int pass; unsigned from; } SN = { .pass = -1 };
static struct {
    uint64_t images, image_refused, draws, draw_refused, sampler_lost, snapshots, from_picture, retargeted, snap_refused, snap_3d,
             on_screen, frames;
} K;

static int pow2(uint32_t v){ return v && !(v & (v - 1u)); }
/* A1 change 2 (A/B, vrw_draw.c vrw_a1_mask bit 1): an effect image of fixed texels also as the
 * backend's faster copy (the Vita: 32-bit swizzled, the texture cache reads it far better than rows;
 * the grain samples its 256 x 256 noise one texel a pixel over the whole screen), drawn from it in the
 * phases that ask. Made at the image's first draw in such a phase (a draw is recorded on the game
 * thread, as the textures' copies: the backend's copy has one scratch), from the image's own texels.
 * A live image (vrw_fx_image_lock) has none. */
unsigned vrw_a1_mask(void);
static struct { vrwb_mem mem; vrwb_texdesc tex; uint32_t w, h; int ok, tried; } SWZ[VRW_FX_IMAGES];
static void a1_swizzle(unsigned k){
    SWZ[k].tried = 1;
    const vrwb_image img = { .texels = IMG[k].mem.base, .palette = NULL, .w = SWZ[k].w, .h = SWZ[k].h, .stride = SWZ[k].w * 4u, .format = VRW_TEX_RGBA8888 };
    const uint32_t bytes = IMG[k].mem.base && SWZ[k].w ? vrwb_texture_copy_bytes(&img) : 0u;
    int ok = bytes && vrwb_mem_alloc(&SWZ[k].mem, "vrw_fx_image_swz", bytes, VRWB_MEM_GPU_READ) && SWZ[k].mem.base;
    if (ok && !vrwb_texture_copy(SWZ[k].mem.base, &img, &SWZ[k].tex)) { vrwb_mem_free(&SWZ[k].mem); ok = 0; }
    SWZ[k].ok = ok;
    fprintf(stderr, "VRW A1 fx image %u %ux%u swizzled copy %s (%u bytes)\n", k, (unsigned)SWZ[k].w, (unsigned)SWZ[k].h, ok ? "made" : "refused", (unsigned)bytes);
}

static int vrw_fx_image_cpu_(unsigned k, const uint8_t *rgba, uint32_t w, uint32_t h);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_image(unsigned k, const uint8_t *rgba, uint32_t w, uint32_t h){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_image_cpu_(k, rgba, w, h); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_image_cpu_(unsigned k, const uint8_t *rgba, uint32_t w, uint32_t h){
    if (k >= VRW_FX_IMAGES || !rgba || w < 8u || h < 8u || w > 512u || h > 512u || !pow2(w) || !pow2(h) || IMG[k].ready || IMG[k].live) { K.image_refused++; return 0; }
    if (!vrwb_mem_alloc(&IMG[k].mem, "vrw_fx_image", w * h * 4u, VRWB_MEM_GPU_READ) || !IMG[k].mem.base) { K.image_refused++; return 0; }   /* the backend logs why */
    memcpy(IMG[k].mem.base, rgba, w * h * 4u);
    const vrwb_image img = { .texels = IMG[k].mem.base, .palette = NULL, .w = w, .h = h, .stride = w * 4u, .format = VRW_TEX_RGBA8888 };
    if (!vrwb_texture_init(&IMG[k].tex, &img)) { vrwb_mem_free(&IMG[k].mem); K.image_refused++; return 0; }
    IMG[k].ready = 1; K.images++;
    SWZ[k].w = w; SWZ[k].h = h;   /* A1: its swizzled copy at its first draw that asks */
    fprintf(stderr, "VRW FX2 image %u %ux%u\n", k, (unsigned)w, (unsigned)h);
    return 1;
}

/* vrw103: a 1-byte image in the backend's tiled order (VRW_TEX_P8_SWZ: within the square, y in the even bits
 * and x in the odd bits of the index), its palette first (64-byte aligned) */
int vrw_fx_image_p8(unsigned k, const uint8_t *index, const uint8_t palette[256][4], uint32_t w, uint32_t h){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (k >= VRW_FX_IMAGES || !index || !palette || w != h || w < 8u || w > 512u || !pow2(w) || IMG[k].ready || IMG[k].live) { K.image_refused++; return 0; }
    if (!vrwb_mem_alloc(&IMG[k].mem, "vrw_fx_image_p8", 1024u + w * h, VRWB_MEM_GPU_READ) || !IMG[k].mem.base) { K.image_refused++; return 0; }
    uint8_t *pal = IMG[k].mem.base, *to = pal + 1024u;
    memcpy(pal, palette, 1024u);
    uint32_t bits = 0; while ((1u << bits) < w) bits++;
    for (uint32_t y = 0; y < h; y++) {
        uint32_t my = 0; for (uint32_t b = 0; b < bits; b++) my |= ((y >> b) & 1u) << (2u * b);
        for (uint32_t x = 0; x < w; x++) {
            uint32_t mx = 0; for (uint32_t b = 0; b < bits; b++) mx |= ((x >> b) & 1u) << (2u * b + 1u);
            to[mx | my] = index[y * w + x];
        }
    }
    const vrwb_image img = { .texels = to, .palette = pal, .w = w, .h = h, .stride = w, .format = VRW_TEX_P8_SWZ };
    if (!vrwb_texture_init(&IMG[k].tex, &img)) { vrwb_mem_free(&IMG[k].mem); K.image_refused++; return 0; }
    IMG[k].ready = 1; K.images++;
    SWZ[k].tried = 1;   /* A1's copy: none (it is already the faster order) */
    fprintf(stderr, "VRW FX2 image %u %ux%u 1 byte a texel\n", k, (unsigned)w, (unsigned)h);
    return 1;
}

static uint32_t image_row(unsigned f, uint32_t w){ return f == VRW_TEX_P4 ? w / 2u : f == VRW_TEX_P8 ? w : f == VRW_TEX_RGBA8888 ? w * 4u : 0u; }
uint8_t *vrw_fx_image_lock(unsigned k, unsigned format, uint32_t w, uint32_t h, uint8_t **palette){ VQ_SYNC(); VRW_CPU0_ONLY(NULL);
    format = format == VRW_FXI_P4 ? VRW_TEX_P4 : format == VRW_FXI_P8 ? VRW_TEX_P8 : format == VRW_FXI_RGBA8888 ? VRW_TEX_RGBA8888 : 255u;
    const uint32_t row = image_row(format, w), pal = format == VRW_TEX_P4 ? 64u : format == VRW_TEX_P8 ? 1024u : 0u;
    if (k >= VRW_FX_IMAGES || !row || w < 8u || h < 8u || w > 512u || h > 512u || !pow2(w) || !pow2(h) || (pal && !palette)) { K.image_refused++; return NULL; }
    if (IMG[k].mem.base) {
        if (!IMG[k].live || IMG[k].fmt != format || IMG[k].w != w || IMG[k].h != h) { K.image_refused++; return NULL; }
    } else {
        /* the palette first (GXM wants it 64-byte aligned), the texels after it */
        if (!vrwb_mem_alloc(&IMG[k].mem, "vrw_fx_image_live", pal + row * h, VRWB_MEM_GPU_READ | VRWB_MEM_FAST) || !IMG[k].mem.base) { K.image_refused++; return NULL; }
        IMG[k].live = 1; IMG[k].fmt = (uint8_t)format; IMG[k].w = w; IMG[k].h = h; IMG[k].pal_bytes = pal;
    }
    IMG[k].locked = 1;
    if (palette) *palette = pal ? IMG[k].mem.base : NULL;
    return IMG[k].mem.base + pal;
}
int vrw_fx_image_unlock(unsigned k){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (k >= VRW_FX_IMAGES || !IMG[k].live || !IMG[k].locked) { K.image_refused++; return 0; }
    IMG[k].locked = 0;
    const vrwb_image img = { .texels = IMG[k].mem.base + IMG[k].pal_bytes, .palette = IMG[k].pal_bytes ? IMG[k].mem.base : NULL,
                             .w = IMG[k].w, .h = IMG[k].h, .stride = image_row(IMG[k].fmt, IMG[k].w), .format = IMG[k].fmt };
    if (!vrwb_texture_init(&IMG[k].tex, &img)) { IMG[k].ready = 0; K.image_refused++; return 0; }
    if (!IMG[k].ready) { K.images++; fprintf(stderr, "VRW FX2 live image %u %ux%u format %u\n", k, (unsigned)IMG[k].w, (unsigned)IMG[k].h, (unsigned)IMG[k].fmt); }
    IMG[k].ready = 1;
    return 1;
}

static int vrw_fx_draw_cpu_(const vrw_fx_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, const vrw_fx_draw_state *s);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_draw(const vrw_fx_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, const vrw_fx_draw_state *s){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_draw_cpu_(v, n, index, ni, s); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_draw_cpu_(const vrw_fx_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, const vrw_fx_draw_state *s){
    if (!v || !n || n > MAX_FXV || !index || !ni || ni > MAX_FXI || ni % 3u || !s || s->src > VRW_FXB_ONE_MINUS_DST_ALPHA ||
        s->dst > VRW_FXB_ONE_MINUS_DST_ALPHA || s->eq > VRW_FXE_REVERSE_SUBTRACT) { K.draw_refused++; return 0; }
    for (uint32_t k = 0; k < ni; k++) if (index[k] >= n) { K.draw_refused++; return 0; }
    vrw_cmd c; memset(&c, 0, sizeof c);
    if (s->image) {
        const unsigned k = s->image - 1u;
        if (k >= VRW_FX_IMAGES || !IMG[k].ready || s->filter > VRW_FXS_LINEAR || s->addr_u > VRW_FXS_CLAMP || s->addr_v > VRW_FXS_CLAMP) { K.draw_refused++; return 0; }
        const int a1_swz = !IMG[k].live && (vrw_a1_mask() & 2u);   /* A1 change 2 */
        if (a1_swz && !SWZ[k].tried) a1_swizzle(k);
        c.tex = a1_swz && SWZ[k].ok ? SWZ[k].tex : IMG[k].tex;
        unsigned lost = 0;
        const unsigned wrap = vrwb_texture_sampler(&c.tex, s->filter, s->addr_u, s->addr_v, &lost);
        if (wrap || lost) K.sampler_lost++;   /* 2^n images: the GPU repeats them; counted if not */
        c.textured = 1;
    }
    vrw_vtx o[MAX_FXV];
    for (uint32_t k = 0; k < n; k++) {
        o[k].x = v[k].x * 2.0f - 1.0f; o[k].y = 1.0f - v[k].y * 2.0f; o[k].z = s->ztest ? s->z : 0.0f;   /* vrw110 */
        o[k].u = v[k].u; o[k].v = v[k].v; memcpy(o[k].rgba, v[k].rgba, 4);
    }
    c.blend_on = s->blend ? 1u : 0u; c.src = s->src; c.dst = s->dst; c.eq = s->eq;
    c.colour_mask = s->rgb_only ? (uint8_t)(VRW_MASK_R | VRW_MASK_G | VRW_MASK_B) : (uint8_t)VRW_MASK_ALL;
    c.st_func = VRW_CMP_ALWAYS; c.st_fail = c.st_zfail = c.st_pass = VRW_STENCIL_KEEP; c.st_mask = c.st_wmask = 0xFF;
    c.ztest = s->ztest > 2u ? 0u : s->ztest; c.zwrite = 0;   /* vrw110; vrw111: 2 = greater */
    if (!vrw_draw_fx(o, n, index, ni, &c)) { K.draw_refused++; return 0; }
    K.draws++;
    return 1;
}

static int vrw_fx_quad_cpu_(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const uint8_t rgba[4], const vrw_fx_draw_state *s);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const uint8_t rgba[4], const vrw_fx_draw_state *s){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_quad_cpu_(x0, y0, x1, y1, u0, v0, u1, v1, rgba, s); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_quad_cpu_(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const uint8_t rgba[4], const vrw_fx_draw_state *s){
    static const uint16_t qi[6] = { 0, 1, 2, 0, 2, 3 };
    vrw_fx_vertex q[4] = { { x0, y0, u0, v0, { 0 } }, { x1, y0, u1, v0, { 0 } }, { x1, y1, u1, v1, { 0 } }, { x0, y1, u0, v1, { 0 } } };
    for (unsigned k = 0; k < 4u; k++) memcpy(q[k].rgba, rgba, 4);
    return vrw_fx_draw(q, 4, qi, 6, s);
}

int vrw_fx_snapshot_targets(uint32_t w, uint32_t h){ VQ_SYNC();
    if (SN.ready) return SN.w == w && SN.h == h;
    const unsigned a = vrw_fx_target_new(w, h), b = a < VRW_FX_TARGET_COUNT ? vrw_fx_target_new(w, h) : VRW_FX_TARGET_COUNT;
    if (b >= VRW_FX_TARGET_COUNT) return 0;   /* refused (counted by vrw_fx_target_new); a stays given out */
    SN.a = a; SN.b = b; SN.w = w; SN.h = h; SN.ready = 1;
    return 1;
}

static int vrw_fx_snapshot_cpu_(unsigned *source);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_snapshot(unsigned *source){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_snapshot_cpu_(source); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_snapshot_cpu_(unsigned *source){
    uint32_t np = 0;
    vrw_pass *p = vrw_draw_passes(&np);
    int i = (int)np;
    while (i-- > 0) if (p[i].target == VRW_TARGET_SCREEN) break;   /* the screen pass that holds the frame so far, -1 none */
    if (i >= 0 && !SN.ready) { K.snap_refused++; return 0; }
    if (!vrw_fx_begin(VRW_FX_SCREEN, 0, NULL)) { K.snap_refused++; return 0; }   /* before anything is changed: no pass left refuses here */
    p = vrw_draw_passes(&np);
    unsigned src = VRW_FX_FROM_PICTURE;
    if (i >= 0) {
        const unsigned t = i == SN.pass && SN.from == VRW_FX_TARGET0 + SN.a ? SN.b : SN.a;   /* not the target that pass copied */
        uint32_t nc = 0;
        const vrw_cmd *c = vrw_draw_cmds(&nc);
        const uint32_t end = (uint32_t)i + 1u < np ? p[i + 1].first_cmd : nc;
        for (uint32_t k = p[i].first_cmd; c && k < end && k < nc; k++) if (c[k].is3d) { K.snap_3d++; break; }
        p[i].target = (uint8_t)(VRW_TARGET_FX0 + t); p[i].w = (uint16_t)SN.w; p[i].h = (uint16_t)SN.h;
        src = VRW_FX_TARGET0 + t; K.retargeted++;
    } else K.from_picture++;
    /* the new screen pass starts with it: point sampled, one texel a pixel, written as it is */
    vrw_fx_plain();
    const vrw_fx_draw_state copy = { 0 };
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const int ok = vrw_fx_source(src, VRW_FXS_NEAREST, VRW_FXS_CLAMP, VRW_FXS_CLAMP) && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, white, &copy);
    vrw_fx_plain();
    SN.pass = (int)np - 1; SN.from = src;
    if (!ok) { K.snap_refused++; return 0; }
    K.snapshots++;
    if (source) *source = src;
    return 1;
}

int vrw_fx_screen_source(unsigned *source){ VQ_SYNC();
    uint32_t np = 0;
    const vrw_pass *p = vrw_draw_passes(&np);
    for (uint32_t k = 0; k < np; k++) if (p[k].target == VRW_TARGET_SCREEN) return vrw_fx_snapshot(source);
    if (source) *source = VRW_FX_FROM_PICTURE;
    return 1;
}

int vrw_fx_on_screen(void){ VQ_SYNC();
    uint32_t np = 0;
    const vrw_pass *p = vrw_draw_passes(&np);
    /* the picture (no pass yet, or the picture again), or a screen pass: what ends on the screen,
     * so an effect that does not read the screen draws into it as it is (vrw31: no snapshot) */
    if (!np || p[np - 1u].target == VRW_TARGET_SCREEN || p[np - 1u].target == VRW_TARGET_SCENE) return 1;
    K.on_screen++;
    return vrw_fx_snapshot(NULL);
}

/* a new frame (vrw_draw_next): nothing of this file's per-frame state is kept; the counters once
 * every 300 frames */
void vrw_fx2_next(void){ VQ_SYNC(); VRW_CPU0_ONLY();
    SN.pass = -1; SN.from = 0;
    if (++K.frames % 300u) return;
    fprintf(stderr, "VRW FX2 images=%llu image_refused=%llu draws=%llu draw_refused=%llu sampler_lost=%llu snapshots=%llu from_picture=%llu "
            "retargeted=%llu snap_3d=%llu snap_refused=%llu on_screen=%llu\n",
            (unsigned long long)K.images, (unsigned long long)K.image_refused, (unsigned long long)K.draws, (unsigned long long)K.draw_refused,
            (unsigned long long)K.sampler_lost, (unsigned long long)K.snapshots, (unsigned long long)K.from_picture,
            (unsigned long long)K.retargeted, (unsigned long long)K.snap_3d, (unsigned long long)K.snap_refused, (unsigned long long)K.on_screen);
}
