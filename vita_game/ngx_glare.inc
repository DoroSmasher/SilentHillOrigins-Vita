/* g2 (2026-11-03): light-glare visibility on the GPU (see glare_vis.h).
 *
 * Before: 088EBF08 drew a POINT sampling the main buffer's alpha (the PSP's
 * stencil) into pixel 480+slot of 04000000, and read that byte back from guest
 * VRAM. Slots 0/1 were served from a frame-end copy (probe162/ngx_debug_exposure);
 * any other slot was a guest VRAM read: front drain + worker join, ~7 ms per
 * read, two reads per call (tour1c: 13302 drains, 91 s; 088EBF08 2.8% of the
 * guest samples, 35-40 ms a frame in rooms with several glare lights). Each
 * point also closed the main scene and opened 04000000 (scene #6).
 *
 * Now: glare_native.c records an NGU_REC_PROBE; here, in record order, a quad
 * over the light's pixel in the open main scene with colour writes off, depth
 * ALWAYS, stencil NOT_EQUAL 0 (reads, never writes) and the visibility test
 * counting into index = slot. No scene break, no readback, no wait: the
 * counters of a frame are read when its scratch bank comes round again, after
 * ngx_async_frame_begin waited for that frame's fence (or the frame finished
 * synchronously), i.e. two frames later, the PSP's own one-frame-late read plus
 * one. Results go to sho_glare_visible (one bit per slot) for CPU0.
 *
 * Log: GLARE CONFIG once; PERF GLARE_GPU every 300 frames. */
#include "glare_vis.h"
_Atomic uint32_t sho_glare_visible;                       /* CPU1 writes, CPU0 reads */
_Atomic uint32_t sho_glare_epoch[SHO_GLARE_SLOTS];        /* CPU0 bumps on a clear */
_Atomic int sho_glare_native_on;                          /* CPU0: a native glare call ran */
static _Atomic int ngx_gl_ready;                          /* 1 once the buffer is set up */
static uint32_t *ngx_gl_vis;                              /* two banks of SHO_GLARE_BANK_BYTES */
static uint32_t ngx_gl_probed[2], ngx_gl_probe_epoch[2][SHO_GLARE_SLOTS];
static unsigned ngx_gl_bank; static int ngx_gl_state;     /* 0 untried, 1 on, -1 unavailable */
static uint64_t ngx_gl_probes, ngx_gl_rejected, ngx_gl_reads, ngx_gl_visible_reads, ngx_gl_stale;
int sho_glare_gpu_ready(void){ return atomic_load_explicit(&ngx_gl_ready, memory_order_acquire) > 0; }
/* Frame start, after ngx_async_frame_begin (no scene open). */
static void ngx_glare_frame_begin(void){
    if (!ngx_gl_state) {
        ngx_gl_vis = alloc_gpu_try(4096u, "ngx-glare-visibility", 0, 0);
        ngx_gl_state = ngx_gl_vis ? 1 : -1;
        if (ngx_gl_vis) memset(ngx_gl_vis, 0, 4096u);
        fprintf(stderr, "GLARE CONFIG visibility_buffer=%d slots=%u cores=%u stride=%u banks=2\n",
                ngx_gl_state, SHO_GLARE_SLOTS, SHO_GLARE_CORES, SHO_GLARE_STRIDE);
    }
    if (ngx_gl_state < 0) return;
    const unsigned bank = ngx_scratch_bank[1] ? ngx_scratch_parity : 0u;
    uint32_t *v = ngx_gl_vis + bank * (1024u / 4u);
    if (ngx_gl_probed[bank]) {   /* that frame completed: its fence was waited for, or it finished */
        uint32_t now[SHO_GLARE_SLOTS];
        for (unsigned s = 0; s < SHO_GLARE_SLOTS; s++) now[s] = atomic_load_explicit(&sho_glare_epoch[s], memory_order_acquire);
        const uint32_t probed = ngx_gl_probed[bank];
        const uint32_t valid = sho_glare_current(probed, ngx_gl_probe_epoch[bank], now);
        const uint32_t visible = sho_glare_fold(v, probed);
        uint32_t old = atomic_load_explicit(&sho_glare_visible, memory_order_relaxed);
        while (!atomic_compare_exchange_weak_explicit(&sho_glare_visible, &old, sho_glare_merge(old, valid, visible),
                                                      memory_order_release, memory_order_relaxed)) {}
        ngx_gl_reads += (uint64_t)__builtin_popcount(valid); ngx_gl_visible_reads += (uint64_t)__builtin_popcount(visible & valid);
        ngx_gl_stale += (uint64_t)__builtin_popcount(probed & ~valid);
    }
    memset(v, 0, SHO_GLARE_BANK_BYTES);   /* uncached: the GPU sees zeros */
    ngx_gl_probed[bank] = 0; ngx_gl_bank = bank;
    sceGxmSetVisibilityBuffer(ctx, v, SHO_GLARE_STRIDE);
    atomic_store_explicit(&ngx_gl_ready, 1, memory_order_release);
    /* The exposure-pair gate (ngx_debug_native_only_ready) was opened by the
     * POINT that 088EBF08/088EC0E0 drew every frame; those points are gone. */
    if (atomic_load_explicit(&sho_glare_native_on, memory_order_relaxed) &&
        !(atomic_load_explicit(&ngx_debug_exposure_pair, memory_order_acquire) & 0x10000u))
        atomic_store_explicit(&ngx_debug_exposure_pair, 0x10000u, memory_order_release);
    if (ngx_stat[7] % 300 == 0) {
        extern uint64_t ngu_glare_records;
        fprintf(stderr, "PERF GLARE_GPU frame=%llu records=%llu probes=%llu rejected=%llu reads=%llu visible=%llu stale=%llu bits=%08X scene_breaks=0 readbacks=0\n",
                (unsigned long long)ngx_stat[7], (unsigned long long)ngu_glare_records, (unsigned long long)ngx_gl_probes,
                (unsigned long long)ngx_gl_rejected, (unsigned long long)ngx_gl_reads, (unsigned long long)ngx_gl_visible_reads,
                (unsigned long long)ngx_gl_stale, (unsigned)atomic_load_explicit(&sho_glare_visible, memory_order_relaxed));
    }
}
static void ngx_glare_probe(const ngu_record *rec){
    const unsigned slot = rec->count;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    if (ngx_gl_state <= 0 || slot >= SHO_GLARE_SLOTS || NL.in_shadow || ngx_smap_pass || !r) { ngx_gl_rejected++; return; }
    /* The stencil to test is the one the occlusion quad wrote: the target and
     * depth buffer in force at the probe, which the original sampled (draw base + offset). */
    if (ngx_vram(r->fbp) != ngx_vram(rec->vaddr)) { ngx_gl_rejected++; return; }
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, (unsigned)r->psm);
    const int x = (int)rec->copy[0], y = (int)rec->copy[1];
    if (!t || !t->depth || x < 0 || y < 0 || x >= (int)t->w || y >= (int)t->h) { ngx_gl_rejected++; return; }
    const int s = (int)scale;
    ngx_sc_rect need = { (unsigned)(x * s), (unsigned)(y * s), (unsigned)((x + 1) * s), (unsigned)((y + 1) * s) };
    ngx_sc_need = &need;
    ngx_begin(t, r->zbp, 1u);   /* tested only: the open main scene goes on */
    ngx_sc_need = NULL;
    if (ngx_cur != t || !ngx_cur_depth || !ngx_clear_fmt) { ngx_gl_rejected++; return; }
    typeof(*ngx_clear_quad) *q = ngx_alloc(4 * sizeof *q);
    if (!q) { ngx_gl_rejected++; return; }
    const float x0 = (float)x, y0 = (float)y, x1 = x0 + 1.0f, y1 = y0 + 1.0f;
    const float xs[4] = { x0, x1, x0, x1 }, ys[4] = { y0, y0, y1, y1 };
    for (int i = 0; i < 4; i++) { q[i].x = xs[i]; q[i].y = ys[i]; q[i].z = 0.0f; q[i].c = 0; }
    ngu_raster cr; memset(&cr, 0, sizeof cr); cr.pixel_mask = 0xFFFFFFFFu;   /* no colour, no alpha written */
    ngx_vkey = 0;
    SceGxmFragmentProgram *fp = ngx_fragment(&cr);
    if (!fp) { ngx_gl_rejected++; return; }
    sceGxmSetVertexProgram(ctx, ngx_clear_fmt->vp); sceGxmSetFragmentProgram(ctx, fp);
    ngu_record fake = *rec; ngu_light_block lb; memset(&lb, 0, sizeof lb); ngu_texture tb; memset(&tb, 0, sizeof tb);
    fake.kind = NGU_REC_CLEAR; fake.vtype = ngx_clear_fmt->vtype;
    fake.blk[NGU_BLK_LIGHT] = &lb; fake.blk[NGU_BLK_TEX] = &tb; fake.blk[NGU_BLK_RASTER] = &cr;
    const float one[4] = { 1, 1, 0, 0 };
    ngx_vertex_uniforms(&fake, ngx_clear_fmt, one, 1);
    ngx_fragment_uniforms(&fake, 0);
    sceGxmSetFragmentTexture(ctx, 0, &white_texture);
    sceGxmSetFragmentTexture(ctx, 1, &white_texture);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_NOT_EQUAL, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0);
    sceGxmSetFrontStencilRef(ctx, 0);
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetFrontVisibilityTestIndex(ctx, slot); sceGxmSetBackVisibilityTestIndex(ctx, slot);
    sceGxmSetFrontVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT); sceGxmSetBackVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
    sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED); sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
    sceGxmSetVertexStream(ctx, 0, q);
    const int rc = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4);
    sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED); sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
    if (rc < 0) { ngx_gl_rejected++; return; }
    ngx_gl_probed[ngx_gl_bank] |= 1u << slot; ngx_gl_probe_epoch[ngx_gl_bank][slot] = rec->copy[2];
    ngx_gl_probes++;
}
