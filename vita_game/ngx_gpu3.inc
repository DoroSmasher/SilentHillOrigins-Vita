/* gpu3 (Claude, 2026-11-03): where the main scene's GPU time goes, and C1.
 *
 * fab48b at the truck (serialised bench frames): the main world scene #3
 * (0404C000, 98-143 draws) takes 9.7-11.3 ms of the frame's ~28 ms of GPU.
 * Nothing said which part: vertex work, rasterisation, texture reads,
 * fragment shading or the surfaces' load and store at 2x.
 *
 * Bench frames (every 150th, ngx_bench.inc) are of three kinds:
 *   0 as before (no recording at all: the lead's numbers stay comparable);
 *     world2: every bench frame is kind 0 except one per ~20 s (process
 *     time), which runs 1, 1, 2, 1, 1, 2, ... (fab49: kinds 1 and 2 every 150
 *     frames stalled the game 0.3-0.9 s each time);
 *   1 ablations: each scene on a 512x272 8888 target (the main one) is
 *     recorded (ngx_gpu3_wrap.inc) and replayed into a shadow surface of the
 *     same size, from a copy of the real surfaces as they were at the scene's
 *     begin, each replay finished and timed: as recorded, the depth not loaded
 *     (C1), depth NEVER (vertex + tiling + depth test, no fragment program),
 *     every primitive clipped away (vertex work only), every texture white,
 *     one flat opaque program for all draws, and empty scenes of each
 *     depth load/store configuration;
 *   2 every draw of such a scene alone in a scene of its own, as recorded and
 *     with depth NEVER (its fragment cost = the difference), plus the empty
 *     scene of the same configuration, and what the draw is (state, programs
 *     and their instruction counts, texture, an estimate of its screen area).
 * Nothing replayed is shown: the shown frame is the real one.
 *
 * C1: a scene that begins with a sceGuClear of colour, depth and stencil over
 * the whole buffer (the main scene does, every frame) still loaded its depth
 * and stencil from memory (FORCE_LOAD, ~2.8 MB at 2x) only for the clear to
 * overwrite every value. It now starts from background values instead
 * (ForceLoad off; background = the clear's own depth and stencil, so even a
 * clear that failed to draw would leave the same values), the clear quad is
 * drawn as before. Shown only after kind-1 replays proved it pixel-exact on
 * this device (colour, depth and stencil compared with the real scene):
 * ux0:data/sho_native/gpu3_c1.txt "0" never, "1" always, absent = after
 * proof (4 exact replays each with and without C1, no failure). gpu3diag.txt "0":
 * no recording or replays (kinds 1 and 2 run as kind 0).
 *
 * world2: C1 was never eligible on the device (fab49 c1_eligible=0): the
 * game clears 480x272 of the 512x272 target, and the test wanted the whole
 * target. Columns 480..511 are never drawn or shown, but with C1 their depth
 * and stencil would be background values instead of last frame's. A clear of
 * the 480-pixel screen is now eligible; the proof compares colour over the
 * whole target and depth/stencil inside the clear's rectangle, once the
 * depth/stencil memory layout is known: one kind-1 replay of the clear alone
 * into a filled shadow (GPU3 C1 LAYOUT) gives which elements the rectangle
 * covers, checked against 32x32 tiles and linear rows; neither exact = the
 * whole surfaces are compared as before. Differences outside are logged
 * (alt_out_z, alt_out_s).
 *
 * world2 W2 (ngx_gpu3_wrap.inc): kind-1 frames also replay the scene with its
 * DISCARD draws after the opaque ones (w2_us, w2_diff_*); shown after 4 exact
 * replays (w2_order.txt "0" never, "1" always).
 *
 * quiet: without diag.txt "1" (or gpu3diag.txt "1") the harness runs kind 1
 * only, and only while C1 or W2 (in the proof mode) has no verdict; verdicts
 * are kept in proofs.txt (ngx_proofs.inc).
 *
 * The compares read both surfaces through a cached bounce buffer in 32 KB
 * blocks (memcpy bursts) instead of single uncached loads (fab49 cmp_us 0.41 s). */
static int ngx_g3_cfg = -2, ngx_c1_cfg = -2, ngx_w2_cfg = -2;
static unsigned ngx_w2_pass, ngx_w2_fail, ngx_w2_v0_fail; static int ngx_w2_proven;
static unsigned ngx_c1_last_x1, ngx_c1_last_y1;   /* the eligible clear's rectangle, in samples */
static unsigned ngx_c1_v0_pass, ngx_c1_v0_fail, ngx_c1_pass, ngx_c1_fail;
static int ngx_c1_proven;
static uint64_t ngx_c1_scenes, ngx_c1_eligible;
static int ngx_c1_last_ok; static float ngx_c1_last_z; static unsigned ngx_c1_last_s;
static void ngx_g3_config(void){
    if (ngx_g3_cfg != -2) return;
    ngx_pf_load();
    ngx_g3_cfg = ngx_file_digit("ux0:data/sho_native/gpu3diag.txt", 0);   /* tour1b: no background proofs (spikes); proven on device fab50-fab57b */   /* quiet: -1 = 1 with diag.txt, else proofs only */
    ngx_c1_cfg = ngx_file_digit("ux0:data/sho_native/gpu3_c1.txt", 1);
    ngx_w2_cfg = ngx_file_digit("ux0:data/sho_native/w2_order.txt", 1);
    fprintf(stderr, "GPU3 CONFIG diag=%d c1=%d w2=%d (-1 = shown after off-screen proof) harness_period_s=20\n", ngx_g3_cfg, ngx_c1_cfg, ngx_w2_cfg);
}
static unsigned ngx_record_index_g3(void){ return ngx_record_index; }
/* C1: the record is a clear of colour, depth and stencil over the whole target t */
static int ngx_c1_full_clear(const ngu_record *q, const ngx_target *t, uint32_t zbp, float *z, unsigned *s, unsigned *rx1, unsigned *ry1){
    if (!q || NL.in_shadow || ngx_smap_pass || ngx_gdiag == 3 || ngx_ab78 == 2) return 0;
    const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_view *v = q->blk[NGU_BLK_VIEW];
    if (q->kind != NGU_REC_CLEAR || !r || !v || (q->vtype & 6u) != 6u) return 0;
    if (ngx_vram(r->fbp) != t->fbp || ((r->zbp ^ zbp) & 0x001FFFFFu)) return 0;
    const int x0 = v->scissor[0], y0 = v->scissor[1], x1 = v->scissor[2] + 1, y1 = v->scissor[3] + 1;
    const int need_w = t->w > 480u ? 480 : (int)t->w;   /* world2: the game clears its 480-pixel screen of the 512-wide target */
    const int all = x1 <= x0 || y1 <= y0;   /* ngx_clear: an empty scissor clears it all */
    if (!all && (x0 > 0 || y0 > 0 || x1 < need_w || y1 < (int)t->h)) return 0;
    *rx1 = (all || x1 > (int)t->w ? t->w : (unsigned)x1) * (unsigned)scale; *ry1 = (all || y1 > (int)t->h ? t->h : (unsigned)y1) * (unsigned)scale;
    *z = (float)(q->iaddr & 0xFFFFu) * (1.0f / 65535.0f);   /* the through vertex shader's aPos.z * (1/65535), viewport z 0..1 */
    *s = (unsigned)(uint8_t)q->count;                      /* sceGuClearStencil (ngx_clear's stencil ref) */
    return 1;
}
static int ngx_c1_choose(ngx_target *t, ngx_depth *d, uint32_t zbp, unsigned mode){
    ngx_c1_last_ok = 0;
    if (!d || mode != 2 || !ngx_c1_clear_rec) return 0;
    ngx_g3_config();
    float z; unsigned s, x1, y1;
    if (!ngx_c1_full_clear(ngx_c1_clear_rec, t, zbp, &z, &s, &x1, &y1)) return 0;
    ngx_c1_eligible++; ngx_c1_last_ok = 1; ngx_c1_last_z = z; ngx_c1_last_s = s; ngx_c1_last_x1 = x1; ngx_c1_last_y1 = y1;
    const int on = ngx_c1_cfg == 0 ? 0 : ngx_c1_cfg == 1 ? 1 : ngx_c1_proven;
    if (!on) return 0;
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&d->ds_nl, z); sceGxmDepthStencilSurfaceSetBackgroundStencil(&d->ds_nl, (unsigned char)s);
    ngx_c1_scenes++;
    return 1;
}

/* ---- the harness ---------------------------------------------------------- */
static unsigned ngx_g3_kind(void){ return ngx_g3_k; }
static struct {
    int state;   /* 0 not tried, 1 ready, -1 off */
    SceGxmRenderTarget *rt; SceGxmColorSurface cs; uint32_t *px; unsigned pitch, W, H;
    float *dmem; uint8_t *smem; unsigned dw, dh;
    SceGxmDepthStencilSurface ds[5];   /* G3_DS_* */
    uint32_t *p_px; float *p_d; uint8_t *p_s;   /* the real surfaces at the scene's begin */
    const SceGxmFragmentProgram *flat;
    int shadow_cdram, pristine_cdram;
} G3;
enum { G3_DS_NONE, G3_DS_LS, G3_DS_LNS, G3_DS_NLS, G3_DS_NLNS };
static const char *const ngx_g3_dsname[5] = { "none", "load_store", "load", "store", "neither" };
enum { G3_SAME, G3_NEVER, G3_CLIPALL, G3_WHITE, G3_FLAT };
static struct {
    int armed, active;
    ngx_target *t; ngx_depth *d; unsigned mode; int c1, eligible; float z; unsigned s;
    unsigned ord; uint32_t first_rec; int has_depth;
    unsigned cx1, cy1;   /* the eligible clear's rectangle, samples */
} G3S;
/* world2: a harness frame (kind 1 or 2) at most once per NGX_G3_PERIOD_US; kind 1 twice as often (the proofs) */
#define NGX_G3_PERIOD_US 20000000ull
static uint64_t ngx_g3_last_us; static unsigned ngx_g3_slot;
static int ngx_pf_open(void);   /* ngx_proofs.inc: a variant still waits for a harness proof */
static unsigned ngx_g3_pick(void){
    ngx_g3_config();
    if (ngx_g3_cfg == 0 || G3.state < 0) return 0;
    const int full = ngx_g3_cfg == 1 || ngx_diag_on();   /* quiet: fab51's harness; else kind 1 only while C1 or W2 waits for proof */
    if (!full && !ngx_pf_open()) return 0;
    const uint64_t now = ngx_now();
    if (now - ngx_g3_last_us < NGX_G3_PERIOD_US) return 0;
    ngx_g3_last_us = now;
    if (!full) return 1;
    static const unsigned char seq[3] = { 1, 1, 2 };
    return seq[ngx_g3_slot++ % 3u];
}
static void *ngx_g3_alloc(unsigned bytes, int cdram){
    const unsigned align = cdram ? 256u * 1024u : 4096u; bytes = (bytes + align - 1u) & ~(align - 1u);
    SceUID uid = sceKernelAllocMemBlock("sho_gpu3", cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, NULL);
    if (uid < 0) return NULL;
    void *p = NULL;
    if (sceKernelGetMemBlockBase(uid, &p) < 0 || !p || sceGxmMapMemory(p, bytes, SCE_GXM_MEMORY_ATTRIB_RW) < 0) { sceKernelFreeMemBlock(uid); return NULL; }
    return p;
}
static int ngx_g3_init(const ngx_target *t, const ngx_depth *d){
    if (G3.state) return G3.state > 0;
    G3.state = -1;
    const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale, pitch = t->pitch;
    const unsigned dw = ngx_align(512u * (unsigned)scale, 32), dh = ngx_align(272u * (unsigned)scale, 32);
    const unsigned cbytes = pitch * H * 4u, dbytes = dw * dh * 4u, sbytes = dw * dh, need = cbytes + dbytes + sbytes + 3u * 256u * 1024u;
    SceKernelFreeMemorySizeInfo m = { .size = sizeof m }; const int mrc = sceKernelGetFreeMemorySize(&m);
    const unsigned margin = 12u << 20;
    unsigned cdram = mrc >= 0 ? m.size_cdram : 0, user = mrc >= 0 ? m.size_user : 0;
    fprintf(stderr, "GPU3 HARNESS init W=%u H=%u pitch=%u dw=%u dh=%u need=%u free_user=%u free_cdram=%u rc=%08X\n", W, H, pitch, dw, dh, need, user, cdram, (unsigned)mrc);
    if (mrc < 0) return 0;
    G3.shadow_cdram = cdram >= need + margin;
    if (!G3.shadow_cdram && user < need + margin) { fprintf(stderr, "GPU3 HARNESS off reason=memory(shadow)\n"); return 0; }
    if (G3.shadow_cdram) cdram -= need; else user -= need;
    G3.pristine_cdram = !(user >= need + margin);
    if (G3.pristine_cdram && cdram < need + margin) { fprintf(stderr, "GPU3 HARNESS off reason=memory(pristine)\n"); return 0; }
    G3.px = ngx_g3_alloc(cbytes, G3.shadow_cdram); G3.dmem = ngx_g3_alloc(dbytes, G3.shadow_cdram); G3.smem = ngx_g3_alloc(sbytes, G3.shadow_cdram);
    G3.p_px = ngx_g3_alloc(cbytes, G3.pristine_cdram); G3.p_d = ngx_g3_alloc(dbytes, G3.pristine_cdram); G3.p_s = ngx_g3_alloc(sbytes, G3.pristine_cdram);
    if (!G3.px || !G3.dmem || !G3.smem || !G3.p_px || !G3.p_d || !G3.p_s) { fprintf(stderr, "GPU3 HARNESS off reason=alloc\n"); return 0; }
    G3.W = W; G3.H = H; G3.pitch = pitch; G3.dw = dw; G3.dh = dh;
    if (sceGxmColorSurfaceInit(&G3.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, pitch, G3.px) < 0) { fprintf(stderr, "GPU3 HARNESS off reason=colour_surface\n"); return 0; }
    SceGxmRenderTargetParams p; memset(&p, 0, sizeof p);
    p.width = W; p.height = H; p.scenesPerFrame = 8; p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; p.driverMemBlock = -1;
    const int rc = sceGxmCreateRenderTarget(&p, &G3.rt);
    if (rc < 0) { G3.rt = NULL; fprintf(stderr, "GPU3 HARNESS off reason=render_target rc=%08X\n", (unsigned)rc); return 0; }
    for (int k = G3_DS_LS; k <= G3_DS_NLNS; k++) {
        if (sceGxmDepthStencilSurfaceInit(&G3.ds[k], SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, G3.dmem, G3.smem) < 0) {
            fprintf(stderr, "GPU3 HARNESS off reason=depth_surface\n"); return 0; }
        sceGxmDepthStencilSurfaceSetForceLoadMode(&G3.ds[k], k == G3_DS_LS || k == G3_DS_LNS ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        sceGxmDepthStencilSurfaceSetForceStoreMode(&G3.ds[k], k == G3_DS_LS || k == G3_DS_NLS ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
    }
    {   ngu_raster z; memset(&z, 0, sizeof z); const unsigned saved = ngx_vkey; const ngx_fparams *saved_fp = ngx_cur_fp;
        ngx_vkey = 0; G3.flat = ngx_fragment(&z); ngx_vkey = saved; ngx_cur_fp = saved_fp; }
    (void)d;
    G3.state = 1;
    fprintf(stderr, "GPU3 HARNESS ready shadow=%s pristine=%s flat=%d\n", G3.shadow_cdram ? "cdram" : "lpddr", G3.pristine_cdram ? "cdram" : "lpddr", G3.flat != NULL);
    return 1;
}
static int ngx_g3_copy(void *dst, const void *src, unsigned w, unsigned h, unsigned stride_bytes){   /* a byte copy on the transfer engine (32-bit units, no conversion) */
    return sceGxmTransferCopy(w, h, 0, 0, SCE_GXM_TRANSFER_COLORKEY_NONE, SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, src, 0, 0, (int32_t)stride_bytes,
                              SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, dst, 0, 0, (int32_t)stride_bytes, NULL, 0, NULL);
}
static int ngx_g3_snap(const ngx_target *t, const ngx_depth *d){   /* the real surfaces into the pristine copy */
    int rc = ngx_g3_copy(G3.p_px, t->pixels, G3.pitch, G3.H, G3.pitch * 4u);
    if (rc >= 0 && d) rc = ngx_g3_copy(G3.p_d, d->mem, G3.dw, G3.dh, G3.dw * 4u);
    if (rc >= 0 && d) rc = ngx_g3_copy(G3.p_s, d->smem, G3.dw / 4u, G3.dh, G3.dw);
    sceGxmTransferFinish();
    return rc >= 0;
}
static int ngx_g3_restore(void){   /* the pristine copy into the shadow surfaces */
    int rc = ngx_g3_copy(G3.px, G3.p_px, G3.pitch, G3.H, G3.pitch * 4u);
    if (rc >= 0 && G3S.has_depth) rc = ngx_g3_copy(G3.dmem, G3.p_d, G3.dw, G3.dh, G3.dw * 4u);
    if (rc >= 0 && G3S.has_depth) rc = ngx_g3_copy(G3.smem, G3.p_s, G3.dw / 4u, G3.dh, G3.dw);
    sceGxmTransferFinish();
    return rc >= 0;
}
static int ngx_g3_budget_ok(void){ return ngx_now() - ngx_bench_t0 < 900000u; }   /* the guest gives presentation 3 s (P12) */
static void ngx_g3_pre_begin(ngx_target *t, ngx_depth *d, unsigned mode, int c1, const SceGxmValidRegion *valid){
    G3S.armed = 0;
    if (!ngx_bench_frame || ngx_g3_kind() == 0 || valid || !t || !t->depth || t->bpp != 4 || t->w != 512u || t->h != 272u || !t->pixels) return;
    ngx_g3_config(); if (ngx_g3_cfg == 0 || !ngx_g3_budget_ok()) return;
    if (d && (!d->sampled || !d->smem)) return;
    if (!ngx_g3_init(t, d) || t->pitch != G3.pitch || (d && (d->dw != G3.dw || d->dh != G3.dh))) return;
    sceGxmFinish(ctx);   /* idle already on bench frames */
    if (!ngx_g3_snap(t, mode ? d : NULL)) { fprintf(stderr, "GPU3 SKIP reason=snapshot\n"); return; }
    G3S.armed = 1; G3S.t = t; G3S.d = mode ? d : NULL; G3S.has_depth = mode != 0; G3S.mode = mode; G3S.c1 = c1;
    G3S.eligible = ngx_c1_last_ok; G3S.z = ngx_c1_last_z; G3S.s = ngx_c1_last_s; G3S.ord = ngx_scene_ordinal; G3S.first_rec = ngx_record_index;
    G3S.cx1 = ngx_c1_last_x1; G3S.cy1 = ngx_c1_last_y1;
}
static void ngx_g3_post_begin(void){
    if (!G3S.armed) return;
    G3S.armed = 0; G3S.active = 1;
    ngx_g3_npk = ngx_g3_nuw = ngx_g3_nfl = 0; ngx_g3_bad = 0; ngx_g3_bad_why = NULL;
    ngx_g3_vbuf = ngx_g3_fbuf = NULL;
    memset(&ngx_g3_m, 0, sizeof ngx_g3_m); ngx_g3_m.rec = ~0u;
    ngx_g3_rec = 1;
}
/* ---- what ngx_draw knew ---------------------------------------------------- */
static int ngx_g3_screen(const ngu_record *rec, const ngx_vfmt *f, const uint8_t *vp, unsigned i, int through, float *sx, float *sy){
    const unsigned pk = rec->vtype >> 7 & 3, ps = ngx_nsz[pk];
    const uint8_t *a = vp + i * f->stride + f->off_p;
    if (through) { *sx = ngx_comp(a, pk, 1); *sy = ngx_comp(a + ps, pk, 1); return 1; }
    static const float sc[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 };
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    float p3[3], w3[3], e3[3], cl[4];
    for (int k = 0; k < 3; k++) p3[k] = ngx_comp(a + k * ps, pk, 1) * sc[pk];
    for (int k = 0; k < 3; k++) w3[k] = p3[0] * x->world.r[0][k] + p3[1] * x->world.r[1][k] + p3[2] * x->world.r[2][k] + x->world.r[3][k];
    for (int k = 0; k < 3; k++) e3[k] = w3[0] * v->view.r[0][k] + w3[1] * v->view.r[1][k] + w3[2] * v->view.r[2][k] + v->view.r[3][k];
    for (int k = 0; k < 4; k++) cl[k] = e3[0] * v->proj.r[0][k] + e3[1] * v->proj.r[1][k] + e3[2] * v->proj.r[2][k] + v->proj.r[3][k];
    if (cl[3] <= 1e-6f) return 0;
    *sx = v->vp_centre[0] - v->off[0] + v->vp_scale[0] * cl[0] / cl[3];
    *sy = v->vp_centre[1] - v->off[1] + v->vp_scale[1] * cl[1] / cl[3];
    return 1;
}
/* triangle area in PSP pixels clamped to the scissor (overdraw counted, bones ignored), and the bounding box */
static void ngx_g3_area(ngx_g3_meta *m, const ngu_record *rec, const ngx_vfmt *f, const uint8_t *vp, const uint16_t *ix, unsigned n, int prim, int through){
    const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    if (!v || !vp || !ix || f->off_p < 0) return;
    const float cx0 = (float)v->scissor[0], cy0 = (float)v->scissor[1], cx1 = (float)v->scissor[2] + 1, cy1 = (float)v->scissor[3] + 1;
    static float px[3072], py[3072]; static uint8_t ok[3072];
    const unsigned cap = n < 3072u ? n : 3072u;
    m->x0 = m->y0 = 1e9f; m->x1 = m->y1 = -1e9f;
    for (unsigned j = 0; j < cap; j++) {
        float x = 0, y = 0; ok[j] = (uint8_t)ngx_g3_screen(rec, f, vp, ix[j], through, &x, &y);
        x = x < cx0 ? cx0 : x > cx1 ? cx1 : x; y = y < cy0 ? cy0 : y > cy1 ? cy1 : y; px[j] = x; py[j] = y;
        if (ok[j]) { if (x < m->x0) m->x0 = x; if (y < m->y0) m->y0 = y; if (x > m->x1) m->x1 = x; if (y > m->y1) m->y1 = y; }
    }
    float area = 0;
    const int tris = prim == 3 || prim == 6 || prim == 7, strip = prim == 4, fan = prim == 5;
    for (unsigned j = 2; j < cap; j++) {
        unsigned a, b, c;
        if (tris) { if (j % 3 != 2) continue; a = j - 2; b = j - 1; c = j; }
        else if (strip) { a = j - 2; b = j - 1; c = j; }
        else if (fan) { a = 0; b = j - 1; c = j; }
        else break;
        if (!ok[a] || !ok[b] || !ok[c]) continue;
        area += 0.5f * fabsf((px[b] - px[a]) * (py[c] - py[a]) - (px[c] - px[a]) * (py[b] - py[a]));
    }
    if (cap < n && cap) area *= (float)n / (float)cap;
    m->area = area;
}
static void ngx_g3_note_draw(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, const ngx_vfmt *f, const uint8_t *vp,
                             const void *indices, unsigned n, unsigned nverts, int prim, int textured, int through, const SceGxmTexture *tex){
    if (!ngx_g3_rec) return;
    ngx_g3_meta *m = &ngx_g3_m; memset(m, 0, sizeof *m);
    const uint32_t vt = rec->vtype;
    m->rec = ngx_record_index; m->kind = 0; m->vt = vt; m->en = r->enable; m->vkey = ngx_vkey; m->vvkey = ngx_vv_key(rec, through);
    m->n = n; m->nverts = nverts; m->prim = (uint8_t)prim; m->pmask = r->pixel_mask;
    if (textured) { m->tex = tx->addr[0]; m->tw = (uint16_t)(1u << (tx->w[0] & 15)); m->th = (uint16_t)(1u << (tx->h[0] & 15)); m->fmt = (uint8_t)tx->format;
        m->swz = (uint8_t)(sceGxmTextureGetType(tex) == SCE_GXM_TEXTURE_SWIZZLED); m->tgt = (uint8_t)ngx_tex_target; m->hwrep = (uint8_t)ngx_tex_hw_repeat; }
    m->func = (uint8_t)tx->func; m->filt = (uint8_t)((tx->min_filter & 1) | (tx->mag_filter & 1) << 1); m->thr = (uint8_t)through;
    m->bones = (uint8_t)((vt >> 9 & 3) ? (vt >> 14 & 7) + 1 : 0);
    if (r->enable >> NGU_LIGHTING & 1) for (int i = 0; i < 4; i++) m->lights += (uint8_t)(r->enable >> (NGU_LIGHT0 + i) & 1);
    m->bsrc = (uint8_t)r->blend_src; m->bdst = (uint8_t)r->blend_dst; m->bop = (uint8_t)r->blend_op; m->afunc = (uint8_t)r->alpha_func; m->aref = (uint8_t)r->alpha_ref;
    m->zfunc = (uint8_t)r->depth_func; m->zw = (uint8_t)r->depth_write; m->beam = (uint8_t)(NL.beam | NL.active << 1); m->fixsplit = (uint8_t)ngx_fix_split(r);
    m->amin = (int16_t)(textured ? ngx_texture_amin : -1); m->azero = (int16_t)(textured ? ngx_texture_azero : -1);
    if (ngx_g3_kind() == 2) ngx_g3_area(m, rec, f, vp, (const uint16_t *)indices, n, prim, through);
}
static void ngx_g3_note_clear(const ngu_record *rec, uint32_t flags, float z, unsigned stencil){
    if (!ngx_g3_rec) return;
    ngx_g3_meta *m = &ngx_g3_m; memset(m, 0, sizeof *m);
    m->rec = ngx_record_index; m->kind = 1; m->vt = flags; m->clear_z = z; m->clear_s = (uint8_t)stencil;
    const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    if (v) { m->x0 = (float)v->scissor[0]; m->y0 = (float)v->scissor[1]; m->x1 = (float)v->scissor[2] + 1; m->y1 = (float)v->scissor[3] + 1; }
}
/* ---- replays ------------------------------------------------------------- */
static void ngx_g3_remap(SceGxmTexture *x){   /* a texture on the real target's surfaces reads the shadow ones (same contents until the replay ends) */
    const uint8_t *p = sceGxmTextureGetData(x), *c = (const uint8_t *)G3S.t->pixels;
    if (p >= c && p < c + (size_t)G3.pitch * G3.H * 4u) { sceGxmTextureSetData(x, (const uint8_t *)G3.px + (p - c)); return; }
    if (G3S.d) { const uint8_t *z = (const uint8_t *)G3S.d->mem;
        if (p >= z && p < z + (size_t)G3.dw * G3.dh * 4u) sceGxmTextureSetData(x, (const uint8_t *)G3.dmem + (p - z)); }
}
static void ngx_g3_issue(const ngx_g3_draw *k, int variant){
    const ngx_g3_state *s = &k->s;
    const SceGxmFragmentProgram *fp = variant == G3_FLAT && G3.flat ? G3.flat : s->fp;
    if (!s->vp || !fp || !s->vstream) return;
    sceGxmSetViewport(ctx, s->vport[0], s->vport[1], s->vport[2], s->vport[3], s->vport[4], s->vport[5]);
    sceGxmSetTwoSidedEnable(ctx, (SceGxmTwoSidedMode)s->two); sceGxmSetCullMode(ctx, (SceGxmCullMode)s->cull);
    sceGxmSetFrontFragmentProgramEnable(ctx, (SceGxmFragmentProgramMode)s->fpe_front); sceGxmSetBackFragmentProgramEnable(ctx, (SceGxmFragmentProgramMode)s->fpe_back);
    sceGxmSetVertexProgram(ctx, s->vp); sceGxmSetFragmentProgram(ctx, fp);
    void *u;
    if (k->vu0 != ~0u && sceGxmReserveVertexDefaultUniformBuffer(ctx, &u) >= 0)
        for (unsigned j = k->vu0; j < k->uend; j++) { const ngx_g3_uw *w = &ngx_g3_uws[j]; if (!w->frag) sceGxmSetUniformDataF(u, w->p, 0, w->n, ngx_g3_fl + w->f0); }
    if (k->fu0 != ~0u && sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u) >= 0 && variant != G3_FLAT)
        for (unsigned j = k->fu0; j < k->uend; j++) { const ngx_g3_uw *w = &ngx_g3_uws[j]; if (w->frag) sceGxmSetUniformDataF(u, w->p, 0, w->n, ngx_g3_fl + w->f0); }
    for (unsigned i = 0; i < 2; i++) {
        SceGxmTexture x = variant == G3_WHITE ? white_texture : s->tex[i];
        if (variant != G3_WHITE) ngx_g3_remap(&x);
        sceGxmSetFragmentTexture(ctx, i, &x);
    }
    sceGxmSetVertexStream(ctx, 0, s->vstream);
    if (variant == G3_NEVER) {
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_NEVER); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0);
    } else {
        sceGxmSetFrontDepthFunc(ctx, (SceGxmDepthFunc)s->dfunc); sceGxmSetFrontDepthWriteEnable(ctx, (SceGxmDepthWriteMode)s->dwrite);
        sceGxmSetFrontStencilFunc(ctx, (SceGxmStencilFunc)s->sfunc, (SceGxmStencilOp)s->sfail, (SceGxmStencilOp)s->szfail, (SceGxmStencilOp)s->szpass, (unsigned char)s->scmp, (unsigned char)s->swrite);
    }
    sceGxmSetFrontStencilRef(ctx, s->sref);
    if (variant == G3_CLIPALL) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, 0, 0);
    else sceGxmSetRegionClip(ctx, (SceGxmRegionClipMode)s->clip_mode, s->clip[0], s->clip[1], s->clip[2], s->clip[3]);
    sceGxmDraw(ctx, (SceGxmPrimitiveType)k->prim, (SceGxmIndexFormat)k->ifmt, k->idx, k->count);
}
/* One replay scene: packets [first, last) (only `only` when >= 0), finished; its GPU time as ngx_bench_scene takes it.
 * ngx_g3_ord: the packets in that order (world2 W2); ngx_g3_bg_set: these background values (the layout probe). */
static const uint16_t *ngx_g3_ord;
static int ngx_g3_bg_set; static float ngx_g3_bg_z; static unsigned ngx_g3_bg_s;
static int64_t ngx_g3_run(unsigned first, unsigned last, int only, int variant, int ds){
    SceGxmDepthStencilSurface *dsp = ds == G3_DS_NONE ? NULL : &G3.ds[ds];
    if (dsp && (ds == G3_DS_NLS || ds == G3_DS_NLNS)) {
        sceGxmDepthStencilSurfaceSetBackgroundDepth(dsp, ngx_g3_bg_set ? ngx_g3_bg_z : G3S.eligible ? G3S.z : 1.0f);
        sceGxmDepthStencilSurfaceSetBackgroundStencil(dsp, (unsigned char)(ngx_g3_bg_set ? ngx_g3_bg_s : G3S.eligible ? G3S.s : 0u));
    }
    if (sceGxmBeginScene(ctx, 0, G3.rt, NULL, NULL, NULL, &G3.cs, dsp) < 0) return -1;
    if (only >= 0) ngx_g3_issue(&ngx_g3_pk[only], variant);
    else for (unsigned i = first; i < last; i++) ngx_g3_issue(&ngx_g3_pk[ngx_g3_ord ? ngx_g3_ord[i] : i], variant);
    ngx_g3_closing = 1; const int rc = sceGxmEndScene(ctx, NULL, NULL); ngx_g3_closing = 0;
    const uint64_t after = ngx_now();
    sceGxmFinish(ctx);
    return rc < 0 ? -1 : (int64_t)(ngx_now() - after);
}
typedef struct { unsigned px, pxmax, z, s, zout, sout; float zmax; uint64_t us; int done; } ngx_g3_cmp;
/* world2: both sides go through these cached blocks (memcpy bursts from uncached memory) */
static uint8_t ngx_g3_ba[32768] __attribute__((aligned(64))), ngx_g3_bb[32768] __attribute__((aligned(64)));
/* The depth/stencil layout (one element per sample): 0 not probed, 1 32x32 tiles in rows, 2 linear rows,
 * -1 neither matched (whole surfaces compared); the rectangle it was probed with. */
static int ngx_c1_layout; static unsigned ngx_c1_lx1, ngx_c1_ly1, ngx_c1_probes;
static int ngx_g3_inside_l(unsigned i, int layout, unsigned x1, unsigned y1){
    unsigned x, y;
    if (layout == 1) { const unsigned tile = i >> 10, tw = G3.dw >> 5; x = tile % tw << 5; y = tile / tw << 5; }   /* a tile's corner (probe-checked) */
    else { x = i % G3.dw; y = i / G3.dw; }
    return x < x1 && y < y1;
}
/* the shadow surfaces against the real ones; rect: depth/stencil differences outside the clear's rectangle counted apart */
static void ngx_g3_compare(int depth, int rect, ngx_g3_cmp *o){
    const uint64_t at = ngx_now(); memset(o, 0, sizeof *o);
    const unsigned rb = G3.pitch * 4u, R = rb && rb <= sizeof ngx_g3_ba ? (unsigned)(sizeof ngx_g3_ba / rb) : 0u;
    for (unsigned y = 0; R && y < G3.H; y += R) {
        const unsigned rows = G3.H - y < R ? G3.H - y : R;
        memcpy(ngx_g3_ba, (const uint32_t *)G3S.t->pixels + (size_t)y * G3.pitch, (size_t)rows * rb);
        memcpy(ngx_g3_bb, G3.px + (size_t)y * G3.pitch, (size_t)rows * rb);
        for (unsigned r = 0; r < rows; r++) {
            const uint32_t *a = (const uint32_t *)ngx_g3_ba + (size_t)r * G3.pitch, *b = (const uint32_t *)ngx_g3_bb + (size_t)r * G3.pitch;
            if (!memcmp(a, b, G3.W * 4u)) continue;
            for (unsigned i = 0; i < G3.W; i++) if (a[i] != b[i]) {
                o->px++;
                for (int c = 0; c < 32; c += 8) { const int d = (int)(a[i] >> c & 255u) - (int)(b[i] >> c & 255u); const unsigned ad = (unsigned)(d < 0 ? -d : d); if (ad > o->pxmax) o->pxmax = ad; }
            }
        }
    }
    if (!R) o->px = ~0u;   /* never expected (pitch over 8192 pixels): not a pass */
    if (depth && G3S.d) {
        const int lay = rect && ngx_c1_layout > 0 && G3S.cx1 == ngx_c1_lx1 && G3S.cy1 == ngx_c1_ly1 ? ngx_c1_layout : 0;
        const unsigned nz = G3.dw * G3.dh, per = (unsigned)(sizeof ngx_g3_ba / 4u);
        for (unsigned e0 = 0; e0 < nz; e0 += per) {
            const unsigned cnt = nz - e0 < per ? nz - e0 : per;
            memcpy(ngx_g3_ba, (const uint32_t *)G3S.d->mem + e0, cnt * 4u); memcpy(ngx_g3_bb, G3.dmem + e0, cnt * 4u);
            if (!memcmp(ngx_g3_ba, ngx_g3_bb, cnt * 4u)) continue;
            const uint32_t *a = (const uint32_t *)ngx_g3_ba, *b = (const uint32_t *)ngx_g3_bb;
            for (unsigned i = 0; i < cnt; i++) if (a[i] != b[i]) {
                if (lay && !ngx_g3_inside_l(e0 + i, lay, G3S.cx1, G3S.cy1)) { o->zout++; continue; }
                o->z++; float fa, fb; memcpy(&fa, &a[i], 4); memcpy(&fb, &b[i], 4); const float d = fabsf(fa - fb); if (!(d <= o->zmax)) o->zmax = d;
            }
        }
        const unsigned ps = (unsigned)sizeof ngx_g3_ba;
        for (unsigned e0 = 0; e0 < nz; e0 += ps) {
            const unsigned cnt = nz - e0 < ps ? nz - e0 : ps;
            memcpy(ngx_g3_ba, (const uint8_t *)G3S.d->smem + e0, cnt); memcpy(ngx_g3_bb, G3.smem + e0, cnt);
            if (!memcmp(ngx_g3_ba, ngx_g3_bb, cnt)) continue;
            for (unsigned i = 0; i < cnt; i++) if (ngx_g3_ba[i] != ngx_g3_bb[i]) {
                if (lay && !ngx_g3_inside_l(e0 + i, lay, G3S.cx1, G3S.cy1)) o->sout++; else o->s++;
            }
        }
    }
    o->us = ngx_now() - at; o->done = 1;
}
/* world2: which depth/stencil elements the eligible clear's rectangle covers. The clear alone is
 * replayed (no load, store, background values unlike the clear's) into a shadow filled with a
 * third value: an element the clear wrote is neither; the set is checked against two layouts. */
static void ngx_c1_probe(void){
    if (ngx_c1_layout || !G3S.eligible || G3S.mode != 2 || !G3S.d || !ngx_g3_npk || ngx_g3_pk[0].m.kind != 1 || !ngx_g3_budget_ok()) return;
    if (G3S.cx1 >= G3.dw && G3S.cy1 >= G3.dh) return;   /* the whole target: nothing outside */
    if (++ngx_c1_probes > 3) { ngx_c1_layout = -1; return; }
    const unsigned nz = G3.dw * G3.dh;
    const float bz = G3S.z == 0.5f ? 0.25f : 0.5f; const unsigned bs = G3S.s == 0x3Cu ? 0xC3u : 0x3Cu;
    const uint8_t ss = G3S.s == 0xA5u ? 0x5Au : 0xA5u; const uint32_t sz = 0x7F7F7F7Fu;
    uint32_t bzb; memcpy(&bzb, &bz, 4);
    memset(G3.dmem, 0x7F, (size_t)nz * 4u); memset(G3.smem, ss, nz);
    ngx_g3_bg_set = 1; ngx_g3_bg_z = bz; ngx_g3_bg_s = bs;
    const int64_t us = ngx_g3_run(0, 0, 0, G3_SAME, G3_DS_NLS);
    ngx_g3_bg_set = 0;
    if (us < 0) { fprintf(stderr, "GPU3 C1 LAYOUT frame=%llu replay_failed=1\n", (unsigned long long)ngx_stat[7]); return; }
    unsigned zin = 0, zbg = 0, zun = 0, s_in = 0, sbg = 0, sun = 0, mz[2] = { 0, 0 }, ms[2] = { 0, 0 };
    const unsigned per = (unsigned)(sizeof ngx_g3_ba / 4u);
    for (unsigned e0 = 0; e0 < nz; e0 += per) {
        const unsigned cnt = nz - e0 < per ? nz - e0 : per;
        memcpy(ngx_g3_ba, G3.dmem + e0, cnt * 4u);
        const uint32_t *a = (const uint32_t *)ngx_g3_ba;
        for (unsigned i = 0; i < cnt; i++) {
            const int in = a[i] != bzb && a[i] != sz; zin += (unsigned)in; zbg += a[i] == bzb; zun += a[i] == sz;
            for (int h = 0; h < 2; h++) mz[h] += ngx_g3_inside_l(e0 + i, h + 1, G3S.cx1, G3S.cy1) != in;
        }
    }
    for (unsigned e0 = 0; e0 < nz; e0 += (unsigned)sizeof ngx_g3_ba) {
        const unsigned cnt = nz - e0 < (unsigned)sizeof ngx_g3_ba ? nz - e0 : (unsigned)sizeof ngx_g3_ba;
        memcpy(ngx_g3_ba, G3.smem + e0, cnt);
        for (unsigned i = 0; i < cnt; i++) {
            const uint8_t v = ngx_g3_ba[i]; const int in = v != bs && v != ss; s_in += (unsigned)in; sbg += v == bs; sun += v == ss;
            for (int h = 0; h < 2; h++) ms[h] += ngx_g3_inside_l(e0 + i, h + 1, G3S.cx1, G3S.cy1) != in;
        }
    }
    ngx_c1_lx1 = G3S.cx1; ngx_c1_ly1 = G3S.cy1;
    ngx_c1_layout = zin && !mz[0] && !ms[0] ? 1 : zin && !mz[1] && !ms[1] ? 2 : -1;
    fprintf(stderr, "GPU3 C1 LAYOUT frame=%llu layout=%d rect=%ux%u surface=%ux%u z_in=%u z_background=%u z_untouched=%u s_in=%u s_background=%u s_untouched=%u"
            " miss_tile32=%u,%u miss_linear=%u,%u us=%lld\n", (unsigned long long)ngx_stat[7], ngx_c1_layout, G3S.cx1, G3S.cy1, G3.dw, G3.dh,
            zin, zbg, zun, s_in, sbg, sun, mz[0], ms[0], mz[1], ms[1], (long long)us);
}
static int ngx_g3_real_ds(void){ return G3S.mode == 2 ? (G3S.c1 ? G3_DS_NLS : G3_DS_LS) : G3S.mode == 1 ? G3_DS_LNS : G3_DS_NONE; }
static void ngx_g3_c1_update(void){
    const int was = ngx_c1_proven;
    ngx_c1_proven = ngx_c1_v0_pass >= 4 && ngx_c1_pass >= 4 && !ngx_c1_v0_fail && !ngx_c1_fail;   /* two kind-1 bench frames (two full-clear scenes each) */
    if (ngx_c1_proven != was) fprintf(stderr, "GPU3 C1 %s frame=%llu v0_pass=%u v0_fail=%u c1_pass=%u c1_fail=%u cfg=%d\n", ngx_c1_proven ? "PROVEN shown=1" : "WITHDRAWN shown=0",
                                      (unsigned long long)ngx_stat[7], ngx_c1_v0_pass, ngx_c1_v0_fail, ngx_c1_pass, ngx_c1_fail, ngx_c1_cfg);
    ngx_pf_note();   /* quiet */
}
/* world2 W2: the recorded packets in the shown W2 order (ngx_w2_step); returns how many moved */
static unsigned ngx_g3_w2_order(uint16_t *ord, unsigned n){
    static uint16_t pend[NGX_W2_MAXQ]; unsigned np = 0, o = 0, moved = 0; uint32_t rf = 0;
    for (unsigned i = 0; i < n; i++) {
        const ngx_g3_draw *k = &ngx_g3_pk[i]; int fl;
        const int act = ngx_w2_step(k->w2c, k->s.dfunc, np, &rf, &fl);
        if (fl) { for (unsigned j = 0; j < np; j++) ord[o++] = pend[j]; np = 0; }
        if (act == 2) pend[np++] = (uint16_t)i; else ord[o++] = (uint16_t)i;
    }
    for (unsigned j = 0; j < np; j++) ord[o++] = pend[j];
    for (unsigned i = 0; i < n; i++) moved += ord[i] != i;
    return moved;
}
static void ngx_w2_update(void){
    const int was = ngx_w2_proven;
    ngx_w2_proven = ngx_w2_pass >= 4 && !ngx_w2_fail && !ngx_w2_v0_fail;   /* four kind-1 frames with the main scene */
    if (ngx_w2_proven != was) fprintf(stderr, "GPU3 W2 %s frame=%llu w2_pass=%u w2_fail=%u v0_fail=%u cfg=%d\n", ngx_w2_proven ? "PROVEN shown=1" : "WITHDRAWN shown=0",
                                      (unsigned long long)ngx_stat[7], ngx_w2_pass, ngx_w2_fail, ngx_w2_v0_fail, ngx_w2_cfg);
    ngx_pf_note();   /* quiet */
}
static int ngx_w2_shown(void){ ngx_g3_config(); return ngx_w2_cfg == 0 ? 0 : ngx_w2_cfg == 1 ? 1 : ngx_w2_proven; }
static void ngx_w2_scene_begin(const ngx_target *t, unsigned mode){
    ngx_w2_begin(mode == 2 && !ngx_g3_rec && !NL.in_shadow && !ngx_smap_pass && t && t->bpp == 4 && t->w == 512u && t->h == 272u && ngx_w2_shown());
}
static void ngx_g3_ablate(uint64_t real_gpu){
    const unsigned n = ngx_g3_npk; const int rds = ngx_g3_real_ds();
    int64_t t[12]; for (int i = 0; i < 12; i++) t[i] = -2;   /* -2: not run (budget or not applicable) */
    ngx_g3_cmp c0, c1, cw; memset(&c0, 0, sizeof c0); memset(&c1, 0, sizeof c1); memset(&cw, 0, sizeof cw);
    const int alt = G3S.eligible && G3S.mode == 2 ? (G3S.c1 ? G3_DS_LS : G3_DS_NLS) : -1;
    ngx_c1_probe();
    if (ngx_g3_restore()) { t[0] = ngx_g3_run(0, n, -1, G3_SAME, rds); if (t[0] >= 0 && ngx_g3_budget_ok()) ngx_g3_compare(G3S.mode == 2, 0, &c0); }
    static uint16_t ord[NGX_G3_MAXDRAWS]; const unsigned moved = ngx_g3_w2_order(ord, n); int64_t tw = -2;
    if (moved && ngx_g3_budget_ok() && ngx_g3_restore()) {
        ngx_g3_ord = ord; tw = ngx_g3_run(0, n, -1, G3_SAME, rds); ngx_g3_ord = NULL;
        if (tw >= 0 && ngx_g3_budget_ok()) ngx_g3_compare(G3S.mode == 2, 0, &cw);
    }
    if (alt >= 0 && ngx_g3_budget_ok() && ngx_g3_restore()) { t[1] = ngx_g3_run(0, n, -1, G3_SAME, alt); if (t[1] >= 0 && ngx_g3_budget_ok()) ngx_g3_compare(1, 1, &c1); }
    static const int vars[4] = { G3_NEVER, G3_CLIPALL, G3_WHITE, G3_FLAT };
    for (int v = 0; v < 4; v++) if (ngx_g3_budget_ok() && ngx_g3_restore()) t[2 + v] = ngx_g3_run(0, n, -1, vars[v], rds);
    static const int eds[4] = { G3_DS_LS, G3_DS_NLS, G3_DS_LNS, G3_DS_NONE };
    for (int e = 0; e < 4; e++) if (ngx_g3_budget_ok()) t[6 + e] = ngx_g3_run(0, 0, -1, G3_SAME, eds[e]);
    if (G3S.eligible && G3S.mode == 2) {   /* C1's proof: both depth configurations exact against what was shown */
        const int same_ok = c0.done && !c0.px && !c0.z && !c0.s, alt_ok = c1.done && !c1.px && !c1.z && !c1.s;
        if (c0.done) { if (same_ok) ngx_c1_v0_pass++; else ngx_c1_v0_fail++; }
        if (c1.done) { if (alt_ok) ngx_c1_pass++; else ngx_c1_fail++; }
        ngx_g3_c1_update();
    }
    if (moved && c0.done && cw.done) {   /* W2's proof: the reordered scene exact against what was shown, the harness itself exact */
        const int same_ok = !c0.px && !c0.z && !c0.s;
        if (!same_ok) ngx_w2_v0_fail++;
        else if (!cw.px && !cw.z && !cw.s) ngx_w2_pass++; else ngx_w2_fail++;
        ngx_w2_update();
    }
    fprintf(stderr, "GPU3 REPLAY frame=%llu ord=%u target=%08X first_rec=%u packets=%u mode=%u c1=%d eligible=%d real_us=%llu same_us=%lld alt_us=%lld alt_ds=%s"
            " never_us=%lld clipall_us=%lld white_us=%lld flat_us=%lld empty_load_store_us=%lld empty_store_us=%lld empty_load_us=%lld empty_nodepth_us=%lld"
            " same_diff_px=%u same_max=%u same_diff_z=%u same_zmax=%g same_diff_s=%u alt_diff_px=%u alt_max=%u alt_diff_z=%u alt_zmax=%g alt_diff_s=%u cmp_us=%llu,%llu compared=%d,%d alt_out_z=%u alt_out_s=%u layout=%d w2_moved=%u w2_us=%lld w2_diff_px=%u w2_max=%u w2_diff_z=%u w2_zmax=%g w2_diff_s=%u w2_cmp_us=%llu bench_ms=%.1f\n",
            (unsigned long long)ngx_stat[7], G3S.ord, (unsigned)G3S.t->fbp, G3S.first_rec, n, G3S.mode, G3S.c1, G3S.eligible, (unsigned long long)real_gpu,
            (long long)t[0], (long long)t[1], alt >= 0 ? ngx_g3_dsname[alt] : "-", (long long)t[2], (long long)t[3], (long long)t[4], (long long)t[5],
            (long long)t[6], (long long)t[7], (long long)t[8], (long long)t[9],
            c0.px, c0.pxmax, c0.z, (double)c0.zmax, c0.s, c1.px, c1.pxmax, c1.z, (double)c1.zmax, c1.s, (unsigned long long)c0.us, (unsigned long long)c1.us, c0.done, c1.done,
            c1.zout, c1.sout, ngx_c1_layout, moved, (long long)tw, cw.px, cw.pxmax, cw.z, (double)cw.zmax, cw.s, (unsigned long long)cw.us,
            (double)(ngx_now() - ngx_bench_t0) / 1000.0);
}
static unsigned ngx_g3_ins(const SceGxmProgram *g){ uint32_t ins = 0; if (g) memcpy(&ins, (const uint8_t *)g + 0x3C, 4); return ins; }
static void ngx_g3_solo(uint64_t real_gpu){
    const unsigned n = ngx_g3_npk;
    const int ds = G3S.mode == 0 ? G3_DS_NONE : G3S.eligible ? G3_DS_NLNS : G3_DS_LNS;   /* every draw over the scene's starting depth, nothing stored */
    if (!ngx_g3_restore()) return;
    const int64_t e0 = ngx_g3_run(0, 0, -1, G3_SAME, ds), e1 = ngx_g3_run(0, 0, -1, G3_SAME, ds);
    fprintf(stderr, "GPU3 SOLO_BASE frame=%llu ord=%u target=%08X first_rec=%u packets=%u mode=%u eligible=%d ds=%s real_us=%llu empty_us=%lld,%lld\n",
            (unsigned long long)ngx_stat[7], G3S.ord, (unsigned)G3S.t->fbp, G3S.first_rec, n, G3S.mode, G3S.eligible, ngx_g3_dsname[ds], (unsigned long long)real_gpu, (long long)e0, (long long)e1);
    unsigned i = 0;
    for (; i < n && ngx_g3_budget_ok(); i++) {
        const ngx_g3_draw *k = &ngx_g3_pk[i]; const ngx_g3_meta *m = &k->m;
        const int64_t full = ngx_g3_run(0, 0, (int)i, G3_SAME, ds), ras = ngx_g3_run(0, 0, (int)i, G3_NEVER, ds);
        const SceGxmProgram *fg = k->s.fp ? sceGxmFragmentProgramGetProgram(k->s.fp) : NULL, *vg = k->s.vp ? sceGxmVertexProgramGetProgram(k->s.vp) : NULL;
        fprintf(stderr, "GPU3 SOLO frame=%llu ord=%u i=%u rec=%u kind=%u full_us=%lld ras_us=%lld prim=%u n=%u nv=%u vt=%06X en=%04X vkey=%X pass=%08X fins=%u vvkey=%08X vins=%u"
                " blend=%u/%u/%u atest=%u/%u z=%u/%u/%u st=%u pmask=%08X tex=%08X %ux%u fmt=%u func=%u swz=%u filt=%u tgt=%u hwrep=%u thr=%u bones=%u lights=%u beam=%u split=%u"
                " area=%.0f bbox=%.0f,%.0f,%.0f,%.0f clear=%.6f/%u aref=%u amin=%d azero_pm=%d w2c=%u\n",
                (unsigned long long)ngx_stat[7], G3S.ord, i, m->rec, m->kind, (long long)full, (long long)ras, k->prim, k->count, m->nverts, (unsigned)m->vt, (unsigned)m->en & 0xFFFFu,
                m->vkey, k->s.fp ? (unsigned)sceGxmFragmentProgramGetPassType(k->s.fp) : 0xFFFFFFFFu, ngx_g3_ins(fg), (unsigned)m->vvkey, ngx_g3_ins(vg),
                (unsigned)(m->en >> NGU_BLEND & 1), m->bsrc, m->bdst, (unsigned)(m->en & 1u), m->afunc, (unsigned)(m->en >> NGU_DEPTH_TEST & 1), m->zw, m->zfunc,
                (unsigned)(m->en >> NGU_STENCIL_TEST & 1), (unsigned)m->pmask, (unsigned)m->tex, m->tw, m->th, m->fmt, m->func, m->swz, m->filt, m->tgt, m->hwrep, m->thr, m->bones, m->lights,
                m->beam, m->fixsplit, (double)m->area, (double)m->x0, (double)m->y0, (double)m->x1, (double)m->y1, (double)m->clear_z, m->clear_s,
                m->aref, (int)m->amin, (int)m->azero, k->w2c);
    }
    if (i < n) fprintf(stderr, "GPU3 SOLO truncated frame=%llu ord=%u at=%u of=%u (budget)\n", (unsigned long long)ngx_stat[7], G3S.ord, i, n);
}
static void ngx_g3_scene_end(uint64_t real_gpu){
    if (!G3S.active) return;
    G3S.active = 0; ngx_g3_rec = 0;
    if (ngx_g3_bad) { fprintf(stderr, "GPU3 SKIP frame=%llu ord=%u reason=%s packets=%u\n", (unsigned long long)ngx_stat[7], G3S.ord, ngx_g3_bad_why ? ngx_g3_bad_why : "?", ngx_g3_npk); return; }
    if (!ngx_g3_npk) return;
    if (ngx_g3_kind() == 1) ngx_g3_ablate(real_gpu); else ngx_g3_solo(real_gpu);
}
static void ngx_g3_frame_report(void){
    fprintf(stderr, "GPU3 STATE frame=%llu kind=%u harness=%d c1_cfg=%d c1_shown=%d c1_eligible=%llu c1_scenes=%llu v0_pass=%u v0_fail=%u c1_pass=%u c1_fail=%u layout=%d"
            " w2_cfg=%d w2_shown=%d w2_pass=%u w2_fail=%u w2_v0_fail=%u w2_scenes=%llu w2_deferred=%llu w2_flushes=%llu w2_early=%llu w2_errors=%llu\n",
            (unsigned long long)ngx_stat[7], ngx_g3_kind(), G3.state, ngx_c1_cfg, ngx_c1_cfg == 0 ? 0 : ngx_c1_cfg == 1 ? 1 : ngx_c1_proven,
            (unsigned long long)ngx_c1_eligible, (unsigned long long)ngx_c1_scenes, ngx_c1_v0_pass, ngx_c1_v0_fail, ngx_c1_pass, ngx_c1_fail, ngx_c1_layout,
            ngx_w2_cfg, ngx_w2_shown(), ngx_w2_pass, ngx_w2_fail, ngx_w2_v0_fail, (unsigned long long)ngx_w2_scenes, (unsigned long long)ngx_w2_deferred,
            (unsigned long long)ngx_w2_flushes, (unsigned long long)ngx_w2_early, (unsigned long long)ngx_w2_errors);
}
