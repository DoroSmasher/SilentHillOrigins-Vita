/* Claude 310, SHADOW mode only (lockstep on the PC): checks the native GU
 * against the GE words the generated libgu bodies still write.
 *
 * After each wrapped call the words it appended are decoded into a reference
 * state; the native state must then agree with it (floats to the 24 bits a
 * GE word keeps). The first disagreement per function and field is printed.
 * The four RenderWare functions that write words themselves are checked the
 * same way (ngu_rw_words) against their native ngu_rw_* counterparts. */
#include "ngu.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>

const void *ngu_current(int blk);
const ngu_record *ngu_records(uint32_t *n);

typedef struct { ngu_xform x; ngu_view v; ngu_light_block l; ngu_texture t; ngu_raster r;
                 uint32_t base, vaddr, iaddr, vtype; int mtx_kind, mtx_i, bone_i; } gstate;
static gstate ngu_REF;         /* the reference, from every word */
static uint32_t ngu_seen_draws;
static uint64_t ngu_cnt_calls, ngu_cnt_words, ngu_cnt_bad;

static float ngu_f24(uint32_t p){ uint32_t b = p << 8; float f; memcpy(&f, &b, 4); return f; }
static float ngu_q24(float f){ uint32_t b; memcpy(&b, &f, 4); b &= 0xFFFFFF00u; memcpy(&f, &b, 4); return f; }
static uint32_t ngu_c24(uint32_t c){ return c & 0xFFFFFFu; }
static void ngu_en(uint32_t *e, int bit, uint32_t p){ if (p & 1u) *e |= 1u << bit; else *e &= ~(1u << bit); }
static int ngu_lg(uint32_t v){ int n = 0; while (v > 1u) { v >>= 1; n++; } return n; }
static void ngu_mtx_word(gstate *s, uint32_t p){
    const float f = ngu_f24(p);
    switch (s->mtx_kind) {
    case 0x3B: if (s->mtx_i < 12) s->x.world.r[s->mtx_i / 3][s->mtx_i % 3] = f; s->mtx_i++; break;
    case 0x3D: if (s->mtx_i < 12) s->v.view.r[s->mtx_i / 3][s->mtx_i % 3] = f; s->mtx_i++; break;
    case 0x3F: if (s->mtx_i < 16) s->v.proj.r[s->mtx_i / 4][s->mtx_i % 4] = f; s->mtx_i++; break;
    case 0x41: if (s->mtx_i < 12) s->v.texmtx.r[s->mtx_i / 3][s->mtx_i % 3] = f; s->mtx_i++; break;
    }
}
/* One GE word into a state. Only the commands libgu's setters write. */
static void ngu_apply(gstate *s, uint32_t w){
    const uint32_t c = w >> 24, p = w & 0xFFFFFFu;
    if (c >= 0x5F && c <= 0x62) { ngu_lamp *L = &s->l.light[c - 0x5F]; L->type = (int)((p >> 8) & 3); L->comps = (int)(p & 3); return; }
    if (c >= 0x63 && c <= 0x6E) { s->l.light[(c - 0x63) / 3].pos[(c - 0x63) % 3] = ngu_f24(p); return; }
    if (c >= 0x6F && c <= 0x7A) { s->l.light[(c - 0x6F) / 3].dir[(c - 0x6F) % 3] = ngu_f24(p); return; }
    if (c >= 0x7B && c <= 0x86) { s->l.light[(c - 0x7B) / 3].atten[(c - 0x7B) % 3] = ngu_f24(p); return; }
    if (c >= 0x87 && c <= 0x8A) { s->l.light[c - 0x87].spot_exp = ngu_f24(p); return; }
    if (c >= 0x8B && c <= 0x8E) { s->l.light[c - 0x8B].spot_cutoff = ngu_f24(p); return; }
    if (c >= 0x8F && c <= 0x9A) { ngu_lamp *L = &s->l.light[(c - 0x8F) / 3]; const int k = (c - 0x8F) % 3;
        if (k == 0) L->ambient = p; else if (k == 1) L->diffuse = p; else L->specular = p; return; }
    if (c >= 0xA0 && c <= 0xA7) { s->t.addr[c - 0xA0] = (s->t.addr[c - 0xA0] & 0x0F000000u) | p; return; }
    if (c >= 0xA8 && c <= 0xAF) { const int i = c - 0xA8; s->t.addr[i] = (s->t.addr[i] & 0xFFFFFFu) | ((p >> 16 & 0xF) << 24); s->t.bw[i] = p & 0xFFFFu; return; }
    if (c >= 0xB8 && c <= 0xBF) { s->t.w[c - 0xB8] = (int)(p & 0xF); s->t.h[c - 0xB8] = (int)(p >> 8 & 0xF); return; }
    switch (c) {
    case 0x01: s->vaddr = (s->base << 8 & 0x0F000000u) | p; break;
    case 0x02: s->iaddr = (s->base << 8 & 0x0F000000u) | p; break;
    case 0x10: s->base = p; break;
    case 0x12: s->vtype = p; break;
    case 0x17: ngu_en(&s->r.enable, NGU_LIGHTING, p); break;
    case 0x18: case 0x19: case 0x1A: case 0x1B: ngu_en(&s->r.enable, NGU_LIGHT0 + (int)(c - 0x18), p); break;
    case 0x1C: ngu_en(&s->r.enable, NGU_CLIP_PLANES, p); break;
    case 0x1D: ngu_en(&s->r.enable, NGU_CULL_FACE, p); break;
    case 0x1E: ngu_en(&s->r.enable, NGU_TEXTURE_2D, p); break;
    case 0x1F: ngu_en(&s->r.enable, NGU_FOG, p); break;
    case 0x20: ngu_en(&s->r.enable, NGU_DITHER, p); break;
    case 0x21: ngu_en(&s->r.enable, NGU_BLEND, p); break;
    case 0x22: ngu_en(&s->r.enable, NGU_ALPHA_TEST, p); break;
    case 0x23: ngu_en(&s->r.enable, NGU_DEPTH_TEST, p); break;
    case 0x24: ngu_en(&s->r.enable, NGU_STENCIL_TEST, p); break;
    case 0x25: ngu_en(&s->r.enable, NGU_LINE_SMOOTH, p); break;
    case 0x26: ngu_en(&s->r.enable, NGU_PATCH_CULL_FACE, p); break;
    case 0x27: ngu_en(&s->r.enable, NGU_COLOR_TEST, p); break;
    case 0x28: ngu_en(&s->r.enable, NGU_COLOR_LOGIC_OP, p); break;
    case 0x51: ngu_en(&s->r.enable, NGU_FACE_NORMAL_REVERSE, p); break;
    case 0x2A: s->bone_i = (int)p; break;
    case 0x2B: if (s->bone_i < 96) s->x.bone[s->bone_i / 12].r[s->bone_i % 12 / 3][s->bone_i % 3] = ngu_f24(p); s->bone_i++; break;
    case 0x3A: case 0x3C: case 0x3E: case 0x40: s->mtx_kind = (int)c + 1; s->mtx_i = (int)p; break;
    case 0x3B: case 0x3D: case 0x3F: case 0x41: s->mtx_kind = (int)c; ngu_mtx_word(s, p); break;
    case 0x42: s->v.vp_scale[0] = ngu_f24(p); break;
    case 0x43: s->v.vp_scale[1] = ngu_f24(p); break;
    case 0x45: s->v.vp_centre[0] = ngu_f24(p); break;
    case 0x46: s->v.vp_centre[1] = ngu_f24(p); break;
    case 0x48: s->t.uv_scale[0] = ngu_f24(p); break;
    case 0x49: s->t.uv_scale[1] = ngu_f24(p); break;
    case 0x4A: s->t.uv_off[0] = ngu_f24(p); break;
    case 0x4B: s->t.uv_off[1] = ngu_f24(p); break;
    case 0x4C: s->v.off[0] = (float)(p >> 4); break;
    case 0x4D: s->v.off[1] = (float)(p >> 4); break;
    case 0x50: s->r.shade_model = (int)(p & 1); break;
    case 0x53: s->l.update = p & 7u; break;
    case 0x54: s->l.emissive = p; break;
    case 0x55: s->l.ambient = (s->l.ambient & 0xFF000000u) | p; break;
    case 0x56: s->l.diffuse = p; break;
    case 0x57: s->l.specular = p; break;
    case 0x58: s->l.ambient = (s->l.ambient & 0xFFFFFFu) | ((p & 0xFF) << 24); break;
    case 0x5B: s->l.spec_pow = ngu_f24(p); break;
    case 0x5C: s->l.light_ambient = (s->l.light_ambient & 0xFF000000u) | p; break;
    case 0x5D: s->l.light_ambient = (s->l.light_ambient & 0xFFFFFFu) | ((p & 0xFF) << 24); break;
    case 0x5E: s->l.light_mode = (int)(p & 1); break;
    case 0x9B: s->r.front_face = (int)(p & 1); break;
    case 0x9C: s->r.fbp = (s->r.fbp & 0x0F000000u) | p; break;
    case 0x9D: s->r.fbp = (s->r.fbp & 0xFFFFFFu) | ((p >> 16 & 0xF) << 24); s->r.fbw = p & 0xFFFFu; break;
    case 0x9E: s->r.zbp = (s->r.zbp & 0x0F000000u) | p; break;
    case 0x9F: s->r.zbp = (s->r.zbp & 0xFFFFFFu) | ((p >> 16 & 0xF) << 24); s->r.zbw = p & 0xFFFFu; break;
    case 0xB0: s->t.clut_addr = (s->t.clut_addr & 0x0F000000u) | p; break;
    case 0xB1: s->t.clut_addr = (s->t.clut_addr & 0xFFFFFFu) | ((p >> 16 & 0xF) << 24); break;
    case 0xC4: s->t.clut_blocks = (int)p; break;
    case 0xC0: s->t.map_mode = (int)(p & 3); s->t.proj_mode = (int)(p >> 8 & 3); break;
    case 0xC1: s->t.shade_ls[0] = (int)(p & 3); s->t.shade_ls[1] = (int)(p >> 8 & 3); break;
    case 0xC2: s->t.swizzle = (int)(p & 1); s->t.clut_multi = (int)(p >> 8 & 1); s->t.levels = (int)(p >> 16 & 7); break;
    case 0xC3: s->t.format = (int)(p & 0xF); break;
    case 0xC5: s->t.clut_format = (int)(p & 3); s->t.clut_shift = (int)(p >> 2 & 0x1F); s->t.clut_mask = (int)(p >> 8 & 0xFF); s->t.clut_start = (int)(p >> 16 & 0x1F); break;
    case 0xC6: s->t.min_filter = (int)(p & 7); s->t.mag_filter = (int)(p >> 8 & 7); break;
    case 0xC7: s->t.wrap_u = (int)(p & 1); s->t.wrap_v = (int)(p >> 8 & 1); break;
    case 0xC8: s->t.lod_mode = (int)(p & 3); s->t.lod_bias = (float)(int8_t)(p >> 16) / 16.0f; break;
    case 0xC9: s->t.func = (int)(p & 7); s->t.alpha = (int)(p >> 8 & 1); s->t.dbl = (int)(p >> 16 & 1); break;
    case 0xCA: s->t.env = p; break;
    case 0xCD: s->r.fog_far = ngu_f24(p); break;
    case 0xCE: s->r.fog_dist = ngu_f24(p); break;
    case 0xCF: s->r.fog_color = p; break;
    case 0xD2: s->r.psm = (int)(p & 3); break;
    case 0xD4: s->v.scissor[0] = (int)(p & 0x3FF); s->v.scissor[1] = (int)(p >> 10 & 0x3FF); break;
    case 0xD5: s->v.scissor[2] = (int)(p & 0x3FF); s->v.scissor[3] = (int)(p >> 10 & 0x3FF); break;
    case 0xD8: s->r.color_func = (int)(p & 3); break;
    case 0xD9: s->r.color_ref = p; break;
    case 0xDA: s->r.color_mask = p; break;
    case 0xDB: s->r.alpha_func = (int)(p & 7); s->r.alpha_ref = (int)(p >> 8 & 0xFF); s->r.alpha_mask = (int)(p >> 16 & 0xFF); break;
    case 0xDC: s->r.stencil_func = (int)(p & 7); s->r.stencil_ref = (int)(p >> 8 & 0xFF); s->r.stencil_mask = (int)(p >> 16 & 0xFF); break;
    case 0xDD: s->r.stencil_fail = (int)(p & 7); s->r.stencil_zfail = (int)(p >> 8 & 7); s->r.stencil_zpass = (int)(p >> 16 & 7); break;
    case 0xDE: s->r.depth_func = (int)(p & 7); break;
    case 0xDF: s->r.blend_src = (int)(p & 0xF); s->r.blend_dst = (int)(p >> 4 & 0xF); s->r.blend_op = (int)(p >> 8 & 7); break;
    case 0xE0: s->r.blend_fix_src = p; break;
    case 0xE1: s->r.blend_fix_dst = p; break;
    case 0xE7: s->r.depth_write = !(p & 1); break;
    case 0xE8: s->r.pixel_mask = (s->r.pixel_mask & 0xFF000000u) | p; break;
    case 0xE9: s->r.pixel_mask = (s->r.pixel_mask & 0xFFFFFFu) | ((p & 0xFF) << 24); break;
    }
}

static uint32_t ngu_reported[4096]; static unsigned ngu_nreported;
static uint64_t ngu_foreign[256]; static uint32_t ngu_last_end;
static void ngu_bad(uint32_t fn, const char *field, double want, double got){
    ngu_cnt_bad++;
    const uint32_t key = (uint32_t)(uintptr_t)field;
    for (unsigned i = 0; i < ngu_nreported; i++) if (ngu_reported[i] == key) return;
    if (ngu_nreported >= 4096) return;
    ngu_reported[ngu_nreported++] = key;
    fprintf(stderr, "NGU MISMATCH fn=%08X %s ge=%g native=%g at_call=%llu\n", (unsigned)fn, field, want, got, (unsigned long long)ngu_cnt_calls);
}
#define CF(a, b, name) do { if (ngu_q24(a) != ngu_q24(b)) ngu_bad(fn, name, (a), (b)); } while (0)
#define CI(a, b, name) do { if ((long long)(a) != (long long)(b)) ngu_bad(fn, name, (double)(a), (double)(b)); } while (0)
static void ngu_compare(uint32_t fn){
    const ngu_xform *x = ngu_current(NGU_BLK_XFORM); const ngu_view *v = ngu_current(NGU_BLK_VIEW);
    const ngu_light_block *l = ngu_current(NGU_BLK_LIGHT); const ngu_texture *t = ngu_current(NGU_BLK_TEX);
    const ngu_raster *r = ngu_current(NGU_BLK_RASTER);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) {
        CF(ngu_REF.x.world.r[i][j], x->world.r[i][j], "world"); CF(ngu_REF.v.view.r[i][j], v->view.r[i][j], "view");
        CF(ngu_REF.v.texmtx.r[i][j], v->texmtx.r[i][j], "texmtx");
        for (int b = 0; b < 8; b++) CF(ngu_REF.x.bone[b].r[i][j], x->bone[b].r[i][j], "bone");
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) CF(ngu_REF.v.proj.r[i][j], v->proj.r[i][j], "proj");
    for (int k = 0; k < 2; k++) { CF(ngu_REF.v.vp_scale[k], v->vp_scale[k], "vp_scale"); CF(ngu_REF.v.vp_centre[k], v->vp_centre[k], "vp_centre");
        CF(ngu_REF.v.off[k], v->off[k], "offset"); CF(ngu_REF.t.uv_scale[k], t->uv_scale[k], "uv_scale"); CF(ngu_REF.t.uv_off[k], t->uv_off[k], "uv_off"); }
    for (int k = 0; k < 4; k++) CI(ngu_REF.v.scissor[k], v->scissor[k], "scissor");
    for (int i = 0; i < 4; i++) {
        const ngu_lamp *a = &ngu_REF.l.light[i], *b = &l->light[i];
        CI(a->type, b->type, "light.type"); CI(a->comps, b->comps, "light.comps");
        for (int k = 0; k < 3; k++) { CF(a->pos[k], b->pos[k], "light.pos"); CF(a->dir[k], b->dir[k], "light.dir"); CF(a->atten[k], b->atten[k], "light.atten"); }
        CF(a->spot_exp, b->spot_exp, "light.spot_exp"); CF(a->spot_cutoff, b->spot_cutoff, "light.spot_cutoff");
        CI(a->ambient, b->ambient, "light.ambient"); CI(a->diffuse, b->diffuse, "light.diffuse"); CI(a->specular, b->specular, "light.specular");
    }
    CI(ngu_REF.l.emissive, l->emissive, "mat.emissive"); CI(ngu_REF.l.ambient, l->ambient, "mat.ambient"); CI(ngu_REF.l.diffuse, l->diffuse, "mat.diffuse");
    CI(ngu_REF.l.specular, l->specular, "mat.specular"); CI(ngu_REF.l.update, l->update, "mat.update"); CF(ngu_REF.l.spec_pow, l->spec_pow, "mat.spec_pow");
    CI(ngu_REF.l.light_ambient, l->light_ambient, "light_ambient"); CI(ngu_REF.l.light_mode, l->light_mode, "light_mode");
    for (int i = 0; i < 8; i++) { CI(ngu_REF.t.addr[i] & 0x0FFFFFFFu, t->addr[i], "tex.addr"); CI(ngu_REF.t.bw[i], t->bw[i], "tex.bw"); CI(ngu_REF.t.w[i], t->w[i], "tex.w"); CI(ngu_REF.t.h[i], t->h[i], "tex.h"); }
    CI(ngu_REF.t.format, t->format, "tex.format"); CI(ngu_REF.t.swizzle, t->swizzle, "tex.swizzle"); CI(ngu_REF.t.levels, t->levels, "tex.levels");
    CI(ngu_REF.t.func, t->func, "tex.func"); CI(ngu_REF.t.alpha, t->alpha, "tex.alpha"); CI(ngu_REF.t.dbl, t->dbl, "tex.dbl"); CI(ngu_REF.t.env, t->env, "tex.env");
    CI(ngu_REF.t.min_filter, t->min_filter, "tex.min"); CI(ngu_REF.t.mag_filter, t->mag_filter, "tex.mag"); CI(ngu_REF.t.wrap_u, t->wrap_u, "tex.wrap_u"); CI(ngu_REF.t.wrap_v, t->wrap_v, "tex.wrap_v");
    CI(ngu_REF.t.lod_mode, t->lod_mode, "tex.lod_mode"); CF(ngu_REF.t.lod_bias, (float)(int)(t->lod_bias * 16.0f) / 16.0f, "tex.lod_bias");
    CI(ngu_REF.t.map_mode, t->map_mode, "tex.map"); CI(ngu_REF.t.proj_mode, t->proj_mode, "tex.proj"); CI(ngu_REF.t.clut_addr & 0x0FFFFFFFu, t->clut_addr, "clut.addr");
    CI(ngu_REF.t.clut_blocks, t->clut_blocks, "clut.blocks"); CI(ngu_REF.t.clut_format, t->clut_format, "clut.format"); CI(ngu_REF.t.clut_shift, t->clut_shift, "clut.shift");
    CI(ngu_REF.t.clut_mask, t->clut_mask, "clut.mask"); CI(ngu_REF.t.clut_start, t->clut_start, "clut.start");
    CI(ngu_REF.r.enable, r->enable, "enable"); CI(ngu_REF.r.blend_op, r->blend_op, "blend.op"); CI(ngu_REF.r.blend_src, r->blend_src, "blend.src"); CI(ngu_REF.r.blend_dst, r->blend_dst, "blend.dst");
    CI(ngu_REF.r.blend_fix_src, r->blend_fix_src, "blend.fix_src"); CI(ngu_REF.r.blend_fix_dst, r->blend_fix_dst, "blend.fix_dst");
    CI(ngu_REF.r.alpha_func, r->alpha_func, "alpha.func"); CI(ngu_REF.r.alpha_ref, r->alpha_ref, "alpha.ref"); CI(ngu_REF.r.alpha_mask, r->alpha_mask, "alpha.mask");
    CI(ngu_REF.r.depth_func, r->depth_func, "depth.func"); CI(ngu_REF.r.depth_write, r->depth_write, "depth.write");
    CI(ngu_REF.r.stencil_func, r->stencil_func, "stencil.func"); CI(ngu_REF.r.stencil_ref, r->stencil_ref, "stencil.ref"); CI(ngu_REF.r.stencil_mask, r->stencil_mask, "stencil.mask");
    CI(ngu_REF.r.stencil_fail, r->stencil_fail, "stencil.fail"); CI(ngu_REF.r.stencil_zfail, r->stencil_zfail, "stencil.zfail"); CI(ngu_REF.r.stencil_zpass, r->stencil_zpass, "stencil.zpass");
    CI(ngu_REF.r.pixel_mask, r->pixel_mask, "pixel_mask"); CI(ngu_REF.r.front_face, r->front_face, "front_face"); CI(ngu_REF.r.shade_model, r->shade_model, "shade");
    CI(ngu_REF.r.fog_color, r->fog_color, "fog.color"); CF(ngu_REF.r.fog_far, r->fog_far, "fog.far"); CF(ngu_REF.r.fog_dist, r->fog_dist, "fog.dist");
    CI(ngu_REF.r.fbp & 0x0FFFFFFFu, r->fbp & 0x0FFFFFFFu, "fbp"); CI(ngu_REF.r.fbw, r->fbw, "fbw"); CI(ngu_REF.r.psm, r->psm, "psm");
    CI(ngu_REF.r.zbp & 0x0FFFFFFFu, r->zbp & 0x0FFFFFFFu, "zbp"); CI(ngu_REF.r.zbw, r->zbw, "zbw");
}
static void ngu_check_draws(uint32_t fn){
    uint32_t n; const ngu_record *rec = ngu_records(&n);
    if (n < ngu_seen_draws) ngu_seen_draws = 0;   /* a new frame */
    for (; ngu_seen_draws < n; ngu_seen_draws++) {
        const ngu_record *r = &rec[ngu_seen_draws];
        if (r->kind != NGU_REC_DRAW) continue;
        CI(ngu_REF.vtype, r->vtype, "draw.vtype"); CI(ngu_REF.vaddr & 0x0FFFFFFFu, r->vaddr, "draw.vaddr");
        if (r->vtype & 0x1800u) CI(ngu_REF.iaddr & 0x0FFFFFFFu, r->iaddr, "draw.iaddr");
    }
}
/* Commands in [from, to), stepping over the data sceGuGetMemory reserves
 * (BASE then JUMP past it). */
static uint32_t ngu_next(gstate *s, uint32_t a, uint32_t w){
    if (w >> 24 == 0x08) { const uint32_t t = (a & 0xF0000000u) | (s->base << 8 & 0x0F000000u) | (w & 0xFFFFFFu); if (t > a) return t;   /* the list runs in an uncached mirror */ }
    return a + 4;
}
static void ngu_walk(gstate *s, uint32_t from, uint32_t to){
    if (to < from || to - from > 0x10000u) return;
    for (uint32_t a = from; a < to;) { const uint32_t w = psp_read32(a); ngu_apply(s, w); ngu_cnt_words++; a = ngu_next(s, a, w); }
}
/* Words that appeared between two wrapped calls: written by a function the
 * native GU does not route yet. Applied to the reference and counted. */
static void ngu_gap(uint32_t from){
    if (ngu_last_end && from > ngu_last_end && from - ngu_last_end <= 0x10000u)
        for (uint32_t a = ngu_last_end; a < from;) { const uint32_t w = psp_read32(a); ngu_foreign[w >> 24]++; ngu_apply(&ngu_REF, w); a = ngu_next(&ngu_REF, a, w); }
}
void ngu_check_report(void);
void ngu_check_words(uint32_t fn, uint32_t from, uint32_t to){
    if (++ngu_cnt_calls % 200000u == 0) ngu_check_report();
    if (fn == 0x089831CCu) { from = psp_read32(0x08D8BA78u); ngu_last_end = 0; }   /* sceGuStart: the list restarts */
    else ngu_gap(from);
    ngu_walk(&ngu_REF, from, to); if (to > ngu_last_end) ngu_last_end = to;
    ngu_compare(fn); ngu_check_draws(fn);
}
/* Words of a RenderWare writer: the reference only; the native state comes from ngu_rw_*. */
void ngu_rw_words(uint32_t fn, uint32_t from, uint32_t to){
    ngu_walk(&ngu_REF, from, to); if (to > ngu_last_end) ngu_last_end = to;
    ngu_compare(fn); ngu_check_draws(fn);
}
void ngu_check_report(void){
    fprintf(stderr, "NGU CHECK calls=%llu words=%llu ngu_mismatches=%llu\n",
            (unsigned long long)ngu_cnt_calls, (unsigned long long)ngu_cnt_words, (unsigned long long)ngu_cnt_bad);
    for (int c = 0; c < 256; c++) if (ngu_foreign[c]) fprintf(stderr, "NGU FOREIGN cmd=%02X words=%llu\n", c, (unsigned long long)ngu_foreign[c]);
}
