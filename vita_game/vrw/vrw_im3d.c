/* The Vita RenderWare driver: immediate-mode 3D (Im3D, step 1 D1). Rules: VRW_RULES_RU.md.
 *
 * RenderWare's Im3D in the driver's terms: a transform hands over vertices (position in the
 * space of an optional world matrix, texture u v, colour R G B A bytes; vrw_im3d_vertices
 * says where each attribute sits); one or more renders draw primitives from them (RenderWare
 * primitive 1 line list, 2 polyline, 3 triangle list, 4 strip, 5 fan; indices into the
 * vertices, or the vertices in order); end closes the transform.
 *
 * The transform copies the vertices once, straight into the driver's vertex layout (vrw_mvtx,
 * normal 0) in GPU-readable memory of this frame; a render copies its indices next to them
 * and records a 3D draw (vrw_draw_3d) in the same frame list as the 2D draws and the meshes,
 * so the game's order is kept. The draw uses the current camera's view and projection
 * (vrw_frame.c) times the world matrix, and the render states in force: texture raster,
 * filter and U / V addressing (not a material's: Im3D has none), blending, depth test and
 * write, alpha test, culling, stencil, fog as for meshes. No lighting (the vertex colour is
 * the colour), material colour white.
 *
 * Memory: four sets of vertex and index space, one per shown frame in turn. A set is written
 * again four frames later; the GPU is at most two frames behind (vrw_draw.c waits for the
 * frame three back before its buffers are filled again), so it is done reading by then.
 *
 * Not drawn, counted: no camera, the current camera not the displayed target (render to
 * texture is a later step), a transform whose vertices all lie on one point (it covers no
 * pixel: the game uses such transforms to flush its device state), more vertices or indices
 * than a frame's set holds, an index past the transform's vertices, point primitives, a texture
 * the driver has no texels for / a camera texture (vrw_draw_3d: -1). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"

/* RwRenderState numbers read here (the values are vrw_draw.c's) */
enum { ST_TEXTURERASTER = 1, ST_TEXTUREADDRESSU = 3, ST_TEXTUREADDRESSV = 4, ST_TEXTUREFILTER = 9 };
/* RwPrimitiveType */
enum { P_LINELIST = 1, P_POLYLINE = 2, P_TRILIST = 3, P_TRISTRIP = 4, P_TRIFAN = 5, P_POINTLIST = 6 };

#define SETS 4u
#define SET_VTX 4096u    /* vrw233: 16384 -> 4096 (vrw232 peak 488 a set) */
#define SET_IDX 12288u   /* vrw233: 49152 -> 12288 (peak 714) */
typedef struct { vrw_mvtx *vtx; uint16_t *idx; uint32_t nv, ni; uint64_t frame; } im3d_set;
static im3d_set M[SETS];
static int ready, failed;

/* the open transform. split (P4 round 2, 2026-11-20): one per producer (vrw_internal.h): the game thread's T0, the
 * scene builder's T1 (the transparent list's particle sets, split/scene_objects.c, drawn on CPU1 in the list's order) */
typedef struct {
    int open, drop;            /* drop: transformed, nothing to draw (counted at the transform) */
    im3d_set *set; uint64_t tag; uint32_t first, n;   /* tag: the set's frame (M) / frame serial (BM) at the transform */
    uint8_t min_alpha;
    float mvp[16];
} im3d_t;
static im3d_t T0, T1;
static inline im3d_t *TT(void){ return vrw_sp_here() ? &T1 : &T0; }
/* split: the builder's vertex and index space, one set per frame buffer set of vrw_draw.c (B[k]): a set is refilled only
 * when the builder begins a mark of a later frame in that buffer set, and vrw_draw.c reuses B[k] only after its frame
 * was handed over and its fence passed (split_wait_set), so the GPU is done with the vertices then. Half the game
 * thread's size (the builder draws only the list's particle sets). */
#define BSETS 3u              /* = vrw_draw.c FRAMES */
#define BSET_VTX 2048u   /* vrw233: 8192 -> 2048 (vrw232 peak 292) */
#define BSET_IDX 6144u
static im3d_set BM[BSETS];
static int b_ready, b_failed;
static uint64_t b_refused;
static int b_init(void){
    if (b_ready || b_failed) return b_ready;
    const uint32_t per = ((uint32_t)(BSET_VTX * sizeof(vrw_mvtx)) + BSET_IDX * 2u + 255u) & ~255u;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_im3d_split", per * BSETS, VRWB_MEM_GPU_READ) || !m.base) { fprintf(stderr, "VRW IM3D split buffers failed\n"); b_failed = 1; return 0; }
    for (unsigned k = 0; k < BSETS; k++) {
        BM[k].vtx = (vrw_mvtx *)(void *)(m.base + per * k);
        BM[k].idx = (uint16_t *)(void *)(m.base + per * k + BSET_VTX * sizeof(vrw_mvtx));
        BM[k].nv = BM[k].ni = 0; BM[k].frame = ~0ull;
    }
    fprintf(stderr, "VRW IM3D split buffers %u x %u KB\n", BSETS, per >> 10);
    b_ready = 1;
    return 1;
}
/* 1: the builder may use Im3D (scene_objects.c asks on the game thread before it hands particle sets to CPU1; the
 * buffers are made there, not on the builder) */
int vrw_im3d_split_ready(void){ return b_init(); }

/* glare: the last render that drew (its command in this frame's list), for vrw_vis_test_im3d;
 * forgotten at the next transform and at a transform the boundary refused */
static struct { int ok; uint32_t cmd; uint64_t frame; } LAST;

static struct {
    uint64_t transforms, renders, ends, draws, verts, indices, by_prim[7], no_camera, off_target, degenerate, vtx_full, idx_full,
             bad_index, bad_prim, points, no_texture, frame_full, not_open, refused, empty, world, translucent;
} C;
static uint64_t reported;
/* vrw232 (diagnostic): the most a frame's set held since the last report (vertices, indices; split sets apart; quads) */
static struct { uint32_t nv, ni, bnv, q; } IPK;
void vrw_im3d_peaks(uint32_t out[8]){   /* nv, cap, bnv, bcap, ni (both), icap, quads, qcap; then reset */
    out[0] = IPK.nv; out[1] = SET_VTX; out[2] = IPK.bnv; out[3] = BSET_VTX; out[4] = IPK.ni; out[5] = SET_IDX; out[6] = IPK.q; out[7] = 4096u;   /* Q_MAX, defined below */
    memset(&IPK, 0, sizeof IPK);
}

static int init(void){
    if (ready || failed) return ready;
    const uint32_t per = ((uint32_t)(SET_VTX * sizeof(vrw_mvtx)) + SET_IDX * 2u + 255u) & ~255u;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_im3d", per * SETS, VRWB_MEM_GPU_READ) || !m.base) {   /* the backend logs why */
        fprintf(stderr, "VRW IM3D buffers failed\n");
        failed = 1; return 0;
    }
    for (unsigned k = 0; k < SETS; k++) {
        M[k].vtx = (vrw_mvtx *)(void *)(m.base + per * k);
        M[k].idx = (uint16_t *)(void *)(m.base + per * k + SET_VTX * sizeof(vrw_mvtx));
        M[k].nv = M[k].ni = 0; M[k].frame = ~0ull;
    }
    fprintf(stderr, "VRW IM3D buffers %u x %u KB\n", SETS, per >> 10);
    ready = 1;
    return 1;
}

void vrw_im3d_quads_report(void);
void vrw_im3d_report(void){ VQ_SYNC();
    vrw_im3d_quads_report();   /* vrw97 */
    fprintf(stderr, "VRW IM3D transforms=%llu renders=%llu ends=%llu draws=%llu verts=%llu indices=%llu line=%llu poly=%llu tri=%llu strip=%llu fan=%llu point=%llu "
            "world=%llu translucent=%llu degenerate=%llu empty=%llu no_camera=%llu off_target=%llu vtx_full=%llu idx_full=%llu bad_index=%llu bad_prim=%llu "
            "no_texture=%llu frame_full=%llu not_open=%llu refused=%llu\n",
            (unsigned long long)C.transforms, (unsigned long long)C.renders, (unsigned long long)C.ends, (unsigned long long)C.draws,
            (unsigned long long)C.verts, (unsigned long long)C.indices, (unsigned long long)C.by_prim[1], (unsigned long long)C.by_prim[2],
            (unsigned long long)C.by_prim[3], (unsigned long long)C.by_prim[4], (unsigned long long)C.by_prim[5], (unsigned long long)C.by_prim[6],
            (unsigned long long)C.world, (unsigned long long)C.translucent, (unsigned long long)C.degenerate, (unsigned long long)C.empty,
            (unsigned long long)C.no_camera, (unsigned long long)C.off_target, (unsigned long long)C.vtx_full, (unsigned long long)C.idx_full,
            (unsigned long long)C.bad_index, (unsigned long long)C.bad_prim, (unsigned long long)C.no_texture, (unsigned long long)C.frame_full,
            (unsigned long long)C.not_open, (unsigned long long)C.refused);
}
/* once every 300 shown frames, from the first Im3D call after the mark */
static void report_tick(void){
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f != reported) { reported = f; vrw_im3d_report(); }
}

/* this frame's set, emptied when it is first used in the frame */
static unsigned set_now(void){
    const uint64_t f = vrw_frames_shown();
    const unsigned s = (unsigned)(f % SETS);
    if (M[s].frame != f) { M[s].frame = f; M[s].nv = M[s].ni = 0; }
    return s;
}

void vrw_im3d_refused(uint32_t n){ VQ_SYNC(); C.refused += n; LAST.ok = 0; report_tick(); }

static int vrw_im3d_transform_cpu_(const vrw_im3d_vertices *v, uint32_t n, const float *world);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_im3d_transform(const vrw_im3d_vertices *v, uint32_t n, const float *world){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_IM3D); const int r_ = vrw_im3d_transform_cpu_(v, n, world); VRW_CPU_T1(VRW_CPU_IM3D); return r_; }
static int vrw_im3d_transform_cpu_(const vrw_im3d_vertices *v, uint32_t n, const float *world){
    C.transforms++; report_tick();
    const int sp = vrw_sp_here();
    im3d_t *const t = sp ? &T1 : &T0;
    memset(t, 0, sizeof *t);
    if (!sp) LAST.ok = 0;
    t->open = 1; t->drop = 1;
    if (!v || !v->pos || !n) { C.empty++; return 1; }
    const float *vp = vrw_view_projection();
    if (!vp) { C.no_camera++; return 1; }
    uint32_t tw = 0, th = 0;
    if (!vrw_draw_target(&tw, &th)) { C.off_target++; return 1; }
    im3d_set *S; uint32_t cap;
    if (sp) {   /* split: the builder's set of the frame its mark belongs to */
        unsigned k = 0; uint32_t seq = 0;
        if (!b_ready || !vrw_draw_split_where(&k, &seq) || k >= BSETS) { b_refused++; return 1; }
        S = &BM[k]; cap = BSET_VTX;
        if (S->frame != seq) { S->frame = seq; S->nv = S->ni = 0; }
    } else {
        if (!init()) return 1;
        S = &M[set_now()]; cap = SET_VTX;
    }
    if (S->nv + n > cap) { C.vtx_full++; return 1; }
    /* the vertices into this frame's set: position, u v, colour (stride bytes apart) */
    vrw_mvtx *o = S->vtx + S->nv;
    const uint8_t *pp = (const uint8_t *)v->pos, *up = (const uint8_t *)v->uv, *cp = v->rgba;
    float x0 = 0, y0 = 0, z0 = 0; int spread = 0; uint8_t amin = 255u;
    for (uint32_t k = 0; k < n; k++, pp += v->stride) {
        float p[3]; memcpy(p, pp, sizeof p);
        if (!k) { x0 = p[0]; y0 = p[1]; z0 = p[2]; } else if (!spread && (p[0] != x0 || p[1] != y0 || p[2] != z0)) spread = 1;   /* vrw85: no float compares once known */
        o[k].x = p[0]; o[k].y = p[1]; o[k].z = p[2];
        if (up) { float t[2]; memcpy(t, up, sizeof t); o[k].u = t[0]; o[k].v = t[1]; up += v->stride; } else o[k].u = o[k].v = 0.0f;
        if (cp) { memcpy(o[k].rgba, cp, 4); cp += v->stride; } else memset(o[k].rgba, 0xFF, 4);
        if (o[k].rgba[3] < amin) amin = o[k].rgba[3];
        o[k].n[0] = o[k].n[1] = o[k].n[2] = 0.0f;
    }
    if (!spread) { C.degenerate++; return 1; }   /* one point: no pixel (the copy is not kept) */
    t->set = S; t->tag = S->frame; t->first = S->nv; t->n = n; t->min_alpha = amin;
    S->nv += n;
    if (sp) { if (S->nv > IPK.bnv) IPK.bnv = S->nv; } else if (S->nv > IPK.nv) IPK.nv = S->nv;   /* vrw232 */
    if (world) {   /* row vectors: clip = v * world * view * projection (world affine, as a mesh's) */
        for (unsigned r = 0; r < 4u; r++) for (unsigned c = 0; c < 4u; c++)
            t->mvp[4u * r + c] = world[4u * r] * vp[c] + world[4u * r + 1u] * vp[4u + c] + world[4u * r + 2u] * vp[8u + c] + (r == 3u ? vp[12u + c] : 0.0f);
        C.world++;
    } else memcpy(t->mvp, vp, sizeof t->mvp);
    C.verts += n;
    t->drop = 0;
    return 1;
}

static int vrw_im3d_render_cpu_(uint32_t prim, const uint16_t *index, uint32_t ni);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_im3d_render(uint32_t prim, const uint16_t *index, uint32_t ni){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_IM3D); const int r_ = vrw_im3d_render_cpu_(prim, index, ni); VRW_CPU_T1(VRW_CPU_IM3D); return r_; }
static int vrw_im3d_render_cpu_(uint32_t prim, const uint16_t *index, uint32_t ni){
    C.renders++; C.by_prim[prim < 7u ? prim : 0u]++;
    const int sp = vrw_sp_here();
    im3d_t *const t = sp ? &T1 : &T0;
    if (!t->open) { C.not_open++; return 0; }
    if (prim < P_LINELIST || prim > P_POINTLIST) { C.bad_prim++; return 1; }
    if (t->drop) return 1;   /* counted at the transform */
    if (prim == P_POINTLIST) { C.points++; return 1; }
    const uint32_t count = index ? ni : t->n;
    /* whole primitives only: pairs for a line list, threes for a triangle list */
    uint32_t nidx = prim == P_POLYLINE ? (count >= 2u ? (count - 1u) * 2u : 0u)
                  : prim == P_LINELIST ? count & ~1u
                  : prim == P_TRILIST ? count - count % 3u
                  : count >= 3u ? count : 0u;
    if (!nidx) return 1;
    im3d_set *const S = t->set;
    /* the frame was shown between transform and render (the game thread's), or the builder's set went to a later frame */
    if (S->frame != t->tag || (!sp && S->frame != vrw_frames_shown())) { C.not_open++; return 1; }
    if (S->ni + nidx > (sp ? BSET_IDX : SET_IDX)) { C.idx_full++; return 1; }
    for (uint32_t k = 0; index && k < count; k++) if (index[k] >= t->n) { C.bad_index++; return 1; }
    /* the indices next to the vertices: 16-bit, relative to the transform's first vertex (the
     * draw's vertex stream starts there) */
    uint16_t *ix = S->idx + S->ni;
    if (prim == P_POLYLINE) for (uint32_t k = 0; k + 1u < count; k++) { ix[2u * k] = index ? index[k] : (uint16_t)k; ix[2u * k + 1u] = index ? index[k + 1u] : (uint16_t)(k + 1u); }
    else if (index) memcpy(ix, index, nidx * 2u);
    else for (uint32_t k = 0; k < nidx; k++) ix[k] = (uint16_t)k;
    const uint32_t vprim = prim == P_LINELIST || prim == P_POLYLINE ? VRW_PRIM_LINES : prim == P_TRISTRIP ? VRW_PRIM_TRIANGLE_STRIP
                         : prim == P_TRIFAN ? VRW_PRIM_TRIANGLE_FAN : VRW_PRIM_TRIANGLES;
    /* the texture of the render states, with their filter and addressing (RwTexture's word:
     * filter bits 0-7, U 8-11, V 12-15) */
    uint32_t raster = 0, filter = 2u, au = 1u, av = 1u;
    (void)vrw_state_get(ST_TEXTURERASTER, &raster); (void)vrw_state_get(ST_TEXTUREFILTER, &filter);
    (void)vrw_state_get(ST_TEXTUREADDRESSU, &au); (void)vrw_state_get(ST_TEXTUREADDRESSV, &av);
    const uint32_t fa = (filter & 0xFFu) | (au & 0xFu) << 8 | (av & 0xFu) << 12;
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const int translucent = t->min_alpha < 255u;
    const int r = vrw_draw_3d(S->vtx + t->first, ix, nidx, vprim, t->mvp, white, raster, fa, translucent, NULL, 0u, NULL);
    if (r < 0) { C.no_texture++; return 1; }
    if (!r) { C.frame_full++; return 1; }
    S->ni += nidx;
    if (S->ni > IPK.ni) IPK.ni = S->ni;   /* vrw232 (split and normal sets together) */
    C.draws++; C.indices += nidx; if (translucent) C.translucent++;
    if (sp) return 1;   /* split: the glare test (vrw_vis_test_im3d) is the game thread's */
    uint32_t nc = 0;
    (void)vrw_draw_cmds(&nc);   /* vrw_draw_3d appended the draw last */
    LAST.ok = nc != 0u; LAST.cmd = nc - 1u; LAST.frame = vrw_frames_shown();
    return 1;
}

/* ---- vrw97: quads straight into GPU memory (vrw_driver.h vrw_im3d_quads_reserve / _draw) ----
 * Four sets (one a shown frame in turn, as M), each Q_MAX quads; u v, alpha and normals written once at
 * the start (the callers write positions and R G B only); one index list for Q_MAX quads, made once. */
_Static_assert(sizeof(vrw_quad_vtx) == sizeof(vrw_mvtx), "vrw_quad_vtx is vrw_mvtx's layout");
#define Q_MAX 4096u
static struct { vrw_mvtx *v; uint32_t used; uint64_t frame; } QS[SETS];
static const uint16_t *QI;
static int q_ready, q_failed;
static struct { uint64_t reserves, refused, draws, quads, no_texture, full; } QC;
static int q_init(void){
    if (q_ready || q_failed) return q_ready;
    const uint32_t vb = Q_MAX * 4u * (uint32_t)sizeof(vrw_mvtx), ib = Q_MAX * 6u * 2u;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_quads", vb * SETS + ib, VRWB_MEM_GPU_READ) || !m.base) { fprintf(stderr, "VRW QUADS buffers failed\n"); q_failed = 1; return 0; }
    static const float uv[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
    for (unsigned k = 0; k < SETS; k++) {
        vrw_mvtx *v = (vrw_mvtx *)(void *)(m.base + vb * k);
        memset(v, 0, vb);
        for (uint32_t i = 0; i < 4u * Q_MAX; i++) { v[i].u = uv[i & 3u][0]; v[i].v = uv[i & 3u][1]; v[i].rgba[3] = 255u; }
        QS[k].v = v; QS[k].used = 0; QS[k].frame = ~0ull;
    }
    uint16_t *ix = (uint16_t *)(void *)(m.base + vb * SETS);
    for (uint32_t i = 0; i < Q_MAX; i++) {
        const uint16_t b = (uint16_t)(4u * i);
        ix[6u * i] = b; ix[6u * i + 1u] = (uint16_t)(b + 1u); ix[6u * i + 2u] = (uint16_t)(b + 2u);
        ix[6u * i + 3u] = b; ix[6u * i + 4u] = (uint16_t)(b + 2u); ix[6u * i + 5u] = (uint16_t)(b + 3u);
    }
    QI = ix;
    fprintf(stderr, "VRW QUADS buffers %u x %u KB\n", SETS, vb >> 10);
    q_ready = 1;
    return 1;
}
vrw_quad_vtx *vrw_im3d_quads_reserve(uint32_t n){   /* vrw172: no wait (its sets only; the draw waits) */
    VRW_CPU0_ONLY(NULL);   /* split: Im3D is the game thread's (its vertex sets are) */
    QC.reserves++;
    if (!n || n > Q_MAX || !q_init()) { QC.refused++; return NULL; }
    const uint64_t f = vrw_frames_shown();
    const unsigned s = (unsigned)(f % SETS);
    if (QS[s].frame != f) { QS[s].frame = f; QS[s].used = 0; }
    if (QS[s].used + n > Q_MAX) { QC.full++; return NULL; }
    vrw_quad_vtx *q = (vrw_quad_vtx *)(void *)(QS[s].v + 4u * QS[s].used);
    QS[s].used += n;
    if (QS[s].used > IPK.q) IPK.q = QS[s].used;   /* vrw232 */
    return q;
}
int vrw_im3d_quads_draw(const vrw_quad_vtx *q, uint32_t m){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!q || !m) return 1;
    if (m > Q_MAX) m = Q_MAX;
    const float *vp = vrw_view_projection();
    uint32_t tw = 0, th = 0;
    if (!vp || !vrw_draw_target(&tw, &th)) { QC.refused++; return 0; }
    uint32_t raster = 0, filter = 2u, au = 1u, av = 1u;
    (void)vrw_state_get(ST_TEXTURERASTER, &raster); (void)vrw_state_get(ST_TEXTUREFILTER, &filter);
    (void)vrw_state_get(ST_TEXTUREADDRESSU, &au); (void)vrw_state_get(ST_TEXTUREADDRESSV, &av);
    const uint32_t fa = (filter & 0xFFu) | (au & 0xFu) << 8 | (av & 0xFu) << 12;
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const int r = vrw_draw_3d(q, QI, 6u * m, VRW_PRIM_TRIANGLES, vp, white, raster, fa, 0, NULL, 0u, NULL);   /* alpha 255: not translucent (as an Im3D render's) */
    if (r < 0) { QC.no_texture++; return 0; }
    if (!r) { QC.full++; return 0; }
    QC.draws++; QC.quads += m;
    return 1;
}
void vrw_im3d_quads_report(void){ VQ_SYNC();
    fprintf(stderr, "VRW QUADS reserves=%llu refused=%llu full=%llu draws=%llu quads=%llu no_texture=%llu\n", (unsigned long long)QC.reserves, (unsigned long long)QC.refused,
            (unsigned long long)QC.full, (unsigned long long)QC.draws, (unsigned long long)QC.quads, (unsigned long long)QC.no_texture);
}

/* glare: the last render's draw also counts into visibility test k (vrw_driver.h) */
int vrw_vis_test_im3d(unsigned k){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    const int ok = LAST.ok && LAST.frame == vrw_frames_shown() && vrw_draw_vis_mark(LAST.cmd, k);
    LAST.ok = 0;   /* one test a draw */
    if (!ok) vrw_draw_vis_refused();
    return ok;
}

static int vrw_im3d_end_cpu_(void);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_im3d_end(void){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_IM3D); const int r_ = vrw_im3d_end_cpu_(); VRW_CPU_T1(VRW_CPU_IM3D); return r_; }
static int vrw_im3d_end_cpu_(void){
    C.ends++;
    im3d_t *const t = TT();
    const int was = t->open;
    memset(t, 0, sizeof *t);
    return was;
}
