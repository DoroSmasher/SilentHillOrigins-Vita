/* s1b (Fable, 2026-11-02): the particle subsystem's GXM pass.
 *
 * ptx_native.c builds each ParticleSet's camera-facing quads on the game
 * thread and places an NGU_REC_PTX record (ptx_batch.h) where the game drew
 * the set in its sorted transparent list. Here, at that record:
 *   - its own programs: the quad's GE-space corners through the camera of the
 *     record's view block (the same screen mapping and depth as ngx's world
 *     programs), texture x vertex colour, the scene's fog computed from the
 *     eye depth as ngx's fog does (far, 1/(far-near), colour of the record's
 *     raster block), the scene's ambient light as a tint when lighting was on
 *     (P37: lit effects fade by the ambient light's alpha);
 *   - blending by the effect's mode: 0 alpha, 1 additive (src alpha, one),
 *     3 ONE/ONE (the cloud sprites lit by the flashlight, cloud_native.c),
 *     colour only (the target's alpha is the GE's stencil);
 *   - mode 2, the death smoke (dst - src * a): accumulated into the 512x272
 *     smoke surface of ngx_smoke_half.inc with that file's programs, tested
 *     in the shader against the main depth, and subtracted once after the last
 *     consecutive smoke batch (ngx_smoke_boundary keeps it open across them);
 *   - resident textures: each effect raster is decoded once into the pass's
 *     own GPU pool (keyed by raster, texels, palette and a hash of their bytes
 *     checked on every use) and sampled linearly, clamped;
 *   - vertices in ngx's per-frame GPU scratch (two banks, fenced), one static
 *     quad index list.
 * Depth: tested with the scene's depth function, never written. */
#ifndef SHO_NGX_PTX
#define SHO_NGX_PTX 1
#endif
#include "ptx_batch.h"
static const char ngx_ptx_vsrc[] =
"void main(float3 aPos, float2 aUv, float4 aCol,\n"
"  uniform float4 uM[4], uniform float4 uZ, uniform float4 uScreen, uniform float4 uTarget, uniform float4 uFog, uniform float4 uTint, uniform float4 uUv,\n"
"  out float4 oPos : POSITION, out float4 oCol : COLOR0, out float4 oUv : TEXCOORD0)\n"
"{\n"
"  float4 cp = aPos.x * uM[0] + aPos.y * uM[1] + aPos.z * uM[2] + uM[3];\n"
"  oPos.x = (cp.x * uScreen.x + cp.w * uScreen.z) * uTarget.x - cp.w;\n"
"  oPos.y = cp.w - (cp.y * uScreen.y + cp.w * uScreen.w) * uTarget.y;\n"
"  oPos.z = cp.z * uTarget.z + cp.w * uTarget.w;\n"
"  oPos.w = cp.w;\n"
"  float ez = dot(aPos, uZ.xyz) + uZ.w;\n"
"  float f = uFog.z > 0.5 ? saturate((uFog.x + ez) * uFog.y) : 1.0;\n"
"  oCol = saturate(aCol * uTint);\n"
"  oUv = float4(aUv * uUv.xy, f, 1.0);\n"
"}\n";
static const char ngx_ptx_fsrc[] =
"float4 main(float4 col : COLOR0, float4 uv : TEXCOORD0, uniform sampler2D tx : TEXUNIT0, uniform float4 uFogCol) : COLOR\n"
"{\n"
"  float4 c = tex2D(tx, uv.xy) * col;\n"
"  c.rgb = lerp(uFogCol.rgb, c.rgb, uv.z);\n"
"  return c;\n"
"}\n";
static SceGxmVertexProgram *ngx_ptx_vp;
static SceGxmFragmentProgram *ngx_ptx_fp[3];   /* alpha, additive, ONE/ONE (the cloud sprites) */
#define NGX_PTX_QUADS 1024u
static const SceGxmProgramParameter *ngx_ptx_u[8], *ngx_ptx_ufog;   /* uM uZ uScreen uTarget uFog uTint uUv */
static uint16_t *ngx_ptx_idx;
#define NGX_PTX_POOL (2u << 20)
#define NGX_PTX_TEX 96u
typedef struct { uint32_t raster, addr, clut; int fmt, w, h; uint64_t hash; SceGxmTexture tex; float uv[2]; } ngx_ptx_tex;
static ngx_ptx_tex ngx_ptx_texs[NGX_PTX_TEX]; static unsigned ngx_ptx_ntex;
static uint8_t *ngx_ptx_pool; static uint32_t ngx_ptx_pool_used;
static uint32_t *ngx_ptx_stage; static size_t ngx_ptx_stage_cap;
static struct { uint64_t batches, quads, smoke, imports, reimports, untextured, failed, pool_resets; } NP;
static void ngx_ptx_init(void){
    if (!SHO_NGX_PTX) return;
    SceGxmProgram *v = ngx_compile("ngx_ptx_v.cg", ngx_ptx_vsrc, 0), *fs = ngx_compile("ngx_ptx_f.cg", ngx_ptx_fsrc, 1);
    SceGxmShaderPatcherId vid, fid;
    if (!v || !fs || sceGxmShaderPatcherRegisterProgram(patcher, v, &vid) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, fs, &fid) < 0) { fprintf(stderr, "NGX PTX programs failed\n"); return; }
    static const char *const names[7] = { "uM", "uZ", "uScreen", "uTarget", "uFog", "uTint", "uUv" };
    for (int i = 0; i < 7; i++) if (!(ngx_ptx_u[i] = sceGxmProgramFindParameterByName(v, names[i]))) { fprintf(stderr, "NGX PTX %s missing\n", names[i]); return; }
    ngx_ptx_ufog = sceGxmProgramFindParameterByName(fs, "uFogCol");
    const SceGxmProgramParameter *pp = sceGxmProgramFindParameterByName(v, "aPos"), *pu = sceGxmProgramFindParameterByName(v, "aUv"), *pc = sceGxmProgramFindParameterByName(v, "aCol");
    if (!pp || !pu || !pc || !ngx_ptx_ufog) { fprintf(stderr, "NGX PTX parameters missing\n"); return; }
    const SceGxmVertexAttribute a[3] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(pp) },
                                         { 0, 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(pu) },
                                         { 0, 20, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(pc) } };
    const SceGxmVertexStream st = { sizeof(sho_ptx_vertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vid, a, 3, &st, 1, &ngx_ptx_vp) < 0) { ngx_ptx_vp = NULL; fprintf(stderr, "NGX PTX vertex patch failed\n"); return; }
    for (int m = 0; m < 3; m++) {
        SceGxmBlendInfo b; memset(&b, 0, sizeof b);
        b.colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
        b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        b.colorSrc = b.alphaSrc = m == 2 ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        b.colorDst = b.alphaDst = m ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        if (sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, v, &ngx_ptx_fp[m]) < 0) {
            ngx_ptx_vp = NULL; fprintf(stderr, "NGX PTX fragment patch %d failed\n", m); return; }
    }
    ngx_ptx_idx = alloc_gpu(NGX_PTX_QUADS * 6u * 2u, 0, 0, NULL);
    ngx_ptx_pool = alloc_gpu(NGX_PTX_POOL, 0, 0, NULL);
    if (!ngx_ptx_idx || !ngx_ptx_pool) { ngx_ptx_vp = NULL; fprintf(stderr, "NGX PTX memory failed\n"); return; }
    for (unsigned i = 0; i < NGX_PTX_QUADS; i++) {
        uint16_t *x = ngx_ptx_idx + i * 6u; const uint16_t b = (uint16_t)(i * 4u);
        x[0] = b; x[1] = (uint16_t)(b + 1u); x[2] = (uint16_t)(b + 2u); x[3] = (uint16_t)(b + 2u); x[4] = (uint16_t)(b + 3u); x[5] = b;
    }
    fprintf(stderr, "NGX PTX ready pool=%u\n", (unsigned)NGX_PTX_POOL);
}
/* The batch's texture descriptor as the decoder's state (as ngu_capture_texture). */
static int ngx_ptx_desc(const ngu_texture *tx, psp_tex_state *t, psp_clut_state *c, uint32_t *src_bytes){
    if (!tx->addr[0] || tx->w[0] > 9 || tx->h[0] > 9 || !tx->bw[0] || tx->bw[0] > 1024 || tx->format < 0 || tx->format > 7) return 0;
    const uint32_t address = tx->addr[0] & 0x0FFFFFFFu;
    if ((address & 0x0F000000u) == 0x04000000u) return 0;   /* VRAM: not an effect raster */
    static const unsigned alignment[8] = { 8, 8, 8, 4, 32, 16, 8, 4 }, bits[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    unsigned stride = (tx->bw[0] & 0x7FFu) & ~(alignment[tx->format] - 1u); if (!stride) stride = alignment[tx->format];
    memset(t, 0, sizeof *t);
    t->addr = address; t->stride = stride; t->w = 1 << tx->w[0]; t->h = 1 << tx->h[0]; t->fmt = tx->format; t->swizzled = tx->swizzle;
    t->lv_addr[0] = address; t->lv_stride[0] = stride; t->lv_w[0] = t->w; t->lv_h[0] = t->h;
    *c = (psp_clut_state){ tx->clut_addr, tx->clut_format, tx->clut_shift, tx->clut_mask, tx->clut_start << 4 };
    const unsigned width = stride > (unsigned)t->w ? stride : (unsigned)t->w;
    *src_bytes = width * bits[t->fmt] / 8u * (unsigned)t->h;
    return 1;
}
static uint64_t ngx_ptx_hash(uint32_t a, uint32_t n){   /* FNV over the source bytes (at most 4 KB) */
    const uint8_t *p = a ? psp_mem_ptr(a, n > 4096u ? 4096u : n) : NULL;
    uint64_t h = 1469598103934665603ull;
    if (p) for (uint32_t i = 0, e = n > 4096u ? 4096u : n; i < e; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
static int ngx_ptx_texture(const ngu_texture *tx, uint32_t raster, SceGxmTexture *out, float uv[2]){
    psp_tex_state t; psp_clut_state c; uint32_t sb;
    if (!raster || !ngx_ptx_desc(tx, &t, &c, &sb)) return 0;
    const uint64_t h = ngx_ptx_hash(t.addr, sb) ^ (t.fmt >= 4 && t.fmt <= 7 && c.addr ? ngx_ptx_hash(c.addr, 1024) * 31u : 0);
    ngx_ptx_tex *e = NULL;
    for (unsigned i = 0; i < ngx_ptx_ntex; i++) {
        ngx_ptx_tex *q = &ngx_ptx_texs[i];
        if (q->raster == raster && q->addr == t.addr && q->clut == c.addr && q->fmt == t.fmt && q->w == t.w && q->h == t.h) {
            if (q->hash == h) { *out = q->tex; uv[0] = q->uv[0]; uv[1] = q->uv[1]; return 1; }
            e = q; NP.reimports++; break;   /* the bytes changed: decode again into a new place */
        }
    }
    const size_t need = (size_t)(t.w > (int)t.stride ? t.w : (int)t.stride) * (size_t)t.h + 64u;
    if (ngx_ptx_stage_cap < need) { free(ngx_ptx_stage); ngx_ptx_stage = malloc(need * 4); ngx_ptx_stage_cap = ngx_ptx_stage ? need : 0; if (!ngx_ptx_stage) return 0; }
    int w, hh; size_t padded;
    const size_t n = ngu_decode_texture_image(&t, &c, ngx_ptx_stage, ngx_ptx_stage_cap, &w, &hh, &padded);
    if (!n || w <= 0 || hh <= 0) { NP.failed++; return 0; }
    const uint32_t size = ngx_align((unsigned)(w * hh * 4), 256);
    if (size > NGX_PTX_POOL) { NP.failed++; return 0; }
    if (ngx_ptx_pool_used + size > NGX_PTX_POOL || (!e && ngx_ptx_ntex == NGX_PTX_TEX)) {   /* full: let the GPU finish with the old ones, start over */
        ngx_end_scene(); sceGxmFinish(ctx); ngx_ptx_pool_used = 0; ngx_ptx_ntex = 0; e = NULL; NP.pool_resets++;
    }
    if (!e) e = &ngx_ptx_texs[ngx_ptx_ntex++];
    uint8_t *dst = ngx_ptx_pool + ngx_ptx_pool_used; ngx_ptx_pool_used += size;
    memcpy(dst, ngx_ptx_stage, (size_t)w * (size_t)hh * 4);
    *e = (ngx_ptx_tex){ raster, t.addr, c.addr, t.fmt, t.w, t.h, h };
    const int linear = !(w & 7);
    if ((linear ? sceGxmTextureInitLinear(&e->tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, (unsigned)w, (unsigned)hh, 0)
                : sceGxmTextureInitLinearStrided(&e->tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, (unsigned)w, (unsigned)hh, (unsigned)w * 4)) < 0) { e->raster = 0; NP.failed++; return 0; }
    sceGxmTextureSetMinFilter(&e->tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&e->tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&e->tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&e->tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    e->uv[0] = (float)t.w / (float)w; e->uv[1] = (float)t.h / (float)hh;   /* a decoded image wider than the texture */
    NP.imports++;
    *out = e->tex; uv[0] = e->uv[0]; uv[1] = e->uv[1];
    return 1;
}
/* world (GE space) x view x proj as rows, and the eye-depth row */
static void ngx_ptx_camera(const ngu_view *v, float m[4][4], float z[4]){
    float wv[4][3];
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) wv[i][k] = v->view.r[i][k];
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++)
        m[i][k] = wv[i][0] * v->proj.r[0][k] + wv[i][1] * v->proj.r[1][k] + wv[i][2] * v->proj.r[2][k] + (i == 3 ? v->proj.r[3][k] : 0.0f);
    for (int i = 0; i < 4; i++) z[i] = v->view.r[i][2];
}
static inline const sho_ptx_header *ngx_ptx_header(const ngu_record *rec){
    const uint32_t tb = (sizeof(ngu_texture) + 15u) & ~15u;
    if (!rec->vertex_data || rec->vertex_bytes < tb + sizeof(sho_ptx_header)) return NULL;
    const sho_ptx_header *h = (const sho_ptx_header *)((const uint8_t *)rec->vertex_data + tb);
    if (!h->quads || h->quads > NGX_PTX_QUADS || h->mode > 3 || rec->vertex_bytes < tb + sizeof *h + h->quads * 4u * sizeof(sho_ptx_vertex)) return NULL;
    return h;
}
/* 1: this record is a smoke batch (keeps the smoke surface open). */
static int ngx_ptx_is_smoke(const ngu_record *rec){
    if (rec->kind != NGU_REC_PTX) return 0;
    const sho_ptx_header *h = ngx_ptx_header(rec);
    return h && h->mode == 2;
}
/* Mode 2 into the smoke surface (ngx_smoke_half.inc's programs and state). */
static int ngx_ptx_smoke(const ngu_record *rec, const sho_ptx_header *h, const sho_ptx_vertex *src, int textured, SceGxmTexture *tex, const float uv[2]){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    ngx_depth *zd = NULL;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == (r->zbp & 0x001FFFFFu)) zd = &ngx_depths[i];
    if (!ngx_smoke_fp || !t || !zd || !zd->sampled || t->w != NGX_SMOKE_W || t->h != NGX_SMOKE_H || (NS.open && (NS.t != t || NS.zbp != r->zbp))) { NS.fallbacks++; return 0; }
    const unsigned nv = h->quads * 4u;
    uint8_t *out = ngx_alloc(nv * 28u);
    if (!out) return 0;
    float m[4][4], z[4]; ngx_ptx_camera(v, m, z);
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tz = zs / 65535.0f, tw = zc / 65535.0f, gx = 2.0f / (float)t->w, gy = 2.0f / (float)t->h;
    const float sx = v->vp_scale[0], sy = v->vp_scale[1], ox = v->vp_centre[0] - v->off[0], oy = v->vp_centre[1] - v->off[1];
    for (unsigned i = 0; i < nv; i++) {
        const sho_ptx_vertex *a = &src[i];
        float cp[4];
        for (int k = 0; k < 4; k++) cp[k] = a->x * m[0][k] + a->y * m[1][k] + a->z * m[2][k] + m[3][k];
        const float o[6] = { (cp[0] * sx + cp[3] * ox) * gx - cp[3], cp[3] - (cp[1] * sy + cp[3] * oy) * gy, cp[2] * tz + cp[3] * tw, cp[3], a->u * uv[0], a->v * uv[1] };
        memcpy(out + i * 28u, o, 24); memcpy(out + i * 28u + 24u, &a->colour, 4);
    }
    ngx_end_scene();
    CHECK(sceGxmBeginScene(ctx, 0, ngx_smoke_s.rt, NULL, NULL, NULL, &ngx_smoke_s.cs, NULL));
    sceGxmSetViewport(ctx, NGX_SMOKE_W * 0.5f, NGX_SMOKE_W * 0.5f, NGX_SMOKE_H * 0.5f, -(float)NGX_SMOKE_H * 0.5f, 0.0f, 1.0f);
    ngx_vfog_state();
    if (!NS.open) {   /* S = 0 */
        void *q = ngx_vfog_quad(-1, 1, 1, -1);
        if (q) { sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vspr_clear_fp ? ngx_vspr_clear_fp : ngx_vfog_up_fp);
                 if (!ngx_vspr_clear_fp) sceGxmSetFragmentTexture(ctx, 0, &white_texture);
                 sceGxmSetVertexStream(ctx, 0, q); sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4); }
        NS.open = 1; NS.t = t; NS.zbp = r->zbp; NS.frames++;
    }
    sceGxmSetVertexProgram(ctx, ngx_smoke_vp); sceGxmSetFragmentProgram(ctx, ngx_smoke_fp);
    void *u;
    CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u));
    {   const float k[4] = { 0.5f * (float)t->w * (float)scale / (float)zd->dw, 0.5f * (float)t->h * (float)scale / (float)zd->dh, 0, 0 }; ngx_uset(u, ngx_smoke_uk, 4, k); }
    CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
    {   const int df = r->depth_func; const float uf[4] = { df == 6 || df == 7 ? 1.0f : df == 4 || df == 5 ? -1.0f : 0.0f, 0, 0, 0 }; ngx_uset(u, ngx_smoke_uf, 4, uf); }
    sceGxmSetFragmentTexture(ctx, 0, textured ? tex : &white_texture); sceGxmSetFragmentTexture(ctx, 1, &zd->tex);
    sceGxmSetVertexStream(ctx, 0, out);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_ptx_idx, h->quads * 6u);
    {   unsigned nvx, nf; end125_poll(&nvx, &nf);
        const int slot = end125_reserve(); SceGxmNotification vn = { 0 }, fn = { 0 };
        if (slot >= 0) { vn = (SceGxmNotification){ end125_region + 2 * slot, end125_slots[slot].value }; fn = (SceGxmNotification){ end125_region + 2 * slot + 1, end125_slots[slot].value }; }
        CHECK(sceGxmEndScene(ctx, slot >= 0 ? &vn : NULL, slot >= 0 ? &fn : NULL));
        tl205_publish(t->fbp, -330001, &vn, &fn, ngx_now());
        if (slot >= 0) end125_slots[slot].active = 1;
    }
    NS.records++; NS.verts += nv; NP.smoke++;
    return 1;
}
/* bugsm (ngx_smoke_half.inc): a smoke batch made ready for its smoke surface, as
 * ngx_ptx_smoke draws it (vertices in the frame's GPU scratch). 0: not this path. */
static int ngx_ptx_smoke_prep(const ngu_record *rec, ngx_smoke_batch *b, ngx_target **tp, ngx_depth **zp){
    const sho_ptx_header *h = ngx_ptx_header(rec);
    if (!ngx_ptx_vp || !ngx_smoke_fp || !h || h->mode != 2) return 0;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    if (!r || !v) return 0;
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    ngx_depth *zd = NULL;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == (r->zbp & 0x001FFFFFu)) zd = &ngx_depths[i];
    if (!t || !zd || !zd->sampled || t->w != NGX_SMOKE_W || t->h != NGX_SMOKE_H) return 0;
    SceGxmTexture tex; float uv[2] = { 1, 1 };
    const int textured = ngx_ptx_texture(rec->vertex_data, h->raster, &tex, uv);
    const sho_ptx_vertex *src = (const sho_ptx_vertex *)(h + 1);
    const unsigned nv = h->quads * 4u;
    uint8_t *out = ngx_alloc(nv * 28u);
    if (!out) return 0;
    float m[4][4], z[4]; ngx_ptx_camera(v, m, z);
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tz = zs / 65535.0f, tw = zc / 65535.0f, gx = 2.0f / (float)t->w, gy = 2.0f / (float)t->h;
    const float sx = v->vp_scale[0], sy = v->vp_scale[1], ox = v->vp_centre[0] - v->off[0], oy = v->vp_centre[1] - v->off[1];
    for (unsigned i = 0; i < nv; i++) {
        const sho_ptx_vertex *a = &src[i];
        float cp[4];
        for (int k = 0; k < 4; k++) cp[k] = a->x * m[0][k] + a->y * m[1][k] + a->z * m[2][k] + m[3][k];
        const float o[6] = { (cp[0] * sx + cp[3] * ox) * gx - cp[3], cp[3] - (cp[1] * sy + cp[3] * oy) * gy, cp[2] * tz + cp[3] * tw, cp[3], a->u * uv[0], a->v * uv[1] };
        memcpy(out + i * 28u, o, 24); memcpy(out + i * 28u + 24u, &a->colour, 4);
    }
    const int df = r->depth_func;
    b->verts = out; b->n = h->quads * 6u; b->nv = nv; b->tex = textured ? tex : white_texture; b->textured = (uint8_t)(textured != 0);
    b->uf = df == 6 || df == 7 ? 1.0f : df == 4 || df == 5 ? -1.0f : 0.0f;
    *tp = t; *zp = zd;
    return 1;
}
/* bugsm: what a record between two smoke runs does to the plan: 0 the plan
 * goes on past it, else the stop reason (ngx_smoke_stop). The runs' sums only
 * depend on the depth they are tested against and their own textures. */
static unsigned ngx_smoke_cross(const ngu_record *q, uint32_t zbp){
    switch (q->kind) {
    case NGU_REC_PTX: case NGU_REC_PROBE: return 0;   /* particles test depth only; probes draw no pixel */
    case NGU_REC_LIGHT: return q->vtype == SHO_FLASH293_SHADOW_BEGIN ? 4u : 0u;   /* the light-view pass drops what it contains */
    case NGU_REC_DRAW: case NGU_REC_CLEAR: {
        const ngu_raster *r = q->blk[NGU_BLK_RASTER];
        if (!r) return 5;
        return ngx_ds_need(q) >= 2 && !((r->zbp ^ zbp) & 0x001FFFFFu) ? 6u : 0u; }
    default: return 7;   /* copies, image transfers, calls, native world draws */
    }
}
/* bugsm: at the first smoke run of the frame (the main scene is closed for
 * it anyway): this run and the frame's later runs, up to the surfaces there
 * are, each accumulated into its own surface now, in record order. Every run
 * is still subtracted where it ends (ngx_smoke_boundary/ngx_smoke_close),
 * then inside the open main scene. 1: the plan is drawn and this record is its first. */
static int ngx_smoke_plan(const ngu_record *rec){
    if (!SHO_NGX_SMOKE_PLAN || ngx_smoke_ntiles < 2 || NS.open || !ngx_frame_rec || ngx_bench_frame || SHO_NGX_DEBUG_FAST) return 0;
    if (ngx_loop_ii >= ngx_frame_n || (ngx_sd_active ? ngx_sd_perm[ngx_loop_ii] : ngx_loop_ii) != ngx_record_index || rec != &ngx_frame_rec[ngx_record_index]) return 0;
    ngx_end_scene();   /* the main scene ends here in any case: its depth is read */
    if (NSP.cur < NSP.n) ngx_smoke_orphans += NSP.n - NSP.cur;
    NSP.n = NSP.cur = 0;
    const uint64_t resets = NP.pool_resets;
    unsigned nb = 0, tiles = 0, wstart = 0, stop = 0; int in_win = 0;
    ngx_target *t0 = NULL; ngx_depth *z0 = NULL; uint32_t zbp0 = 0;
    for (uint32_t p = ngx_loop_ii; p < ngx_frame_n; p++) {
        const uint32_t j = ngx_sd_active ? ngx_sd_perm[p] : p;
        const ngu_record *q = &ngx_frame_rec[j];
        if (ngx_ptx_is_smoke(q)) {
            if (!in_win) { if (tiles == ngx_smoke_ntiles) { stop = 1; break; } in_win = 1; wstart = nb; tiles++; }
            ngx_target *t = NULL; ngx_depth *zd = NULL; const ngu_raster *qr = q->blk[NGU_BLK_RASTER];
            if (nb == NGX_SMOKE_PLAN_MAX || !qr || !ngx_ptx_smoke_prep(q, &NSP.b[nb], &t, &zd) || (t0 && (t != t0 || qr->zbp != zbp0))) { nb = wstart; tiles--; stop = 2; break; }
            if (!t0) { t0 = t; z0 = zd; zbp0 = qr->zbp; }
            NSP.b[nb].rec = j; NSP.b[nb].tile = (uint8_t)(tiles - 1u); nb++;
            continue;
        }
        if (ngx_smoke_match(q)) { if (in_win) { nb = wstart; tiles--; } stop = 3; break; }
        in_win = 0;
        if ((stop = ngx_smoke_cross(q, zbp0))) break;
    }
    if (NP.pool_resets != resets || !tiles || !nb || NSP.b[0].rec != ngx_record_index) { NSP.n = NSP.cur = 0; return 0; }   /* a pool reset re-used earlier batches' textures */
    ngx_smoke_stop[stop]++; ngx_smoke_plans++; ngx_smoke_pwin += tiles;
    const float k4[4] = { 0.5f * (float)t0->w * (float)scale / (float)z0->dw, 0.5f * (float)t0->h * (float)scale / (float)z0->dh, 0, 0 };
    for (unsigned k = 0; k < tiles; k++) {
        ngx_vfog_surface *s = &ngx_smoke_sf[k];
        CHECK(sceGxmBeginScene(ctx, 0, s->rt, NULL, NULL, NULL, &s->cs, NULL));
        sceGxmSetViewport(ctx, NGX_SMOKE_W * 0.5f, NGX_SMOKE_W * 0.5f, NGX_SMOKE_H * 0.5f, -(float)NGX_SMOKE_H * 0.5f, 0.0f, 1.0f);
        ngx_vfog_state();
        {   /* S = 0 */
            void *q = ngx_vfog_quad(-1, 1, 1, -1);
            if (q) { sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vspr_clear_fp ? ngx_vspr_clear_fp : ngx_vfog_up_fp);
                     if (!ngx_vspr_clear_fp) sceGxmSetFragmentTexture(ctx, 0, &white_texture);
                     sceGxmSetVertexStream(ctx, 0, q); sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4); }
        }
        sceGxmSetVertexProgram(ctx, ngx_smoke_vp); sceGxmSetFragmentProgram(ctx, ngx_smoke_fp);
        sceGxmSetFragmentTexture(ctx, 1, &z0->tex);
        for (unsigned c = 0; c < nb; c++) {
            const ngx_smoke_batch *b = &NSP.b[c];
            if (b->tile != k) continue;
            void *u;
            CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u)); ngx_uset(u, ngx_smoke_uk, 4, k4);
            CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
            {   const float uf[4] = { b->uf, 0, 0, 0 }; ngx_uset(u, ngx_smoke_uf, 4, uf); }
            sceGxmSetFragmentTexture(ctx, 0, &b->tex);
            sceGxmSetVertexStream(ctx, 0, b->verts);
            sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_ptx_idx, b->n);
            NS.records++; NS.verts += b->nv;
        }
        {   unsigned nvx, nf; end125_poll(&nvx, &nf);
            const int slot = end125_reserve(); SceGxmNotification vn = { 0 }, fn = { 0 };
            if (slot >= 0) { vn = (SceGxmNotification){ end125_region + 2 * slot, end125_slots[slot].value }; fn = (SceGxmNotification){ end125_region + 2 * slot + 1, end125_slots[slot].value }; }
            CHECK(sceGxmEndScene(ctx, slot >= 0 ? &vn : NULL, slot >= 0 ? &fn : NULL));
            tl205_publish(t0->fbp, -330002, &vn, &fn, ngx_now());
            if (slot >= 0) end125_slots[slot].active = 1;
        }
        NS.frames++;
    }
    NSP.n = nb; NSP.cur = 0; NSP.t = t0; NSP.zbp = zbp0;
    return 1;
}
/* bugsm: 1 when this smoke batch is in the frame's plan (drawn already); opens its run. */
static int ngx_smoke_planned(const ngu_record *rec){
    if (NSP.cur >= NSP.n || !ngx_frame_rec || rec < ngx_frame_rec || rec >= ngx_frame_rec + ngx_frame_n) return 0;
    const uint32_t j = (uint32_t)(rec - ngx_frame_rec);
    for (unsigned c = NSP.cur; c < NSP.n; c++) {
        if (NSP.b[c].rec != j) continue;
        const unsigned k = NSP.b[c].tile;
        if (NS.open && (!NS.planned || NS.tile != k)) ngx_smoke_close();   /* a boundary closes runs; not expected */
        if (!NS.open) { NS.open = 1; NS.planned = 1; NS.t = NSP.t; NS.zbp = NSP.zbp; NS.tile = k; }
        if (!NSP.b[c].textured) NP.untextured++;
        NSP.cur = c + 1;
        return 1;
    }
    return 0;
}
/* bugsm: 1 when the plan has this smoke batch (a new plan starts at a run's first batch); 0 the old path draws it */
static int ngx_smoke_take(const ngu_record *rec){
    if (ngx_smoke_planned(rec)) return 1;
    if (NS.open && NS.planned) ngx_smoke_close();
    return !NS.open && ngx_smoke_plan(rec) && ngx_smoke_planned(rec);
}
static void ngx_ptx_draw(const ngu_record *rec){
    const sho_ptx_header *h = ngx_ptx_header(rec);
    if (!ngx_ptx_vp || !h || ngx_smap_pass || NL.in_shadow) return;
    const ngu_texture *tx = rec->vertex_data;
    const sho_ptx_vertex *src = (const sho_ptx_vertex *)(h + 1);
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW]; const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT];
    if (!r || !v) return;
    if (h->mode == 2 && ngx_smoke_take(rec)) { NP.batches++; NP.quads += h->quads; NP.smoke++; return; }   /* bugsm: drawn by the frame's plan */
    SceGxmTexture tex; float uv[2] = { 1, 1 };
    const int textured = ngx_ptx_texture(tx, h->raster, &tex, uv);
    if (!textured) NP.untextured++;
    NP.batches++; NP.quads += h->quads;
    if (h->mode == 2 && ngx_ptx_smoke(rec, h, src, textured, &tex, uv)) return;
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    if (!t) { NP.failed++; return; }
    const unsigned nv = h->quads * 4u;
    void *vb = ngx_alloc(nv * (unsigned)sizeof(sho_ptx_vertex));
    if (!vb) { NP.failed++; return; }
    memcpy(vb, src, nv * sizeof(sho_ptx_vertex));
    ngx_begin(t, r->zbp, 1);   /* fab47f: depth tested, not written; 2 restarted the main scene every frame */
    ngu_raster rr = *r;   /* the scene's depth function; tested, not written; no stencil */
    rr.enable |= 1u << NGU_DEPTH_TEST; rr.enable &= ~(1u << NGU_STENCIL_TEST); rr.depth_write = 0;
    ngx_raster_state(&rr, v);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetVertexProgram(ctx, ngx_ptx_vp); sceGxmSetFragmentProgram(ctx, ngx_ptx_fp[h->mode == 0 ? 0 : h->mode == 3 ? 2 : 1]);
    void *u; CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u));
    float m[4][4], z[4]; ngx_ptx_camera(v, m, z);
    ngx_uset(u, ngx_ptx_u[0], 16, &m[0][0]); ngx_uset(u, ngx_ptx_u[1], 4, z);
    const float scr[4] = { v->vp_scale[0], v->vp_scale[1], v->vp_centre[0] - v->off[0], v->vp_centre[1] - v->off[1] };
    ngx_uset(u, ngx_ptx_u[2], 4, scr);
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tg[4] = { 2.0f / (float)t->w, 2.0f / (float)t->h, zs / 65535.0f, zc / 65535.0f };
    ngx_uset(u, ngx_ptx_u[3], 4, tg);
    const float fog[4] = { r->fog_far, r->fog_dist, (float)(r->enable >> NGU_FOG & 1), 0 };
    ngx_uset(u, ngx_ptx_u[4], 4, fog);
    float tint[4] = { 1, 1, 1, 1 };
    if (l && (r->enable >> NGU_LIGHTING & 1)) {   /* ambient material = vertex colour, emission 0 (the Im3D material): the ambient light, and the lights' ambient terms */
        ngx_rgb(tint, l->light_ambient, (float)(l->light_ambient >> 24) / 255.0f);
        for (int i = 0; i < 4; i++) if (r->enable >> (NGU_LIGHT0 + i) & 1) { float a[4]; ngx_rgb(a, l->light[i].ambient, 1); for (int k = 0; k < 3; k++) tint[k] += a[k]; }
    }
    ngx_uset(u, ngx_ptx_u[5], 4, tint);
    const float uvm[4] = { uv[0], uv[1], 0, 0 };
    ngx_uset(u, ngx_ptx_u[6], 4, uvm);
    CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
    float fc[4]; ngx_rgb(fc, r->fog_color, 1); ngx_uset(u, ngx_ptx_ufog, 4, fc);
    sceGxmSetFragmentTexture(ctx, 0, textured ? &tex : &white_texture);
    sceGxmSetVertexStream(ctx, 0, vb);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_ptx_idx, h->quads * 6u) >= 0) {
        t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++; ngx_scene_draws++;
    } else NP.failed++;
}
static void ngx_ptx_report(void){
    if (ngx_stat[7] % 600u) return;
    fprintf(stderr, "PERF NGX_PTX frame=%llu batches=%llu quads=%llu smoke=%llu imports=%llu reimports=%llu resident=%u pool=%u untextured=%llu failed=%llu pool_resets=%llu\n",
            (unsigned long long)ngx_stat[7], (unsigned long long)NP.batches, (unsigned long long)NP.quads, (unsigned long long)NP.smoke,
            (unsigned long long)NP.imports, (unsigned long long)NP.reimports, ngx_ptx_ntex, (unsigned)ngx_ptx_pool_used,
            (unsigned long long)NP.untextured, (unsigned long long)NP.failed, (unsigned long long)NP.pool_resets);
    NP.batches = NP.quads = NP.smoke = NP.untextured = NP.failed = 0;
}
