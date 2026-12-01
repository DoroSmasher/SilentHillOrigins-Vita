/* scenes (Fable, 2026-11-03): the small scenes of a frame, cheaper.
 *
 * fab50 at the truck (GPUBENCH, serialised): besides the world (#3) and the
 * fog composite (#5) a frame has six small scenes, ~9 ms of GPU together:
 *   #0 040D4000  the display copy: last frame's 0404C000 (480x272) into one
 *                half of the 1024-wide 565 display buffer (x=480, 040D43C0
 *                is what is shown). Its own target, read by the present.
 *   #1 0404C000  a clear of 128x128 and 7 small skinned draws in that corner
 *                (scissor 128x128): a character's foot shadow, read by #2.
 *   #2 04020000  that corner, shrunk, into the 1024-wide 565 buffer at
 *                x=960 (64x64 at 04020780, read by the shadow's quad in #3).
 *                shadow1: a 256x256 surface of the slot's own (ngx_shadow.inc).
 *   #4 04170000  the native fog mask stretched into the mask buffer (no game
 *                draw: ngx_vfog_close), read by the composite in #5.
 *   #6 04000000  one POINT at (480,0): the game's auto exposure, read back by
 *                the CPU (pixels 480/481 of row 0, sho_ngu_debug_exposure_pair).
 *   #7 0404C000  the film grain (15 sprites, one screen) and a 256x16 HUD
 *                strip, after #6 made the main buffer close and reopen.
 * Every scene loads and stores its whole surface: 2048x544 for the two
 * 1024-wide 565 buffers (#0, #2: 1 draw each, ~1.8-1.9 ms), 1024x544 for
 * the 512-wide ones (an empty scene there ~0.69 ms), whatever it draws.
 *
 * Crop (SC): a scene now opens over the rectangle its draws can write and
 * nothing else. The rectangle: per record, the scissor exactly as
 * ngx_raster_state/ngx_clear apply it, cut for unindexed through-mode draws
 * to the bounds of their vertices (+1 pixel); the union over the scene's
 * records (those after it on the same buffer, until another buffer or a record
 * of another kind), rounded out to 32-pixel tiles. From the origin it is
 * the scene's valid region (mode 1, as the fog mask's region; depth too);
 * elsewhere, without depth, the scene renders into a colour surface of its
 * own over just that rectangle of the buffer's memory (mode 2: data pointer
 * offset, a render target of the rectangle's size, the viewport and region
 * clip shifted). Outside the rectangle nothing is loaded or stored, so the
 * memory keeps what it had: what no draw could write. A draw of the open
 * scene outside its rectangle starts a new scene (counted).
 *
 * Shown only after off-screen proof: in a proof frame (one at most every
 * 3 s, never a bench frame) a run of draws that would open a cropped scene
 * is executed twice, whole and cropped, from the same surfaces (colour over
 * the rectangle and a 32-pixel ring around it, depth and stencil whole),
 * and the two results compared byte for byte; the shown result is the
 * whole one unless they match. Mode 2 is used after NGX_SC_PROOFS exact
 * proofs and no failure; mode 1 (a valid region as fog6 has used since P10)
 * unless a proof fails. ux0:data/sho_native/scene_crop.txt "0" never, "1"
 * always (no proofs), absent = after the proofs. quiet: results are kept in
 * proofs.txt (ngx_proofs.inc), a launch of the same build proves nothing again.
 *
 * Log: SCENES CONFIG once; SCENES PROOF per proof; PERF NGX_SCENES every
 * 300 frames (scenes per mode, restarts, tiles before/after, proofs, the
 * deferred runs of ngx_scenes_order.inc); GPUBENCH SCENE crop=<mode>. */
#ifndef NGX_SC_PROOFS
#define NGX_SC_PROOFS 3u
#endif
typedef struct { unsigned x0, y0, x1, y1; } ngx_sc_rect;   /* GPU pixels, [x0, x1) x [y0, y1); x1 <= x0: nothing */
static int ngx_sc_cfg = -2, ngx_sd_cfg = -2;
static int ngx_sc_force = -1;           /* proof: 0 whole, 1 cropped (proven or not), -1 the rule */
static const ngx_sc_rect *ngx_sc_need;  /* ngx_draw/ngx_clear: what the begin about to run is for; NULL unknown */
static int ngx_sc_mode;                 /* the open scene: 0 whole, 1 valid region from the origin, 2 own surface */
static int ngx_sc_used;                 /* the highest mode a scene took since the proof reset it */
static ngx_sc_rect ngx_sc_cur;          /* the open scene's rectangle (modes 1, 2) */
static unsigned ngx_sc_dx, ngx_sc_dy, ngx_sc_cw, ngx_sc_ch;   /* mode 2: the rectangle's origin and size */
static SceGxmColorSurface ngx_sc_cs;
static struct { unsigned w, h; SceGxmRenderTarget *rt; } ngx_sc_rts[8]; static unsigned ngx_sc_nrts;
static uint64_t ngx_sc_scenes[3], ngx_sc_restarts, ngx_sc_tiles[2], ngx_sc_rtfail, ngx_sc_unproven;
static unsigned ngx_sc_pass[3], ngx_sc_fail[3];
static int ngx_file_digit(const char *path, int dflt);   /* ngx_bench.inc */
static unsigned ngx_g3_kind(void);                        /* ngx_gpu3.inc */
static float ngx_comp(const uint8_t *p, unsigned k, int sgn);
static int ngx_diag_on(void);                             /* ngx_bench.inc: diag.txt "1" = every fab51 measurement */
static void ngx_pf_load(void), ngx_pf_note(void);        /* ngx_proofs.inc: proof results kept across launches */
static void ngx_sc_config(void){
    if (ngx_sc_cfg != -2) return;
    ngx_pf_load();
    ngx_sc_cfg = ngx_file_digit("ux0:data/sho_native/scene_crop.txt", 1);   /* tour1b: no background proofs (spikes); proven on device fab50-fab57b */
    ngx_sd_cfg = ngx_file_digit("ux0:data/sho_native/scene_defer.txt", 1);
    fprintf(stderr, "SCENES CONFIG crop=%d defer=%d proofs=%u (crop -1 = own surfaces after the proofs; scene_crop.txt / scene_defer.txt)\n",
            ngx_sc_cfg, ngx_sd_cfg, NGX_SC_PROOFS);
}
static int ngx_sc_allowed(int m){
    if (ngx_sc_force >= 0) return ngx_sc_force;
    if (ngx_sc_cfg == 0) return 0;
    if (ngx_sc_cfg == 1) return 1;
    if (ngx_sc_fail[1] || ngx_sc_fail[2]) return 0;
    return ngx_sc_pass[m] >= NGX_SC_PROOFS;   /* fab51: both modes shown only after proof */
}
static int ngx_sc_same_layout(const ngu_raster *r, const ngx_target *t){
    return r && ngx_vram(r->fbp) == t->fbp && (r->fbw ? r->fbw : 512u) == t->stride && (r->psm == 3 ? 4u : 2u) == t->bpp;
}
static void ngx_sc_union(ngx_sc_rect *a, const ngx_sc_rect *b){
    if (b->x1 <= b->x0 || b->y1 <= b->y0) return;
    if (a->x1 <= a->x0 || a->y1 <= a->y0) { *a = *b; return; }
    if (b->x0 < a->x0) a->x0 = b->x0; if (b->y0 < a->y0) a->y0 = b->y0;
    if (b->x1 > a->x1) a->x1 = b->x1; if (b->y1 > a->y1) a->y1 = b->y1;
}
static int ngx_sc_inside(const ngx_sc_rect *need, const ngx_sc_rect *c){
    if (!need) return 0;
    if (need->x1 <= need->x0 || need->y1 <= need->y0) return 1;
    return need->x0 >= c->x0 && need->y0 >= c->y0 && need->x1 <= c->x1 && need->y1 <= c->y1;
}
/* What record q can write into t, GPU pixels. verts: the vertices ngx_draw uses (NULL: the scissor alone). 0 = not known. */
static int ngx_sc_bound(const ngu_record *q, const ngx_target *t, const uint8_t *verts, ngx_sc_rect *o){
    const ngu_view *v = q->blk[NGU_BLK_VIEW];
    if (!v || !t) return 0;
    const int s = (int)scale, W = (int)t->w * s, H = (int)t->h * s;
    int x0 = v->scissor[0], y0 = v->scissor[1], x1 = v->scissor[2], y1 = v->scissor[3];
    if (q->kind == NGU_REC_CLEAR) {   /* ngx_clear: a quad over [x0, x1 + 1), no region clip; an empty scissor clears it all */
        if (x1 + 1 <= x0 || y1 + 1 <= y0) return 0;
        x0 *= s; y0 *= s; x1 = (x1 + 1) * s; y1 = (y1 + 1) * s;
    } else if (q->kind == NGU_REC_DRAW) {   /* ngx_raster_state */
        if (x1 < x0 || y1 < y0) { x0 = y0 = 0; x1 = 479; y1 = 271; }
        const int mw = (int)t->w - 1, mh = (int)t->h - 1;
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > mw) x1 = mw; if (y1 > mh) y1 = mh;
        if (x1 < x0 || y1 < y0) x0 = x1 = y0 = y1 = 0;
        x0 *= s; y0 *= s; x1 = (x1 + 1) * s; y1 = (y1 + 1) * s;
        const uint32_t vt = q->vtype;
        if (verts && (vt >> 23 & 1) && !(vt >> 11 & 3) && q->count && q->count <= 4096u) {
            const ngx_vfmt *f = ngx_vformat(vt);
            if (f && f->off_p >= 0) {
                const unsigned pk = vt >> 7 & 3, ps = ngx_nsz[pk];
                float lx = 1e30f, ly = 1e30f, hx = -1e30f, hy = -1e30f;
                for (unsigned k = 0; k < q->count; k++) {
                    const uint8_t *a = verts + k * f->stride + (unsigned)f->off_p;
                    const float px = ngx_comp(a, pk, 1), py = ngx_comp(a + ps, pk, 1);
                    if (px < lx) lx = px; if (px > hx) hx = px; if (py < ly) ly = py; if (py > hy) hy = py;
                }
                if (lx >= -4096.0f && hx <= 4096.0f && ly >= -4096.0f && hy <= 4096.0f) {   /* finite and sane: else the scissor */
                    /* filled primitives cover pixel centres inside their vertices' hull; points and lines 1 pixel more */
                    const int e = q->prim >= 3 ? 0 : 1;
                    const int bx0 = ((int)floorf(lx) - e) * s, by0 = ((int)floorf(ly) - e) * s;
                    const int bx1 = ((int)ceilf(hx) + e) * s, by1 = ((int)ceilf(hy) + e) * s;
                    if (bx0 > x0) x0 = bx0; if (by0 > y0) y0 = by0; if (bx1 < x1) x1 = bx1; if (by1 < y1) y1 = by1;
                }
            }
        }
    } else return 0;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    if (x1 <= x0 || y1 <= y0) { o->x0 = o->y0 = o->x1 = o->y1 = 0; return 1; }
    o->x0 = (unsigned)x0; o->y0 = (unsigned)y0; o->x1 = (unsigned)x1; o->y1 = (unsigned)y1;
    return 1;
}
static const uint8_t *ngx_sc_rec_verts(const ngu_record *q){
    const ngx_vfmt *f = (q->vtype >> 23 & 1) ? ngx_vformat(q->vtype) : NULL;
    return f && q->vertex_data && q->vertex_bytes >= (uint64_t)q->count * f->stride ? (const uint8_t *)q->vertex_data : NULL;
}
/* The scene's rectangle: need, the record being executed and the records after it on t. 0 = the whole target. */
static int ngx_sc_plan(const ngx_target *t, const ngx_sc_rect *need, ngx_sc_rect *u){
    if (!need || !ngx_frame_rec) return 0;
    *u = *need;
    for (uint32_t i = ngx_record_index, k = 0; i < ngx_frame_n && k < 256u; i++, k++) {
        const ngu_record *q = &ngx_frame_rec[i];
        if (q->kind == NGU_REC_PROBE && q->count == NGX_SHS_PROBE) break;   /* shadow1: opens a scene of its own */
        if (q->kind == NGU_REC_LIGHT || q->kind == NGU_REC_PROBE) continue;   /* g2: a probe lies inside the occlusion quad drawn before it */
        if (q->kind != NGU_REC_DRAW && q->kind != NGU_REC_CLEAR) break;
        if (!ngx_sc_same_layout(q->blk[NGU_BLK_RASTER], t)) { if (i == ngx_record_index) continue; break; }
        ngx_sc_rect b; if (!ngx_sc_bound(q, t, ngx_sc_rec_verts(q), &b)) return 0;
        ngx_sc_union(u, &b);
    }
    return 1;
}
static SceGxmRenderTarget *ngx_sc_rt(unsigned w, unsigned h){
    for (unsigned i = 0; i < ngx_sc_nrts; i++) if (ngx_sc_rts[i].w == w && ngx_sc_rts[i].h == h) return ngx_sc_rts[i].rt;
    if (ngx_sc_nrts == 8) return NULL;
    SceGxmRenderTargetParams p; memset(&p, 0, sizeof p);
    p.width = w; p.height = h; p.scenesPerFrame = 8; p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; p.driverMemBlock = -1;
    SceGxmRenderTarget *rt = NULL;
    const int rc = sceGxmCreateRenderTarget(&p, &rt);
    fprintf(stderr, "SCENES RT %ux%u rc=%08X (%u)\n", w, h, (unsigned)rc, ngx_sc_nrts);
    if (rc < 0) return NULL;
    ngx_sc_rts[ngx_sc_nrts].w = w; ngx_sc_rts[ngx_sc_nrts].h = h; ngx_sc_rts[ngx_sc_nrts].rt = rt; ngx_sc_nrts++;
    return rt;
}
/* The rectangle a scene beginning now on t (depth mode `mode`) for `need` takes, in tiles, and its mode; 0 the whole target. */
static int ngx_sc_rect_for(const ngx_target *t, const ngx_sc_rect *need, unsigned mode, ngx_sc_rect *o, uint64_t *full, uint64_t *mine){
    ngx_sc_rect u;
    if (!ngx_sc_plan(t, need, &u)) return 0;
    const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale;
    if (u.x1 <= u.x0 || u.y1 <= u.y0) { u.x0 = u.y0 = 0; u.x1 = u.y1 = 32; }   /* nothing drawn: one tile */
    u.x0 &= ~31u; u.y0 &= ~31u; u.x1 = ngx_align(u.x1, 32); u.y1 = ngx_align(u.y1, 32);
    if (u.x1 > W) u.x1 = W; if (u.y1 > H) u.y1 = H;
    const int m = u.x0 == 0 && u.y0 == 0 ? 1 : mode == 0 ? 2 : 1;
    if (m == 1) u.x0 = u.y0 = 0;
    *full = (uint64_t)((W + 31) / 32) * ((H + 31) / 32); *mine = (uint64_t)((u.x1 - u.x0 + 31) / 32) * ((u.y1 - u.y0 + 31) / 32);
    if (*mine * 4u > *full * 3u) return 0;   /* not worth a scene of its own */
    *o = u;
    return m;
}
/* ngx_begin_ex: the crop of the scene about to begin on t (depth mode `mode`). Returns the mode (0 whole);
 * mode 1 fills *valid, mode 2 the own surface (ngx_sc_cs) and *rt. */
static int ngx_sc_choose(ngx_target *t, unsigned mode, SceGxmValidRegion *valid, SceGxmRenderTarget **rt){
    ngx_sc_config();
    if (ngx_sc_cfg == 0 && ngx_sc_force < 0) return 0;
    /* ngx_sc_need is set only by ngx_draw/ngx_clear outside the light-view pass */
    if (!ngx_sc_need || ngx_sc_force == 0 || !t->pixels || t->fbp == 0x04170000u) return 0;
    if (ngx_bench_frame && ngx_g3_kind() != 0) return 0;   /* harness frames replay whole scenes */
    if (ngx_gdiag == 3 || ngx_ab78 == 2) return 0;
    ngx_sc_rect u; uint64_t full, mine;
    const int m = ngx_sc_rect_for(t, ngx_sc_need, mode, &u, &full, &mine);
    if (!m) return 0;
    if (!ngx_sc_allowed(m)) { ngx_sc_unproven++; return 0; }
    if (m == 2) {
        *rt = ngx_sc_rt(u.x1 - u.x0, u.y1 - u.y0);
        if (!*rt || sceGxmColorSurfaceInit(&ngx_sc_cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                           SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, u.x1 - u.x0, u.y1 - u.y0, t->pitch,
                                           (uint32_t *)t->pixels + (size_t)u.y0 * t->pitch + u.x0) < 0) { ngx_sc_rtfail++; return 0; }
        ngx_sc_dx = u.x0; ngx_sc_dy = u.y0; ngx_sc_cw = u.x1 - u.x0; ngx_sc_ch = u.y1 - u.y0;
    } else { valid->xMax = u.x1 - 1u; valid->yMax = u.y1 - 1u; }   /* GXM's valid region: from the origin only */
    ngx_sc_cur = u; ngx_sc_scenes[m]++; ngx_sc_tiles[0] += full; ngx_sc_tiles[1] += mine;
    if (m > ngx_sc_used) ngx_sc_used = m;
    return m;
}
/* ngx_raster_state: the region clip (absolute GPU pixels, inclusive) in the open scene's own surface */
static void ngx_sc_clip(unsigned x0, unsigned y0, unsigned x1, unsigned y1){
    if (ngx_sc_mode != 2) { sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, x0, y0, x1, y1); return; }
    const unsigned ex = ngx_sc_dx + ngx_sc_cw - 1u, ey = ngx_sc_dy + ngx_sc_ch - 1u;
    if (x1 < ngx_sc_dx || y1 < ngx_sc_dy || x0 > ex || y0 > ey) { sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_ALL, 0, 0, 0, 0); return; }
    if (x0 < ngx_sc_dx) x0 = ngx_sc_dx; if (y0 < ngx_sc_dy) y0 = ngx_sc_dy; if (x1 > ex) x1 = ex; if (y1 > ey) y1 = ey;
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, x0 - ngx_sc_dx, y0 - ngx_sc_dy, x1 - ngx_sc_dx, y1 - ngx_sc_dy);
}
