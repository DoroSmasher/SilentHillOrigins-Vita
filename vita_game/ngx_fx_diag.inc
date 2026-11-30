/* fab37d (Fable, diagnostic, SHO_NGX_FX_DIAG): what the late scenes draw.
 * fab36: in combat the scene after the world and the fog on the main target
 * (ordinal 5, ~4 draws) grows to ~18 draws and ~11 ms more GPU; frame time
 * follows its draw count. Every draw of a scene with ordinal >= 4 is noted
 * (state, texture, shader, an estimate of its screen area in PSP pixels:
 * triangle areas clamped to the scissor, overdraw counted, bone weights
 * ignored); at the end of the scene the notes are printed when the scene has
 * >= 10 draws (at most 600 scenes), and for one in 50 smaller ones (at most
 * 150) as the baseline:
 *   NGX FX_SCENE frame ord target draws area clipped_tris
 *   NGX FX i=record prim n through skin vt tex wxh fmt func blend op/src/dst
 *          fix atest/ztest/zwrite/fog/lit amb_alpha vkey pass area bbox */
#if SHO_NGX_FX_DIAG
typedef struct {
    uint32_t rec, vt, vaddr, tex, enable, fix_src, fix_dst, vkey;
    uint16_t count; uint8_t prim, through, skin, tw, th, fmt, func, op, src, dst, dwrite, amb, pass, afunc, aref, pmask_a;
    float area, x0, y0, x1, y1; unsigned clipped;
} ngx_fx_note_t;
#define NGX_FX_MAX 256
static ngx_fx_note_t ngx_fx[NGX_FX_MAX]; static unsigned ngx_fx_n, ngx_fx_over, ngx_fx_heavy, ngx_fx_base, ngx_fx_small, ngx_fx_huge, ngx_fx_huge_seen;
static int ngx_fx_screen(const ngu_record *rec, const ngx_vfmt *f, const uint8_t *vp, unsigned i, int through, float *sx, float *sy){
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
/* fab40d: the screen-sized dark smoke (fab39d: one triangle-list draw,
 * reverse-subtract, 46 quads each covering the screen). Its matrices, the
 * camera position and its first quads raw and projected, every 8th such draw,
 * at most 60. 088F2838 builds the quads in world space (or object space with
 * the object's LTM) around each particle from the camera's right/up axes. */
static void ngx_fx_smoke_dump(const ngu_record *rec, const ngx_vfmt *f, const uint8_t *vp, const uint16_t *ix, unsigned n){
    static unsigned seen, dumped;
    if (dumped >= 60 || seen++ % 8) return;
    dumped++;
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    const float (*W)[3] = x->world.r, (*V)[3] = v->view.r, (*P)[4] = v->proj.r;
    float cam[3];   /* the eye: -t * R^T of the view */
    for (int k = 0; k < 3; k++) cam[k] = -(V[3][0] * V[k][0] + V[3][1] * V[k][1] + V[3][2] * V[k][2]);
    fprintf(stderr, "NGX SMOKE frame=%llu n=%u vt=%06X v=%08X world=[%.3f %.3f %.3f|%.3f %.3f %.3f|%.3f %.3f %.3f|%.2f %.2f %.2f] cam=%.2f,%.2f,%.2f"
            " viewrow0=%.3f,%.3f,%.3f proj00=%.3f proj11=%.3f proj22=%.4f proj32=%.4f vp=%.0f,%.0f/%.0f,%.0f off=%.0f,%.0f\n",
            (unsigned long long)(ngx_stat[7] + 1), n, (unsigned)rec->vtype, (unsigned)rec->vaddr,
            W[0][0], W[0][1], W[0][2], W[1][0], W[1][1], W[1][2], W[2][0], W[2][1], W[2][2], W[3][0], W[3][1], W[3][2],
            cam[0], cam[1], cam[2], V[0][0], V[1][0], V[2][0], P[0][0], P[1][1], P[2][2], P[3][2],
            v->vp_centre[0], v->vp_centre[1], v->vp_scale[0], v->vp_scale[1], v->off[0], v->off[1]);
    const unsigned pk = rec->vtype >> 7 & 3, ps = ngx_nsz[pk];
    for (unsigned q = 0; q < 3 && q * 6 + 5 < n; q++) {
        char line[512]; int o = snprintf(line, sizeof line, "NGX SMOKE quad=%u", q);
        for (unsigned c = 0; c < 6; c++) {
            const unsigned i = ix[q * 6 + c]; const uint8_t *a = vp + i * f->stride + f->off_p;
            float sx = 0, sy = 0; const int ok = ngx_fx_screen(rec, f, vp, i, 0, &sx, &sy);
            o += snprintf(line + o, sizeof line - (size_t)o, " v%u=(%.2f,%.2f,%.2f)->%s%.0f,%.0f", i,
                          ngx_comp(a, pk, 1), ngx_comp(a + ps, pk, 1), ngx_comp(a + 2 * ps, pk, 1), ok ? "" : "behind:", sx, sy);
            if (o >= (int)sizeof line - 80) break;
        }
        fprintf(stderr, "%s\n", line);
    }
}
static void ngx_fx_note(const ngu_record *rec, const ngu_raster *r, const ngx_vfmt *f, const uint8_t *vp, const uint16_t *ix,
                        unsigned n, int prim, int through, int textured, const SceGxmFragmentProgram *fp){
    if (prim == 3 && !through && (r->enable >> NGU_BLEND & 1) && (r->blend_op & 7) == 2) ngx_fx_smoke_dump(rec, f, vp, ix, n);
    if (ngx_scene_ordinal < 4 || ngx_host_verts) return;
    if (ngx_fx_n >= NGX_FX_MAX) { ngx_fx_over++; return; }
    const ngu_texture *tx = rec->blk[NGU_BLK_TEX]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT];
    ngx_fx_note_t *e = &ngx_fx[ngx_fx_n++];
    memset(e, 0, sizeof *e);
    e->rec = ngx_record_index; e->vt = rec->vtype; e->vaddr = rec->vaddr; e->count = (uint16_t)n; e->prim = (uint8_t)prim;
    e->through = (uint8_t)through; e->skin = (rec->vtype >> 9 & 3) != 0;
    e->tex = textured ? tx->addr[0] : 0; e->tw = (uint8_t)(tx->w[0] & 15); e->th = (uint8_t)(tx->h[0] & 15);
    e->fmt = (uint8_t)tx->format; e->func = (uint8_t)tx->func;
    e->enable = r->enable; e->op = (uint8_t)r->blend_op; e->src = (uint8_t)r->blend_src; e->dst = (uint8_t)r->blend_dst;
    e->fix_src = r->blend_fix_src; e->fix_dst = r->blend_fix_dst; e->dwrite = (uint8_t)r->depth_write;
    e->afunc = (uint8_t)r->alpha_func; e->aref = (uint8_t)r->alpha_ref; e->pmask_a = (uint8_t)(r->pixel_mask >> 24);
    e->amb = (uint8_t)(l ? l->light_ambient >> 24 : 255u); e->vkey = ngx_vkey;
    e->pass = (uint8_t)(fp ? sceGxmFragmentProgramGetPassType(fp) : 255);
    const float cx0 = (float)v->scissor[0], cy0 = (float)v->scissor[1], cx1 = (float)v->scissor[2] + 1, cy1 = (float)v->scissor[3] + 1;
    e->x0 = e->y0 = 1e9f; e->x1 = e->y1 = -1e9f;
    const unsigned cap = n < 3072u ? n : 3072u;
    float area = 0;
#define FX_PT(j, X, Y) (fx_ok[j] = ngx_fx_screen(rec, f, vp, ix[j], through, &X, &Y), \
        X = X < cx0 ? cx0 : X > cx1 ? cx1 : X, Y = Y < cy0 ? cy0 : Y > cy1 ? cy1 : Y, \
        fx_ok[j] && (e->x0 = X < e->x0 ? X : e->x0, e->y0 = Y < e->y0 ? Y : e->y0, e->x1 = X > e->x1 ? X : e->x1, e->y1 = Y > e->y1 ? Y : e->y1), fx_ok[j])
    static int fx_ok[3072];   /* the render thread only; too big for its stack */
    static float px[3072], py[3072];
    for (unsigned j = 0; j < cap; j++) FX_PT(j, px[j], py[j]);
#undef FX_PT
    if (e->prim == 6) {
        for (unsigned j = 0; j + 1 < cap; j += 2) { if (fx_ok[j] && fx_ok[j + 1]) area += fabsf((px[j + 1] - px[j]) * (py[j + 1] - py[j])); else e->clipped++; }
    } else if (e->prim >= 3 && e->prim <= 5) {
        for (unsigned j = 2; j < cap; j++) {
            unsigned a, b, c;
            if (e->prim == 3) { if (j % 3 != 2) continue; a = j - 2; b = j - 1; c = j; }
            else if (e->prim == 4) { a = j - 2; b = j - 1; c = j; }
            else { a = 0; b = j - 1; c = j; }
            if (!fx_ok[a] || !fx_ok[b] || !fx_ok[c]) { e->clipped++; continue; }
            area += 0.5f * fabsf((px[b] - px[a]) * (py[c] - py[a]) - (px[c] - px[a]) * (py[b] - py[a]));
        }
    }
    if (cap < n && cap) area *= (float)n / (float)cap;
    e->area = area;
}
static void ngx_fx_flush(uint32_t fbp, unsigned draws){
    const unsigned k = ngx_fx_n; ngx_fx_n = 0;
    if (!k) return;
    float total = 0; unsigned clipped = 0;
    for (unsigned i = 0; i < k; i++) { total += ngx_fx[i].area; clipped += ngx_fx[i].clipped; }
    /* fab39d: by area first (fab38b: this scene took 37-57 ms of GPU in some
     * fights): every scene over 450k PSP pixels for the first 150, then one in
     * four, at most 500; then >= 10 draws (200), then 1 in 50 (100). */
    const int huge = total >= 450000.0f, heavy = huge ? 2 : draws >= 10;
    if (huge) { const unsigned seen = ngx_fx_huge_seen++; if (ngx_fx_huge >= 500 || (ngx_fx_huge >= 150 && seen % 4)) { ngx_fx_over = 0; return; } ngx_fx_huge++; }
    else if (heavy ? ngx_fx_heavy >= 200 : (++ngx_fx_small % 50 || ngx_fx_base >= 100)) { ngx_fx_over = 0; return; }
    else if (heavy) ngx_fx_heavy++; else ngx_fx_base++;
    fprintf(stderr, "NGX FX_SCENE frame=%llu ord=%u target=%08X draws=%u noted=%u over=%u area=%.0f clipped_tris=%u heavy=%d\n",
            (unsigned long long)(ngx_stat[7] + 1), ngx_scene_ordinal, (unsigned)fbp, draws, k, ngx_fx_over, total, clipped, heavy);
    ngx_fx_over = 0;
    for (unsigned i = 0; i < k; i++) {
        const ngx_fx_note_t *e = &ngx_fx[i]; const uint32_t en = e->enable;
        fprintf(stderr, "NGX FX i=%u prim=%u n=%u through=%u skin=%u vt=%06X v=%08X tex=%08X %ux%u fmt=%u func=%u blend=%u op=%u src=%u dst=%u fix=%06X/%06X"
                " atest=%u afunc=%u aref=%u pmask_a=%02X ztest=%u zwrite=%u fog=%u lit=%u amb_a=%u vkey=%X pass=%u area=%.0f bbox=%.0f,%.0f,%.0f,%.0f clipped=%u\n",
                (unsigned)e->rec, e->prim, e->count, e->through, e->skin, (unsigned)e->vt, (unsigned)e->vaddr, (unsigned)e->tex, 1u << e->tw, 1u << e->th,
                e->fmt, e->func, (unsigned)(en >> NGU_BLEND & 1), e->op, e->src, e->dst, (unsigned)e->fix_src & 0xFFFFFFu, (unsigned)e->fix_dst & 0xFFFFFFu,
                (unsigned)(en >> NGU_ALPHA_TEST & 1), e->afunc, e->aref, e->pmask_a, (unsigned)(en >> NGU_DEPTH_TEST & 1), e->dwrite, (unsigned)(en >> NGU_FOG & 1), (unsigned)(en >> NGU_LIGHTING & 1),
                e->amb, (unsigned)e->vkey, e->pass, e->area, e->x0, e->y0, e->x1, e->y1, e->clipped);
    }
}
#endif
