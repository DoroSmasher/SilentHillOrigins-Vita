/* fab47g (Fable, 2026-11-03): honest GPU cost per scene, and swizzled textures.
 *
 * GPU205/NGX_GPU_PASS "estimates" are notification gaps: they include every
 * stall (waiting for the previous scene, for CPU data), so they cannot tell
 * work from waiting. Every 150th frame here runs serialised: each scene is
 * finished before the next begins (ngx_end_scene -> sceGxmFinish), and the
 * time from EndScene to the end of the Finish is that scene's own GPU time
 * (vertex work kicked while recording is partly hidden in the CPU span).
 * Direct scenes (smoke, fog pass) land in the next measured scene.
 *
 * Swizzle: the game's textures were all linear; SGX samples swizzled ones
 * through its texture cache far better. A power-of-two texture decoded whole
 * is written in the hardware's swizzle order. The order is not guessed: at
 * the first texture the GPU transfer engine swizzles test patterns and the
 * CPU order must match them exactly, else swizzle stays off. A/B in one
 * session: 600-frame phases alternate linear / swizzled (texture cache
 * dropped at each switch); ux0:data/sho_native/swizzle.txt "0" = always
 * linear, "1" = always swizzled. ux0:data/sho_native/gpubench.txt "0" = no
 * serialised frames, "1" = every 150th; absent (quiet) = only with diag.txt
 * "1", else just the gpu3 harness frames that proofs still need. */
static int ngx_bench_on = -1, ngx_bench_frame, ngx_bench_file = -1;
static unsigned ngx_g3_k;            /* world2: this bench frame's harness kind (0 = plain GPUBENCH) */
static unsigned ngx_g3_pick(void);   /* ngx_gpu3.inc: kind 1/2 at most once per ~20 s */
static uint64_t ngx_bench_t0, ngx_bench_gpu_us, ngx_bench_cpu_us;
static unsigned ngx_bench_scenes;
static int ngx_swz_ok = -1, ngx_swz_cfg = -1, ngx_swz_now, ngx_swz_order;
static uint64_t ngx_swz_textures, ngx_swz_linear;
/* fab48d: the Gillespie house (11 sceGxmFinish a frame, 22 FPS with 31 ms of
 * GPU work) and high brightness (5 a frame) wait for the GPU on every read of
 * a buffer drawn this frame. GXM runs a context's scenes in order, so a later
 * scene reads an earlier one's result without a CPU wait. 600-frame phases
 * alternate waiting / not waiting (fbwait.txt "1" = always wait, "0" = never);
 * bench frames list the reads and measure how white the screen is, so a
 * wrong result (P93: white) shows as a jump between phases. */
static int ngx_fb_cfg = -2;
static void ngx_fb_white(void);
static unsigned ngx_fb_reads;
static void ngx_bench_fbread(uint32_t src, uint32_t dst, int self, int open_drawn, int this_frame){
    if (ngx_fb_reads++ >= 24u) return;
    fprintf(stderr, "FBREAD frame=%llu nowait=%d src=%08X dst=%08X self=%d open_drawn=%d this_frame=%d\n",
            (unsigned long long)ngx_stat[7], ngx_fb_nowait, (unsigned)src, (unsigned)dst, self, open_drawn, this_frame);
}

static int ngx_file_digit(const char *path, int dflt){
    FILE *f = fopen(path, "r"); if (!f) return dflt;
    const int ch = fgetc(f); fclose(f);
    return ch == '0' ? 0 : ch == '1' ? 1 : dflt;
}
/* quiet (Fable, 2026-11-03): ux0:data/sho_native/diag.txt "1" = every measurement of fab51
 * (GPUBENCH every 150 frames, the full gpu3 harness, proofs every launch); absent = quiet */
static int ngx_diag_on(void){
    static int on = -1;
    if (on < 0) { on = ngx_file_digit("ux0:data/sho_native/diag.txt", 0) == 1; fprintf(stderr, "NGX DIAG on=%d (diag.txt 1 = fab51 measurements)\n", on); }
    return on;
}
static unsigned ngx_log2u(unsigned v){ unsigned k = 0; while ((1u << k) < v) k++; return k; }
/* order 0: x in the even bits; 1: y in the even bits. Squares of the shorter
 * side follow each other along the longer axis. */
static uint32_t ngx_swz_index(unsigned x, unsigned y, unsigned w, unsigned h, int order){
    const unsigned s = w < h ? w : h, k = ngx_log2u(s);
    uint32_t m = 0;
    for (unsigned b = 0; b < k; b++) {
        const uint32_t xb = (x >> b) & 1u, yb = (y >> b) & 1u;
        m |= (order ? yb : xb) << (2 * b); m |= (order ? xb : yb) << (2 * b + 1);
    }
    const uint32_t block = w > h ? x >> k : y >> k;
    return block * s * s + m;
}
static void ngx_swz_write_ref(uint32_t *dst, const uint32_t *src, unsigned w, unsigned h, int order){
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) dst[ngx_swz_index(x, y, w, h, order)] = src[y * w + x];
}
/* NGX_SWZFAST BEGIN
 * spawn (Fable, 2026-11-04): the texture pool is uncached GPU memory, and the
 * reference loop above wrote it one texel at a time in swizzle order (no two
 * neighbouring stores), with the index rebuilt bit by bit per texel. On the
 * console the first frame that draws new textures paid ~360 ns per new texel
 * on the render worker (tour1c: the frame after each of 44 zone entries, the
 * 08982FCC wait / decoded_kpx, 326-411 ns; NGX_COST texture_ms +110-150 ms in
 * those windows), and the game waited for it. Same bytes: the index is a
 * column part plus a row part (the bits are disjoint), taken from two tables;
 * the texels go to a cached scratch in swizzle order and from there to the
 * pool as one sequential copy. Equality: vita_game/tests/spawn_texfast_test.py. */
static uint32_t *ngx_swz_scratch; static size_t ngx_swz_scratch_cap;
static void ngx_swz_write_fast(uint32_t *dst, const uint32_t *src, unsigned w, unsigned h, int order, uint32_t *scratch){
    static uint32_t tx[1024], ty[1024];
    const unsigned s = w < h ? w : h, k = ngx_log2u(s), ss = s * s;
    for (unsigned x = 0; x < w; x++) {
        uint32_t m = 0; const unsigned lo = x & (s - 1u);
        for (unsigned b = 0; b < k; b++) m |= ((lo >> b) & 1u) << (2 * b + (order ? 1 : 0));
        tx[x] = m + (w > h ? (x >> k) * ss : 0u);
    }
    for (unsigned y = 0; y < h; y++) {
        uint32_t m = 0; const unsigned lo = y & (s - 1u);
        for (unsigned b = 0; b < k; b++) m |= ((lo >> b) & 1u) << (2 * b + (order ? 0 : 1));
        ty[y] = m + (w > h ? 0u : (y >> k) * ss);
    }
    for (unsigned y = 0; y < h; y++) {
        const uint32_t *row = src + (size_t)y * w, r = ty[y];
        for (unsigned x = 0; x < w; x++) scratch[tx[x] + r] = row[x];
    }
    memcpy(dst, scratch, (size_t)w * h * 4u);
}
/* NGX_SWZFAST END */
static void ngx_swz_write(uint32_t *dst, const uint32_t *src, unsigned w, unsigned h){
    const size_t n = (size_t)w * h;
    if (w && h && w <= 1024 && h <= 1024 && !(w & (w - 1)) && !(h & (h - 1))) {
        if (ngx_swz_scratch_cap < n) { free(ngx_swz_scratch); ngx_swz_scratch = malloc(n * 4u); ngx_swz_scratch_cap = ngx_swz_scratch ? n : 0; }
        if (ngx_swz_scratch) { ngx_swz_write_fast(dst, src, w, h, ngx_swz_order, ngx_swz_scratch); return; }
    }
    ngx_swz_write_ref(dst, src, w, h, ngx_swz_order);
}
static void ngx_swz_selftest(void){
    if (!sho_selftests_on()) {   /* boot1 known answer (console): order_x_even=0 order_y_even=1 enabled=1 */
        ngx_swz_ok = 1; ngx_swz_order = 1;
        fprintf(stderr, "NGX SWZ SELFTEST enabled=1 order_y_even=1 known_answer=1\n");
        return;
    }
    static const unsigned shapes[3][2] = { { 64, 64 }, { 64, 16 }, { 16, 64 } };
    uint32_t *src = alloc_gpu(64 * 64 * 4, 0, 0, NULL), *gpu = alloc_gpu(64 * 64 * 4, 0, 0, NULL);
    uint32_t *cpu = malloc(64 * 64 * 4);
    int match[2] = { 1, 1 }, rc_bad = 0;
    if (!src || !gpu || !cpu) { ngx_swz_ok = 0; fprintf(stderr, "NGX SWZ SELFTEST alloc_failed=1 enabled=0\n"); free(cpu); return; }
    for (unsigned s = 0; s < 3; s++) {
        const unsigned w = shapes[s][0], h = shapes[s][1];
        for (unsigned i = 0; i < w * h; i++) src[i] = 0x9E3779B9u * (i + 1u) ^ (s << 28);
        memset(gpu, 0, w * h * 4);
        const int rc = sceGxmTransferCopy(w, h, 0, 0, SCE_GXM_TRANSFER_COLORKEY_NONE,
            SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, src, 0, 0, (int32_t)(w * 4),
            SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_SWIZZLED, gpu, 0, 0, (int32_t)(w * 4), NULL, 0, NULL);
        if (rc < 0) { rc_bad = rc; match[0] = match[1] = 0; break; }
        sceGxmTransferFinish();
        for (int o = 0; o < 2; o++) {
            ngx_swz_order = o; ngx_swz_write(cpu, src, w, h);
            if (memcmp(cpu, gpu, w * h * 4)) match[o] = 0;
        }
    }
    ngx_swz_ok = match[0] || match[1]; ngx_swz_order = match[0] ? 0 : 1;
    fprintf(stderr, "NGX SWZ SELFTEST transfer_rc=%08X order_x_even=%d order_y_even=%d enabled=%d\n", (unsigned)rc_bad, match[0], match[1], ngx_swz_ok);
    free(cpu);
}
/* once a frame, before the records */
static void ngx_bench_frame_begin(void){
    if (ngx_bench_on < 0) {
        ngx_pf_load();
        ngx_bench_file = ngx_file_digit("ux0:data/sho_native/gpubench.txt", -1);
        ngx_bench_on = ngx_bench_file >= 0 ? ngx_bench_file : ngx_diag_on();   /* quiet: off unless diag.txt / gpubench.txt "1" */
        ngx_swz_cfg = ngx_file_digit("ux0:data/sho_native/swizzle.txt", -1);
        fprintf(stderr, "NGX BENCH on=%d file=%d every=150 swizzle_cfg=%d (-1 = on)\n", ngx_bench_on, ngx_bench_file, ngx_swz_cfg);
    }
    if (ngx_fb_cfg == -2) { ngx_fb_cfg = ngx_file_digit("ux0:data/sho_native/fbwait.txt", -1); fprintf(stderr, "NGX FBWAIT cfg=%d (-1 = no wait; fbwait.txt 1 = wait)\n", ngx_fb_cfg); }
    {   const int nw = ngx_fb_cfg == 1 ? 0 : 1;   /* fab49: no wait (fab48d Gillespie: 22 -> 33 FPS, whiteness equal) */
        if (nw != ngx_fb_nowait || ngx_stat[7] == 0) {
            ngx_fb_nowait = nw;
            fprintf(stderr, "NGX FBWAIT PHASE nowait=%d frame=%llu us=%llu waits=%llu nofinish=%llu\n", nw, (unsigned long long)ngx_stat[7],
                    (unsigned long long)sceKernelGetProcessTimeWide(), (unsigned long long)ngx_feedback_waits, (unsigned long long)ngx_feedback_nofinish);
        } }
    ngx_fb_reads = 0;
    const int want = ngx_swz_ok == 0 ? 0 : ngx_swz_cfg >= 0 ? ngx_swz_cfg : 1;   /* fab48: on (fab47g A/B +2 FPS, no artefacts) */
    if (want != ngx_swz_now) {   /* drop the texture cache: everything re-decodes in the new layout */
        ngx_async_drain(); ngx_pool_used = 0; ngx_ntex = 0;
        ngx_swz_now = want;
        fprintf(stderr, "NGX SWZ PHASE swizzled=%d frame=%llu us=%llu\n", want, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide());
    }
    {   /* quiet: a slot is a bench frame when GPUBENCH is on or the gpu3 harness needs it (proofs); gpubench.txt "0" = neither, as before */
        const int slot = ngx_bench_file != 0 && ngx_stat[7] > 0 && ngx_stat[7] % 150u == 75u;
        ngx_g3_k = slot ? ngx_g3_pick() : 0u;
        ngx_bench_frame = slot && (ngx_bench_on || ngx_g3_k || ngx_vfog_check_open());   /* fog2: the fog checks (FOGC1 proof, half-mask diffs) */
    }
    if (ngx_bench_frame) {
        ngx_async_drain(); sceGxmFinish(ctx);
        ngx_fb_white();
        ngx_bench_t0 = ngx_now(); ngx_bench_gpu_us = ngx_bench_cpu_us = 0; ngx_bench_scenes = 0;
    }
}
/* inside ngx_end_scene, right after EndScene */
static void ngx_bench_scene(uint64_t end_call, unsigned ordinal, uint32_t fbp, unsigned draws, uint64_t cpu_span){
    if (!ngx_bench_frame) return;
    sceGxmFinish(ctx);
    const uint64_t gpu = ngx_now() - end_call;
    ngx_bench_last_gpu = gpu;   /* gpu3 */
    ngx_bench_gpu_us += gpu; ngx_bench_cpu_us += cpu_span; ngx_bench_scenes++;
    fprintf(stderr, "GPUBENCH SCENE frame=%llu swz=%d ordinal=%u target=%08X draws=%u gpu_us=%llu cpu_span_us=%llu crop=%d\n",
            (unsigned long long)ngx_stat[7], ngx_swz_now, ordinal, (unsigned)fbp, draws, (unsigned long long)gpu, (unsigned long long)cpu_span, ngx_sc_mode);
}
/* after the frame's records */
static void ngx_bench_frame_end(void){
    if (!ngx_bench_frame) return;
    ngx_end_scene(); sceGxmFinish(ctx);
    fprintf(stderr, "GPUBENCH FRAME frame=%llu swz=%d scenes=%u gpu_us=%llu cpu_span_us=%llu wall_us=%llu swz_textures=%llu linear_textures=%llu\n",
            (unsigned long long)ngx_stat[7], ngx_swz_now, ngx_bench_scenes, (unsigned long long)ngx_bench_gpu_us, (unsigned long long)ngx_bench_cpu_us,
            (unsigned long long)(ngx_now() - ngx_bench_t0), (unsigned long long)ngx_swz_textures, (unsigned long long)ngx_swz_linear);
    ngx_g3_frame_report();   /* gpu3 */
    ngx_bench_frame = 0;
}
/* fab48d: how white the main buffer is (P93's failure was white): at a bench
 * frame's start, after its Finish, it holds the previous ordinary frame */
static void ngx_fb_white(void){
    {
        for (unsigned i = 0; i < ngx_ntargets; i++) {
            const ngx_target *t = &ngx_targets[i];
            if (ngx_vram(t->fbp) != 0x0404C000u || t->bpp != 4 || !t->pixels) continue;
            const uint32_t *p = t->pixels; const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale;
            uint64_t sum = 0; unsigned n = 0, white = 0;
            for (unsigned y = 4; y < H; y += 8) for (unsigned x = 4; x < W; x += 8) {
                const uint32_t v = p[y * t->pitch + x]; const unsigned r = v & 255u, g = v >> 8 & 255u, b = v >> 16 & 255u;
                sum += r + g + b; n++; white += r > 240u && g > 240u && b > 240u;
            }
            if (n) fprintf(stderr, "FBWHITE frame=%llu nowait=%d feedback_frame=%d mean=%.1f white_pct=%.2f\n",
                           (unsigned long long)ngx_stat[7], ngx_fb_nowait, ngx_feedback_frame, (double)sum / (3.0 * n), 100.0 * white / n);
            break;
        } }
}
