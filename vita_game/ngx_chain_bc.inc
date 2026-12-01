/* chain B and C (2026-11-06): the fog composite at the truck.
 * SHO_FIX_CHAINBC (default 0) turns on
 * both; SHO_FIX_CHAINBC_B / _C each alone. With 0 nothing here is compiled.
 *
 * The composite is 088EC20C: 45 through sprites over the frame, 04170000 as a
 * 512x512 8888 texture, REPLACE/RGB, linear, clamp, FIX source, 1-Cs destination.
 *
 * B: one colour-only pass, the FOGC1 draw with the frame's alpha not written
 * (ngx_fogc1_issue, alpha mode 1: the same program as mode 3's colour pass, so
 * no new shader; C1CMP on the device: RGB within 1/255). Nothing reads the
 * frame's colour alpha after the composite. Offline (REA, the four flashlight
 * records, the truck's NGX R dump of run-shadow4 frame 4764):
 *  - stencil tests read the S8 plane here, not the colour alpha;
 *  - no blend uses destination alpha: every sceGuBlendFunc call has constant
 *    factors out of 0, 1, 2, 3, 6, 10, RenderWare's states are 1, 2, 5, 6, and
 *    DST_ALPHA in the renderer only comes from ngx_factor;
 *  - every draw sampling the frame is TCC RGB (088E7620, 088E8DB8, 088E910C,
 *    088EA1A4, 088EB674, 088F4460, 088F469C, the display copy) or a CLUT read with
 *    shift 0, 8 or 16 (088E9BC0, 088E9F20, 088EBB54), except one: 088EBF08,
 *    the glare probe, ADD/RGBA + SRC_ALPHA, the PSP's stencil read through the
 *    alpha. glare_native.c replaces it by a stencil test (ngx_glare.inc), but
 *    its reference body still runs for slot >= 32 or before the first frame.
 *    088F50E0 (the inventory's item photo) sets no texture function of its
 *    own; it renders into the frame first and is not a fog frame's draw.
 * So the frame is scanned: a record that could read the alpha keeps the two passes.
 * The PSP's own composite leaves the alpha alone (stencil off: frozen render.c,
 * "an ordinary draw leaves..."), so nothing in the game can depend on what the
 * two passes wrote there; only this renderer ever wrote it.
 *
 * C: the composite samples the 128x80 mask (ngx_vspr_q) itself and
 * ngx_vfog_close does not stretch it into 04170000. Only the small mask of
 * ngx_abfog 2, only a record of the composite's exact form, and only if no
 * other record of the frame reads the mask's rows of 04170000 (the flashlight's
 * multiply, the screen grab's transfer: those frames stretch as before).
 * The two ways differ by the second bilinear filter and the 8 bits in between:
 * offline (a model on synthetic masks, 1000 soft sprites) mean 0.2 of 255 in the
 * mask, up to 9 next to a hard depth edge; and the last pixel column no longer blends with
 * column 512 of 04170000, which the stretch never wrote.
 *
 * NF.rep_* (PERF NGX_VFOG) keep their last value while the mask is not stretched.
 * Log: PERF NGX_CHAINBC every 300 frames. */
#define NGX_CBC_MAIN 0x0404C000u
#define NGX_CBC_MAIN_END 0x040D4000u   /* 512 x 272 x 4 */
#define NGX_CBC_MASK 0x04170000u
#define NGX_CBC_MASK_END 0x041C0000u   /* the rows the mask's 160 use: 160 x 2048 bytes */
static uint64_t ngx_cbc_scanned = ~0ull, ngx_cbc_direct_frame = ~0ull;
static int ngx_cbc_alpha_read, ngx_cbc_mask_read;
static uint64_t ngx_cbc_n[4];   /* frames with the alpha read, stretched for another reader, mask read directly; composite draws redirected */
/* 088EC20C's draw, as the record carries it */
static int ngx_cbc_composite(const ngu_record *q){
    const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX];
    return q->kind == NGU_REC_DRAW && q->prim == 6 && (q->vtype >> 23 & 1) && q->copy[0] != NGU_GRAB_MARK && r && tx &&
           (r->enable >> NGU_TEXTURE_2D & 1) && ngx_vram(tx->addr[0]) == NGX_CBC_MASK && tx->w[0] == 9 && tx->h[0] == 9 && tx->format == 3 && !tx->swizzle &&
           tx->func == 3 && !tx->alpha && !tx->map_mode && (tx->min_filter & 1) && (tx->mag_filter & 1) && tx->wrap_u && tx->wrap_v &&
           ngx_vram(r->fbp) == NGX_CBC_MAIN && (r->fbw ? r->fbw : 512u) == 512u && r->psm == 3 && !r->pixel_mask &&
           (r->enable >> NGU_BLEND & 1) && (r->blend_op & 7) == 0 && r->blend_src >= 10 && r->blend_dst == 1 &&
           !(r->enable & (1u << NGU_ALPHA_TEST | 1u << NGU_DEPTH_TEST | 1u << NGU_STENCIL_TEST));
}
/* Once a frame, whatever part of it runs first (ngx_vfog_pre runs before the record loop). */
static void ngx_cbc_scan(void){
    if (ngx_cbc_scanned == ngx_stat[7]) return;
    ngx_cbc_scanned = ngx_stat[7];
    ngx_cbc_alpha_read = ngx_cbc_mask_read = !ngx_frame_rec;
    for (uint32_t i = 0; i < ngx_frame_n; i++) {
        const ngu_record *q = &ngx_frame_rec[i];
        if (q->kind == NGU_REC_COPY || q->kind == NGU_REC_IMAGE) {
            const uint32_t s = ngx_vram(q->copy[6]);
            ngx_cbc_alpha_read |= s >= NGX_CBC_MAIN && s < NGX_CBC_MAIN_END;
            ngx_cbc_mask_read |= s >= NGX_CBC_MASK && s < NGX_CBC_MASK_END;
            continue;
        }
        if (q->kind != NGU_REC_DRAW) continue;
        const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX];
        if (!r) continue;
        if ((r->enable >> NGU_BLEND & 1) && ngx_vram(r->fbp) == NGX_CBC_MAIN) {
            const int a = r->blend_src, b = r->blend_dst;
            ngx_cbc_alpha_read |= (a >= 4 && a <= 5) || (a >= 8 && a <= 9) || (b >= 4 && b <= 5) || (b >= 8 && b <= 9);
        }
        if (!(r->enable >> NGU_TEXTURE_2D & 1) || !tx || !tx->addr[0]) continue;
        const uint32_t a = ngx_vram(tx->addr[0]);
        if (a >= NGX_CBC_MAIN && a < NGX_CBC_MAIN_END) ngx_cbc_alpha_read |= tx->format == 3 ? tx->alpha != 0 : tx->format == 7 && tx->clut_shift > 16;
        if (a >= NGX_CBC_MASK && a < NGX_CBC_MASK_END && !ngx_cbc_composite(q)) ngx_cbc_mask_read = 1;
    }
    ngx_cbc_n[0] += (uint64_t)ngx_cbc_alpha_read;
}
/* B: ngx_draw, a draw FOGC1 can issue: 1 it goes as one pass without alpha */
static int ngx_cbc_colour_only(const ngu_record *rec){
#if SHO_FIX_CHAINBC_B
    if (!ngx_cbc_composite(rec)) return 0;
    ngx_cbc_scan();
    return !ngx_cbc_alpha_read;
#else
    (void)rec; return 0;
#endif
}
/* C: ngx_vfog_close, the small mask is ready: 1 nothing needs it in 04170000.
 * The serials as after a stretch, so the CPU-newer test (P55) reads as before. */
static int ngx_cbc_mask_direct(ngx_target *t){
#if SHO_FIX_CHAINBC_C
    ngx_cbc_scan();
    if (ngx_cbc_mask_read) { ngx_cbc_n[1]++; return 0; }
    ngx_cbc_direct_frame = ngx_stat[7]; ngx_cbc_n[2]++;
    t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial;
    return 1;
#else
    (void)t; return 0;
#endif
}
/* C: ngx_texture, as ngx_shs_read for the foot shadow. The game's u, v run over the
 * 256x160 rectangle whatever the surface's size; mul takes them from a 512x512 texture. */
static int ngx_cbc_mask_tex(const ngu_record *rec, SceGxmTexture *out, float mul[4]){
    if (ngx_cbc_direct_frame != ngx_stat[7] || !ngx_cbc_composite(rec)) return 0;
    *out = ngx_vspr_q.tex;   /* a copy: ngx_texture's filter (the game's linear) does not reach the unpack's POINT */
    mul[0] = 512.0f / (float)NGX_VFOG_W; mul[1] = 512.0f / (float)NGX_VFOG_H; mul[2] = mul[3] = 0.0f;
    ngx_cbc_n[3]++;
    return 1;
}
static void ngx_cbc_report(void){
    if (ngx_stat[7] % 300 == 0)
        fprintf(stderr, "PERF NGX_CHAINBC frame=%llu b=%d c=%d alpha_read_frames=%llu stretched_for_reader=%llu mask_direct_frames=%llu composites_redirected=%llu\n",
                (unsigned long long)ngx_stat[7], SHO_FIX_CHAINBC_B, SHO_FIX_CHAINBC_C, (unsigned long long)ngx_cbc_n[0], (unsigned long long)ngx_cbc_n[1],
                (unsigned long long)ngx_cbc_n[2], (unsigned long long)ngx_cbc_n[3]);
}
