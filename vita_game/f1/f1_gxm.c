/* F1 GXM mapping (stage E5): state, program keys, shader sources, uniforms and
 * their C evaluation. See f1_gxm.h. */
#include "f1_gxm.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef F1G_UNIFORMS_ONLY   /* E5b: f1_gxm_uniforms.c compiles only the part below the sources (the renderer has the rest) */
static const char *const g_refuse[F1G_REFUSE_COUNT] = { "ok", "skin_source (CPU-skinned stream: old path)", "morph (delta-morph weights: old path)",
    "runtime_texture (render-target / runtime texture: old path)", "bones (more than 8 bone slots)", "weights (more than 8 weights)", "draw refused by f1_draw" };
const char *f1_gxm_refuse_name(unsigned code){ return code < F1G_REFUSE_COUNT ? g_refuse[code] : "?"; }

static int has_attr(const f1_mesh *m, unsigned a){ return m->attr[a].type != F1_AT_NONE; }
uint16_t f1_gxm_vkey(const f1_draw *d, const f1_mesh *m){
    const unsigned fl = F1_VARIANT_FLAGS(d->variant), lm = F1_VARIANT_LM(d->variant);
    unsigned k = 0;
    if (F1_VARIANT_VX(d->variant) == F1_VX_SKIN_GPU) k |= F1G_VK_SKIN;
    if ((lm == F1_LM_LIT || lm == F1_LM_PRELIT_LIT) && has_attr(m, F1_VA_NORMAL)) k |= F1G_VK_LAMPS;
    if ((fl & F1_VF_VALPHA) && has_attr(m, F1_VA_COLOUR)) k |= F1G_VK_VCOL;
    if (fl & F1_VF_UVXFORM) k |= F1G_VK_UVX;
    if (fl & F1_VF_FOG) k |= F1G_VK_FOG;
    if ((fl & F1_VF_TEXTURE) && has_attr(m, F1_VA_UV)) k |= F1G_VK_TEX;
    return (uint16_t)k;
}
uint16_t f1_gxm_fkey(const f1_draw *d){
    const unsigned fl = F1_VARIANT_FLAGS(d->variant);
    unsigned k = 0;
    if (fl & F1_VF_TEXTURE) k |= F1G_FK_TEX;
    if (fl & F1_VF_REPLACE) k |= F1G_FK_REPLACE;
    if (fl & F1_VF_FOG) k |= F1G_FK_FOG;
    if (d->atest != F1_AT_OFF && !d->opaque) k |= (d->atest == F1_AT_GEQUAL ? 2u : 1u) << F1G_FK_DISCARD_SHIFT;
    if (d->blend == F1_BL_CONST) k |= F1G_FK_CONST;
    return (uint16_t)k;
}

int f1_gxm_map(const f1_draw *d, const f1_mesh *m, f1_gxm_state *o){
    memset(o, 0, sizeof *o);
    unsigned bl = d->blend;
    if (d->opaque && (bl == F1_BL_ALPHA || bl == F1_BL_ONE_ZERO)) bl = F1_BL_OFF;   /* truly opaque: no blending (f1_draw.h) */
    if (bl == F1_BL_CONST && d->const_alpha == 0) bl = F1_BL_KEEP;                 /* constant alpha 0 keeps colour and alpha: depth-only program */
    o->color_mask = F1G_MASK_ALL;
    switch (bl) {
    case F1_BL_OFF: case F1_BL_ONE_ZERO: o->bi = F1G_BI_NONE; break;
    case F1_BL_KEEP: o->bi = F1G_BI_DEPTH_ONLY; o->color_mask = F1G_MASK_NONE; break;
    case F1_BL_ADD: o->bi = F1G_BI_ADD; o->blend_on = 1; o->color_func = F1G_FUNC_ADD; o->color_src = F1G_FACTOR_SRC_ALPHA; o->color_dst = F1G_FACTOR_ONE; break;
    case F1_BL_SUB: o->bi = F1G_BI_REVSUB; o->blend_on = 1; o->color_func = F1G_FUNC_REVERSE_SUBTRACT; o->color_src = F1G_FACTOR_SRC_ALPHA; o->color_dst = F1G_FACTOR_ONE; break;
    default: /* ALPHA, CONST */
        o->bi = F1G_BI_ALPHA; o->blend_on = 1; o->color_func = F1G_FUNC_ADD; o->color_src = F1G_FACTOR_SRC_ALPHA; o->color_dst = F1G_FACTOR_ONE_MINUS_SRC_ALPHA; break;
    }
    if (o->blend_on) { o->alpha_func = o->color_func; o->alpha_src = o->color_src; o->alpha_dst = o->color_dst; }
    else { o->color_func = o->alpha_func = F1G_FUNC_NONE; o->color_src = o->alpha_src = F1G_FACTOR_ONE; o->color_dst = o->alpha_dst = F1G_FACTOR_ZERO; }
    o->depth_func = F1G_DEPTH_GREATER_EQUAL; o->depth_write = d->zwrite;
    o->cull = d->cull == F1_CULL_BACK ? F1G_CULL_CW : F1G_CULL_NONE;
    o->min_filter = o->mag_filter = d->filter == F1_FILTER_LINEAR ? F1G_FILTER_LINEAR : F1G_FILTER_POINT;
    o->addr_u = d->wrap_u == F1_WRAP_CLAMP ? F1G_ADDR_CLAMP : F1G_ADDR_REPEAT;   /* RW mirror: the GE has none and repeats (the game's look) */
    o->addr_v = d->wrap_v == F1_WRAP_CLAMP ? F1G_ADDR_CLAMP : F1G_ADDR_REPEAT;
    o->fkey = f1_gxm_fkey(d); o->vkey = f1_gxm_vkey(d, m);
    o->textured = (o->fkey & F1G_FK_TEX) != 0; o->replace = (o->fkey & F1G_FK_REPLACE) != 0; o->fog = (o->fkey & F1G_FK_FOG) != 0;
    o->discard = (uint8_t)(o->fkey >> F1G_FK_DISCARD_SHIFT & 3u); o->aref = o->discard ? d->aref : 0;
    o->const_alpha_on = bl == F1_BL_CONST; o->const_alpha = o->const_alpha_on ? d->const_alpha : 0;
    if (!o->const_alpha_on) o->fkey &= (uint16_t)~F1G_FK_CONST;
    if (d->refuse) return F1G_REFUSE_DRAW;
    if (F1_VARIANT_VX(d->variant) == F1_VX_MORPH) return F1G_REFUSE_MORPH;
    if (m->skin == F1_SKIN_SOURCE || F1_VARIANT_VX(d->variant) == F1_VX_SKIN_CPU) return F1G_REFUSE_SKIN_SOURCE;
    if (o->textured && !d->tex) return F1G_REFUSE_RUNTIME_TEXTURE;
    if (has_attr(m, F1_VA_WEIGHT) && m->attr[F1_VA_WEIGHT].comps > 8) return F1G_REFUSE_WEIGHTS;
    return F1G_OK;
}

unsigned f1_gxm_attr_format(unsigned t){
    switch (t) { case F1_AT_U8: return F1G_ATTR_U8; case F1_AT_S8: return F1G_ATTR_S8; case F1_AT_U16: return F1G_ATTR_U16; case F1_AT_S16: return F1G_ATTR_S16;
                 case F1_AT_U8N4: return F1G_ATTR_U8N; default: return F1G_ATTR_F32; }
}

/* ---- names ------------------------------------------------------------------------ */
void f1_gxm_vkey_name(uint16_t k, char *b, unsigned cap){
    snprintf(b, cap, "v%02X:%s%s%s%s%s%s", k, k & F1G_VK_SKIN ? "skin" : "static", k & F1G_VK_LAMPS ? ".lamps" : "", k & F1G_VK_VCOL ? ".vcol" : "",
             k & F1G_VK_UVX ? ".uvx" : "", k & F1G_VK_FOG ? ".fog" : "", k & F1G_VK_TEX ? ".tex" : "");
}
void f1_gxm_fkey_name(uint16_t k, char *b, unsigned cap){
    static const char *const dn[4] = { "", ".gt", ".ge", ".?" };
    snprintf(b, cap, "f%02X:%s%s%s%s%s", k, k & F1G_FK_TEX ? "tex" : "col", k & F1G_FK_REPLACE ? ".replace" : "", k & F1G_FK_FOG ? ".fog" : "",
             dn[k >> F1G_FK_DISCARD_SHIFT & 3u], k & F1G_FK_CONST ? ".const" : "");
}

/* ---- sources -------------------------------------------------------------------------- */
/* The programs compute exactly f1_gxm_eval_vertex below (and the fragment
 * lines of the stand's evaluation); a change here changes both. */
static const char g_vbody[] =
"struct VOut { float4 pos : POSITION; float4 col : COLOR0; float4 tf : TEXCOORD0; };\n"
"float3 m43(float3 v, float4 r0, float4 r1, float4 r2, float4 r3, float w){ return v.x * r0.xyz + v.y * r1.xyz + v.z * r2.xyz + w * r3.xyz; }\n"
"VOut main(float3 aPos,\n"
"#if F1_LAMPS\n"
"  float3 aNrm,\n"
"#endif\n"
"#if F1_VCOL\n"
"  float4 aCol,\n"
"#endif\n"
"#if F1_TEX\n"
"  float2 aUv,\n"
"#endif\n"
"#if F1_SKIN\n"
"  float4 aW0, float4 aW1,\n"
"#endif\n"
"  uniform float4 uWorld[4], uniform float4 uVP[4], uniform float4 uViewZ, uniform float4 uScreen, uniform float4 uTarget,\n"
"  uniform float4 uScale, uniform float4 uFog, uniform float4 uUv[2], uniform float4 uEmis, uniform float4 uAmbL,\n"
"  uniform float4 uAmb, uniform float4 uDif, uniform float4 uLamp[16], uniform float4 uBone[24], uniform float4 uWMask[2])\n"
"{\n"
"  VOut o;\n"
"  float3 p = aPos * uScale.x;\n"
"#if F1_LAMPS\n"
"  float3 n = aNrm * uScale.z;\n"
"#endif\n"
"#if F1_SKIN\n"
"  float4 w0 = aW0 * uScale.w * uWMask[0], w1 = aW1 * uScale.w * uWMask[1];\n"
"  float w[8] = { w0.x, w0.y, w0.z, w0.w, w1.x, w1.y, w1.z, w1.w };\n"
"  float4 ph = float4(p, 1.0);\n"
"  float3 sp = float3(0.0, 0.0, 0.0);\n"
"#if F1_LAMPS\n"
"  float4 nh = float4(n, 0.0); float3 sn = float3(0.0, 0.0, 0.0);\n"
"#endif\n"
"  for (int s = 0; s < 8; s++) {\n"
"    float4 c0 = uBone[3 * s], c1 = uBone[3 * s + 1], c2 = uBone[3 * s + 2];\n"
"    sp += w[s] * float3(dot(ph, c0), dot(ph, c1), dot(ph, c2));\n"
"#if F1_LAMPS\n"
"    sn += w[s] * float3(dot(nh, c0), dot(nh, c1), dot(nh, c2));\n"
"#endif\n"
"  }\n"
"  p = sp;\n"
"#if F1_LAMPS\n"
"  n = sn;\n"
"#endif\n"
"#endif\n"
"  float3 wp = m43(p, uWorld[0], uWorld[1], uWorld[2], uWorld[3], 1.0);\n"
"  float4 cp = wp.x * uVP[0] + wp.y * uVP[1] + wp.z * uVP[2] + uVP[3];\n"
"  o.pos.x = (cp.x * uScreen.x + cp.w * uScreen.z) * uTarget.x - cp.w;\n"
"  o.pos.y = cp.w - (cp.y * uScreen.y + cp.w * uScreen.w) * uTarget.y;\n"
"  o.pos.z = cp.z * uTarget.z + cp.w * uTarget.w;\n"
"  o.pos.w = cp.w;\n"
"#if F1_VCOL\n"
"  float4 A = uEmis.w > 0.5 ? aCol : uAmb;\n"
"#else\n"
"  float4 A = uAmb;\n"
"#endif\n"
"  float4 c = float4(uEmis.rgb + uAmbL.rgb * A.rgb, uAmbL.a * A.a);\n"
"#if F1_LAMPS\n"
"  float3 wn = m43(n, uWorld[0], uWorld[1], uWorld[2], uWorld[3], 0.0);\n"
"  float nl = dot(wn, wn); wn = nl > 0.0 ? wn * rsqrt(nl) : float3(0.0, 0.0, 0.0);\n"
"  for (int i = 0; i < 4; i++) {\n"
"    float4 lp = uLamp[4 * i], ld = uLamp[4 * i + 1], la = uLamp[4 * i + 2], lc = uLamp[4 * i + 3];\n"
"    if (lc.w > 0.5) {\n"
"      float3 L; float att = 1.0, spot = 1.0;\n"
"      float q = dot(ld.xyz, ld.xyz);\n"
"      if (lp.w < 0.5) { L = q > 0.0 ? -ld.xyz * rsqrt(q) : float3(0.0, 0.0, 0.0); }\n"
"      else {\n"
"        float3 dv = lp.xyz - wp; float dd = length(dv);\n"
"        L = dd > 0.0 ? dv / dd : dv;\n"
"        float den = la.x + la.y * dd + la.z * dd * dd;\n"
"        att = 1.0 / max(den, 0.000001);\n"
"        if (lp.w > 1.5) {\n"
"          float dl = q > 0.0 ? sqrt(q) : 1.0;\n"
"          float cs = -dot(L, ld.xyz) / dl;\n"
"          spot = cs >= ld.w ? (la.w > 0.0 ? pow(max(cs, 0.0), la.w) : 1.0) : 0.0;\n"
"        }\n"
"      }\n"
"      c.rgb += att * spot * max(dot(wn, L), 0.0) * lc.rgb * uDif.rgb;\n"
"    }\n"
"  }\n"
"#endif\n"
"  o.col = saturate(c);\n"
"  float ez = dot(wp, uViewZ.xyz) + uViewZ.w;\n"
"#if F1_FOG\n"
"  float fogf = saturate((uFog.x + ez) * uFog.y);\n"
"#else\n"
"  float fogf = 1.0;\n"
"#endif\n"
"#if F1_TEX\n"
"  float3 uv1 = float3(aUv * uScale.y, 1.0);\n"
"#if F1_UVX\n"
"  o.tf = float4(dot(uv1, uUv[0].xyz), dot(uv1, uUv[1].xyz), fogf, 1.0);\n"
"#else\n"
"  o.tf = float4(uv1.xy, fogf, 1.0);\n"
"#endif\n"
"#else\n"
"  o.tf = float4(0.0, 0.0, fogf, 1.0);\n"
"#endif\n"
"  return o;\n"
"}\n";

static const char g_fbody[] =
"float4 main(float4 col : COLOR0, float4 tf : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uFogCol, uniform float4 uAlpha) : COLOR\n"
"{\n"
"  float4 c = col;\n"
"#if F1_TEX\n"
"  float4 t = tex2D(tex, tf.xy);\n"
"#if F1_REPLACE\n"
"  c = t;\n"
"  if (uAlpha.z > 0.5) c.rgb *= saturate(col.rgb);\n"   /* f1d3: the dark lamp scene shades the replaced world by its lit vertex colour */
"#else\n"
"  c = col * t;\n"
"#endif\n"
"#endif\n"
"#if F1_DISCARD == 1\n"
"  if (floor(c.a * 255.0 + 0.5) <= uAlpha.x) discard;\n"
"#elif F1_DISCARD == 2\n"
"  if (floor(c.a * 255.0 + 0.5) < uAlpha.x) discard;\n"
"#endif\n"
"#if F1_FOG\n"
"  c.rgb = lerp(uFogCol.rgb, c.rgb, tf.z);\n"
"#endif\n"
"#if F1_CONST\n"
"  c.a = uAlpha.y;\n"
"#endif\n"
"  return saturate(c);\n"
"}\n";

unsigned f1_gxm_vertex_source(uint16_t k, char *buf, unsigned cap){
    const int n = snprintf(buf, cap, "/* F1 vertex program %02X */\n#define F1_SKIN %u\n#define F1_LAMPS %u\n#define F1_VCOL %u\n#define F1_UVX %u\n#define F1_FOG %u\n#define F1_TEX %u\n%s",
                           k, !!(k & F1G_VK_SKIN), !!(k & F1G_VK_LAMPS), !!(k & F1G_VK_VCOL), !!(k & F1G_VK_UVX), !!(k & F1G_VK_FOG), !!(k & F1G_VK_TEX), g_vbody);
    return n > 0 && (unsigned)n < cap ? (unsigned)n : 0u;
}
unsigned f1_gxm_fragment_source(uint16_t k, char *buf, unsigned cap){
    const int n = snprintf(buf, cap, "/* F1 fragment program %02X */\n#define F1_TEX %u\n#define F1_REPLACE %u\n#define F1_FOG %u\n#define F1_DISCARD %u\n#define F1_CONST %u\n%s",
                           k, !!(k & F1G_FK_TEX), !!(k & F1G_FK_REPLACE), !!(k & F1G_FK_FOG), k >> F1G_FK_DISCARD_SHIFT & 3u, !!(k & F1G_FK_CONST), g_fbody);
    return n > 0 && (unsigned)n < cap ? (unsigned)n : 0u;
}

/* ---- the program set (from the stand: f1_replay e5 over every recording; E5b: + 0x0D03, the
 * subtractive list entry (mode 3) with alpha test that F1 builds for DH_1_Room's fire, drawn by
 * the game outside F1's passes, so e5 never paired it; the shadow comparison found it) -------- */
const uint16_t f1_gxm_vkeys[] = { 0x05, 0x20, 0x24, 0x25, 0x28, 0x44, 0x45, 0x48, 0x4C, 0x58, 0x5C, 0x64, 0x65, 0x68, 0x6C, 0x6D, 0x78 };
const unsigned f1_gxm_nvkeys = sizeof f1_gxm_vkeys / sizeof f1_gxm_vkeys[0];
const uint16_t f1_gxm_fprogs[] = { 0x0101, 0x0102, 0x0103, 0x0104, 0x0400, 0x0500, 0x0501, 0x0502, 0x0700, 0x0804, 0x0901, 0x0902, 0x0903, 0x0904,
                                   0x0D00, 0x0D01, 0x0D02, 0x0D03, 0x0F00, 0x1004, 0x1104, 0x2101, 0x3001, 0x3101 };
const unsigned f1_gxm_nfprogs = sizeof f1_gxm_fprogs / sizeof f1_gxm_fprogs[0];
int f1_gxm_vkey_known(uint16_t k){ for (unsigned i = 0; i < f1_gxm_nvkeys; i++) if (f1_gxm_vkeys[i] == k) return 1; return 0; }
int f1_gxm_fprog_known(uint16_t k, unsigned bi){ for (unsigned i = 0; i < f1_gxm_nfprogs; i++) if (f1_gxm_fprogs[i] == (uint16_t)(k << 8 | bi)) return 1; return 0; }

#endif   /* F1G_UNIFORMS_ONLY */

#ifndef F1G_SOURCES_ONLY
/* bone slots the mesh's weights address (the runs flattened) */
static unsigned bone_slots(const f1_mesh *m, const f1_model *md){
    unsigned n = 0;
    for (uint32_t r = m->bone_run_first; md && r < (uint32_t)m->bone_run_first + m->bone_runs && r < md->skin.run_count; r++) n += md->skin.runs[r][1];
    return n;
}

/* ---- uniforms ---------------------------------------------------------------------------- */
static void set4(float *u, unsigned slot, float a, float b, float c, float d){ u[4 * slot] = a; u[4 * slot + 1] = b; u[4 * slot + 2] = c; u[4 * slot + 3] = d; }
int f1_gxm_uniforms(const f1_scene *s, const f1_passes *p, const f1_draw *d, const f1_mesh *m, const f1_model *md,
                    const f1_gxm_frame *fr, const float *sector_rgba, float *vu, float *fu){
    memset(vu, 0, F1G_VU_FLOATS * sizeof *vu); memset(fu, 0, F1G_FU_FLOATS * sizeof *fu);
    const f1_pass *ps = &p->pass[d->pass];
    if (ps->view >= s->nview) return -1;
    const f1_view *v = &s->view[ps->view];
    /* world, origin-relative to the pass's view */
    float W[12];
    if (d->inst >= 0) {
        const f1_instance *x = &s->inst[d->inst]; const f1_view *iv = &s->view[x->view];
        memcpy(W, x->world, sizeof W);
        for (unsigned k = 0; k < 3; k++) W[9 + k] = (float)((double)x->world[9 + k] + iv->origin[k] - v->origin[k]);
    } else { const float I[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, -v->origin[0], -v->origin[1], -v->origin[2] }; memcpy(W, I, sizeof W); }
    for (unsigned r = 0; r < 4; r++) set4(vu, F1G_VU_WORLD + r, W[3 * r], W[3 * r + 1], W[3 * r + 2], 0);
    /* view x projection (rows) */
    for (unsigned r = 0; r < 4; r++) {
        const float a = v->view[3 * r], b = v->view[3 * r + 1], c = v->view[3 * r + 2], w = r == 3 ? 1.0f : 0.0f;
        for (unsigned col = 0; col < 4; col++) vu[4 * (F1G_VU_VP + r) + col] = a * v->proj[col] + b * v->proj[4 + col] + c * v->proj[8 + col] + w * v->proj[12 + col];
    }
    set4(vu, F1G_VU_VIEWZ, v->view[2], v->view[5], v->view[8], v->view[11]);
    set4(vu, F1G_VU_SCREEN, (float)v->viewport[2] * 0.5f, -(float)v->viewport[3] * 0.5f, (float)v->viewport[0] + (float)v->viewport[2] * 0.5f, (float)v->viewport[1] + (float)v->viewport[3] * 0.5f);
    float zs = (fr->depth_near + fr->depth_far) * 0.5f - fr->depth_near, zc = (fr->depth_near + fr->depth_far) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    set4(vu, F1G_VU_TARGET, 2.0f / fr->target_w, 2.0f / fr->target_h, zs / 65535.0f, zc / 65535.0f);
    set4(vu, F1G_VU_SCALE, m->attr[F1_VA_POS].scale, m->attr[F1_VA_UV].type ? m->attr[F1_VA_UV].scale : 1.0f, m->attr[F1_VA_NORMAL].type ? m->attr[F1_VA_NORMAL].scale : 1.0f,
         m->attr[F1_VA_WEIGHT].type ? m->attr[F1_VA_WEIGHT].scale : 1.0f);
    const float fl = v->fog_end - v->fog_start;
    set4(vu, F1G_VU_FOG, v->fog_end, fl != 0.0f ? 1.0f / fl : 0.0f, 0, 0);
    set4(vu, F1G_VU_UV, d->uv[0], d->uv[2], d->uv[4], 0); set4(vu, F1G_VU_UV + 1, d->uv[1], d->uv[3], d->uv[5], 0);
    /* lighting: f1_light_eval (the reference the stand checked in E4) */
    f1_light_eval le;
    if (d->inst >= 0) { const f1_instance *x = &s->inst[d->inst]; f1_light_eval_from(&le, s, x, &s->mat[d->mat], &s->lset[x->light_set], v->origin); }
    else {
        f1_material_state ms0; memset(&ms0, 0, sizeof ms0);
        uint32_t rgba = 0xFFFFFFFFu;
        if (sector_rgba) rgba = (uint32_t)(sector_rgba[0] * 255.0f + 0.5f) | (uint32_t)(sector_rgba[1] * 255.0f + 0.5f) << 8 | (uint32_t)(sector_rgba[2] * 255.0f + 0.5f) << 16 | (uint32_t)(sector_rgba[3] * 255.0f + 0.5f) << 24;
        ms0.rgba = rgba; ms0.vertex_colour = m->attr[F1_VA_COLOUR].type != F1_AT_NONE;
        f1_light_set ls0; memset(&ls0, 0, sizeof ls0);
        f1_light_eval_from(&le, s, NULL, &ms0, &ls0, v->origin);
    }
    set4(vu, F1G_VU_EMIS, le.emissive[0], le.emissive[1], le.emissive[2], le.vertex_ambient ? 1.0f : 0.0f);
    set4(vu, F1G_VU_AMBL, le.ambient_light[0], le.ambient_light[1], le.ambient_light[2], le.ambient_light[3]);
    set4(vu, F1G_VU_AMB, le.ambient[0], le.ambient[1], le.ambient[2], le.ambient[3]);
    set4(vu, F1G_VU_DIF, le.diffuse[0], le.diffuse[1], le.diffuse[2], le.diffuse[3]);
    for (unsigned i = 0; i < le.nlamp && i < 4; i++) {
        const f1_lamp *l = &le.lamp[i];
        const float type = l->type == F1_LAMP_DIRECTIONAL ? 0.0f : l->type == F1_LAMP_SPOT ? 2.0f : 1.0f;
        set4(vu, F1G_VU_LAMP + 4 * i, l->pos[0], l->pos[1], l->pos[2], type);
        set4(vu, F1G_VU_LAMP + 4 * i + 1, l->dir[0], l->dir[1], l->dir[2], l->cos_cutoff);
        set4(vu, F1G_VU_LAMP + 4 * i + 2, l->att[0], l->att[1], l->att[2], l->exponent);
        set4(vu, F1G_VU_LAMP + 4 * i + 3, l->colour[0], l->colour[1], l->colour[2], 1.0f);
    }
    /* bone slots: weight index s -> palette entry of the s-th bone of the mesh's runs */
    if (m->skin == F1_SKIN_GPU && d->inst >= 0 && md) {
        const f1_instance *x = &s->inst[d->inst];
        if (x->palette_first == ~0u) return -1;
        if (bone_slots(m, md) > 8u) return -2;
        unsigned slot = 0;
        for (uint32_t ru = m->bone_run_first; ru < (uint32_t)m->bone_run_first + m->bone_runs && ru < md->skin.run_count; ru++)
            for (uint32_t b = md->skin.runs[ru][0]; b < (uint32_t)md->skin.runs[ru][0] + md->skin.runs[ru][1] && slot < 8u; b++, slot++) {
                const float *pal = s->palette[x->palette_first + b];
                for (unsigned c = 0; c < 3; c++) set4(vu, F1G_VU_BONE + 3 * slot + c, pal[c], pal[3 + c], pal[6 + c], pal[9 + c]);
            }
        const unsigned nw = m->attr[F1_VA_WEIGHT].type ? m->attr[F1_VA_WEIGHT].comps : 0;
        for (unsigned k = 0; k < 8; k++) vu[4 * F1G_VU_WMASK + k] = k < nw ? 1.0f : 0.0f;
    }
    set4(fu, 0, v->fog_colour[0], v->fog_colour[1], v->fog_colour[2], 1.0f);
    set4(fu, 1, (float)d->aref, (float)d->const_alpha / 255.0f, 0, 0);
    return 0;
}

/* ---- evaluation ---------------------------------------------------------------------------- */
/* an attribute as GXM hands it to the program (integers not normalised, U8N / 255) */
static double attr_raw(const uint8_t *v, const f1_vattr *a, unsigned c){
    const uint8_t *p = v + a->offset;
    switch (a->type) {
    case F1_AT_U8: return (double)p[c];
    case F1_AT_S8: return (double)(int8_t)p[c];
    case F1_AT_U16: { uint16_t x; memcpy(&x, p + 2 * c, 2); return (double)x; }
    case F1_AT_S16: { int16_t x; memcpy(&x, p + 2 * c, 2); return (double)x; }
    case F1_AT_F32: { float x; memcpy(&x, p + 4 * c, 4); return (double)x; }
    case F1_AT_U8N4: return (double)p[c] / 255.0;
    default: return 0.0;
    }
}
static double clampd(double x){ return x < 0 ? 0 : x > 1 ? 1 : x; }
void f1_gxm_eval_vertex(uint16_t k, const float *u, const f1_mesh *m, const uint8_t *vx, f1_gxm_vout *o){
    memset(o, 0, sizeof *o);
#define U(slot, c) ((double)u[4 * (slot) + (c)])
    double p[3], n[3] = { 0, 0, 0 };
    for (unsigned c = 0; c < 3; c++) p[c] = attr_raw(vx, &m->attr[F1_VA_POS], c) * U(F1G_VU_SCALE, 0);
    const int lamps = (k & F1G_VK_LAMPS) != 0;
    if (lamps) for (unsigned c = 0; c < 3; c++) n[c] = attr_raw(vx, &m->attr[F1_VA_NORMAL], c) * U(F1G_VU_SCALE, 2);
    if (k & F1G_VK_SKIN) {
        double w[8] = { 0 }, sp[3] = { 0, 0, 0 }, sn[3] = { 0, 0, 0 };
        const unsigned nw = m->attr[F1_VA_WEIGHT].comps;
        for (unsigned s = 0; s < 8; s++) w[s] = (s < nw && s < 8 ? attr_raw(vx, &m->attr[F1_VA_WEIGHT], s) : 0.0) * U(F1G_VU_SCALE, 3) * U(F1G_VU_WMASK + s / 4, s % 4);
        for (unsigned s = 0; s < 8; s++)
            for (unsigned c = 0; c < 3; c++) {
                const unsigned b = F1G_VU_BONE + 3 * s + c;
                sp[c] += w[s] * (p[0] * U(b, 0) + p[1] * U(b, 1) + p[2] * U(b, 2) + U(b, 3));
                if (lamps) sn[c] += w[s] * (n[0] * U(b, 0) + n[1] * U(b, 1) + n[2] * U(b, 2));
            }
        memcpy(p, sp, sizeof p); if (lamps) memcpy(n, sn, sizeof n);
    }
    double wp[3];
    for (unsigned c = 0; c < 3; c++) wp[c] = p[0] * U(F1G_VU_WORLD, c) + p[1] * U(F1G_VU_WORLD + 1, c) + p[2] * U(F1G_VU_WORLD + 2, c) + U(F1G_VU_WORLD + 3, c);
    double cp[4];
    for (unsigned c = 0; c < 4; c++) cp[c] = wp[0] * U(F1G_VU_VP, c) + wp[1] * U(F1G_VU_VP + 1, c) + wp[2] * U(F1G_VU_VP + 2, c) + U(F1G_VU_VP + 3, c);
    o->x = (cp[0] * U(F1G_VU_SCREEN, 0) + cp[3] * U(F1G_VU_SCREEN, 2)) * U(F1G_VU_TARGET, 0) - cp[3];
    o->y = cp[3] - (cp[1] * U(F1G_VU_SCREEN, 1) + cp[3] * U(F1G_VU_SCREEN, 3)) * U(F1G_VU_TARGET, 1);
    o->z = cp[2] * U(F1G_VU_TARGET, 2) + cp[3] * U(F1G_VU_TARGET, 3);
    o->w = cp[3];
    if (o->w != 0) {
        o->sx = (o->x / o->w + 1.0) / U(F1G_VU_TARGET, 0); o->sy = (1.0 - o->y / o->w) / U(F1G_VU_TARGET, 1);   /* target pixels */
        o->depth = o->z / o->w * 65535.0;
    }
    double A[4];
    const int vcol = (k & F1G_VK_VCOL) && U(F1G_VU_EMIS, 3) > 0.5;
    for (unsigned c = 0; c < 4; c++) A[c] = vcol ? attr_raw(vx, &m->attr[F1_VA_COLOUR], c) : U(F1G_VU_AMB, c);
    double col[4];
    for (unsigned c = 0; c < 3; c++) col[c] = U(F1G_VU_EMIS, c) + U(F1G_VU_AMBL, c) * A[c];
    col[3] = U(F1G_VU_AMBL, 3) * A[3];
    if (lamps) {
        double wn[3];
        for (unsigned c = 0; c < 3; c++) wn[c] = n[0] * U(F1G_VU_WORLD, c) + n[1] * U(F1G_VU_WORLD + 1, c) + n[2] * U(F1G_VU_WORLD + 2, c);
        const double nl = wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2];
        for (unsigned c = 0; c < 3; c++) wn[c] = nl > 0 ? wn[c] / sqrt(nl) : 0.0;
        for (unsigned i = 0; i < 4; i++) {
            const unsigned L0 = F1G_VU_LAMP + 4 * i;
            if (U(L0 + 3, 3) <= 0.5) continue;
            double L[3], att = 1, spot = 1;
            const double q = U(L0 + 1, 0) * U(L0 + 1, 0) + U(L0 + 1, 1) * U(L0 + 1, 1) + U(L0 + 1, 2) * U(L0 + 1, 2);
            if (U(L0, 3) < 0.5) for (unsigned c = 0; c < 3; c++) L[c] = q > 0 ? -U(L0 + 1, c) / sqrt(q) : 0.0;
            else {
                double dv[3]; for (unsigned c = 0; c < 3; c++) dv[c] = U(L0, c) - wp[c];
                const double dd = sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
                for (unsigned c = 0; c < 3; c++) L[c] = dd > 0 ? dv[c] / dd : dv[c];
                const double den = U(L0 + 2, 0) + U(L0 + 2, 1) * dd + U(L0 + 2, 2) * dd * dd;
                att = 1.0 / (den > 1e-6 ? den : 1e-6);
                if (U(L0, 3) > 1.5) {
                    const double dl = q > 0 ? sqrt(q) : 1.0;
                    const double cs = -(L[0] * U(L0 + 1, 0) + L[1] * U(L0 + 1, 1) + L[2] * U(L0 + 1, 2)) / dl;
                    spot = cs >= U(L0 + 1, 3) ? (U(L0 + 2, 3) > 0 ? pow(cs > 0 ? cs : 0, U(L0 + 2, 3)) : 1.0) : 0.0;
                }
            }
            double dt = wn[0] * L[0] + wn[1] * L[1] + wn[2] * L[2]; if (dt < 0) dt = 0;
            for (unsigned c = 0; c < 3; c++) col[c] += att * spot * dt * U(L0 + 3, c) * U(F1G_VU_DIF, c);
        }
    }
    for (unsigned c = 0; c < 4; c++) o->col[c] = clampd(col[c]);
    const double ez = wp[0] * U(F1G_VU_VIEWZ, 0) + wp[1] * U(F1G_VU_VIEWZ, 1) + wp[2] * U(F1G_VU_VIEWZ, 2) + U(F1G_VU_VIEWZ, 3);
    o->fog = (k & F1G_VK_FOG) ? clampd((U(F1G_VU_FOG, 0) + ez) * U(F1G_VU_FOG, 1)) : 1.0;
    if (k & F1G_VK_TEX) {
        const double uu = attr_raw(vx, &m->attr[F1_VA_UV], 0) * U(F1G_VU_SCALE, 1), vv = attr_raw(vx, &m->attr[F1_VA_UV], 1) * U(F1G_VU_SCALE, 1);
        if (k & F1G_VK_UVX) { o->u = uu * U(F1G_VU_UV, 0) + vv * U(F1G_VU_UV, 1) + U(F1G_VU_UV, 2); o->v = uu * U(F1G_VU_UV + 1, 0) + vv * U(F1G_VU_UV + 1, 1) + U(F1G_VU_UV + 1, 2); }
        else { o->u = uu; o->v = vv; }
    }
#undef U
}
void f1_gxm_eval_fragment(uint16_t k, const float *fu, const double col[4], const double tex[4], double fogf, double out[4]){
    double c[4];
    for (unsigned i = 0; i < 4; i++) c[i] = col[i];
    if (k & F1G_FK_TEX) {
        if (k & F1G_FK_REPLACE) {
            for (unsigned i = 0; i < 4; i++) c[i] = tex[i];
            if (fu[4 + 2] > 0.5f) for (unsigned i = 0; i < 3; i++) c[i] *= clampd(col[i]);
        } else for (unsigned i = 0; i < 4; i++) c[i] = col[i] * tex[i];
    }
    if (k & F1G_FK_FOG) for (unsigned i = 0; i < 3; i++) c[i] = (double)fu[i] + (c[i] - (double)fu[i]) * fogf;
    if (k & F1G_FK_CONST) c[3] = fu[4 + 1];
    for (unsigned i = 0; i < 4; i++) out[i] = clampd(c[i]);
}
#endif   /* F1G_SOURCES_ONLY */
