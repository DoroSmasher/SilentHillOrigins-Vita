/* scenes (Fable, 2026-11-03), part 2: the crop's off-screen proof, and the
 * record order (see ngx_scenes.inc for the crop itself).
 *
 * Defer (SD): the exposure point (#6, 1 POINT into 04000000) sits between
 * the fog composite (#5) and the grain (#7), both on 0404C000: the main
 * buffer is stored, the point's buffer opened, and the main buffer loaded
 * again (an empty 0404C000 scene alone costs ~0.69 ms). A short run A of
 * draws into another buffer, between two runs on the same buffer T1, is now
 * executed after the second run B when nothing can tell: A's draws are
 * through-mode, use no depth or stencil, read no draw buffer (textures from
 * game memory), and B's records are draws/clears on T1 alone that read no
 * texel of A's buffer, with no LIGHT record (the light pass markers) among
 * them. Then B continues T1's open scene and A runs after it. The CPU reads
 * the exposure pixels after the frame's fence, as before. Not in feedback,
 * snapshot or harness frames. ux0:data/sho_native/scene_defer.txt "0" off. */
#define NGX_SD_MAX 8192u
static uint32_t ngx_sd_perm[NGX_SD_MAX]; static int ngx_sd_active;
static uint64_t ngx_sd_runs, ngx_sd_records, ngx_sd_frames;
static int ngx_sd_vram_tex(const ngu_record *q){
    const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX];
    if (!r || !(r->enable >> NGU_TEXTURE_2D & 1) || !tx || !tx->addr[0]) return 0;
    const uint32_t a = tx->addr[0] & 0x0FFFFFFFu;
    return a < 0x00200000u || (a & 0x0F000000u) == 0x04000000u;
}
static int ngx_sd_same(const ngu_raster *a, const ngu_raster *b){
    return a && b && ngx_vram(a->fbp) == ngx_vram(b->fbp) && (a->fbw ? a->fbw : 512u) == (b->fbw ? b->fbw : 512u) && (a->psm == 3) == (b->psm == 3);
}
static void ngx_sd_plan(const ngu_record *rec, uint32_t n, int diag){
    ngx_sd_active = 0;
    ngx_sc_config();
    if (ngx_sd_cfg == 0 || diag || ngx_feedback_frame || !rec || n < 3u || n > NGX_SD_MAX || (ngx_bench_frame && ngx_g3_kind() != 0)) return;
    int any = 0;
    for (uint32_t i = 1; i + 1 < n; i++) {
        const ngu_record *p = &rec[i - 1], *q = &rec[i];
        if (q->kind != NGU_REC_DRAW || (p->kind != NGU_REC_DRAW && p->kind != NGU_REC_CLEAR)) continue;
        const ngu_raster *r1 = p->blk[NGU_BLK_RASTER], *r2 = q->blk[NGU_BLK_RASTER];
        if (!r1 || !r2 || ngx_sd_same(r1, r2)) continue;
        if (ngx_vram(r1->fbp) == 0x04170000u || ngx_vram(r2->fbp) == 0x04170000u) continue;
        uint32_t j = i;   /* A = [i, j) */
        for (; j < n && j - i < 8u; j++) {
            const ngu_record *a = &rec[j];
            if (a->kind != NGU_REC_DRAW || !ngx_sd_same(a->blk[NGU_BLK_RASTER], r2)) break;
            if (!(a->vtype >> 23 & 1) || ngx_ds_need(a) || ngx_sd_vram_tex(a)) { j = i; break; }
        }
        if (j == i || j >= n) continue;
        const uint32_t lo = ngx_vram(r2->fbp), hi = lo + (r2->fbw ? r2->fbw : 512u) * 272u * (r2->psm == 3 ? 4u : 2u);
        uint32_t k = j;   /* B = [j, k) */
        for (; k < n && k - j < 256u; k++) {
            const ngu_record *b = &rec[k];
            if ((b->kind != NGU_REC_DRAW && b->kind != NGU_REC_CLEAR) || !ngx_sd_same(b->blk[NGU_BLK_RASTER], r1)) break;
            if (b->kind == NGU_REC_DRAW && ngx_sd_vram_tex(b)) {
                const uint32_t ta = ngx_vram(((const ngu_texture *)b->blk[NGU_BLK_TEX])->addr[0]);
                if (ta >= lo && ta < hi) { k = j; break; }
            }
        }
        if (k == j) continue;
        if (!any) { for (uint32_t x = 0; x < n; x++) ngx_sd_perm[x] = x; any = 1; }
        uint32_t o = i;
        for (uint32_t x = j; x < k; x++) ngx_sd_perm[o++] = x;
        for (uint32_t x = i; x < j; x++) ngx_sd_perm[o++] = x;
        ngx_sd_runs++; ngx_sd_records += j - i;
        i = k;   /* the next pattern after B */
    }
    ngx_sd_active = any; ngx_sd_frames += any;
}

/* ---- the crop's proof -------------------------------------------------------
 * Begun at the dispatch of record i (after the record loop's own checks): the
 * run [i, j) of draws/clears on one buffer is executed whole here, its result
 * kept, the surfaces put back, and the record loop executes the same run again
 * with the crop forced on; at its end (ngx_sc_proof_end) the two are compared. */
static struct {
    int active; uint32_t end_ii, first, last; ngx_target *t; ngx_depth *d; int mode_want;
    ngx_sc_rect ring; uint8_t *s0, *ref; size_t cbytes, dbytes, sbytes; uint64_t t0;
} ngx_sc_pf;
static uint64_t ngx_sc_proof_last;
static void ngx_sc_copy_rect(uint8_t *buf, const ngx_target *t, const ngx_sc_rect *r, int out){
    const size_t row = (size_t)(r->x1 - r->x0) * 4u;
    for (unsigned y = r->y0; y < r->y1; y++) {
        uint8_t *g = (uint8_t *)t->pixels + ((size_t)y * t->pitch + r->x0) * 4u, *c = buf + (size_t)(y - r->y0) * row;
        if (out) memcpy(c, g, row); else memcpy(g, c, row);
    }
}
static void ngx_sc_snap(uint8_t *buf, int out){
    ngx_sc_copy_rect(buf, ngx_sc_pf.t, &ngx_sc_pf.ring, out);
    if (ngx_sc_pf.d) {
        uint8_t *z = buf + ngx_sc_pf.cbytes;
        if (out) memcpy(z, ngx_sc_pf.d->mem, ngx_sc_pf.dbytes); else memcpy(ngx_sc_pf.d->mem, z, ngx_sc_pf.dbytes);
        if (ngx_sc_pf.sbytes) { if (out) memcpy(z + ngx_sc_pf.dbytes, ngx_sc_pf.d->smem, ngx_sc_pf.sbytes); else memcpy(ngx_sc_pf.d->smem, z + ngx_sc_pf.dbytes, ngx_sc_pf.sbytes); }
    }
}
static void ngx_sc_proof_begin(const ngu_record *rec, uint32_t ii, uint32_t i, uint32_t n){
    if (ngx_sc_pf.active || ngx_sc_cfg != -1 || ngx_bench_frame || ngx_feedback_frame || NL.in_shadow || ngx_sc_fail[1] || ngx_sc_fail[2]) return;
    if (ngx_sc_pass[1] >= NGX_SC_PROOFS && ngx_sc_pass[2] >= NGX_SC_PROOFS) return;
    const uint64_t now = ngx_now();
    if (ngx_sc_proof_last && now - ngx_sc_proof_last < 3000000ull) return;
    const ngu_record *q = &rec[i];
    if (q->kind != NGU_REC_DRAW && q->kind != NGU_REC_CLEAR) return;
    const ngu_raster *r = q->blk[NGU_BLK_RASTER];
    if (!r) return;
    ngx_target *t = ngx_find_layout(r->fbp, r->fbw ? r->fbw : 512u, r->psm == 3 ? 4u : 2u);
    if (!t || !t->rt || !t->pixels || t == ngx_cur || t->fbp == 0x04170000u) return;
    uint32_t j = i; unsigned need = 0;
    for (; j < n && j - i < 16u; j++) {
        if (j != i && ngx_sd_active && (ii + (j - i) >= n || ngx_sd_perm[ii + (j - i)] != j)) break;   /* the loop's order */
        const ngu_record *p = &rec[j];
        if ((p->kind != NGU_REC_DRAW && p->kind != NGU_REC_CLEAR) || !ngx_sc_same_layout(p->blk[NGU_BLK_RASTER], t)) break;
        if (p->kind == NGU_REC_DRAW) {
            const ngu_raster *pr = p->blk[NGU_BLK_RASTER]; const ngu_texture *tx = p->blk[NGU_BLK_TEX]; unsigned ox, oy;
            if (ngx_smoke_match(p)) return;
            if ((pr->enable >> NGU_TEXTURE_2D & 1) && tx && tx->addr[0] && ngx_containing(tx->addr[0], &ox, &oy) == t) return;   /* reads itself */
        }
        const unsigned k = ngx_ds_need(p); if (k > need) need = k;
    }
    if (j == i) return;
    /* the crop the first record would open (as ngx_draw/ngx_clear and ngx_begin_ex work it out) */
    ngx_sc_rect nb, u; uint64_t full, mine;
    ngx_record_index = i;
    if (!ngx_sc_bound(q, t, q->kind == NGU_REC_DRAW ? ngx_sc_rec_verts(q) : NULL, &nb)) return;
    const unsigned mode = !t->depth ? 0u : need >= 2 ? 2u : need;
    const int m = ngx_sc_rect_for(t, &nb, mode, &u, &full, &mine);
    if (!m || ngx_sc_pass[m] >= NGX_SC_PROOFS) return;
    ngx_depth *d = mode && t->depth ? ngx_depth_for(r->zbp, (r->zbp & 0x001FFFFFu) == 0) : NULL;
    const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale;
    ngx_sc_rect ring = { u.x0 >= 32u ? u.x0 - 32u : 0u, u.y0 >= 32u ? u.y0 - 32u : 0u, u.x1 + 32u < W ? u.x1 + 32u : W, u.y1 + 32u < H ? u.y1 + 32u : H };
    const size_t cb = (size_t)(ring.x1 - ring.x0) * (ring.y1 - ring.y0) * 4u, db = d ? (size_t)d->dw * d->dh * 4u : 0u, sb = d && d->smem ? (size_t)d->dw * d->dh : 0u;
    uint8_t *s0 = malloc(cb + db + sb), *ref = s0 ? malloc(cb + db + sb) : NULL;
    ngx_sc_proof_last = now;
    if (!s0 || !ref) { free(s0); fprintf(stderr, "SCENES PROOF skip frame=%llu target=%08X reason=memory bytes=%u\n", (unsigned long long)ngx_stat[7], (unsigned)t->fbp, (unsigned)(cb + db + sb)); return; }
    ngx_sc_pf = (typeof(ngx_sc_pf)){ 1, ii + (j - i), i, j, t, d, m, ring, s0, ref, cb, db, sb, now };
    ngx_end_scene(); sceGxmFinish(ctx); ngx_async_forget();
    ngx_sc_snap(s0, 1);
    ngx_sc_force = 0;
    for (uint32_t k = i; k < j; k++) {   /* whole: the reference */
        ngx_record_index = k;
        if (rec[k].kind == NGU_REC_DRAW) { ngx_draw(&rec[k]); if (ngx_cur) ngx_scene_draws++; } else ngx_clear(&rec[k]);
    }
    ngx_end_scene(); sceGxmFinish(ctx);
    ngx_sc_snap(ref, 1);
    ngx_sc_snap(s0, 0);   /* the surfaces as they were */
    ngx_sc_force = 1; ngx_sc_used = 0;   /* the record loop runs [i, j) again, cropped */
    ngx_record_index = i;
}
static void ngx_sc_proof_end(void){
    if (!ngx_sc_pf.active) return;
    const int used = ngx_sc_used;
    ngx_end_scene(); sceGxmFinish(ctx); ngx_async_forget();
    ngx_sc_force = -1;
    /* compare in place: the cropped result now in the surfaces against the reference */
    uint8_t *cur = ngx_sc_pf.s0;   /* no longer needed: the bounce for the current state */
    ngx_sc_snap(cur, 1);
    unsigned dpx = 0, dz = 0, ds = 0;
    for (size_t k = 0; k < ngx_sc_pf.cbytes; k += 4) dpx += memcmp(cur + k, ngx_sc_pf.ref + k, 4) != 0;
    for (size_t k = 0; k < ngx_sc_pf.dbytes; k += 4) dz += memcmp(cur + ngx_sc_pf.cbytes + k, ngx_sc_pf.ref + ngx_sc_pf.cbytes + k, 4) != 0;
    for (size_t k = 0; k < ngx_sc_pf.sbytes; k++) ds += cur[ngx_sc_pf.cbytes + ngx_sc_pf.dbytes + k] != ngx_sc_pf.ref[ngx_sc_pf.cbytes + ngx_sc_pf.dbytes + k];
    const int bad = dpx || dz || ds;
    if (!used) { }                       /* the crop did not apply (no render target, not worth it): no verdict */
    else if (bad) ngx_sc_fail[used]++;
    else ngx_sc_pass[used]++;
    ngx_pf_note();   /* quiet: a verdict into proofs.txt */
    if (!used || bad) ngx_sc_snap(ngx_sc_pf.ref, 0);   /* shown: the whole scene's result */
    fprintf(stderr, "SCENES PROOF frame=%llu target=%08X want=%d used=%d records=%u..%u rect=%u,%u,%u,%u diff_px=%u diff_z=%u diff_s=%u pass=%u/%u fail=%u/%u us=%llu\n",
            (unsigned long long)ngx_stat[7], (unsigned)ngx_sc_pf.t->fbp, ngx_sc_pf.mode_want, used, ngx_sc_pf.first, ngx_sc_pf.last - 1u,
            ngx_sc_pf.ring.x0, ngx_sc_pf.ring.y0, ngx_sc_pf.ring.x1, ngx_sc_pf.ring.y1, dpx, dz, ds,
            ngx_sc_pass[1], ngx_sc_pass[2], ngx_sc_fail[1], ngx_sc_fail[2], (unsigned long long)(ngx_now() - ngx_sc_pf.t0));
    free(ngx_sc_pf.s0); free(ngx_sc_pf.ref);
    memset(&ngx_sc_pf, 0, sizeof ngx_sc_pf);
}
static void ngx_sc_report(void){
    if (ngx_stat[7] % 300u) return;
    fprintf(stderr, "PERF NGX_SCENES frame=%llu crop_cfg=%d whole=%llu region=%llu own_surface=%llu restarts=%llu tiles_before=%llu tiles_after=%llu rt_fail=%llu unproven=%llu rts=%u "
                    "proof_pass=%u/%u proof_fail=%u/%u defer_cfg=%d defer_frames=%llu defer_runs=%llu defer_records=%llu grain_swz=%d\n",
            (unsigned long long)ngx_stat[7], ngx_sc_cfg, (unsigned long long)ngx_sc_scenes[0], (unsigned long long)ngx_sc_scenes[1], (unsigned long long)ngx_sc_scenes[2],
            (unsigned long long)ngx_sc_restarts, (unsigned long long)ngx_sc_tiles[0], (unsigned long long)ngx_sc_tiles[1], (unsigned long long)ngx_sc_rtfail,
            (unsigned long long)ngx_sc_unproven, ngx_sc_nrts, ngx_sc_pass[1], ngx_sc_pass[2], ngx_sc_fail[1], ngx_sc_fail[2],
            ngx_sd_cfg, (unsigned long long)ngx_sd_frames, (unsigned long long)ngx_sd_runs, (unsigned long long)ngx_sd_records, ngx_grain_swz);
}
