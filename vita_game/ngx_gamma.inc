/* bright (2026-11-05): the brightness curve as one GXM pass (see gamma_native.c).
 *
 * gamma_native.c records an NGU_REC_PROBE with count NGX_GAMMA_PROBE; here, in
 * record order, a quad over the scissor (at most the 480x272 the original's
 * sprites cover) samples the buffer it draws into, pixel for pixel, and writes
 * x * min(3, k^(g-1)), k = x or (one-pass mode) its green: what the original's
 * table gives, its 255 cap being the 3. RGB only: the frame's alpha stays. The
 * scene that drew the frame ends first; GXM runs a context's scenes in order, so
 * like every feedback read since fab49 this one does not wait for the GPU
 * (fbwait.txt "1" brings the wait back). bright2: with the wait the hospital
 * lobby ran at 40 FPS against 59 without the pass, 8-10 ms a frame in Finish.
 *
 * Log: NGX GAMMA ready once; NGX GAMMA g=... when the setting changes; PERF
 * NGX_GAMMA every 300 frames while it runs. */
#define NGX_GAMMA_PROBE 0xFFFFu
static const char ngx_gamma_src[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D src : TEXUNIT0, uniform float4 uG) : COLOR\n"
"{\n"
"  float3 x = tex2D(src, uvf.xy).rgb;\n"
"  float3 k = max(lerp(x, x.ggg, uG.y), 0.0039215689);\n"
"  return float4(x * min(exp2(log2(k) * uG.x), 3.0), 1.0);\n"
"}\n";
static SceGxmFragmentProgram *ngx_gamma_fp;
static const SceGxmProgramParameter *ngx_gamma_ug;
static _Atomic int ngx_gamma_ready;
static uint64_t ngx_gamma_passes, ngx_gamma_rejected, ngx_gamma_wait_us;
static uint32_t ngx_gamma_last;
int sho_gamma_gpu_ready(void){ return atomic_load_explicit(&ngx_gamma_ready, memory_order_acquire) > 0; }
static void ngx_gamma_init(void){
    if (!ngx_vfog_vp) { fprintf(stderr, "NGX GAMMA no vertex program\n"); return; }
    SceGxmProgram *v = ngx_compile("ngx_gamma_v.cg", ngx_vfog_vsrc, 0), *f = ngx_compile("ngx_gamma.cg", ngx_gamma_src, 1);
    SceGxmShaderPatcherId fid;
    if (!v || !f || sceGxmShaderPatcherRegisterProgram(patcher, f, &fid) < 0) { fprintf(stderr, "NGX GAMMA program failed\n"); return; }
    ngx_gamma_ug = sceGxmProgramFindParameterByName(f, "uG");
    SceGxmBlendInfo b; memset(&b, 0, sizeof b);
    b.colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B;
    b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    if (!ngx_gamma_ug || sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, v, &ngx_gamma_fp) < 0) {
        ngx_gamma_fp = NULL; fprintf(stderr, "NGX GAMMA fragment failed\n"); return;
    }
    atomic_store_explicit(&ngx_gamma_ready, 1, memory_order_release);
    fprintf(stderr, "NGX GAMMA ready\n");
}
static void ngx_gamma_draw(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    if (!ngx_gamma_fp || NL.in_shadow || ngx_smap_pass || !r || !v || ngx_vram(r->fbp) != ngx_vram(rec->vaddr)) { ngx_gamma_rejected++; return; }
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, (unsigned)r->psm);
    if (!t || t->bpp != 4u) { ngx_gamma_rejected++; return; }
    int x0 = v->scissor[0], y0 = v->scissor[1], x1 = v->scissor[2] + 1, y1 = v->scissor[3] + 1;
    if (x1 <= x0 || y1 <= y0) { x0 = y0 = 0; x1 = 480; y1 = 272; }
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > 480) x1 = 480; if (y1 > 272) y1 = 272;
    if (x1 <= x0 || y1 <= y0) { ngx_gamma_rejected++; return; }
    const float w = (float)t->w, h = (float)t->h, u0 = (float)x0 / w, u1 = (float)x1 / w, v0 = (float)y0 / h, v1 = (float)y1 / h;
    float *q = ngx_vfog_quad(u0 * 2.0f - 1.0f, 1.0f - v0 * 2.0f, u1 * 2.0f - 1.0f, 1.0f - v1 * 2.0f);
    if (!q) { ngx_gamma_rejected++; return; }
    q[2] = u0; q[3] = v0; q[6] = u1; q[7] = v0; q[10] = u0; q[11] = v1; q[14] = u1; q[15] = v1;
    const uint64_t at = ngx_now();
    ngx_end_scene(); if (!ngx_fb_nowait) sceGxmFinish(ctx); else ngx_feedback_nofinish++;
    ngx_gamma_wait_us += ngx_now() - at;
    ngx_begin(t, r->zbp, 0u);
    if (ngx_cur != t) { ngx_gamma_rejected++; return; }
    float gamma; memcpy(&gamma, &rec->copy[0], 4);
    const float ug[4] = { gamma - 1.0f, rec->copy[1] ? 1.0f : 0.0f, 0, 0 };
    SceGxmTexture tex = t->tex;
    sceGxmTextureSetMinFilter(&tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&tex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_gamma_fp); ngx_vfog_state();
    void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u)); ngx_uset(u, ngx_gamma_ug, 4, ug);
    sceGxmSetFragmentTexture(ctx, 0, &tex);
    sceGxmSetVertexStream(ctx, 0, q);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) < 0) { ngx_gamma_rejected++; return; }
    t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++;
    ngx_gamma_passes++;
    if (rec->copy[0] != ngx_gamma_last) {
        ngx_gamma_last = rec->copy[0];
        fprintf(stderr, "NGX GAMMA g=%.3f one_pass=%u rect=%d,%d,%d,%d frame=%llu\n", (double)gamma, (unsigned)rec->copy[1], x0, y0, x1, y1, (unsigned long long)ngx_stat[7]);
    }
    if (ngx_stat[7] % 300 == 0)
        fprintf(stderr, "PERF NGX_GAMMA frame=%llu passes=%llu rejected=%llu wait_us=%llu\n", (unsigned long long)ngx_stat[7], (unsigned long long)ngx_gamma_passes,
                (unsigned long long)ngx_gamma_rejected, (unsigned long long)ngx_gamma_wait_us);
}
