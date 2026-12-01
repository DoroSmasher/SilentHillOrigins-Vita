/* gpu3 (Claude, 2026-11-03): a recorder of the GXM state calls ngx makes.
 *
 * Every state call of ngx.inc and its includes goes through these wrappers
 * (macros below, #undef at the end of ngx.inc). They keep the context's
 * current state (ngx_g3_cur, always: a few stores a call) and, while a bench
 * scene is recorded (ngx_g3_rec), turn every sceGxmDraw into a packet: the
 * full state, the uniform writes since the last reserve of each buffer
 * (ngx_uset), the draw's arguments and what ngx_draw knew about it
 * (ngx_g3_m). ngx_gpu3.inc replays packets into a shadow surface of its own,
 * off screen: timing ablations and pixel compares of candidate changes. The
 * programs, vertex streams, indices and textures of a frame stay valid until
 * the frame's fence, so a packet holds pointers to them. */
typedef struct {
    const SceGxmVertexProgram *vp; const SceGxmFragmentProgram *fp;
    SceGxmTexture tex[2];
    const void *vstream;
    uint32_t dfunc, dwrite, sfunc, sfail, szfail, szpass, scmp, swrite, sref;
    uint32_t clip_mode, clip[4], cull, two, fpe_front, fpe_back;
    float vport[6];
} ngx_g3_state;
typedef struct {   /* what ngx_draw/ngx_clear knew about the draw (ngx_gpu3.inc) */
    uint32_t rec, kind, vt, en, vkey, vvkey, n, nverts, tex, pmask;
    uint16_t tw, th;
    uint8_t prim, fmt, func, swz, filt, tgt, thr, bones, lights, bsrc, bdst, bop, afunc, aref, zfunc, zw, hwrep, clear_s, beam, fixsplit;
    float area, x0, y0, x1, y1, clear_z;
    int16_t amin, azero;   /* world2: the texture's smallest alpha, alpha-0 texels in 1/1000 (-1 unknown) */
} ngx_g3_meta;
typedef struct {
    ngx_g3_state s;
    uint32_t prim, ifmt, count; const void *idx;
    uint32_t vu0, fu0, uend;   /* uniform writes [vu0, uend) to the vertex buffer, [fu0, uend) to the fragment buffer (by tag) */
    ngx_g3_meta m;
    uint32_t w2c;   /* world2: the draw's W2 class (ngx_w2_eff) when it was recorded */
} ngx_g3_draw;
typedef struct { const SceGxmProgramParameter *p; uint32_t f0; uint16_t n; uint8_t frag; } ngx_g3_uw;
#define NGX_G3_MAXDRAWS 512u
#define NGX_G3_MAXUW 12288u
#define NGX_G3_MAXF 196608u
static ngx_g3_draw ngx_g3_pk[NGX_G3_MAXDRAWS];
static ngx_g3_uw ngx_g3_uws[NGX_G3_MAXUW];
static float ngx_g3_fl[NGX_G3_MAXF];
static unsigned ngx_g3_npk, ngx_g3_nuw, ngx_g3_nfl;
static int ngx_g3_rec, ngx_g3_bad, ngx_g3_closing; static const char *ngx_g3_bad_why;
static ngx_g3_state ngx_g3_cur = { .fpe_front = SCE_GXM_FRAGMENT_PROGRAM_ENABLED, .fpe_back = SCE_GXM_FRAGMENT_PROGRAM_ENABLED };
static void *ngx_g3_vbuf, *ngx_g3_fbuf; static unsigned ngx_g3_vu0, ngx_g3_fu0;
static ngx_g3_meta ngx_g3_m;
static unsigned ngx_record_index_g3(void);   /* ngx.inc: the record being executed */
static void ngx_g3_abort(const char *why){ if (ngx_g3_rec && !ngx_g3_bad) { ngx_g3_bad = 1; ngx_g3_bad_why = why; } }
static void ngx_g3_uniform(void *u, const SceGxmProgramParameter *p, unsigned n, const float *v){
    const int frag = u == ngx_g3_fbuf ? 1 : u == ngx_g3_vbuf ? 0 : -1;
    if (frag < 0) { ngx_g3_abort("uniform_buffer"); return; }
    if (ngx_g3_nuw >= NGX_G3_MAXUW || ngx_g3_nfl + n > NGX_G3_MAXF) { ngx_g3_abort("uniform_full"); return; }
    ngx_g3_uw *w = &ngx_g3_uws[ngx_g3_nuw++]; w->p = p; w->f0 = ngx_g3_nfl; w->n = (uint16_t)n; w->frag = (uint8_t)frag;
    memcpy(ngx_g3_fl + ngx_g3_nfl, v, n * sizeof *v); ngx_g3_nfl += n;
}
/* ---- world2 W2 (Claude, 2026-11-03): DISCARD draws after the opaque ones --
 *
 * fab49 at the truck, scene 3 (0404C000) frame 825: 22 draws with a DISCARD
 * program (grass, foliage, fences: CLUT4 093B1820/093B2830/093B0810, alpha
 * GREATER) cost 3.7 ms of fragment time solo, interleaved in six runs with
 * the 77 opaque draws. On the SGX every switch from opaque to punch-through
 * in a tile resolves the hidden-surface removal gathered so far, and a
 * punch-through fragment that a later opaque draw covers is still shaded.
 * Drawn after all opaque draws of their run, they are tested against the
 * finished opaque depth.
 *
 * Same picture: inside a run every draw is depth tested (one of LESS, LEQUAL,
 * GREATER, GEQUAL, the same for the run) and depth writing, without blending,
 * stencil test or colour mask, and samples no render target; the result at a
 * pixel is the nearest fragment that survives its own alpha test whatever
 * the order, except where two fragments have exactly the same depth (then
 * the order decides). Anything else is a barrier: the deferred draws go
 * before it, in their own order. Whether ties change a pixel is not argued:
 * kind-1 bench replays (ngx_gpu3.inc) draw the recorded scene in this order
 * and compare colour, depth and stencil with what was shown; shown only after
 * 4 exact replays, ux0:data/sho_native/w2_order.txt "0" never, "1" always.
 *
 * Mechanics (shown scenes only, never a recorded bench scene): ngx_draw and
 * ngx_world_draw set ngx_w2_class right before sceGxmDraw; the wrapper keeps
 * a deferred draw's full state (ngx_g3_cur) and its default uniform writes
 * (ngx_uset logs every write of the scene while one is pending) and issues
 * it at the next barrier or at the scene's end, then puts back the context
 * state and the default uniform buffers the barrier itself reserved. */
static unsigned ngx_w2_class;   /* the next sceGxmDraw: 0 barrier, 1 opaque run member, 2 the same with a DISCARD program */
static int ngx_w2_live;         /* this scene defers class-2 draws (shown) */
static int ngx_w2_fresh[2];     /* the default uniform buffer (0 vertex, 1 fragment) was reserved since the last draw */
#define NGX_W2_MAXQ 128u
#define NGX_W2_MAXUW 8192u
#define NGX_W2_MAXF 65536u
typedef struct { ngx_g3_state s; uint32_t prim, ifmt, count; const void *idx; uint32_t u0[2], u1[2]; } ngx_w2_pk;
static ngx_w2_pk ngx_w2_q[NGX_W2_MAXQ]; static unsigned ngx_w2_nq; static uint32_t ngx_w2_run_func;
typedef struct { const SceGxmProgramParameter *p; uint32_t f0; uint32_t n; } ngx_w2_uw;
static ngx_w2_uw ngx_w2_uws[2][NGX_W2_MAXUW]; static float ngx_w2_fl[2][NGX_W2_MAXF];
static unsigned ngx_w2_nuw[2], ngx_w2_nfl[2], ngx_w2_start[2]; static int ngx_w2_has[2], ngx_w2_lost[2]; static void *ngx_w2_buf[2];
static uint64_t ngx_w2_scenes, ngx_w2_deferred, ngx_w2_flushes, ngx_w2_early, ngx_w2_errors;
/* the class a recorded or shown draw gets: a deferred draw needs both its uniform buffers reserved for itself */
static unsigned ngx_w2_eff(void){ return ngx_w2_class == 2 && !(ngx_w2_fresh[0] && ngx_w2_fresh[1]) ? 0u : ngx_w2_class; }
static int ngx_w2_okfunc(uint32_t f){
    return f == SCE_GXM_DEPTH_FUNC_LESS || f == SCE_GXM_DEPTH_FUNC_LESS_EQUAL || f == SCE_GXM_DEPTH_FUNC_GREATER || f == SCE_GXM_DEPTH_FUNC_GREATER_EQUAL;
}
/* The order, one draw at a time (the shown scene and the replay use this same rule):
 * returns 2 = defer, 1 = issue now; *flush = the deferred draws go first. */
static int ngx_w2_step(unsigned cls, uint32_t func, unsigned np, uint32_t *run_func, int *flush){
    *flush = 0;
    if (cls == 0 || !ngx_w2_okfunc(func)) { *flush = np > 0; return 1; }
    if (np && (func != *run_func || (cls == 2 && np >= NGX_W2_MAXQ))) { *flush = 1; np = 0; }
    if (cls == 2) { if (!np) *run_func = func; return 2; }
    return 1;
}
static void ngx_w2_uniform(void *u, const SceGxmProgramParameter *p, unsigned n, const float *v){
    const int b = u == ngx_w2_buf[1] ? 1 : u == ngx_w2_buf[0] ? 0 : -1;
    if (b < 0) return;
    if (ngx_w2_nuw[b] >= NGX_W2_MAXUW || ngx_w2_nfl[b] + n > NGX_W2_MAXF) { ngx_w2_lost[b] = 1; return; }
    ngx_w2_uw *w = &ngx_w2_uws[b][ngx_w2_nuw[b]++]; w->p = p; w->f0 = ngx_w2_nfl[b]; w->n = n;
    memcpy(ngx_w2_fl[b] + ngx_w2_nfl[b], v, n * sizeof *v); ngx_w2_nfl[b] += n;
}
static void ngx_w2_apply(const ngx_g3_state *s){   /* the real calls: the tracked state (ngx_g3_cur) is not touched */
    SceGxmContext *c = ctx;
    sceGxmSetViewport(c, s->vport[0], s->vport[1], s->vport[2], s->vport[3], s->vport[4], s->vport[5]);
    sceGxmSetTwoSidedEnable(c, (SceGxmTwoSidedMode)s->two); sceGxmSetCullMode(c, (SceGxmCullMode)s->cull);
    sceGxmSetFrontFragmentProgramEnable(c, (SceGxmFragmentProgramMode)s->fpe_front); sceGxmSetBackFragmentProgramEnable(c, (SceGxmFragmentProgramMode)s->fpe_back);
    if (s->vp) sceGxmSetVertexProgram(c, s->vp);
    if (s->fp) sceGxmSetFragmentProgram(c, s->fp);
    for (unsigned i = 0; i < 2; i++) if (sceGxmTextureGetData(&s->tex[i])) sceGxmSetFragmentTexture(c, i, &s->tex[i]);
    if (s->vstream) sceGxmSetVertexStream(c, 0, s->vstream);
    sceGxmSetFrontDepthFunc(c, (SceGxmDepthFunc)s->dfunc); sceGxmSetFrontDepthWriteEnable(c, (SceGxmDepthWriteMode)s->dwrite);
    sceGxmSetFrontStencilFunc(c, (SceGxmStencilFunc)s->sfunc, (SceGxmStencilOp)s->sfail, (SceGxmStencilOp)s->szfail, (SceGxmStencilOp)s->szpass, (unsigned char)s->scmp, (unsigned char)s->swrite);
    sceGxmSetFrontStencilRef(c, s->sref);
    sceGxmSetRegionClip(c, (SceGxmRegionClipMode)s->clip_mode, s->clip[0], s->clip[1], s->clip[2], s->clip[3]);
}
static int ngx_w2_reserve(int b, void **u){ return b ? sceGxmReserveFragmentDefaultUniformBuffer(ctx, u) : sceGxmReserveVertexDefaultUniformBuffer(ctx, u); }
static void ngx_w2_write(int b, void *u, unsigned j0, unsigned j1){
    for (unsigned j = j0; j < j1; j++) { const ngx_w2_uw *w = &ngx_w2_uws[b][j]; sceGxmSetUniformDataF(u, w->p, 0, w->n, ngx_w2_fl[b] + w->f0); }
}
/* the deferred draws, then the context as ngx left it; `skip` (0/1, -1 none): a buffer about to be reserved anyway */
static void ngx_w2_flush(int skip){
    if (!ngx_w2_nq) return;
    for (unsigned i = 0; i < ngx_w2_nq; i++) {
        const ngx_w2_pk *q = &ngx_w2_q[i]; void *u;
        ngx_w2_apply(&q->s);
        for (int b = 0; b < 2; b++) { if (ngx_w2_reserve(b, &u) >= 0) ngx_w2_write(b, u, q->u0[b], q->u1[b]); else ngx_w2_errors++; }
        if (sceGxmDraw(ctx, (SceGxmPrimitiveType)q->prim, (SceGxmIndexFormat)q->ifmt, q->idx, q->count) < 0) ngx_w2_errors++;
    }
    ngx_w2_nq = 0; ngx_w2_flushes++;
    ngx_w2_apply(&ngx_g3_cur);
    for (int b = 0; b < 2; b++) {   /* the buffers the barrier being issued (or the next draw) would use */
        void *u;
        if (b == skip || !ngx_w2_has[b]) continue;
        if (ngx_w2_lost[b]) { ngx_w2_errors++; continue; }
        if (ngx_w2_reserve(b, &u) >= 0) { ngx_w2_write(b, u, ngx_w2_start[b], ngx_w2_nuw[b]); ngx_w2_buf[b] = u; }   /* a program without default uniforms refuses: nothing to restore */
    }
}
/* before a reserve of buffer b, with the other one not reserved for the coming draw yet:
 * a log near full is emptied there (an early flush, counted; the replay has none) */
static void ngx_w2_pre_reserve(int b){
    if (!ngx_w2_live || !ngx_w2_nq || ngx_w2_fresh[!b]) return;
    if (ngx_w2_nuw[0] + 512u < NGX_W2_MAXUW && ngx_w2_nfl[0] + 8192u < NGX_W2_MAXF && ngx_w2_nuw[1] + 512u < NGX_W2_MAXUW && ngx_w2_nfl[1] + 8192u < NGX_W2_MAXF) return;
    ngx_w2_flush(b); ngx_w2_early++;
}
static void ngx_w2_reserved(int b, void *u){
    if (!ngx_w2_live) return;
    if (!ngx_w2_nq) { ngx_w2_nuw[b] = ngx_w2_nfl[b] = 0; ngx_w2_lost[b] = 0; }   /* nothing deferred refers to older writes */
    ngx_w2_start[b] = ngx_w2_nuw[b]; ngx_w2_buf[b] = u; ngx_w2_has[b] = 1;
}
static void ngx_w2_begin(int live){
    ngx_w2_nq = 0; ngx_w2_live = live;
    for (int b = 0; b < 2; b++) { ngx_w2_nuw[b] = ngx_w2_nfl[b] = ngx_w2_start[b] = 0; ngx_w2_has[b] = ngx_w2_lost[b] = 0; ngx_w2_buf[b] = NULL; }
    if (live) ngx_w2_scenes++;
}
static int ngx_w2_draw(SceGxmContext *c, SceGxmPrimitiveType p, SceGxmIndexFormat f, const void *ix, unsigned n){
    int fl; const int act = ngx_w2_step(ngx_w2_eff(), ngx_g3_cur.dfunc, ngx_w2_nq, &ngx_w2_run_func, &fl);
    if (fl) ngx_w2_flush(-1);
    if (act == 2 && !ngx_w2_lost[0] && !ngx_w2_lost[1]) {
        ngx_w2_pk *q = &ngx_w2_q[ngx_w2_nq++];
        q->s = ngx_g3_cur; q->prim = (uint32_t)p; q->ifmt = (uint32_t)f; q->idx = ix; q->count = n;
        for (int b = 0; b < 2; b++) { q->u0[b] = ngx_w2_start[b]; q->u1[b] = ngx_w2_nuw[b]; }
        ngx_w2_deferred++;
        return 0;
    }
    if (act == 2) { ngx_w2_flush(-1); ngx_w2_early++; }
    return sceGxmDraw(c, p, f, ix, n);
}
#if SHO_CPUREC_STATE
/* cpu/rec: a state call repeating what the context holds is dropped. ngx_g3_cur mirrors the context
 * (ngx_w2_flush puts it back after deferred draws); a field counts only once set in the open
 * scene, so nothing rests on what survives a scene or on code outside these wrappers between scenes. */
static unsigned ngx_cr_known; static uint64_t ngx_cr_state_skips;
#define NGX_CR_SAME(bit, same) do { if ((ngx_cr_known & (bit)) && (same)) { ngx_cr_state_skips++; return; } ngx_cr_known |= (bit); } while (0)
#define NGX_CR_SCENE() (ngx_cr_known = 0)
#else
#define NGX_CR_SAME(bit, same) ((void)0)
#define NGX_CR_SCENE() ((void)0)
#endif
static void ngx_g3w_SetVertexProgram(SceGxmContext *c, const SceGxmVertexProgram *p){ NGX_CR_SAME(1u, ngx_g3_cur.vp == p); ngx_g3_cur.vp = p; sceGxmSetVertexProgram(c, p); }
static void ngx_g3w_SetFragmentProgram(SceGxmContext *c, const SceGxmFragmentProgram *p){ NGX_CR_SAME(2u, ngx_g3_cur.fp == p); ngx_g3_cur.fp = p; sceGxmSetFragmentProgram(c, p); }
static int ngx_g3w_ReserveV(SceGxmContext *c, void **u){
    ngx_w2_pre_reserve(0);
    const int rc = sceGxmReserveVertexDefaultUniformBuffer(c, u);
    ngx_g3_vbuf = rc >= 0 ? *u : NULL; ngx_g3_vu0 = ngx_g3_nuw;
    ngx_w2_fresh[0] = rc >= 0; if (rc >= 0) ngx_w2_reserved(0, *u);
    return rc;
}
static int ngx_g3w_ReserveF(SceGxmContext *c, void **u){
    ngx_w2_pre_reserve(1);
    const int rc = sceGxmReserveFragmentDefaultUniformBuffer(c, u);
    ngx_g3_fbuf = rc >= 0 ? *u : NULL; ngx_g3_fu0 = ngx_g3_nuw;
    ngx_w2_fresh[1] = rc >= 0; if (rc >= 0) ngx_w2_reserved(1, *u);
    return rc;
}
static int ngx_g3w_SetVertexStream(SceGxmContext *c, unsigned i, const void *d){
    if (i == 0) ngx_g3_cur.vstream = d; else ngx_g3_abort("stream_index");
    return sceGxmSetVertexStream(c, i, d);
}
static int ngx_g3w_SetFragmentTexture(SceGxmContext *c, unsigned i, const SceGxmTexture *t){
    if (i < 2 && t) ngx_g3_cur.tex[i] = *t; else ngx_g3_abort("texture_unit");
    return sceGxmSetFragmentTexture(c, i, t);
}
static void ngx_g3w_SetFrontDepthFunc(SceGxmContext *c, SceGxmDepthFunc f){ NGX_CR_SAME(4u, ngx_g3_cur.dfunc == (uint32_t)f); ngx_g3_cur.dfunc = (uint32_t)f; sceGxmSetFrontDepthFunc(c, f); }
static void ngx_g3w_SetFrontDepthWriteEnable(SceGxmContext *c, SceGxmDepthWriteMode m){ NGX_CR_SAME(8u, ngx_g3_cur.dwrite == (uint32_t)m); ngx_g3_cur.dwrite = (uint32_t)m; sceGxmSetFrontDepthWriteEnable(c, m); }
static void ngx_g3w_SetFrontStencilFunc(SceGxmContext *c, SceGxmStencilFunc f, SceGxmStencilOp a, SceGxmStencilOp b, SceGxmStencilOp d, unsigned char cm, unsigned char wm){
    NGX_CR_SAME(16u, ngx_g3_cur.sfunc == (uint32_t)f && ngx_g3_cur.sfail == (uint32_t)a && ngx_g3_cur.szfail == (uint32_t)b && ngx_g3_cur.szpass == (uint32_t)d && ngx_g3_cur.scmp == cm && ngx_g3_cur.swrite == wm);
    ngx_g3_cur.sfunc = (uint32_t)f; ngx_g3_cur.sfail = (uint32_t)a; ngx_g3_cur.szfail = (uint32_t)b; ngx_g3_cur.szpass = (uint32_t)d; ngx_g3_cur.scmp = cm; ngx_g3_cur.swrite = wm;
    sceGxmSetFrontStencilFunc(c, f, a, b, d, cm, wm);
}
static void ngx_g3w_SetFrontStencilRef(SceGxmContext *c, unsigned r){ NGX_CR_SAME(32u, ngx_g3_cur.sref == r); ngx_g3_cur.sref = r; sceGxmSetFrontStencilRef(c, r); }
static void ngx_g3w_SetTwoSidedEnable(SceGxmContext *c, SceGxmTwoSidedMode m){ ngx_g3_cur.two = (uint32_t)m; sceGxmSetTwoSidedEnable(c, m); }
static void ngx_g3w_SetViewport(SceGxmContext *c, float a, float b, float d, float e, float f, float g){
    ngx_g3_cur.vport[0] = a; ngx_g3_cur.vport[1] = b; ngx_g3_cur.vport[2] = d; ngx_g3_cur.vport[3] = e; ngx_g3_cur.vport[4] = f; ngx_g3_cur.vport[5] = g;
    sceGxmSetViewport(c, a, b, d, e, f, g);
}
static void ngx_g3w_SetRegionClip(SceGxmContext *c, SceGxmRegionClipMode m, unsigned x0, unsigned y0, unsigned x1, unsigned y1){
    NGX_CR_SAME(64u, ngx_g3_cur.clip_mode == (uint32_t)m && ngx_g3_cur.clip[0] == x0 && ngx_g3_cur.clip[1] == y0 && ngx_g3_cur.clip[2] == x1 && ngx_g3_cur.clip[3] == y1);
    ngx_g3_cur.clip_mode = (uint32_t)m; ngx_g3_cur.clip[0] = x0; ngx_g3_cur.clip[1] = y0; ngx_g3_cur.clip[2] = x1; ngx_g3_cur.clip[3] = y1;
    sceGxmSetRegionClip(c, m, x0, y0, x1, y1);
}
static void ngx_g3w_SetCullMode(SceGxmContext *c, SceGxmCullMode m){ NGX_CR_SAME(128u, ngx_g3_cur.cull == (uint32_t)m); ngx_g3_cur.cull = (uint32_t)m; sceGxmSetCullMode(c, m); }
static void ngx_g3w_SetFrontFragmentProgramEnable(SceGxmContext *c, SceGxmFragmentProgramMode m){ ngx_g3_cur.fpe_front = (uint32_t)m; sceGxmSetFrontFragmentProgramEnable(c, m); }
static void ngx_g3w_SetBackFragmentProgramEnable(SceGxmContext *c, SceGxmFragmentProgramMode m){ ngx_g3_cur.fpe_back = (uint32_t)m; sceGxmSetBackFragmentProgramEnable(c, m); }
static int ngx_g3w_Draw(SceGxmContext *c, SceGxmPrimitiveType p, SceGxmIndexFormat f, const void *ix, unsigned n){
    if (ngx_g3_rec && !ngx_g3_bad) {
        if (ngx_g3_npk >= NGX_G3_MAXDRAWS) ngx_g3_abort("draws_full");
        else {
            ngx_g3_draw *k = &ngx_g3_pk[ngx_g3_npk++];
            k->s = ngx_g3_cur; k->prim = (uint32_t)p; k->ifmt = (uint32_t)f; k->idx = ix; k->count = n;
            k->vu0 = ngx_g3_vbuf ? ngx_g3_vu0 : ~0u; k->fu0 = ngx_g3_fbuf ? ngx_g3_fu0 : ~0u; k->uend = ngx_g3_nuw;
            k->m = ngx_g3_m;
            if (ngx_g3_m.rec != ngx_record_index_g3()) { memset(&k->m, 0, sizeof k->m); k->m.rec = ngx_record_index_g3(); k->m.kind = 2; }
            k->w2c = ngx_w2_eff();
        }
    }
    const int rc = ngx_w2_live ? ngx_w2_draw(c, p, f, ix, n) : sceGxmDraw(c, p, f, ix, n);
    ngx_w2_class = 0; ngx_w2_fresh[0] = ngx_w2_fresh[1] = 0;
    return rc;
}
static int ngx_g3w_BeginScene(SceGxmContext *c, unsigned fl, const SceGxmRenderTarget *rt, const SceGxmValidRegion *v, SceGxmSyncObject *a, SceGxmSyncObject *b,
                              const SceGxmColorSurface *cs, const SceGxmDepthStencilSurface *ds){
    ngx_g3_abort("begin_inside");   /* a scene of its own inside the recorded one: not replayable */
    if (ngx_w2_live) { ngx_w2_flush(-1); ngx_w2_live = 0; ngx_w2_errors++; }   /* never expected: ngx ends a scene first */
    NGX_CR_SCENE();
    return sceGxmBeginScene(c, fl, rt, v, a, b, cs, ds);
}
static int ngx_g3w_EndScene(SceGxmContext *c, const SceGxmNotification *v, const SceGxmNotification *f){
    if (!ngx_g3_closing) ngx_g3_abort("end_inside");
    if (ngx_w2_live) { ngx_w2_flush(-1); ngx_w2_live = 0; }   /* world2: the deferred draws belong to this scene */
    return sceGxmEndScene(c, v, f);
}
/* Some of these names are macros already (gpu_api168.h counters, f273.h): the wrappers above
 * call through them; the originals are saved here and restored at the end of ngx.inc. */
#pragma push_macro("sceGxmSetVertexProgram")
#undef sceGxmSetVertexProgram
#pragma push_macro("sceGxmSetFragmentProgram")
#undef sceGxmSetFragmentProgram
#pragma push_macro("sceGxmReserveVertexDefaultUniformBuffer")
#undef sceGxmReserveVertexDefaultUniformBuffer
#pragma push_macro("sceGxmReserveFragmentDefaultUniformBuffer")
#undef sceGxmReserveFragmentDefaultUniformBuffer
#pragma push_macro("sceGxmSetVertexStream")
#undef sceGxmSetVertexStream
#pragma push_macro("sceGxmSetFragmentTexture")
#undef sceGxmSetFragmentTexture
#pragma push_macro("sceGxmSetFrontDepthFunc")
#undef sceGxmSetFrontDepthFunc
#pragma push_macro("sceGxmSetFrontDepthWriteEnable")
#undef sceGxmSetFrontDepthWriteEnable
#pragma push_macro("sceGxmSetFrontStencilFunc")
#undef sceGxmSetFrontStencilFunc
#pragma push_macro("sceGxmSetFrontStencilRef")
#undef sceGxmSetFrontStencilRef
#pragma push_macro("sceGxmSetTwoSidedEnable")
#undef sceGxmSetTwoSidedEnable
#pragma push_macro("sceGxmSetViewport")
#undef sceGxmSetViewport
#pragma push_macro("sceGxmSetRegionClip")
#undef sceGxmSetRegionClip
#pragma push_macro("sceGxmSetCullMode")
#undef sceGxmSetCullMode
#pragma push_macro("sceGxmSetFrontFragmentProgramEnable")
#undef sceGxmSetFrontFragmentProgramEnable
#pragma push_macro("sceGxmSetBackFragmentProgramEnable")
#undef sceGxmSetBackFragmentProgramEnable
#pragma push_macro("sceGxmDraw")
#undef sceGxmDraw
#pragma push_macro("sceGxmBeginScene")
#undef sceGxmBeginScene
#pragma push_macro("sceGxmEndScene")
#undef sceGxmEndScene
#define sceGxmSetVertexProgram ngx_g3w_SetVertexProgram
#define sceGxmSetFragmentProgram ngx_g3w_SetFragmentProgram
#define sceGxmReserveVertexDefaultUniformBuffer ngx_g3w_ReserveV
#define sceGxmReserveFragmentDefaultUniformBuffer ngx_g3w_ReserveF
#define sceGxmSetVertexStream ngx_g3w_SetVertexStream
#define sceGxmSetFragmentTexture ngx_g3w_SetFragmentTexture
#define sceGxmSetFrontDepthFunc ngx_g3w_SetFrontDepthFunc
#define sceGxmSetFrontDepthWriteEnable ngx_g3w_SetFrontDepthWriteEnable
#define sceGxmSetFrontStencilFunc ngx_g3w_SetFrontStencilFunc
#define sceGxmSetFrontStencilRef ngx_g3w_SetFrontStencilRef
#define sceGxmSetTwoSidedEnable ngx_g3w_SetTwoSidedEnable
#define sceGxmSetViewport ngx_g3w_SetViewport
#define sceGxmSetRegionClip ngx_g3w_SetRegionClip
#define sceGxmSetCullMode ngx_g3w_SetCullMode
#define sceGxmSetFrontFragmentProgramEnable ngx_g3w_SetFrontFragmentProgramEnable
#define sceGxmSetBackFragmentProgramEnable ngx_g3w_SetBackFragmentProgramEnable
#define sceGxmDraw ngx_g3w_Draw
#define sceGxmBeginScene ngx_g3w_BeginScene
#define sceGxmEndScene ngx_g3w_EndScene
