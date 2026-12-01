/* The boundary for RenderWare's Im3D (step 1 D1), included at the end of vrw_game.c (inside
 * its SHO_VRW block: it uses that file's rd32 / rdf / native). Not hash-pinned yet: the
 * pin is asked for with the step (EDITS.md).
 *
 * In place of the PSP driver's Im3D functions (prepare_vrw.py TABLE):
 *   0898B854 RwIm3DTransform(vertices a0, count a1, matrix a2, flags a3)  -> vertices or 0
 *   0898BB50 RwIm3DRenderIndexedPrimitive(primitive a0, indices a1, count a2) -> 1 / 0
 *   0898BCC0 RwIm3DRenderPrimitive(primitive a0) -> 1 / 0
 *   0898B93C RwIm3DEnd() -> 1 when a transform was open
 * The PSP bodies ran the Im3D pipelines down to the submit node 08990874, which put the
 * vertices into the GE list (08982BC0, 36 bytes a vertex) and drew them through sceGuDrawArray
 * (an ngu record, thrown away under the driver). None of that runs any more.
 *
 * What is read (read only, during the call):
 *  - RwIm3DVertex of the PSP build, 36 bytes, the GE vertex 0x1FF as 08990874 hands it over:
 *    +0 u, +4 v (floats), +8 colour (R, G, B, A bytes), +0C normal (3 floats, unused: the
 *    submit node is "PspSubmitNoLight"), +18 position (3 floats). The game fills it so
 *    (0885D1DC, 088F2838: u v at words 0-1, colour word 2, position words 6-8).
 *  - the matrix (RwMatrix, 16 floats: right, up, at, position rows; flags word 3): none, or
 *    its identity flag 0x20000 set, is world space (08990874: without a matrix it draws with
 *    an identity world; the camera-origin offset it subtracts from the positions and adds back
 *    in the matrix cancels). Read at the transform; the PSP node read it at the render, no
 *    caller changes it in between.
 *  - the indices: RwImVertexIndex, 16 bits.
 * The flags (rwIM3D_VERTEXUV ...) change nothing: 08990874 draws u, v and colour whatever they
 * say (the texture is the render state's), and so does the driver.
 *
 * Decisions made here:
 *  - more than 65536 vertices: 0, nothing opened (the PSP function's limit);
 *  - vertices not in memory: the transform is not handed over (counted), the game gets its
 *    vertices back as if it was;
 *  - the foot-shadow quad of 0886CB40 (the call returning to 0886CE14) goes to shadow_quad
 *    (vrw_game_shadow.inc): the game draws it with GU state set past RenderWare (sceGuTexImage
 *    of a video-memory shadow texture, sceGuBlendFunc reverse subtract, 08982D04 / 08981D30),
 *    which the driver does not get; shadow_quad draws it from the object's silhouette cell with
 *    that blend itself. Its render and end calls draw nothing more (counted as refused when
 *    shadow_quad did not draw).
 * No game code is called. */
enum { IM3D_STRIDE = 36u, IM3D_UV = 0u, IM3D_RGBA = 8u, IM3D_POS = 24u, IM3D_MAX = 65536u, IM3D_IDX_MAX = 196608u, MAT_IDENTITY = 0x20000u };
enum { IM3D_NONE, IM3D_DRIVER, IM3D_SKIPPED };
static int im3d_state;
/* the return address of 0886CB40's call (the foot-shadow quad) */
#define IM3D_FOOT_SHADOW_RA 0x0886CE14u
static int shadow_quad(uint32_t verts, uint32_t n, uint32_t ltm);   /* vrw_game_shadow.inc */

int vrw_game_im3d_transform(uint32_t verts, uint32_t n, uint32_t ltm, uint32_t flags, uint32_t ra){
    (void)flags;
    if (n > IM3D_MAX) return 0;
    if (ra == IM3D_FOOT_SHADOW_RA) { im3d_state = IM3D_SKIPPED; if (!shadow_quad(verts, n, ltm)) vrw_im3d_refused(1); return verts; }
    const uint8_t *v = n ? native(verts, n * IM3D_STRIDE) : NULL;
    if (n && !v) { im3d_state = IM3D_SKIPPED; vrw_im3d_refused(1); return verts; }
    float world[16]; const float *w = NULL;
    if (ltm && native(ltm, 64u) && !(rd32(ltm + 12u) & MAT_IDENTITY)) { for (unsigned k = 0; k < 16u; k++) world[k] = rdf(ltm + 4u * k); w = world; }
    const vrw_im3d_vertices a = { v ? (const float *)(const void *)(v + IM3D_POS) : NULL, v ? (const float *)(const void *)(v + IM3D_UV) : NULL,
                                  v ? v + IM3D_RGBA : NULL, IM3D_STRIDE };
    (void)vrw_im3d_transform(&a, n, w);
    im3d_state = IM3D_DRIVER;
    return verts;
}
int vrw_game_im3d_indexed(uint32_t prim, uint32_t indices, uint32_t ni){
    if (im3d_state == IM3D_SKIPPED) return 1;
    if (im3d_state == IM3D_NONE) return 0;
    const uint16_t *ix = ni && ni <= IM3D_IDX_MAX ? native(indices, ni * 2u) : NULL;
    if (ni && !ix) { vrw_im3d_refused(1); return 1; }
    return ni ? vrw_im3d_render(prim, ix, ni) : 1;
}
int vrw_game_im3d_primitive(uint32_t prim){
    if (im3d_state == IM3D_SKIPPED) return 1;
    if (im3d_state == IM3D_NONE) return 0;
    return vrw_im3d_render(prim, NULL, 0u);
}
int vrw_game_im3d_end(void){
    const int was = im3d_state;
    im3d_state = IM3D_NONE;
    if (was == IM3D_SKIPPED) return 1;
    return was == IM3D_DRIVER ? vrw_im3d_end() : 0;
}

/* ---- vrw52: the particle subsystem's sets (ptx_native.c, in place of 088F2838) ----
 *
 * ptx_native.c builds a ParticleSet's camera-facing quads in host memory (world space, 4
 * vertices a quad: position, u v, colour R G B A bytes; ptx_batch.h) and calls this at the place
 * in the sorted transparent list where the game drew the set. The game's 088F2838 drew them with
 * these render states, then RwIm3DTransform(vertices, 4 a quad, no matrix: ptx_native.c puts
 * local particles into world space itself) and RwIm3DRenderIndexedPrimitive(triangle list,
 * 0 1 2 2 3 0 a quad), RwIm3DEnd:
 *   12 vertex alpha on, 1 the raster, 20 cull none, 9 filter linear, then by the material's mode
 *   (its table 089F5700): 0 088F2748 src alpha / inv src alpha, 1 088F2794 src alpha / one,
 *   2 088F27E0 src alpha / one with the PSP driver's blend equation 2 (reverse subtract: the death
 *   smoke darkens), set back to add after the draw (0897F17C(4, 0)); no material: src alpha / one.
 * Here the same through the driver: vrw_state_set, vrw_blend_equation, the driver's Im3D (the
 * current camera, the render states in force, fog as for meshes, in the game's draw order). The
 * render states stay set afterwards, as the game left them.
 *
 * One choice beyond the game (VRW_PTX_DEPTH_AS_NGX, default 1): for the set's draw the depth test
 * is on, the depth write and the stencil test off, as the old renderer drew particles
 * (ngx_ptx.inc); the three states are put back after the draw. The counters zwrite_on / ztest_off
 * / stencil_on say how often the states in force differed; 0 everywhere: the switch changes no
 * pixel and can go.
 *
 * Reads no PSP memory (plain values and host vertices), runs no game code, makes no GE word. */
#include <stddef.h>
#include <stdio.h>
#include "ptx_batch.h"
#ifndef VRW_PTX_DEPTH_AS_NGX
#define VRW_PTX_DEPTH_AS_NGX 1
#endif
/* RwRenderState numbers and values (as vrw_draw.c) */
enum { PTX_RS_RASTER = 1u, PTX_RS_ZTEST = 6u, PTX_RS_ZWRITE = 8u, PTX_RS_FILTER = 9u, PTX_RS_SRCBLEND = 10u, PTX_RS_DESTBLEND = 11u,
       PTX_RS_VERTEXALPHA = 12u, PTX_RS_FOG = 14u, PTX_RS_CULL = 20u, PTX_RS_STENCIL = 21u };
enum { PTX_BLEND_ONE = 2u, PTX_BLEND_SRCALPHA = 5u, PTX_BLEND_INVSRCALPHA = 6u, PTX_FILTER_LINEAR = 2u, PTX_CULL_NONE = 1u,
       PTX_PRIM_TRILIST = 3u, PTX_QUADS = 256u };
_Static_assert(offsetof(sho_ptx_vertex, u) == 12u && offsetof(sho_ptx_vertex, v) == 16u && offsetof(sho_ptx_vertex, colour) == 20u, "ptx vertex layout");
static uint16_t ptx_index[PTX_QUADS * 6u];
static int ptx_index_ready;
static struct { uint64_t batches, quads, mode[3], untextured, refused, fog, zwrite_on, ztest_off, stencil_on, im3d_open; } PX;
static uint32_t ptx_tick_n;
/* vrw188o DIAGNOSTIC (the carrion mother's death effect drops the frame to ~20 FPS with the CPU idle): the reverse-subtract
 * (mode 2) sets' fill per frame, their screen area summed over every quad (overlaps counted: the pixels blended), and a
 * debug menu switch DEATH SMOKE that skips their draw (the render states still set as the game leaves them) */
volatile int sho_debug_smoke_skip;
static struct { uint64_t key; double px; uint32_t q; } SMF;
static double sm_px_sum, sm_px_max; static uint32_t sm_frames, sm_q_max, sm_behind, sm_noview;
static float sm_clampf(float v, float lo, float hi){ return v < lo ? lo : v > hi ? hi : v; }
static void sm_measure(const sho_ptx_vertex *v, uint32_t quads){
    const uint64_t key = vrw_frames_shown();
    if (key != SMF.key) {
        if (SMF.q) { sm_frames++; sm_px_sum += SMF.px; if (SMF.px > sm_px_max) sm_px_max = SMF.px; if (SMF.q > sm_q_max) sm_q_max = SMF.q; }
        SMF.key = key; SMF.px = 0.0; SMF.q = 0;
    }
    SMF.q += quads;
    float vp[16];
    if (!vrw_view_projection_copy(vp)) { sm_noview++; return; }
    for (uint32_t q = 0; q < quads; q++) {
        float sx[4], sy[4]; int behind = 0;
        for (unsigned k = 0; k < 4u; k++) {
            const sho_ptx_vertex *p = &v[4u * q + k];
            const float cx = p->x * vp[0] + p->y * vp[4] + p->z * vp[8] + vp[12], cy = p->x * vp[1] + p->y * vp[5] + p->z * vp[9] + vp[13];
            const float cw = p->x * vp[3] + p->y * vp[7] + p->z * vp[11] + vp[15];
            if (!(cw > 0.0001f)) { behind = 1; break; }
            sx[k] = sm_clampf((cx / cw * 0.5f + 0.5f) * 960.0f, 0.0f, 960.0f); sy[k] = sm_clampf((0.5f - cy / cw * 0.5f) * 544.0f, 0.0f, 544.0f);
        }
        if (behind) { sm_behind++; SMF.px += 960.0 * 544.0; continue; }   /* a quad through the camera plane: counted as the whole screen */
        double a = 0.0;
        for (unsigned k = 0; k < 4u; k++) { const unsigned n = (k + 1u) & 3u; a += (double)sx[k] * sy[n] - (double)sx[n] * sy[k]; }
        SMF.px += a < 0.0 ? -a * 0.5 : a * 0.5;
    }
}

/* the log line once every 300 shown frames */
static void ptx_tick(void){
    const uint32_t f = (uint32_t)(vrw_frames_shown() / 300u);
    if (f == ptx_tick_n) return;
    ptx_tick_n = f;
    fprintf(stderr, "VRW PTX batches=%llu quads=%llu alpha=%llu add=%llu sub=%llu untextured=%llu refused=%llu fog=%llu "
            "zwrite_on=%llu ztest_off=%llu stencil_on=%llu im3d_open=%llu depth_as_ngx=%d\n",
            (unsigned long long)PX.batches, (unsigned long long)PX.quads, (unsigned long long)PX.mode[0], (unsigned long long)PX.mode[1],
            (unsigned long long)PX.mode[2], (unsigned long long)PX.untextured, (unsigned long long)PX.refused, (unsigned long long)PX.fog,
            (unsigned long long)PX.zwrite_on, (unsigned long long)PX.ztest_off, (unsigned long long)PX.stencil_on,
            (unsigned long long)PX.im3d_open, VRW_PTX_DEPTH_AS_NGX);
    memset(&PX, 0, sizeof PX);
    fprintf(stderr, "VRW SMOKE frames=%u quads_max=%u px_avg=%.0f px_max=%.0f screens_avg=%.2f screens_max=%.2f behind=%u noview=%u skip=%d\n",
            sm_frames, sm_q_max, sm_frames ? sm_px_sum / sm_frames : 0.0, sm_px_max, sm_frames ? sm_px_sum / sm_frames / (960.0 * 544.0) : 0.0,
            sm_px_max / (960.0 * 544.0), sm_behind, sm_noview, sho_debug_smoke_skip);
    sm_frames = 0; sm_q_max = 0; sm_px_sum = 0.0; sm_px_max = 0.0; sm_behind = 0; sm_noview = 0;
}

int vrw_game_ptx_draw(uint32_t raster, uint32_t mode, const sho_ptx_vertex *v, uint32_t quads){
    ptx_tick();
    if (!v || !quads || quads > PTX_QUADS || mode > 2u) { PX.refused++; return 0; }
    if (!ptx_index_ready) {
        for (uint32_t q = 0; q < PTX_QUADS; q++) {
            uint16_t *x = ptx_index + 6u * q; const uint16_t b = (uint16_t)(4u * q);
            x[0] = b; x[1] = (uint16_t)(b + 1u); x[2] = (uint16_t)(b + 2u); x[3] = (uint16_t)(b + 2u); x[4] = (uint16_t)(b + 3u); x[5] = b;
        }
        ptx_index_ready = 1;
    }
    if (im3d_state != IM3D_NONE) PX.im3d_open++;   /* a game transform still open: the game's 088F2838 replaced it the same way */
    /* 088F2838's render states, and its blend by the mode (089F5700) */
    (void)vrw_state_set(PTX_RS_VERTEXALPHA, 1u);
    (void)vrw_state_set(PTX_RS_RASTER, raster);
    (void)vrw_state_set(PTX_RS_CULL, PTX_CULL_NONE);
    (void)vrw_state_set(PTX_RS_FILTER, PTX_FILTER_LINEAR);
    (void)vrw_state_set(PTX_RS_SRCBLEND, PTX_BLEND_SRCALPHA);
    (void)vrw_state_set(PTX_RS_DESTBLEND, mode == 0u ? PTX_BLEND_INVSRCALPHA : PTX_BLEND_ONE);
    if (mode == 2u) (void)vrw_blend_equation(VRW_BLEND_EQ_REVERSE_SUBTRACT);
    uint32_t zt = 1u, zw = 0u, st = 0u, fog = 0u;
    (void)vrw_state_get(PTX_RS_ZTEST, &zt); (void)vrw_state_get(PTX_RS_ZWRITE, &zw);
    (void)vrw_state_get(PTX_RS_STENCIL, &st); (void)vrw_state_get(PTX_RS_FOG, &fog);
    if (zw) PX.zwrite_on++;
    if (!zt) PX.ztest_off++;
    if (st) PX.stencil_on++;
    if (fog) PX.fog++;
#if VRW_PTX_DEPTH_AS_NGX
    if (!zt) (void)vrw_state_set(PTX_RS_ZTEST, 1u);
    if (zw) (void)vrw_state_set(PTX_RS_ZWRITE, 0u);
    if (st) (void)vrw_state_set(PTX_RS_STENCIL, 0u);
#endif
    if (mode == 2u) sm_measure(v, quads);   /* vrw188o */
    if (!(mode == 2u && sho_debug_smoke_skip)) {   /* vrw189: drawn: the renderer's quarter-size pass (vrw_gxm_render.c SMK) */
    const vrw_im3d_vertices a = { &v[0].x, &v[0].u, (const uint8_t *)&v[0].colour, (uint32_t)sizeof *v };
    (void)vrw_im3d_transform(&a, 4u * quads, NULL);
    (void)vrw_im3d_render(PTX_PRIM_TRILIST, ptx_index, 6u * quads);
    (void)vrw_im3d_end();
    }
#if VRW_PTX_DEPTH_AS_NGX
    if (!zt) (void)vrw_state_set(PTX_RS_ZTEST, 0u);
    if (zw) (void)vrw_state_set(PTX_RS_ZWRITE, zw);
    if (st) (void)vrw_state_set(PTX_RS_STENCIL, st);
#endif
    if (mode == 2u) (void)vrw_blend_equation(VRW_BLEND_EQ_ADD);   /* 0897F17C(4, 0) */
    PX.batches++; PX.quads += quads; PX.mode[mode]++;
    if (!raster) PX.untextured++;
    return 1;
}
