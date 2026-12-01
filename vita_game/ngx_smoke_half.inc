/* fab44: the monsters' death smoke at the PSP's own resolution.
 *
 * 088F2838's smoke (fab39d: Im3D triangle lists of camera-facing quads,
 * texture 08AB5780 and others, 0011FF vertices) blends REVERSE_SUBTRACT with
 * source SRC_ALPHA and destination FIX FFFFFF: dst - src * a, each quad on
 * the whole screen, up to ~22 screens a draw; at 2x that is up to ~11 million
 * fragments and the fight frames' GPU spikes. The PSP shows the same look: the effect is the game's, its cost is ours.
 *
 * dst - s1 - s2 - ... clamped at 0 is dst - min(1, s1 + s2 + ...): the
 * quads' order does not matter. So the draws accumulate S = sum(src * a)
 * ONE/ONE into a 512x272 surface (the PSP's resolution: a quarter of the
 * fragments), each fragment depth-tested in its shader against the main
 * scene's depth (DF32, sampled as for the fog), and S is subtracted from the
 * scene once (REVERSE_SUBTRACT ONE/ONE, colour only) after the last
 * consecutive smoke draw. The vertices are transformed on the CPU exactly as
 * ngx's vertex shader does (world x view x proj, uScreen, uTarget, depth
 * range). Gate SHO_NGX_SMOKE_HALF. */
#ifndef SHO_NGX_SMOKE_HALF
#define SHO_NGX_SMOKE_HALF 1
#endif
#define NGX_SMOKE_W 512u   /* the main targets are 512 wide (fbw), as ngx_guest_size makes them */
#define NGX_SMOKE_H 272u
static const char ngx_smoke_vsrc[] =
"void main(float4 aPos, float2 aUv, float4 aCol, uniform float4 uK,\n"
"  out float4 oPos : POSITION, out float4 oCol : COLOR0, out float4 oUv : TEXCOORD0, out float4 oZ : TEXCOORD1)\n"
"{ oPos = aPos; oCol = aCol; oUv = float4(aUv, 0.0, 0.0);\n"
"  oZ = float4((aPos.x + aPos.w) * uK.x, (aPos.w - aPos.y) * uK.y, aPos.z, aPos.w); }\n";
/* uF.x: +1 the smoke must be at or in front of the scene (GEQUAL/GREATER, larger is nearer), -1 the other way, 0 no test */
static const char ngx_smoke_fsrc[] =
"float4 main(float4 col : COLOR0, float4 uv : TEXCOORD0, float4 z : TEXCOORD1, uniform sampler2D tx : TEXUNIT0,\n"
"  uniform sampler2D zt : TEXUNIT1, uniform float4 uF) : COLOR\n"
"{\n"
"  float scene = tex2D(zt, z.xy / z.w).r;\n"
"  if (uF.x * (z.z / z.w - scene) < 0.0) discard;\n"
"  float4 c = tex2D(tx, uv.xy) * col;\n"
"  return float4(c.rgb * c.a, 0.0);\n"
"}\n";
static SceGxmVertexProgram *ngx_smoke_vp;
static SceGxmFragmentProgram *ngx_smoke_fp, *ngx_smoke_sub_fp;
static const SceGxmProgramParameter *ngx_smoke_uk, *ngx_smoke_uf;
/* bugsm (2026-11-03, B13): each smoke run used to end the 2x main scene,
 * draw into the smoke surface and load the main scene again: ~3.4 ms of GPU
 * fragment time per run whatever it drew (mem2 fight, GPU205 frame=9141:
 * main-scene reopenings -310005..-310010 at 3.3-3.5 ms each, 241 smoke
 * scenes a second; GPU busy 1016 of 1037 ms, 23 FPS against 41 before the
 * kill). Now the first smoke run of a frame also accumulates the frame's
 * later runs (ngx_smoke_plan in ngx_ptx.inc), each into its own 512x272
 * surface, while the main scene is closed anyway; every run is still
 * subtracted at its own place in the record order, inside the open main
 * scene: one break a frame. Each run looks the same (same programs, same
 * surface size, same depth: the plan stops at anything that writes that
 * depth). SHO_NGX_SMOKE_PLAN 0 restores the old order. */
#ifndef SHO_NGX_SMOKE_PLAN
#define SHO_NGX_SMOKE_PLAN 1
#endif
#define NGX_SMOKE_TILES 4u
#define NGX_SMOKE_PLAN_MAX 192u
static ngx_vfog_surface ngx_smoke_sf[NGX_SMOKE_TILES];
#define ngx_smoke_s (ngx_smoke_sf[0])
static unsigned ngx_smoke_ntiles;   /* surfaces made at boot */
static uint32_t ngx_loop_ii;        /* the record loop's position (ngx_sd_perm order) */
static struct { int open, planned; unsigned tile; ngx_target *t; uint32_t zbp; uint64_t records, verts, composites, fallbacks, frames; } NS;
typedef struct { void *verts; uint32_t rec; unsigned n, nv; SceGxmTexture tex; float uf; uint8_t tile, textured; } ngx_smoke_batch;
static struct { unsigned n, cur; ngx_target *t; uint32_t zbp; ngx_smoke_batch b[NGX_SMOKE_PLAN_MAX]; } NSP;
/* stop: 0 frame end, 1 surfaces full, 2 batch not ready, 3 Im3D smoke, 4 light-view pass, 5 no raster, 6 depth written, 7 other record kind */
static uint64_t ngx_smoke_plans, ngx_smoke_pwin, ngx_smoke_orphans, ngx_smoke_stop[8];
static void ngx_smoke_init(void){
    if (!SHO_NGX_SMOKE_HALF || !ngx_vfog_vp || !ngx_vfog_up_fp) return;
    SceGxmProgram *v = ngx_compile("ngx_smoke_v.cg", ngx_smoke_vsrc, 0), *fs = ngx_compile("ngx_smoke.cg", ngx_smoke_fsrc, 1);
    SceGxmShaderPatcherId vid, fid;
    if (!v || !fs || sceGxmShaderPatcherRegisterProgram(patcher, v, &vid) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, fs, &fid) < 0) { fprintf(stderr, "NGX SMOKE programs failed\n"); return; }
    const SceGxmProgramParameter *pp = sceGxmProgramFindParameterByName(v, "aPos"), *pu = sceGxmProgramFindParameterByName(v, "aUv"), *pc = sceGxmProgramFindParameterByName(v, "aCol");
    ngx_smoke_uk = sceGxmProgramFindParameterByName(v, "uK"); ngx_smoke_uf = sceGxmProgramFindParameterByName(fs, "uF");
    if (!pp || !pu || !pc || !ngx_smoke_uk || !ngx_smoke_uf) { fprintf(stderr, "NGX SMOKE parameters missing\n"); return; }
    const SceGxmVertexAttribute a[3] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(pp) },
                                         { 0, 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(pu) },
                                         { 0, 24, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(pc) } };
    const SceGxmVertexStream st = { 28, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vid, a, 3, &st, 1, &ngx_smoke_vp) < 0) { ngx_smoke_vp = NULL; fprintf(stderr, "NGX SMOKE vertex patch failed\n"); return; }
    SceGxmBlendInfo b; memset(&b, 0, sizeof b);
    b.colorMask = SCE_GXM_COLOR_MASK_ALL; b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, v, &ngx_smoke_fp) < 0) ngx_smoke_fp = NULL;
    /* the subtraction: the stretch program with dst - src, colour only (the scene's alpha stays) */
    SceGxmBlendInfo sb; memset(&sb, 0, sizeof sb);
    sb.colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
    sb.colorFunc = sb.alphaFunc = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
    sb.colorSrc = sb.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; sb.colorDst = sb.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    SceGxmShaderPatcherId uid;
    SceGxmProgram *up = ngx_compile("ngx_smoke_sub.cg", ngx_vfog_up_src, 1);
    SceGxmProgram *vq = ngx_compile("ngx_vfog_v.cg", ngx_vfog_vsrc, 0);
    if (!up || !vq || sceGxmShaderPatcherRegisterProgram(patcher, up, &uid) < 0 ||
        sceGxmShaderPatcherCreateFragmentProgram(patcher, uid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &sb, vq, &ngx_smoke_sub_fp) < 0) ngx_smoke_sub_fp = NULL;
    if (!ngx_smoke_fp || !ngx_smoke_sub_fp || !ngx_vfog_surface_init(&ngx_smoke_s, NGX_SMOKE_W, NGX_SMOKE_H)) { ngx_smoke_fp = NULL; fprintf(stderr, "NGX SMOKE fragment/surface failed\n"); return; }
    ngx_smoke_ntiles = 1;
    while (SHO_NGX_SMOKE_PLAN && ngx_smoke_ntiles < NGX_SMOKE_TILES && ngx_vfog_surface_init(&ngx_smoke_sf[ngx_smoke_ntiles], NGX_SMOKE_W, NGX_SMOKE_H)) ngx_smoke_ntiles++;
    fprintf(stderr, "NGX SMOKE ready %ux%u surfaces=%u plan=%d\n", NGX_SMOKE_W, NGX_SMOKE_H, ngx_smoke_ntiles, SHO_NGX_SMOKE_PLAN);
}
/* The draws this path takes: the reverse-subtract smoke, 3D, unskinned, float positions and uv, 8888 colour, depth-tested. */
static int ngx_smoke_match(const ngu_record *rec){
    if (!ngx_smoke_fp || rec->kind != NGU_REC_DRAW || ngx_smap_pass || NL.in_shadow || ngx_gdiag || ngx_diag) return 0;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    const uint32_t vt = rec->vtype;
    if (!r || !tx || (vt >> 23 & 1) || (vt >> 14 & 7) || (vt >> 18 & 7) || (vt & 3) != 3 || (vt >> 2 & 7) != 7 || (vt >> 7 & 3) != 3) return 0;
    if (rec->prim < 3 || rec->prim > 5 || !rec->count || !rec->vaddr) return 0;
    const uint32_t en = r->enable;
    return (en >> NGU_BLEND & 1) && (r->blend_op & 7) == 2 && r->blend_src == 2 && r->blend_dst == 10 && (r->blend_fix_dst & 0xFFFFFFu) == 0xFFFFFFu &&
           (en >> NGU_TEXTURE_2D & 1) && tx->addr[0] && tx->func == 0 && tx->alpha && tx->map_mode == 0 && !tx->dbl &&
           (en >> NGU_DEPTH_TEST & 1) && !r->depth_write && !(en >> NGU_STENCIL_TEST & 1) && !(en >> NGU_LIGHTING & 1) && !(en >> NGU_FOG & 1) &&
           r->pixel_mask == 0;
}
/* The accumulated smoke subtracted from the scene; the main scene stays open (with its depth) for what follows. */
static void ngx_smoke_close(void){
    if (!NS.open) return;
    NS.open = 0;
    ngx_target *t = NS.t; const unsigned k = NS.tile < ngx_smoke_ntiles ? NS.tile : 0u; NS.tile = 0; NS.planned = 0;
    float *q = ngx_vfog_quad(-1, 1, 1, -1);
    if (!q) return;
    if (ngx_cur == t && ngx_sc_mode) ngx_end_scene();   /* bugsm: a cropped main scene would cut the full-screen subtraction */
    /* bugsm: the depth mode from the records that follow (ngx_ds_scan), as for every scene;
     * 2 loaded and stored the 960x544 depth again after every run */
    ngx_begin(t, NS.zbp, SHO_NGX_SMOKE_PLAN ? 0u : 2u);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_smoke_sub_fp); ngx_vfog_state();
    sceGxmSetFragmentTexture(ctx, 0, &ngx_smoke_sf[k].tex);
    sceGxmSetVertexStream(ctx, 0, q);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) >= 0) { t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++; }
    NS.composites++;
}
/* bugsm: the end of the frame's records; planned runs never reached are counted */
static void ngx_smoke_frame_end(void){
    ngx_smoke_close();
    if (NSP.cur < NSP.n) ngx_smoke_orphans += NSP.n - NSP.cur;
    NSP.n = NSP.cur = 0;
}
static void ngx_smoke_boundary(const ngu_record *rec){
    if (NS.open && !ngx_smoke_match(rec) && !ngx_ptx_is_smoke(rec)) ngx_smoke_close();   /* s1b: the particle pass's smoke batches accumulate here too */
}
/* 1: drawn into the smoke surface; 0: the normal path draws it. */
static int ngx_smoke_draw(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM];
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    ngx_depth *zd = NULL;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == (r->zbp & 0x001FFFFFu)) zd = &ngx_depths[i];
    if (!t || !x || !v || !zd || !zd->sampled || t->w != NGX_SMOKE_W || t->h != NGX_SMOKE_H || (NS.open && (NS.t != t || NS.zbp != r->zbp))) { NS.fallbacks++; return 0; }
    ngx_vfmt *f = ngx_vformat(rec->vtype);
    if (!f || f->off_p < 0 || f->off_t < 0 || f->off_c < 0) { NS.fallbacks++; return 0; }
    SceGxmTexture tex; float uvmul[4] = { 1, 1, 0, 0 };
    if (!ngx_texture(rec, tx, t, &tex, uvmul)) { NS.fallbacks++; return 0; }
    const unsigned idx = rec->vtype >> 11 & 3, n = rec->count;
    const uint16_t *indices = ngx_seq; unsigned nverts = n;
    if (idx) {
        const unsigned isz = idx == 1 ? 1 : 2;
        const uint8_t *ip = rec->index_data ? ngx_payload(rec->index_data, rec->index_bytes, n * isz, 0) : ngx_game(rec->iaddr, n * isz);
        if (!ip) { NS.fallbacks++; return 0; }
        uint16_t *q = ngx_alloc(n * 2); if (!q) { NS.fallbacks++; return 0; }
        unsigned mx = 0;
        for (unsigned i = 0; i < n; i++) { uint16_t k; if (isz == 2) memcpy(&k, ip + 2 * i, 2); else k = ip[i]; q[i] = k; if (k > mx) mx = k; }
        indices = q; nverts = mx + 1;
    }
    if (nverts > 16384u) { NS.fallbacks++; return 0; }
    const uint8_t *vp = rec->vertex_data && rec->vertex_bytes >= nverts * f->stride ? rec->vertex_data : ngx_game(rec->vaddr, nverts * f->stride);
    uint8_t *out = ngx_alloc(nverts * 28u);
    if (!vp || !out) { NS.fallbacks++; return 0; }
    float m[4][4];   /* world x view x proj, row vectors (as ngx_vertex_uniforms hands them to the shader) */
    {   float wv[4][3];
        for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++)
            wv[i][k] = x->world.r[i][0] * v->view.r[0][k] + x->world.r[i][1] * v->view.r[1][k] + x->world.r[i][2] * v->view.r[2][k] + (i == 3 ? v->view.r[3][k] : 0.0f);
        for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++)
            m[i][k] = wv[i][0] * v->proj.r[0][k] + wv[i][1] * v->proj.r[1][k] + wv[i][2] * v->proj.r[2][k] + (i == 3 ? v->proj.r[3][k] : 0.0f); }
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tz = zs / 65535.0f, tw = zc / 65535.0f, gx = 2.0f / (float)t->w, gy = 2.0f / (float)t->h;
    const float sx = v->vp_scale[0], sy = v->vp_scale[1], ox = v->vp_centre[0] - v->off[0], oy = v->vp_centre[1] - v->off[1];
    const float us = tx->uv_scale[0] * uvmul[0], vs = tx->uv_scale[1] * uvmul[1], uo = tx->uv_off[0] * uvmul[0] + uvmul[2], vo = tx->uv_off[1] * uvmul[1] + uvmul[3];
    for (unsigned i = 0; i < nverts; i++) {
        const uint8_t *a = vp + i * f->stride;
        float p[3], uv[2]; memcpy(p, a + f->off_p, 12); memcpy(uv, a + f->off_t, 8);
        float cp[4];
        for (int k = 0; k < 4; k++) cp[k] = p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k] + m[3][k];
        float o[6] = { (cp[0] * sx + cp[3] * ox) * gx - cp[3], cp[3] - (cp[1] * sy + cp[3] * oy) * gy, cp[2] * tz + cp[3] * tw, cp[3],
                       uv[0] * us + uo, uv[1] * vs + vo };
        memcpy(out + i * 28u, o, 24); memcpy(out + i * 28u + 24u, a + f->off_c, 4);
    }
    /* the main scene ends (its depth is read), the smoke surface takes the draw */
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
    sceGxmSetCullMode(ctx, (r->enable >> NGU_CULL_FACE & 1) ? (r->front_face ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_CW) : SCE_GXM_CULL_NONE);
    sceGxmSetVertexProgram(ctx, ngx_smoke_vp); sceGxmSetFragmentProgram(ctx, ngx_smoke_fp);
    void *u;
    CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u));
    {   const float k[4] = { 0.5f * (float)t->w * (float)scale / (float)zd->dw, 0.5f * (float)t->h * (float)scale / (float)zd->dh, 0, 0 }; ngx_uset(u, ngx_smoke_uk, 4, k); }
    CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
    {   const int df = r->depth_func; const float uf[4] = { df == 6 || df == 7 ? 1.0f : df == 4 || df == 5 ? -1.0f : 0.0f, 0, 0, 0 }; ngx_uset(u, ngx_smoke_uf, 4, uf); }
    sceGxmSetFragmentTexture(ctx, 0, &tex); sceGxmSetFragmentTexture(ctx, 1, &zd->tex);
    sceGxmSetVertexStream(ctx, 0, out);
    sceGxmDraw(ctx, ngx_prim[rec->prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n);
    {   /* its own GPU205 timing, site -330000 */
        unsigned nv, nf; end125_poll(&nv, &nf);
        const int slot = end125_reserve(); SceGxmNotification vn = { 0 }, fn = { 0 };
        if (slot >= 0) { vn = (SceGxmNotification){ end125_region + 2 * slot, end125_slots[slot].value }; fn = (SceGxmNotification){ end125_region + 2 * slot + 1, end125_slots[slot].value }; }
        CHECK(sceGxmEndScene(ctx, slot >= 0 ? &vn : NULL, slot >= 0 ? &fn : NULL));
        tl205_publish(t->fbp, -330000, &vn, &fn, ngx_now());
        if (slot >= 0) end125_slots[slot].active = 1;
    }
    NS.records++; NS.verts += nverts; ngx_stat[0]++;
    return 1;
}
