/* shadow1 (2026-11-05): the softening of a foot shadow as one GXM pass (see
 * shadow_native.c).
 *
 * shadow_native.c records an NGU_REC_PROBE with count NGX_SHS_PROBE after the
 * silhouette's draws; here, in record order, 13 taps of the 128x128 corner of
 * 0404C000 (256x256 GPU pixels at 2x) go into the slot's own 256x256 surface, so
 * the shadow keeps twice the strip's resolution. The game's quad (0886CB40) still
 * names the strip's 64x64 at x=960: ngx_shs_read hands it this surface instead.
 *
 * The taps cover what the game's sprites do: rows and columns 3..124 of the corner,
 * softened by a disc. NGX_SHS_RADIUS is in game pixels, the game's ring was 3.
 * The record ends the silhouette's scene (ngx_ds_scan and ngx_sc_plan stop at it,
 * as they stopped at the strip's draw); GXM runs a context's scenes in order, so
 * no wait (fab49).
 *
 * Log: NGX SHADOW ready once; NGX SHADOW slot=... when a slot's surface is made;
 * PERF NGX_SHADOW every 1024 passes.
 *
 * Chain step D (SHO_FIX_CHAIND): the pass above needs a surface that is not the
 * one it writes, so the silhouette's own scene cannot go without the softening
 * leaving its scene too. The corner's scene was cropped to 256x256 already: moving
 * it alone saves nothing. So:
 *   - a run of records clear + untextured 3D draws + NGX_SHS_PROBE on 0404C000 (the
 *     silhouette; ngx_shq_scan) is executed into the slot's surface. The corner is at
 *     the buffer's origin, so its game pixels are the surface's: the viewport and the
 *     scissor stand, only the target changes (ngx_vertex_uniforms takes uTarget from
 *     ngx_cur). The depth buffer is the one the records name, as before;
 *   - the probe draws nothing; the surface now holds the raw silhouette (ngx_shq_raw);
 *   - the quad reads it through ngx_shq_src: the same 13 taps at the quad's own pixels,
 *     uv remapped to rows and columns 3..124 (ngx_texture). The world's scene does it,
 *     nothing opens for it. The quad's ordinary variants are not used: under the beam
 *     a function-0 draw's colour comes out unchanged (albedo == c, so
 *     min(c + albedo * k, max(c, albedo)) == c), and its alpha is the vertex's 0xFF,
 *     which every alpha test the game sets passes (0886CB40). The texture function,
 *     doubling, fog and FIX are done as ngx_f_src does them for function 0.
 * Whatever does not match (a run of another form, the guest's 088EB674, no surface,
 * no program, shadow_fold.txt "0") keeps shadow1's path; ngx_shq_raw is per slot and
 * follows what was last written, so the two can alternate.
 * Log: NGX SHADOW fold=... once; PERF NGX_SHADOW_FOLD every 1024 runs. */
#define NGX_SHS_FBP 0x0E000000u
#define NGX_SHS_RADIUS 2.0f
static const char ngx_shs_src[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D src : TEXUNIT0, uniform float4 uS) : COLOR\n"
"{\n"
"  float2 c = uvf.xy;\n"
"  float2 r = uS.xy;\n"
"  float3 s = tex2D(src, c).rgb;\n"
"  s += tex2D(src, c + r * float2( 1.0,    0.0  )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.5,    0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.5,    0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2(-1.0,    0.0  )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.5,   -0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.5,   -0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.433,  0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.0,    0.5  )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.433,  0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.433, -0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.0,   -0.5  )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.433, -0.25 )).rgb;\n"
"  return float4(s * 0.076, 1.0);\n"   /* 1/13 of the game's 6 * 0x2A / 255 */
"}\n";
#if SHO_FIX_CHAIND
/* The same taps as ngx_shs_src, of the raw surface, then the quad's function 0.
 * The vertex program's outputs (ngx_v_src): col, uvf (z the fog factor, 1 without fog).
 * uWrap.xy: the radius, see ngx_fragment_uniforms; the other uniforms carry their usual values. */
static const char ngx_shq_src[] =
"float4 main(float4 col : COLOR0, float4 uvf : TEXCOORD0, uniform sampler2D src : TEXUNIT0,\n"
"  uniform float4 uTex, uniform float4 uFogCol, uniform float4 uFix, uniform float4 uWrap) : COLOR\n"
"{\n"
"  float2 c = uvf.xy / uvf.w;\n"
"  float2 r = uWrap.xy;\n"
"  float3 s = tex2D(src, c).rgb;\n"
"  s += tex2D(src, c + r * float2( 1.0,    0.0  )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.5,    0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.5,    0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2(-1.0,    0.0  )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.5,   -0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.5,   -0.866)).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.433,  0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.0,    0.5  )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.433,  0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2(-0.433, -0.25 )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.0,   -0.5  )).rgb;\n"
"  s += tex2D(src, c + r * float2( 0.433, -0.25 )).rgb;\n"
"  float3 o = col.rgb * (s * 0.076);\n"
"  if (uTex.w > 0.5) o *= 2.0;\n"
"  o = lerp(uFogCol.rgb, saturate(o), uvf.z) * uFix.rgb;\n"
"  return saturate(float4(o, col.a));\n"
"}\n";
static int ngx_shq_on;
static uint64_t ngx_shq_runs;
#endif
static SceGxmFragmentProgram *ngx_shs_fp;
static const SceGxmProgramParameter *ngx_shs_us;
static _Atomic int ngx_shs_ready;
static uint64_t ngx_shs_passes, ngx_shs_rejected;
int sho_shadow_gpu_ready(void){ return atomic_load_explicit(&ngx_shs_ready, memory_order_acquire) > 0; }
static void ngx_shs_init(void){
    if (!ngx_vfog_vp) { fprintf(stderr, "NGX SHADOW no vertex program\n"); return; }
    SceGxmProgram *v = ngx_compile("ngx_shadow_v.cg", ngx_vfog_vsrc, 0), *f = ngx_compile("ngx_shadow.cg", ngx_shs_src, 1);
    SceGxmShaderPatcherId fid;
    if (!v || !f || sceGxmShaderPatcherRegisterProgram(patcher, f, &fid) < 0) { fprintf(stderr, "NGX SHADOW program failed\n"); return; }
    ngx_shs_us = sceGxmProgramFindParameterByName(f, "uS");
    if (!ngx_shs_us || sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, v, &ngx_shs_fp) < 0) {
        ngx_shs_fp = NULL; fprintf(stderr, "NGX SHADOW fragment failed\n"); return;
    }
    atomic_store_explicit(&ngx_shs_ready, 1, memory_order_release);
    fprintf(stderr, "NGX SHADOW ready radius=%.1f\n", (double)NGX_SHS_RADIUS);
#if SHO_FIX_CHAIND
    {   /* the program with the quad's blend made here: if any of it fails, shadow1's path stays */
        SceGxmProgram *q = ngx_file_digit("ux0:data/sho_native/shadow_fold.txt", 1) ? ngx_compile("ngx_shadow_q.cg", ngx_shq_src, 1) : NULL;
        if (q && sceGxmShaderPatcherRegisterProgram(patcher, q, &ngx_shq_var.fid) >= 0) {
            ngx_shq_var.key = NGX_V_SHQ; ngx_shq_var.fp = q; ngx_fparams_find(&ngx_shq_var.u, q);
            ngu_raster z; memset(&z, 0, sizeof z);
            z.enable = 1u << NGU_BLEND; z.blend_op = 2; z.blend_src = z.blend_dst = 10; z.blend_fix_src = z.blend_fix_dst = 0xFFFFFFu;
            const unsigned saved = ngx_vkey; const ngx_fparams *saved_fp = ngx_cur_fp;
            ngx_vkey = NGX_V_SHQ; ngx_shq_on = ngx_shq_var.u.uWrap && ngx_fragment(&z); ngx_vkey = saved; ngx_cur_fp = saved_fp;
        }
        fprintf(stderr, "NGX SHADOW fold=%d\n", ngx_shq_on);
    }
#endif
}
#if SHO_FIX_CHAIND
/* The record loop, before record i runs: when i opens a silhouette run, the run goes
 * into the slot's surface until its probe. Everything but the exact form stays as it is. */
static void ngx_shq_scan(const ngu_record *rec, uint32_t ii, uint32_t i, uint32_t n){
    if (!ngx_shq_on || ngx_shq_t || rec[i].kind != NGU_REC_CLEAR || NL.in_shadow || ngx_smap_pass) return;
    const ngu_raster *r0 = rec[i].blk[NGU_BLK_RASTER]; const ngu_view *v0 = rec[i].blk[NGU_BLK_VIEW];
    if (!r0 || !v0 || ngx_vram(r0->fbp) != 0x0404C000u || (r0->fbw ? r0->fbw : 512u) != 512u || r0->psm != 3) return;
    /* a clear of the whole corner, colour and depth: nothing of the surface's last silhouette stays */
    if ((rec[i].vtype & 5u) != 5u || v0->scissor[0] || v0->scissor[1] || v0->scissor[2] < 127 || v0->scissor[3] < 127) return;
    uint32_t j = i + 1u;
    for (; j < n && j - i < 64u; j++) {
        if (ngx_sd_active && (ii + (j - i) >= n || ngx_sd_perm[ii + (j - i)] != j)) return;   /* the loop's order */
        const ngu_record *q = &rec[j];
        if (q->kind == NGU_REC_PROBE && q->count == NGX_SHS_PROBE) break;
        if (q->kind != NGU_REC_DRAW) return;
        const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_view *v = q->blk[NGU_BLK_VIEW];
        if (!r || !v || r->fbp != r0->fbp || r->fbw != r0->fbw || r->psm != r0->psm || r->zbp != r0->zbp) return;
        if ((q->vtype >> 23 & 1) || (r->enable >> NGU_TEXTURE_2D & 1) || v->scissor[0] || v->scissor[1]) return;
    }
    if (j >= n || j - i >= 64u || rec[j].kind != NGU_REC_PROBE) return;
    const unsigned slot = rec[j].vaddr;
    if (slot >= NGX_SHS_SLOTS) return;
    if (!ngx_shs[slot]) {
        ngx_shs[slot] = ngx_new_target(NGX_SHS_FBP + slot * 0x100000u, 128u, 128u, 4u, 128u);
        fprintf(stderr, "NGX SHADOW slot=%u surface=%d frame=%llu\n", slot, ngx_shs[slot] != NULL, (unsigned long long)ngx_stat[7]);
    }
    if (ngx_shs[slot] && ngx_shs[slot]->rt) ngx_shq_t = ngx_shs[slot];
}
#endif
static void ngx_shs_draw(const ngu_record *rec){
    const unsigned slot = rec->vaddr;
#if SHO_FIX_CHAIND
    if (ngx_shq_t) {   /* ngx_shq_scan checked the slot */
        ngx_shq_t = NULL; ngx_shq_raw[slot] = rec->copy[0] ? NGX_SHS_RADIUS : 1.0f;
        if (!(++ngx_shq_runs & 1023u)) fprintf(stderr, "PERF NGX_SHADOW_FOLD frame=%llu runs=%llu plain_passes=%llu\n", (unsigned long long)ngx_stat[7], (unsigned long long)ngx_shq_runs, (unsigned long long)ngx_shs_passes);
        return;
    }
#endif
    ngx_target *src = ngx_find_layout(0x0404C000u, 512u, 4u);
    if (!ngx_shs_fp || NL.in_shadow || ngx_smap_pass || slot >= NGX_SHS_SLOTS || !src || !src->rt) { ngx_shs_rejected++; return; }
    if (!ngx_shs[slot]) {
        ngx_shs[slot] = ngx_new_target(NGX_SHS_FBP + slot * 0x100000u, 128u, 128u, 4u, 128u);
        fprintf(stderr, "NGX SHADOW slot=%u surface=%d frame=%llu\n", slot, ngx_shs[slot] != NULL, (unsigned long long)ngx_stat[7]);
    }
    ngx_target *t = ngx_shs[slot];
    if (!t || !t->rt) { ngx_shs_rejected++; return; }
    float *q = ngx_vfog_quad(-1.0f, 1.0f, 1.0f, -1.0f);
    if (!q) { ngx_shs_rejected++; return; }
    const float w = (float)src->w, h = (float)src->h, u0 = 3.0f / w, u1 = 124.0f / w, v0 = 3.0f / h, v1 = 124.0f / h;
    q[2] = u0; q[3] = v0; q[6] = u1; q[7] = v0; q[10] = u0; q[11] = v1; q[14] = u1; q[15] = v1;
    const SceGxmValidRegion area = { t->w * (unsigned)scale - 1u, t->h * (unsigned)scale - 1u };
    ngx_begin_ex(t, 0u, &area, 0u);
    if (ngx_cur != t) { ngx_shs_rejected++; return; }
#if SHO_FIX_CHAIND
    ngx_shq_raw[slot] = 0.0f;
#endif
    const float radius = rec->copy[0] ? NGX_SHS_RADIUS : 1.0f;   /* a2 == 0: the game's own softening is the narrow one */
    const float us[4] = { radius / w, radius / h, 0, 0 };
    SceGxmTexture tex = src->tex;
    sceGxmTextureSetMinFilter(&tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_shs_fp); ngx_vfog_state();
    void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u)); ngx_uset(u, ngx_shs_us, 4, us);
    sceGxmSetFragmentTexture(ctx, 0, &tex);
    sceGxmSetVertexStream(ctx, 0, q);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) < 0) { ngx_shs_rejected++; return; }
    t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++;
    if (!(++ngx_shs_passes & 1023u))
        fprintf(stderr, "PERF NGX_SHADOW frame=%llu passes=%llu rejected=%llu\n", (unsigned long long)ngx_stat[7], (unsigned long long)ngx_shs_passes, (unsigned long long)ngx_shs_rejected);
}
