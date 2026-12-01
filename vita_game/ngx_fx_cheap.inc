/* fab38 (Fable): the combat effects' GPU cost (fab37d, SHO_NGX_FX_DIAG).
 * The scene after the world and the fog on the main target costs ~1.8-2 ms
 * of fragment time per 100k PSP pixels; in a fight it covers ~420k (8-11 ms)
 * against ~132k (3.6 ms) otherwise. Two exact savings, same image:
 *
 * HAZE1 (SHO_NGX_HAZE1): the haze composite (04170000 over the frame, FIX
 * 1F1F1F source, 1-Cs destination) was drawn twice over the whole screen
 * (ngx_fix_split): Cd*(1-Cs), then + Cs*FIX. With a grey FIX the same sum is
 * one blend: the vertex alpha carries FIX (source factor SRC_ALPHA), the
 * colour stays unscaled, the destination factor stays 1-Cs. Only when the
 * frame's alpha is not written (pixel mask), the output alpha is the vertex
 * alpha (no texture alpha, no lighting, no alpha test) and the vertices carry
 * an 8888 colour; otherwise the two passes stay.
 *
 * ATEST1 (SHO_NGX_ATEST1): blended effects with the alpha test "alpha > 0"
 * (blood, flashes, sparks) paid for discard on every fragment. Where the
 * blend leaves the target as it was for alpha 0 (SRC_ALPHA with 1-SRC_ALPHA
 * or ONE, add or reverse subtract), nothing writes depth and no stencil test runs, the test
 * rejects nothing visible and is dropped. */
#ifndef SHO_NGX_HAZE1
#define SHO_NGX_HAZE1 0
#endif
#ifndef SHO_NGX_ATEST1
#define SHO_NGX_ATEST1 0
#endif
static uint64_t ngx_haze1_one, ngx_haze1_alpha, ngx_haze1_other, ngx_atest1_removed, ngx_atest1_kept;
/* The haze composite drawn as one pass; 0: draw it as before. */
static int ngx_haze1_draw(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, const ngx_vfmt *f, const uint8_t *vp,
                          unsigned verts, const void *indices, unsigned n, int prim, int textured, int through, const float *uvmul){
#if SHO_NGX_HAZE1
    const uint32_t fix = r->blend_fix_src & 0xFFFFFFu, k = fix & 0xFFu;
    if ((r->pixel_mask >> 24) != 0xFFu) { ngx_haze1_alpha++; return 0; }
    if ((fix >> 8 & 0xFFu) != k || (fix >> 16 & 0xFFu) != k || (textured && tx->alpha) || (r->enable >> NGU_LIGHTING & 1) ||
        (r->enable >> NGU_ALPHA_TEST & 1) || f->off_c < 0 || (rec->vtype >> 2 & 7u) != 7u || !vp || ngx_diag_out || ngx_gdiag) { ngx_haze1_other++; return 0; }
    ngu_raster hr = *r; hr.blend_src = 2;   /* SRC_ALPHA */
    SceGxmFragmentProgram *fp = ngx_fragment(&hr);
    if (!fp) { ngx_haze1_other++; return 0; }
    const unsigned bytes = verts * f->stride;
    uint8_t *q = ngx_alloc(bytes);
    if (!q) { ngx_haze1_other++; return 0; }
    memcpy(q, vp, bytes);
    for (unsigned i = 0; i < verts; i++) q[i * f->stride + (unsigned)f->off_c + 3u] = (uint8_t)k;
    sceGxmSetFragmentProgram(ctx, fp);
    ngx_vertex_uniforms(rec, f, uvmul, through);
    ngx_blend_force = 1;   /* the colour unscaled: FIX is in the alpha */
    ngx_fragment_uniforms(rec, textured);
    ngx_blend_force = 0;
    sceGxmSetVertexStream(ctx, 0, q);
    ngx_diagnostic_draw(rec, r, rec->blk[NGU_BLK_VIEW], f, q, verts, n, prim, fp);
    const int rc = sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n);
    ngx_haze1_one++;
    return rc >= 0 ? 1 : -1;
#else
    (void)rec; (void)r; (void)tx; (void)f; (void)vp; (void)verts; (void)indices; (void)n; (void)prim; (void)textured; (void)through; (void)uvmul;
    return 0;
#endif
}
/* 1: the alpha test of this blended draw cannot change the image. */
static int ngx_atest1_redundant(const ngu_raster *r){
#if SHO_NGX_ATEST1
    if (!(r->enable >> NGU_ALPHA_TEST & 1) || !(r->enable >> NGU_BLEND & 1)) return 0;
    const int rejects_zero_only = (r->alpha_mask & 0xFF) == 0xFF &&
        (((r->alpha_func == 6 || r->alpha_func == 3) && r->alpha_ref == 0) || (r->alpha_func == 7 && r->alpha_ref == 1));
    const int keeps_dst = ((r->blend_op & 7) == 0 || (r->blend_op & 7) == 2) && r->blend_src == 2 &&   /* add, or dst - src (fab40: the dark smoke) */
        (r->blend_dst == 3 || (r->blend_dst >= 10 && (r->blend_fix_dst & 0xFFFFFFu) >= 0x808080u));
    const int depth_write = (r->enable >> NGU_DEPTH_TEST & 1) && r->depth_write;
    if (rejects_zero_only && keeps_dst && !depth_write && !(r->enable >> NGU_STENCIL_TEST & 1)) { ngx_atest1_removed++; return 1; }
    ngx_atest1_kept++;
#else
    (void)r;
#endif
    return 0;
}
static void ngx_fx_cheap_report(void){
#if SHO_NGX_HAZE1 || SHO_NGX_ATEST1
    if (ngx_stat[7] % 300 == 0)
        fprintf(stderr, "PERF NGX_FX_CHEAP frame=%llu haze1_one_pass=%llu haze1_split_alpha=%llu haze1_split_other=%llu atest1_removed=%llu atest1_kept=%llu\n",
                (unsigned long long)ngx_stat[7], (unsigned long long)ngx_haze1_one, (unsigned long long)ngx_haze1_alpha, (unsigned long long)ngx_haze1_other,
                (unsigned long long)ngx_atest1_removed, (unsigned long long)ngx_atest1_kept);
#endif
}
/* fog2 FOGC1 (Claude, 2026-11-03): the fog composite in one pass.
 *
 * fab51 kind-2 solo replays at the truck: the fog composite (088EC20C:
 * 04170000 over the frame, REPLACE/RGB, FIX grey source, 1-Cs destination)
 * is two full-screen draws through ngx_fix_split, 2.29-2.32 ms each against
 * an empty scene of ~0.69 ms: ~1.6 ms of fragment work per pass, 3.2 ms a
 * frame. HAZE1 (above) folds them into one but only when the frame's alpha
 * is not written; the composite writes it (fab51: haze1_split_alpha=15292,
 * haze1_one_pass=0).
 *
 * Two passes give colour R(Cd*(1-Cs)) + R(Cs*k) and alpha R(Ad*(1-As)) + As
 * (As the vertex alpha, TCC RGB). One pass: the vertex alpha carries k
 * (colour factors SRC_ALPHA, 1-Cs as HAZE1); the alpha channel gets its own
 * factors: vertex alpha 0 everywhere -> alpha not written (= Ad, exact);
 * vertex alpha k everywhere -> ONE, 1-SRC_ALPHA (= k + Ad*(1-k)); otherwise
 * (e.g. white vertices, As 255) the colour pass leaves alpha alone and a
 * second, untextured pass writes only alpha: ONE, 1-SRC_ALPHA with the
 * vertex alpha (= As + Ad*(1-As), the two passes' alpha). Whether the
 * hardware's single blend rounds colour as the two passes do is not known:
 * it is measured.
 *
 * Off screen only until proven: on a bench frame (ngx_bench.inc; while the
 * proof is open a fog-check slot every 150 frames) the target as it is just
 * before the composite is copied to a check surface, the variant NOT shown
 * is drawn there, the shown one on the real target, and the two compared
 * over RGBA (VFOG C1CMP: pixels differing in RGB / A, largest difference,
 * GPU us of each scene, both including the ~0.69 ms of an empty scene).
 * Shown after 4 checks with 0 differing pixels and no failure; one failure
 * keeps it off for the build (proofs.txt fogc1=). ux0:data/sho_native/fog_c1.txt
 * "0" never, "1" always (chosen after looking), absent = after proof. */
#ifndef SHO_NGX_FOGC1
#define SHO_NGX_FOGC1 1
#endif
static int ngx_file_digit(const char *path, int dflt);   /* ngx_bench.inc */
static void ngx_pf_note(void);                            /* ngx_proofs.inc */
static int ngx_fogc1_cfg = -2;
static unsigned ngx_fogc1_pass, ngx_fogc1_fail, ngx_fogc1_passm[4]; static int ngx_fogc1_proven;   /* the alpha mode proven (1-3; 0 none): only that one is shown */
static uint64_t ngx_fogc1_one, ngx_fogc1_two, ngx_fogc1_checks, ngx_fogc1_alpha_pass_n;
static struct { int state; SceGxmRenderTarget *rt; SceGxmColorSurface cs; uint32_t *px; unsigned W, H, pitch; uint64_t off_us; } FC1;
static uint8_t ngx_fc1_ba[16384] __attribute__((aligned(64))), ngx_fc1_bb[16384] __attribute__((aligned(64)));
static void ngx_fogc1_config(void){
    if (ngx_fogc1_cfg != -2) return;
    const uint64_t read_from = sceKernelGetProcessTimeWide();   /* bug7g: the file read sits in a 290-346 ms renderer stall? */
    ngx_fogc1_cfg = ngx_file_digit("ux0:data/sho_native/fog_c1.txt", 0);   /* tour1b: no background proofs (spikes); proven on device fab50-fab57b */
    const uint64_t read_to = sceKernelGetProcessTimeWide();
    fprintf(stderr, "VFOG C1 CONFIG cfg=%d built=%d (fog_c1.txt 0 never, 1 always, absent = after 4 exact off-screen checks) read_ms=%.1f t_us=%llu\n", ngx_fogc1_cfg, SHO_NGX_FOGC1,
            (read_to - read_from) / 1000.0, (unsigned long long)read_to);
}
static int ngx_fogc1_shown(int amode){
    ngx_fogc1_config();
    return SHO_NGX_FOGC1 && (ngx_fogc1_cfg == 1 || (ngx_fogc1_cfg == -1 && ngx_fogc1_proven && ngx_fogc1_proven == amode && !ngx_fogc1_fail));
}
/* ngx_bench.inc: a fog-check bench slot is wanted (the proof has no verdict yet) */
static int ngx_fogc1_open(void){
    ngx_fogc1_config();
    return SHO_NGX_FOGC1 && ngx_fogc1_cfg == -1 && !ngx_fogc1_proven && !ngx_fogc1_fail && FC1.state >= 0;
}
/* The composite's form: grey FIX, TCC RGB (or untextured), no lighting or alpha test, through sprites
 * with an 8888 vertex colour. Its vertex alpha range and k. */
static int ngx_fogc1_form(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, const ngx_vfmt *f, const uint8_t *vp, unsigned verts,
                          int prim, int through, int textured, unsigned *amin, unsigned *amax, unsigned *k){
    const uint32_t fix = r->blend_fix_src & 0xFFFFFFu; *k = fix & 0xFFu;
    if (prim != 6 || !through || !vp || !verts || f->off_c < 0 || (rec->vtype >> 2 & 7u) != 7u || (fix >> 8 & 0xFFu) != *k || (fix >> 16 & 0xFFu) != *k ||
        (textured && tx->alpha) || (r->enable >> NGU_LIGHTING & 1) || (r->enable >> NGU_ALPHA_TEST & 1) || ngx_diag_out || ngx_gdiag) return 0;
    unsigned lo = 255u, hi = 0u;
    for (unsigned i = 0; i < verts; i++) { const unsigned a = vp[i * f->stride + (unsigned)f->off_c + 3u]; if (a < lo) lo = a; if (a > hi) hi = a; }
    *amin = lo; *amax = hi;
    return 1;
}
static int ngx_fogc1_amode(unsigned lo, unsigned hi, unsigned k){ return hi == 0u ? 1 : lo == k && hi == k ? 2 : 3; }   /* 3: + an alpha-only pass */
/* amode 3: alpha alone, untextured (the vertex alpha), ONE / 1-SRC_ALPHA, from the record's own vertices */
static SceGxmFragmentProgram *ngx_fogc1_alpha_fp(const ngu_raster *r){
    ngu_raster ar = *r; ar.pixel_mask = (r->pixel_mask & 0xFF000000u) | 0x00FFFFFFu;   /* RGB not written */
    const unsigned saved = ngx_vkey; ngx_vkey = 0;
    ngx_blend_alpha = 2;
    SceGxmFragmentProgram *fp = ngx_fragment(&ar);
    ngx_blend_alpha = 0; ngx_vkey = saved;
    return fp;
}
static int ngx_fogc1_alpha_pass(const ngu_record *rec, const ngu_raster *r, const ngx_vfmt *f, const uint8_t *vp,
                                const void *indices, unsigned n, int prim, int through, const float *uvmul){
    SceGxmFragmentProgram *fp = ngx_fogc1_alpha_fp(r);
    if (!fp) return 0;
    sceGxmSetFragmentProgram(ctx, fp);
    ngx_vertex_uniforms(rec, f, uvmul, through);
    ngx_fragment_uniforms(rec, 0);
    sceGxmSetVertexStream(ctx, 0, vp);
    return sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n) >= 0 ? 1 : -1;
}
/* The one-pass draw into the open scene; 0 no program (the caller draws two passes), -1 draw failed */
static int ngx_fogc1_issue(const ngu_record *rec, const ngu_raster *r, const ngx_vfmt *f, const uint8_t *vp, unsigned verts,
                           const void *indices, unsigned n, int prim, int textured, int through, const float *uvmul, unsigned k, int amode){
    if (amode == 3 && !ngx_fogc1_alpha_fp(r)) return 0;   /* the alpha pass must be drawable before the colour goes */
    ngu_raster hr = *r; hr.blend_src = 2;   /* SRC_ALPHA: k rides in the vertex alpha */
    ngx_blend_alpha = amode == 2 ? 2 : 1;
    SceGxmFragmentProgram *fp = ngx_fragment(&hr);
    ngx_blend_alpha = 0;
    if (!fp) return 0;
    const unsigned bytes = verts * f->stride;
    uint8_t *q = ngx_alloc(bytes);
    if (!q) return 0;
    memcpy(q, vp, bytes);
    for (unsigned i = 0; i < verts; i++) q[i * f->stride + (unsigned)f->off_c + 3u] = (uint8_t)k;
    sceGxmSetFragmentProgram(ctx, fp);
    ngx_vertex_uniforms(rec, f, uvmul, through);
    ngx_blend_force = 1;   /* the colour unscaled: k is in the alpha */
    ngx_fragment_uniforms(rec, textured);
    ngx_blend_force = 0;
    sceGxmSetVertexStream(ctx, 0, q);
    const int rc = sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n) >= 0 ? 1 : -1;
    if (rc < 0 || amode != 3) return rc;
    const int ra = ngx_fogc1_alpha_pass(rec, r, f, vp, indices, n, prim, through, uvmul);
    return ra > 0 ? 1 : -1;   /* no alpha program: the alpha would be wrong, counted as a failed draw */
}
/* The two passes as ngx_draw draws them (the reference, off screen while the one pass is shown) */
static int ngx_fogc1_twopass(const ngu_record *rec, const ngu_raster *r, const ngx_vfmt *f, const uint8_t *vp,
                             const void *indices, unsigned n, int prim, int textured, int through, const float *uvmul){
    ngx_blend_force = 1; SceGxmFragmentProgram *f1 = ngx_fragment(r);
    ngx_blend_force = 2; SceGxmFragmentProgram *f2 = ngx_fragment(r);
    ngx_blend_force = 0;
    if (!f1 || !f2) return 0;
    sceGxmSetVertexStream(ctx, 0, vp);
    int rc = 0;
    for (int p = 1; p <= 2; p++) {
        ngx_blend_force = p;
        sceGxmSetFragmentProgram(ctx, p == 1 ? f1 : f2);
        ngx_vertex_uniforms(rec, f, uvmul, through);
        ngx_fragment_uniforms(rec, textured);
        rc |= sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n);
    }
    ngx_blend_force = 0;
    return rc >= 0 ? 1 : -1;
}
/* The check surface, the size and pitch of the target (2.2 MB at 2x), allocated at the first check */
static int ngx_fogc1_surface(const ngx_target *t){
    const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale;
    if (FC1.state > 0) return t->bpp == 4 && t->pitch == FC1.pitch && W == FC1.W && H == FC1.H && t->pixels;
    if (FC1.state < 0 || t->bpp != 4 || !t->pixels) return 0;
    FC1.state = -1;
    const unsigned bytes = t->pitch * H * 4u, margin = 12u << 20;
    SceKernelFreeMemorySizeInfo m = { .size = sizeof m };
    if (sceKernelGetFreeMemorySize(&m) < 0 || (unsigned)m.size_user < bytes + margin) { fprintf(stderr, "VFOG C1 off reason=memory free_user=%u need=%u\n", (unsigned)m.size_user, bytes + margin); return 0; }
    FC1.px = alloc_gpu_try(bytes, "fogc1-check", t->fbp, 0);
    SceGxmRenderTargetParams p; memset(&p, 0, sizeof p);
    p.width = W; p.height = H; p.scenesPerFrame = 1; p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; p.driverMemBlock = -1;
    if (!FC1.px || sceGxmColorSurfaceInit(&FC1.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                          SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, t->pitch, FC1.px) < 0 || sceGxmCreateRenderTarget(&p, &FC1.rt) < 0) {
        fprintf(stderr, "VFOG C1 off reason=surface\n"); return 0; }
    FC1.W = W; FC1.H = H; FC1.pitch = t->pitch; FC1.state = 1;
    fprintf(stderr, "VFOG C1 check surface %ux%u pitch=%u bytes=%u\n", W, H, t->pitch, bytes);
    return 1;
}
/* Before the shown draw (bench frame): the target as it is now into the check surface, the variant
 * not shown drawn there and timed; then the real scene reopened with the draw's state. 1: compare after. */
static int ngx_fogc1_check_pre(ngx_target *t, const ngu_record *rec, const ngu_raster *r, const ngu_view *v, const ngx_vfmt *f, const uint8_t *vp, unsigned verts,
                               const void *indices, unsigned n, int prim, int textured, int through, const float *uvmul, unsigned k, int amode, int shown_one,
                               SceGxmVertexProgram *vprog, const SceGxmTexture *t0, const SceGxmTexture *t1, SceGxmCullMode cull){
    if (!vprog || ngx_g3_kind() != 0 || !ngx_fogc1_surface(t)) return 0;
    ngx_end_scene(); sceGxmFinish(ctx);
    if (sceGxmTransferCopy(FC1.pitch, FC1.H, 0, 0, SCE_GXM_TRANSFER_COLORKEY_NONE, SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, t->pixels, 0, 0, (int32_t)(FC1.pitch * 4u),
                           SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, FC1.px, 0, 0, (int32_t)(FC1.pitch * 4u), NULL, 0, NULL) < 0) {
        ngx_begin(t, r->zbp, ngx_ds_need(rec));
        sceGxmSetVertexProgram(ctx, vprog); sceGxmSetFragmentTexture(ctx, 0, t0); sceGxmSetFragmentTexture(ctx, 1, t1);
        ngx_raster_state(r, v); sceGxmSetCullMode(ctx, cull); sceGxmSetVertexStream(ctx, 0, vp);
        fprintf(stderr, "VFOG C1 SKIP reason=copy\n"); return 0; }
    sceGxmTransferFinish();
    int rc = sceGxmBeginScene(ctx, 0, FC1.rt, NULL, NULL, NULL, &FC1.cs, NULL);
    if (rc >= 0) {
        sceGxmSetViewport(ctx, FC1.W * 0.5f, FC1.W * 0.5f, FC1.H * 0.5f, -(float)FC1.H * 0.5f, 0.0f, 1.0f);
        sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED);
        sceGxmSetVertexProgram(ctx, vprog);
        sceGxmSetFragmentTexture(ctx, 0, t0); sceGxmSetFragmentTexture(ctx, 1, t1);
        ngx_raster_state(r, v); sceGxmSetCullMode(ctx, cull);
        /* glare1 crash: the uniforms take the target size from ngx_cur, which
         * ngx_end_scene above cleared; the check surface has t's size. First
         * run ever once mem1 freed the 14.8 MB this check needs. */
        ngx_cur = t;
        rc = shown_one ? ngx_fogc1_twopass(rec, r, f, vp, indices, n, prim, textured, through, uvmul)
                       : ngx_fogc1_issue(rec, r, f, vp, verts, indices, n, prim, textured, through, uvmul, k, amode);
        ngx_cur = NULL;   /* no scene of ours is open: ngx_begin below must begin one */
        sceGxmEndScene(ctx, NULL, NULL);
        const uint64_t at = ngx_now(); sceGxmFinish(ctx); FC1.off_us = ngx_now() - at;
    }
    ngx_begin(t, r->zbp, ngx_ds_need(rec));   /* the real scene again, the draw's state as ngx_draw set it */
    sceGxmSetVertexProgram(ctx, vprog);
    sceGxmSetFragmentTexture(ctx, 0, t0); sceGxmSetFragmentTexture(ctx, 1, t1);
    ngx_raster_state(r, v); sceGxmSetCullMode(ctx, cull);
    sceGxmSetVertexStream(ctx, 0, vp);
    if (rc <= 0) { fprintf(stderr, "VFOG C1 SKIP reason=offscreen_draw rc=%d\n", rc); return 0; }
    return 1;
}
/* After the shown draw: its scene ended (bench: finished and timed), the target against the check surface */
static void ngx_fogc1_check_post(ngx_target *t, int shown_one, int off_one, int amode, unsigned amin, unsigned amax, unsigned k){
    ngx_end_scene();
    if (shown_one == off_one) { fprintf(stderr, "VFOG C1 SKIP reason=same_variant shown_one=%d\n", shown_one); return; }   /* the one pass fell back to two */
    const uint64_t real_us = ngx_bench_last_gpu, at = ngx_now();
    unsigned rgb = 0, rgb1 = 0, rgbmax = 0, a = 0, amaxd = 0;
    const unsigned rb = FC1.pitch * 4u, R = rb <= sizeof ngx_fc1_ba ? (unsigned)(sizeof ngx_fc1_ba / rb) : 0u;
    for (unsigned y = 0; R && y < FC1.H; y += R) {
        const unsigned rows = FC1.H - y < R ? FC1.H - y : R;
        memcpy(ngx_fc1_ba, (const uint32_t *)t->pixels + (size_t)y * FC1.pitch, (size_t)rows * rb);
        memcpy(ngx_fc1_bb, FC1.px + (size_t)y * FC1.pitch, (size_t)rows * rb);
        for (unsigned j = 0; j < rows; j++) {
            const uint32_t *pa = (const uint32_t *)ngx_fc1_ba + (size_t)j * FC1.pitch, *pb = (const uint32_t *)ngx_fc1_bb + (size_t)j * FC1.pitch;
            if (!memcmp(pa, pb, FC1.W * 4u)) continue;
            for (unsigned i = 0; i < FC1.W; i++) if (pa[i] != pb[i]) {
                unsigned dc = 0;
                for (int c = 0; c < 24; c += 8) { const int d = (int)(pa[i] >> c & 255u) - (int)(pb[i] >> c & 255u); const unsigned ad = (unsigned)(d < 0 ? -d : d); if (ad > dc) dc = ad; }
                const int dA = (int)(pa[i] >> 24) - (int)(pb[i] >> 24); const unsigned adA = (unsigned)(dA < 0 ? -dA : dA);
                if (dc) { rgb++; rgb1 += dc > 1u; if (dc > rgbmax) rgbmax = dc; }
                if (adA) { a++; if (adA > amaxd) amaxd = adA; }
            }
        }
    }
    const int compared = R != 0;
    ngx_fogc1_checks++;
    if (!shown_one && compared) {   /* the proof: the one pass (off screen) against the shown two */
        if (!rgb && !a) { ngx_fogc1_pass++; ngx_fogc1_passm[amode & 3]++; } else ngx_fogc1_fail++;
        const int was = ngx_fogc1_proven;
        if (ngx_fogc1_fail) ngx_fogc1_proven = 0;
        else if (!ngx_fogc1_proven && ngx_fogc1_passm[amode & 3] >= 4u) ngx_fogc1_proven = amode;
        if (ngx_fogc1_proven != was) fprintf(stderr, "VFOG C1 PROVEN alpha_mode=%d shown=%d frame=%llu\n", ngx_fogc1_proven, ngx_fogc1_shown(amode), (unsigned long long)ngx_stat[7]);
        ngx_pf_note();
    } else if (shown_one && compared && (rgb || a) && ngx_fogc1_cfg == -1) {   /* shown after proof and now differs: off */
        ngx_fogc1_fail++; ngx_fogc1_proven = 0; ngx_pf_note();
        fprintf(stderr, "VFOG C1 WITHDRAWN shown=0 frame=%llu\n", (unsigned long long)ngx_stat[7]);
    }
    fprintf(stderr, "VFOG C1CMP frame=%llu shown=%s offscreen=%s diff_rgb_px=%u of %u rgb_over1=%u max_rgb=%u diff_a_px=%u max_a=%u vtx_alpha=%u..%u fix=%u alpha_mode=%d "
                    "shown_us=%llu offscreen_us=%llu cmp_us=%llu pass=%u fail=%u proven=%d cfg=%d\n",
            (unsigned long long)ngx_stat[7], shown_one ? "one" : "two", shown_one ? "two" : "one", rgb, FC1.W * FC1.H, rgb1, rgbmax, a, amaxd, amin, amax, k, amode,
            (unsigned long long)real_us, (unsigned long long)FC1.off_us, (unsigned long long)(ngx_now() - at), ngx_fogc1_pass, ngx_fogc1_fail, ngx_fogc1_proven, ngx_fogc1_cfg);
}
static void ngx_fogc1_report(void){
    if (SHO_NGX_FOGC1 && ngx_stat[7] % 300 == 0 && (ngx_fogc1_one || ngx_fogc1_two))
        fprintf(stderr, "PERF NGX_FOGC1 frame=%llu one_pass=%llu two_pass=%llu with_alpha_pass=%llu checks=%llu pass=%u fail=%u shown_mode=%d\n",
                (unsigned long long)ngx_stat[7], (unsigned long long)ngx_fogc1_one, (unsigned long long)ngx_fogc1_two, (unsigned long long)ngx_fogc1_alpha_pass_n,
                (unsigned long long)ngx_fogc1_checks, ngx_fogc1_pass, ngx_fogc1_fail, ngx_fogc1_cfg == 1 ? 9 : ngx_fogc1_proven);
}
