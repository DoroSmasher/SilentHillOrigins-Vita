/* Claude 310: the native GU's executor (see ngu.h), included in renderer.c for
 * its GXM context, shader patcher, allocator and display buffer.
 *
 * It draws a frame of ngu records with GXM:
 *   - each game draw buffer (an address in the PSP's VRAM, which the game uses
 *     as a handle) is a GXM colour surface and depth/stencil surface at the
 *     render scale;
 *   - vertices and indices stay in the game's own format: a range is copied
 *     into GPU memory once and again only when its bytes change (game memory
 *     is CPU-cached, and the Vita gives user code no cache clean), the vertex
 *     program patched for the game's vertex format;
 *   - transform, skinning, lighting and fog are the vertex shader's; the
 *     texture function, fog colour and alpha test the fragment shader's;
 *     blending, depth and stencil the GPU's own state;
 *   - a texture is decoded to RGBA once per change of its bytes; a draw
 *     buffer sampled as a texture is its surface.
 * Sprites (two corners per rectangle) and 8-bit indices are expanded on the
 * CPU, the only data the GPU cannot take as the game wrote it.
 *
 * SHADOW: the old path still renders and displays; with SELECT + L held the
 * display shows this executor's frame instead (both cost CPU1 time). */
/* fix textures (street, 2026-11-05). Each switch alone; 0 restores the old path.
 * TEX_RING: the texture pool is a ring with per-texture slots, no wipe at 3/4
 *   (streetd6: the one wipe made frame 7994 convert 94 textures again, 74 ms),
 *   and the lookup walks a compact key array (NGX TIME tex p50 2.3 ms).
 * TEX_CHEAP: a new texture is swizzled straight from the game thread's image,
 *   without the staging copy, and the alpha histogram (read only by the GPU3
 *   diagnostic) is taken only with that diagnostic on. */
#define SHO_FIX_TEX_RING 1
#define SHO_FIX_TEX_CHEAP 1
/* cpu/tex (2026-11-06): how ngx_texture reaches a texture it already has. See the
 * block after NGX_RING END. 0 = the walk over the whole table. */
#ifndef SHO_FIX_CPUTEX
#define SHO_FIX_CPUTEX 1
#endif
/* cpu/tex (diagnostic): PERF NGX_TEXCOST every 300 frames */
#ifndef SHO_DIAG_TEXCOST
#define SHO_DIAG_TEXCOST 0
#endif
/* chain step D (ngx_shadow.inc): a foot shadow's silhouette goes straight into the
 * slot's own surface and the game's quad does the 13 taps; no corner on 0404C000,
 * no blur scene. 0 = shadow1's two scenes. */
#ifndef SHO_FIX_CHAIND
#define SHO_FIX_CHAIND 1
#endif
/* cpu/rec (2026-11-06): the render thread's cost per record (near mobs the GPU
 * waits for it, 45-49 us a record in every scene of chain1). SHO_FIX_CPUREC 0 is
 * the old code; 1 turns on every switch below, each can be set alone:
 * INDEX   the largest-index scan reads the CPU copy of the indices, not the
 *         uncached GPU copy (ngx_draw).
 * W1MEMO  W1's every-vertex alpha scan runs once per shared vertex version
 *         (ngx_world_alpha.inc), not once per draw per frame.
 * TIMERS  sceGxmDraw and both uniform reserves are timed (NGX API) and vtx is
 *         timed only on the frames NGX API prints: 8 clock reads less a draw on
 *         nine frames of ten. PERF GPUAPI168 counts a tenth of the calls, vtx
 *         in NGX TIME reads 0 on the other frames. tex and draw stay as they are.
 * LOOKUP  the fragment variant, blend state and vertex format searches through
 *         a memo in front of the same arrays.
 * RGB     byte to float colours from a table holding the same quotients.
 * USET    uniforms stored straight into the default buffer, per parameter only
 *         after the real sceGxmSetUniformDataF was seen to write those exact
 *         words (ngx_ufast_probe); any other parameter keeps the call.
 * STATE   program, depth, stencil, cull and clip calls that repeat the value
 *         already set in this scene are dropped (ngx_gpu3_wrap.inc).
 * SHO_DIAG_RECCOST: stage timers on one draw in 16, PERF NGX_RECCOST per 300 frames. */
#ifndef SHO_FIX_CPUREC
#define SHO_FIX_CPUREC 1
#endif
#ifndef SHO_CPUREC_INDEX
#define SHO_CPUREC_INDEX SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_W1MEMO
#define SHO_CPUREC_W1MEMO SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_TIMERS
#define SHO_CPUREC_TIMERS SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_LOOKUP
#define SHO_CPUREC_LOOKUP SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_RGB
#define SHO_CPUREC_RGB SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_USET
#define SHO_CPUREC_USET SHO_FIX_CPUREC
#endif
#ifndef SHO_CPUREC_STATE
#define SHO_CPUREC_STATE 0
#endif
#ifndef SHO_DIAG_RECCOST
#define SHO_DIAG_RECCOST 0
#endif
#include "ngu.h"
/* P15 (Claude, 2026-10-29): ngx registers and patches its programs with its own
 * shader patcher. The core's (gxm_core.inc, byte-audited against p278) has
 * 256 KB of vertex USSE and 512 KB fragment/buffer: with ngx's variants
 * registration failed after ~40 vertex programs (805B0022, even at boot) and
 * skinned models drew with the generic program. Every use of `patcher` in
 * this file and its includes is ngx_patcher (#undef at the end). */
static SceGxmShaderPatcher *ngx_patcher;
#define patcher ngx_patcher
static unsigned ngx_host_fail;
static void *ngx_host_alloc(void *u, unsigned size){
    (void)u; void *p = malloc(size);
    if (!p && ngx_host_fail++ < 8) fprintf(stderr, "NGX PATCHER host alloc failed size=%u\n", size);
    return p;
}
/* P16: which of the patcher's pools a refused registration ran out of. */
static void ngx_patcher_report(const char *what, uint32_t key, int rc){
    static unsigned n; if (n++ >= 12) return;
    void *probe = malloc(1u << 20); free(probe);
    fprintf(stderr, "NGX PATCHER refused %s %08X rc=%08X host=%u buffer=%u vertex_usse=%u fragment_usse=%u host_fail=%u malloc1M=%d\n", what, (unsigned)key, (unsigned)rc,
        sceGxmShaderPatcherGetHostMemAllocated(ngx_patcher), sceGxmShaderPatcherGetBufferMemAllocated(ngx_patcher),
        sceGxmShaderPatcherGetVertexUsseMemAllocated(ngx_patcher), sceGxmShaderPatcherGetFragmentUsseMemAllocated(ngx_patcher), ngx_host_fail, probe != NULL);
}
static void ngx_patcher_init(void){
    if (ngx_patcher) return;
    SceGxmShaderPatcherParams pp = { 0 }; pp.hostAllocCallback = ngx_host_alloc; pp.hostFreeCallback = host_free;
    pp.bufferMemSize = 16u << 20;   /* P16: skinned+lit variants were refused (805B0022) after ~90 registrations at 2 MB */ pp.bufferMem = alloc_gpu(pp.bufferMemSize, 0, 0, NULL);
    pp.vertexUsseMemSize = 2u << 20; pp.vertexUsseMem = alloc_gpu(pp.vertexUsseMemSize, 0, 1, &pp.vertexUsseOffset);
    pp.fragmentUsseMemSize = 2u << 20; pp.fragmentUsseMem = alloc_gpu(pp.fragmentUsseMemSize, 0, 2, &pp.fragmentUsseOffset);
    const int rc = sceGxmShaderPatcherCreate(&pp, &ngx_patcher);
    fprintf(stderr, "NGX PATCHER rc=%08X buffer=%u vertex_usse=%u fragment_usse=%u\n", (unsigned)rc, pp.bufferMemSize, pp.vertexUsseMemSize, pp.fragmentUsseMemSize);
    CHECK(rc);
}
#include "ngu_region.h"
#include "ngu_fog_alpha.h"
#include "ngx_sprite.h"
#include "ngx_particle_alpha.h"
#include "ngu_debug.h"
#ifndef SHO_NGX_DEBUG_FAST
#define SHO_NGX_DEBUG_FAST 0
#endif
#ifndef SHO_NGX_FOG_SOLID
#define SHO_NGX_FOG_SOLID 1
#endif
/* This scale is local to NGX. Legacy targets/startup retain their baseline. */
#if SHO_NGX_DEBUG_FAST
static const unsigned ngx_render_scale=SHO_NGX_NATIVE_SCALE;
#define scale ngx_render_scale
#endif
#include <psp2/ctrl.h>
#include <math.h>
#include "ngx_output.h"
#include "ngu_texture.h"
#if SHO_CPUREC_TIMERS
/* gpu_api168.h's timer, with the frame's gate read first (it also skips the
 * thread-local read). Macro expansion happens at the use, so every wrapper
 * below takes this one; the old definition comes back at the end of this file. */
static int ngx_cr_api_on = 1;
#pragma push_macro("SHO_GPU168")
#undef SHO_GPU168
#define SHO_GPU168(kind,call) ({ \
 int measure168_=ngx_cr_api_on&&render161_consumer; \
 uint64_t at168_=measure168_?SHO_GPU168_CLOCK():0; \
 int rc168_=(call); \
 if(measure168_){uint64_t dt168_=SHO_GPU168_CLOCK()-at168_; \
  gpu168.calls[kind]++;gpu168.us[kind]+=dt168_; \
  if(dt168_>gpu168.max_us[kind])gpu168.max_us[kind]=dt168_;} \
 rc168_; })
#endif
#include "ngx_gpu3_wrap.inc"   /* gpu3: the GXM state recorder (macros until the end of this file) */
const ngu_record *ngu_ready_records(uint32_t *n);
void ngu_frame_done(void);
extern uint64_t ngu_stats[12];

/* ---- shaders --------------------------------------------------------------- */
static const char ngx_v_src[] =
"#ifdef VV\n"   /* VS1: a variant, the draw's modes fixed at compile time (ngx_vv_key) */
"#define K_COL VV_COL\n"
"#define K_BONES VV_BONES\n"
"#define K_THROUGH VV_THROUGH\n"
"#define K_LIGHT VV_LIGHT\n"
"#define K_LON float4(VV_LON0, VV_LON1, VV_LON2, VV_LON3)\n"
"#define K_LT(l, par) sel4(float4(VV_LT0, VV_LT1, VV_LT2, VV_LT3), l)\n"
"#define K_UPD VV_UPD\n"
"#define K_FOG VV_FOG\n"
"#define K_TGM VV_TGM\n"
"#define K_TGS VV_TGS\n"
"#define K_LH VV_LH\n"
"#else\n"
"#define K_COL uKind.x\n"
"#define K_BONES uKind.y\n"
"#define K_THROUGH uKind.z\n"
"#define K_LIGHT uKind.w\n"
"#define K_LON uLightOn\n"
"#define K_LT(l, par) (par.x)\n"
"#define K_UPD uFog.w\n"
"#define K_FOG uFog.z\n"
"#define K_TGM uTexGen.x\n"
"#define K_TGS uTexGen.y\n"
"#define K_LH 1.0\n"
"#endif\n"
"float sel4(float4 v, int i){ return i == 0 ? v.x : (i == 1 ? v.y : (i == 2 ? v.z : v.w)); }\n"
"struct VOut { float4 pos : POSITION; float4 col : COLOR0; float4 uvf : TEXCOORD0; float4 lh : TEXCOORD1; };\n"
"float4 unpack16(float v, float kind){\n"
"  float r, g, b, a;\n"
"  if (kind < 2.5) { r = fmod(v, 32.0) / 31.0; g = fmod(floor(v / 32.0), 64.0) / 63.0; b = floor(v / 2048.0) / 31.0; a = 1.0; }\n"
"  else if (kind < 3.5) { r = fmod(v, 32.0) / 31.0; g = fmod(floor(v / 32.0), 32.0) / 31.0; b = fmod(floor(v / 1024.0), 32.0) / 31.0; a = floor(v / 32768.0); }\n"
"  else { r = fmod(v, 16.0) / 15.0; g = fmod(floor(v / 16.0), 16.0) / 15.0; b = fmod(floor(v / 256.0), 16.0) / 15.0; a = floor(v / 4096.0) / 15.0; }\n"
"  return float4(r, g, b, a);\n"
"}\n"
"float3 m43(float3 v, float4 r0, float4 r1, float4 r2, float4 r3, float w){ return v.x * r0.xyz + v.y * r1.xyz + v.z * r2.xyz + w * r3.xyz; }\n"
"VOut main(float3 aPos, float4 aCol8, float aCol16, float3 aNrm, float2 aUv, float4 aW0, float4 aW1,\n"
"  uniform float4 uScale,      /* pos, uv, normal, weight scales */\n"
"  uniform float4 uKind,       /* colour kind (0 none, 1 8888, 2 5650, 3 5551, 4 4444), bones, through, lighting */\n"
"  uniform float4 uWorld[4], uniform float4 uView[4], uniform float4 uProj[4], uniform float4 uBone[32],\n"
"  uniform float4 uScreen,     /* vp scale x, y, centre-offset x, y */\n"
"  uniform float4 uTarget,     /* 2/W, 2/H, z scale/65535, z centre/65535 */\n"
"  uniform float4 uUv,         /* u scale, v scale, u offset, v offset (normalised) */\n"
"  uniform float4 uMatAmb, uniform float4 uMatDif, uniform float4 uMatSpec, uniform float4 uMatEmi, uniform float4 uAmbient,\n"
"  uniform float4 uLight[28],  /* per light: pos, dir, atten, amb, dif, spec, (type, comps, spot exp, cutoff) */\n"
"  uniform float4 uLightOn,    /* the four lights' enables */\n"
"  uniform float4 uFog,        /* far, dist, enable, colour update mask */\n"
"  uniform float4 uTexMtx[4],  /* sceGuSetMatrix(GU_TEXTURE) rows */\n"
"  uniform float4 uTexGen,     /* map mode (1: texture matrix), projection source (0 position, 1 uv, 2 unit normal, 3 normal) */\n"
"  uniform float4 uLightVP[4]) /* the flashlight: GE world -> light clip, columns */\n"
"{\n"
"  VOut o; o.lh = float4(0.0, 0.0, 0.0, 0.0);\n"
"  float4 vc = K_COL < 0.5 ? uMatAmb : (K_COL < 1.5 ? aCol8 : unpack16(aCol16, K_COL));\n"
"  if (K_THROUGH > 0.5) {   /* through: screen pixels already */\n"
"    o.pos = float4(aPos.x * uTarget.x - 1.0, 1.0 - aPos.y * uTarget.y, aPos.z * (1.0 / 65535.0), 1.0);\n"
"    o.col = vc; o.uvf = float4(aUv * uUv.xy + uUv.zw, 1.0, 1.0); return o;\n"
"  }\n"
"  float3 p = aPos * uScale.x, n = aNrm * uScale.z;\n"
"  if (K_BONES > 0.5) {   /* skinning */\n"
"    float w[8] = { aW0.x, aW0.y, aW0.z, aW0.w, aW1.x, aW1.y, aW1.z, aW1.w };\n"
"    float3 sp = float3(0, 0, 0), sn = float3(0, 0, 0);\n"
"    for (int i = 0; i < 8; i++) { if (i < K_BONES) { float k = w[i] * uScale.w; int b = i * 4;\n"
"      sp += k * m43(p, uBone[b], uBone[b + 1], uBone[b + 2], uBone[b + 3], 1.0); sn += k * m43(n, uBone[b], uBone[b + 1], uBone[b + 2], uBone[b + 3], 0.0); } }\n"
"    p = sp; n = sn;\n"
"  }\n"
"  float3 wp = m43(p, uWorld[0], uWorld[1], uWorld[2], uWorld[3], 1.0);\n"
"  float3 wn = normalize(m43(n, uWorld[0], uWorld[1], uWorld[2], uWorld[3], 0.0) + float3(0.0, 0.0, 1e-20));\n"
"  float3 ep = m43(wp, uView[0], uView[1], uView[2], uView[3], 1.0);\n"
"  float4 cp = ep.x * uProj[0] + ep.y * uProj[1] + ep.z * uProj[2] + uProj[3];\n"
"  o.pos.x = (cp.x * uScreen.x + cp.w * uScreen.z) * uTarget.x - cp.w;\n"
"  o.pos.y = cp.w - (cp.y * uScreen.y + cp.w * uScreen.w) * uTarget.y;\n"
"  o.pos.z = cp.z * uTarget.z + cp.w * uTarget.w;\n"
"  o.pos.w = cp.w;\n"
"  float4 col = vc;\n"
"  if (K_LIGHT > 0.5) {   /* the GE's lighting model */\n"
"    float4 ma = fmod(K_UPD, 2.0) > 0.5 ? vc : uMatAmb;\n"
"    float4 md = fmod(floor(K_UPD / 2.0), 2.0) > 0.5 ? vc : uMatDif;\n"
"    float3 c = uMatEmi.rgb + uAmbient.rgb * ma.rgb;\n"
"    for (int l = 0; l < 4; l++) { if (sel4(K_LON, l) > 0.5) { int k = l * 7;\n"
"      float4 par = uLight[k + 6]; float3 L; float att = 1.0, spot = 1.0;\n"
"      if (K_LT(l, par) < 0.5) L = normalize(uLight[k].xyz);\n"
"      else { float3 d = uLight[k].xyz - wp; float dl = length(d); L = d / max(dl, 1e-6);\n"
"        att = 1.0 / max(uLight[k + 2].x + uLight[k + 2].y * dl + uLight[k + 2].z * dl * dl, 1e-6);\n"
"        if (K_LT(l, par) > 1.5) { float sd = dot(L, normalize(uLight[k + 1].xyz)); spot = sd >= par.w ? pow(max(sd, 0.0), par.z) : 0.0; } }\n"
"      float nl = max(dot(wn, L), 0.0);\n"
"      c += att * spot * (uLight[k + 3].rgb * ma.rgb + uLight[k + 4].rgb * md.rgb * nl); } }\n"
"    col = float4(saturate(c), ma.a);\n"
"  }\n"
"  float fogf = 1.0;\n"
"  if (K_FOG > 0.5) fogf = saturate((uFog.x + ep.z) * uFog.y);\n"
"  o.col = col; o.uvf = float4(aUv * uScale.y * uUv.xy + uUv.zw, fogf, 1.0);\n"
"  if (K_LH > 0.5) o.lh = wp.x * uLightVP[0] + wp.y * uLightVP[1] + wp.z * uLightVP[2] + uLightVP[3];\n"
"  if (K_TGM > 0.5 && K_TGM < 1.5) {   /* GU_TEXTURE_MATRIX: the matrix on the source row, divided by its third row */\n"
"    float3 src = K_TGS < 0.5 ? p : (K_TGS < 1.5 ? float3(aUv * uScale.y, 0.0) : (K_TGS < 2.5 ? normalize(n + float3(0.0, 0.0, 1e-20)) : n));\n"
"    float3 g = m43(src, uTexMtx[0], uTexMtx[1], uTexMtx[2], uTexMtx[3], 1.0);\n"
"    o.uvf = float4(g.xy * uUv.xy + uUv.zw * g.z, fogf, g.z);\n"
"  }\n"
"  return o;\n"
"}\n";
static const char ngx_f_src[] =
"float4 main(float4 col : COLOR0, float4 uvf : TEXCOORD0, float4 lh : TEXCOORD1, uniform sampler2D tex : TEXUNIT0,\n"
"  uniform float4 uBeam,     /* flashlight: on this draw, lamp on, strength */\n"
"  uniform float4 uTex,      /* enabled, function, rgba, doubling */\n"
"  uniform float4 uEnv, uniform float4 uFogCol,\n"
"  uniform float4 uAlpha,    /* test enabled, function, ref/255 */\n"
"  uniform float4 uFix,      /* the fixed source blend colour (1 unless the source factor is FIX) */\n"
"  uniform float4 uWrap,     /* repeat u, repeat v (strided textures only clamp) */\n"
"  uniform float4 uShadow,   /* 1 light-view pass, 2 beam with shadows; light depth scale/65535; tap offset */\n"
"  uniform sampler2D smap : TEXUNIT1)\n"
"{\n"
"  if (uShadow.x > 0.5 && uShadow.x < 1.5) {   /* the shadow map: light clip depth in two bytes */\n"
"    float d = floor(saturate(lh.z / lh.w * 0.5 + 0.5) * 65535.0 + 0.5); float hi = floor(d / 256.0);\n"
"    return float4((d - hi * 256.0) / 255.0, hi / 255.0, 0.0, 1.0);\n"
"  }\n"
"  float4 c = col;\n"
"  if (uWrap.z > 0.5 && uWrap.z < 1.5) return float4(saturate(col.rgb * 4.0), 1.0);\n"
"  if (uTex.x > 0.5) {\n"
"    float2 uv = uvf.xy / uvf.w;\n"
"    if (uWrap.x > 0.5) uv.x = frac(uv.x);\n"
"    if (uWrap.y > 0.5) uv.y = frac(uv.y);\n"
"    float4 t = tex2D(tex, uv); float f = uTex.y; float tcc = uTex.z;\n"
"    if (uWrap.z > 1.5) return float4(t.rgb, 1.0);\n"
"    float a = tcc > 0.5 ? c.a * t.a : c.a;\n"
"    if (f < 0.5) c = float4(c.rgb * t.rgb, a);\n"
"    else if (f < 1.5) c = float4(tcc > 0.5 ? lerp(c.rgb, t.rgb, t.a) : t.rgb, c.a);\n"
"    else if (f < 2.5) c = float4(lerp(c.rgb, uEnv.rgb, t.rgb), a);\n"
"    else if (f < 3.5) c = float4(t.rgb, tcc > 0.5 ? t.a : c.a);\n"
"    else c = float4(c.rgb + t.rgb, a);\n"
"    if (uTex.w > 0.5) c.rgb *= 2.0;\n"
"  }\n"
"  if (uBeam.x > 0.5) {\n"
"    float3 albedo = c.rgb;\n"
"    if (uTex.x > 0.5 && uTex.y > 2.5 && uTex.y < 3.5) c.rgb *= saturate(col.rgb);\n"
"    if (uBeam.y > 0.5 && lh.w > 0.000001) {\n"
"      float3 lp = lh.xyz / lh.w;\n"
"      float cone = 1.0 - smoothstep(0.40, 1.0, length(lp.xy));\n"
"      if (lp.z >= -1.0 && lp.z <= 1.0 && cone > 0.0) {\n"
"        float vis = 1.0;\n"
"        if (uShadow.x > 1.5) {\n"
"          float2 suv = lp.xy * 0.5 + 0.5; suv.y = 1.0 - suv.y; float2 d = float2(uShadow.z, uShadow.z); float2 tp[4] = { d, -d, float2(d.x, -d.y), float2(-d.x, d.y) };\n"
"          vis = 0.0;\n"
"          for (int k = 0; k < 4; k++) { float2 e = tex2D(smap, suv + tp[k]).rg; float sz = dot(e, float2(255.0, 65280.0)) / 65535.0 * 2.0 - 1.0;\n"
"            vis += (lp.z - sz) * uShadow.y >= -0.0035 ? 0.25 : 0.0; }\n"
"        }\n"
"        float d1 = lh.w - 1.5, beam = saturate(2.0 * cone * vis * (1.0 / (1.0 + 0.05 * lh.w * lh.w) + 1.0 / (1.0 + 0.05 * d1 * d1)) * uBeam.z);\n"
"        c.rgb = min(c.rgb + albedo * float3(0.90, 0.88, 0.80) * beam, max(c.rgb, albedo));\n"
"      }\n"
"    }\n"
"  }\n"
"  c.rgb = lerp(uFogCol.rgb, saturate(c.rgb), uvf.z);\n"
"  if (uAlpha.x > 0.5) {\n"
"    float a = floor(c.a * 255.0 + 0.5), r = uAlpha.z; float f = uAlpha.y; bool ok = true;\n"
"    if (f < 0.5) ok = false; else if (f < 1.5) ok = true; else if (f < 2.5) ok = a == r; else if (f < 3.5) ok = a != r;\n"
"    else if (f < 4.5) ok = a < r; else if (f < 5.5) ok = a <= r; else if (f < 6.5) ok = a > r; else ok = a >= r;\n"
"    if (!ok) discard;\n"
"  }\n"
"  c.rgb *= uFix.rgb;\n"
"  return saturate(c);\n"
"}\n";

/* The variants' source: V_TEX (0 none, 1 + function), V_ALPHA, V_SMAP, V_BEAM, V_SHADOW (ngx_vkey). */
static const char ngx_fv_src[] =
"float4 main(float4 col : COLOR0, float4 uvf : TEXCOORD0, float4 lh : TEXCOORD1, uniform sampler2D tex : TEXUNIT0,\n"
"  uniform float4 uBeam, uniform float4 uTex, uniform float4 uEnv, uniform float4 uFogCol, uniform float4 uAlpha,\n"
"  uniform float4 uFix, uniform float4 uWrap, uniform float4 uShadow, uniform sampler2D smap : TEXUNIT1, uniform sampler2D lcone : TEXUNIT2)\n"
"{\n"
"#if V_SPEC\n"   /* SH1: the draw's texture/fog/blend modes fixed at compile time */
"#define S_WU (V_WU != 0)\n"
"#define S_WV (V_WV != 0)\n"
"#define S_TCC (V_TCC != 0)\n"
"#define S_DBL (V_DBL != 0)\n"
"#define S_FOG (V_FOGL != 0)\n"
"#define S_FIX (V_FIX != 0)\n"
"#else\n"
"#define S_WU (uWrap.x > 0.5)\n"
"#define S_WV (uWrap.y > 0.5)\n"
"#define S_TCC (uTex.z > 0.5)\n"
"#define S_DBL (uTex.w > 0.5)\n"
"#define S_FOG 1\n"
"#define S_FIX 1\n"
"#endif\n"
"#if V_FOG_SOLID\n"
"  return float4(0.0, 0.0, 0.0, uFix.a);\n"
"#else\n"
"#if V_SMAP\n"
"  float d = floor(saturate(lh.z / lh.w * 0.5 + 0.5) * 65535.0 + 0.5); float hi = floor(d / 256.0);\n"
"  return float4((d - hi * 256.0) / 255.0, hi / 255.0, 0.0, 1.0);\n"
"#else\n"
"#if V_H2\n"
"  half4 c = (half4)col;\n"
"#if V_TEX\n"
"#if V_PROJ\n"
"  float2 uv = uvf.xy / uvf.w;\n"
"#else\n"
"  float2 uv = uvf.xy;\n"
"#endif\n"
"  if (S_WU) uv.x = frac(uv.x);\n"
"  if (S_WV) uv.y = frac(uv.y);\n"
"  half4 t = tex2D(tex, uv);\n"
"  half a = S_TCC ? c.a * t.a : c.a;\n"
"#if V_TEX == 1\n"
"  c = half4(c.rgb * t.rgb, a);\n"
"#elif V_TEX == 2\n"
"  c = half4(S_TCC ? lerp(c.rgb, t.rgb, t.a) : t.rgb, c.a);\n"
"#elif V_TEX == 3\n"
"  c = half4(lerp(c.rgb, (half3)uEnv.rgb, t.rgb), a);\n"
"#elif V_TEX == 4\n"
"  c = half4(t.rgb, S_TCC ? t.a : c.a);\n"
"#else\n"
"  c = half4(c.rgb + t.rgb, a);\n"
"#endif\n"
"  if (S_DBL) c.rgb *= 2.0;\n"
"#endif\n"
"#if V_BEAM\n"
"  half3 albedo = c.rgb;\n"
"#if V_TEX == 4\n"
"  c.rgb *= saturate((half3)col.rgb);\n"
"#endif\n"
"#if V_LC\n"   /* LC3: lh.xy is the shadow map uv times w (ngx_lc_vp): the cone from the lcone mask, the taps projected, no divide */
"  float cone = tex2Dproj(lcone, lh.xyw).r;\n"
"  if (uBeam.y > 0.5 && lh.w > 0.000001 && abs(lh.z) <= lh.w && cone > 0.0) {\n"
"    {\n"
"      float vis = 1.0, w = lh.w;\n"
"#if V_SHADOW\n"
"      float dw = uShadow.z * w;\n"
"      const float2 kz = float2(255.0, 65280.0) * (2.0 / 65535.0);\n"
"      float sz = dot(tex2Dproj(smap, float3(lh.x + dw, lh.y + dw, w)).rg, kz) - 1.0;\n"   /* LC3d: what the old program computes: step(-0.0035, float4) compiles as the scalar step of the first tap, its dot with 0.25s takes .x */
"      vis = (lh.z - sz * w) * uShadow.y >= -0.0035 * w ? 0.25 : 0.0;\n"
"#endif\n"
"      float d1 = w - 1.5, ka = 1.0 + 0.05 * w * w, kb = 1.0 + 0.05 * d1 * d1, att = (ka + kb) / (ka * kb);\n"
"      half beam = (half)saturate(2.0 * cone * vis * att * uBeam.z);\n"
"#else\n"
"  if (uBeam.y > 0.5 && lh.w > 0.000001) {\n"
"    float3 lp = lh.xyz / lh.w;\n"
"    float cone = 1.0 - smoothstep(0.40, 1.0, length(lp.xy));\n"
"    if (lp.z >= -1.0 && lp.z <= 1.0 && cone > 0.0) {\n"
"      float vis = 1.0;\n"
"#if V_SHADOW\n"
"      float2 suv = lp.xy * 0.5 + 0.5; suv.y = 1.0 - suv.y; float dd = uShadow.z;\n"
"      const float2 kz = float2(255.0, 65280.0) * (2.0 / 65535.0);\n"
"      float4 sz = float4(dot(tex2D(smap, suv + float2(dd, dd)).rg, kz), dot(tex2D(smap, suv - float2(dd, dd)).rg, kz),\n"
"                         dot(tex2D(smap, suv + float2(dd, -dd)).rg, kz), dot(tex2D(smap, suv + float2(-dd, dd)).rg, kz)) - 1.0;\n"
"      vis = dot(step(-0.0035, (lp.z - sz) * uShadow.y), float4(0.25, 0.25, 0.25, 0.25));\n"
"#endif\n"
"      float d1 = lh.w - 1.5; half beam = (half)saturate(2.0 * cone * vis * (1.0 / (1.0 + 0.05 * lh.w * lh.w) + 1.0 / (1.0 + 0.05 * d1 * d1)) * uBeam.z);\n"
"#endif\n"
"      c.rgb = min(c.rgb + albedo * half3(0.90, 0.88, 0.80) * beam, max(c.rgb, albedo));\n"
"    }\n"
"  }\n"
"#endif\n"
"  c.rgb = S_FOG ? lerp((half3)uFogCol.rgb, saturate(c.rgb), (half)uvf.z) : saturate(c.rgb);\n"
"#if V_ALPHA\n"
"  {\n"
"#if V_ALPHA_GREATER\n"
"    if (!(c.a * 255.0 + 0.5 >= uAlpha.z + 1.0)) discard;\n"
"#else\n"
"    float a8 = floor(c.a * 255.0 + 0.5), r = uAlpha.z; float f = uAlpha.y; bool ok = true;\n"
"    if (f < 0.5) ok = false; else if (f < 1.5) ok = true; else if (f < 2.5) ok = a8 == r; else if (f < 3.5) ok = a8 != r;\n"
"    else if (f < 4.5) ok = a8 < r; else if (f < 5.5) ok = a8 <= r; else if (f < 6.5) ok = a8 > r; else ok = a8 >= r;\n"
"    if (!ok) discard;\n"
"#endif\n"
"  }\n"
"#endif\n"
"  if (S_FIX) c.rgb *= (half3)uFix.rgb;\n"
"  return saturate(c);\n"
"#else\n"
"  float4 c = col;\n"
"#if V_TEX\n"
"  float2 uv = uvf.xy / uvf.w;\n"
"  if (S_WU) uv.x = frac(uv.x);\n"
"  if (S_WV) uv.y = frac(uv.y);\n"
"  float4 t = tex2D(tex, uv); float tcc = S_TCC ? 1.0 : 0.0;\n"
"  float a = tcc > 0.5 ? c.a * t.a : c.a;\n"
"#if V_TEX == 1\n"
"  c = float4(c.rgb * t.rgb, a);\n"
"#elif V_TEX == 2\n"
"  c = float4(tcc > 0.5 ? lerp(c.rgb, t.rgb, t.a) : t.rgb, c.a);\n"
"#elif V_TEX == 3\n"
"  c = float4(lerp(c.rgb, uEnv.rgb, t.rgb), a);\n"
"#elif V_TEX == 4\n"
"  c = float4(t.rgb, tcc > 0.5 ? t.a : c.a);\n"
"#else\n"
"  c = float4(c.rgb + t.rgb, a);\n"
"#endif\n"
"  if (S_DBL) c.rgb *= 2.0;\n"
"#endif\n"
"#if V_BEAM\n"
"  float3 albedo = c.rgb;\n"
"#if V_TEX == 4\n"
"  c.rgb *= saturate(col.rgb);\n"
"#endif\n"
"#if V_LC\n"   /* LC3: lh.xy is the shadow map uv times w (ngx_lc_vp): the cone from the lcone mask, the taps projected, no divide */
"  float cone = tex2Dproj(lcone, lh.xyw).r;\n"
"  if (uBeam.y > 0.5 && lh.w > 0.000001 && abs(lh.z) <= lh.w && cone > 0.0) {\n"
"    {\n"
"      float vis = 1.0, w = lh.w;\n"
"#if V_SHADOW\n"
"      float dw = uShadow.z * w;\n"
"      const float2 kz = float2(255.0, 65280.0) * (2.0 / 65535.0);\n"
"      float sz = dot(tex2Dproj(smap, float3(lh.x + dw, lh.y + dw, w)).rg, kz) - 1.0;\n"   /* LC3d: what the old program computes: step(-0.0035, float4) compiles as the scalar step of the first tap, its dot with 0.25s takes .x */
"      vis = (lh.z - sz * w) * uShadow.y >= -0.0035 * w ? 0.25 : 0.0;\n"
"#endif\n"
"      float d1 = w - 1.5, ka = 1.0 + 0.05 * w * w, kb = 1.0 + 0.05 * d1 * d1, att = (ka + kb) / (ka * kb);\n"
"      float beam = saturate(2.0 * cone * vis * att * uBeam.z);\n"
"#else\n"
"  if (uBeam.y > 0.5 && lh.w > 0.000001) {\n"
"    float3 lp = lh.xyz / lh.w;\n"
"    float cone = 1.0 - smoothstep(0.40, 1.0, length(lp.xy));\n"
"    if (lp.z >= -1.0 && lp.z <= 1.0 && cone > 0.0) {\n"
"      float vis = 1.0;\n"
"#if V_SHADOW\n"
"      float2 suv = lp.xy * 0.5 + 0.5; suv.y = 1.0 - suv.y; float dd = uShadow.z;\n"
"      const float2 kz = float2(255.0, 65280.0) * (2.0 / 65535.0);\n"
"      float4 sz = float4(dot(tex2D(smap, suv + float2(dd, dd)).rg, kz), dot(tex2D(smap, suv - float2(dd, dd)).rg, kz),\n"
"                         dot(tex2D(smap, suv + float2(dd, -dd)).rg, kz), dot(tex2D(smap, suv + float2(-dd, dd)).rg, kz)) - 1.0;\n"
"      vis = dot(step(-0.0035, (lp.z - sz) * uShadow.y), float4(0.25, 0.25, 0.25, 0.25));\n"
"#endif\n"
"      float d1 = lh.w - 1.5, beam = saturate(2.0 * cone * vis * (1.0 / (1.0 + 0.05 * lh.w * lh.w) + 1.0 / (1.0 + 0.05 * d1 * d1)) * uBeam.z);\n"
"#endif\n"
"      c.rgb = min(c.rgb + albedo * float3(0.90, 0.88, 0.80) * beam, max(c.rgb, albedo));\n"
"    }\n"
"  }\n"
"#endif\n"
"  c.rgb = S_FOG ? lerp(uFogCol.rgb, saturate(c.rgb), uvf.z) : saturate(c.rgb);\n"
"#if V_ALPHA\n"
"  {\n"
"#if V_ALPHA_GREATER\n"
"    if (!(c.a * 255.0 + 0.5 >= uAlpha.z + 1.0)) discard;\n"
"#else\n"
"    float a = floor(c.a * 255.0 + 0.5), r = uAlpha.z; float f = uAlpha.y; bool ok = true;\n"
"    if (f < 0.5) ok = false; else if (f < 1.5) ok = true; else if (f < 2.5) ok = a == r; else if (f < 3.5) ok = a != r;\n"
"    else if (f < 4.5) ok = a < r; else if (f < 5.5) ok = a <= r; else if (f < 6.5) ok = a > r; else ok = a >= r;\n"
"    if (!ok) discard;\n"
"#endif\n"
"  }\n"
"#endif\n"
"  if (S_FIX) c.rgb *= uFix.rgb;\n"
"  return saturate(c);\n"
"#endif\n"
"#endif\n"
"#endif\n"
"}\n";

#include "shader_bundle.inc"   /* P14: compiled programs shipped in the eboot (make_shader_bundle.py) */
static SceGxmProgram *sho_bundle_load(uint64_t key){
    for (unsigned i = 0; i < sizeof sho_bundle_index / sizeof *sho_bundle_index; i++) if (sho_bundle_index[i].key == key) {
        const uint32_t n = sho_bundle_index[i].size; SceGxmProgram *p = malloc(n); if (!p) return NULL;
        memcpy(p, sho_bundle_blob + sho_bundle_index[i].offset, n);
        if (sceGxmProgramCheck(p) < 0 || sceGxmProgramGetSize(p) != n) { free(p); return NULL; }
        return p;
    }
    return NULL;
}
/* P18: allow 0 = the shipped bundle or the card cache only. P17 (5 compiles in a
 * fight, each a 72-87 ms frame even on the idle-priority thread): mid-game a
 * missing variant is never compiled; it is listed for the next boot. */
static SceGxmProgram *ngx_compile_ex(const char *name, const char *src, int fragment, int allow);
static SceGxmProgram *ngx_compile(const char *name, const char *src, int fragment){ return ngx_compile_ex(name, src, fragment, 1); }
static uint64_t ngx_compile_skipped;
static SceGxmProgram *ngx_compile_ex(const char *name, const char *src, int fragment, int allow){
    SceShaccCgCompileOptions o; CHECK(sceShaccCgInitializeCompileOptions(&o));
    o.mainSourceFile = name; o.entryFunctionName = "main"; o.targetProfile = fragment ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    o.optimizationLevel = 2; o.useFx = 1;
    const uint64_t key_at = sceKernelGetProcessTimeWide();
    const uint64_t key = sho_shc_key(name, src, strlen(src), &o);
    sho_boot1_key_us += sceKernelGetProcessTimeWide() - key_at;   /* streetd6 */
    SceGxmProgram *hit = sho_bundle_load(key);   /* P15: memory first; an ux0 open costs ~30 ms (P14 boot 12.5 s) */
    if (hit) return hit;
    if ((hit = sho_shc_load(key))) return hit;
    if (!allow) { ngx_compile_skipped++; return NULL; }
    sho_compile_lock(1);
    compiler_input = (SceShaccCgSourceFile){ name, src, (unsigned)strlen(src) };
    SceShaccCgCallbackList cb; sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL); cb.openFile = open_shader;
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&o, &cb, 0);
    if (!out) { sho_compile_lock(0); fprintf(stderr, "NGX SHADER %s: compiler returned no output\n", name); return NULL; }
    for (int i = 0; i < out->diagnosticCount; i++)
        fprintf(stderr, "NGX SHADER %s line %d: %s\n", name, out->diagnostics[i].location ? out->diagnostics[i].location->lineNumber : -1, out->diagnostics[i].message);
    if (!out->programData || !out->programSize) { fprintf(stderr, "NGX SHADER %s: no program (%d diagnostics)\n", name, out->diagnosticCount); sceShaccCgDestroyCompileOutput(out); sho_compile_lock(0); return NULL; }
    SceGxmProgram *p = malloc(out->programSize); memcpy(p, out->programData, out->programSize);
    sceShaccCgDestroyCompileOutput(out);
    sho_compile_lock(0);
    CHECK(sceGxmProgramCheck(p));
    sho_shc_store(key, p);
    return p;
}

/* ---- programs ---------------------------------------------------------- */
typedef struct { const SceGxmProgramParameter *p; } ngx_u;
static struct {
    SceGxmProgram *vp, *fp; SceGxmShaderPatcherId vid, fid;
    int a_pos, a_c8, a_c16, a_nrm, a_uv, a_w0, a_w1;
    const SceGxmProgramParameter *uScale, *uKind, *uWorld, *uView, *uProj, *uBone, *uScreen, *uTarget, *uUv,
        *uMatAmb, *uMatDif, *uMatSpec, *uMatEmi, *uAmbient, *uLight, *uLightOn, *uFog, *uTexMtx, *uTexGen, *uLightVP, *uBeam, *uTex, *uEnv, *uFogCol, *uAlpha, *uFix, *uWrap, *uShadow;
    int ready;
} NX;
static int ngx_attr(SceGxmProgram *p, const char *n){ const SceGxmProgramParameter *q = sceGxmProgramFindParameterByName(p, n); return q ? (int)sceGxmProgramParameterGetResourceIndex(q) : -1; }

/* A vertex program per game vertex format: GXM converts the game's own
 * component types (U8/S8/U16/S16/F32) on fetch. */
typedef struct { uint32_t vtype; SceGxmVertexProgram *vp; unsigned stride; int off_w, off_t, off_c, off_n, off_p; } ngx_vfmt;
static ngx_vfmt ngx_vfmts[96]; static unsigned ngx_nvfmt;
static const unsigned ngx_tsz[4] = { 0, 1, 2, 4 }, ngx_csz[8] = { 0, 0, 0, 0, 2, 2, 2, 4 }, ngx_nsz[4] = { 0, 1, 2, 4 };
static unsigned ngx_align(unsigned v, unsigned a){ return a ? (v + a - 1) / a * a : v; }
/* The PSP vertex layout: weights, texture coordinates, colour, normal, position, each aligned to its element. */
static unsigned ngx_layout(uint32_t vt, ngx_vfmt *f){
    const unsigned tc = vt & 3, col = vt >> 2 & 7, nrm = vt >> 5 & 3, pos = vt >> 7 & 3, wt = vt >> 9 & 3, wc = (vt >> 14 & 7) + 1;
    unsigned o = 0, al = 1;
    f->off_w = f->off_t = f->off_c = f->off_n = f->off_p = -1;
    if (wt) { const unsigned s = ngx_tsz[wt]; o = ngx_align(o, s); f->off_w = (int)o; o += s * wc; if (s > al) al = s; }
    if (tc) { const unsigned s = ngx_tsz[tc]; o = ngx_align(o, s); f->off_t = (int)o; o += s * 2; if (s > al) al = s; }
    if (col) { const unsigned s = ngx_csz[col]; o = ngx_align(o, s); f->off_c = (int)o; o += s; if (s > al) al = s; }
    if (nrm) { const unsigned s = ngx_nsz[nrm]; o = ngx_align(o, s); f->off_n = (int)o; o += s * 3; if (s > al) al = s; }
    if (pos) { const unsigned s = ngx_nsz[pos]; o = ngx_align(o, s); f->off_p = (int)o; o += s * 3; if (s > al) al = s; }
    return ngx_align(o, al);
}
static unsigned char ngx_ifmt(unsigned k, int sgn){   /* 1 8-bit, 2 16-bit, 3 float */
    return k == 3 ? SCE_GXM_ATTRIBUTE_FORMAT_F32 : k == 2 ? (sgn ? SCE_GXM_ATTRIBUTE_FORMAT_S16 : SCE_GXM_ATTRIBUTE_FORMAT_U16)
                                                         : (sgn ? SCE_GXM_ATTRIBUTE_FORMAT_S8 : SCE_GXM_ATTRIBUTE_FORMAT_U8);
}
static unsigned ngx_vattribs(uint32_t vt, const ngx_vfmt *f, const int a[7], SceGxmVertexAttribute at[14]);
static ngx_vfmt *ngx_vformat(uint32_t vt){
    const uint32_t key = vt & 0x87FFFFu;   /* everything but the index format */
#if SHO_CPUREC_LOOKUP
    static uint8_t memo[128]; const unsigned mh = key * 2654435761u >> 25;   /* slot + 1; the array only grows */
    if (memo[mh] && ngx_vfmts[memo[mh] - 1u].vtype == key) return &ngx_vfmts[memo[mh] - 1u];
    for (unsigned i = 0; i < ngx_nvfmt; i++) if (ngx_vfmts[i].vtype == key) { memo[mh] = (uint8_t)(i + 1u); return &ngx_vfmts[i]; }
#else
    for (unsigned i = 0; i < ngx_nvfmt; i++) if (ngx_vfmts[i].vtype == key) return &ngx_vfmts[i];
#endif
    if (ngx_nvfmt == 96) return NULL;
    ngx_vfmt *f = &ngx_vfmts[ngx_nvfmt];
    const unsigned morph = (vt >> 18 & 7) + 1;
    f->vtype = key; f->stride = ngx_layout(vt, f) * morph;   /* morph targets: the first one */
    const int want[7] = { NX.a_pos, NX.a_c8, NX.a_c16, NX.a_nrm, NX.a_uv, NX.a_w0, NX.a_w1 };
    SceGxmVertexAttribute at[14]; const unsigned n = ngx_vattribs(vt, f, want, at);
    SceGxmVertexStream st = { (unsigned short)f->stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, NX.vid, at, n, &st, 1, &f->vp) < 0) return NULL;
    ngx_nvfmt++;
    return f;
}
/* The attributes of a vertex program for format vt; a[] the program's input
 * resource indices (aPos, aCol8, aCol16, aNrm, aUv, aW0, aW1; -1 absent). */
static unsigned ngx_vattribs(uint32_t vt, const ngx_vfmt *f, const int a[7], SceGxmVertexAttribute at[14]){
    const int through = (vt >> 23) & 1;
    unsigned n = 0;
    const unsigned tc = vt & 3, col = vt >> 2 & 7, nrm = vt >> 5 & 3, pos = vt >> 7 & 3, wt = vt >> 9 & 3, wc = (vt >> 14 & 7) + 1;
    if (pos && a[0] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_p, ngx_ifmt(pos, 1), 3, (unsigned short)a[0] };
    if (col == 7 && a[1] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_c, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)a[1] };
    if (col >= 4 && col <= 6 && a[2] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_c, SCE_GXM_ATTRIBUTE_FORMAT_U16, 1, (unsigned short)a[2] };
    if (nrm && !through && a[3] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_n, ngx_ifmt(nrm, 1), 3, (unsigned short)a[3] };
    if (tc && a[4] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_t, ngx_ifmt(tc, 0), 2, (unsigned short)a[4] };
    if (wt && !through && a[5] >= 0) {
        const unsigned s = ngx_tsz[wt];
        at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)f->off_w, ngx_ifmt(wt, 0), (unsigned char)(wc < 4 ? wc : 4), (unsigned short)a[5] };
        if (wc > 4 && a[6] >= 0) at[n++] = (SceGxmVertexAttribute){ 0, (unsigned short)(f->off_w + 4 * s), ngx_ifmt(wt, 0), (unsigned char)(wc - 4), (unsigned short)a[6] };
    }
    static const unsigned char dflt_n[7] = { 3, 4, 1, 3, 2, 4, 4 };
    for (int k = 0; k < 7; k++) {   /* every input bound; ones the format lacks read offset 0 and the shader ignores them */
        if (a[k] < 0) continue;
        int have = 0; for (unsigned j = 0; j < n; j++) if (at[j].regIndex == (unsigned short)a[k]) have = 1;
        if (!have) at[n++] = (SceGxmVertexAttribute){ 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_U8, dflt_n[k], (unsigned short)a[k] };
    }
    return n;
}
/* VS1 (Claude, 2026-10-29): vertex variants, the vertex counterpart of SH1.
 * ngx_v_src decides per vertex, on uniforms, the colour format, skinning (a
 * loop over 8 bones), the GE lighting model (a loop over 4 lights by type),
 * fog, texture-coordinate generation and the flashlight projection: 490
 * instructions compiled (console shader cache). A variant fixes them at
 * compile time (ngx_vv_key) and keeps the same expressions; the compiler
 * drops what the draw does not use. GPU205 at the truck: ~14 ms of vertex
 * work a frame, on the USSE the fragments also run on. A missing variant is
 * compiled at most once a frame (ngx_vv_budget); the draw keeps the generic
 * program until then. */
typedef struct { const SceGxmProgramParameter *uScale, *uKind, *uWorld, *uView, *uProj, *uBone, *uScreen, *uTarget, *uUv, *uMatAmb, *uMatDif, *uMatSpec, *uMatEmi, *uAmbient, *uLight, *uLightOn, *uFog, *uTexMtx, *uTexGen, *uLightVP; } ngx_vparams;
static void ngx_vparams_find(ngx_vparams *u, const SceGxmProgram *p){
    u->uScale = sceGxmProgramFindParameterByName(p, "uScale");
    u->uKind = sceGxmProgramFindParameterByName(p, "uKind");
    u->uWorld = sceGxmProgramFindParameterByName(p, "uWorld");
    u->uView = sceGxmProgramFindParameterByName(p, "uView");
    u->uProj = sceGxmProgramFindParameterByName(p, "uProj");
    u->uBone = sceGxmProgramFindParameterByName(p, "uBone");
    u->uScreen = sceGxmProgramFindParameterByName(p, "uScreen");
    u->uTarget = sceGxmProgramFindParameterByName(p, "uTarget");
    u->uUv = sceGxmProgramFindParameterByName(p, "uUv");
    u->uMatAmb = sceGxmProgramFindParameterByName(p, "uMatAmb");
    u->uMatDif = sceGxmProgramFindParameterByName(p, "uMatDif");
    u->uMatSpec = sceGxmProgramFindParameterByName(p, "uMatSpec");
    u->uMatEmi = sceGxmProgramFindParameterByName(p, "uMatEmi");
    u->uAmbient = sceGxmProgramFindParameterByName(p, "uAmbient");
    u->uLight = sceGxmProgramFindParameterByName(p, "uLight");
    u->uLightOn = sceGxmProgramFindParameterByName(p, "uLightOn");
    u->uFog = sceGxmProgramFindParameterByName(p, "uFog");
    u->uTexMtx = sceGxmProgramFindParameterByName(p, "uTexMtx");
    u->uTexGen = sceGxmProgramFindParameterByName(p, "uTexGen");
    u->uLightVP = sceGxmProgramFindParameterByName(p, "uLightVP");
}
static ngx_vparams ngx_vgeneric;                 /* NX.vp's */
static const ngx_vparams *ngx_vu = &ngx_vgeneric;  /* the parameters of the vertex program bound for the next uniforms */
typedef struct { uint32_t key; SceGxmProgram *prog; SceGxmShaderPatcherId id; ngx_vparams u; int a[7]; int failed, pending; } ngx_vvariant;
#define NGX_VVARS 512
static ngx_vvariant ngx_vvars[NGX_VVARS]; static unsigned ngx_nvvars;
/* SH3 (Claude, 2026-10-29): variants compiled before the first frame. Mid-game
 * a variant takes ~1 s to compile on the render worker (the stalls), and in
 * the mirror room the lamp's beam+shadow variants (AE64, A860) failed without
 * a diagnostic: every lit draw fell back to NX.fp, 174 ms of fragments a
 * frame. Every variant that compiles is appended to NGX_WARM_FILE; the next
 * boot compiles (or loads from the shader cache) all of them, plus a seed of
 * known failures whose diagnostics then appear at boot. */
#define NGX_WARM_FILE "ux0:data/sho_native/ngx_variants.txt"
static int ngx_warming;
static void ngx_warm_note(char kind, uint32_t key){
    if (ngx_warming) return;
    FILE *f = fopen(NGX_WARM_FILE, "a"); if (!f) return;
    fprintf(f, "%c %08X\n", kind, (unsigned)key); fclose(f);
}
static int ngx_vv_budget = 1;
static int ngx_vs1_on = 1;
typedef struct { uint32_t vt, key; SceGxmVertexProgram *vp; const ngx_vvariant *v; } ngx_vprog;
#define NGX_VPROGS 1024
static ngx_vprog ngx_vprogs[NGX_VPROGS]; static unsigned ngx_nvprogs;
static uint64_t ngx_vv_draws, ngx_vv_generic;
/* P14: the source of vertex variant key (buf must hold sizeof ngx_v_src + 1 KB). */
static int ngx_vsource(uint32_t key, char *src, size_t cap, char *name, size_t ncap){
    const int n = snprintf(src, cap,
        "#define VV 1\n#define VV_COL %u.0\n#define VV_THROUGH %u.0\n#define VV_BONES %u.0\n#define VV_LIGHT %u.0\n"
        "#define VV_LON0 %u.0\n#define VV_LON1 %u.0\n#define VV_LON2 %u.0\n#define VV_LON3 %u.0\n"
        "#define VV_LT0 %u.0\n#define VV_LT1 %u.0\n#define VV_LT2 %u.0\n#define VV_LT3 %u.0\n"
        "#define VV_UPD %u.0\n#define VV_FOG %u.0\n#define VV_TGM %u.0\n#define VV_TGS %u.0\n#define VV_LH %u.0\n",
        key & 7u, key >> 3 & 1u, key >> 4 & 15u, key >> 8 & 1u,
        key >> 9 & 1u, key >> 10 & 1u, key >> 11 & 1u, key >> 12 & 1u,
        key >> 13 & 3u, key >> 15 & 3u, key >> 17 & 3u, key >> 19 & 3u,
        key >> 21 & 3u, key >> 23 & 1u, key >> 24 & 1u, key >> 25 & 3u, key >> 27 & 1u);
    if (n <= 0 || (size_t)n + sizeof ngx_v_src > cap) return 0;
    memcpy(src + n, ngx_v_src, sizeof ngx_v_src); snprintf(name, ncap, "ngx_v%08X.cg", (unsigned)key);
    return 1;
}
static const ngx_vvariant *ngx_vfinish(ngx_vvariant *v){   /* the render thread: register the compiled program */
    const uint32_t key = v->key; v->pending = 0;
    {   const int rc = v->prog ? sceGxmShaderPatcherRegisterProgram(patcher, v->prog, &v->id) : -1;
        if (v->prog && rc < 0) ngx_warm_note('v', key);   /* P11: compiled, the patcher refused it mid-game; boot registers it */
        if (v->prog && rc < 0) ngx_patcher_report("vertex", key, rc);
        if (rc < 0) { v->failed = 1; fprintf(stderr, "NGX vertex variant %08X failed at %s rc=%08X\n", (unsigned)key, v->prog ? "register" : "compile", (unsigned)rc); return NULL; } }
    ngx_vparams_find(&v->u, v->prog);
    v->a[0] = ngx_attr(v->prog, "aPos"); v->a[1] = ngx_attr(v->prog, "aCol8"); v->a[2] = ngx_attr(v->prog, "aCol16"); v->a[3] = ngx_attr(v->prog, "aNrm");
    v->a[4] = ngx_attr(v->prog, "aUv"); v->a[5] = ngx_attr(v->prog, "aW0"); v->a[6] = ngx_attr(v->prog, "aW1");
    fprintf(stderr, "NGX vertex variant %08X ready (%u)\n", (unsigned)key, ngx_nvvars);
    ngx_warm_note('v', key);
    return v;
}
static int ngx_cjob_queue(char kind, uint32_t key, void *slot);
static const ngx_vvariant *ngx_vvariant_get(uint32_t key){
    for (unsigned i = 0; i < ngx_nvvars; i++) if (ngx_vvars[i].key == key) return ngx_vvars[i].failed || ngx_vvars[i].pending ? NULL : &ngx_vvars[i];
    if (ngx_nvvars == NGX_VVARS) return NULL;
    if (!ngx_warming) {   /* P14: mid-game the background thread compiles it; the draw keeps the generic program */
        ngx_vvariant *v = &ngx_vvars[ngx_nvvars]; memset(v, 0, sizeof *v); v->key = key; v->pending = 1;
        if (ngx_cjob_queue('v', key, v)) ngx_nvvars++;
        return NULL;
    }
    ngx_vvariant *v = &ngx_vvars[ngx_nvvars++]; memset(v, 0, sizeof *v); v->key = key;
    static char src[16384]; char name[32];
    if (ngx_vsource(key, src, sizeof src, name, sizeof name)) v->prog = ngx_compile(name, src, 0);
    return ngx_vfinish(v);
}
/* The variant program of format f for key, or NULL: the generic f->vp. */
static SceGxmVertexProgram *ngx_vprogram(const ngx_vfmt *f, uint32_t vt, uint32_t key, const ngx_vparams **u){
    const uint32_t fk = vt & 0x87FFFFu;
    unsigned h = (fk * 2654435761u ^ key * 40503u) & (NGX_VPROGS - 1);
    for (unsigned k = 0; k < NGX_VPROGS; k++, h = (h + 1) & (NGX_VPROGS - 1)) {
        const ngx_vprog *q = &ngx_vprogs[h];
        if (!q->v) break;   /* empty */
        if (q->vt == fk && q->key == key) { if (!q->vp) return NULL; *u = &q->v->u; return q->vp; }
    }
    if (ngx_vprogs[h].v || ngx_nvprogs >= NGX_VPROGS * 3 / 4) return NULL;
    const ngx_vvariant *v = ngx_vvariant_get(key);
    if (!v) return NULL;
    ngx_vprog *e = &ngx_vprogs[h]; ngx_nvprogs++; e->vt = fk; e->key = key; e->v = v; e->vp = NULL;
    SceGxmVertexAttribute at[14]; const unsigned n = ngx_vattribs(vt, f, v->a, at);
    SceGxmVertexStream st = { (unsigned short)f->stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, v->id, at, n, &st, 1, &e->vp) < 0) { e->vp = NULL; return NULL; }
    *u = &v->u; return e->vp;
}
/* A fragment program per blend state. */
typedef struct { uint64_t key; SceGxmFragmentProgram *fp; } ngx_bfmt;
#define NGX_BFMTS 512
static ngx_bfmt ngx_bfmts[NGX_BFMTS]; static unsigned ngx_nbfmt;
static SceGxmBlendFactor ngx_factor(int k, int dst, uint32_t fix){
    switch (k) {
    case 0: return dst ? SCE_GXM_BLEND_FACTOR_SRC_COLOR : SCE_GXM_BLEND_FACTOR_DST_COLOR;   /* the GE's source factor 0 is the other colour */
    case 1: return dst ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR : SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 2: case 6: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    case 3: case 7: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 4: case 8: return SCE_GXM_BLEND_FACTOR_DST_ALPHA;
    case 5: case 9: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    default:   /* FIX: as the source factor the shader multiplies by it; as the destination factor 0 or 1 (all the game uses) */
        return !dst || (fix & 0xFFFFFFu) >= 0x808080u ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO;
    }
}
/* FIX source with a destination factor of the source colour (the haze
 * composite: FIX 1F1F1F, 1-Cs): the GE weighs the destination by the colour
 * before FIX, the shader can only output it after. Two passes: Cd*f(Cs) with a
 * zero source term, then + Cs*FIX. Only without depth and stencil tests, so
 * the second pass sees what the first one did. */
static int ngx_blend_force;   /* 1: source ZERO, the colour unscaled; 2: ONE + ONE, scaled */
static SceGxmVertexProgram *ngx_fc1_vprog;   /* fog2 FOGC1: the vertex program ngx_draw bound for this draw */
static int ngx_blend_alpha;   /* fog2 FOGC1 (ngx_fx_cheap.inc): 1 alpha not written, 2 alpha ONE / 1-SRC_ALPHA; 0 as the colour */
static int ngx_fix_split(const ngu_raster *r){
    return (r->enable >> NGU_BLEND & 1) && r->blend_src >= 10 && (r->blend_fix_src & 0xFFFFFFu) != 0xFFFFFFu &&
           r->blend_dst <= 1 && (r->blend_op & 7) == 0 && !(r->enable >> NGU_DEPTH_TEST & 1) && !(r->enable >> NGU_STENCIL_TEST & 1);
}
/* Fragment variants: key bits 0-2 texture (0 none, 1 + function), 3 alpha test, 4 shadow-map pass, 5 beam, 6 shadow test,
 * 7 fog solid, 8 alpha GREATER; SH1 (bit 15 set): 9/10 wrap u/v, 11 TCC, 12 doubling, 13 fog lerp, 14 FIX colour;
 * SH2: 16 half colour, 17 projected uv (ngx_sh1.inc). */
#define NGX_V_GENERIC 0xFFu   /* NX.fp, the uniform-driven program: the fallback */
typedef struct { const SceGxmProgramParameter *uBeam, *uTex, *uEnv, *uFogCol, *uAlpha, *uFix, *uWrap, *uShadow; } ngx_fparams;
typedef struct { unsigned key; SceGxmProgram *fp; SceGxmShaderPatcherId fid; ngx_fparams u; int failed, pending; } ngx_fvariant;
#define NGX_FVARS 256
static ngx_fvariant ngx_fvars[NGX_FVARS]; static unsigned ngx_nfvars;
static int ngx_fv_budget = 1;   /* SH1: new variants compiled per frame (~1 s each on the device); the rest wait, drawn by NX.fp */
static unsigned ngx_vkey;              /* the variant the next ngx_fragment builds for */
static const ngx_fparams *ngx_cur_fp;  /* the parameters of the program it returned */
static int ngx_cur_variant;            /* LC3: it is the variant ngx_vkey asked for, not the NX.fp fallback */
static void ngx_fparams_find(ngx_fparams *u, const SceGxmProgram *p){
    u->uBeam = sceGxmProgramFindParameterByName(p, "uBeam"); u->uTex = sceGxmProgramFindParameterByName(p, "uTex");
    u->uEnv = sceGxmProgramFindParameterByName(p, "uEnv"); u->uFogCol = sceGxmProgramFindParameterByName(p, "uFogCol");
    u->uAlpha = sceGxmProgramFindParameterByName(p, "uAlpha"); u->uFix = sceGxmProgramFindParameterByName(p, "uFix");
    u->uWrap = sceGxmProgramFindParameterByName(p, "uWrap"); u->uShadow = sceGxmProgramFindParameterByName(p, "uShadow");
}
static int ngx_fsource(unsigned key, char *src, size_t cap, char *name, size_t ncap){
    const int n = snprintf(src, cap, "#define V_TEX %u\n#define V_ALPHA %u\n#define V_SMAP %u\n#define V_BEAM %u\n#define V_SHADOW %u\n#define V_FOG_SOLID %u\n#define V_ALPHA_GREATER %u\n"
                           "#define V_WU %u\n#define V_WV %u\n#define V_TCC %u\n#define V_DBL %u\n#define V_FOGL %u\n#define V_FIX %u\n#define V_SPEC %u\n#define V_H2 %u\n#define V_PROJ %u\n#define V_LC %u\n",
                           key & 7u, key >> 3 & 1u, key >> 4 & 1u, key >> 5 & 1u, key >> 6 & 1u,key>>7&1u,key>>8&1u,
                           key >> 9 & 1u, key >> 10 & 1u, key >> 11 & 1u, key >> 12 & 1u, key >> 13 & 1u, key >> 14 & 1u, key >> 15 & 1u, key >> 16 & 1u, key >> 17 & 1u, key >> 18 & 1u);
    if (n <= 0 || (size_t)n + sizeof ngx_fv_src > cap) return 0;
    memcpy(src + n, ngx_fv_src, sizeof ngx_fv_src); snprintf(name, ncap, "ngx_f%02X.cg", key);
    return 1;
}
static ngx_fvariant *ngx_ffinish(ngx_fvariant *v){
    const unsigned key = v->key; v->pending = 0;
    {   const int rc = v->fp ? sceGxmShaderPatcherRegisterProgram(patcher, v->fp, &v->fid) : -1;
        if (v->fp && rc < 0) ngx_warm_note('f', key);
        if (v->fp && rc < 0) ngx_patcher_report("fragment", key, rc);
        if (rc < 0) { v->failed = 1; fprintf(stderr, "NGX variant %02X failed at %s rc=%08X\n", key, v->fp ? "register" : "compile", (unsigned)rc); return NULL; } }
    ngx_fparams_find(&v->u, v->fp);
    {   const uint8_t *g = (const uint8_t *)v->fp; uint32_t tu, ins; memcpy(&tu, g + 0x1C, 4); memcpy(&ins, g + 0x3C, 4);   /* SH2: texunit flags (1 direct, 2 dependent), instructions */
        fprintf(stderr, "NGX variant %02X ready (%u) instructions=%u tex0=%u\n", key, ngx_nfvars, (unsigned)ins, (unsigned)(tu & 15u)); }
    ngx_warm_note('f', key);
    return v;
}
#if SHO_FIX_CHAIND
#define NGX_V_SHQ (1u << 20)   /* the quad's program (ngx_shadow.inc): not made from ngx_fv_src, never in the variants file */
static ngx_fvariant ngx_shq_var;
#endif
static ngx_fvariant *ngx_fvariant_get(unsigned key){
#if SHO_FIX_CHAIND
    if (key == NGX_V_SHQ) return &ngx_shq_var;
#endif
#if SHO_CPUREC_LOOKUP
    static uint16_t memo[512]; const unsigned mh = key * 2654435761u >> 23;   /* slot + 1; the array only grows, its flags are read each time */
    if (memo[mh] && ngx_fvars[memo[mh] - 1u].key == key) { ngx_fvariant *m = &ngx_fvars[memo[mh] - 1u]; return m->failed || m->pending ? NULL : m; }
    for (unsigned i = 0; i < ngx_nfvars; i++) if (ngx_fvars[i].key == key) { memo[mh] = (uint16_t)(i + 1u); return ngx_fvars[i].failed || ngx_fvars[i].pending ? NULL : &ngx_fvars[i]; }
#else
    for (unsigned i = 0; i < ngx_nfvars; i++) if (ngx_fvars[i].key == key) return ngx_fvars[i].failed || ngx_fvars[i].pending ? NULL : &ngx_fvars[i];
#endif
    if (ngx_nfvars == NGX_FVARS) return NULL;
    if (!ngx_warming) {
        ngx_fvariant *v = &ngx_fvars[ngx_nfvars]; memset(v, 0, sizeof *v); v->key = key; v->pending = 1;
        if (ngx_cjob_queue('f', key, v)) ngx_nfvars++;
        return NULL;
    }
    ngx_fvariant *v = &ngx_fvars[ngx_nfvars++]; memset(v, 0, sizeof *v); v->key = key;
    static char src[8192]; char name[32];
    if (ngx_fsource(key, src, sizeof src, name, sizeof name)) v->fp = ngx_compile(name, src, 1);
    return ngx_ffinish(v);
}
static SceGxmFragmentProgram *ngx_fragment(const ngu_raster *r){
    const int blend = (r->enable >> NGU_BLEND) & 1;
    unsigned mask = 0;
    if ((r->pixel_mask & 0xFFu) != 0xFFu) mask |= SCE_GXM_COLOR_MASK_R;
    if ((r->pixel_mask & 0xFF00u) != 0xFF00u) mask |= SCE_GXM_COLOR_MASK_G;
    if ((r->pixel_mask & 0xFF0000u) != 0xFF0000u) mask |= SCE_GXM_COLOR_MASK_B;
    if ((r->pixel_mask >> 24) != 0xFFu) mask |= SCE_GXM_COLOR_MASK_A;
    if(ngx_vkey==128u&&(blend||mask!=SCE_GXM_COLOR_MASK_ALL))return NULL;
    uint32_t fs = blend ? ngx_factor(r->blend_src, 0, r->blend_fix_src) : 0, fd = blend ? ngx_factor(r->blend_dst, 1, r->blend_fix_dst) : 0;
    if (ngx_blend_force == 1) fs = SCE_GXM_BLEND_FACTOR_ZERO;
    else if (ngx_blend_force == 2) fs = fd = SCE_GXM_BLEND_FACTOR_ONE;
    static ngx_fparams generic; static int generic_ok;
    if (!generic_ok) { ngx_fparams_find(&generic, NX.fp); generic_ok = 1; }
    const ngx_fvariant *var = ngx_fvariant_get(ngx_vkey);
    if(ngx_vkey==128u&&!var)return NULL; /* A generic fallback would write RGB. */
    ngx_cur_fp = var ? &var->u : &generic; ngx_cur_variant = var != NULL;
    const unsigned vk = var ? ngx_vkey : NGX_V_GENERIC;
    const uint64_t key = (uint64_t)blend | (uint64_t)(r->blend_op & 7) << 1 | (uint64_t)fs << 4 | (uint64_t)fd << 8 | (uint64_t)mask << 12 | (uint64_t)vk << 16 | (uint64_t)(ngx_blend_alpha & 3) << 48;
#if SHO_CPUREC_LOOKUP
    static uint16_t memo[1024]; const unsigned mh = (uint32_t)(key ^ key >> 16 ^ key >> 32) * 2654435761u >> 22;   /* slot + 1; the array only grows */
    if (memo[mh] && ngx_bfmts[memo[mh] - 1u].key == key) return ngx_bfmts[memo[mh] - 1u].fp;
    for (unsigned i = 0; i < ngx_nbfmt; i++) if (ngx_bfmts[i].key == key) { memo[mh] = (uint16_t)(i + 1u); return ngx_bfmts[i].fp; }
#else
    for (unsigned i = 0; i < ngx_nbfmt; i++) if (ngx_bfmts[i].key == key) return ngx_bfmts[i].fp;
#endif
    if (ngx_nbfmt == NGX_BFMTS) { ngx_cur_fp = &generic; return NULL; }
    SceGxmBlendInfo b; memset(&b, 0, sizeof b);
    b.colorMask = (SceGxmColorMask)mask;
    static const SceGxmBlendFunc ops[8] = { SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_SUBTRACT, SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT,
        SCE_GXM_BLEND_FUNC_MIN, SCE_GXM_BLEND_FUNC_MAX, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD };
    b.colorFunc = b.alphaFunc = blend ? ops[r->blend_op & 7] : SCE_GXM_BLEND_FUNC_NONE;
    b.colorSrc = b.alphaSrc = blend ? (SceGxmBlendFactor)fs : SCE_GXM_BLEND_FACTOR_ONE;
    b.colorDst = b.alphaDst = blend ? (SceGxmBlendFactor)fd : SCE_GXM_BLEND_FACTOR_ZERO;
    if (blend && ngx_blend_alpha == 1) b.colorMask = (SceGxmColorMask)(mask & ~(unsigned)SCE_GXM_COLOR_MASK_A);   /* FOGC1: the frame's alpha kept */
    else if (blend && ngx_blend_alpha == 2) { b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.alphaDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; }
    /* Use the exact full-write ADD/ONE/ZERO state already observed as
       OPAQUE in COPY146, rather than assuming NONE selects the same pass. */
    if(vk==128u)b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
    ngx_bfmt *e = &ngx_bfmts[ngx_nbfmt];
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, var ? var->fid : NX.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE,
                                                 &b, NX.vp, &e->fp) < 0) return NULL;
    e->key = key; ngx_nbfmt++;
    if((mask==SCE_GXM_COLOR_MASK_A&&(vk==0||(vk&~NGX_ALPHA_GREATER_NO_FLOOR)==8))||vk==128u)
        fprintf(stderr,"NGX FOG PROGRAM variant=%u blend=%d pass_type=%08X opaque=%d discard=%d\n",
            vk,blend,(unsigned)sceGxmFragmentProgramGetPassType(e->fp),
            sceGxmFragmentProgramGetPassType(e->fp)==SCE_GXM_PASS_TYPE_OPAQUE,
            sceGxmFragmentProgramGetPassType(e->fp)==SCE_GXM_PASS_TYPE_DISCARD);
    return e->fp;
}

static int ngx_gdiag; static unsigned ngx_since_on;   /* 1 no beam, 2 1x1 texture, 3 no pixels */
#ifndef SHO_AB78
#define SHO_AB78 0
#endif
static int ngx_ab78;   /* P78 phase, see the frame start */
#ifndef SHO_ABFOG
#define SHO_ABFOG 0
#endif
static int ngx_abfog = 2;   /* 0 as is, 1 fog mask before the main scene, 2 that at 128x80 (truckab3: 34.2 / 35.4 / 39.9 FPS at the truck, look unchanged; SHO_ABFOG 1 cycles them) */
#ifndef SHO_ABF1
#define SHO_ABF1 0
#endif
/* Fable AB1 (2026-11-01, diagnostic): 300-frame phases. 0 as is; 1 the guest's
 * sceDisplayWaitVblankStart no longer waits for the 16.667 ms boundary
 * (psp_display_set_uncapped), which shows the frame's true length without the
 * 33/50/67 quantisation; 2 a feedback read of a buffer drawn this frame ends
 * the scene but does not sceGxmFinish (P94): GXM runs the scenes of one
 * context in order, so the wait should be redundant unless the white screen
 * had another cause. */
static int ngx_abf1; static uint64_t ngx_feedback_nofinish;
static int ngx_fb_nowait;   /* fab48d: feedback reads without sceGxmFinish (ngx_bench.inc phases) */
static uint64_t ngx_tm[8];   /* this frame, us: texture, vertices/indices, draw total, finish, display; scenes begun */
static uint64_t ngx_stat[20];
static uint64_t ngx_fog_alpha_proven,ngx_fog_alpha_vertices,ngx_fog_alpha_retained;
static unsigned ngx_fog_alpha_gate_ready;
static sho_ngu_fog_rgb ngx_fog_rgb;
static uint64_t ngx_debug_skipped[NGU_DEBUG_REASONS];
static _Atomic unsigned ngx_debug_world_ready;
static _Atomic uint32_t ngx_debug_exposure_pair;
static const ngu_record *ngx_frame_rec; static uint32_t ngx_frame_n;
static uint64_t ngx_region_limited,ngx_region_full,ngx_region_tiles_before,ngx_region_tiles_after;
static uint64_t ngx_now(void){ return sceKernelGetProcessTimeWide(); }
/* ---- draw buffers ---------------------------------------------------------- */
typedef struct {
    uint32_t fbp; unsigned w, h;   /* game pixels */
    unsigned bpp, stride, drawn;   /* bytes per game pixel; row stride in game pixels; draws since its scene began */
    void *pixels, *depth; SceGxmRenderTarget *rt; SceGxmColorSurface cs; SceGxmDepthStencilSurface ds; SceGxmTexture tex;
    unsigned pitch;   /* in pixels */
    uint64_t serial;  /* the last scene begun on it: of two layouts of one address the newer holds the memory */
    uint64_t written_frame; /* successful writer, not allocation/BeginScene */
    uint64_t mem_serial;    /* P55: the guest write serial of the frame that last drew into it */
} ngx_target;
/* P55: the guest memory write serial of the frame being executed (ngu, at publish). */
static uint64_t ngx_frame_mem_serial; static uint64_t ngx_cpu_newer[2];   /* reads of a buffer the CPU wrote last: decoded, logged */
#define NGX_TARGETS 16
#define NGX_SHS_PROBE 0xFFFEu   /* shadow1: a foot shadow's softening (ngx_shadow.inc): ends the silhouette's scene */
#define NGX_SHS_SLOTS 8u
static ngx_target ngx_targets[NGX_TARGETS]; static unsigned ngx_ntargets;
static ngx_target *ngx_shs[NGX_SHS_SLOTS];
#if SHO_FIX_CHAIND
static ngx_target *ngx_shq_t;                /* the silhouette run being executed goes here instead of 0404C000 */
static float ngx_shq_raw[NGX_SHS_SLOTS];     /* > 0: the slot's surface holds the raw silhouette, the value is the softening radius; 0: it is softened already */
static float ngx_shq_now;                    /* this draw reads a raw surface: its radius */
#endif
/* the slot surface behind what the quad 0886CB40 names: 64x64 at x=960 of strip slot + 1 */
static ngx_target *ngx_shs_read(uint32_t a, unsigned w, unsigned h, unsigned fmt){
    if ((a & 0x1FFFFu) != 0x780u || a < 0x04020780u || w != 64u || h != 64u || fmt) return NULL;
    const uint32_t i = (a - 0x04020780u) >> 17;
#if SHO_FIX_CHAIND
    if (i < NGX_SHS_SLOTS && ngx_shs[i] && ngx_shs[i]->drawn) ngx_shq_now = ngx_shq_raw[i];
#endif
    return i < NGX_SHS_SLOTS && ngx_shs[i] && ngx_shs[i]->drawn ? ngx_shs[i] : NULL;
}
static ngx_target *ngx_cur;
static sho_ngx_output ngx_frame_output;
static uint32_t ngx_frame_requested;
static uint64_t ngx_output_owned,ngx_output_mismatch;
static int ngx_output_is_current(const ngx_target *target){
    return target&&target->written_frame==ngx_stat[7];
}
static uint32_t ngx_vram(uint32_t a){ a &= 0x0FFFFFFFu; return a < 0x00200000u || (a & 0x0F000000u) == 0x04000000u ? 0x04000000u | (a & 0x001FFFFFu) : a; }
static uint64_t ngx_serial;
static ngx_target *ngx_find(uint32_t fbp){
    fbp = ngx_vram(fbp); ngx_target *best = NULL;
    for (unsigned i = 0; i < ngx_ntargets; i++) if (ngx_targets[i].fbp == fbp && (!best || ngx_targets[i].serial > best->serial)) best = &ngx_targets[i];
    return best;
}
static ngx_target *ngx_find_layout(uint32_t fbp, unsigned stride, unsigned bpp){
    fbp = ngx_vram(fbp);
    for (unsigned i = 0; i < ngx_ntargets; i++) if (ngx_targets[i].fbp == fbp && ngx_targets[i].stride == stride && ngx_targets[i].bpp == bpp) return &ngx_targets[i];
    return NULL;
}
/* Allocate the row storage the native raster descriptor actually names.
 * Visible width is governed by viewport/scissor/output crop. The old CPU
 * renderer's target table is not populated by native-only array draws. */
static void ngx_guest_size(uint32_t fbp, unsigned fbw, unsigned *w, unsigned *h){
    (void)fbp;
    *w = fbw ? fbw : 512u; *h = 272u;
}
static uint64_t ngx_layout_drops;
static struct { uint32_t fbp; unsigned fbw; } ngx_shadow_layout[8]; static unsigned ngx_nshadow_layout;
static void ngx_shadow_layout_note(uint32_t fbp, unsigned fbw){
    fbp = ngx_vram(fbp);
    for (unsigned i = 0; i < ngx_nshadow_layout; i++) if (ngx_shadow_layout[i].fbp == fbp && ngx_shadow_layout[i].fbw == fbw) return;
    if (ngx_nshadow_layout < 8) { ngx_shadow_layout[ngx_nshadow_layout].fbp = fbp; ngx_shadow_layout[ngx_nshadow_layout].fbw = fbw; ngx_nshadow_layout++;
        fprintf(stderr, "NGX shadow layout %08X stride %u\n", (unsigned)fbp, fbw); }
}
static int ngx_shadow_layout_is(uint32_t fbp, unsigned fbw){
    fbp = ngx_vram(fbp);
    for (unsigned i = 0; i < ngx_nshadow_layout; i++) if (ngx_shadow_layout[i].fbp == fbp && ngx_shadow_layout[i].fbw == fbw) return 1;
    return 0;
}
static ngx_target *ngx_new_target(uint32_t fbp, unsigned w, unsigned h, unsigned bpp, unsigned stride);
static ngx_target *ngx_target_for(uint32_t fbp, unsigned fbw, unsigned psm){
    const unsigned stride = fbw ? fbw : 512u, bpp = psm == 3 ? 4u : 2u;
    ngx_target *t = ngx_find_layout(fbp, stride, bpp);
    if (!t && ngx_shadow_layout_is(fbp, fbw)) { ngx_layout_drops++; return NULL; }   /* the light-view pass outside its markers */
    if (!t && ngx_ntargets == NGX_TARGETS) { static unsigned full; if (full < 8) { full++; fprintf(stderr, "NGX TARGETS_FULL fbp=%08X stride=%u bpp=%u frame=%llu\n", (unsigned)ngx_vram(fbp), stride, bpp, (unsigned long long)ngx_stat[7]); } }   /* mem2: its draws are skipped */
    if (t || ngx_ntargets == NGX_TARGETS) return t && t->rt ? t : NULL;
    unsigned w, h; ngx_guest_size(ngx_vram(fbp), fbw, &w, &h);
    if (w > 1024u) w = 1024u; if (h > 272u) h = 272u;   /* the screen; rows below alias the next buffer */
    /* mem3: the 1024-wide 16-bit strips at 04020000..040A0000 lie 0x20000 apart
     * in PSP VRAM: 64 rows each, all the game can use (mem2 NGX ROWS: draw and
     * read 64 everywhere). 1 MiB of CDRAM at 2x instead of 4.25. */
    { const uint32_t v = ngx_vram(fbp); if (bpp == 2u && stride == 1024u && v >= 0x04020000u && v < 0x040C0000u && !(v & 0x1FFFFu) && h > 64u) h = 64u; }
    return ngx_new_target(ngx_vram(fbp), w, h, bpp, stride);
}
/* mem2: the rows of each target the game draws (scissor), clears, reads as a
 * texture and copies into; one line when a maximum grows (sizing evidence). */
static unsigned ngx_rows_seen[NGX_TARGETS][4];
static void ngx_rows_note(const ngx_target *t, unsigned kind, int last_row){
    if (!t || t < ngx_targets || t >= ngx_targets + NGX_TARGETS || last_row < 0 || kind > 3) return;
    const unsigned i = (unsigned)(t - ngx_targets), rows = (unsigned)last_row + 1u;
    if (rows <= ngx_rows_seen[i][kind]) return;
    static const char *const names[4] = { "draw", "clear", "read", "copy" };
    ngx_rows_seen[i][kind] = rows;
    fprintf(stderr, "NGX ROWS fbp=%08X kind=%s rows=%u h=%u bpp=%u frame=%llu\n", (unsigned)t->fbp, names[kind], rows, t->h, t->bpp, (unsigned long long)ngx_stat[7]);
}
/* mem2: return a block to the system (a target whose render target failed). */
static void ngx_gpu_free(void *p){
    if (!p) return;
    for (unsigned j = 0; j < nb; j++) if (blocks[j].base == p) {
        CHECK(sceGxmUnmapMemory(blocks[j].base)); CHECK(sceKernelFreeMemBlock(blocks[j].uid)); gpu_bytes -= blocks[j].bytes;
        memmove(blocks + j, blocks + j + 1, (nb - j - 1) * sizeof *blocks); memmove(block_role + j, block_role + j + 1, (nb - j - 1) * sizeof *block_role);
        memmove(block_ra + j, block_ra + j + 1, (nb - j - 1) * sizeof *block_ra); nb--; return;
    }
}
static ngx_target *ngx_new_target(uint32_t fbp, unsigned w, unsigned h, unsigned bpp, unsigned stride){
    if (ngx_ntargets == NGX_TARGETS) return NULL;
    ngx_target *t = &ngx_targets[ngx_ntargets++];
    t->fbp = fbp; t->w = w; t->h = h;
    t->bpp = bpp; t->stride = stride; t->drawn = 0; t->serial = 0;
    const unsigned W = t->w * (unsigned)scale, H = t->h * (unsigned)scale;
    t->pitch = ngx_align(W, 32);
    t->pixels = alloc_gpu(t->pitch * H * 4, 1, 0, NULL);
    if (t->pixels) memset(t->pixels, 0, (size_t)t->pitch * H * 4);
    const unsigned dw = ngx_align(W, 32), dh = ngx_align(H, 32);
    t->depth = W <= 512u * (unsigned)scale && H <= 272u * (unsigned)scale ? (void *)1 : NULL;   /* takes a depth buffer (larger buffers are 2D work areas) */
    (void)dh;
    CHECK(sceGxmColorSurfaceInit(&t->cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                 SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, t->pitch, t->pixels));
    SceGxmRenderTargetParams p; memset(&p, 0, sizeof p);
    p.width = W; p.height = H; p.scenesPerFrame = 8; p.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; p.driverMemBlock = -1;   /* 8 is the most GXM allows */
    const int rc = sceGxmCreateRenderTarget(&p, &t->rt);
    if (rc < 0) { t->rt = NULL; ngx_gpu_free(t->pixels); t->pixels = NULL; fprintf(stderr, "NGX target %08X failed 0x%08X pixels_freed=1\n", (unsigned)t->fbp, (unsigned)rc); return NULL; }   /* its draws are skipped; mem2: its pixels go back */
    CHECK(sceGxmTextureInitLinearStrided(&t->tex, t->pixels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, W, H, t->pitch * 4));
    fprintf(stderr, "NGX target %08X %ux%u bpp=%u stride=%u depth=%d\n", (unsigned)t->fbp, t->w, t->h, t->bpp, t->stride, t->depth != NULL);
    return t;
}
/* The draw buffer holding VRAM address a, and a's pixel in it. */
static ngx_target *ngx_containing_bpp(uint32_t a, unsigned bpp, unsigned *x, unsigned *y){
    const uint32_t va = ngx_vram(a);
    ngx_target *best = NULL;
    for (unsigned i = 0; i < ngx_ntargets; i++) {
        ngx_target *c = &ngx_targets[i];
        if (!c->rt || (bpp && c->bpp != bpp) || va < c->fbp || va >= c->fbp + c->stride * c->h * c->bpp) continue;
        if (!best || c->fbp > best->fbp || (c->fbp == best->fbp && c->serial > best->serial)) best = c;
    }
    if (best) { const unsigned px = (va - best->fbp) / best->bpp; *x = px % best->stride; *y = px / best->stride; }
    return best;
}
static ngx_target *ngx_containing(uint32_t a, unsigned *x, unsigned *y){ return ngx_containing_bpp(a, 0, x, y); }
/* The game's depth buffers by address (sceGuDepthBuffer): passes into different
 * draw buffers keep their own depth, as on the PSP. */
typedef struct { uint32_t zbp; void *mem; SceGxmDepthStencilSurface ds, ds_ro; int sampled; unsigned dw, dh; SceGxmTexture tex;
                 void *smem; SceGxmDepthStencilSurface ds_nl; } ngx_depth;   /* gpu3: the stencil plane; C1 not loaded, stored */
static ngx_depth ngx_depths[4]; static unsigned ngx_ndepths;
/* fog2: the main scene's depth (sampled: zbp 0, frame 312 and all scenes) is DF32 with
 * its stencil apart, read back as a tiled F32 texture (FOG191's device-gated
 * format); the others stay packed S8D24. */
static ngx_depth *ngx_depth_for(uint32_t zbp, int sampled){
    zbp &= 0x001FFFFFu;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == zbp) return &ngx_depths[i];
    if (ngx_ndepths == 4) return &ngx_depths[3];
    ngx_depth *d = &ngx_depths[ngx_ndepths];
    const unsigned dw = ngx_align(512u * (unsigned)scale, 32), dh = ngx_align(272u * (unsigned)scale, 32);
    d->mem = alloc_gpu(dw * dh * 4, 1, 0, NULL);
    if (!d->mem) return NULL;
    void *stencil = sampled ? alloc_gpu(dw * dh, 1, 0, NULL) : NULL;
    if (sampled && stencil && sceGxmTextureInitTiled(&d->tex, d->mem, SCE_GXM_TEXTURE_FORMAT_F32_R, dw, dh, 1) >= 0) {
        sceGxmTextureSetMinFilter(&d->tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&d->tex, SCE_GXM_TEXTURE_FILTER_POINT);
        CHECK(sceGxmDepthStencilSurfaceInit(&d->ds, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, d->mem, stencil));
        d->sampled = 1;
    } else CHECK(sceGxmDepthStencilSurfaceInit(&d->ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, d->mem, NULL));
    d->dw = dw; d->dh = dh;
    sceGxmDepthStencilSurfaceSetForceLoadMode(&d->ds, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&d->ds, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
    d->ds_ro = d->ds; sceGxmDepthStencilSurfaceSetForceStoreMode(&d->ds_ro, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);   /* P8 */
    d->ds_nl = d->ds; sceGxmDepthStencilSurfaceSetForceLoadMode(&d->ds_nl, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);   /* gpu3 C1 */
    d->smem = d->sampled ? stencil : NULL;
    d->zbp = zbp; ngx_ndepths++;
    fprintf(stderr, "NGX depth %06X sampled_DF32=%d\n", (unsigned)zbp, d->sampled);
    return d;
}
static ngx_depth *ngx_cur_depth;
/* P8 (Claude, 2026-10-29): depth per scene. Every scene loaded and stored its
 * 960x544 depth/stencil (DF32+S8 for the main target, ~2.8 MB each way), eight
 * scenes a frame at the truck. A scene now binds it as its draws need it:
 * 0 not at all, 1 tested only (loaded, not stored), 2 written (loaded and
 * stored). Modes 0 and 1 leave the memory as it was, so later scenes and
 * frames see the same depth as before. The mode comes from the scene's
 * upcoming records on the same buffers; a draw needing more restarts the
 * scene in a higher mode (counted). need 3: shadow pass, always mode 2. */
#ifndef SHO_NGX_DS_SCENE
#define SHO_NGX_DS_SCENE 1
#endif
static int ngx_serial_mode;   /* c351 A/B: wait for the GPU after each scene */
/* Reuse the existing, hardware-gated driver notification slots. Never add
 * a GPU allocation, wait, extra scene or Finish for profiling. Negative
 * site -(310000 + ordinal) identifies native scenes in the shared poller. */
static unsigned ngx_scene_ordinal,ngx_record_index,ngx_scene_first,ngx_scene_draws;
static ngx_depth *ngx_cur_ds_buf; static unsigned ngx_cur_ds_mode;
static uint64_t ngx_ds_scenes[3], ngx_ds_restarts;
static unsigned ngx_ds_need(const ngu_record *q){
    const ngu_raster *r = q->blk[NGU_BLK_RASTER];
    if (!r) return 2;
    if (q->kind == NGU_REC_CLEAR) return q->vtype & 6 ? 2 : 0;
    if (q->kind == NGU_REC_PTX) return 1;   /* fab47f: particle batches test depth, never write it */
    if (q->kind != NGU_REC_DRAW) return 2;
    const int zt = r->enable >> NGU_DEPTH_TEST & 1, st = r->enable >> NGU_STENCIL_TEST & 1;
    const int sw = st && (uint8_t)~(r->pixel_mask >> 24) &&
        ((r->stencil_fail & 7) % 6 || (r->stencil_zfail & 7) % 6 || (r->stencil_zpass & 7) % 6);   /* ops 0, 6, 7 keep */
    return (zt && r->depth_write) || sw ? 2 : zt || st ? 1 : 0;
}
static unsigned ngx_ds_scan(uint32_t fbp, uint32_t zbp){
    unsigned need = 0;
    for (uint32_t i = ngx_record_index; ngx_frame_rec && i < ngx_frame_n && need < 2; i++) {
        const ngu_record *q = &ngx_frame_rec[i];
        if (q->kind == NGU_REC_PROBE && q->count == NGX_SHS_PROBE) break;   /* shadow1: opens a scene of its own */
        if (q->kind == NGU_REC_LIGHT || q->kind == NGU_REC_PROBE) continue;   /* g2: a probe only tests (ngx_begin need 1) */
        if (q->kind != NGU_REC_DRAW && q->kind != NGU_REC_CLEAR && q->kind != NGU_REC_NATIVE && q->kind != NGU_REC_PTX) break;   /* fab47f: PTX tests depth only */   /* NATIVE: Fable s3b, writes depth (need 2) */
        const ngu_raster *r = q->blk[NGU_BLK_RASTER];
        if (!r || ngx_vram(r->fbp) != ngx_vram(fbp) || ((r->zbp ^ zbp) & 0x001FFFFFu)) break;
        const unsigned k = ngx_ds_need(q); if (k > need) need = k;
    }
    return need;
}
static uint64_t ngx_scene_begin_wall,ngx_scene_begin_us,ngx_repeats;
#include "ngx_diagnostics.inc"
#ifndef SHO_NGX_FX_DIAG
#define SHO_NGX_FX_DIAG 0
#endif
#if SHO_NGX_FX_DIAG
static void ngx_fx_flush(uint32_t fbp, unsigned draws);   /* ngx_fx_diag.inc */
#endif
/* fab47g: ngx_bench.inc (serialised GPU measurement, swizzled textures) */
static int ngx_bench_frame, ngx_swz_ok, ngx_swz_now;
static uint64_t ngx_swz_textures, ngx_swz_linear;
static uint64_t ngx_spawn_tex[4];   /* spawn (diagnostic): this frame's new texture versions, texels, us, us of the pool copy/swizzle */
static void ngx_bench_scene(uint64_t end_call, unsigned ordinal, uint32_t fbp, unsigned draws, uint64_t cpu_span);
static void ngx_swz_selftest(void);
static void ngx_swz_write(uint32_t *dst, const uint32_t *src, unsigned w, unsigned h);
static void ngx_bench_fbread(uint32_t src, uint32_t dst, int self, int open_drawn, int this_frame);
/* gpu3: ngx_gpu3.inc (replays of bench scenes off screen; C1 depth not loaded under a full clear) */
static uint64_t ngx_bench_last_gpu;
static const ngu_record *ngx_c1_clear_rec;   /* the clear record whose ngx_begin is running */
static int ngx_c1_choose(ngx_target *t, ngx_depth *d, uint32_t zbp, unsigned mode);
static void ngx_g3_pre_begin(ngx_target *t, ngx_depth *d, unsigned mode, int c1, const SceGxmValidRegion *valid);
static void ngx_g3_post_begin(void);
static void ngx_g3_scene_end(uint64_t real_gpu);
static void ngx_g3_note_draw(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, const ngx_vfmt *f, const uint8_t *vp,
                             const void *indices, unsigned n, unsigned nverts, int prim, int textured, int through, const SceGxmTexture *tex);
static void ngx_g3_note_clear(const ngu_record *rec, uint32_t flags, float z, unsigned stencil);
static void ngx_g3_frame_report(void);
static void ngx_w2_scene_begin(const ngx_target *t, unsigned mode);   /* world2 (ngx_gpu3.inc): this scene defers DISCARD draws */
#include "ngx_scenes.inc"   /* scenes: crop (SC) */
static void ngx_end_scene(void){
    if(!ngx_cur)return;
    unsigned vertices,fragments;end125_poll(&vertices,&fragments);
    int slot=end125_reserve();SceGxmNotification vn={0},fn={0};
    if(slot>=0){vn=(SceGxmNotification){end125_region+2*slot,end125_slots[slot].value};fn=(SceGxmNotification){end125_region+2*slot+1,end125_slots[slot].value};}
    const uint64_t before=ngx_now();
#if SHO_FRAME_DIAG
    tl205_native_meta.end_begin_us=before;tl205_native_meta.last_record=ngx_record_index;
#endif
    ngx_g3_closing=1;CHECK(sceGxmEndScene(ctx,slot>=0?&vn:NULL,slot>=0?&fn:NULL));ngx_g3_closing=0;
    const uint64_t after=ngx_now();
    tl205_publish(ngx_cur->fbp,-(310000+(int)ngx_scene_ordinal),&vn,&fn,after);
    if(slot>=0)end125_slots[slot].active=1;
    ngx_bench_scene(after,ngx_scene_ordinal,ngx_cur->fbp,ngx_scene_draws,after-ngx_scene_begin_wall);
    ngx_g3_scene_end(ngx_bench_last_gpu);   /* gpu3: bench frames only (the scene is finished) */
    if(ngx_stat[7]%10==0)
        fprintf(stderr,"NGX SCENE frame=%llu ordinal=%u target=%08X first_record=%u boundary_record=%u draw_records=%u begin_us=%llu end_call_us=%llu CPU_span_us=%llu notify_slot=%d notify_generation=%u depth=%d poll_quantised=1 GPU_timestamp=0 crop=%d rect=%u,%u,%u,%u\n",
            (unsigned long long)(ngx_stat[7]+1),ngx_scene_ordinal,ngx_cur->fbp,ngx_scene_first,ngx_record_index,ngx_scene_draws,
            (unsigned long long)ngx_scene_begin_us,(unsigned long long)(after-before),(unsigned long long)(after-ngx_scene_begin_wall),slot,slot>=0?end125_slots[slot].value:0,ngx_cur_depth!=NULL,ngx_sc_mode,ngx_sc_cur.x0,ngx_sc_cur.y0,ngx_sc_cur.x1,ngx_sc_cur.y1);
#if SHO_NGX_FX_DIAG
    ngx_fx_flush(ngx_cur->fbp,ngx_scene_draws);
#endif
    ngx_scene_ordinal++;ngx_cur=NULL;ngx_sc_mode=0;ngx_sc_dx=ngx_sc_dy=0;
    if(ngx_serial_mode)sceGxmFinish(ctx);
}
/* fog6: `area` (pixels) opens the scene with no depth buffer, over that
 * rectangle only: the fog mask's stretch needs neither the depth load/store
 * nor the rest of the target. */
static void ngx_begin_ex(ngx_target *t, uint32_t zbp, const SceGxmValidRegion *area, unsigned need){
    ngx_depth *d = t->depth && !area ? ngx_depth_for(zbp, (zbp & 0x001FFFFFu) == 0) : NULL;   /* fog2: the main scene draws with depth 0 */
    t->serial = ++ngx_serial;
    if (!SHO_NGX_DS_SCENE && need < 3) need = 2;
    if (ngx_cur == t && ngx_cur_ds_buf == d && (!d || ngx_cur_ds_mode >= (need > 2 ? 2 : need))) {
        if (!ngx_sc_mode || ngx_sc_inside(ngx_sc_need, &ngx_sc_cur)) return;
        ngx_sc_restarts++;   /* scenes: a draw outside the cropped scene's rectangle */
    }
    unsigned mode = !d ? 0 : need >= 2 ? 2 : ngx_ds_scan(t->fbp, zbp);
    if (d && mode < need) mode = need > 2 ? 2 : need;
    if (ngx_cur == t && ngx_cur_ds_buf == d) ngx_ds_restarts++;
    ngx_ds_scenes[mode]++;
    ngx_end_scene();
    SceGxmValidRegion region,*valid=NULL;unsigned rx,ry;
    if(area){region=*area;valid=&region;}
    else if(ngx_region_gate&&sho_ngu_region_fog(ngx_frame_rec,ngx_frame_n,t->fbp,t->stride,
          t->bpp==4?3u:0u,t->w*(unsigned)scale,t->h*(unsigned)scale,(unsigned)scale,&rx,&ry)){
        region.xMax=rx;region.yMax=ry;valid=&region;ngx_region_limited++;
        ngx_region_tiles_before+=(uint64_t)((t->w*(unsigned)scale+31)/32)*((t->h*(unsigned)scale+31)/32);
        ngx_region_tiles_after+=(uint64_t)((rx+32)/32)*((ry+32)/32);
    }else if(ngx_vram(t->fbp)==0x04170000u)ngx_region_full++;
    SceGxmRenderTarget *sc_rt = NULL;   /* scenes: the crop (ngx_scenes.inc) */
    const int scm = !area && !valid ? ngx_sc_choose(t, mode, &region, &sc_rt) : 0;
    if (scm == 1) valid = &region;
    const int c1 = ngx_c1_choose(t, d, zbp, mode);   /* gpu3 C1: under a full clear the depth is not loaded */
    ngx_g3_pre_begin(t, mode ? d : NULL, mode, c1, scm ? &region : valid);   /* gpu3: bench frames, the surfaces before the scene */
    ngx_scene_begin_wall=ngx_now();
    if (scm == 2) CHECK(sceGxmBeginScene(ctx, 0, sc_rt, NULL, NULL, NULL, &ngx_sc_cs, NULL));
    else CHECK(sceGxmBeginScene(ctx, 0, t->rt, valid, NULL, NULL, &t->cs, mode == 2 ? (c1 ? &d->ds_nl : &d->ds) : mode == 1 ? &d->ds_ro : NULL));
    ngx_tm[5]++; ngx_sc_mode = scm; if (!scm) ngx_sc_scenes[0]++;
    ngx_g3_post_begin();
    ngx_w2_scene_begin(t, mode);
    ngx_scene_begin_us=ngx_now()-ngx_scene_begin_wall;ngx_scene_first=ngx_record_index;ngx_scene_draws=0;
#if SHO_FRAME_DIAG
    memset(&tl205_native_meta,0,sizeof tl205_native_meta);
    tl205_native_meta.ticket=frame_path_current.ticket;tl205_native_meta.display=frame_count;
    tl205_native_meta.native_frame=ngx_stat[7]+1;tl205_native_meta.begin_us=ngx_scene_begin_wall;
    tl205_native_meta.first_record=ngx_record_index;tl205_native_meta.zbp=zbp;
    tl205_native_meta.width=t->w*(unsigned)scale;tl205_native_meta.height=t->h*(unsigned)scale;
#endif
    ngx_cur = t; ngx_cur_depth = mode ? d : NULL; ngx_cur_ds_buf = d; ngx_cur_ds_mode = mode; t->drawn = 0;
    const float W = (float)(t->w * (unsigned)scale), H = (float)(t->h * (unsigned)scale);
    sceGxmSetViewport(ctx, W * 0.5f - (float)(scm == 2 ? ngx_sc_dx : 0u), W * 0.5f, H * 0.5f - (float)(scm == 2 ? ngx_sc_dy : 0u), -H * 0.5f, 0.0f, 1.0f);   /* scenes: own surface */
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
}
static void ngx_begin(ngx_target *t, uint32_t zbp, unsigned need){ ngx_begin_ex(t, zbp, NULL, need); }

/* game memory read this frame, checked again after it (c351) */
static struct { uint32_t a, n; uint64_t gen; unsigned kind; } ngx_reads[1024]; static unsigned ngx_nreads;   /* kind 0 vertices/indices, 1 texture, 2 CLUT */
static void ngx_read_note(uint32_t a, uint32_t n, uint64_t gen, unsigned kind){
    if (ngx_nreads < 1024) { ngx_reads[ngx_nreads].a = a; ngx_reads[ngx_nreads].n = n; ngx_reads[ngx_nreads].gen = gen; ngx_reads[ngx_nreads].kind = kind; ngx_nreads++; }
}
/* ---- textures ---------------------------------------------------------- */
/* P27: cutscenes use more than 192 textures; the table was wiped every ~3 frames
 * there (tex_pool_reset 0.31/frame, 47 decodes a frame). 1024 entries, 24 MB. */
#define NGX_TEX_MAX 1024
static uint32_t ngx_tex_pool_size = 8u << 20;
#define NGX_TEX_POOL ngx_tex_pool_size
typedef struct { psp_tex_state t; psp_clut_state c; uint64_t gen, cgen, hash, chash; SceGxmTexture tex; uint32_t used; int alpha_is_one; int amin, azero_pm; } ngx_tex;
/* P26: write generations are per memory block, and animated models write their
 * per-frame data next to their textures: in cutscenes 66 of ~120 textured
 * draws a frame re-decoded unchanged textures (16 elsewhere), each a new pool
 * copy, so the pool filled and was wiped every 2-3 frames. A changed generation
 * now first compares a hash of the texture's (and CLUT's) bytes. */
static uint64_t ngx_tex_rehash_hits, ngx_tex_rehash_misses;
static uint64_t ngx_tex_hash(uint32_t a, uint32_t n){
    const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, n);
    if (!p || !n) return 0;
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n, x;
    uint32_t i = 0;
    for (; i + 8 <= n; i += 8) { memcpy(&x, p + i, 8); h = (h ^ x) * 0x100000001B3ull; h ^= h >> 29; }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h | 1;   /* 0 means no hash */
}
static ngx_tex ngx_texs[NGX_TEX_MAX]; static unsigned ngx_ntex, ngx_clock;
static uint8_t *ngx_pool; static uint32_t ngx_pool_used;
#if SHO_FIX_TEX_RING
/* NGX_RING BEGIN
 * fix textures: ngx_pool_used is the ring's cursor; slot i describes the pool
 * bytes of ngx_texs[i] and the last frame that bound them. New texels go at the
 * cursor over whatever slots lie there, unless one of them was bound in the last
 * NGX_SLOT_KEEP frames: a frame waits for the one two before it at its start
 * (ngx_async_frame_begin), so older bytes are out of the GPU's hands. Such a slot
 * is stepped over. An old version of a texture keeps its slot, without a key,
 * for the frames still drawing it. end 0: free. */
#define NGX_SLOT_DEAD 0xFFFFFFFFu
#define NGX_SLOT_KEEP 3u
static struct { uint32_t addr, off, end, frame; } ngx_slot[NGX_TEX_MAX];
static uint64_t ngx_ring_evicted, ngx_ring_wraps;
static int ngx_ring_take(uint32_t size, uint32_t *at){
    const uint32_t now = (uint32_t)ngx_stat[7];
    uint32_t p = ngx_pool_used; unsigned wraps = 0;
    for (;;) {
        if (p + size > NGX_TEX_POOL) { if (wraps++) return 0; p = 0; ngx_ring_wraps++; }
        uint32_t past = 0;
        for (unsigned i = 0; i < ngx_ntex; i++)
            if (ngx_slot[i].end > p && ngx_slot[i].off < p + size && now - ngx_slot[i].frame < NGX_SLOT_KEEP && ngx_slot[i].end > past) past = ngx_slot[i].end;
        if (!past) break;
        p = past;
    }
    for (unsigned i = 0; i < ngx_ntex; i++)
        if (ngx_slot[i].end > p && ngx_slot[i].off < p + size) { ngx_slot[i].end = 0; ngx_slot[i].addr = NGX_SLOT_DEAD; ngx_ring_evicted++; }
    *at = p; ngx_pool_used = p + size;
    return 1;
}
/* A free slot; a full table gives up its oldest slot out of the GPU's hands. -1: none. */
static int ngx_slot_take(void){
    for (unsigned i = 0; i < ngx_ntex; i++) if (!ngx_slot[i].end) return (int)i;
    if (ngx_ntex < NGX_TEX_MAX) { ngx_slot[ngx_ntex].end = 0; return (int)ngx_ntex++; }
    const uint32_t now = (uint32_t)ngx_stat[7]; int best = -1; uint32_t age = NGX_SLOT_KEEP - 1u;
    for (unsigned i = 0; i < ngx_ntex; i++) if (now - ngx_slot[i].frame > age) { age = now - ngx_slot[i].frame; best = (int)i; }
    if (best >= 0) { ngx_slot[best].end = 0; ngx_slot[best].addr = NGX_SLOT_DEAD; ngx_ring_evicted++; }
    return best;
}
/* NGX_RING END */
#endif
#if SHO_DIAG_TEXCOST
/* walked: table slots looked at; memo_*: see ngx_tex_find; ready: binds that took the
 * finished descriptor; wrong: sampled memo answers the plain walk disagrees with
 * (must stay 0). us, n: decoded, draw buffer, no texture (the last is the timer alone). */
static struct { uint64_t binds, walked, memo_hits, memo_walks, ready, wrong, us[3], n[3]; } ngx_tc;
#endif
#if SHO_FIX_CPUTEX
/* cpu/tex. The walk over ngx_texs was the cost that grew with every level seen:
 * ngx_ntex only goes down when the whole table is wiped, every new version of a
 * texture takes a new slot and the old slot stays, so after Dahlia and the town the
 * truck's textures sat behind 600 slots (chain1: slots 95 -> 675, nothing evicted,
 * 9 -> 21 us a bind, no decode, no rehash).
 *
 * ngx_tmemo remembers where a key was last found. It only says where to look: a
 * remembered slot counts only if ngx_tex_is, the walk's own test, passes now, so a
 * stale or wrongly hashed line costs a look and nothing else. Nothing has to clean
 * it: a slot going dead or a table wipe fails the test. No answer: the walk as
 * before. What decides whether the texels are current is the same code as ever,
 * after the lookup and on every bind: e->gen and e->cgen against this draw's. */
#define NGX_TMEMO_WAYS 4u
static uint16_t ngx_tmemo[1024][NGX_TMEMO_WAYS];   /* slot + 1, newest first, 0 only at the tail */
/* ngx_texture is the only writer of an entry's t and builds it from a memset and
 * these fields (lv[0] repeats them), so equal fields are equal structs (as
 * ngu_tex_key_same). The memcmp of 200 bytes was paid on every bind. */
static inline int ngx_tex_is(unsigned i, const psp_tex_state *t, const psp_clut_state *c){
#if SHO_FIX_TEX_RING
    if (ngx_slot[i].addr != t->addr) return 0;   /* dead or evicted: the entry's t is still there */
#endif
    const ngx_tex *x = &ngx_texs[i];
    if (x->t.addr != t->addr || x->t.stride != t->stride || x->t.w != t->w || x->t.h != t->h || x->t.fmt != t->fmt || x->t.swizzled != t->swizzled) return 0;
    return t->fmt < 4 || t->fmt > 7 || (x->c.addr == c->addr && x->c.fmt == c->fmt && x->c.shift == c->shift && x->c.mask == c->mask && x->c.start == c->start);
}
static inline void ngx_tmemo_put(uint16_t *way, unsigned slot){
    unsigned p = 0;
    while (p < NGX_TMEMO_WAYS - 1u && way[p] && way[p] != slot + 1u) p++;
    for (; p; p--) way[p] = way[p - 1u];
    way[0] = (uint16_t)(slot + 1u);
}
/* The entry of this key or NULL, as the walk answers: a live key has one slot, a new
 * version marks the old slot dead before it takes its own. *line: for ngx_tmemo_put. */
static ngx_tex *ngx_tex_find(const psp_tex_state *t, const psp_clut_state *c, uint16_t **line){
    uint32_t h = t->addr ^ (uint32_t)t->stride << 20 ^ (uint32_t)t->w << 8 ^ (uint32_t)t->h << 12 ^ (uint32_t)t->fmt << 28 ^ (uint32_t)t->swizzled << 3;
    if (t->fmt >= 4 && t->fmt <= 7) h ^= (c->addr + (uint32_t)c->start) * 0x85EBCA77u;   /* same image, other palette: another key */
    uint16_t *way = ngx_tmemo[(h * 0x9E3779B1u) >> 22];
    *line = way;
    for (unsigned k = 0; k < NGX_TMEMO_WAYS && way[k]; k++) {
        const unsigned i = way[k] - 1u;
#if SHO_DIAG_TEXCOST
        ngx_tc.walked++;
#endif
        if (i < ngx_ntex && ngx_tex_is(i, t, c)) {
            if (k) ngx_tmemo_put(way, i);
#if SHO_DIAG_TEXCOST
            ngx_tc.memo_hits++;
            if (!(ngx_tc.memo_hits & 15u)) {   /* the old walk, word for word */
                unsigned j = 0;
                for (; j < ngx_ntex; j++)
#if SHO_FIX_TEX_RING
                    if (ngx_slot[j].addr == t->addr && !memcmp(&ngx_texs[j].t, t, sizeof *t) && (t->fmt < 4 || t->fmt > 7 || !memcmp(&ngx_texs[j].c, c, sizeof *c))) break;
#else
                    if (ngx_texs[j].t.addr == t->addr && !memcmp(&ngx_texs[j].t, t, sizeof *t) && (t->fmt < 4 || t->fmt > 7 || !memcmp(&ngx_texs[j].c, c, sizeof *c))) break;
#endif
                if (j != i) ngx_tc.wrong++;
            }
#endif
            return &ngx_texs[i];
        }
    }
#if SHO_DIAG_TEXCOST
    ngx_tc.memo_walks++;
#endif
    for (unsigned i = 0; i < ngx_ntex; i++)
        if (ngx_tex_is(i, t, c)) {
#if SHO_DIAG_TEXCOST
            ngx_tc.walked += i + 1u;
#endif
            ngx_tmemo_put(way, i); return &ngx_texs[i];
        }
#if SHO_DIAG_TEXCOST
    ngx_tc.walked += ngx_ntex;
#endif
    return NULL;
}
/* The descriptor as ngx_texture's tail leaves it, per slot: the tail's outcome depends
 * only on the entry's descriptor and these bits, and it was six library calls a bind.
 * state 0: none; cleared whenever the slot gets a new descriptor. */
#define NGX_FIN_ON 0x80u
#define NGX_FIN_HW 0x40u
static struct { SceGxmTexture tex; uint32_t state; } ngx_fin[NGX_TEX_MAX];
#endif
static uint32_t *ngx_stage; static size_t ngx_stage_cap;
static int ngx_diag, ngx_diag_out;   /* see the snapshot frame in ngx_present */
/* the native flashlight state (ngx_light_mark) */
static struct { int scene, in_shadow, shadow_first, shadow_ok, shadow_frame, active, vp_ok, beam; float colour; } NL = { .colour = 1.0f };   /* colour: Fable L1 */
/* the shadow map (a buffer of its own: no game address), the light depth scale, 1 while drawing into it */
static ngx_target *ngx_smap; static float ngx_smap_k; static int ngx_smap_pass, ngx_smap_drawn;
/* The compare is diff * k >= -0.0035, so a smaller k is a larger shadow bias and 0 turns the flashlight's
 * shadows off. The shader's one tap sat half a texel off its point, which shadowed whole facets; tap 0 centres
 * it. shab2 on the Vita (2026-11-06): centred with bias x4 looked best. SHO_ABSHADOW cycles phases by 300
 * frames and names them in the top line. */
#ifndef SHO_ABSHADOW
#define SHO_ABSHADOW 0
#endif
static float ngx_abshadow_k = 0.25f, ngx_abshadow_tap = 0.0f; static int ngx_abshadow_back; static const char *ngx_abshadow_name = "";
static uint32_t ngx_smap_fbp; static unsigned ngx_smap_fbw;   /* the light-view pass's own buffer, from its first record */
static int ngx_smap_mine(uint32_t fbp, unsigned fbw){
    if (!ngx_smap_fbw) { ngx_smap_fbp = ngx_vram(fbp); ngx_smap_fbw = fbw ? fbw : 512u; }
    return ngx_smap_fbp == ngx_vram(fbp) && ngx_smap_fbw == (fbw ? fbw : 512u);
}
#define NGX_SMAP_FBP 0x0F000000u
#define NGX_SMAP_ZBP 0x001FFFF0u
#define NGX_SMAP_SIZE 256u
static float ngx_smap_vp[16];   /* light-view pass world -> light clip (the shadow map's own space) */
static const ngu_record *ngx_rec_base; static uint32_t ngx_rec_n; static uint8_t ngx_rec_mode[8192];   /* per record of the probe frame: 1 drawn, 2 beam, 4 shadow test */
static sho_light_plan ngx_lp;   /* draws, skipped, textures decoded, texture hits, target textures, clears, copies, frames, us */
/* LC3 (2026-11-03): the beam with fewer instructions (V_LC, fragment key bit
 * 18). lc2 on one scene: 25.1 ms as is, 23.1 without the shadow taps, 19.1
 * without the beam; the beam adds ~50 instructions (variant 1A801 12, 1A821
 * 61). V_LC reads the cone from a 128x128 16-bit mask (max 0.5/255 off the
 * smoothstep, checked offline) by a projected read of lh, whose x and y the
 * matrix ngx_lc_vp turns into the shadow map's uv times w; the taps are
 * projected the same way, the depth test and the attenuation need no divide.
 * A/B: V_LC in odd 512-frame windows (NGX LAMPCULL on=1). */
static int ngx_lamp_lc;   /* this draw: drawn with V_LC */
static SceGxmTexture ngx_lcone; static int ngx_lcone_ok;   /* 0 not made, 1 ready, -1 failed */
static int ngx_lcone_ready(void){
    if (ngx_lcone_ok) return ngx_lcone_ok > 0;
    enum { N = 128 };
    uint16_t *px = alloc_gpu_try(N * N * 2, "lamp_cone", 0, 0);
    ngx_lcone_ok = -1;
    if (!px) return 0;
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {   /* texel centres: 1 - smoothstep(0.40, 1.0, r) */
        const float u = ((float)x + 0.5f) / N * 2.0f - 1.0f, v = ((float)y + 0.5f) / N * 2.0f - 1.0f;
        float t = (sqrtf(u * u + v * v) - 0.40f) / 0.60f; t = t < 0 ? 0 : t > 1 ? 1 : t;
        px[y * N + x] = (uint16_t)((1.0f - t * t * (3.0f - 2.0f * t)) * 65535.0f + 0.5f);
    }
    if (sceGxmTextureInitLinear(&ngx_lcone, px, SCE_GXM_TEXTURE_FORMAT_U16_R, N, N, 0) < 0) return 0;
    sceGxmTextureSetMinFilter(&ngx_lcone, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&ngx_lcone, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&ngx_lcone, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&ngx_lcone, SCE_GXM_TEXTURE_ADDR_CLAMP);
    ngx_lcone_ok = 1; fprintf(stderr, "NGX LCONE ready %ux%u\n", N, N);
    return 1;
}
/* lh' = (0.5 (x + w), 0.5 (w - y), z, w): lh'.xy / w = the shadow map uv (y down) */
static void ngx_lc_vp(float *o){
    const float *L = ngx_lp.light_vp;
    for (int c = 0; c < 4; c++) {
        const float x = L[c * 4], y = L[c * 4 + 1], z = L[c * 4 + 2], w = L[c * 4 + 3];
        o[c * 4] = 0.5f * (x + w); o[c * 4 + 1] = 0.5f * (w - y); o[c * 4 + 2] = z; o[c * 4 + 3] = w;
    }
}
static struct { uint64_t frames, lamp_frames, wall, finish, beam, culled, verts, test_us, last; int on; } NLC;
static unsigned ngx_tex_bytes(const psp_tex_state *t){
    static const unsigned bits[11] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };
    const unsigned b = t->fmt >= 0 && t->fmt < 11 ? bits[t->fmt] : 32;
    return (unsigned)((uint64_t)t->stride * (unsigned)t->h * b / 8u);
}
/* The texture a draw samples, and the factor from its game size to the image bound (1 for a decoded texture). */
static int ngx_self_read;   /* the current draw samples its own buffer */
/* The film grain (08D49240, CLUT4 128x128) at one grain per GPU pixel, as the
 * main renderer's grain286: a 2w x 2h texture of random picks of the game's
 * decoded texels (its shades and their shares), four rotating per frame. */
#define NGX_GRAIN_SLOTS 4u
/* P7: a frame's GPU work may still run while the next frame is recorded
 * (ngx_async_*); its completion fence, by the scratch bank the frame used. */
static struct { volatile unsigned *addr; unsigned value; } ngx_fence[2];
static int ngx_async_pending(void){ return ngx_fence[0].addr || ngx_fence[1].addr; }
static void ngx_async_forget(void){ ngx_fence[0].addr = ngx_fence[1].addr = NULL; }
static SceGxmTexture ngx_grain_tex[NGX_GRAIN_SLOTS];
static uint32_t *ngx_grain_px[NGX_GRAIN_SLOTS], *ngx_grain_src;
static uint64_t ngx_grain_gen = ~0ull, ngx_grain_cgen = ~0ull;
static uint64_t ngx_grain_used_frame = ~0ull;
static uint32_t ngx_grain_seed = 0x2860A11Du;
/* scenes G1: the grain slots in the hardware's swizzle order when decoded
 * textures are (fab47g: the order proven by the transfer-engine selftest;
 * swizzle.txt and its phases switch both). The same texels, the same sampler
 * (filter, hardware repeat): only the memory order changes. fab50 GPU3 SOLO:
 * the grain (one screen of translucent fragments) 1.9 ms against 1.57 ms for
 * the untextured screen fade, i.e. ~0.3 ms are its linear 256 KB texture. */
static int ngx_grain_swz = -1;   /* the slots' layout: -1 none yet, 0 linear, 1 swizzled */
static int ngx_grain(const psp_tex_state *t, const psp_clut_state *c, uint64_t gen, uint64_t cgen, const uint32_t *owned, SceGxmTexture *out){
    if (t->addr != 0x08D49240u || t->fmt != 4 || t->w != 128 || t->h != 128) return 0;
    const int want_swz = ngx_swz_now && ngx_swz_ok > 0;   /* scenes G1 */
    if (gen != ngx_grain_gen || cgen != ngx_grain_cgen || want_swz != ngx_grain_swz) {
        static uint32_t dec[256 * 256]; int w = 0, h = 0; size_t padded = 0;
        if(owned)memcpy(dec,owned,128u*128u*4u);
        else if (ngu_decode_texture_image(t,c,dec,256*256,&w,&h,&padded)==0||w!=128||h!=128)return 0;
        /* Another draw in this frame may still sample the old grain. A
         * changed palette/image must not overwrite those GPU pixels early.
         * Across frames the executor's existing completion fence suffices. */
        if(ngx_grain_gen!=~0ull&&(ngx_grain_used_frame==ngx_stat[7]||ngx_async_pending())){   /* P7: or a frame in flight */
            ngx_end_scene();sceGxmFinish(ctx);ngx_async_forget();
        }
        if (!ngx_grain_src) {
            ngx_grain_src = malloc(128 * 128 * 4);
            for (unsigned k = 0; k < NGX_GRAIN_SLOTS; k++) ngx_grain_px[k] = alloc_gpu(256 * 256 * 4, 0, 0, NULL);
        }
        if (!ngx_grain_src) return 0;
        memcpy(ngx_grain_src, dec, 128 * 128 * 4);
        for (unsigned k = 0; k < NGX_GRAIN_SLOTS; k++) {
            uint32_t *o = ngx_grain_px[k], *lin = want_swz ? dec : o;   /* G1: dec (decoded above, copied out) holds the linear picks */
            for (unsigned i = 0; i < 256 * 256; i++) {
                uint32_t x = ngx_grain_seed; x ^= x << 13; x ^= x >> 17; x ^= x << 5; ngx_grain_seed = x;
                lin[i] = ngx_grain_src[x % (128 * 128)];
            }
            if (want_swz) ngx_swz_write(o, lin, 256, 256);
            if ((want_swz ? sceGxmTextureInitSwizzled(&ngx_grain_tex[k], o, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 256, 256, 0)
                          : sceGxmTextureInitLinear(&ngx_grain_tex[k], o, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 256, 256, 0)) < 0) return 0;   /* Fable W1: repeats */
        }
        if (want_swz != ngx_grain_swz) fprintf(stderr, "SCENES GRAIN swizzled=%d frame=%llu\n", want_swz, (unsigned long long)ngx_stat[7]);
        ngx_grain_gen = gen; ngx_grain_cgen = cgen; ngx_grain_swz = want_swz;
    }
    *out = ngx_grain_tex[ngx_stat[7] % NGX_GRAIN_SLOTS];
    ngx_grain_used_frame=ngx_stat[7];
    return 1;
}
static int ngx_tex_target;   /* the last ngx_texture was a draw buffer (a sub-rectangle: no repeat) */
/* Fable W1: the last ngx_texture repeats in the sampler (a linear 2^n texture),
 * so the fragment program reads the varying directly instead of frac() */
static int ngx_tex_hw_repeat;
#ifndef SHO_ABW1
#define SHO_ABW1 0
#endif
static int ngx_abw1;   /* SHO_ABW1 phase: 1 = the old shader repeat */
/* P58 (diagnostic): the last writes into 04170000 (see the record loop) */
typedef struct { uint64_t frame; uint32_t rec, vt, n, tex, en, fbp, zbp, copy_src; uint8_t kind, prim, fs, fd, swallowed, through, depth_write; int sc[4]; float vp[4]; } ngx_w417_entry;
static ngx_w417_entry ngx_w417_ring[1024]; static unsigned ngx_w417_head;
static void ngx_w417_note(const ngu_record *r, uint32_t i, int fs, int fd, int swallowed){
    const ngu_raster *wr = r->blk[NGU_BLK_RASTER]; const ngu_texture *wt = r->blk[NGU_BLK_TEX]; const ngu_view *wv = r->blk[NGU_BLK_VIEW];
    ngx_w417_entry *e = &ngx_w417_ring[ngx_w417_head++ % 1024u]; memset(e, 0, sizeof *e);
    e->frame = ngx_stat[7]; e->rec = i; e->kind = (uint8_t)r->kind; e->prim = (uint8_t)r->prim; e->vt = r->vtype; e->n = r->count;
    e->fs = (uint8_t)fs; e->fd = (uint8_t)fd; e->swallowed = (uint8_t)swallowed; e->through = (r->vtype >> 23) & 1u;
    if (r->kind == NGU_REC_COPY) { e->copy_src = r->copy[1]; e->fbp = r->copy[10]; e->sc[0] = (int)r->copy[7]; e->sc[1] = (int)r->copy[8]; e->sc[2] = (int)r->copy[3]; e->sc[3] = (int)r->copy[4]; return; }
    if (wt) e->tex = wt->addr[0];
    if (wr) { e->en = wr->enable; e->fbp = wr->fbp; e->zbp = wr->zbp; e->depth_write = (uint8_t)wr->depth_write; }
    if (wv) { memcpy(e->sc, wv->scissor, sizeof e->sc); e->vp[0] = wv->vp_centre[0]; e->vp[1] = wv->vp_centre[1]; e->vp[2] = wv->vp_scale[0]; e->vp[3] = wv->vp_scale[1]; }
}
/* P59 (Claude, 2026-10-30): the inventory's item photos. The game renders the
 * selected item into 0404C000 and copies it with a sprite into a 128x128 slot
 * of 04170000 (x 128/256/384), the buffer the fog mask and a whole-screen grab
 * also draw into every so often (P58's W417 ring); the inventory then showed
 * game frames for icons. On the Vita the photos keep a surface of their own:
 * the copies draw there and the photo reads sample it. */
static ngx_target *ngx_photos;
/* bug56 (diagnostic): the target the last ngx_texture sampled (NULL: decoded) and its offset */
static const ngx_target *ngx_tex_src; static unsigned ngx_tex_ox, ngx_tex_oy;
/* chain B and C: the fog composite, see ngx_chain_bc.inc */
#ifndef SHO_FIX_CHAINBC
#define SHO_FIX_CHAINBC 1
#endif
#ifndef SHO_FIX_CHAINBC_B
#define SHO_FIX_CHAINBC_B SHO_FIX_CHAINBC
#endif
#ifndef SHO_FIX_CHAINBC_C
#define SHO_FIX_CHAINBC_C SHO_FIX_CHAINBC
#endif
#if SHO_FIX_CHAINBC_B || SHO_FIX_CHAINBC_C
static int ngx_cbc_colour_only(const ngu_record *rec), ngx_cbc_mask_direct(ngx_target *t), ngx_cbc_mask_tex(const ngu_record *rec, SceGxmTexture *out, float mul[4]);
static void ngx_cbc_report(void);
#endif
static int ngx_texture_alpha_is_one; /* property of this exact bound image/version */
/* world2 (diagnostic): the bound texture version's smallest texel alpha and the share of alpha-0 texels
 * in 1/1000 (-1 unknown); kind-2 SOLO lines print them for alpha-tested draws */
static int ngx_texture_amin = -1, ngx_texture_azero = -1;
static int ngx_g3_cfg;   /* defined in ngx_gpu3.inc: > 0, the GPU3 diagnostic is on */
static void ngx_rgba_alpha_stats(const uint8_t *p, size_t n, int *amin, int *azero_pm){
    unsigned m = 255, z = 0;
    for (size_t i = 0; i < n; i++) { const unsigned a = p[4u * i + 3u]; if (a < m) m = a; z += a == 0; }
    *amin = n ? (int)m : -1; *azero_pm = n ? (int)((uint64_t)z * 1000u / n) : -1;
}
/* P86 (diagnostic): where the display copy (a draw into 040D4000) took its texture this frame */
static struct { int valid, decoded; uint32_t tex, src; unsigned ox, oy, w, h; uint64_t written; } ngx_disp_src;
static int ngx_feedback_frame; static uint64_t ngx_feedback_done = ~(uint64_t)0, ngx_feedback_waits;   /* P94 */
/* fmv1 (diagnostic): the 2D drawing over a movie (pause menu, subtitles).
 * Over the first FMV the menu showed white blocks for its button graphics
 * (KNOWN_BUGS B1). On a request (the game pausing its movie, a story movie
 * 2 s in, MsgActivate for the in-game pause to compare), frames 3 and 10
 * after it list every draw: the texture and palette it reads, the texture
 * function, blending and alpha test, whether a texture was bound, and for a
 * RAM texture a summary of the decoded texels (alpha 0 / full, white). */
static volatile int ngx_ovl_request; static const char *volatile ngx_ovl_why;
static unsigned ngx_ovl_requests, ngx_ovl_age = ~0u, ngx_ovl_lines; static int ngx_ovl_on;
void sho_overlay_diag(const char *why){
    if (ngx_ovl_requests >= 12) return;
    ngx_ovl_requests++; ngx_ovl_why = why; ngx_ovl_request = 1;
}
static void ngx_ovl_frame(uint32_t n, const ngu_record *rec){
    if (ngx_ovl_request) { ngx_ovl_request = 0; ngx_ovl_age = 0; }
    else if (ngx_ovl_age != ~0u) ngx_ovl_age++;
    ngx_ovl_on = ngx_ovl_age == 3 || ngx_ovl_age == 10; ngx_ovl_lines = 0;
    if (ngx_ovl_age > 10) ngx_ovl_age = ~0u;
    if (!ngx_ovl_on) return;
    extern int origins_movie_active(void);
    unsigned draws = 0, images = 0, copies = 0;
    for (uint32_t i = 0; i < n; i++) { draws += rec[i].kind == NGU_REC_DRAW; images += rec[i].kind == NGU_REC_IMAGE; copies += rec[i].kind == NGU_REC_COPY; }
    fprintf(stderr, "OVERLAY FRAME why=%s age=%u frame=%llu records=%u draws=%u images=%u copies=%u movie=%d\n", ngx_ovl_why ? ngx_ovl_why : "?", ngx_ovl_age,
            (unsigned long long)ngx_stat[7], (unsigned)n, draws, images, copies, origins_movie_active());
}
static void ngx_ovl_note(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, int textured, const ngx_target *t){
    if (!ngx_ovl_on || ngx_ovl_lines >= 160) return;
    ngx_ovl_lines++;
    const unsigned w = 1u << (tx->w[0] & 15), h = 1u << (tx->h[0] & 15);
    unsigned a0 = 0, a255 = 0, white = 0, m = 0; uint32_t first = 0;
    const uint32_t *px = rec->texture_data;
    if (px && rec->texture_bytes >= (uint64_t)w * h * 4u) {
        first = px[0];
        for (unsigned i = 0; i < w * h; i += 3) { const uint32_t v = px[i]; const unsigned a = v >> 24; m++; a0 += a == 0; a255 += a == 255; white += a >= 0xF0 && (v & 0xF0F0F0u) == 0xF0F0F0u; }
    }
    uint32_t clut[4] = { 0, 0, 0, 0 };
    if (tx->format >= 4 && tx->format <= 7 && tx->clut_addr) { const uint8_t *c = psp_mem_ptr(tx->clut_addr & 0x0FFFFFFFu, 16); if (c) memcpy(clut, c, 16); }
    fprintf(stderr, "OVERLAY DRAW rec=%u prim=%u n=%u vt=%08X tex_on=%u bound=%d target_tex=%d tex=%08X %ux%u fmt=%d bw=%u swz=%d clut=%08X cfmt=%d cshift=%d cmask=%02X cstart=%d clut0=%08X,%08X,%08X,%08X "
                    "func=%d tcc=%d blend=%u op=%d src=%d dst=%d fix=%06X/%06X atest=%u afunc=%d aref=%d ztest=%u fbp=%08X/%08X owned=%d ver=%llu texels=%u a0=%u a255=%u white=%u first=%08X\n",
            (unsigned)(ngx_rec_base && rec >= ngx_rec_base ? rec - ngx_rec_base : 9999), (unsigned)rec->prim, (unsigned)rec->count, (unsigned)rec->vtype,
            (unsigned)(r->enable >> NGU_TEXTURE_2D & 1), textured, ngx_tex_target, (unsigned)tx->addr[0], w, h, tx->format, (unsigned)tx->bw[0], tx->swizzle,
            (unsigned)tx->clut_addr, tx->clut_format, tx->clut_shift, (unsigned)tx->clut_mask & 0xFFu, tx->clut_start, (unsigned)clut[0], (unsigned)clut[1], (unsigned)clut[2], (unsigned)clut[3],
            tx->func, tx->alpha, (unsigned)(r->enable >> NGU_BLEND & 1), r->blend_op, r->blend_src, r->blend_dst, (unsigned)r->blend_fix_src & 0xFFFFFFu, (unsigned)r->blend_fix_dst & 0xFFFFFFu,
            (unsigned)(r->enable >> NGU_ALPHA_TEST & 1), r->alpha_func, r->alpha_ref, (unsigned)(r->enable >> NGU_DEPTH_TEST & 1), (unsigned)r->fbp, t ? (unsigned)t->fbp : 0u,
            px != NULL, (unsigned long long)rec->texture_version, m, a0, a255, white, (unsigned)first);
}
static int ngx_texture(const ngu_record *record,const ngu_texture *tx, ngx_target *draw_to, SceGxmTexture *out, float mul[4]){
#if SHO_FIX_CPUTEX
    unsigned fin_slot = NGX_TEX_MAX; uint32_t fin_state = 0;   /* a slot hit whose finished descriptor is to be kept */
#endif
    ngx_tex_target = 0; ngx_tex_hw_repeat = 0; ngx_tex_src = NULL;
    ngx_texture_alpha_is_one = 0; /* GPU targets/grain/failed lookup have no proof. */
    ngx_texture_amin = ngx_texture_azero = -1;
    if (tx->w[0] > 9 || tx->h[0] > 9 || !tx->bw[0] || tx->bw[0] > 1024) { ngx_stat[9]++; return 0; }   /* 512 is the GE's largest */
    psp_tex_state t; memset(&t, 0, sizeof t);
    static const unsigned per_row[8] = { 8, 8, 8, 4, 32, 16, 8, 4 };   /* the GE's row alignment per format (texture_stride in ge.c) */
    unsigned bw = tx->bw[0] & 0x7FFu;
    if (tx->format < 8) { bw &= ~(per_row[tx->format] - 1u); if (!bw) bw = per_row[tx->format]; }
    t.addr = tx->addr[0]; t.stride = bw; t.w = 1 << tx->w[0]; t.h = 1 << tx->h[0]; t.fmt = tx->format; t.swizzled = tx->swizzle;
    t.lv_addr[0] = t.addr; t.lv_stride[0] = t.stride; t.lv_w[0] = t.w; t.lv_h[0] = t.h;
    mul[0] = mul[1] = 1.0f; mul[2] = mul[3] = 0.0f;
    const uint32_t a = t.addr & 0x0FFFFFFFu;
    {   /* P23 (diagnostic): every texture/target pair the first time it is drawn, from boot */
        /* tour1d: hashed; the linear scan over every pair since boot cost
         * ~100 us a bind once 4096 were seen (tour1c motel 30 ms a frame). */
        static uint32_t seen[8192][3]; static unsigned nseen;
        const uint32_t fb = draw_to ? draw_to->fbp : 0, shape = (uint32_t)tx->w[0] | (uint32_t)tx->h[0] << 4 | (uint32_t)tx->format << 8 | (bw & 0x7FFu) << 12;
        uint32_t h = a * 0x9E3779B1u ^ fb * 0x85EBCA77u ^ shape * 0xC2B2AE3Du; h ^= h >> 15;
        unsigned i = h & 8191u;   /* shape is never 0 (bw > 0), so an empty slot is all zero */
        while ((seen[i][0] | seen[i][1] | seen[i][2]) && !(seen[i][0] == a && seen[i][1] == fb && seen[i][2] == shape)) i = (i + 1u) & 8191u;
        if (!(seen[i][0] | seen[i][1] | seen[i][2]) && nseen < 4096) {
            seen[i][0] = a; seen[i][1] = fb; seen[i][2] = shape; nseen++;
            fprintf(stderr, "NGX TEXUSE frame=%llu tex=%08X w=%u h=%u fmt=%u bw=%u target=%08X vtype=%08X\n", (unsigned long long)ngx_stat[7], (unsigned)a, 1u << tx->w[0], 1u << tx->h[0], (unsigned)tx->format, bw, (unsigned)fb, (unsigned)record->vtype);
        }
    }
    if ((a & 0x0F000000u) == 0x04000000u) {   /* a draw buffer */
        unsigned ox, oy;
#if SHO_FIX_CHAINBC_C
        if (ngx_cbc_mask_tex(record, out, mul)) { ngx_tex_target = 1; ngx_tex_ox = ngx_tex_oy = 0; ngx_stat[4]++; goto filter; }   /* chain C: the small mask itself */
#endif
        ngx_target *src = ngx_shs_read(a, t.w, t.h, t.fmt);
        if (src) {   /* shadow1: a foot shadow, whole surface */
            *out = src->tex; ngx_tex_target = 1; ngx_tex_src = src; ngx_tex_ox = ngx_tex_oy = 0;
#if SHO_FIX_CHAIND
            if (ngx_shq_now > 0.0f) { mul[0] = mul[1] = 121.0f / 128.0f; mul[2] = mul[3] = 3.0f / 128.0f; }   /* rows and columns 3..124, as ngx_shs_draw's quad */
#endif
            ngx_stat[4]++; goto filter;
        }
        /* bug56c (B5): the carousel keeps six photos, 128x128 at x 128/256/384 of rows 0
         * and 128 (04170200..0600 and 041B0200..0600, bug56b INVD/TEXUSE); P59 redirected
         * row 0 only, so the second row was read from 04170000's own target (fog mask,
         * screen grab: black or a piece of the game scene). The copies of both rows draw
         * into the photo surface (ngx_photo_copy: scissor 0..511 x 0..255). Column 0 is
         * the status box's grab, which stays in 04170000. */
        if (a >= 0x04170000u && a < 0x04170000u + 256u * 2048u && (a - 0x04170000u) / 4u % 512u >= 128u && t.w == 128 && ngx_photos && ngx_photos->drawn) {   /* P59: an inventory photo, from its own surface */
            src = ngx_photos; ox = (a - 0x04170000u) / 4u % 512u; oy = (a - 0x04170000u) / 2048u;
        } else src = ngx_containing(a, &ox, &oy);
        /* P55: the game keeps different things in one VRAM range (the
         * inventory's item photos in the fog mask's buffer 04170000, put there
         * by the CPU). Whoever wrote these bytes last owns them: when the
         * CPU's writes are newer than the frame that last drew into the
         * buffer, the texture is decoded from memory, not the GPU surface. */
        if (src && psp_mem_range_generation(a, ngx_tex_bytes(&t)) > src->mem_serial) {
            ngx_cpu_newer[0]++;
            if (ngx_cpu_newer[1] < 64) { ngx_cpu_newer[1]++; fprintf(stderr, "NGX CPU_NEWER frame=%llu tex=%08X %ux%u fmt=%u target=%08X target_serial=%llu\n", (unsigned long long)ngx_stat[7], (unsigned)a, t.w, t.h, (unsigned)t.fmt, (unsigned)src->fbp, (unsigned long long)src->mem_serial); }
            goto decoded;
        }
        if (!src) { ngx_stat[15]++; if (ngx_stat[15] <= 400) fprintf(stderr, "NGX TEX_NO_TARGET frame=%llu tex=%08X w=%u h=%u fmt=%u target=%08X\n", (unsigned long long)ngx_stat[7], (unsigned)a, t.w, t.h, (unsigned)t.fmt, draw_to ? (unsigned)draw_to->fbp : 0u);
            /* P91: a draw buffer nothing has drawn into yet reads as black, as
             * unwritten VRAM; without a texture the draw took its vertex colour
             * (white): the first frames' copy to the screen showed garbage
             * (P90 frame 1, 106,255,255) and the loading screen's darkened copy
             * of 04170000 went white (P86/P87). */
            goto decoded;   /* P92: what the game put there itself (unwritten VRAM reads as it is) */
        }
        ngx_rows_note(src, 2, (int)(oy + t.h) - 1);
        if (src == draw_to) ngx_self_read = 1;
        if (ngx_bench_frame && ngx_feedback_frame) ngx_bench_fbread(src->fbp, draw_to ? draw_to->fbp : 0u, src == draw_to, src == ngx_cur && src->drawn, src->written_frame == ngx_stat[7] + 1u);
        if (src == draw_to && src == ngx_cur && src->drawn) { ngx_end_scene(); ngx_stat[10]++; ngx_feedback_frame = 1; }   /* read back what this scene drew */
        /* P94: the burning house's haze chain (04170000 read while drawn into,
         * then laid over the scene) went white unless the GPU had finished the
         * scenes it reads: P85's snapshot, waiting after every record, ended
         * dark; P93 without waiting, white. self_reads rose exactly with the
         * white (P92, P93) and are zero elsewhere. In such frames a read of a
         * buffer drawn this frame waits for the GPU. */
        if (ngx_feedback_frame && src->written_frame == ngx_stat[7] + 1u && ngx_serial != ngx_feedback_done) {
            ngx_end_scene(); if (ngx_abf1 != 2 && !ngx_fb_nowait) sceGxmFinish(ctx); else ngx_feedback_nofinish++; ngx_feedback_done = ngx_serial; ngx_feedback_waits++; }
        *out = src->tex; ngx_tex_target = 1; ngx_tex_src = src; ngx_tex_ox = ox; ngx_tex_oy = oy;
        if (draw_to && draw_to->fbp == 0x040D4000u) { ngx_disp_src.valid = 1; ngx_disp_src.decoded = 0; ngx_disp_src.tex = a; ngx_disp_src.src = src->fbp;
            ngx_disp_src.ox = ox; ngx_disp_src.oy = oy; ngx_disp_src.w = src->w; ngx_disp_src.h = src->h; ngx_disp_src.written = src->written_frame; }
        mul[0] = (float)t.w / (float)src->w; mul[1] = (float)t.h / (float)src->h;
        mul[2] = (float)ox / (float)src->w; mul[3] = (float)oy / (float)src->h;
        /* P53: the game's filter, as for decoded textures: a small buffer stretched
         * over world quads shows as blocks when point-sampled. */
        ngx_stat[4]++; goto filter;
    }
decoded:;
    if (draw_to && draw_to->fbp == 0x040D4000u) { ngx_disp_src.valid = 1; ngx_disp_src.decoded = 1; ngx_disp_src.tex = a; ngx_disp_src.src = 0; }
    psp_clut_state c = { tx->clut_addr, tx->clut_format, tx->clut_shift, tx->clut_mask, tx->clut_start << 4 };   /* start in entries, as ge.c passes it */
    const unsigned bytes = ngx_tex_bytes(&t);
    const uint32_t *owned=record->texture_data;
    /* fix textures: a texture over the game thread's budget comes as a stand-in
     * of 1/2 or 1/4 the size per side (ngu_tb_step), told by its byte count. Only
     * the bound image is smaller: uv are normalised, the sampler state the same. */
    unsigned proxy=1;
    if(owned&&record->texture_bytes<(uint64_t)t.w*t.h*4u){
        const uint64_t full=(uint64_t)t.w*t.h*4u;
        proxy=(uint64_t)record->texture_bytes*16u==full?4u:(uint64_t)record->texture_bytes*4u==full?2u:0u;
        if(!proxy)return 0;
    }
    if(owned&&!record->texture_version)return 0;
    const uint64_t gen=owned?(UINT64_C(1)<<63)|record->texture_version:psp_mem_range_generation(a,bytes);
    const uint64_t cgen=!owned&&t.fmt>=4&&t.fmt<=7&&c.addr?psp_mem_range_generation(c.addr,1024):0;
    if(!owned){ngx_read_note(a,bytes,gen,1);if(c.addr&&t.fmt>=4&&t.fmt<=7)ngx_read_note(c.addr,1024,cgen,2);}
    if (ngx_grain(&t, &c, gen, cgen,owned,out)) goto filter;
    ngx_tex *e = NULL;
#if SHO_FIX_CPUTEX
    uint16_t *memo_line;
    e = ngx_tex_find(&t, &c, &memo_line);
#elif SHO_FIX_TEX_RING
    for (unsigned i = 0; i < ngx_ntex; i++)
        if (ngx_slot[i].addr == t.addr && !memcmp(&ngx_texs[i].t, &t, sizeof t) && (t.fmt < 4 || t.fmt > 7 || !memcmp(&ngx_texs[i].c, &c, sizeof c))) { e = &ngx_texs[i]; break; }
#else
    for (unsigned i = 0; i < ngx_ntex; i++)
        if (ngx_texs[i].t.addr == t.addr && !memcmp(&ngx_texs[i].t, &t, sizeof t) && (t.fmt < 4 || t.fmt > 7 || !memcmp(&ngx_texs[i].c, &c, sizeof c))) { e = &ngx_texs[i]; break; }
#endif
#if SHO_DIAG_TEXCOST
    ngx_tc.binds++;
#if !SHO_FIX_CPUTEX
    ngx_tc.walked += e ? (uint64_t)(e - ngx_texs) + 1u : ngx_ntex;
#endif
#endif
    const int particle_alpha=ngx_particle_alpha_state(record);
    if (e && !owned && e->hash && (e->gen != gen || e->cgen != cgen)) {   /* P26: same bytes under a new generation */
        const int same = (e->gen == gen || ngx_tex_hash(a, bytes) == e->hash) &&
                         (e->cgen == cgen || !e->chash || ngx_tex_hash(c.addr, 1024) == e->chash);
        if (same) { e->gen = gen; e->cgen = cgen; ngx_tex_rehash_hits++; } else ngx_tex_rehash_misses++;
    }
    if (e && e->gen == gen && e->cgen == cgen) {
        /* Classified once per version (W1: world alpha tests use it too). */
        if(e->alpha_is_one<0&&owned)
            e->alpha_is_one=ngx_rgba_alpha_is_one(owned,record->texture_bytes,(unsigned)t.w,(unsigned)t.h);
        e->used = ++ngx_clock; *out = e->tex;
#if SHO_FIX_TEX_RING
        ngx_slot[e - ngx_texs].frame = (uint32_t)ngx_stat[7];
#endif
        ngx_texture_alpha_is_one=e->alpha_is_one==1;
        ngx_texture_amin = e->amin; ngx_texture_azero = e->azero_pm;
        (void)particle_alpha;
        ngx_stat[3]++;
#if SHO_FIX_CPUTEX
        fin_slot = (unsigned)(e - ngx_texs);
        fin_state = NGX_FIN_ON | (uint32_t)(tx->min_filter & 1) | (uint32_t)(tx->mag_filter & 1) << 1 | (uint32_t)!!tx->wrap_u << 2 | (uint32_t)!!tx->wrap_v << 3 | (uint32_t)!!ngx_abw1 << 4;
        if ((ngx_fin[fin_slot].state & ~NGX_FIN_HW) == fin_state) {
            *out = ngx_fin[fin_slot].tex; ngx_tex_hw_repeat = (ngx_fin[fin_slot].state & NGX_FIN_HW) != 0;
#if SHO_DIAG_TEXCOST
            ngx_tc.ready++;
#endif
            return 1;
        }
#endif
        goto filter;
    }
    const uint64_t spawn_at = sceKernelGetProcessTimeWide();   /* spawn (diagnostic): a new texture version's conversion */
    const size_t need = (size_t)(t.w > (int)t.stride ? t.w : (int)t.stride) * (size_t)t.h;
    if (!(SHO_FIX_TEX_CHEAP && owned) && ngx_stage_cap < need) { free(ngx_stage); ngx_stage = malloc(need * 4); ngx_stage_cap = ngx_stage ? need : 0; if (!ngx_stage) { ngx_stat[16]++; return 0; } }
    int w, h; size_t padded;
    size_t n;
    const uint64_t nhash = owned ? 0 : ngx_tex_hash(a, bytes);   /* P26: of the bytes about to be decoded */
    const uint64_t nchash = !owned && t.fmt >= 4 && t.fmt <= 7 && c.addr ? ngx_tex_hash(c.addr, 1024) : 0;
    const int fw = t.w / (int)proxy, fh = t.h / (int)proxy;   /* the whole image: the texture's size, or the stand-in's */
    const uint32_t *px = ngx_stage;   /* TEX_CHEAP: the game thread's image is immutable, no copy of it first */
    if(owned){w=fw;h=fh;n=(size_t)w*h;if(SHO_FIX_TEX_CHEAP)px=owned;else memcpy(ngx_stage,owned,n*4u);}
    else n=ngu_decode_texture_image(&t,&c,ngx_stage,ngx_stage_cap,&w,&h,&padded);
    if (!n || w <= 0 || h <= 0) { ngx_stat[16]++; return 0; }
    const uint32_t size = ngx_align((unsigned)(w * h * 4), 256);
#if SHO_FIX_TEX_RING
    uint32_t pool_at = 0; int slot = ngx_ring_take(size, &pool_at) ? ngx_slot_take() : -1;
    if (slot < 0) {   /* all of it in flight: let the GPU finish what uses it, then start over */
        ngx_end_scene(); sceGxmFinish(ctx); ngx_pool_used = 0; ngx_ntex = 0; e = NULL; ngx_stat[14]++;
        ngx_ring_take(size, &pool_at); slot = ngx_slot_take();
    }
    if (e && ngx_slot[e - ngx_texs].end) ngx_slot[e - ngx_texs].addr = NGX_SLOT_DEAD;   /* the old version stays for the frames drawing it */
    e = &ngx_texs[slot];
    ngx_slot[slot].addr = t.addr; ngx_slot[slot].off = pool_at; ngx_slot[slot].end = pool_at + size; ngx_slot[slot].frame = (uint32_t)ngx_stat[7];
    uint8_t *dst = ngx_pool + pool_at;
#else
    if (ngx_pool_used + size > NGX_TEX_POOL || (!e && ngx_ntex == NGX_TEX_MAX)) {   /* full mid-frame: let the GPU finish what uses it, then start over */
        ngx_end_scene(); sceGxmFinish(ctx); ngx_pool_used = 0; ngx_ntex = 0; e = NULL; ngx_stat[14]++;
    }
    if (!e) e = &ngx_texs[ngx_ntex++];
    uint8_t *dst = ngx_pool + ngx_pool_used; ngx_pool_used += size;
#endif
    /* fab47g: a whole power-of-two texture goes in the hardware's swizzle order */
    if (ngx_swz_ok < 0) ngx_swz_selftest();
    const int swz = ngx_swz_now && ngx_swz_ok > 0 && w == fw && h == fh && w >= 8 && h >= 8 && !(w & (w - 1)) && !(h & (h - 1));
    const uint64_t spawn_copy_at = sceKernelGetProcessTimeWide();
    if (swz) { ngx_swz_write((uint32_t *)dst, px, (unsigned)w, (unsigned)h); ngx_swz_textures++; }
    else { memcpy(dst, px, (size_t)w * (size_t)h * 4); ngx_swz_linear++; }
    ngx_spawn_tex[3] += sceKernelGetProcessTimeWide() - spawn_copy_at;
    e->t = t; e->c = c; e->gen = gen; e->cgen = cgen; e->used = ++ngx_clock;
    e->hash = nhash; e->chash = nchash;
#if SHO_FIX_CPUTEX
    ngx_fin[e - ngx_texs].state = 0;   /* e->tex is about to change */
    ngx_tmemo_put(memo_line, (unsigned)(e - ngx_texs));
#endif
    const int linear = w == fw && h == fh && !(w & 7);   /* Fable W1: a linear texture repeats; its rows are 8-texel aligned */
    if ((swz ? sceGxmTextureInitSwizzled(&e->tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, (unsigned)w, (unsigned)h, 0) :
         linear ? sceGxmTextureInitLinear(&e->tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, (unsigned)w, (unsigned)h, 0)
                : sceGxmTextureInitLinearStrided(&e->tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, (unsigned)w, (unsigned)h, (unsigned)w * 4)) < 0) { e->gen = ~0ull; ngx_stat[9]++; return 0; }   /* drawn untextured */
    e->alpha_is_one=ngx_rgba_alpha_is_one(px,n*4u,(unsigned)w,(unsigned)h);   /* W1: every new version, from the cached copy; of a stand-in, of what is bound */
    ngx_texture_alpha_is_one=e->alpha_is_one==1;
    if (!SHO_FIX_TEX_CHEAP || ngx_g3_cfg > 0) ngx_rgba_alpha_stats((const uint8_t *)px, (size_t)w * (size_t)h, &e->amin, &e->azero_pm);   /* world2 diagnostic */
    else e->amin = e->azero_pm = -1;
    ngx_texture_amin = e->amin; ngx_texture_azero = e->azero_pm;
    *out = e->tex; ngx_stat[2]++;
    ngx_spawn_tex[0]++; ngx_spawn_tex[1] += n; ngx_spawn_tex[2] += sceKernelGetProcessTimeWide() - spawn_at;
filter:
    sceGxmTextureSetMinFilter(out, (tx->min_filter & 1) ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(out, (tx->mag_filter & 1) ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT);
    /* Fable W1: a linear decoded texture repeats in the sampler (PSP wrap 0 =
     * repeat, 1 = clamp); otherwise the repeat is the shader's (uWrap) */
    if (!ngx_tex_target && !ngx_abw1 && (sceGxmTextureGetType(out) == SCE_GXM_TEXTURE_LINEAR || sceGxmTextureGetType(out) == SCE_GXM_TEXTURE_SWIZZLED) &&
        sceGxmTextureSetUAddrMode(out, tx->wrap_u ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT) == 0 &&
        sceGxmTextureSetVAddrMode(out, tx->wrap_v ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT) == 0) { ngx_tex_hw_repeat = 1;
#if SHO_FIX_CPUTEX
        if (fin_slot < NGX_TEX_MAX) { ngx_fin[fin_slot].tex = *out; ngx_fin[fin_slot].state = fin_state | NGX_FIN_HW; }
#endif
        return 1; }
    sceGxmTextureSetUAddrMode(out, SCE_GXM_TEXTURE_ADDR_CLAMP);   /* repeat is the shader's (uWrap) */
    sceGxmTextureSetVAddrMode(out, SCE_GXM_TEXTURE_ADDR_CLAMP);
#if SHO_FIX_CPUTEX
    if (fin_slot < NGX_TEX_MAX) { ngx_fin[fin_slot].tex = *out; ngx_fin[fin_slot].state = fin_state; }
#endif
    return 1;
}

/* ---- streams --------------------------------------------------------------- */
#define NGX_SCRATCH (8u << 20)
static uint8_t *ngx_scratch; static uint32_t ngx_scratch_used;   /* expanded sprites and indices, per frame */
static uint8_t *ngx_scratch_bank[2]; static unsigned ngx_scratch_parity;   /* P7: alternate frames */
static uint16_t *ngx_seq;   /* 0..65535 */
static uint64_t ngx_lit_alpha_scaled, ngx_lit_alpha_failed;   /* P37: lit draws whose colour alphas took the ambient light alpha */
static void *ngx_alloc(uint32_t n){
    n = ngx_align(n, 16);
    if (ngx_scratch_used + n > NGX_SCRATCH) return NULL;
    void *p = ngx_scratch + ngx_scratch_used; ngx_scratch_used += n; return p;
}
/* Published CPU-owned GU payload is copied once into the existing GPU
 * scratch arena. It must not be looked up later through its guest address. */
typedef struct {const void *owned;const void *gpu;unsigned bytes;} ngx_owned_upload;
static ngx_owned_upload ngx_owned_uploads[2048];
static const void *ngx_vupload(const void *owned,uint64_t version,unsigned bytes);
static const void *ngx_payload(const void *owned,unsigned bytes,unsigned need,uint64_t version){
    if(!owned||!need||need>bytes)return NULL;
    if(version){const void *g=ngx_vupload(owned,version,bytes);if(g)return g;}
    unsigned slot=((uintptr_t)owned>>4)&2047u;
    for(unsigned k=0;k<8;k++){
        unsigned s=(slot+k)&2047u;ngx_owned_upload *q=&ngx_owned_uploads[s];
        if(q->owned==owned&&q->bytes>=need)return q->gpu;
        if(!q->owned){slot=s;break;}
    }
    void *p=ngx_alloc(need);if(p){
        memcpy(p,owned,need);
        ngx_owned_uploads[slot]=(ngx_owned_upload){owned,p,need};
    }
    return p;
}
/* Game bytes [a, a + n) in GPU memory: copied once, again when they change. */
#define NGX_BUF_POOL (8u << 20)
typedef struct { uint32_t addr, bytes; uint64_t gen, frame; uint8_t *gpu; } ngx_buf;
#define NGX_BUFS 2048
static ngx_buf ngx_bufs[NGX_BUFS]; static unsigned ngx_nbuf;
static uint8_t *ngx_bpool; static uint32_t ngx_bpool_used;
static uint64_t ngx_buf_copied, ngx_buf_hits;
static unsigned ngx_buf_moved, ngx_buf_moved_frame;   /* changed copies this frame; of them, already used this frame (c352) */
static const void *ngx_game(uint32_t a, uint32_t n){
    a &= 0x0FFFFFFFu;
    const void *src = psp_mem_ptr(a, n);
    if (!src || !n) return NULL;
    const uint64_t gen = psp_mem_range_generation(a, n);
    ngx_read_note(a, n, gen, 0);
    const unsigned h = (a >> 4 ^ n) & (NGX_BUFS - 1);
    for (unsigned k = 0; k < 8; k++) {
        ngx_buf *b = &ngx_bufs[(h + k) & (NGX_BUFS - 1)];
        if (b->addr == a && b->bytes == n && b->gpu) {
            if (b->gen != gen) {   /* a new copy: draws already recorded may still read the old one */
                const uint32_t need = ngx_align(n, 16);
                uint8_t *q = ngx_bpool_used + need <= NGX_BUF_POOL ? ngx_bpool + ngx_bpool_used : NULL;
                if (q) ngx_bpool_used += need; else q = ngx_alloc(n);
                if (!q) return NULL;
                memcpy(q, src, n); ngx_buf_copied += n;
                ngx_buf_moved++; if (b->frame == ngx_stat[7]) ngx_buf_moved_frame++;
                b->gpu = q; b->gen = gen;
            } else ngx_buf_hits++;
            b->frame = ngx_stat[7];
            return b->gpu;
        }
        if (!b->gpu) {
            const uint32_t need = ngx_align(n, 16);
            if (ngx_bpool_used + need > NGX_BUF_POOL || ngx_nbuf >= NGX_BUFS * 3 / 4) break;   /* ngx_present starts over next frame */
            b->addr = a; b->bytes = n; b->gen = gen; b->frame = ngx_stat[7]; b->gpu = ngx_bpool + ngx_bpool_used; ngx_bpool_used += need; ngx_nbuf++;
            memcpy(b->gpu, src, n); ngx_buf_copied += n;
            return b->gpu;
        }
    }
    void *p = ngx_alloc(n);   /* no slot: this frame only */
    if (p) { memcpy(p, src, n); ngx_buf_copied += n; }
    return p;
}
/* P4 (Claude, 2026-10-29): a shared cached vertex copy (P3, record
 * vertex_version) is the same bytes in every frame: upload it to GPU memory
 * once, not every frame (NGX TIME vtx 4.2 ms at the truck). It shares the
 * game-bytes pool, which starts over between frames only (after the frame's
 * completion fence), so nothing in flight is overwritten. */
typedef struct { const void *owned; uint64_t version; unsigned bytes; const uint8_t *gpu; } ngx_vup;
#define NGX_VUPS 2048
static ngx_vup ngx_vups[NGX_VUPS]; static unsigned ngx_nvup;
static uint64_t ngx_vup_hits, ngx_vup_kb;
static const void *ngx_vupload(const void *owned,uint64_t version,unsigned bytes){
    const unsigned h=(unsigned)(version*2654435761u)&(NGX_VUPS-1);
    for(unsigned k=0;k<8;k++){
        ngx_vup *u=&ngx_vups[(h+k)&(NGX_VUPS-1)];
        if(u->gpu&&u->version==version&&u->owned==owned&&u->bytes==bytes){ngx_vup_hits++;return u->gpu;}
        if(!u->gpu){
            const uint32_t need=ngx_align(bytes,16);
            if(ngx_bpool_used+need>NGX_BUF_POOL||ngx_nvup>=NGX_VUPS*3/4)return NULL;   /* ngx_present starts over next frame */
            uint8_t *q=ngx_bpool+ngx_bpool_used;ngx_bpool_used+=need;ngx_nvup++;
            memcpy(q,owned,bytes);ngx_vup_kb+=bytes>>10;
            *u=(ngx_vup){owned,version,bytes,q};
            return q;
        }
    }
    return NULL;
}
static uint32_t ngx_col(uint32_t c){ return c; }
#ifdef SHO_N1_CAPTURE
#include "ngx_capture.inc"
#endif
#ifdef SHO_N1_FLOW
#include "ngx_flow.inc"
#endif
#ifdef SHO_N2_CAPTURE
#include "ngx_frame_capture.inc"
#endif

/* ---- uniforms -------------------------------------------------------------- */
#if SHO_DIAG_RECCOST
/* cpu/rec (diagnostic): where a draw's time goes. One draw in 16 reads the clock
 * between ngx_draw's stages; another one in 16 reads it around every uniform set
 * instead. Each figure holds one clock read: PERF NGX_RECCOST prints the clock's
 * own cost (clock_ns) to take off. Without SHO_CPUREC_TIMERS the reserves and
 * sceGxmDraw hold two more each. */
enum { NGX_RC_HEAD, NGX_RC_TEX, NGX_RC_SCENE, NGX_RC_INDEX, NGX_RC_VERTS, NGX_RC_PROG, NGX_RC_VUNI, NGX_RC_FUNI, NGX_RC_STATE, NGX_RC_SUBMIT, NGX_RC_N };
static struct { uint64_t us[NGX_RC_N], n[NGX_RC_N], last, draws, uset_calls, uset_floats, uset_us, uset_draws, indices, verts; unsigned tick; int on, uset_on; } NRC;
#define NGX_RC_BEGIN() do { NRC.on = NRC.uset_on = 0; if (!ngx_smap_pass) { NRC.draws++; const unsigned k_ = ++NRC.tick & 15u; \
    if (k_ == 0u) { NRC.on = 1; NRC.last = ngx_now(); } else if (k_ == 8u) { NRC.uset_on = 1; NRC.uset_draws++; } } } while (0)
#define NGX_RC(s) do { if (NRC.on) { const uint64_t t_ = ngx_now(); NRC.us[s] += t_ - NRC.last; NRC.n[s]++; NRC.last = t_; } } while (0)
#define NGX_RC_COUNT(i, v) do { if (!ngx_smap_pass) { NRC.indices += (i); NRC.verts += (v); } } while (0)
#else
#define NGX_RC_BEGIN() ((void)0)
#define NGX_RC(s) ((void)0)
#define NGX_RC_COUNT(i, v) ((void)0)
#endif
#if SHO_CPUREC_USET
/* A default uniform is plain words at its resource index, for the float4 and
 * float4[] parameters ngx has: that is what the probe below checks, per
 * parameter, against the real call, so nothing here rests on the layout being
 * as assumed. A parameter stored any other way (half, packed array) fails the
 * compare and keeps the call. n floats only: every ngx_uset writes from 0. */
#define NGX_UFAST 4096u
#define NGX_UFAST_WORDS 2048u
typedef struct { const SceGxmProgramParameter *p; int32_t off; uint32_t n; } ngx_ufast_e;
static ngx_ufast_e ngx_ufasts[NGX_UFAST];
static uint64_t ngx_ufast_hits, ngx_ufast_calls; static unsigned ngx_ufast_good, ngx_ufast_bad;
static int ngx_ufast_probe(const SceGxmProgramParameter *p, unsigned n){
    static uint32_t buf[NGX_UFAST_WORDS] __attribute__((aligned(16)));
    static union { uint32_t w[256]; float f[256]; } src;
    const unsigned res = sceGxmProgramParameterGetResourceIndex(p);
    if (!n || n > 256u || res + n * 4u > NGX_UFAST_WORDS) return -1;   /* room for a layout that spreads the values out */
    for (unsigned i = 0; i < NGX_UFAST_WORDS; i++) buf[i] = 0xA5A5A5A5u;
    for (unsigned i = 0; i < n; i++) src.w[i] = 0x3F800001u + i * 0x00012345u;
    src.w[0] = 0x80000000u; if (n > 1) src.w[1] = 0x00000001u;   /* minus zero, a denormal: bits pass untouched or the call stays */
    if (sceGxmSetUniformDataF(buf, p, 0, n, src.f) < 0) return -1;
    for (unsigned i = 0; i < NGX_UFAST_WORDS; i++) if (buf[i] != (i >= res && i < res + n ? src.w[i - res] : 0xA5A5A5A5u)) return -1;
    return (int)res;
}
static inline int ngx_ufast_off(const SceGxmProgramParameter *p, unsigned n){
    const unsigned h = (uint32_t)((uintptr_t)p >> 4) * 2654435761u >> 20;
    for (unsigned k = 0; k < 8u; k++) {
        ngx_ufast_e *e = &ngx_ufasts[(h + k) & (NGX_UFAST - 1u)];
        if (e->p == p) return e->n == n ? e->off : -1;
        if (!e->p) { e->p = p; e->n = n; e->off = ngx_ufast_probe(p, n); if (e->off >= 0) ngx_ufast_good++; else ngx_ufast_bad++; return e->off; }
    }
    return -1;
}
#endif
/* A uniform the compiler dropped has no parameter: GXM faults on NULL. */
#if SHO_CPUREC_USET || SHO_DIAG_RECCOST
static void ngx_uset(void *u, const SceGxmProgramParameter *p, unsigned n, const float *v){
    if (!p) return;
#if SHO_DIAG_RECCOST
    const uint64_t t_uset = NRC.uset_on ? ngx_now() : 0; NRC.uset_calls++; NRC.uset_floats += n;
#endif
#if SHO_CPUREC_USET
    const int off = u ? ngx_ufast_off(p, n) : -1;
    if (off >= 0) {
        float *d = (float *)u + off; ngx_ufast_hits++;
        if (n == 4u) memcpy(d, v, 16); else memcpy(d, v, n * sizeof *v);
    } else { ngx_ufast_calls++; sceGxmSetUniformDataF(u, p, 0, n, v); }
#else
    sceGxmSetUniformDataF(u, p, 0, n, v);
#endif
#if SHO_DIAG_RECCOST
    if (NRC.uset_on) NRC.uset_us += ngx_now() - t_uset;
#endif
    if (ngx_g3_rec) ngx_g3_uniform(u, p, n, v); if (ngx_w2_live) ngx_w2_uniform(u, p, n, v);
}
#else
static void ngx_uset(void *u, const SceGxmProgramParameter *p, unsigned n, const float *v){
    if (p) { sceGxmSetUniformDataF(u, p, 0, n, v); if (ngx_g3_rec) ngx_g3_uniform(u, p, n, v); if (ngx_w2_live) ngx_w2_uniform(u, p, n, v); } }
#endif
/* P5: the last fog mask was the native pass (sho_flash293_fog_mask_native). */
volatile int sho_ngx_vfog_live;
#include "ngx_vfog.inc"
#if SHO_CPUREC_RGB
static float ngx_u8f[256];   /* (float)i / 255.0f, the same division, made once (ngx_init) */
#define NGX_U8F(x) ngx_u8f[(x)]
static void ngx_rgb(float *o, uint32_t c, float a){ o[0] = ngx_u8f[c & 0xFF]; o[1] = ngx_u8f[c >> 8 & 0xFF]; o[2] = ngx_u8f[c >> 16 & 0xFF]; o[3] = a; }
#else
#define NGX_U8F(x) ((float)(x) / 255.0f)
static void ngx_rgb(float *o, uint32_t c, float a){ o[0] = (c & 0xFF) / 255.0f; o[1] = (c >> 8 & 0xFF) / 255.0f; o[2] = (c >> 16 & 0xFF) / 255.0f; o[3] = a; }
#endif
static void ngx_rows43(float *o, const ngu_m43 *m){ for (int r = 0; r < 4; r++) { o[r * 4] = m->r[r][0]; o[r * 4 + 1] = m->r[r][1]; o[r * 4 + 2] = m->r[r][2]; o[r * 4 + 3] = 0; } }
static void ngx_vertex_uniforms(const ngu_record *rec, const ngx_vfmt *f, const float uvmul[4], int through){
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT]; const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    void *u; CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx, &u));
    const uint32_t vt = rec->vtype;
    static const float pscale[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 }, tscale[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 };
    const unsigned tc = vt & 3, nrm = vt >> 5 & 3, pos = vt >> 7 & 3, wt = vt >> 9 & 3;
    const float sc[4] = { through ? 1.0f : pscale[pos], through ? 1.0f : tscale[tc], pscale[nrm], tscale[wt] };
    ngx_uset(u, ngx_vu->uScale, 4, sc);
    const unsigned colk = vt >> 2 & 7;
    const float kind[4] = { colk == 7 ? 1.0f : colk >= 4 ? (float)(colk - 2) : 0.0f, wt ? (float)((vt >> 14 & 7) + 1) : 0.0f, (float)through,
                            !through && (r->enable >> NGU_LIGHTING & 1) ? 1.0f : 0.0f };
    ngx_uset(u, ngx_vu->uKind, 4, kind);
    const ngx_target *t = ngx_cur;
    const float tg[4] = { 2.0f / (float)t->w, 2.0f / (float)t->h, 0, 0 };
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tgz[4] = { tg[0], tg[1], zs / 65535.0f, zc / 65535.0f };
    ngx_uset(u, ngx_vu->uTarget, 4, tgz);
    float uv[4];
    if (through) { uv[0] = 1.0f / (float)(1 << tx->w[0]) * uvmul[0]; uv[1] = 1.0f / (float)(1 << tx->h[0]) * uvmul[1]; uv[2] = uvmul[2]; uv[3] = uvmul[3]; }
    else if (tx->map_mode == 1) { uv[0] = uvmul[0]; uv[1] = uvmul[1]; uv[2] = uvmul[2]; uv[3] = uvmul[3]; }
    else { uv[0] = tx->uv_scale[0] * uvmul[0]; uv[1] = tx->uv_scale[1] * uvmul[1]; uv[2] = tx->uv_off[0] * uvmul[0] + uvmul[2]; uv[3] = tx->uv_off[1] * uvmul[1] + uvmul[3]; }
    ngx_uset(u, ngx_vu->uUv, 4, uv);
#ifdef SHO_N1_FLOW
    if(ngx_flow.active)memcpy(ngx_flow.bound_uv,uv,sizeof uv);
#endif
#ifdef SHO_N1_CAPTURE
    if (ngx_n1_active) memcpy(ngx_n1_uv, uv, sizeof uv);
#endif
    float c[4];
    ngx_rgb(c, l->ambient, NGX_U8F(l->ambient >> 24));
    if (!through && (r->enable >> NGU_LIGHTING & 1)) c[3] *= NGX_U8F(l->light_ambient >> 24);   /* P37: lit alpha x ambient light alpha (see ngx_draw) */
    ngx_uset(u, ngx_vu->uMatAmb, 4, c);
    if (through) return;
    float m[16];
    ngx_rows43(m, &x->world); ngx_uset(u, ngx_vu->uWorld, 16, m);
    ngx_rows43(m, &v->view); ngx_uset(u, ngx_vu->uView, 16, m);
    const float tgen[4] = { (float)tx->map_mode, (float)tx->proj_mode, 0, 0 };
    ngx_uset(u, ngx_vu->uTexGen, 4, tgen);
    if (tx->map_mode == 1) { ngx_rows43(m, &v->texmtx); ngx_uset(u, ngx_vu->uTexMtx, 16, m); }
    if (ngx_smap_pass) ngx_uset(u, ngx_vu->uLightVP, 16, ngx_smap_vp);
    else if (NL.beam && NL.active && ngx_lamp_lc && ngx_cur_variant) { float lc[16]; ngx_lc_vp(lc); ngx_uset(u, ngx_vu->uLightVP, 16, lc); }
    else if (NL.beam && NL.active) ngx_uset(u, ngx_vu->uLightVP, 16, ngx_lp.light_vp);
    else { static const float off[16] = { 0 }; ngx_uset(u, ngx_vu->uLightVP, 16, off); }
    ngx_uset(u, ngx_vu->uProj, 16, &v->proj.r[0][0]);
    if (wt) { float b[128]; for (int i = 0; i < 8; i++) ngx_rows43(b + i * 16, &x->bone[i]); ngx_uset(u, ngx_vu->uBone, 128, b); }
    const float scr[4] = { v->vp_scale[0], v->vp_scale[1], v->vp_centre[0] - v->off[0], v->vp_centre[1] - v->off[1] };
    ngx_uset(u, ngx_vu->uScreen, 4, scr);
    ngx_rgb(c, l->diffuse, 1); ngx_uset(u, ngx_vu->uMatDif, 4, c);
    ngx_rgb(c, l->specular, 1); ngx_uset(u, ngx_vu->uMatSpec, 4, c);
    ngx_rgb(c, l->emissive, 1); ngx_uset(u, ngx_vu->uMatEmi, 4, c);
    ngx_rgb(c, l->light_ambient, NGX_U8F(l->light_ambient >> 24)); ngx_uset(u, ngx_vu->uAmbient, 4, c);
    if (kind[3] > 0.5f) {
        float lt[28 * 4], on[4];
        for (int i = 0; i < 4; i++) {
            const ngu_lamp *a = &l->light[i]; float *o = lt + i * 28;
            on[i] = (float)(r->enable >> (NGU_LIGHT0 + i) & 1);
            o[0] = a->pos[0]; o[1] = a->pos[1]; o[2] = a->pos[2]; o[3] = 0;
            o[4] = a->dir[0]; o[5] = a->dir[1]; o[6] = a->dir[2]; o[7] = 0;
            o[8] = a->atten[0]; o[9] = a->atten[1]; o[10] = a->atten[2]; o[11] = 0;
            ngx_rgb(o + 12, a->ambient, 1); ngx_rgb(o + 16, a->diffuse, 1); ngx_rgb(o + 20, a->specular, 1);
            o[24] = (float)a->type; o[25] = (float)a->comps; o[26] = a->spot_exp; o[27] = a->spot_cutoff;
        }
        ngx_uset(u, ngx_vu->uLight, 28 * 4, lt);
        ngx_uset(u, ngx_vu->uLightOn, 4, on);
    }
    const float fog[4] = { r->fog_far, r->fog_dist, (float)(r->enable >> NGU_FOG & 1), (float)l->update };
    ngx_uset(u, ngx_vu->uFog, 4, fog);
}
static void ngx_fragment_uniforms(const ngu_record *rec, int textured){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
    const float t[4] = { (float)textured, (float)tx->func, (float)tx->alpha, (float)tx->dbl };
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uTex : NX.uTex, 4, t);
    float c[4]; ngx_rgb(c, tx->env, 1); ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uEnv : NX.uEnv, 4, c);
    ngx_rgb(c, r->fog_color, 1); ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uFogCol : NX.uFogCol, 4, c);
    const float a[4] = { (float)(r->enable >> NGU_ALPHA_TEST & 1), (float)r->alpha_func, (float)r->alpha_ref, 0 };
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uAlpha : NX.uAlpha, 4, a);
    float fx[4] = { 1, 1, 1, 1 };
    if ((r->enable >> NGU_BLEND & 1) && r->blend_src >= 10 && ngx_blend_force != 1) ngx_rgb(fx, r->blend_fix_src, 1);
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uFix : NX.uFix, 4, fx);
    const float wr[4] = { (float)(textured && !ngx_tex_target && !ngx_tex_hw_repeat && !tx->wrap_u), (float)(textured && !ngx_tex_target && !ngx_tex_hw_repeat && !tx->wrap_v), (float)ngx_diag_out, 0 };
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uWrap : NX.uWrap, 4, wr);
#if SHO_FIX_CHAIND
    if (ngx_vkey == NGX_V_SHQ) { const float us[4] = { ngx_shq_now / 128.0f, ngx_shq_now / 128.0f, 0, 0 }; ngx_uset(u, ngx_shq_var.u.uWrap, 4, us); }   /* the program's uWrap is the tap radius, uv of the 128 game pixels */
#endif
    const float bm[4] = { (float)(NL.beam && rec->kind == NGU_REC_DRAW && ngx_gdiag != 1), (float)NL.active, NL.colour, 0 };   /* Fable L1: the lamp colour */
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uBeam : NX.uBeam, 4, bm);
    const float sh[4] = { ngx_smap_pass ? 1.0f : NL.beam && NL.active && NL.shadow_frame && ngx_smap_drawn ? 2.0f : 0.0f, ngx_smap_k * ngx_abshadow_k, ngx_abshadow_tap * 0.5f / (float)NGX_SMAP_SIZE, 0 };
    ngx_uset(u, ngx_cur_fp ? ngx_cur_fp->uShadow : NX.uShadow, 4, sh);
}
static void ngx_raster_state(const ngu_raster *r, const ngu_view *v){
    static const SceGxmDepthFunc df[8] = { SCE_GXM_DEPTH_FUNC_NEVER, SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_FUNC_EQUAL, SCE_GXM_DEPTH_FUNC_NOT_EQUAL,
        SCE_GXM_DEPTH_FUNC_LESS, SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL };
    /* GXM's stencil functions are their own enum (bits 25..27), not the depth one's (22..24) */
    static const SceGxmStencilFunc sf[8] = { SCE_GXM_STENCIL_FUNC_NEVER, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_FUNC_NOT_EQUAL,
        SCE_GXM_STENCIL_FUNC_LESS, SCE_GXM_STENCIL_FUNC_LESS_EQUAL, SCE_GXM_STENCIL_FUNC_GREATER, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL };
    static const SceGxmStencilOp so[8] = { SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_INVERT,
        SCE_GXM_STENCIL_OP_INCR, SCE_GXM_STENCIL_OP_DECR, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP };
    const int has_ds = ngx_cur && ngx_cur_depth != NULL;   /* buffers without depth (2D work areas) ignore the tests */
    const int zt = has_ds && (r->enable >> NGU_DEPTH_TEST & 1), st = has_ds && (r->enable >> NGU_STENCIL_TEST & 1);
    sceGxmSetFrontDepthFunc(ctx, zt ? df[r->depth_func & 7] : SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, zt && r->depth_write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    if (st) sceGxmSetFrontStencilFunc(ctx, sf[r->stencil_func & 7], so[r->stencil_fail & 7], so[r->stencil_zfail & 7], so[r->stencil_zpass & 7],
                                      (uint8_t)r->stencil_mask, (uint8_t)~(r->pixel_mask >> 24));   /* the stencil is the alpha the pixel mask leaves writable */
    else sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0, 0);
    sceGxmSetFrontStencilRef(ctx, (uint8_t)r->stencil_ref);
    const unsigned s = (unsigned)scale;
    int x0 = v->scissor[0], y0 = v->scissor[1], x1 = v->scissor[2], y1 = v->scissor[3];
    if (x1 < x0 || y1 < y0) { x0 = y0 = 0; x1 = 479; y1 = 271; }
    const int mw = ngx_cur ? (int)ngx_cur->w - 1 : 479, mh = ngx_cur ? (int)ngx_cur->h - 1 : 271;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > mw) x1 = mw; if (y1 > mh) y1 = mh;
    if (x1 < x0 || y1 < y0) { x0 = x1 = y0 = y1 = 0; }
    ngx_sc_clip((unsigned)x0 * s, (unsigned)y0 * s, (unsigned)(x1 + 1) * s - 1, (unsigned)(y1 + 1) * s - 1);   /* scenes: shifted in an own surface */
    if (ngx_gdiag == 3 || ngx_ab78 == 2) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, 0, 0);
}

/* ---- records ------------------------------------------------------------- */
static const SceGxmPrimitiveType ngx_prim[8] = { SCE_GXM_PRIMITIVE_POINTS, SCE_GXM_PRIMITIVE_LINES, SCE_GXM_PRIMITIVE_LINES,
    SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_PRIMITIVE_TRIANGLE_FAN, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLES };
static int ngx_trace;
#define NGX_TRACE(...) do { if (ngx_trace) { fprintf(stderr, __VA_ARGS__); fflush(stderr); } } while (0)
static const void *ngx_host_verts;
static uint64_t ngx_particle_alpha_removed,ngx_particle_alpha_retained;
static unsigned ngx_particle_variant(const ngu_record *record,const void *vertices,
        size_t bytes,unsigned stride,int colour_offset,unsigned vertex_count,
        unsigned key,int texture_alpha_is_one,int diagnostic){
    if(key!=9u||diagnostic)return key;
    return ngx_particle_alpha_is_redundant(record,vertices,bytes,stride,
        colour_offset,vertex_count,texture_alpha_is_one)?1u:key;
}
#include "ngx_world_alpha.inc"
#include "ngx_sh1.inc"
/* VS1: the vertex variant of a draw (ngx_vvariant_get); the values the
 * generic program reads from uKind, uLightOn, uLight[].x, uFog.zw, uTexGen,
 * and whether the flashlight projection is live (uLightVP nonzero). */
static uint32_t ngx_vv_key(const ngu_record *rec, int through){
    const uint32_t vt = rec->vtype; const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    const ngu_texture *tx = rec->blk[NGU_BLK_TEX]; const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT];
    const unsigned colk = vt >> 2 & 7;
    uint32_t k = colk == 7 ? 1u : colk >= 4 ? colk - 2u : 0u;
    if (through) return k | 1u << 3;
    const unsigned wt = vt >> 9 & 3;
    k |= (wt ? (vt >> 14 & 7) + 1u : 0u) << 4;
    if (r->enable >> NGU_LIGHTING & 1) {
        k |= 1u << 8;
        for (unsigned i = 0; i < 4; i++) if (r->enable >> (NGU_LIGHT0 + i) & 1) {
            const float type = (float)l->light[i].type;
            k |= 1u << (9 + i) | (type < 0.5f ? 0u : type > 1.5f ? 2u : 1u) << (13 + 2 * i);
        }
        k |= (l->update & 3u) << 21;
    }
    if (r->enable >> NGU_FOG & 1) k |= 1u << 23;
    if (tx->map_mode == 1) k |= 1u << 24 | (tx->proj_mode < 3 ? (uint32_t)tx->proj_mode : 3u) << 25;
    if (ngx_smap_pass || NL.beam) k |= 1u << 27;   /* P25: the V_BEAM fragment reads lh with the lamp off too */
    return k;
}
static void ngx_draw(const ngu_record *rec);
static int ngx_smoke_match(const ngu_record *rec); static int ngx_smoke_draw(const ngu_record *rec);   /* fab44: ngx_smoke_half.inc */
/* One vertex component of kind k (1 8-bit, 2 16-bit, 3 float). */
static float ngx_comp(const uint8_t *p, unsigned k, int sgn){
    if (k == 3) { float v; memcpy(&v, p, 4); return v; }
    if (k == 2) { uint16_t v; memcpy(&v, p, 2); return sgn ? (float)(int16_t)v : (float)v; }
    return sgn ? (float)(int8_t)*p : (float)*p;
}
static void ngx_lampcull_frame(void){
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (NLC.last) NLC.wall += now - NLC.last;
    NLC.last = now; NLC.frames++; NLC.finish += ngx_tm[3]; NLC.lamp_frames += NL.active != 0;
    const int on = (int)(ngx_stat[7] >> 9 & 1u);
    if (on != NLC.on) {
        if (NLC.frames > 1) fprintf(stderr, "NGX LAMPCULL frame=%llu on=%d frames=%llu lamp_frames=%llu frame_us=%llu finish_us=%llu beam=%llu culled=%llu verts=%llu test_us=%llu\n",
            (unsigned long long)ngx_stat[7], NLC.on, (unsigned long long)NLC.frames, (unsigned long long)NLC.lamp_frames,
            (unsigned long long)(NLC.wall / NLC.frames), (unsigned long long)(NLC.finish / NLC.frames), (unsigned long long)NLC.beam,
            (unsigned long long)NLC.culled, (unsigned long long)NLC.verts, (unsigned long long)NLC.test_us);
        const uint64_t last = NLC.last; memset(&NLC, 0, sizeof NLC); NLC.last = last; NLC.on = on;
    }
}
/* 3D sprites (GU_SPRITES with transformed vertices): the PSP projects the two
 * corners and fills the screen rectangle between them; so does this, then
 * draws the rectangles in screen space. */
static void ngx_sprites3d(const ngu_record *rec, const ngx_vfmt *f, const uint8_t *vp, unsigned n){
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    const uint32_t vt = rec->vtype; const unsigned tc = vt & 3, col = vt >> 2 & 7, pos = vt >> 7 & 3, st = f->stride;
    static const float sc[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 };
    const unsigned rects = n / 2;
    /* Write final GPU quad streams once. The old path first packed endpoint
     * pairs, then recursively allocated and expanded them a second time. */
    float *o = ngx_alloc(rects * 4 * 6 * sizeof(float));
    uint16_t *ix=ngx_alloc(rects*6*sizeof(uint16_t));
    if (!o||!ix) { ngx_stat[1]++; return; }
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }
    const float tw = (float)(1 << (tx->w[0] & 15)), th = (float)(1 << (tx->h[0] & 15));
    unsigned out = 0;
    for (unsigned k = 0; k < rects; k++) {
        float c[2][6]; int ok = 1;
        for (unsigned j = 0; j < 2 && ok; j++) {
            const uint8_t *a = vp + (2 * k + j) * st;
            const unsigned ps = ngx_nsz[pos];
            float p3[3]; for (int i = 0; i < 3; i++) p3[i] = ngx_comp(a + f->off_p + i * ps, pos, 1) * sc[pos];
            float w3[3], e3[3], cl[4];
            for (int i = 0; i < 3; i++) w3[i] = p3[0] * x->world.r[0][i] + p3[1] * x->world.r[1][i] + p3[2] * x->world.r[2][i] + x->world.r[3][i];
            for (int i = 0; i < 3; i++) e3[i] = w3[0] * v->view.r[0][i] + w3[1] * v->view.r[1][i] + w3[2] * v->view.r[2][i] + v->view.r[3][i];
            for (int i = 0; i < 4; i++) cl[i] = e3[0] * v->proj.r[0][i] + e3[1] * v->proj.r[1][i] + e3[2] * v->proj.r[2][i] + v->proj.r[3][i];
            if (cl[3] <= 1e-6f) { ok = 0; break; }
            c[j][3] = v->vp_centre[0] - v->off[0] + v->vp_scale[0] * cl[0] / cl[3];
            c[j][4] = v->vp_centre[1] - v->off[1] + v->vp_scale[1] * cl[1] / cl[3];
            c[j][5] = zc + zs * cl[2] / cl[3];
            float u = 0, w = 0;
            if (tc) { const unsigned ts = ngx_tsz[tc]; u = ngx_comp(a + f->off_t, tc, 0) * sc[tc]; w = ngx_comp(a + f->off_t + ts, tc, 0) * sc[tc]; }
            c[j][0] = (u * tx->uv_scale[0] + tx->uv_off[0]) * tw; c[j][1] = (w * tx->uv_scale[1] + tx->uv_off[1]) * th;
            uint32_t rgba = l->ambient;
            if (col == 7) memcpy(&rgba, a + f->off_c, 4); else if (col) rgba = 0xFFFFFFFFu;
            memcpy(&c[j][2], &rgba, 4);
        }
        if (!ok) continue;
        sho_ngx_sprite_quad(o+out*4*6,c[0],c[1]);
        unsigned base=(out%8192u)*4;
        static const unsigned corner[6]={0,1,2,1,3,2};
        for(unsigned j=0;j<6;j++)ix[out*6+j]=(uint16_t)(base+corner[j]);
        out++;
    }
    if (!out) return;
    ngu_record fake = *rec;
    fake.prim = 3;fake.vtype=1u<<23|3u|7u<<2|3u<<7|2u<<11;fake.vaddr=1;fake.iaddr=0;
    /* Keep both index values and record count inside their native 16-bit
     * limits even for a large batch. Ordinary small batches remain one draw. */
    for(unsigned first=0;first<out;first+=8192u){
        unsigned count=out-first;if(count>8192u)count=8192u;
        fake.count=(uint16_t)(count*6);fake.index_data=ix+first*6;fake.index_bytes=count*6*2;
        ngx_host_verts=o+first*4*6;ngx_draw(&fake);
    }
    ngx_host_verts = NULL;
    ngx_stat[13]++;
}
/* The native flashlight (flash293 markers), as light293.inc: inside
 * SHADOW_BEGIN/END the game's light-view pass (its first draw gives the beam
 * matrix, its draws are dropped: no shadow map yet); between BEGIN and END
 * every 3D draw into the 512-wide 8888 frame gets the beam. Outdoors there is
 * no light-view pass and the beam comes from the lamp matrix and cone. */
static uint64_t ngx_light_stat[4];   /* markers, beam draws, shadow draws dropped, lamp frames */
static void ngx_vfog_sprites(const ngu_record *rec, const sho_flash293_light *l);   /* fab42: ngx_vfog_pass.inc */
static void ngx_light_mark(const ngu_record *rec){
    sho_flash293_light l;
    if (!sho_flash293_slot(rec->vaddr, rec->vtype, &l)) return;
    ngx_light_stat[0]++;
    switch (l.kind) {
    case SHO_FLASH293_SHADOW_BEGIN: NL.in_shadow = 1; NL.shadow_first = 1; NL.shadow_ok = 0; ngx_smap_drawn = 0; ngx_smap_fbw = 0; break;
    case SHO_FLASH293_SHADOW_END: NL.in_shadow = 0; NL.shadow_frame = NL.shadow_ok; break;
    case SHO_FLASH293_BEGIN:
        NL.scene = 1; NL.active = l.active != 0; NL.vp_ok = NL.active && NL.shadow_frame; NL.colour = l.colour;
        if (NL.active && !NL.shadow_frame) { NL.vp_ok = sho_light_from_lamp(&ngx_lp, l.lamp, l.origin, l.cone); ngx_light_stat[3] += NL.vp_ok; }
        if (!NL.active) NL.vp_ok = 1;
        break;
    case SHO_FLASH293_END: NL.scene = 0; NL.shadow_frame = 0; break;
    case SHO_FLASH293_FOG: ngx_vfog_mark(&l); break;
    case SHO_FLASH293_SPRITES: ngx_vfog_sprites(rec, &l); break;
    }
}
/* The light-view pass's first draw: projection x view (GE world -> light clip). */
static float ngx_scene_to_light[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };   /* scene world -> light-view world, kept from the last match */
static void ngx_m43_cols(float *o, const ngu_m43 *m){   /* column-major 4x4 of a GE 4x3 */
    for (int c = 0; c < 4; c++) { for (int y = 0; y < 3; y++) o[c * 4 + y] = m->r[c][y]; o[c * 4 + 3] = c == 3 ? 1.0f : 0.0f; }
}
static void ngx_mul44(float *o, const float *a, const float *b){
    float r[16]; for (int c = 0; c < 4; c++) for (int y = 0; y < 4; y++) { float v = 0; for (int k = 0; k < 4; k++) v += a[k * 4 + y] * b[c * 4 + k]; r[c * 4 + y] = v; }
    memcpy(o, r, sizeof r);
}
static int ngx_inv_affine(float *o, const float *m){
    const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (det > -1e-12f && det < 1e-12f) return 0;
    const float k = 1.0f / det;
    float r[16] = { 0 };
    r[0] = (e * i - f * h) * k; r[4] = (c * h - b * i) * k; r[8] = (b * f - c * e) * k;
    r[1] = (f * g - d * i) * k; r[5] = (a * i - c * g) * k; r[9] = (c * d - a * f) * k;
    r[2] = (d * h - e * g) * k; r[6] = (b * g - a * h) * k; r[10] = (a * e - b * d) * k;
    for (int y = 0; y < 3; y++) r[12 + y] = -(r[y] * m[12] + r[4 + y] * m[13] + r[8 + y] * m[14]);
    r[15] = 1; memcpy(o, r, sizeof r); return 1;
}
/* Objects drawn in both passes (same vertices, no bones) give the map between the
 * two worlds; instances of one mesh pair up wrongly, so the map most pairs agree
 * on wins. */
static int ngx_light_match(const ngu_record *first){   /* Fable L2: 1 when this frame matched */
    if (!ngx_frame_rec || first < ngx_frame_rec || first >= ngx_frame_rec + ngx_frame_n) return 0;
    const ngu_record *end = ngx_frame_rec + ngx_frame_n;
    static float cand[16][16]; unsigned nc = 0;
    for (const ngu_record *sp = first; sp < end && sp->kind != NGU_REC_LIGHT && nc < 16; sp++) {
        if (sp->kind != NGU_REC_DRAW || (sp->vtype >> 9 & 3) || (sp->vtype >> 23 & 1)) continue;
        for (const ngu_record *q = sp + 1; q < end; q++) {
            const ngu_raster *qr = q->blk[NGU_BLK_RASTER];
            if ((q->kind != NGU_REC_DRAW && q->kind != NGU_REC_NATIVE) || q->vaddr != sp->vaddr || qr->fbw != 512 || qr->psm != 3 || (q->vtype >> 23 & 1)) continue;
            float ws[16], wm[16], im[16];
            ngx_m43_cols(ws, &((const ngu_xform *)sp->blk[NGU_BLK_XFORM])->world); ngx_m43_cols(wm, &((const ngu_xform *)q->blk[NGU_BLK_XFORM])->world);
            if (ngx_inv_affine(im, wm)) ngx_mul44(cand[nc++], ws, im);
            break;
        }
    }
    unsigned best = 0, best_votes = 0;
    for (unsigned i = 0; i < nc; i++) {
        unsigned votes = 0;
        for (unsigned j = 0; j < nc; j++) { float d = 0; for (int k = 0; k < 16; k++) { const float e = cand[i][k] - cand[j][k]; d += e < 0 ? -e : e; } votes += d < 0.02f; }
        if (votes > best_votes) { best_votes = votes; best = i; }
    }
    if (!nc || best_votes < 2) { fprintf(stderr, "NGX light match none pairs=%u votes=%u\n", nc, best_votes); return 0; }
    const float *c = cand[best];
    float dc = 0; for (int k = 0; k < 16; k++) { const float e = c[k] - ngx_scene_to_light[k]; dc += e < 0 ? -e : e; }
    memcpy(ngx_scene_to_light, c, sizeof ngx_scene_to_light);
    if (dc > 0.05f) fprintf(stderr, "NGX light match pairs=%u votes=%u scene->light t=%.3f,%.3f,%.3f diag=%.4f,%.4f,%.4f\n", nc, best_votes, c[12], c[13], c[14], c[0], c[5], c[10]);
    return 1;
}
static void ngx_light_view(const ngu_record *first, const ngu_view *v){
    psp_xform_state xs; memset(&xs, 0, sizeof xs);
    xs.world[0] = xs.world[4] = xs.world[8] = 1.0f;
    memcpy(xs.view, &v->view.r[0][0], sizeof xs.view); memcpy(xs.proj, &v->proj.r[0][0], sizeof xs.proj);
    xs.vp_xs = v->vp_scale[0]; xs.vp_ys = v->vp_scale[1];
    xs.vp_zs = (v->depth_range[1] - v->depth_range[0]) * 0.5f; xs.vp_zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    NL.shadow_ok = xs.proj[11] < -0.9f && sho_light_view_from(&ngx_lp, &xs);
    ngx_smap_k = xs.vp_zs / 65535.0f;
    if (NL.shadow_ok) {
        memcpy(ngx_smap_vp, ngx_lp.light_vp, sizeof ngx_smap_vp);
        /* Fable L2: without a match this frame the map is a previous scene's (the boss
         * arena has no unskinned pairs: the beam came from nowhere). No shadow map then;
         * SHADOW_END leaves shadow_frame 0 and BEGIN aims the beam from the lamp matrix. */
        if (!ngx_light_match(first)) NL.shadow_ok = 0;
        else ngx_mul44(ngx_lp.light_vp, ngx_smap_vp, ngx_scene_to_light);   /* the scene's draws: their world -> light clip */
    }
    static float last_ys, last_zs;
    if (xs.vp_ys != last_ys || xs.vp_zs != last_zs) { last_ys = xs.vp_ys; last_zs = xs.vp_zs;
        fprintf(stderr, "NGX light view vp=%g,%g centre=%g,%g off=%g,%g depth=%g..%g ok=%d\n", v->vp_scale[0], v->vp_scale[1], v->vp_centre[0], v->vp_centre[1],
                v->off[0], v->off[1], v->depth_range[0], v->depth_range[1], NL.shadow_ok); }
}
/* The shadow map's buffer, made on first use. */
static ngx_target *ngx_smap_target(void){
    static int failed;
    if (!ngx_smap && !failed) { ngx_smap = ngx_new_target(NGX_SMAP_FBP, NGX_SMAP_SIZE, NGX_SMAP_SIZE, 4, NGX_SMAP_SIZE); failed = !ngx_smap;
        if (ngx_smap) { sceGxmTextureSetMinFilter(&ngx_smap->tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&ngx_smap->tex, SCE_GXM_TEXTURE_FILTER_POINT); } }
    return ngx_smap;
}
/* The light-view pass's view onto the whole shadow map: light clip -1..1 fills it, +y at the top. */
static void ngx_smap_view(ngu_view *sv, const ngu_view *v){
    *sv = *v; const float h = (float)NGX_SMAP_SIZE * 0.5f;
    sv->vp_scale[0] = h; sv->vp_scale[1] = -h; sv->vp_centre[0] = sv->vp_centre[1] = h; sv->off[0] = sv->off[1] = 0;
    sv->scissor[0] = sv->scissor[1] = 0; sv->scissor[2] = sv->scissor[3] = (int)NGX_SMAP_SIZE - 1;
}
/* P59: a copy of the rendered item into a photo slot (see ngx_photos). */
static int ngx_photo_copy(const ngu_record *rec, const ngu_raster *r, const ngu_view *v, const ngu_texture *tx){
    const uint32_t src = ngx_vram(tx->addr[0]);
    return ngx_vram(r->fbp) == 0x04170000u && (rec->vtype >> 23 & 1) && rec->prim == 6 && rec->count == 2 && !NF.seen && rec->copy[0] != NGU_GRAB_MARK &&
           src >= 0x0404C000u && src < 0x040D4000u && v && v->scissor[0] == 0 && v->scissor[1] == 0 && v->scissor[2] == 511 && v->scissor[3] == 255;
}
#include "ngx_fx_diag.inc"
#include "ngx_fx_cheap.inc"
#include "ngx_gecull.inc"
/* world2 W2 (ngx_gpu3_wrap.inc): the class of the draw about to be issued with fp.
 * 1 opaque, 2 DISCARD: depth tested and written into the open scene's depth, no blend,
 * no stencil test, every colour channel written, no render target sampled. 0 anything else. */
static unsigned ngx_w2_classify(const ngu_raster *r, const SceGxmFragmentProgram *fp, int samples_target){
    if ((!ngx_w2_live && !ngx_g3_rec) || !fp || !r) return 0;
    if (ngx_smap_pass || NL.in_shadow || !ngx_cur || !ngx_cur_depth || ngx_cur_ds_mode != 2 || samples_target) return 0;
    if ((r->enable >> NGU_BLEND & 1) || (r->enable >> NGU_STENCIL_TEST & 1) || r->pixel_mask) return 0;
    if (!(r->enable >> NGU_DEPTH_TEST & 1) || !r->depth_write) return 0;
    const SceGxmPassType pt = sceGxmFragmentProgramGetPassType(fp);
    return pt == SCE_GXM_PASS_TYPE_OPAQUE ? 1u : pt == SCE_GXM_PASS_TYPE_DISCARD ? 2u : 0u;
}
/* bug56 (diagnostic, B5): the inventory's item icons blink, 3 frames right
 * and 3 frames a wrong picture. From the first executed frame that reads an
 * item photo (04170200..04170800) or takes a screen grab, 36 consecutive
 * frames list every draw: the target, the texture and where it was sampled
 * from (P photo surface, T another target, R decoded RAM with its version and
 * a hash of the decoded texels), a hash of the vertex bytes and the first two
 * vertices; copies/images/clears too. Three visits, 600 frames apart. */
static int ngx_sd_active;   /* ngx_scenes_order.inc */
static unsigned ngx_invd_left, ngx_invd_visits, ngx_invd_lines, ngx_invd_budget; static int ngx_invd_on, ngx_invd_first; static uint64_t ngx_invd_last;
/* bug56b: the boot log is capped at 2 MB (bug56's full lines filled it at frame 528).
 * The first frame of a visit lists every draw; later frames only the draws whose
 * signature (texture, source, offset, version, texel and vertex hashes, target)
 * differs from the same record index one frame before. 500 lines a visit, 2 visits. */
static uint32_t ngx_invd_prev[512];
static uint32_t ngx_invd_hash(const void *p, size_t n){
    const uint8_t *b = p; uint32_t h = 2166136261u;
    if (!b) return 0;
    if (n > 65536u) n = 65536u;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}
static void ngx_invd_frame(uint32_t n, const ngu_record *rec){
    ngx_invd_on = 0; ngx_invd_lines = 0;
    if (!ngx_invd_left) {
        if (ngx_invd_visits >= 2 || (ngx_invd_last && ngx_stat[7] < ngx_invd_last + 600u)) return;
        int hit = 0;
        for (uint32_t i = 0; i < n && !hit; i++) {
            const ngu_record *q = &rec[i];
            if (q->kind == NGU_REC_COPY && (q->copy[0] & NGU_COPY_TO_RAM)) hit = 1;
            else if (q->kind == NGU_REC_DRAW) {
                const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *t = q->blk[NGU_BLK_TEX];
                if (r && t && (r->enable >> NGU_TEXTURE_2D & 1)) { const uint32_t a = ngx_vram(t->addr[0]); if ((a >= 0x04170200u && a < 0x04170800u) || (a >= 0x041B0200u && a < 0x041B0800u)) hit = 1; }
            }
        }
        if (!hit) return;
        ngx_invd_left = 36; ngx_invd_visits++; ngx_invd_last = ngx_stat[7]; ngx_invd_budget = 500u; ngx_invd_first = 2;
        memset(ngx_invd_prev, 0, sizeof ngx_invd_prev);
    }
    ngx_invd_left--; ngx_invd_on = 1; if (ngx_invd_first) ngx_invd_first--;
    if (!ngx_invd_budget) return;
    ngx_invd_budget--;
    unsigned draws = 0, other = 0;
    for (uint32_t i = 0; i < n; i++) { if (rec[i].kind == NGU_REC_DRAW) draws++; else other++; }
    fprintf(stderr, "INVD F v=%u l=%u f=%llu r=%u d=%u o=%u pub=%u mem=%llu sd=%d ph=%d pd=%u ps=%llu pw=%llu\n",
            ngx_invd_visits, ngx_invd_left, (unsigned long long)ngx_stat[7], (unsigned)n, draws, other, (unsigned)ngu_publication_serial(),
            (unsigned long long)ngx_frame_mem_serial, ngx_sd_active, ngx_photos != NULL, ngx_photos ? ngx_photos->drawn : 0u,
            (unsigned long long)(ngx_photos ? ngx_photos->serial : 0u), (unsigned long long)(ngx_photos ? ngx_photos->written_frame : 0u));
    for (uint32_t i = 0; i < n && ngx_invd_budget; i++) {
        const ngu_record *q = &rec[i];
        if ((q->kind == NGU_REC_COPY || q->kind == NGU_REC_IMAGE) && --ngx_invd_budget)
            fprintf(stderr, "INVD COPY frame=%llu rec=%u kind=%u psm=%X src=%08X %u,%u/%u %ux%u dst=%08X %u,%u/%u\n", (unsigned long long)ngx_stat[7], (unsigned)i, (unsigned)q->kind,
                    (unsigned)q->copy[0], (unsigned)q->copy[6], (unsigned)q->copy[1], (unsigned)q->copy[2], (unsigned)q->copy[5], (unsigned)q->copy[3], (unsigned)q->copy[4],
                    (unsigned)q->copy[10], (unsigned)q->copy[7], (unsigned)q->copy[8], (unsigned)q->copy[9]);
        else if (q->kind == NGU_REC_CLEAR && ngx_invd_first && --ngx_invd_budget) {
            const ngu_raster *r = q->blk[NGU_BLK_RASTER];
            fprintf(stderr, "INVD CLEAR frame=%llu rec=%u fbp=%08X flags=%X colour=%08X grab=%d\n", (unsigned long long)ngx_stat[7], (unsigned)i, r ? (unsigned)r->fbp : 0u,
                    (unsigned)q->vtype, (unsigned)q->vaddr, q->copy[0] == NGU_GRAB_MARK);
        }
    }
}
static void ngx_invd_note(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, int textured, const ngx_target *t, const ngx_vfmt *f, const uint8_t *cvp, unsigned nverts){
    if (ngx_invd_lines >= 160 || !ngx_invd_budget) return;
    ngx_invd_lines++;
    const uint32_t vt = rec->vtype; const unsigned tc = vt & 3u, pos = vt >> 7 & 3u;
    float p[2][3] = { { 0 } }, uv[2][2] = { { 0 } };
    for (unsigned k = 0; k < 2 && k < nverts && cvp; k++) {
        const uint8_t *a = cvp + (size_t)k * f->stride;
        if (pos && f->off_p >= 0) { const unsigned ps = ngx_nsz[pos]; for (unsigned c = 0; c < 3; c++) p[k][c] = ngx_comp(a + f->off_p + c * ps, pos, 1); }
        if (tc && f->off_t >= 0) { const unsigned ts = ngx_nsz[tc]; for (unsigned c = 0; c < 2; c++) uv[k][c] = ngx_comp(a + f->off_t + c * ts, tc, 0); }
    }
    char src = '-'; uint32_t sfbp = 0;
    if (textured) { if (ngx_tex_src) { src = ngx_tex_src == ngx_photos ? 'P' : 'T'; sfbp = ngx_tex_src->fbp; } else src = 'R'; }
    const uint32_t th = ngx_invd_hash(rec->texture_data, rec->texture_bytes), vh = ngx_invd_hash(cvp, (size_t)nverts * f->stride);
    {   uint32_t sig[8] = { (uint32_t)tx->addr[0], sfbp | (uint32_t)src, ngx_tex_ox | ngx_tex_oy << 16, (uint32_t)rec->texture_version, th, vh, t ? t->fbp : 0u, (uint32_t)rec->count };
        uint32_t s = ngx_invd_hash(sig, sizeof sig) | 1u; const unsigned k = ngx_record_index & 511u;
        const int same = ngx_invd_prev[k] == s; ngx_invd_prev[k] = s;
        if (!ngx_invd_first) {
            if (same) return;
            ngx_invd_budget--;
            fprintf(stderr, "INVD C f=%llu r=%u n=%u to=%08X tex=%08X %ux%u src=%c%08X o=%u,%u ver=%llu th=%08X vh=%08X p0=%.0f,%.0f uv0=%.2f,%.2f p1=%.0f,%.0f uv1=%.2f,%.2f\n",
                    (unsigned long long)ngx_stat[7], (unsigned)ngx_record_index, (unsigned)rec->count, t ? (unsigned)t->fbp : 0u, (unsigned)tx->addr[0], 1u << (tx->w[0] & 15), 1u << (tx->h[0] & 15),
                    src, (unsigned)sfbp, ngx_tex_ox, ngx_tex_oy, (unsigned long long)rec->texture_version, th, vh, p[0][0], p[0][1], uv[0][0], uv[0][1], p[1][0], p[1][1], uv[1][0], uv[1][1]);
            return;
        }
        ngx_invd_budget--;
    }
    fprintf(stderr, "INVD DRAW frame=%llu rec=%u prim=%u n=%u vt=%06X fbp=%08X to=%08X tex=%08X %ux%u fmt=%d bw=%u clut=%08X/%d src=%c%08X off=%u,%u ver=%llu th=%08X vh=%08X "
                    "p0=%.0f,%.0f,%.0f uv0=%.3f,%.3f p1=%.0f,%.0f,%.0f uv1=%.3f,%.3f func=%d tcc=%d blend=%u/%d/%d/%d atest=%u grab=%d\n",
            (unsigned long long)ngx_stat[7], (unsigned)ngx_record_index, (unsigned)rec->prim, (unsigned)rec->count, (unsigned)vt & 0xFFFFFFu, (unsigned)r->fbp, t ? (unsigned)t->fbp : 0u,
            (unsigned)tx->addr[0], 1u << (tx->w[0] & 15), 1u << (tx->h[0] & 15), tx->format, (unsigned)tx->bw[0], (unsigned)tx->clut_addr, tx->clut_start,
            src, (unsigned)sfbp, ngx_tex_ox, ngx_tex_oy, (unsigned long long)rec->texture_version, th,
            vh, p[0][0], p[0][1], p[0][2], uv[0][0], uv[0][1], p[1][0], p[1][1], p[1][2], uv[1][0], uv[1][1],
            tx->func, tx->alpha, (unsigned)(r->enable >> NGU_BLEND & 1), r->blend_op, r->blend_src, r->blend_dst, (unsigned)(r->enable >> NGU_ALPHA_TEST & 1), rec->copy[0] == NGU_GRAB_MARK);
}
static void ngx_draw(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    NGX_RC_BEGIN();
    ngu_raster diag_r,opaque_r; ngx_diag_out = 0;
    if(NL.in_shadow||ngx_smap_pass)ngx_fog_rgb.known=0;
    if (ngx_diag && tx->map_mode == 1) {
        diag_r = *r; diag_r.enable &= ~(1u << NGU_STENCIL_TEST);
        if (ngx_diag >= 2) diag_r.enable &= ~(1u << NGU_DEPTH_TEST);
        r = &diag_r; ngx_diag_out = ngx_diag >= 3 ? ngx_diag - 2 : 0;
    }
    if (NL.in_shadow && !ngx_smap_pass) {
        if (NL.shadow_first) { NL.shadow_first = 0; ngx_light_view(rec, v); }
        ngx_shadow_layout_note(r->fbp, r->fbw);
        if (!NL.shadow_ok || (rec->vtype >> 23 & 1) || !ngx_smap_mine(r->fbp, r->fbw) || !ngx_smap_target()) { ngx_light_stat[2]++; return; }
        ngu_raster sr = *r; ngu_view sv; ngu_record fake = *rec;
        sr.enable &= ~(1u << NGU_BLEND | 1u << NGU_ALPHA_TEST | 1u << NGU_STENCIL_TEST | 1u << NGU_TEXTURE_2D | 1u << NGU_FOG | 1u << NGU_LIGHTING | 1u << NGU_CULL_FACE);
        sr.enable |= 1u << NGU_DEPTH_TEST; sr.depth_func = 7; sr.depth_write = 1; sr.pixel_mask = 0; sr.zbp = NGX_SMAP_ZBP;
        if (ngx_abshadow_back) { sr.enable |= r->enable & 1u << NGU_CULL_FACE; sr.front_face = !r->front_face; }   /* shab2: the map keeps the far faces of what culls */
        ngx_smap_view(&sv, v);
        fake.blk[NGU_BLK_RASTER] = &sr; fake.blk[NGU_BLK_VIEW] = &sv;
        const int was = NL.beam; NL.beam = 0;
        ngx_smap_pass = 1; ngx_draw(&fake); ngx_smap_pass = 0; NL.beam = was;
        ngx_smap_drawn = 1; ngx_light_stat[2]++;
        return;
    }
    if (ngx_smoke_match(rec) && ngx_smoke_draw(rec)) return;   /* fab44: the death smoke at the PSP resolution */
    NL.beam = NL.scene && NL.vp_ok && r->psm == 3 && r->fbw == 512 && !(rec->vtype >> 23 & 1);
    ngx_lamp_lc = 0;
    if (ngx_rec_base && rec >= ngx_rec_base && rec < ngx_rec_base + ngx_rec_n && rec - ngx_rec_base < 8192)
        ngx_rec_mode[rec - ngx_rec_base] = 1 | (NL.beam && NL.active ? 2 : 0) | (NL.beam && NL.active && NL.shadow_frame && ngx_smap_drawn ? 4 : 0);
    if (NL.beam && NL.active) ngx_light_stat[1]++;
    NGX_TRACE("NGX T draw prim=%u vtype=%06X count=%u v=%08X i=%08X fbp=%08X fbw=%u tex=%u tex_addr=%08X %ux%u bw=%u fmt=%u\n", rec->prim, (unsigned)rec->vtype, (unsigned)rec->count,
              (unsigned)rec->vaddr, (unsigned)rec->iaddr, (unsigned)r->fbp, (unsigned)r->fbw, (unsigned)(r->enable >> NGU_TEXTURE_2D & 1), (unsigned)tx->addr[0],
              1u << (tx->w[0] & 15), 1u << (tx->h[0] & 15), (unsigned)tx->bw[0], (unsigned)tx->format);
    ngx_target *t = ngx_smap_pass ? ngx_smap : ngx_target_for(r->fbp, r->fbw, r->psm);
#if SHO_FIX_CHAIND
    if (ngx_shq_t) t = ngx_shq_t;   /* the corner's game pixels are the surface's: same viewport, same scissor */
#endif
    if (t && !ngx_smap_pass && v) ngx_rows_note(t, 0, v->scissor[3]);
    if (t && !ngx_smap_pass && ngx_photo_copy(rec, r, v, tx)) {   /* P59 */
        if (!ngx_photos) { ngx_photos = ngx_new_target(0x0A170000u, 512u, 272u, 4u, 512u); fprintf(stderr, "NGX PHOTOS surface=%d frame=%llu\n", ngx_photos != NULL, (unsigned long long)ngx_stat[7]); }
        if (ngx_photos) t = ngx_photos;
    }
    if (!t || !rec->count || !rec->vaddr) { ngx_stat[1]++; return; }
    const uint32_t vt = rec->vtype; const int through = (vt >> 23) & 1, idx = vt >> 11 & 3;
    ngx_vfmt *f = ngx_vformat(vt);
    if (!f || f->off_p < 0) { ngx_stat[1]++; return; }
    SceGxmTexture tex; float uvmul[4] = { 1, 1, 0, 0 };
    NGX_TRACE("NGX T format stride=%u\n", f->stride);
    ngx_self_read = 0;
#if SHO_FIX_CHAIND
    ngx_shq_now = 0.0f;
#endif
    NGX_RC(NGX_RC_HEAD);
    const uint64_t t_tex = ngx_now();
    int textured = (r->enable >> NGU_TEXTURE_2D & 1) && tx->addr[0] && ngx_texture(rec,tx, t, &tex, uvmul);
#if SHO_DIAG_TEXCOST
    {   const uint64_t tex_us = ngx_now() - t_tex; const unsigned tex_kind = !textured ? 2u : ngx_tex_target ? 1u : 0u;
        ngx_tm[0] += tex_us; ngx_tc.us[tex_kind] += tex_us; ngx_tc.n[tex_kind]++; }
#else
    ngx_tm[0] += ngx_now() - t_tex;
#endif
    NGX_RC(NGX_RC_TEX);
#if SHO_FIX_CHAIND
    if (textured && ngx_shq_now > 0.0f) { sceGxmTextureSetMinFilter(&tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&tex, SCE_GXM_TEXTURE_FILTER_LINEAR); }   /* the taps, as ngx_shs_draw's */
#endif
    NGX_TRACE("NGX T texture %d\n", textured);
    ngx_ovl_note(rec, r, tx, textured, t);
    if (textured && tx->map_mode == 2) ngx_stat[19]++;   /* environment map: not handled yet */
    {   /* scenes: what this draw can write, for a cropped scene (ngx_scenes.inc) */
        ngx_sc_rect sc_need;
        const uint8_t *sc_v = ngx_host_verts ? (const uint8_t *)ngx_host_verts :
            rec->vertex_data && rec->vertex_bytes >= (uint64_t)rec->count * f->stride ? (const uint8_t *)rec->vertex_data : NULL;
        ngx_sc_need = !ngx_smap_pass && !NL.in_shadow && ngx_sc_bound(rec, t, sc_v, &sc_need) ? &sc_need : NULL;
        ngx_begin(t, r->zbp, ngx_smap_pass || NL.in_shadow ? 3u : ngx_ds_need(rec));
        ngx_sc_need = NULL;
    }
    NGX_RC(NGX_RC_SCENE);
    ngx_vfog_note(rec, r, v);
    {   unsigned vk = textured ? 1u + (tx->func < 4 ? (unsigned)tx->func : 4u) : 0u;
        if (r->enable >> NGU_ALPHA_TEST & 1) vk |= 1u << 3;
        if (ngx_smap_pass) vk = 1u << 4;
        /* P25: V_BEAM also darkens the REPLACE-textured indoor scene by the vertex colour (c336);
         * with the lamp off that darkening stays, only the beam itself is gated by uBeam.y. */
        else if (NL.beam && ngx_gdiag != 1) { vk |= 1u << 5; if (NL.active && NL.shadow_frame && ngx_smap_drawn) vk |= 1u << 6; }
        ngx_vkey = vk; }
    unsigned n = rec->count, nverts = n;
    const void *indices = ngx_seq; int prim = rec->prim;
    if (idx) {   /* indices: 16-bit from the game, 8-bit widened */
        const unsigned isz = idx == 1 ? 1 : 2;
        const uint8_t *ip = rec->index_data ? ngx_payload(rec->index_data,rec->index_bytes,n*isz,0) : ngx_game(rec->iaddr, n * isz);
        if (!ip) { ngx_stat[1]++; return; }
        unsigned mx = 0;
#if SHO_CPUREC_INDEX
        /* ip is the GPU copy (uncached): every read of it waits for memory. rec->index_data is
         * what it was copied from and is cached; ngx_payload refused anything shorter. */
        const uint8_t *sp = rec->index_data ? (const uint8_t *)rec->index_data : ip;
#else
        const uint8_t *sp = ip;
#endif
        if (isz == 2) { const uint16_t *q = (const uint16_t *)sp; for (unsigned i = 0; i < n; i++) if (q[i] > mx) mx = q[i]; indices = ip; }
        else { uint16_t *q = ngx_alloc(n * 2); if (!q) { ngx_stat[1]++; return; } for (unsigned i = 0; i < n; i++) { q[i] = sp[i]; if (sp[i] > mx) mx = sp[i]; } indices = q; }
        nverts = mx + 1;
    }
    NGX_TRACE("NGX T vertices %u\n", nverts);
    NGX_RC(NGX_RC_INDEX); NGX_RC_COUNT(idx ? n : 0u, nverts);
#if SHO_CPUREC_TIMERS
    const uint64_t t_vtx = ngx_cr_api_on ? ngx_now() : 0;
#else
    const uint64_t t_vtx = ngx_now();
#endif
    const uint8_t *vp = ngx_host_verts ? ngx_host_verts : rec->vertex_data ?
        ngx_payload(rec->vertex_data,rec->vertex_bytes,nverts*f->stride,rec->vertex_version) : ngx_game(rec->vaddr, nverts * f->stride);
#if SHO_CPUREC_TIMERS
    if (ngx_cr_api_on) ngx_tm[1] += ngx_now() - t_vtx;
#else
    ngx_tm[1] += ngx_now() - t_vtx;
#endif
    if (!vp) { ngx_stat[1]++; return; }
    /* The checks below read every vertex: from the cached CPU copy, not the
     * GPU one (uncached memory). Codex N3: ngx_particle_variant read the GPU
     * copy; with P4 most draws' vp is a GPU copy. Same bytes. */
    const uint8_t *cvp = !ngx_host_verts && rec->vertex_data && rec->vertex_bytes >= nverts * f->stride ? rec->vertex_data : vp;
    if (ngx_invd_on && !ngx_smap_pass && !NL.in_shadow) ngx_invd_note(rec, r, tx, textured, t, f, cvp, nverts);   /* bug56 (diagnostic) */
    if (NL.beam && NL.active && !ngx_smap_pass && ngx_gdiag != 1 && (ngx_vkey & 32u)) {   /* LC3 */
        NLC.beam++;
        if (ngx_lcone_ready()) { ngx_lamp_lc = 1;   /* merge2: V_LC always (lc3d: -1.9 ms, same look) */ ngx_vkey |= 1u << 18; }
    }
    /* P37: the GE's lit alpha is the material ambient alpha times the ambient
     * light's (sceGuAmbient). The game fades its lit effects by the latter:
     * blood splash quads (lamb 00FFFFFF), the death smoke of the big monster
     * (E6, 63, 57, 07, ...) - all reverse-subtract or alpha blended. ngx_v_src
     * took ma.a alone, so they stayed at full strength (blood hanging ~2 s, a
     * daylight screen subtracted to black). Every opaque lit draw in P33-P36
     * has ambient light alpha FF. Applied here and to uMatAmb (ngx_vertex_uniforms)
     * instead of in the shader, whose source change would recompile all 343
     * vertex variants at boot. With the material from the vertex colour
     * (update bit 0), this draw's colour alphas are scaled in a copy. */
    {   const ngu_light_block *la_l = rec->blk[NGU_BLK_LIGHT];
        const unsigned la = la_l ? la_l->light_ambient >> 24 : 255u;
        if (la != 255u && (r->enable >> NGU_LIGHTING & 1) && !through && (la_l->update & 1u) && (vt >> 2 & 7u) == 7u && f->off_c >= 0 && !ngx_host_verts) {
            const unsigned bytes = nverts * f->stride;
            uint8_t *q = ngx_alloc(bytes);
            if (q) {
                memcpy(q, cvp, bytes);
                for (unsigned i = 0; i < nverts; i++) { uint8_t *a = q + i * f->stride + (unsigned)f->off_c + 3u; *a = (uint8_t)((*a * la + 127u) / 255u); }
                vp = cvp = q; ngx_lit_alpha_scaled++;
            } else ngx_lit_alpha_failed++;
        }
    }
    /* Millions of particle fragments were sent through DISCARD although
       their actual texture and fetched colour alpha are both constant one.
       Keep exactly the same shader expressions with V_ALPHA compiled out. */
    int particle_alpha_removed=0;
    { const unsigned key=ngx_vkey;
      ngx_vkey=ngx_particle_variant(rec,cvp,(size_t)nverts*f->stride,f->stride,
          f->off_c,nverts,key,ngx_texture_alpha_is_one,ngx_diag_out||ngx_gdiag);
      if(ngx_vkey!=key)particle_alpha_removed=1;
      else if(key==9u&&through)ngx_particle_alpha_retained++;
    }
    ngu_raster w1_r;   /* W1: the same draw without an alpha test that cannot reject (ngx_world_alpha.inc) */
    if(ngx_w1_on&&!particle_alpha_removed&&!ngx_smap_pass&&!ngx_diag_out&&!ngx_gdiag&&(ngx_vkey&8u)&&
       ngx_w1_redundant(rec,r,tx,f,nverts,textured,ngx_texture_alpha_is_one)){
        /* SH1: no wait for a ready variant; until it is compiled NX.fp draws it, its alpha test off by uAlpha */
        w1_r=*r;w1_r.enable&=~(1u<<NGU_ALPHA_TEST);r=&w1_r;ngx_vkey&=~8u;
        ngx_w1_removed++;ngx_w1_vertices+=n;
    }else if(!particle_alpha_removed&&!ngx_smap_pass&&!ngx_diag_out&&!ngx_gdiag&&(ngx_vkey&8u)&&ngx_atest1_redundant(r)){
        w1_r=*r;w1_r.enable&=~(1u<<NGU_ALPHA_TEST);r=&w1_r;ngx_vkey&=~8u;   /* fab38 ATEST1 (ngx_fx_cheap.inc) */
    }
    /* Alpha-only writes still classify as TRANSLUCENT on Vita. A full RGB
       write is safe only inside an executed zero clear whose RGB remains
       provably zero. A solid-zero/alpha-one shader then preserves all colour. */
    const ngu_raster *original_r=r;const unsigned original_key=ngx_vkey;
    int solid=0;
    if(ngx_fog_alpha_gate_ready&&!ngx_smap_pass&&(ngx_vkey&8u)&&
       sho_ngu_fog_rgb_contains(&ngx_fog_rgb,rec)&&sho_ngu_fog_opaque_alpha(rec,cvp,
           (size_t)nverts*f->stride,f->stride,f->off_c,nverts)){
        opaque_r=*r;opaque_r.enable&=~((1u<<NGU_ALPHA_TEST)|(1u<<NGU_BLEND));r=&opaque_r;
        opaque_r.pixel_mask=0;ngx_vkey=128u;solid=1;
    }else if(ngx_vram(r->fbp)==0x04170000u&&(ngx_vkey&8u))ngx_fog_alpha_retained++;
    ngx_vkey=ngx_alpha_comparison_variant(ngx_vkey,r);
    ngx_vkey=ngx_sh1_key(ngx_vkey,r,tx,textured,through);
#if SHO_FIX_CHAIND
    if (textured && ngx_shq_now > 0.0f && !solid) ngx_vkey = NGX_V_SHQ;
#endif
    NGX_RC(NGX_RC_VERTS);
    SceGxmFragmentProgram *fp = ngx_fragment(r);
    if(particle_alpha_removed&&(!fp||sceGxmFragmentProgramGetPassType(fp)!=SCE_GXM_PASS_TYPE_TRANSLUCENT)){
        /* A failed specialization can select the generic discard fallback.
           Never count that as removal of the hardware discard pass. */
        ngx_vkey=9u;particle_alpha_removed=0;ngx_particle_alpha_retained++;
        fp=ngx_fragment(r);
    }
    if(!fp&&solid){r=original_r;ngx_vkey=original_key;solid=0;ngx_fog_alpha_retained++;fp=ngx_fragment(r);}
    if (!fp) { ngx_stat[1]++; return; }
    if(particle_alpha_removed)ngx_particle_alpha_removed++;
    if(solid){ngx_fog_alpha_proven++;ngx_fog_alpha_vertices+=n;}
#if SHO_NGX_GECULL
    {   const uint16_t *kix = NULL; unsigned kn = 0; int kprim = prim;   /* fab40: the GE's own triangle rejection (ngx_gecull.inc) */
        const int g = ngx_gecull(rec, r, f, cvp, nverts, indices, n, prim, &kix, &kn, &kprim);
        if (g < 0) return;
        if (g > 0) { indices = kix; n = kn; prim = kprim; } }
#endif
#if SHO_NGX_FX_DIAG
    ngx_fx_note(rec,r,f,cvp,indices,n,prim,through,textured,fp);
#endif
    if (prim == 6) {   /* sprites: two corners per rectangle, expanded into two triangles in the game's own layout */
        if (idx) { ngx_stat[1]++; return; }
        if (!through) { ngx_sprites3d(rec, f, cvp, n); return; }
        const unsigned rects = n / 2, st = f->stride;
        uint8_t *q = ngx_alloc(rects * 4 * st); uint16_t *ix = ngx_alloc(rects * 6 * 2);
        if (!q || !ix) { ngx_stat[1]++; return; }
        const unsigned psz = ngx_nsz[vt >> 7 & 3];
        for (unsigned k = 0; k < rects; k++) {
            const uint8_t *a = cvp + (2 * k) * st, *b = cvp + (2 * k + 1) * st;
            uint8_t *c = q + 4 * k * st;
            /* Match the established sprite79/quad139 semantics: depth is
             * constant from endpoint A, colour from B. A single reversed
             * screen axis transposes the two off-diagonal UV corners. */
            const unsigned pk = vt >> 7 & 3;
            const float ax = ngx_comp(a + f->off_p, pk, 1), ay = ngx_comp(a + f->off_p + psz, pk, 1);
            const float bx = ngx_comp(b + f->off_p, pk, 1), by = ngx_comp(b + f->off_p + psz, pk, 1);
            const int transpose_uv = (floorf(bx * 16.0f + 0.5f) < floorf(ax * 16.0f + 0.5f)) !=
                                     (floorf(by * 16.0f + 0.5f) < floorf(ay * 16.0f + 0.5f));
            for (unsigned j = 0; j < 4; j++) {   /* corner j: x from a or b, y from a or b; everything else from b */
                memcpy(c + j * st, b, st);
                memcpy(c + j * st + f->off_p, ((j & 1) ? b : a) + f->off_p, psz);
                memcpy(c + j * st + f->off_p + psz, ((j & 2) ? b : a) + f->off_p + psz, psz);
                memcpy(c + j * st + f->off_p + 2 * psz, a + f->off_p + 2 * psz, psz);
                if (f->off_t >= 0) { const unsigned ts = ngx_tsz[vt & 3];
                    const unsigned ux = transpose_uv ? (j & 2) : (j & 1);
                    const unsigned vy = transpose_uv ? (j & 1) : (j & 2);
                    memcpy(c + j * st + f->off_t, (ux ? b : a) + f->off_t, ts);
                    memcpy(c + j * st + f->off_t + ts, (vy ? b : a) + f->off_t + ts, ts); }
            }
            const uint16_t base = (uint16_t)(4 * k);
            ix[6 * k] = base; ix[6 * k + 1] = base + 1; ix[6 * k + 2] = base + 2; ix[6 * k + 3] = base + 1; ix[6 * k + 4] = base + 3; ix[6 * k + 5] = base + 2;
        }
        vp = q; indices = ix; n = rects * 6;
#ifdef SHO_N1_CAPTURE
        nverts = rects * 4;
#endif
    }
    if (prim == 2) {   /* line strip as lines */
        uint16_t *ix = ngx_alloc((n ? n - 1 : 0) * 4);
        if (!ix || n < 2) { ngx_stat[1]++; return; }
        const uint16_t *src = indices;
        for (unsigned i = 0; i + 1 < n; i++) { ix[2 * i] = src[i]; ix[2 * i + 1] = src[i + 1]; }
        indices = ix; n = (n - 1) * 2;
    }
    {   SceGxmVertexProgram *vprog = NULL; const ngx_vparams *vu = NULL;
        if (ngx_vs1_on && !ngx_diag_out && !ngx_gdiag) vprog = ngx_vprogram(f, rec->vtype, ngx_vv_key(rec, through), &vu);
        if (vprog) { ngx_vu = vu; ngx_vv_draws++; } else { vprog = f->vp; ngx_vu = &ngx_vgeneric; ngx_vv_generic++; }
        sceGxmSetVertexProgram(ctx, vprog); ngx_fc1_vprog = vprog; }
    sceGxmSetFragmentProgram(ctx, fp);
    NGX_RC(NGX_RC_PROG);
    ngx_vertex_uniforms(rec, f, uvmul, through);
    NGX_RC(NGX_RC_VUNI);
    ngx_fragment_uniforms(rec, textured);
    NGX_RC(NGX_RC_FUNI);
    sceGxmSetFragmentTexture(ctx, 0, textured && ngx_gdiag != 2 ? &tex : &white_texture);
    sceGxmSetFragmentTexture(ctx, 1, ngx_smap && !ngx_smap_pass ? &ngx_smap->tex : &white_texture);
    if (ngx_lamp_lc) sceGxmSetFragmentTexture(ctx, 2, &ngx_lcone);
    ngx_raster_state(r, v);
    /* sceGuFrontFace: 1 culls counter-clockwise triangles on screen, 0 clockwise (the main renderer's cull self-test, same viewport) */
    sceGxmSetCullMode(ctx, !through && prim != 6 && (r->enable >> NGU_CULL_FACE & 1) ? (r->front_face ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_CW) : SCE_GXM_CULL_NONE);
    sceGxmSetVertexStream(ctx, 0, vp);
    NGX_RC(NGX_RC_STATE);
    if(prim==6&&through&&textured&&ngx_tex_target&&tx->func==3&&r->pixel_mask==0&&
       !(r->enable&((1u<<NGU_ALPHA_TEST)|(1u<<NGU_DEPTH_TEST)|(1u<<NGU_STENCIL_TEST)|(1u<<NGU_BLEND)))){
        sho_ngx_output candidate;
        if(sho_ngx_output_region(&candidate,t->fbp,t->stride,t->bpp,t->w,t->h,ngx_frame_requested,
                vp,(n/6)*4,f->stride,(unsigned)f->off_p,(vt>>7)&3))ngx_frame_output=candidate;
    }
#ifdef SHO_N1_CAPTURE
    if (textured) ngx_n1_draw(rec, f, vp, indices, n, nverts, &tex);
#endif
    NGX_TRACE("NGX T submit n=%u\n", n);
#ifdef SHO_N1_FLOW
    ngx_flow_draw(rec,f,vp,indices,n,nverts,prim,&tex,textured);
#endif
#ifdef SHO_N2_CAPTURE
    ngx_n2_draw(rec,f,vp,indices,n,nverts,prim,&tex,textured);
#endif
    ngx_g3_note_draw(rec, r, tx, f, vp, indices, n, nverts, prim, textured, through, &tex);   /* gpu3: recorded bench scenes only */
    SceGxmFragmentProgram *f1 = NULL, *f2 = NULL;int draw_rc=0,haze1=0;
    if (ngx_fix_split(r)) haze1 = ngx_haze1_draw(rec, r, tx, f, vp, prim == 6 ? n / 6 * 4 : nverts, indices, n, prim, textured, through, uvmul);   /* fab38 HAZE1 */
    unsigned fc_k = 0, fc_lo = 0, fc_hi = 0; int fc_amode = 0, fc_shown = 0, fc_chk = 0;   /* fog2 FOGC1 (ngx_fx_cheap.inc) */
    if (!haze1 && ngx_fix_split(r) && SHO_NGX_FOGC1 && t->bpp == 4 && !ngx_smap_pass && !NL.in_shadow &&
        ngx_fogc1_form(rec, r, tx, f, vp, prim == 6 ? n / 6 * 4 : nverts, prim, through, textured, &fc_lo, &fc_hi, &fc_k)) {
        fc_amode = ngx_fogc1_amode(fc_lo, fc_hi, fc_k);
        fc_shown = ngx_fogc1_shown(fc_amode);
#if SHO_FIX_CHAINBC_B
        if (ngx_cbc_colour_only(rec)) { fc_amode = 1; fc_shown = 1; }   /* chain B: no alpha at all, one pass whatever the vertex alpha */
#endif
        if (ngx_bench_frame)
            fc_chk = ngx_fogc1_check_pre(t, rec, r, v, f, vp, prim == 6 ? n / 6 * 4 : nverts, indices, n, prim, textured, through, uvmul, fc_k, fc_amode, fc_shown,
                                         ngx_fc1_vprog, textured && ngx_gdiag != 2 ? &tex : &white_texture, ngx_smap && !ngx_smap_pass ? &ngx_smap->tex : &white_texture, SCE_GXM_CULL_NONE);
        if (fc_shown) {
            haze1 = ngx_fogc1_issue(rec, r, f, vp, prim == 6 ? n / 6 * 4 : nverts, indices, n, prim, textured, through, uvmul, fc_k, fc_amode);
            if (haze1) { ngx_fogc1_one++; ngx_fogc1_alpha_pass_n += fc_amode == 3; }
        }
        if (!haze1) ngx_fogc1_two++;
    }
    if (haze1) draw_rc = haze1 > 0 ? 0 : -1;
    else if (ngx_fix_split(r)) { ngx_blend_force = 1; f1 = ngx_fragment(r); ngx_blend_force = 2; f2 = ngx_fragment(r); ngx_blend_force = 0; }
    if (haze1) {
    } else if (f1 && f2) {
        for (int k = 1; k <= 2; k++) {
            ngx_blend_force = k;
            sceGxmSetFragmentProgram(ctx, k == 1 ? f1 : f2);
            ngx_vertex_uniforms(rec, f, uvmul, through);
            ngx_fragment_uniforms(rec, textured);
            ngx_diagnostic_draw(rec,r,v,f,vp,nverts,n,prim,k==1?f1:f2);
            draw_rc|=sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n);
        }
        ngx_blend_force = 0; ngx_stat[18]++;
    } else {
    ngx_diagnostic_draw(rec,r,v,f,vp,nverts,n,prim,fp);
    ngx_w2_class = ngx_w2_classify(r, fp, textured && ngx_tex_target);   /* world2: read by the sceGxmDraw wrapper */
    draw_rc=sceGxmDraw(ctx, ngx_prim[prim & 7], SCE_GXM_INDEX_FORMAT_U16, indices, n);
    }
    ngx_vu = &ngx_vgeneric;   /* VS1: other callers bind the generic programs */
    if (fc_chk) ngx_fogc1_check_post(t, haze1 != 0, !fc_shown, fc_amode, fc_lo, fc_hi, fc_k);   /* fog2 FOGC1: bench frames */
    if(!ngx_smap_pass&&!NL.in_shadow)sho_ngu_fog_rgb_step(&ngx_fog_rgb,rec,draw_rc>=0);
    if(draw_rc>=0){t->written_frame=ngx_stat[7]+1;t->mem_serial=ngx_frame_mem_serial;}
    ngx_stat[0]++; if (!ngx_self_read) t->drawn++;   /* a run of draws reading this buffer shares one read-back */
    NGX_RC(NGX_RC_SUBMIT);
}
#include "ngx_world_draw.inc"   /* Fable s3b: resident static world models */
#include "ngx_f1.inc"   /* F1 E5: the native renderer's GXM programs, compiled and patched at boot */
#ifdef SHO_BENCH_REC
#include "ngx_f1_draw.inc"   /* F1 E5d: world sectors drawn by F1 (NGU_REC_NATIVE prim 1; the F1 units are in SHO_BENCH_REC builds) */
#else
static void ngx_f1_draw(const ngu_record *rec){ (void)rec; }
static void ngx_f1d_report(unsigned long long frame){ (void)frame; }
static unsigned ngx_f1d_frame_markers(void){ return 0; }
#endif
#include "ngx_visual.inc"   /* f1d3: the frame grid the bench step `visual` compares (bench/sho_visual.h) */
/* sceGuClear: the scissor rectangle, through a quad with the tests off. */
static struct { uint32_t c; float x, y, z; } *ngx_clear_quad;   /* the PSP layout: colour, then position */
static ngx_vfmt *ngx_clear_fmt;
static void ngx_clear(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    NGX_TRACE("NGX T clear fbp=%08X flags=%X\n", (unsigned)r->fbp, (unsigned)rec->vtype);
    ngx_target *t; uint32_t flags = rec->vtype, colour = rec->vaddr, zbp = r->zbp;
    const float z = (float)(rec->iaddr & 0xFFFFu);
    if(NL.in_shadow)ngx_fog_rgb.known=0;
    float x0 = (float)v->scissor[0], y0 = (float)v->scissor[1], x1 = (float)v->scissor[2] + 1, y1 = (float)v->scissor[3] + 1;
    if (NL.in_shadow) {   /* the light-view pass's own clear */
        ngx_shadow_layout_note(r->fbp, r->fbw);
        if (!(flags & 4) || !ngx_smap_mine(r->fbp, r->fbw) || !(t = ngx_smap_target())) return;
        float zs = (v->depth_range[1] - v->depth_range[0]) * 0.5f, zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
        if (zs == 0.0f) { zs = -32767.5f; zc = 32767.5f; }
        float e = ((z - zc) / zs) * 0.5f + 0.5f; e = e < 0 ? 0 : e > 1 ? 1 : e;
        const unsigned d = (unsigned)(e * 65535.0f + 0.5f);
        colour = 0xFF000000u | (d & 0xFFu) | (d >> 8) << 8; flags = 1 | 4; zbp = NGX_SMAP_ZBP;
        x0 = y0 = 0; x1 = y1 = (float)NGX_SMAP_SIZE;
    } else if (!(t = ngx_target_for(r->fbp, r->fbw, r->psm))) return;
    else ngx_rows_note(t, 1, v ? v->scissor[3] : -1);
#if SHO_FIX_CHAIND
    if (ngx_shq_t) t = ngx_shq_t;
#endif
    ngx_c1_clear_rec = NL.in_shadow ? NULL : rec;   /* gpu3 C1: a scene begun by this clear may skip the depth load */
    ngx_sc_rect sc_need;   /* scenes: the clear's rectangle, for a cropped scene */
    ngx_sc_need = !NL.in_shadow && ngx_sc_bound(rec, t, NULL, &sc_need) ? &sc_need : NULL;
    ngx_begin(t, zbp, NL.in_shadow ? 3u : flags & 6 ? 2u : 0u);
    ngx_c1_clear_rec = NULL; ngx_sc_need = NULL;
    if (x1 <= x0 || y1 <= y0) { x0 = y0 = 0; x1 = (float)t->w; y1 = (float)t->h; }
    typeof(*ngx_clear_quad) *q = ngx_alloc(4 * sizeof *q);
    if (!q) return;
    const float xs[4] = { x0, x1, x0, x1 }, ys[4] = { y0, y0, y1, y1 };
    for (int i = 0; i < 4; i++) { q[i].x = xs[i]; q[i].y = ys[i]; q[i].z = z; q[i].c = colour; }
    ngu_raster cr; memset(&cr, 0, sizeof cr);
    cr.pixel_mask = (flags & 1 ? 0 : 0xFFFFFFu) | (flags & 2 ? 0 : 0xFF000000u);   /* colour; stencil lives in alpha on the PSP */
    ngx_vkey = 0;
    SceGxmFragmentProgram *fp = ngx_fragment(&cr);
    if (!fp || !ngx_clear_fmt) return;
    sceGxmSetVertexProgram(ctx, ngx_clear_fmt->vp); sceGxmSetFragmentProgram(ctx, fp);
    ngu_record fake = *rec; ngu_light_block lb; memset(&lb, 0, sizeof lb); ngu_texture tb; memset(&tb, 0, sizeof tb);
    fake.vtype = ngx_clear_fmt->vtype; fake.blk[NGU_BLK_LIGHT] = &lb; fake.blk[NGU_BLK_TEX] = &tb; fake.blk[NGU_BLK_RASTER] = &cr;
    const float one[4] = { 1, 1, 0, 0 };
    ngx_vertex_uniforms(&fake, ngx_clear_fmt, one, 1);
    ngx_fragment_uniforms(&fake, 0);
    sceGxmSetFragmentTexture(ctx, 0, &white_texture);
    sceGxmSetFragmentTexture(ctx, 1, &white_texture);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, flags & 4 ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_REPLACE, 0xFF, flags & 2 ? 0xFF : 0);
    sceGxmSetFrontStencilRef(ctx, (uint8_t)rec->count);   /* sceGuClearStencil, not the colour's alpha */
    if (ngx_gdiag == 3 || ngx_ab78 == 2) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, 0, 0);
    else sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetVertexStream(ctx, 0, q);
#if SHO_FRAME_DIAG
    tl205_native_meta.clears++;
#endif
    ngx_g3_note_clear(rec, flags, z * (1.0f / 65535.0f), (unsigned)(uint8_t)rec->count);
    int clear_rc=sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4);
    if(clear_rc>=0){t->written_frame=ngx_stat[7]+1;t->mem_serial=ngx_frame_mem_serial;}
    if(!NL.in_shadow)sho_ngu_fog_rgb_step(&ngx_fog_rgb,rec,clear_rc>=0);
    ngx_stat[5]++; t->drawn++;
}
#include "ngx_glare.inc"   /* g2: light-glare visibility probes (glare_native.c) */
#include "ngx_vfog_pass.inc"
#if SHO_FIX_CHAINBC_B || SHO_FIX_CHAINBC_C
#include "ngx_chain_bc.inc"   /* chain B and C */
#endif
static int ngx_ptx_is_smoke(const ngu_record *rec);   /* s1b: ngx_ptx.inc */
#include "ngx_scenes_order.inc"   /* scenes: the crop's proof, the deferred runs (bugsm: before the smoke plan, which follows ngx_sd_perm) */
#include "ngx_smoke_half.inc"
#include "ngx_gamma.inc"   /* bright: the brightness curve (gamma_native.c) */
#include "ngx_shadow.inc"  /* shadow1: the softening of a foot shadow (shadow_native.c) */
#include "ngx_ptx.inc"   /* s1b: the particle subsystem's pass */

/* sceGuCopyImage(psm, sx, sy, w, h, srcw, src, dx, dy, destw, dest) into a draw
 * buffer: a rectangle sampling the source (a draw buffer, or game memory). */
#include "ngu_image.h"
/* Decoded RAM images arrive as owned pixels, in their original place in the
 * frame. Finish prior GPU users before writing the native surface; later
 * menu draws LOAD this image normally. No shader, lighting or fog changes. */
static void ngx_image_transfer(const ngu_record *rec){
    const uint32_t *a=rec->copy;
    ngx_target *d=ngx_target_for(a[10],a[9],3);
    if(d)ngx_rows_note(d,3,(int)(a[8]+a[4])-1);
    if(!d||!rec->vertex_data||
       (uint64_t)rec->vertex_bytes<(uint64_t)a[3]*a[4]*4||
       !sho_ngu_image_bounds(d->w,d->h,(unsigned)scale,a[7],a[8],a[3],a[4])){
        ngx_stat[11]++;fprintf(stderr,"NGX IMAGE rejected dst=%08X size=%ux%u\n",
            (unsigned)a[10],(unsigned)a[3],(unsigned)a[4]);return;
    }
    ngx_end_scene();sceGxmFinish(ctx);
    if(!sho_ngu_image_write(d->pixels,d->pitch,d->w,d->h,(unsigned)scale,
        a[7],a[8],a[3],a[4],rec->vertex_data,rec->vertex_bytes)){
        ngx_stat[11]++;return;
    }
    d->serial=++ngx_serial;d->written_frame=ngx_stat[7]+1;d->mem_serial=ngx_frame_mem_serial;d->drawn++;ngx_fog_rgb.known=0;ngx_stat[6]++;
    static unsigned images;
    if(++images<=3||images%60==0)fprintf(stderr,"NGX IMAGE copied=%u src=%08X dst=%08X size=%ux%u scale=%u owned=1\n",
        images,(unsigned)a[6],(unsigned)a[10],(unsigned)a[3],(unsigned)a[4],(unsigned)scale);
}
/* bug56 (B6): the inventory's status box shows the last game frame, tinted
 * by health. REA 088E910C draws the screen into 04170000 (a sprite, alpha
 * from the stencil REPLACE 0xFF) and transfers that rectangle into a RAM
 * image, the texture the box draws. ngu records the transfer
 * (NGU_COPY_TO_RAM); here the rectangle's pixels go from the GPU surface into
 * that RAM, one top-left sample per game pixel, as the PSP's transfer would
 * have left them. Once per grab (opening the inventory); waits for the GPU. */
static uint64_t ngx_grab_n[3];   /* done, rejected, wait us */
static void ngx_ram_grab(const ngu_record *rec){
    const uint32_t *a = rec->copy;
    const uint32_t sx = a[1], sy = a[2], w = a[3], h = a[4], src = a[6], dx = a[7], dy = a[8], dstw = a[9], dst = a[10];
    unsigned ox = 0, oy = 0;
    ngx_target *s = ngx_containing_bpp(src, 4u, &ox, &oy);
    const uint32_t first = dst + (dy * dstw + dx) * 4u, bytes = ((h - 1u) * dstw + w) * 4u;
#pragma push_macro("psp_mem_ptr")
#pragma push_macro("psp_mem_mark_write")
#undef psp_mem_ptr
#undef psp_mem_mark_write
    uint8_t *d = s && s->pixels && w && h ? psp_mem_ptr(first, bytes) : NULL;
    if (!d || ox + sx + w > s->w || oy + sy + h > s->h) {
        ngx_grab_n[1]++;
        fprintf(stderr, "NGX GRAB rejected frame=%llu src=%08X target=%08X dst=%08X %ux%u dstw=%u at=%u,%u\n", (unsigned long long)ngx_stat[7], (unsigned)src,
                s ? (unsigned)s->fbp : 0u, (unsigned)dst, (unsigned)w, (unsigned)h, (unsigned)dstw, ox + sx, oy + sy);
        return;
    }
    const uint64_t t0 = ngx_now();
    ngx_end_scene(); sceGxmFinish(ctx);   /* the grab sprite (and all before it) is in the surface */
    const uint64_t t1 = ngx_now();
    const unsigned S = (unsigned)scale, pitch = s->pitch;
    const uint32_t *p = s->pixels;
    uint64_t sum = 0;
    for (unsigned y = 0; y < h; y++) {
        const uint32_t *row = p + (size_t)(oy + sy + y) * S * pitch + (size_t)(ox + sx) * S;
        uint8_t *o = d + (size_t)y * dstw * 4u;
        for (unsigned x = 0; x < w; x++) { const uint32_t v = row[x * S] | 0xFF000000u; memcpy(o + 4u * x, &v, 4); sum += (v & 0xFFu) + (v >> 8 & 0xFFu) + (v >> 16 & 0xFFu); }
    }
    psp_mem_mark_write(first, bytes);   /* the runtime's own stamp (not render161_mark: prim161 owns VRAM leases only) */
#pragma pop_macro("psp_mem_mark_write")
#pragma pop_macro("psp_mem_ptr")
    ngx_grab_n[0]++; ngx_grab_n[2] += t1 - t0;
    fprintf(stderr, "NGX GRAB frame=%llu src=%08X target=%08X at=%u,%u dst=%08X %ux%u dstw=%u wait_us=%llu copy_us=%llu mean_rgb=%.1f grabs=%llu\n",
            (unsigned long long)ngx_stat[7], (unsigned)src, (unsigned)s->fbp, ox + sx, oy + sy, (unsigned)dst, (unsigned)w, (unsigned)h, (unsigned)dstw,
            (unsigned long long)(t1 - t0), (unsigned long long)(ngx_now() - t1), (double)sum / (3.0 * w * h), (unsigned long long)ngx_grab_n[0]);
}
static void ngx_copy(const ngu_record *rec){
    ngx_fog_rgb.known=0;
    if (rec->copy[0] & NGU_COPY_TO_RAM) { ngx_ram_grab(rec); return; }   /* bug56 */
    const uint32_t *a = rec->copy;
    const uint32_t psm = a[0], sx = a[1], sy = a[2], w = a[3], h = a[4], srcw = a[5], src = a[6], dx = a[7], dy = a[8], dstw = a[9], dst = a[10];
    NGX_TRACE("NGX T copy psm=%u %ux%u src=%08X+%u,%u/%u dst=%08X+%u,%u/%u\n", psm, w, h, src, sx, sy, srcw, dst, dx, dy, dstw);
    unsigned ox, oy;
    ngx_target *d = ngx_containing(dst, &ox, &oy);
    if (!d || !w || !h || !srcw) { ngx_stat[11]++; return; }
    float *vt = ngx_alloc(2 * 5 * sizeof(float));   /* through, float uv then float position: two sprite corners */
    if (!vt) { ngx_stat[11]++; return; }
    const float c[10] = { (float)sx, (float)sy, (float)(ox + dx), (float)(oy + dy), 0,
                          (float)(sx + w), (float)(sy + h), (float)(ox + dx + w), (float)(oy + dy + h), 0 };
    memcpy(vt, c, sizeof c);
    ngu_raster rr; memset(&rr, 0, sizeof rr);
    rr.enable = 1u << NGU_TEXTURE_2D; rr.fbp = d->fbp; rr.fbw = d->stride; rr.psm = (int)(d->bpp == 4 ? 3 : 0);
    ngu_view vv; memset(&vv, 0, sizeof vv); vv.scissor[2] = -1;   /* none */
    ngu_light_block lb; memset(&lb, 0, sizeof lb); lb.ambient = 0xFFFFFFFFu;
    ngu_texture tb; memset(&tb, 0, sizeof tb);
    tb.addr[0] = src; tb.bw[0] = srcw; tb.w[0] = tb.h[0] = 9; tb.format = (int)psm; tb.func = 3; tb.alpha = 1; tb.wrap_u = tb.wrap_v = 1;
    ngu_xform xb; memset(&xb, 0, sizeof xb);
    ngu_record fake; memset(&fake, 0, sizeof fake);
    fake.kind = NGU_REC_DRAW; fake.prim = 6; fake.count = 2; fake.vtype = 1u << 23 | 3u | 3u << 7; fake.vaddr = 1;
    fake.blk[NGU_BLK_XFORM] = &xb; fake.blk[NGU_BLK_VIEW] = &vv; fake.blk[NGU_BLK_LIGHT] = &lb; fake.blk[NGU_BLK_TEX] = &tb; fake.blk[NGU_BLK_RASTER] = &rr;
    ngx_host_verts = vt; ngx_draw(&fake); ngx_host_verts = NULL;
    ngx_stat[6]++;
}

/* ---- the frame ----------------------------------------------------------- */
static int ngx_buttons;
/* Period costs, split by actual native flashlight markers. Draw includes
 * texture/vertex work; do not add these overlapping columns together. */
typedef struct ngx_cost_period { uint64_t frames,total,tex,vtx,draw,finish,show,captures; } ngx_cost_period;
static ngx_cost_period ngx_cost[2];
#include "ngx_fog_alpha_gate.inc"
#include "ngx_debug_blit.inc"
#include "ngx_r7.inc"   /* R7: cached vs uncached main memory for GPU reads, boot self-test (SHO_R7 builds) */
/* P7 (Claude, 2026-10-29): pipelined presentation. P6 at the truck: the
 * worker took 48.4 ms a frame (recording 7.0, sceGxmFinish 36.6, save +
 * blit + finish 3.6), then display_cpu waited for a vblank; with the lamp
 * 54 ms, past the 50 ms of three vblanks. Now the GPU draws the frame's
 * output into a present127 slot, the slot's notification marks the frame
 * complete, and the display thread (present127_worker: wait, HUD rows,
 * SetFrameBuf, vblank) shows it; the worker records the next frame while
 * the GPU finishes this one. Lifetimes: the scratch arena alternates
 * between two banks and a bank is reused only after the frame that filled
 * it completed (ngx_fence); a reset of the texture or buffer pool and a
 * grain change wait for every frame in flight (ngx_async_drain). A frame
 * that cannot queue its output finishes as before. */
static int ngx_async_queued, ngx_async_hold, ngx_last_async;
static uint64_t ngx_async_frames, ngx_async_wait_us, ngx_async_drains, ngx_async_holds;
#if SHO_NGX_GPU_BLIT
static ngx_blit_vertex *ngx_async_verts[PRESENT127_SLOTS];
#endif
static int ngx_async_on(void){
#ifdef SHO_NGX_NO_ASYNC
    return 0;   /* P93: the white burning house appears only when frames run asynchronously (P85 step by step: dark) */
#endif
#if SHO_NGX_GPU_BLIT && !SHO_NGX_DEBUG_FAST
    return present127_enabled && ngx_blit.ready && ngx_scratch_bank[1] != NULL;
#else
    return 0;
#endif
}
static void ngx_async_drain(void){
    if (!ngx_async_pending()) return;
    ngx_end_scene(); sceGxmFinish(ctx); ngx_async_forget(); ngx_async_drains++;
}
#include "ngx_bench.inc"
#include "ngx_gpu3.inc"   /* gpu3: bench replays off screen, C1 */
#include "ngx_proofs.inc"   /* quiet: proof verdicts kept across launches (proofs.txt) */
/* Frame start: this frame's scratch bank, once the frame that last filled it completed. */
static void ngx_async_frame_begin(void){
    if (!ngx_scratch_bank[1]) return;
    ngx_scratch_parity ^= 1u; ngx_scratch = ngx_scratch_bank[ngx_scratch_parity];
    if (!ngx_fence[ngx_scratch_parity].addr) return;
    const uint64_t at = ngx_now();
    while ((int)(*ngx_fence[ngx_scratch_parity].addr - ngx_fence[ngx_scratch_parity].value) < 0) sceKernelDelayThread(50);
    ngx_fence[ngx_scratch_parity].addr = NULL;
    const uint64_t d = ngx_now() - at; ngx_async_wait_us += d; ngx_tm[3] += d;
}
#if SHO_NGX_GPU_BLIT
/* The frame's output into the current present127 slot, on the GPU after the
 * frame's scenes; the slot's notification is the frame's completion fence. */
static int ngx_async_show(const ngx_target *src, unsigned x, unsigned y, unsigned w, unsigned h){
    const unsigned s = (unsigned)scale;
    if (!src || !src->pixels || !w || !h || w > 480u * s || h > 272u * s ||
        x > src->w * s || w > src->w * s - x || y > src->h * s || h > src->h * s - y) return 0;
    present127_claim();
    present127_slot *sl = &present127_slots[present127_current];
    if (sl->generation == UINT_MAX) return 0;
    while (sl->generation && (int)(*sl->copied.address - sl->copied.value) < 0) sceKernelDelayThread(50);   /* shown before reuse; normally done */
    ngx_blit_vertex *v = ngx_async_verts[present127_current];
    if (!v) v = ngx_async_verts[present127_current] = alloc_gpu(6 * sizeof *v, 0, 0, NULL);
    if (!v) return 0;
    static const unsigned corners[6] = { 0, 1, 2, 0, 2, 3 };
    for (unsigned i = 0; i < 6; i++) {
        const unsigned c = corners[i], right = c == 1 || c == 2, bottom = c >= 2;
        v[i] = (ngx_blit_vertex){ -1.0f + (right ? 2.0f * w / (480.0f * s) : 0), 1.0f - (bottom ? 2.0f * h / (272.0f * s) : 0),
            (float)(x + (right ? w : 0)) / (src->w * s), (float)(y + (bottom ? h : 0)) / (src->h * s) };
    }
    __sync_synchronize();
    ngx_end_scene();
    SceGxmColorSurface output;
    if (sceGxmColorSurfaceInit(&output, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
            SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 1024, sl->pixels) < 0) return 0;
    SceGxmTexture texture = src->tex;
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    if (sceGxmBeginScene(ctx, 0, ngx_blit.rt, NULL, NULL, NULL, &output, NULL) < 0) return 0;
    sceGxmSetViewport(ctx, 480, 480, 272, -272, 0, 1);
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED); sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 0);
    sceGxmSetFrontFragmentProgramEnable(ctx, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetVertexProgram(ctx, ngx_blit.vp); sceGxmSetFragmentProgram(ctx, ngx_blit.fp);
    const int ok = sceGxmSetFragmentTexture(ctx, 0, &texture) >= 0 && sceGxmSetVertexStream(ctx, 0, v) >= 0 &&
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 6) >= 0;
    sl->copied.value = ++sl->generation;
    sl->source = NULL; sl->read_pixels193 = NULL; sl->read_pitch193 = sl->read_x193 = sl->read_y193 = sl->read_w193 = sl->read_h193 = 0;
    if (sceGxmEndScene(ctx, NULL, &sl->copied) < 0) { sceGxmFinish(ctx); *sl->copied.address = sl->copied.value; return 0; }
    if (!ok) { sceGxmFinish(ctx); return 0; }   /* the slot's notification still arrives; the caller finishes as before */
    hud230_reset(sl); sl->scene_out = 1;   /* hud: a HUD scene may follow this one on the slot */
    ngx_fence[ngx_scratch_parity].addr = sl->copied.address; ngx_fence[ngx_scratch_parity].value = sl->copied.value;
    ngx_async_frames++;
    return 1;
}
#endif
#include "hud230.inc"   /* hud: GPU HUD composite (present127_publish) */
/* P14 (Claude, 2026-10-29): no compile on the render worker mid-game. A
 * missing variant is queued to a thread on CPU2 (the compiler's own mutex
 * serialises it with any other compile); the draw keeps the generic program
 * until the frame that finds the job done registers it (the patcher belongs
 * to the render thread). Boot (ngx_warm) still compiles in line. */
#define NGX_CJOBS 32
typedef struct { char kind; uint32_t key; void *slot; SceGxmProgram *prog; volatile int state; } ngx_cjob;   /* state 0 free, 1 queued, 2 done */
static ngx_cjob ngx_cjobs[NGX_CJOBS]; static SceUID ngx_csema = -1;
static uint64_t ngx_cjob_queued, ngx_cjob_done, ngx_cjob_full;
static int ngx_cthread(SceSize size, void *arg){
    (void)size; (void)arg;
    static char src[16384]; char name[32];
    for (;;) {
        if (sceKernelWaitSema(ngx_csema, 1, NULL) < 0) return 0;
        for (unsigned i = 0; i < NGX_CJOBS; i++) {
            ngx_cjob *j = &ngx_cjobs[i];
            if (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != 1) continue;
            SceGxmProgram *p = NULL;
            if (j->kind == 'v' ? ngx_vsource(j->key, src, sizeof src, name, sizeof name) : ngx_fsource(j->key, src, sizeof src, name, sizeof name))
                p = ngx_compile_ex(name, src, j->kind == 'f', 0);
            if (!p) ngx_warm_note(j->kind, j->key);   /* P18: compiled at the next boot (ngx_warm) */
            j->prog = p; __atomic_store_n(&j->state, 2, __ATOMIC_RELEASE);
        }
    }
}
static int ngx_cjob_queue(char kind, uint32_t key, void *slot){
    if (ngx_csema == -1) {   /* one attempt: P14 retried on every draw and leaked a semaphore each time */
        ngx_csema = sceKernelCreateSema("ngx_compile", 0, 0, NGX_CJOBS, NULL);
        const SceUID t = ngx_csema < 0 ? ngx_csema : sho_thread183_create("ngx_compile", ngx_cthread, 0xBF, 0x40000, SCE_KERNEL_CPU_MASK_USER_2);   /* P16: lowest user priority; at 0xA0 a compile starved CPU2, 150-360 ms frames */
        const int st = t < 0 ? t : sceKernelStartThread(t, 0, NULL);
        if (st < 0) { fprintf(stderr, "NGX COMPILE thread failed sema=%08X thread=%08X start=%08X\n", (unsigned)ngx_csema, (unsigned)t, (unsigned)st);
                      if (ngx_csema >= 0) sceKernelDeleteSema(ngx_csema); ngx_csema = -2; }
    }
    if (ngx_csema < 0) return 0;
    for (unsigned i = 0; i < NGX_CJOBS; i++) if (ngx_cjobs[i].state == 0) {
        ngx_cjob *j = &ngx_cjobs[i]; j->kind = kind; j->key = key; j->slot = slot; j->prog = NULL;
        __atomic_store_n(&j->state, 1, __ATOMIC_RELEASE); sceKernelSignalSema(ngx_csema, 1); ngx_cjob_queued++;
        return 1;
    }
    ngx_cjob_full++; return 0;
}
static void ngx_cjob_poll(void){   /* each frame, render thread */
    for (unsigned i = 0; i < NGX_CJOBS; i++) {
        ngx_cjob *j = &ngx_cjobs[i];
        if (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != 2) continue;
        if (j->kind == 'v') { ngx_vvariant *v = j->slot; v->prog = j->prog; ngx_vfinish(v); }
        else { ngx_fvariant *v = j->slot; v->fp = j->prog; ngx_ffinish(v); }
        ngx_cjob_done++; __atomic_store_n(&j->state, 0, __ATOMIC_RELEASE);
    }
}
static void ngx_warm(void){
    static const uint32_t seed_f[] = { 0xAE64u, 0xA860u }, seed_v[] = { 0x0082AF10u, 0x0082AF40u };
    unsigned nf = 0, nv = 0, failed = 0; const uint64_t at = ngx_now();
    ngx_warming = 1;
    for (unsigned i = 0; i < sizeof sho_bundle_variants / sizeof *sho_bundle_variants; i++) {   /* P14: the list shipped in the eboot */
        const uint32_t k = sho_bundle_variants[i].key;
        if (sho_bundle_variants[i].kind == 'f') { ngx_fv_budget = 1; failed += !ngx_fvariant_get(k); nf++;
            if ((k >> 15 & 1u) && (k & 3u << 9)) { ngx_fv_budget = 1; failed += !ngx_fvariant_get(k & ~(3u << 9)); nf++; }   /* Fable W1 */
            if ((k & 32u) && !(k >> 18 & 1u)) { ngx_fv_budget = 1; failed += !ngx_fvariant_get(k | 1u << 18); nf++; } }   /* LC3: the beam's V_LC twin */ else if (sho_bundle_variants[i].kind == 'v') { ngx_vv_budget = 1; failed += !ngx_vvariant_get(k); nv++; }
    }
    FILE *f = fopen(NGX_WARM_FILE, "r");
    if (f) {
        char k; unsigned key;
        while (fscanf(f, " %c %x", &k, &key) == 2) {
            if (k == 'f') { ngx_fv_budget = 1; failed += !ngx_fvariant_get(key); nf++;
                if ((key >> 15 & 1u) && (key & 3u << 9)) { ngx_fv_budget = 1; failed += !ngx_fvariant_get(key & ~(3u << 9)); nf++; }   /* Fable W1 */
                if ((key & 32u) && !(key >> 18 & 1u)) { ngx_fv_budget = 1; failed += !ngx_fvariant_get(key | 1u << 18); nf++; } }   /* LC3: the beam's V_LC twin */
            else if (k == 'v') { ngx_vv_budget = 1; failed += !ngx_vvariant_get(key); nv++; }
        }
        fclose(f);
    }
    for (unsigned i = 0; i < sizeof seed_f / sizeof *seed_f; i++) { ngx_fv_budget = 1; failed += !ngx_fvariant_get(seed_f[i]); nf++; }
    for (unsigned i = 0; i < sizeof seed_v / sizeof *seed_v; i++) { ngx_vv_budget = 1; failed += !ngx_vvariant_get(seed_v[i]); nv++; }
    ngx_warming = 0; ngx_fv_budget = ngx_vv_budget = 1;
    fprintf(stderr, "NGX WARM fragment=%u vertex=%u failed=%u ms=%.0f key_ms=%.0f bundle_ms=%.0f misses=%u\n", nf, nv, failed, (double)(ngx_now() - at) / 1000.0,
            (double)sho_boot1_key_us / 1000.0, (double)sho_boot1_bundle_us / 1000.0, sho_boot1_misses);
}
static void ngx_init(void){
    if (NX.ready) return;
#if SHO_CPUREC_RGB
    for (unsigned i = 0; i < 256u; i++) ngx_u8f[i] = (float)i / 255.0f;
#endif
    ngx_patcher_init();
    NX.vp = ngx_compile("ngx_v.cg", ngx_v_src, 0); NX.fp = ngx_compile("ngx_f.cg", ngx_f_src, 1);
    if (!NX.vp || !NX.fp) { fprintf(stderr, "NGX disabled: shader compile failed vp=%d fp=%d\n", NX.vp != NULL, NX.fp != NULL); NX.ready = -1; return; }
    CHECK(sceGxmShaderPatcherRegisterProgram(patcher, NX.vp, &NX.vid));
    CHECK(sceGxmShaderPatcherRegisterProgram(patcher, NX.fp, &NX.fid));
    NX.a_pos = ngx_attr(NX.vp, "aPos"); NX.a_c8 = ngx_attr(NX.vp, "aCol8"); NX.a_c16 = ngx_attr(NX.vp, "aCol16");
    NX.a_nrm = ngx_attr(NX.vp, "aNrm"); NX.a_uv = ngx_attr(NX.vp, "aUv"); NX.a_w0 = ngx_attr(NX.vp, "aW0"); NX.a_w1 = ngx_attr(NX.vp, "aW1");
#define NGX_P(prog, n) NX.n = sceGxmProgramFindParameterByName(NX.prog, #n)
    NGX_P(vp, uScale); NGX_P(vp, uKind); NGX_P(vp, uWorld); NGX_P(vp, uView); NGX_P(vp, uProj); NGX_P(vp, uBone); NGX_P(vp, uScreen);
    NGX_P(vp, uTarget); NGX_P(vp, uUv); NGX_P(vp, uMatAmb); NGX_P(vp, uMatDif); NGX_P(vp, uMatSpec); NGX_P(vp, uMatEmi); NGX_P(vp, uAmbient);
    NGX_P(vp, uLight); NGX_P(vp, uLightOn); NGX_P(vp, uFog); NGX_P(vp, uTexMtx); NGX_P(vp, uTexGen); NGX_P(vp, uLightVP); NGX_P(fp, uBeam); NGX_P(fp, uTex); NGX_P(fp, uEnv); NGX_P(fp, uFogCol); NGX_P(fp, uAlpha); NGX_P(fp, uFix); NGX_P(fp, uWrap); NGX_P(fp, uShadow);
#undef NGX_P
    ngx_vparams_find(&ngx_vgeneric, NX.vp);
    ngx_pool = alloc_gpu_try(24u << 20, "ngx-texture-pool-24", 0, 0);   /* P27 */
    if (ngx_pool) ngx_tex_pool_size = 24u << 20; else ngx_pool = alloc_gpu(NGX_TEX_POOL, 0, 0, NULL);
    fprintf(stderr, "NGX TEXPOOL bytes=%u entries=%u\n", (unsigned)ngx_tex_pool_size, (unsigned)NGX_TEX_MAX);
    ngx_bpool = alloc_gpu(NGX_BUF_POOL, 0, 0, NULL);
    ngx_scratch = alloc_gpu(NGX_SCRATCH, 0, 0, NULL);
    ngx_scratch_bank[0] = ngx_scratch; ngx_scratch_bank[1] = alloc_gpu_try(NGX_SCRATCH, "ngx-scratch-2", 0, 0);   /* P7; NULL: frames finish as before */
    ngx_seq = alloc_gpu(65536 * 2, 0, 0, NULL);
    for (unsigned i = 0; i < 65536; i++) ngx_seq[i] = (uint16_t)i;
    ngx_clear_fmt = ngx_vformat(0x800000u | 7u << 2 | 3u << 7);   /* through, colour 8888, float position */
    NX.ready = 1;
    boot212("ngx_programs_pools");   /* boot1: sub-steps of native_shader_preparation (the first includes d216_init) */
    ngx_warm();boot212("ngx_warm");
    ngx_f1_boot();
#ifdef SHO_BENCH_REC
    sho_f1d_gxm_ready=F1G.v_ok>0&&!F1G.failed;
#endif
    boot212("ngx_f1_boot");
    ngx_r7_boot();boot212("ngx_r7");
#if SHO_NGX_GPU_BLIT
    ngx_debug_blit_init();boot212("ngx_blit");
    hud230_init();boot212("hud230");
    ngx_vfog_init();boot212("ngx_vfog");
    ngx_smoke_init();   /* fab44 */
    ngx_gamma_init();   /* bright */
    ngx_shs_init();     /* shadow1 */
    ngx_ptx_init();   /* s1b */
#endif
    fprintf(stderr, "BOOT1 SHADERS loaded=%u compiled=%u bundle_misses=%u selftests=%d\n", sho_boot1_loaded, sho_boot1_compiled, sho_boot1_misses, sho_selftests_on());
    if(SHO_NGX_FOG_SOLID&&(!SHO_NGX_DEBUG_FAST||SHO_NGX_RESTORE_FOG))ngx_fog_alpha_gate();
    if(SHO_NGX_CPU_BYPASS)fprintf(stderr,"NGX FULL_GAME x2=1 effects=all RW_frontend=original CPU_bypass=guarded GPU_blit=%d fog_solid=%d\n",SHO_NGX_GPU_BLIT,SHO_NGX_FOG_SOLID);
    if(SHO_NGX_DEBUG_FAST)fprintf(stderr,"NGX DEBUG_FAST enabled=1 native_scale=%u output_scale=2 GPU_blit=%d CPU_fallback=1 fog=%s particles=%s shadows=off snapshots=off legacy_CPU_bypass=warm_known_layouts\n",(unsigned)scale,SHO_NGX_GPU_BLIT,SHO_NGX_RESTORE_FOG?"on":"off",SHO_NGX_RESTORE_FOG?"on":"off");
    fprintf(stderr, "NGX ready vertex attrs pos=%d c8=%d c16=%d nrm=%d uv=%d w0=%d w1=%d\n", NX.a_pos, NX.a_c8, NX.a_c16, NX.a_nrm, NX.a_uv, NX.a_w0, NX.a_w1);
}
/* At the game's present: draw the frame's records; show the result if asked
 * (right stick up toggles it: the PSP game has no right stick). */
/* The last native frame as shown, so a present without a new frame keeps
 * showing it instead of the main renderer's. */
static uint32_t *ngx_shown;
/* display_mem is present127's overlay when presenting asynchronously: only
 * marked rows and nonzero pixels reach the screen, so mark every row and make
 * every pixel opaque. */
static void ngx_put_row(unsigned y, const uint32_t *src, unsigned w){
    uint32_t *d = display_mem + y * 1024;
    for (unsigned x = 0; x < w; x++) d[x] = src[x] | 0xFF000000u;
    if (y >= 4 && y < 14 && w >= 956) for (unsigned x = 946; x < 956; x++) d[x] = 0xFF00FF00u;   /* a green mark: the native renderer is on screen */
}
/* The last native frame onto the display, by the GPU, and the green mark. */
static ngx_target *ngx_last_t; static unsigned ngx_last_x, ngx_last_y, ngx_last_w, ngx_last_h;
static ngx_target ngx_saved_output;
static int ngx_saved_output_ready;
/* Keep the last completed pixels separate from mutable work/scene targets.
 * Both endpoints of this transfer are mapped GPU allocations. In particular,
 * a present127 CPU overlay is never a DMA destination (c347). */
/* P24 (Claude, 2026-10-30, diagnostic): pictures of the shown frame and of the
 * loading screen's quarter buffer 04170000 (the 3D logo, 256x160), half size,
 * while the loading screen (089F5930+0x14) or a movie is up and over the first
 * 600 frames: every 20th such frame, at most 60. ux0:data/sho_native/snap/. */
static void ngx_snap_ppm(const char *kind, unsigned n, const ngx_target *t, unsigned x, unsigned y, unsigned w, unsigned h){
    if (!t || !t->pixels || !w || !h) return;
    char path[96]; snprintf(path, sizeof path, "ux0:data/sho_native/snap/%03u_%s.ppm", n, kind);
    FILE *f = fopen(path, "wb"); if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", w / 2, h / 2);
    static uint8_t row[1024 * 3];
    for (unsigned j = 0; j + 1 < h; j += 2) {
        const uint32_t *p = (const uint32_t *)t->pixels + (size_t)(y + j) * t->pitch + x;
        for (unsigned i = 0; i + 1 < w && i / 2 < 1024; i += 2) { const uint32_t c = p[i]; row[i / 2 * 3] = (uint8_t)c; row[i / 2 * 3 + 1] = (uint8_t)(c >> 8); row[i / 2 * 3 + 2] = (uint8_t)(c >> 16); }
        fwrite(row, 3, w / 2, f);
    }
    fclose(f);
}
#include <psp2/io/stat.h>
extern int origins_movie_active(void);
static void ngx_snap(ngx_target *shown, unsigned ox, unsigned oy){
    static unsigned taken, seen;
    if (taken >= 60) return;
    const uint32_t ls = psp_read32(0x089F5930u);
    const int loading = ls >= 0x08800000u && ls < 0x0A000000u && psp_read8(ls + 0x14);
    if (!loading && !origins_movie_active() && ngx_stat[7] >= 600) return;
    if (seen++ % 20) return;
    if (!taken) sceIoMkdir("ux0:data/sho_native/snap", 0777);
    ngx_end_scene(); sceGxmFinish(ctx);
    const unsigned s = (unsigned)scale;
    const unsigned sw = shown->w - ox < 480u ? shown->w - ox : 480u, sh = shown->h - oy < 272u ? shown->h - oy : 272u;
    ngx_snap_ppm("shown", taken, shown, ox * s, oy * s, sw * s, sh * s);
    unsigned qx, qy; ngx_target *q = ngx_containing(0x04170000u, &qx, &qy);
    if (q && qx + 256u <= q->w && qy + 160u <= q->h) ngx_snap_ppm("q417", taken, q, qx * s, qy * s, 256u * s, 160u * s);
    fprintf(stderr, "NGX SNAP n=%u frame=%llu loading=%d state=%u movie=%d shown=%08X q417=%d\n", taken, (unsigned long long)ngx_stat[7], loading,
        loading ? (unsigned)psp_read32(ls + 0x10) : 0u, origins_movie_active(), (unsigned)shown->fbp, q != NULL);
    taken++;
}
static int ngx_save_output(ngx_target *source,unsigned x,unsigned y,unsigned w,unsigned h){
    const unsigned s=(unsigned)scale;
    if(!source||!source->pixels||!w||!h||(s!=1&&s!=2)||w>480u*s||h>272u*s||
       x>source->w*s||w>source->w*s-x||y>source->h*s||h>source->h*s-y)return 0;
    if(!ngx_saved_output_ready){
        if(!ngx_saved_output.pixels)ngx_saved_output.pixels=alloc_gpu_try(1024u*544u*4u,"native-saved-output",0,0);
        if(!ngx_saved_output.pixels)return 0;
        ngx_saved_output.w=512;ngx_saved_output.h=272;ngx_saved_output.pitch=1024;
        if(sceGxmTextureInitLinearStrided(&ngx_saved_output.tex,ngx_saved_output.pixels,
            SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,512u*s,272u*s,1024u*4u)<0)return 0;
        ngx_saved_output_ready=1;
    }
    /* Caller has completed rendering; transfer_copy also completes the copy
     * before the scene can be reused or the saved image shown. */
    transfer_copy(ngx_saved_output.pixels,1024,0,0,source->pixels,source->pitch,x,y,w,h);
    ngx_last_t=&ngx_saved_output;ngx_last_x=ngx_last_y=0;ngx_last_w=w;ngx_last_h=h;
    return 1;
}
/* c347's sceGxmTransferCopy of this hung the GPU (GPU crash dump: render155 in
 * transfer_copy <- ngx_show_last); the CPU copies it, reading each pixel once. */
static int ngx_display_is_overlay(void){
    for (unsigned i = 0; i < PRESENT127_SLOTS; i++) if (present127_slots[i].overlay && display_mem == present127_slots[i].overlay) return 1;
    return hud230_cur && display_mem == hud230_cur;   /* hud: the shared HUD buffer is an overlay too */
}
static uint64_t ngx_show_gpu, ngx_show_cpu;
static void ngx_show_last(void){
    if (!ngx_last_t || !ngx_last_w || !ngx_last_h) return;
#if SHO_NGX_GPU_BLIT
    if(ngx_debug_blit(ngx_last_t,ngx_last_x,ngx_last_y,ngx_last_w,ngx_last_h,(unsigned)scale)){
        if(ngx_last_w==(unsigned)scale*480u&&ngx_last_h>(unsigned)scale*7u)for(unsigned y=4;y<14;y++)for(unsigned x=946;x<956;x++)display_mem[y*1024+x]=0xff00ff00u;
        ngx_show_gpu++;overlay142_rows(0,(int)(ngx_last_h*2u/(unsigned)scale));return;
    }
#endif
#if SHO_NGX_DEBUG_FAST && SHO_NGX_NATIVE_SCALE == 1
    if(!display_mem||ngx_last_w>480||ngx_last_h>272)return;
    const uint32_t *src=(const uint32_t*)ngx_last_t->pixels+ngx_last_y*ngx_last_t->pitch+ngx_last_x;
    if(!sho_ngu_debug_upscale(display_mem,1024,544,src,ngx_last_t->pitch,ngx_last_h,ngx_last_w,ngx_last_h))return;
    if(ngx_last_w==480&&ngx_last_h>7)for(unsigned y=4;y<14;y++)for(unsigned x=946;x<956;x++)display_mem[y*1024+x]=0xff00ff00u;
    ngx_show_cpu++;overlay142_rows(0,(int)(ngx_last_h*2));return;
#endif
    if (display_mem && !ngx_display_is_overlay()) {
        transfer_copy(display_mem, 1024, 0, 0, ngx_last_t->pixels, ngx_last_t->pitch, ngx_last_x, ngx_last_y, ngx_last_w, ngx_last_h);
        if (ngx_last_h > 14 && ngx_last_w > 956) for (unsigned y = 4; y < 14; y++) for (unsigned x = 946; x < 956; x++) display_mem[y * 1024 + x] = 0xFF00FF00u;
        ngx_show_gpu++;
    } else {
        for (unsigned y = 0; y < ngx_last_h; y++) ngx_put_row(y, (const uint32_t *)ngx_last_t->pixels + (ngx_last_y + y) * ngx_last_t->pitch + ngx_last_x, ngx_last_w);
        ngx_show_cpu++;
    }
    overlay142_rows(0, (int)ngx_last_h);
}
static void ngx_show_saved(void){
    if (ngx_last_async) { ngx_async_hold = 1; ngx_async_holds++; return; }   /* P7: the display thread keeps the last slot */
    if (ngx_shown_valid) ngx_show_last();
}
/* Native-only jobs have not executed legacy geometry. A newly arrived,
 * complete and supported publication can be consumed at the present boundary.
 * Unknown/incomplete input still repeats the immutable completed output. */
static int ngx_debug_show_repeat(void){
    if(!(SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)||!ngx_debug_repeat_job||!ngx_show||!ngx_shown_valid)return 0;
    if(ngx_debug_native_only_ready()==1)return 0;
    ngx_repeats++;ngx_show_saved();return 1;
}
static void ngx_smap_probe(const ngu_record *rec, uint32_t n){
    static const float pscale[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 };
    unsigned beams = 0, tested = 0, lit = 0, printed = 0;
    for (uint32_t i = 0; i < n && i < 8192; i++) {
        if (!(ngx_rec_mode[i] & 2)) continue;
        beams++;
        const uint32_t vt = rec[i].vtype; const unsigned pos = vt >> 7 & 3, idx = vt >> 11 & 3;
        if (!(ngx_rec_mode[i] & 4) || (vt >> 9 & 3) || !pos || !ngx_smap) continue;
        ngx_vfmt *f = ngx_vformat(vt); if (!f || f->off_p < 0) continue;
        unsigned v0 = 0;
        if (idx) { const uint8_t *ip = ngx_game(rec[i].iaddr, 2); if (!ip) continue; v0 = idx == 1 ? ip[0] : (unsigned)(ip[0] | ip[1] << 8); }
        const uint8_t *vp = ngx_game(rec[i].vaddr + v0 * f->stride, f->stride); if (!vp) continue;
        const ngu_xform *x = rec[i].blk[NGU_BLK_XFORM]; const unsigned ps = ngx_nsz[pos];
        float p3[3], w[3], h[4];
        for (int k = 0; k < 3; k++) p3[k] = ngx_comp(vp + f->off_p + k * ps, pos, 1) * pscale[pos];
        for (int k = 0; k < 3; k++) w[k] = p3[0] * x->world.r[0][k] + p3[1] * x->world.r[1][k] + p3[2] * x->world.r[2][k] + x->world.r[3][k];
        const float *L = ngx_lp.light_vp;
        for (int k = 0; k < 4; k++) h[k] = w[0] * L[k] + w[1] * L[4 + k] + w[2] * L[8 + k] + L[12 + k];
        if (h[3] <= 1e-6f) continue;
        const float lx = h[0] / h[3], ly = h[1] / h[3], lz = h[2] / h[3];
        if (lx < -1 || lx > 1 || ly < -1 || ly > 1 || lz < -1 || lz > 1) continue;
        const unsigned W = ngx_smap->w * (unsigned)scale, H = ngx_smap->h * (unsigned)scale;
        unsigned sx = (unsigned)((lx * 0.5f + 0.5f) * (float)W), sy = (unsigned)((1.0f - (ly * 0.5f + 0.5f)) * (float)H);
        if (sx >= W) sx = W - 1; if (sy >= H) sy = H - 1;
        const uint32_t px = ((const uint32_t *)ngx_smap->pixels)[sy * ngx_smap->pitch + sx];
        const float sz = (float)((px & 0xFF) | (px >> 8 & 0xFF) << 8) / 65535.0f * 2.0f - 1.0f;
        const int ok = (lz - sz) * ngx_smap_k >= -0.0035f;
        tested++; lit += ok;
        if (printed < 40) { printed++;
            fprintf(stderr, "NGX SMAP PROBE rec=%u light=%.4f,%.4f,%.5f w=%.3f stored=%.5f raw=%08X k=%.5f lit=%d world=%.2f,%.2f,%.2f\n", (unsigned)i, lx, ly, lz, h[3], sz, (unsigned)px, ngx_smap_k, ok, w[0], w[1], w[2]); }
    }
    fprintf(stderr, "NGX SMAP PROBE frame beams=%u tested=%u lit=%u smap=%p drawn=%d k=%.5f\n", beams, tested, lit, (void *)ngx_smap, ngx_smap_drawn, ngx_smap_k);
}
/* chaina (pass-chain plan, step A): the screen copy of a frame is skipped and the
 * frame's end shows 0404C000 itself. 0: every frame as before.
 *
 * The game (REA): 089817CC, at the end of list N, opens the direct list
 * [screen copy 08982FCC][CALL list N]. The screen copy is the list 08983FF4 built
 * once per display half, 040D4000 and 040D43C0: 15 strips of 32 pixels, TexFunc
 * REPLACE, tests off, from 0404C000. So what the PSP shows of list N-1 is exactly
 * what 0404C000 holds at the end of list N-1, whatever that list drew, and the
 * copy of the next frame carries it unchanged: showing the buffer at the frame's
 * end is the same sequence of pictures one frame earlier. The one exception:
 * 088DC478 passes flag 2 once after a movie closes (08887470 -> 088DC6CC) and that
 * frame has no copy, its predecessor's picture is never shown; hence the movie,
 * image and no-copy gates and the cooldown below.
 *
 * Nothing else needs the display halves: no texture read of them in the game's
 * code (the only constants are in 08981C2C) nor in 41 device logs (NGX TEXUSE).
 * All ngx targets are 8888, so the copy loses no colour here and the picture is
 * the same pixels. 0404C000 needs no second buffer: it is not scanned out,
 * ngx_async_show copies it into a present127 slot on the same context before the
 * next frame's scenes touch it, as the skipped draw read it before them.
 *
 * Decided at the frame's start from the whole record list, for this frame only;
 * a fallback frame draws its copy and shows it exactly as before: the picture
 * shown last repeats once, older pictures never come back.
 * ux0:data/sho_native/chaina.txt "0": off at run time. PERF NGX_CHAINA every 300
 * frames; NGX OUTPUT says selected=0404C000 on a direct frame (and counts it as a
 * mismatch: requested is the half the game believes it is showing). */
#ifndef SHO_FIX_CHAINA
#define SHO_FIX_CHAINA 1
#endif
#if SHO_FIX_CHAINA
#define NGX_CA_NONE 0xFFFFFFFFu
#define NGX_CA_MAIN 0x0404C000u
#define NGX_CA_DISPLAY 0x040D4000u
#define NGX_CA_DISPLAY_END 0x0415C000u   /* 272 rows of 2048 bytes; the rest of the canvas is never shown */
enum { NGX_CA_DIRECT, NGX_CA_OFF, NGX_CA_MOVIE, NGX_CA_FEEDBACK, NGX_CA_NOMAIN, NGX_CA_CPU, NGX_CA_IMAGE, NGX_CA_NOCOPY, NGX_CA_USED, NGX_CA_COOL, NGX_CA_WHYS };
static uint32_t ngx_ca_skip = NGX_CA_NONE;   /* the record not to execute this frame */
static unsigned ngx_ca_cool = 8u;            /* frames left before the next direct one */
static int ngx_ca_cfg = -1; static unsigned ngx_ca_lines; static uint64_t ngx_ca_n[NGX_CA_WHYS];
static int ngx_ca_display(uint32_t a){ a = ngx_vram(a); return a >= NGX_CA_DISPLAY && a < NGX_CA_DISPLAY_END; }
/* 08983FF4's vertices (vtype 0080011E: u, v, colour, x, y, z, 16 bytes), sprite s:
 * uv 32s,0 .. 32s+32,272 to x0+32s,0 .. x0+32s+32,272. Exactly the 1:1 image, x0 0 or 480. */
static int ngx_ca_strips(const uint8_t *p){
    int16_t a[6], b[6]; memcpy(a, p, 4); memcpy(a + 2, p + 8, 4);
    const int x0 = a[2];
    if (x0 != 0 && x0 != 480) return 0;
    for (int s = 0; s < 15; s++, p += 32) {
        memcpy(a, p, 4); memcpy(a + 2, p + 8, 4); memcpy(b, p + 16, 4); memcpy(b + 2, p + 24, 4);
        if (a[0] != 32 * s || a[1] != 0 || b[0] != 32 * s + 32 || b[1] != 272 ||
            a[2] != x0 + 32 * s || a[3] != 0 || b[2] != x0 + 32 * s + 32 || b[3] != 272) return 0;
    }
    return x0 + 1;
}
/* The screen copy, and nothing but: the whole of 0404C000's picture into one display half. */
static int ngx_ca_copy_form(const ngu_record *q){
    const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX]; const ngu_view *v = q->blk[NGU_BLK_VIEW];
    if (!r || !tx || !v || q->prim != 6 || (q->vtype & 0xFFFFFFu) != 0x80011Eu || q->count != 30u || q->iaddr) return 0;
    if (ngx_vram(r->fbp) != NGX_CA_DISPLAY || r->fbw != 1024 || r->psm == 3 || r->pixel_mask) return 0;
    if (!(r->enable >> NGU_TEXTURE_2D & 1) || (r->enable & (1u << NGU_ALPHA_TEST | 1u << NGU_DEPTH_TEST | 1u << NGU_STENCIL_TEST | 1u << NGU_BLEND))) return 0;
    if (ngx_vram(tx->addr[0]) != NGX_CA_MAIN || tx->format != 3 || tx->swizzle || tx->func != 3 || tx->bw[0] != 512 || tx->w[0] != 9 || tx->h[0] != 9) return 0;
    const unsigned bytes = 30u * 16u;
    const uint8_t *p = q->vertex_data && q->vertex_bytes >= bytes ? (const uint8_t *)q->vertex_data : psp_mem_ptr(q->vaddr & 0x0FFFFFFFu, bytes);
    const int k = p ? ngx_ca_strips(p) : 0;
    if (!k) return 0;
    const int x0 = k - 1;
    return v->scissor[0] <= x0 && v->scissor[1] <= 0 && v->scissor[2] >= x0 + 479 && v->scissor[3] >= 271;
}
static void ngx_ca_note(const ngu_record *q, uint32_t i){   /* at most 8 lines per launch: who touched a display half */
    if (ngx_ca_lines >= 8u) return;
    ngx_ca_lines++;
    const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX];
    fprintf(stderr, "NGX CHAINA used frame=%llu rec=%u kind=%u fbp=%08X tex=%08X src=%08X dst=%08X\n", (unsigned long long)ngx_stat[7], (unsigned)i, (unsigned)q->kind,
            r ? (unsigned)r->fbp : 0u, tx ? (unsigned)tx->addr[0] : 0u, (unsigned)q->copy[6], (unsigned)q->copy[10]);
}
/* Whether this frame runs without its screen copy. no: diagnostics that look at the frame. */
static void ngx_chaina_plan(const ngu_record *rec, uint32_t n, int no){
    ngx_ca_skip = NGX_CA_NONE;
    if (ngx_ca_cfg < 0) { ngx_ca_cfg = ngx_file_digit("ux0:data/sho_native/chaina.txt", 1); fprintf(stderr, "NGX CHAINA config=%d\n", ngx_ca_cfg); }
#if defined(SHO_N1_CAPTURE) || defined(SHO_N1_FLOW) || (defined(SHO_N2_CAPTURE) && !defined(SHO_N2_BENCH))
    no = 1;
#endif
#ifdef SHO_N2_BENCH
    if (ngx_n2.requested) no = 1;   /* a recorded frame runs with its copy */
#endif
    const ngx_target *m = ngx_find_layout(NGX_CA_MAIN, 512u, 4u); unsigned why = NGX_CA_DIRECT, ox, oy;
    uint32_t copy = NGX_CA_NONE; int wrote = 0;
    if (!ngx_ca_cfg || no || !ngx_async_on()) why = NGX_CA_OFF;   /* the same frames ngx_present runs without ngx_async_show */
    else if (origins_movie_active()) why = NGX_CA_MOVIE;
    else if (ngx_feedback_frame) why = NGX_CA_FEEDBACK;           /* P94: reads wait for the GPU in these frames; left as they were */
    else if (!m || !m->rt || !m->pixels || !m->written_frame || ngx_containing(NGX_CA_MAIN, &ox, &oy) != m) why = NGX_CA_NOMAIN;
    else if (psp_mem_range_generation(NGX_CA_MAIN, 512u * 512u * 4u) > m->mem_serial) why = NGX_CA_CPU;   /* P55: the copy would decode what the CPU wrote (splash) */
    else if (!ngx_ca_display(ngx_frame_requested)) why = NGX_CA_NOCOPY;
    for (uint32_t i = 0; i < n && !why; i++) {
        const ngu_record *q = &rec[i];
        if (q->kind == NGU_REC_IMAGE) { why = NGX_CA_IMAGE; break; }   /* movie frames and decoded menu pictures */
        if (q->kind == NGU_REC_COPY) {
            wrote = 1;
            if (ngx_ca_display(q->copy[6]) || ngx_ca_display(q->copy[10])) { why = NGX_CA_USED; ngx_ca_note(q, i); }
            continue;
        }
        if (q->kind != NGU_REC_DRAW && q->kind != NGU_REC_CLEAR && q->kind != NGU_REC_PTX && q->kind != NGU_REC_NATIVE) continue;
        if (q->kind == NGU_REC_DRAW && !wrote && copy == NGX_CA_NONE && ngx_ca_copy_form(q)) { copy = i; continue; }   /* first of all writers */
        wrote = 1;
        const ngu_raster *r = q->blk[NGU_BLK_RASTER]; const ngu_texture *tx = q->blk[NGU_BLK_TEX];
        if ((r && ngx_ca_display(r->fbp)) ||
            (q->kind == NGU_REC_DRAW && r && (r->enable >> NGU_TEXTURE_2D & 1) && tx && tx->addr[0] &&
             (ngx_ca_display(tx->addr[0]) || (tx->clut_addr && ngx_ca_display(tx->clut_addr))))) { why = NGX_CA_USED; ngx_ca_note(q, i); }
    }
    if (!why && copy == NGX_CA_NONE) why = NGX_CA_NOCOPY;
    if (why) {
        const unsigned c = why == NGX_CA_MOVIE || why == NGX_CA_IMAGE || why == NGX_CA_NOCOPY ? 8u : 2u;   /* the game runs ahead of this frame: past the flag 2 frame */
        if (c > ngx_ca_cool) ngx_ca_cool = c;
    } else if (ngx_ca_cool) { ngx_ca_cool--; why = NGX_CA_COOL; }
    ngx_ca_n[why]++;
    if (!why) ngx_ca_skip = copy;
}
static void ngx_chaina_report(void){
    if (ngx_stat[7] % 300u) return;
    fprintf(stderr, "PERF NGX_CHAINA frame=%llu direct=%llu off=%llu movie=%llu feedback=%llu nomain=%llu cpu=%llu image=%llu nocopy=%llu used=%llu cool=%llu\n", (unsigned long long)ngx_stat[7],
            (unsigned long long)ngx_ca_n[NGX_CA_DIRECT], (unsigned long long)ngx_ca_n[NGX_CA_OFF], (unsigned long long)ngx_ca_n[NGX_CA_MOVIE], (unsigned long long)ngx_ca_n[NGX_CA_FEEDBACK],
            (unsigned long long)ngx_ca_n[NGX_CA_NOMAIN], (unsigned long long)ngx_ca_n[NGX_CA_CPU], (unsigned long long)ngx_ca_n[NGX_CA_IMAGE], (unsigned long long)ngx_ca_n[NGX_CA_NOCOPY],
            (unsigned long long)ngx_ca_n[NGX_CA_USED], (unsigned long long)ngx_ca_n[NGX_CA_COOL]);
}
#endif
/* A decoded movie texture can be drawn underneath the game's own menu/UI.
 * Only the separate native video player owns the display exclusively. */
static int ngx_exclusive_movie_frame(void){
    extern volatile int sho_native_display;
    if(!sho_native_display)return 0;
#if SHO_FIX_CHAINA
    ngx_ca_cool=8u;
#endif
    ngu_frame_done();ngx_shown_valid=0;return 1;
}
/* Every submitted vertex/index/image has already been copied out of the
 * immutable CPU publication into this GXM owner's GPU storage. The producer
 * can reuse its CPU slot while GPU completion is pending. Scratch/textures,
 * output and exposure still wait for the SAME completion fence below.
 * Diagnostics that inspect records after completion retain the CPU lease. */
static int ngx_finish_frame_inputs(int inspect_after_finish, int async){
    ngx_end_scene();
    int released=0;
#if !defined(SHO_N1_CAPTURE) && !defined(SHO_N1_FLOW) && (!defined(SHO_N2_CAPTURE) || defined(SHO_N2_BENCH))   /* bench N2 copies at submission */
    if(!inspect_after_finish){
        ngx_frame_rec=NULL;ngx_frame_n=0;
        ngu_frame_done();released=1;
    }
#else
    (void)inspect_after_finish;
#endif
    if(async)return released;   /* P7: the output blit's notification completes this frame */
    const uint64_t t_fin=ngx_now();
    sceGxmFinish(ctx);ngx_async_forget();
    ngx_tm[3]+=ngx_now()-t_fin;
    return released;
}
static void ngx_present(uint32_t addr){
    SceCtrlData pad; memset(&pad, 0, sizeof pad); pad.ry = 128; sceCtrlPeekBufferPositive(0, &pad, 1);
    /* P12: the debug stick combos only with SELECT held. In a fight the right
     * stick down took a snapshot: ~2 s of card writes on the render worker, past
     * the guest's 3 s presentation wait, which ended the game (FATAL FFFFFFFE). */
    const int dbg = !SHO_NGX_DEBUG_FAST && (pad.buttons & SCE_CTRL_SELECT);
    /* P33: the record list alone, no images, needs no SELECT: one hand cannot
     * hold SELECT and the right stick, and the game does not use that stick. */
    const int combo = dbg && pad.ry < 40, snap = !SHO_NGX_DEBUG_FAST && pad.ry > 216;
    static int ngx_snap_held;
#ifdef SHO_N1_CAPTURE
    static uint64_t ngx_snap_at = 30;
#else
    static uint64_t ngx_snap_at = UINT64_MAX - 1; /* screenshots only on an explicit stick request */
#endif
    /* The matrix/array entries are native-only. The former legacy-view toggle
       now requests a native refresh; an interpreter view has no such draws. */
    if (combo && !ngx_buttons) { ngx_shown_valid = 0; ngx_since_on = 0; }
    ngx_buttons = combo;
    if (snap && !ngx_snap_held && ngx_show) { ngx_snap_at = ngx_stat[7] + 1; fprintf(stderr, "NGX SNAP request frame=%llu\n", (unsigned long long)ngx_snap_at); }
    {   /* P89 (diagnostic): the loading screen (089F5930: time, end, frame count,
         * state, active) and the screen fade (08D8B20C: rate, level) on every
         * frame while either moves; a record-by-record snapshot of every 6th
         * frame while loading, at most 10. */
        static unsigned lines, autos; static uint32_t last_key;
        const uint32_t ls = psp_read32(0x089F5930u), fo = psp_read32(0x08D8B20Cu);
        const int lok = ls >= 0x08800000u && ls < 0x0A000000u, fok = fo >= 0x08800000u && fo < 0x0A000000u;
        const int active = lok && psp_read8(ls + 0x14);
        const uint32_t ft = lok ? psp_read32(ls) : 0, fc = lok ? psp_read32(ls + 8) : 0, rate = fok ? psp_read32(fo + 0x18) : 0, level = fok ? psp_read32(fo + 0x24) : 0;
        const uint32_t key = ft ^ fc * 3u ^ rate * 5u ^ level * 7u ^ (uint32_t)active;
        if (key != last_key && lines < 1500) {
            last_key = key; lines++;
            float t, c, r, l; memcpy(&t, &ft, 4); memcpy(&c, &fc, 4); memcpy(&r, &rate, 4); memcpy(&l, &level, 4);
            fprintf(stderr, "NGX LOADSCR frame=%llu active=%d t=%.3f count=%.0f state=%u shown_c=%u fade_rate=%.4f fade_level=%.3f fade_colour=%u\n",
                    (unsigned long long)ngx_stat[7], active, (double)t, (double)c, lok ? (unsigned)psp_read32(ls + 0x10) : 0u, lok ? (unsigned)psp_read8(ls + 0xc) : 0u,
                    (double)r, (double)l, fok ? (unsigned)psp_read32(fo + 0x1c) : 0u);
        }
        (void)autos;
    }
    ngx_snap_held = snap;
    uint32_t n; const ngu_record *rec = ngu_ready_records(&n);
    { extern uint64_t ngu_ready_mem_serial(void); ngx_frame_mem_serial = ngu_ready_mem_serial(); }
#ifdef SHO_N2_BENCH
    uint32_t ngx_rec_tag; { extern uint32_t ngu_ready_tag(void); ngx_rec_tag = ngu_ready_tag(); }   /* the F1 recorder's frame tag (ngu.c) */
#endif
    if(ngx_exclusive_movie_frame())return;
    if(ngx_debug_show_repeat())return;
    ngx_frame_rec = rec; ngx_frame_n = rec ? n : 0;
    if (!ngx_show) ngx_shown_valid = 0;
    if (!rec || !n) { if (ngx_show&&ngx_shown_valid){ngx_repeats++;ngx_show_saved();} return; }
    if (!ngx_show) { ngu_frame_done(); return; }   /* executed only while shown: the shadow costs nothing otherwise */
    if (!NX.ready) ngx_init();
    if (NX.ready < 0) { ngu_frame_done(); return; }
    const uint64_t at = sceKernelGetProcessTimeWide(), lamp_before=ngx_light_stat[3];
    const sho_gpu168_stats api_before=gpu168;
#if SHO_CPUREC_TIMERS
    ngx_cr_api_on = ngx_stat[7] % 10u == 9u;   /* the frame the NGX API lines below will print */
#endif
    ngx_scene_ordinal=0;ngx_record_index=0;
    memset(&ngx_fog_rgb,0,sizeof ngx_fog_rgb);
    sho_ngu_debug_filter debug_filter={0};unsigned debug_world=0,debug_point=0,debug_lamp=0;
    memset(&ngx_frame_output,0,sizeof ngx_frame_output);ngx_frame_requested=ngx_vram(addr);
    ngx_async_frame_begin(); ngx_scratch_used = 0;
    ngx_glare_frame_begin();   /* g2: the visibility counters of the frame that last used this bank */
    ngx_ovl_frame(n, rec);
    memset(ngx_owned_uploads,0,sizeof ngx_owned_uploads);
    memset(&NL, 0, sizeof NL);   /* markers are per frame (light293_present) */
    memset(&ngx_disp_src, 0, sizeof ngx_disp_src); ngx_feedback_frame = 0;
    for (uint32_t i = 0; i < n && !ngx_feedback_frame; i++) if (rec[i].kind == NGU_REC_DRAW) {   /* P94: a draw reading the buffer it draws into */
        const ngu_raster *fr = rec[i].blk[NGU_BLK_RASTER]; const ngu_texture *ft = rec[i].blk[NGU_BLK_TEX];
        ngx_feedback_frame = fr && ft && (fr->enable >> NGU_TEXTURE_2D & 1) && ft->addr[0] && ngx_vram(ft->addr[0]) == ngx_vram(fr->fbp); }
    if (ngx_feedback_frame && ngx_stat[7] % 30 == 0) fprintf(stderr, "NGX FEEDBACK frame=%llu waits=%llu\n", (unsigned long long)ngx_stat[7], (unsigned long long)ngx_feedback_waits);
    ngx_vfog_frame(); ngx_w1_frame(); ngx_cjob_poll(); ngx_fv_budget = 1; ngx_vv_budget = 1;
    static int traced;
    if (!traced) for (uint32_t i = 0; i < n; i++) if (rec[i].kind == NGU_REC_DRAW && !(rec[i].vtype >> 23 & 1)) { traced = 1; ngx_trace = 3; break; }   /* the first 3D frames */
    NGX_TRACE("NGX T frame %llu records=%u\n", (unsigned long long)ngx_stat[7], (unsigned)n);
    if (ngx_bpool_used > NGX_BUF_POOL / 4 * 3 || ngx_nbuf >= NGX_BUFS / 2 || ngx_nvup >= NGX_VUPS / 2) { ngx_async_drain(); memset(ngx_bufs, 0, sizeof ngx_bufs); ngx_nbuf = 0; memset(ngx_vups, 0, sizeof ngx_vups); ngx_nvup = 0; ngx_bpool_used = 0; }   /* the last frame is finished */
#if !SHO_FIX_TEX_RING
    if (ngx_pool_used > NGX_TEX_POOL / 4 * 3 || ngx_ntex > NGX_TEX_MAX - 128) { ngx_async_drain(); ngx_pool_used = 0; ngx_ntex = 0; ngx_stat[17]++; }
#endif
#ifdef SHO_N1_FLOW
    const int steps=0,probe=0; /* ordinary execution: snapshots must not hide corruption */
    ngx_flow_begin(ngx_stat[7]+1==ngx_snap_at||ngx_stat[7]==ngx_snap_at,(unsigned)(ngx_stat[7]+1));
#ifdef SHO_N2_CAPTURE
    ngx_n2_begin(ngx_flow.active,(unsigned)(ngx_stat[7]+1));
#endif
#else
    /* stfix2 (diagnostic): the boss's frames (7 unlimited 04170000 scenes, a ~100 ms main
     * pass) dump themselves: up to 8 frames, 90 apart, with each draw's GPU time (NGX RGPU). */
    static uint64_t boss_full_seen, boss_last; static unsigned boss_dumps;
    enum { SHO_BOSS_DUMPS = 0 };   /* stfix5: off, each dump froze the game 300-480 ms; 8 turns it back on */
    const int boss_dump = ngx_region_full - boss_full_seen >= 5u && boss_dumps < SHO_BOSS_DUMPS && ngx_stat[7] >= boss_last + 90u;
    boss_full_seen = ngx_region_full;
    if (boss_dump) { boss_dumps++; boss_last = ngx_stat[7]; }
    const int steps = ngx_stat[7] == ngx_snap_at || boss_dump;   /* one frame record by record, the frame buffer every 16 records */
    const int probe = ngx_stat[7] == ngx_snap_at + 1;
#endif
#ifdef SHO_N2_BENCH
    ngx_n2_bench_begin(ngx_rec_tag,(unsigned)(ngx_stat[7]+1));   /* one compare unless the frame is tagged */
#endif
    ngx_gdiag = 0;   /* c348/c349 GPU A/B done; (ngx_since_on / 2 % 4) for the first 48 frames ran it */
#if SHO_AB79
    {   /* P79 (diagnostic): 300-frame phases of the fog variants, see ngx_vfog_pass.inc */
        static int last = -1; ngx_vfog_variant = (int)(ngx_stat[7] / 300u % 3u);
        if (ngx_vfog_variant != last) { last = ngx_vfog_variant; fprintf(stderr, "AB79 phase=%d frame=%llu us=%llu\n", ngx_vfog_variant, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide()); }
    }
#endif
#if SHO_ABW1
    {   /* Fable W1 (diagnostic): 300-frame phases, 0 hardware repeat, 1 the shader's frac */
        static int last = -1; ngx_abw1 = (int)(ngx_stat[7] / 300u % 2u);
        if (ngx_abw1 != last) { last = ngx_abw1; fprintf(stderr, "ABW1 phase=%d frame=%llu us=%llu\n", ngx_abw1, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide()); }
    }
#endif
#if SHO_ABF1
    {   /* Fable AB1 (diagnostic): 300-frame phases, 0 as is, 1 uncapped vblank, 2 feedback reads without sceGxmFinish */
        static int last = -1; ngx_abf1 = (int)(ngx_stat[7] / 300u % 3u);
        if (ngx_abf1 != last) { last = ngx_abf1; psp_display_set_uncapped(ngx_abf1 == 1);
            fprintf(stderr, "ABF1 phase=%d frame=%llu us=%llu uncapped=%d feedback_waits=%llu feedback_nofinish=%llu\n", ngx_abf1, (unsigned long long)ngx_stat[7],
                    (unsigned long long)sceKernelGetProcessTimeWide(), psp_display_is_uncapped(), (unsigned long long)ngx_feedback_waits, (unsigned long long)ngx_feedback_nofinish); }
    }
#endif
#if SHO_AB78
    {   /* P78 (diagnostic): 300-frame phases, 0 as is, 1 no fog pass, 2 no pixels (region clip) */
        static int last = -1; ngx_ab78 = (int)(ngx_stat[7] / 300u % 3u);
        if (ngx_ab78 != last) { last = ngx_ab78; fprintf(stderr, "AB78 phase=%d frame=%llu us=%llu\n", ngx_ab78, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide()); }
    }
#endif
#if SHO_ABFOG
    {   /* truckab2 (diagnostic): 300-frame phases of the fog mask, see ngx_vfog_pass.inc */
        static int last = -1; ngx_abfog = (int)(ngx_stat[7] / 300u % 3u);
        if (ngx_abfog != last) { last = ngx_abfog; fprintf(stderr, "ABFOG phase=%d frame=%llu us=%llu\n", ngx_abfog, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide()); }
    }
#endif
#if SHO_ABSHADOW
    {   /* shab2 (diagnostic): the one tap moved half a texel or centred, bias, far faces in the map, no flashlight shadows */
        static const float ks[7] = { 1.0f, 0.25f, 1.0f, 0.5f, 0.25f, 1.0f, 0.0f }, taps[7] = { 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        static const char *const names[7] = { "  1 AS IS", "  2 X4", "  3 CENTER", "  4 CENTER X2", "  5 CENTER X4", "  6 BACK FACES", "  7 NO SHADOW" };
        static int last = -1; const int ph = (int)(ngx_stat[7] / 300u % 7u);
        ngx_abshadow_k = ks[ph]; ngx_abshadow_tap = taps[ph]; ngx_abshadow_back = ph == 5; ngx_abshadow_name = names[ph];
        if (ph != last) { last = ph; fprintf(stderr, "ABSHADOW phase=%d frame=%llu us=%llu\n", ph, (unsigned long long)ngx_stat[7], (unsigned long long)sceKernelGetProcessTimeWide()); }
    }
#endif
    ngx_bench_frame_begin();
    ngx_serial_mode = 0; ngx_nreads = 0; ngx_buf_moved = ngx_buf_moved_frame = 0;   /* c351 alternated (ngx_since_on / 30 % 2): no difference */
    const int gdiag_frame = 0; ngx_since_on++;
    if (probe) { ngx_rec_base = rec; ngx_rec_n = n; memset(ngx_rec_mode, 0, sizeof ngx_rec_mode); }
    if (steps) fprintf(stderr, "NGX STEPS frame=%llu records=%u\n", (unsigned long long)ngx_stat[7], (unsigned)n);
#if SHO_FIX_CHAINA
    ngx_chaina_plan(rec, n, steps || probe || ngx_stat[7] + 1 == ngx_snap_at || ngx_stat[7] == ngx_snap_at);   /* the frames async_frame below leaves out */
#endif
    ngx_sd_plan(rec, n, steps || probe);   /* scenes SD: short independent runs after the next run on the open buffer */
    ngx_invd_frame(n, rec);   /* bug56 (diagnostic) */
    ngx_vfog_pre(rec, n);   /* truckab3 */
#if SHO_FIX_CHAIND
    ngx_shq_t = NULL;
#endif
    for (uint32_t ii = 0; ii < n; ii++) {
        const uint32_t i = ngx_sd_active ? ngx_sd_perm[ii] : ii;
        if (ngx_sc_pf.active && ii == ngx_sc_pf.end_ii) ngx_sc_proof_end();   /* scenes: the cropped run is done */
        ngx_record_index=i; ngx_loop_ii=ii;   /* bugsm: ngx_smoke_plan walks on in the loop's order */
#if SHO_FIX_CHAINA
        if (i == ngx_ca_skip) continue;   /* the screen copy of a direct frame */
#endif
        if(SHO_NGX_DEBUG_FAST){
            if(rec[i].kind==NGU_REC_LIGHT){
                sho_flash293_light lamp;
                if(sho_flash293_slot(rec[i].vaddr,rec[i].vtype,&lamp))debug_lamp|=lamp.active!=0;
            }
            unsigned reason=sho_ngu_debug_skip(&debug_filter,rec+i);
            if(reason){ngx_debug_skipped[reason]++;continue;}
            if(rec[i].kind==NGU_REC_DRAW&&!(rec[i].vtype&0x800000u))debug_world=1;
        }
        ngx_vfog_boundary(&rec[i]);   /* fab42: the sprite mask is stretched after its last record */
        ngx_smoke_boundary(&rec[i]);   /* fab44: the accumulated smoke is subtracted after its last draw */
        {   /* P58 (diagnostic): every write into the fog mask buffer 04170000, where the
             * inventory keeps its item photos, goes to a ring; the first read of a photo
             * (ngx_w417_dump) prints the ring: who drew the photos, and was it swallowed */
            const ngu_raster *wr = rec[i].blk[NGU_BLK_RASTER];
            const uint32_t dst = rec[i].kind == NGU_REC_COPY ? ngx_vram(rec[i].copy[10]) : (wr ? ngx_vram(wr->fbp) : 0);
            if (dst >= 0x04170000u && dst < 0x04190000u && (rec[i].kind == NGU_REC_DRAW || rec[i].kind == NGU_REC_CLEAR || rec[i].kind == NGU_REC_COPY)) {
                const int fs = NF.seen, fd = NF.done, swallowed = ngx_vfog_record(&rec[i]);
                ngx_w417_note(&rec[i], i, fs, fd, swallowed);
                if (swallowed) continue;
            } else if (ngx_vfog_record(&rec[i])) continue;
        }   /* fog2: ngx_vfog_record above, the native mask replaces the game's */
#ifdef SHO_N2_CAPTURE
        ngx_n2_record(&rec[i],i);
#endif
#ifdef SHO_N1_FLOW
        ngx_flow.record=i;
#endif
#ifdef SHO_N1_CAPTURE
        const int n1_copy = steps && i == 0 && rec[i].kind == NGU_REC_DRAW && rec[i].prim == 6 &&
            ((const ngu_texture *)rec[i].blk[NGU_BLK_TEX])->addr[0] == 0x0404C000u;
        if (n1_copy) ngx_n1_before(&rec[i]);
#endif
        if (steps) {
            const ngu_light_block *lb = rec[i].blk[NGU_BLK_LIGHT]; const ngu_raster *rb = rec[i].blk[NGU_BLK_RASTER];
            fprintf(stderr, "NGX RL %u emi=%06X amb=%08X dif=%06X spec=%06X upd=%u lamb=%08X atest=%d/%d/%02X\n", (unsigned)i, (unsigned)lb->emissive, (unsigned)lb->ambient, (unsigned)lb->diffuse,
                    (unsigned)lb->specular, (unsigned)lb->update, (unsigned)lb->light_ambient, rb->alpha_func, rb->alpha_ref, (unsigned)rb->alpha_mask);
        }
        if (steps) {
            const ngu_raster *ra = rec[i].blk[NGU_BLK_RASTER]; const ngu_texture *tt = rec[i].blk[NGU_BLK_TEX];
            fprintf(stderr, "NGX RT %u tex=%08X %dx%d bw=%u fmt=%d sw=%d clut=%08X cf=%d cs=%d cm=%02X cst=%d func=%d tcc=%d wrap=%d,%d uvs=%g,%g uvo=%g,%g fix=%06X/%06X vaddr=%08X iaddr=%08X depth=%d/%d\n", (unsigned)i,
                    (unsigned)tt->addr[0], 1 << tt->w[0], 1 << tt->h[0], (unsigned)tt->bw[0], tt->format, tt->swizzle, (unsigned)tt->clut_addr, tt->clut_format, tt->clut_shift, tt->clut_mask, tt->clut_start,
                    tt->func, tt->alpha, tt->wrap_u, tt->wrap_v, tt->uv_scale[0], tt->uv_scale[1], tt->uv_off[0], tt->uv_off[1], (unsigned)ra->blend_fix_src, (unsigned)ra->blend_fix_dst,
                    (unsigned)rec[i].vaddr, (unsigned)rec[i].iaddr, ra->depth_func, ra->depth_write);
        }
        /* P48: the burning house's fire draws (MatFX UV transform, P47) look
         * right from some angles, as full texture sheets from others. Per
         * fire draw of a snapshot frame: the texture matrix, the vertex UV
         * range before and after it, the eye depth range and the fog. */
        if (steps && rec[i].kind == NGU_REC_DRAW && ((const ngu_texture *)rec[i].blk[NGU_BLK_TEX])->map_mode == 1 && (rec[i].vtype & 0xFFFFFFu) == 0x0001FFu && !rec[i].iaddr) {
            const ngu_view *vv = rec[i].blk[NGU_BLK_VIEW]; const ngu_xform *xx = rec[i].blk[NGU_BLK_XFORM]; const ngu_raster *ra = rec[i].blk[NGU_BLK_RASTER];
            const unsigned nv = rec[i].count, st = 36u;
            const uint8_t *vd = rec[i].vertex_data && rec[i].vertex_bytes >= nv * st ? rec[i].vertex_data : psp_mem_ptr(rec[i].vaddr, nv * st);
            float lo[7] = { 1e30f, 1e30f, 1e30f, 1e30f, 1e30f, 255, 0 }, hi[7] = { -1e30f, -1e30f, -1e30f, -1e30f, -1e30f, 0, 0 };
            for (unsigned k = 0; vd && k < nv; k++) {
                const uint8_t *a = vd + k * st; float t[2], p[3], w[3], e;
                memcpy(t, a, 8); memcpy(p, a + 24, 12);
                for (int j = 0; j < 3; j++) w[j] = p[0] * xx->world.r[0][j] + p[1] * xx->world.r[1][j] + p[2] * xx->world.r[2][j] + xx->world.r[3][j];
                e = w[0] * vv->view.r[0][2] + w[1] * vv->view.r[1][2] + w[2] * vv->view.r[2][2] + vv->view.r[3][2];
                const float g0 = t[0] * vv->texmtx.r[0][0] + t[1] * vv->texmtx.r[1][0] + vv->texmtx.r[3][0];
                const float g1 = t[0] * vv->texmtx.r[0][1] + t[1] * vv->texmtx.r[1][1] + vv->texmtx.r[3][1];
                const float s[6] = { t[0], t[1], g0, g1, e, (float)a[11] };
                for (int j = 0; j < 6; j++) { if (s[j] < lo[j]) lo[j] = s[j]; if (s[j] > hi[j]) hi[j] = s[j]; }
            }
            fprintf(stderr, "NGX RM %u mtx=%g,%g/%g,%g/%g,%g/%g,%g uv=%g..%g,%g..%g g=%g..%g,%g..%g ez=%g..%g va=%g..%g fog=%g,%g,%06X lamb=%02X world0=%g,%g,%g\n", (unsigned)i,
                    vv->texmtx.r[0][0], vv->texmtx.r[0][1], vv->texmtx.r[1][0], vv->texmtx.r[1][1], vv->texmtx.r[2][0], vv->texmtx.r[2][1], vv->texmtx.r[3][0], vv->texmtx.r[3][1],
                    lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], lo[3], hi[3], lo[4], hi[4], lo[5], hi[5], ra->fog_far, ra->fog_dist, (unsigned)ra->fog_color,
                    (unsigned)(((const ngu_light_block *)rec[i].blk[NGU_BLK_LIGHT])->light_ambient >> 24), xx->world.r[0][0], xx->world.r[1][1], xx->world.r[2][2]);
        }
        if (steps && rec[i].kind == NGU_REC_DRAW && rec[i].count && rec[i].count <= 4) {   /* P89: small draws' first 40 vertex bytes */
            const uint8_t *vd = rec[i].vertex_data && rec[i].vertex_bytes >= 40u ? rec[i].vertex_data : psp_mem_ptr(rec[i].vaddr, 40u);
            if (vd) { char hx[100]; for (unsigned k = 0; k < 40; k++) snprintf(hx + 2 * k, 3, "%02X", vd[k]); fprintf(stderr, "NGX RVX %u %s\n", (unsigned)i, hx); }
        }
        if (steps) {
            const ngu_raster *ra = rec[i].blk[NGU_BLK_RASTER]; const ngu_texture *tt = rec[i].blk[NGU_BLK_TEX];
            fprintf(stderr, "NGX R %u kind=%u prim=%u vt=%06X n=%u fbp=%06X zbp=%06X en=%04X blend=%d/%d/%d st=%d/%d/%02X/%d%d%d mask=%08X tex=%08X f=%d map=%d fbw=%u\n", (unsigned)i, rec[i].kind, rec[i].prim,
                    (unsigned)rec[i].vtype, (unsigned)rec[i].count, (unsigned)ra->fbp, (unsigned)ra->zbp, (unsigned)ra->enable, ra->blend_op, ra->blend_src, ra->blend_dst,
                    ra->stencil_func, ra->stencil_ref, (unsigned)ra->stencil_mask, ra->stencil_fail, ra->stencil_zfail, ra->stencil_zpass, (unsigned)ra->pixel_mask, (unsigned)tt->addr[0], tt->func, tt->map_mode, (unsigned)ra->fbw);
        }
        /* P35: the blood particles (indexed quads, uv/colour/normal/position floats) fly up
         * and fade over ~2 s instead of a short splash (P34). Four consecutive frames from
         * a snapshot request, one line per draw: the game's step and each quad's first
         * vertex (alpha, position), to see whether motion and fading follow the step. */
        if (ngx_stat[7] >= ngx_snap_at && ngx_stat[7] < ngx_snap_at + 4 && rec[i].kind == NGU_REC_DRAW &&
            (rec[i].vtype & 0xFFFFFFu) == 0x0011FFu && rec[i].vaddr && rec[i].iaddr) {
            static char line[1400]; unsigned len = 0, top = 0;
            const uint32_t fr = psp_read32(0x08D8BF04u); uint32_t dtb = fr >= 0x08800000u && fr < 0x0A000000u ? psp_read32(fr + 8u) : 0; float dt; memcpy(&dt, &dtb, 4);
            const ngu_texture *tq = rec[i].blk[NGU_BLK_TEX];
            for (unsigned k = 0; k < rec[i].count && k < 192; k++) { const unsigned ix = psp_read16(rec[i].iaddr + 2u * k); if (ix > top) top = ix; }
            len += (unsigned)snprintf(line + len, sizeof line - len, "NGX RV frame=%llu rec=%u tex=%08X dt_game=%.4f quads=%u", (unsigned long long)ngx_stat[7], (unsigned)i, (unsigned)tq->addr[0], dt, (top + 1u) / 4u);
            for (unsigned k = 0; k <= top && k < 128 && len + 48 < sizeof line; k += 4) {
                const uint32_t va = rec[i].vaddr + 36u * k; uint32_t u[3]; float f[3];
                u[0] = psp_read32(va + 24u); u[1] = psp_read32(va + 28u); u[2] = psp_read32(va + 32u); memcpy(f, u, 12);
                len += (unsigned)snprintf(line + len, sizeof line - len, " %02X:%.2f,%.2f,%.2f", (unsigned)(psp_read32(va + 8u) >> 24), f[0], f[1], f[2]);
            }
            if (len + 2 < sizeof line) { line[len++] = '\n'; line[len] = 0; }
            fputs(line, stderr);
        }
#if SHO_FIX_CHAIND
        ngx_shq_scan(rec, ii, i, n);
        if (!ngx_shq_t)   /* a proof compares against the buffer the records name */
#endif
        if (rec[i].kind == NGU_REC_DRAW || rec[i].kind == NGU_REC_CLEAR) ngx_sc_proof_begin(rec, ii, i, n);   /* scenes: at most one every 3 s until proven */
        if (rec[i].kind == NGU_REC_DRAW) { const uint64_t t_draw = ngx_now(),draw_before=ngx_stat[0]; ngx_draw(&rec[i]); ngx_tm[2] += ngx_now() - t_draw;if(ngx_cur)ngx_scene_draws++;
            if (steps) { const uint64_t t_gpu = ngx_now(); ngx_end_scene(); sceGxmFinish(ctx); fprintf(stderr, "NGX RGPU %u us=%llu\n", (unsigned)i, (unsigned long long)(ngx_now() - t_gpu)); }   /* stfix2: this draw alone, plus one scene's load and store */
            const ngu_raster *dr=rec[i].blk[NGU_BLK_RASTER];
            if((SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)&&ngx_stat[0]>draw_before){
                if(rec[i].prim==0&&dr&&ngx_vram(dr->fbp)==0x04000000u&&dr->fbw==512&&dr->psm==3)debug_point=1;
                if(!(rec[i].vtype&0x800000u))debug_world=1;
            }
        }
        else if (rec[i].kind == NGU_REC_CLEAR) ngx_clear(&rec[i]);
        else if (rec[i].kind == NGU_REC_COPY) ngx_copy(&rec[i]);
        else if (rec[i].kind == NGU_REC_IMAGE) ngx_image_transfer(&rec[i]);
        else if (rec[i].kind == NGU_REC_PTX) ngx_ptx_draw(&rec[i]);   /* s1b */
        else if (rec[i].kind == NGU_REC_NATIVE) { const uint64_t t_draw = ngx_now(); if (rec[i].prim == 1) ngx_f1_draw(&rec[i]); else ngx_world_draw(&rec[i]); ngx_tm[2] += ngx_now() - t_draw; }
        else if (rec[i].kind == NGU_REC_LIGHT) {ngx_fog_rgb.known=0;ngx_light_mark(&rec[i]);}
        else if (rec[i].kind == NGU_REC_PROBE) { if (rec[i].count == NGX_GAMMA_PROBE) ngx_gamma_draw(&rec[i]); else if (rec[i].count == NGX_SHS_PROBE) ngx_shs_draw(&rec[i]); else ngx_glare_probe(&rec[i]); }   /* g2, bright, shadow1 */
        else ngx_fog_rgb.known=0;
        /* P85 (diagnostic): the burning house goes white (P84 screenshot) while
         * the debug view shows the scene buffer dark. In a snapshot frame the
         * mean colour of the drawn-to target after each of the last 24 records
         * and after the last record of each scene, so the record that whitens it shows. */
        if (steps && rec[i].kind != NGU_REC_LIGHT && (i + 24u >= n || i + 1u == n ||
            ((const ngu_raster *)rec[i + 1u].blk[NGU_BLK_RASTER])->fbp != ((const ngu_raster *)rec[i].blk[NGU_BLK_RASTER])->fbp)) {
            unsigned px, py; ngx_target *pt = ngx_containing(ngx_vram(((const ngu_raster *)rec[i].blk[NGU_BLK_RASTER])->fbp), &px, &py);
            if (pt && pt->pixels) {
                ngx_end_scene(); sceGxmFinish(ctx);
                const unsigned s = (unsigned)scale, w = (pt->w - px < 480u ? pt->w - px : 480u) * s, h = (pt->h - py < 272u ? pt->h - py : 272u) * s;
                uint64_t c[3] = { 0, 0, 0 }; unsigned m = 0, white = 0;
                for (unsigned y = 1; y < h; y += 8) for (unsigned x = 1; x < w; x += 8) {
                    const uint32_t v = ((const uint32_t *)pt->pixels)[(size_t)(py * s + y) * pt->pitch + px * s + x];
                    c[0] += v & 255u; c[1] += v >> 8 & 255u; c[2] += v >> 16 & 255u; m++; white += (v & 0xF0F0F0u) == 0xF0F0F0u;
                }
                if (m) fprintf(stderr, "NGX PX %u target=%08X at=%u,%u rgb=%.1f,%.1f,%.1f white=%.3f\n", (unsigned)i, (unsigned)pt->fbp, px, py,
                               (double)c[0] / m, (double)c[1] / m, (double)c[2] / m, (double)white / m);
            }
        }
#ifdef SHO_N1_CAPTURE
        if (n1_copy) ngx_n1_after(&rec[i]);
#endif
    }
    ngx_sc_proof_end();   /* scenes: a proof run that ended with the frame */
    ngx_vfog_close();   /* fab42: a mask still open at the end of the frame */
    ngx_smoke_frame_end();   /* fab44; bugsm: and the frame's plan */
    ngx_visual_frame_end();   /* f1d3: a grid the bench asked for (sho_visual_request), F1 markers of the frame */
    ngx_record_index=n;
    NGX_TRACE("NGX T end scene\n");
    NGX_TRACE("NGX T finish\n");
    const int async_frame=ngx_async_on()&&!steps&&!probe&&ngx_show&&ngx_stat[7]+1!=ngx_snap_at&&ngx_stat[7]!=ngx_snap_at;   /* snapshots read targets */
    const int input_released=ngx_finish_frame_inputs(probe,async_frame);
    if(input_released)rec=NULL; /* The producer may already be reusing it. */
    if((SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)&&debug_point){
        ngx_target *p=ngx_find_layout(0x04000000u,512,4);
        if(p&&p->pixels&&p->h){
            atomic_store_explicit(&ngx_debug_exposure_pair,sho_ngu_debug_exposure_pair(p->pixels,p->w*(unsigned)scale,(unsigned)scale),memory_order_release);}
    }
#ifdef SHO_N1_FLOW
    ngx_flow_end();
#endif
#ifdef SHO_N2_CAPTURE
    ngx_n2_end();
#endif
    if (probe) { ngx_smap_probe(rec, n); ngx_rec_base = NULL; }
    {   unsigned changed[3] = { 0, 0, 0 }; char where[200]; size_t wl = 0; where[0] = 0;
        for (unsigned i = 0; i < ngx_nreads; i++) if (psp_mem_range_generation(ngx_reads[i].a, ngx_reads[i].n) != ngx_reads[i].gen) {
            changed[ngx_reads[i].kind]++;
            if (wl + 24 < sizeof where) wl += (size_t)snprintf(where + wl, sizeof where - wl, " %u:%08X+%X", ngx_reads[i].kind, (unsigned)ngx_reads[i].a, (unsigned)ngx_reads[i].n); }
        if (ngx_buf_moved) fprintf(stderr, "NGX BUF frame=%llu moved=%u moved_same_frame=%u\n", (unsigned long long)ngx_stat[7], ngx_buf_moved, ngx_buf_moved_frame);
        if (changed[0] || changed[1] || changed[2])
            fprintf(stderr, "NGX RACE frame=%llu serial=%d reads=%u changed_vtx=%u changed_tex=%u changed_clut=%u%s\n", (unsigned long long)ngx_stat[7], ngx_serial_mode, ngx_nreads, changed[0], changed[1], changed[2], where);
    }
    NGX_TRACE("NGX T finished\n");
    if (ngx_trace) ngx_trace--;
    if(!input_released)ngu_frame_done(); /* Never clear a newer publication. */
    ngx_bench_frame_end();
    ngx_stat[7]++;
    ngx_ptx_report();   /* s1b */
    ngx_sc_report();   /* scenes */
#if SHO_FIX_CHAINA
    ngx_chaina_report();
#endif
    const uint64_t t_show = ngx_now();
    if (ngx_show) {
        unsigned ox, oy;
        ngx_target *t;
#if SHO_FIX_CHAINA
        const int ca_direct = ngx_ca_skip != NGX_CA_NONE;   /* this frame's picture, drawn this frame or not */
        if (ca_direct) ngx_frame_output = (sho_ngx_output){ NGX_CA_MAIN, NGX_CA_MAIN, 512u, 4u, 0u, 0u, 1u };
#else
        const int ca_direct = 0;
#endif
        if(ngx_frame_output.valid){
            t=ngx_find_layout(ngx_frame_output.canvas,ngx_frame_output.stride,ngx_frame_output.bpp);
            ox=ngx_frame_output.x;oy=ngx_frame_output.y;ngx_output_owned++;
            ngx_output_mismatch+=ngx_frame_output.address!=ngx_frame_requested;
            if(steps||probe||ngx_stat[7]%30==0)
                fprintf(stderr,"NGX OUTPUT frame=%llu requested=%08X selected=%08X x=%u y=%u owned=%llu mismatches=%llu\n",
                    (unsigned long long)ngx_stat[7],addr,ngx_frame_output.address,ox,oy,
                    (unsigned long long)ngx_output_owned,(unsigned long long)ngx_output_mismatch);
        }else t = ngx_containing(addr, &ox, &oy);
        if ((ca_direct || ngx_output_is_current(t)) && t && ox < t->w && oy < t->h) {
            const unsigned s = (unsigned)scale, W = (t->w - ox) * s, H = (t->h - oy) * s;
            const unsigned screenW=480u*s,screenH=272u*s;
            const unsigned ww = W < screenW ? W : screenW, hh = H < screenH ? H : screenH;
#if SHO_NGX_GPU_BLIT
            if(async_frame&&ngx_async_show(t,ox*s,oy*s,ww,hh)){ngx_async_queued=1;ngx_last_async=1;ngx_show_gpu++;}   /* P7 */
#endif
            if(!ngx_async_queued){
            if(async_frame){ngx_end_scene();sceGxmFinish(ctx);ngx_async_forget();}
            /* c346 NGX TIME: 212 ms here, reading the frame from GPU memory about seven times; once now */
            if(!ngx_save_output(t,ox*s,oy*s,ww,hh)){
                ngx_show_saved();return;
            }
            ngx_last_async=0;
            ngx_show_last();
            }
            ngx_shown_valid = 1;
            if((SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)&&debug_world)ngx_debug_world_ready=1;
            ngx_stat[12]++;
#ifdef SHO_N1_CAPTURE
            /* Archived noise/serial experiment: capture builds only. */
            /* Noise: a block whose row-to-row change jumps far above its own last frame (sparse samples). */
            static uint32_t hf_prev[17][30]; static int hf_have; static uint64_t auto_last; static unsigned auto_dumps;
            uint32_t hf[17][30]; memset(hf, 0, sizeof hf);
            for (unsigned y = 0; y + 1 < hh; y += 8) {
                const uint32_t *r0 = (const uint32_t *)t->pixels + (oy * s + y) * t->pitch + ox * s, *r1 = r0 + t->pitch;
                for (unsigned x = 0; x < ww; x += 8) {
                    const uint32_t p0 = r0[x], p1 = r1[x]; unsigned d = 0;
                    for (int c = 0; c < 24; c += 8) { const int e = (int)(p0 >> c & 255) - (int)(p1 >> c & 255); d += (unsigned)(e < 0 ? -e : e); }
                    hf[y >> 5][x >> 5] += d;
                }
            }
            unsigned noisy = 0; char where[200]; size_t wl = 0; where[0] = 0;
            for (unsigned by = 0; by < 17; by++) for (unsigned bx = 0; bx < 30; bx++) {
                const unsigned an = hf[by][bx] / 16, ap = hf_prev[by][bx] / 16;   /* per sample: 4 rows x 4 columns */
                if (an > 250 || (hf_have && an > 120 && an * 2 > ap * 5 + 60)) {
                    noisy++; if (wl + 14 < sizeof where) wl += (size_t)snprintf(where + wl, sizeof where - wl, " %u,%u:%u/%u", bx, by, an, ap); }
            }
            memcpy(hf_prev, hf, sizeof hf); hf_have = 1;
            if (noisy) fprintf(stderr, "NGX NOISE frame=%llu blocks=%u%s\n", (unsigned long long)ngx_stat[7], noisy, where);
            static unsigned periodic;
            if (ngx_since_on > 6 && ngx_since_on % 5 == 0 && periodic < 60) {
                periodic++;
                pixel_snapshot(ngx_serial_mode ? "seq-ser" : "seq-ngx", (unsigned)ngx_stat[7], display_mem, 960, 544, 1024, 2);
                const ngx_target *sc = ngx_find_layout(0x0404C000u, 512, 4);
                if (sc) pixel_snapshot_alpha(ngx_serial_mode ? "seq-ser-scene" : "seq-ngx-scene", (unsigned)ngx_stat[7], sc->pixels, sc->w * (unsigned)scale, sc->h * (unsigned)scale, sc->pitch, (unsigned)scale);
                fprintf(stderr, "NGX SEQ SNAPSHOT frame=%llu n=%u serial=%d display=%08X target=%08X\n", (unsigned long long)ngx_stat[7], periodic, ngx_serial_mode, (unsigned)addr, (unsigned)t->fbp);
            }
            if (noisy >= 2 && auto_dumps < 4 && ngx_stat[7] >= auto_last + 10) {
                auto_last = ngx_stat[7]; auto_dumps++;
                char label[48];
                pixel_snapshot("auto-ngx", (unsigned)ngx_stat[7], display_mem, 960, 544, 1024, 2);
                for (unsigned i = 0; i < ngx_ntargets; i++) {
                    const ngx_target *q = &ngx_targets[i];
                    snprintf(label, sizeof label, "auto-ngx-%08X", (unsigned)q->fbp);
                    pixel_snapshot_alpha(label, (unsigned)ngx_stat[7], q->pixels, q->w * (unsigned)scale, q->h * (unsigned)scale, q->pitch, (unsigned)scale);
                }
                fprintf(stderr, "NGX AUTO SNAPSHOT frame=%llu display=%08X target=%08X stride=%u bpp=%u ox=%u oy=%u\n", (unsigned long long)ngx_stat[7], (unsigned)addr, (unsigned)t->fbp, t->stride, t->bpp, ox, oy);
            }
#endif
        }else if(ngx_shown_valid){ngx_repeats++;ngx_show_saved();}
        if(async_frame&&!ngx_async_queued){ngx_end_scene();sceGxmFinish(ctx);ngx_async_forget();}   /* P7: nothing queued completes it */
        if (ngx_stat[7] == ngx_snap_at || ngx_stat[7] == ngx_snap_at + 1) {   /* two consecutive native frames, ours beside the main renderer's */
            /* P33: no images. Opening a file on ux0 took ~0.8 s each; with the
             * targets and the display it passed the guest's 3 s presentation
             * wait and ended the game (P32, FATAL FFFFFFFE). The video capture
             * shows the picture; this frame logs only its record list. */
            fprintf(stderr, "NGX SNAPSHOT frame=%llu display=%08X\n", (unsigned long long)ngx_stat[7], (unsigned)addr);
            if (t && t->pixels && ox < t->w && oy < t->h) {   /* P85: the mean of what is shown */
                ngx_end_scene(); sceGxmFinish(ctx);
                const unsigned s = (unsigned)scale, w = (t->w - ox < 480u ? t->w - ox : 480u) * s, h = (t->h - oy < 272u ? t->h - oy : 272u) * s;
                uint64_t c[3] = { 0, 0, 0 }; unsigned m = 0, white = 0;
                for (unsigned y = 1; y < h; y += 8) for (unsigned x = 1; x < w; x += 8) {
                    const uint32_t v = ((const uint32_t *)t->pixels)[(size_t)(oy * s + y) * t->pitch + ox * s + x];
                    c[0] += v & 255u; c[1] += v >> 8 & 255u; c[2] += v >> 16 & 255u; m++; white += (v & 0xF0F0F0u) == 0xF0F0F0u;
                }
                if (m) fprintf(stderr, "NGX PX shown target=%08X at=%u,%u rgb=%.1f,%.1f,%.1f white=%.3f\n", (unsigned)t->fbp, ox, oy,
                               (double)c[0] / m, (double)c[1] / m, (double)c[2] / m, (double)white / m);
            }
        }
        /* P86 (diagnostic): the burning house, New Game and the loading screen
         * sometimes show all white. Every frame, 64 pixels of what is shown;
         * on each change to or from white, where the display copy took its
         * texture and what the scene buffer 0404C000 holds. */
        if (t && t->pixels && ox < t->w && oy < t->h) {
            static int was_white; static unsigned logged;
            const unsigned s = (unsigned)scale; unsigned white = 0;
            for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++) {
                const uint32_t v = ((const uint32_t *)t->pixels)[(size_t)(oy * s + 17u + y * 32u * s) * t->pitch + ox * s + 29u + x * 56u * s];
                white += (v & 0xF0F0F0u) == 0xF0F0F0u;
            }
            const int is_white = white >= 48;
            if (is_white != was_white && logged < 400) {
                logged++; was_white = is_white;
                unsigned qx = 0, qy = 0, q4 = 0; const ngx_target *q = ngx_containing(0x0404C000u, &qx, &qy);
                if (q && q->pixels && (qx + 420u) * s <= q->w * s && (qy + 240u) * s <= q->h * s) for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++) {
                    const uint32_t v = ((const uint32_t *)q->pixels)[(size_t)(qy * s + 17u + y * 32u * s) * q->pitch + qx * s + 29u + x * 56u * s];
                    q4 += (v & 0xF0F0F0u) == 0xF0F0F0u;
                }
                fprintf(stderr, "NGX WHITE frame=%llu white=%u/64 shown=%08X at=%u,%u copy=%d decoded=%d tex=%08X src=%08X src_at=%u,%u src_size=%ux%u src_written=%llu scene=%08X scene_at=%u,%u scene_size=%ux%u scene_written=%llu scene_white=%u/64 records=%u\n",
                        (unsigned long long)ngx_stat[7], white, (unsigned)t->fbp, ox, oy, ngx_disp_src.valid, ngx_disp_src.decoded, (unsigned)ngx_disp_src.tex,
                        (unsigned)ngx_disp_src.src, ngx_disp_src.ox, ngx_disp_src.oy, ngx_disp_src.w, ngx_disp_src.h, (unsigned long long)ngx_disp_src.written,
                        q ? (unsigned)q->fbp : 0u, qx, qy, q ? q->w : 0u, q ? q->h : 0u, q ? (unsigned long long)q->written_frame : 0ull, q4, (unsigned)n);
            }
        }
    }
    ngx_tm[4] += ngx_now() - t_show;
    ngx_stat[8] += sceKernelGetProcessTimeWide() - at;
    {   /* spawn (diagnostic): a frame that converts many new texels, or a long one; with the game thread's
         * decodes (ngu_texfast_stats, cumulative) since the previous line. One test reads both costs. */
        extern uint64_t ngu_texfast_stats[4]; static uint64_t last[4];
        const uint64_t total = sceKernelGetProcessTimeWide() - at;
        if (ngx_spawn_tex[1] >= 20000u || total >= 40000u) {
            uint64_t g[4]; for (unsigned k = 0; k < 4; k++) { g[k] = ngu_texfast_stats[k] - last[k]; last[k] = ngu_texfast_stats[k]; }
            fprintf(stderr, "SPAWN NGX frame=%llu t_ms=%llu total_us=%llu new_textures=%llu new_texels=%llu convert_us=%llu pool_copy_us=%llu ns_per_texel=%.0f decode_textures=%llu decode_texels=%llu decode_us=%llu decode_ns_per_texel=%.0f decode_fallbacks=%llu\n",
                    (unsigned long long)ngx_stat[7], (unsigned long long)(sceKernelGetProcessTimeWide() / 1000u), (unsigned long long)total,
                    (unsigned long long)ngx_spawn_tex[0], (unsigned long long)ngx_spawn_tex[1], (unsigned long long)ngx_spawn_tex[2], (unsigned long long)ngx_spawn_tex[3],
                    ngx_spawn_tex[1] ? ngx_spawn_tex[2] * 1000.0 / (double)ngx_spawn_tex[1] : 0.0,
                    (unsigned long long)g[0], (unsigned long long)g[1], (unsigned long long)g[2], g[1] ? g[2] * 1000.0 / (double)g[1] : 0.0, (unsigned long long)g[3]);
        }
        memset(ngx_spawn_tex, 0, sizeof ngx_spawn_tex);
    }
    if (!steps && !probe && ngx_stat[7] != ngx_snap_at + 1 && (gdiag_frame || ngx_stat[7] % 3 == 0))
        fprintf(stderr, "NGX TIME serial=%d gdiag=%d show_gpu=%llu show_cpu=%llu frame=%llu total=%llu tex=%llu vtx=%llu draw=%llu finish=%llu show=%llu scenes=%llu records=%u\n", ngx_serial_mode, gdiag_frame ? ngx_gdiag : -1,
                (unsigned long long)ngx_show_gpu, (unsigned long long)ngx_show_cpu, (unsigned long long)ngx_stat[7],
                (unsigned long long)(sceKernelGetProcessTimeWide() - at), (unsigned long long)ngx_tm[0], (unsigned long long)ngx_tm[1], (unsigned long long)ngx_tm[2],
                (unsigned long long)ngx_tm[3], (unsigned long long)ngx_tm[4], (unsigned long long)ngx_tm[5], (unsigned)n);
    {ngx_cost_period *p=&ngx_cost[SHO_NGX_DEBUG_FAST?debug_lamp:(ngx_light_stat[3]!=lamp_before)];
     p->frames++;p->total+=sceKernelGetProcessTimeWide()-at;
     p->tex+=ngx_tm[0];p->vtx+=ngx_tm[1];p->draw+=ngx_tm[2];
     p->finish+=ngx_tm[3];p->show+=ngx_tm[4];
     p->captures+=ngx_stat[7]==ngx_snap_at||ngx_stat[7]==ngx_snap_at+1;}
    if(ngx_stat[7]%10==0){
        static const char *const api_names[]={"begin","end","vertex_uniform","fragment_uniform","draw"};
        for(unsigned k=0;k<5;k++)fprintf(stderr,"NGX API frame=%llu api=%s calls=%llu wall_us=%llu measured=%d GPU_timestamp=0\n",
            (unsigned long long)ngx_stat[7],api_names[k],(unsigned long long)(gpu168.calls[k]-api_before.calls[k]),
            (unsigned long long)(gpu168.us[k]-api_before.us[k]),render161_consumer);
    }
    ngx_lampcull_frame();
    memset(ngx_tm, 0, sizeof ngx_tm);
    if (ngx_stat[7] % 10 == 0)
        fprintf(stderr, "PERF NGX recorded_frames=%llu dropped_frames=%llu queued_frames=%llu arena_switches=%llu buf_copied_kb=%llu buf_hits=%llu buffers=%u frames=%llu draws=%llu skipped=%llu tex_decoded=%llu tex_hits=%llu target_tex=%llu clears=%llu copies=%llu sprites3d=%llu copy_skipped=%llu shown=%llu tex_fail=%llu self_reads=%llu us_per_frame=%.0f targets=%u vfmts=%u bfmts=%u tex_pool_flush_mid=%llu tex_no_target=%llu tex_decode_fail=%llu tex_pool_reset=%llu tex_pool_kb=%u fix_split=%llu tex_env_map=%llu light_marks=%llu beam_draws=%llu shadow_dropped=%llu lamp_frames=%llu layout_drops=%llu\n",
                (unsigned long long)ngu_stats[5], (unsigned long long)ngu_stats[6], (unsigned long long)ngu_stats[10], (unsigned long long)ngu_stats[11], (unsigned long long)(ngx_buf_copied >> 10), (unsigned long long)ngx_buf_hits, ngx_nbuf,
                (unsigned long long)ngx_stat[7], (unsigned long long)ngx_stat[0], (unsigned long long)ngx_stat[1], (unsigned long long)ngx_stat[2],
                (unsigned long long)ngx_stat[3], (unsigned long long)ngx_stat[4], (unsigned long long)ngx_stat[5], (unsigned long long)ngx_stat[6], (unsigned long long)ngx_stat[13], (unsigned long long)ngx_stat[11], (unsigned long long)ngx_stat[12], (unsigned long long)ngx_stat[9], (unsigned long long)ngx_stat[10],
                (double)ngx_stat[8] / (double)ngx_stat[7], ngx_ntargets, ngx_nvfmt, ngx_nbfmt,
                (unsigned long long)ngx_stat[14], (unsigned long long)ngx_stat[15], (unsigned long long)ngx_stat[16], (unsigned long long)ngx_stat[17], (unsigned)(ngx_pool_used >> 10), (unsigned long long)ngx_stat[18], (unsigned long long)ngx_stat[19],
                (unsigned long long)ngx_light_stat[0], (unsigned long long)ngx_light_stat[1], (unsigned long long)ngx_light_stat[2], (unsigned long long)ngx_light_stat[3], (unsigned long long)ngx_layout_drops);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_ASYNC frame=%llu on=%d queued=%llu fence_wait_ms=%.3f drains=%llu holds=%llu\n",
        (unsigned long long)ngx_stat[7],ngx_async_on(),(unsigned long long)ngx_async_frames,ngx_async_wait_us/1000.,(unsigned long long)ngx_async_drains,(unsigned long long)ngx_async_holds);
    ngx_fx_cheap_report(); ngx_fogc1_report();
#if SHO_FIX_CHAINBC_B || SHO_FIX_CHAINBC_C
    ngx_cbc_report();
#endif
#if SHO_FIX_CPUREC || SHO_CPUREC_INDEX || SHO_CPUREC_W1MEMO || SHO_CPUREC_TIMERS || SHO_CPUREC_LOOKUP || SHO_CPUREC_RGB || SHO_CPUREC_USET || SHO_CPUREC_STATE
    if (ngx_stat[7] % 300 == 0) {   /* cpu/rec: what is switched on and that it is taken */
        unsigned long long uf = 0, uc = 0, w1 = 0, st = 0; unsigned ug = 0, ub = 0;
#if SHO_CPUREC_USET
        uf = ngx_ufast_hits; uc = ngx_ufast_calls; ug = ngx_ufast_good; ub = ngx_ufast_bad;
#endif
#if SHO_CPUREC_W1MEMO
        w1 = ngx_w1_memo_hits;
#endif
#if SHO_CPUREC_STATE
        st = ngx_cr_state_skips;
#endif
        fprintf(stderr, "PERF NGX_CPUREC frame=%llu index=%d w1memo=%d timers=%d lookup=%d rgb=%d uset=%d state=%d uset_direct=%llu uset_calls=%llu params_direct=%u params_call=%u w1_memo_hits=%llu state_skips=%llu\n",
                (unsigned long long)ngx_stat[7], SHO_CPUREC_INDEX, SHO_CPUREC_W1MEMO, SHO_CPUREC_TIMERS, SHO_CPUREC_LOOKUP, SHO_CPUREC_RGB, SHO_CPUREC_USET, SHO_CPUREC_STATE, uf, uc, ug, ub, w1, st);
    }
#endif
#if SHO_DIAG_RECCOST
    if (ngx_stat[7] % 300 == 0) {
        const uint64_t c0 = ngx_now(); for (unsigned i = 0; i < 64u; i++) (void)ngx_now();
        const double clock_ns = (double)(ngx_now() - c0) * 1000.0 / 65.0;
        double s[NGX_RC_N]; for (unsigned i = 0; i < NGX_RC_N; i++) s[i] = NRC.n[i] ? (double)NRC.us[i] / (double)NRC.n[i] : 0.0;
        const double d = NRC.draws ? (double)NRC.draws : 1.0;
        fprintf(stderr, "PERF NGX_RECCOST frame=%llu draws=%llu sampled=%llu clock_ns=%.0f head=%.2f tex=%.2f scene=%.2f index=%.2f verts=%.2f prog=%.2f vuni=%.2f funi=%.2f state=%.2f submit=%.2f uset_us=%.2f uset_calls=%.1f uset_floats=%.1f indices=%.1f vertices=%.1f\n",
                (unsigned long long)ngx_stat[7], (unsigned long long)NRC.draws, (unsigned long long)NRC.n[NGX_RC_SUBMIT], clock_ns, s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8], s[9],
                NRC.uset_draws ? (double)NRC.uset_us / (double)NRC.uset_draws : 0.0, (double)NRC.uset_calls / d, (double)NRC.uset_floats / d, (double)NRC.indices / d, (double)NRC.verts / d);
        memset(&NRC, 0, sizeof NRC);
    }
#endif
    if (ngx_stat[7] % 300 == 0) {   /* fix textures: stand-ins made, made whole, texels put off; the ring */
        extern uint64_t ngu_tb_stats[3];
#if SHO_FIX_TEX_RING
        fprintf(stderr, "PERF NGX_TEXRING frame=%llu cursor_kb=%u slots=%u evicted=%llu wraps=%llu full_stops=%llu stand_ins=%llu made_whole=%llu put_off_kpx=%llu\n", (unsigned long long)ngx_stat[7], (unsigned)(ngx_pool_used >> 10), ngx_ntex,
                (unsigned long long)ngx_ring_evicted, (unsigned long long)ngx_ring_wraps, (unsigned long long)ngx_stat[14], (unsigned long long)ngu_tb_stats[0], (unsigned long long)ngu_tb_stats[1], (unsigned long long)(ngu_tb_stats[2] / 1000u));
#else
        fprintf(stderr, "PERF NGX_TEXRING frame=%llu stand_ins=%llu made_whole=%llu put_off_kpx=%llu\n", (unsigned long long)ngx_stat[7], (unsigned long long)ngu_tb_stats[0], (unsigned long long)ngu_tb_stats[1], (unsigned long long)(ngu_tb_stats[2] / 1000u));
#endif
    }
#if SHO_DIAG_TEXCOST
    if (ngx_stat[7] % 300 == 0) {
        unsigned live = 0, dead = 0;
#if SHO_FIX_TEX_RING
        for (unsigned i = 0; i < ngx_ntex; i++) if (ngx_slot[i].end) { if (ngx_slot[i].addr == NGX_SLOT_DEAD) dead++; else live++; }
#endif
        fprintf(stderr, "PERF NGX_TEXCOST frame=%llu binds=%llu walked=%llu memo_hits=%llu memo_walks=%llu ready=%llu wrong=%llu slots=%u live=%u dead=%u decoded_us=%llu decoded_n=%llu target_us=%llu target_n=%llu none_us=%llu none_n=%llu\n",
                (unsigned long long)ngx_stat[7], (unsigned long long)ngx_tc.binds, (unsigned long long)ngx_tc.walked, (unsigned long long)ngx_tc.memo_hits, (unsigned long long)ngx_tc.memo_walks,
                (unsigned long long)ngx_tc.ready, (unsigned long long)ngx_tc.wrong, ngx_ntex, live, dead,
                (unsigned long long)ngx_tc.us[0], (unsigned long long)ngx_tc.n[0], (unsigned long long)ngx_tc.us[1], (unsigned long long)ngx_tc.n[1], (unsigned long long)ngx_tc.us[2], (unsigned long long)ngx_tc.n[2]);
        memset(&ngx_tc, 0, sizeof ngx_tc);
    }
#endif
#if SHO_NGX_GECULL
    if (ngx_stat[7] % 300 == 0)
        fprintf(stderr, "PERF NGX_GECULL frame=%llu draws=%llu changed=%llu emptied=%llu triangles=%llu dropped=%llu\n", (unsigned long long)ngx_stat[7],
                (unsigned long long)ngx_gecull_draws, (unsigned long long)ngx_gecull_changed, (unsigned long long)ngx_gecull_empty,
                (unsigned long long)ngx_gecull_tris, (unsigned long long)ngx_gecull_dropped);
#endif
    if(ngx_stat[7]%30==0){extern uint64_t sho_skin952_calls,sho_skin952_vertices,sho_skin952_fallback;   /* P17, P19 */
        extern uint64_t sho_skin4_calls,sho_skin4_vertices,sho_skin4_fallback;   /* P51 */
        extern uint64_t sho_skin3_calls,sho_skin3_vertices,sho_skin3_fallback;   /* Fable fab3 */
        fprintf(stderr,"PERF SKIN3 frame=%llu calls=%llu vertices=%llu fallback=%llu\n",(unsigned long long)ngx_stat[7],(unsigned long long)sho_skin3_calls,(unsigned long long)sho_skin3_vertices,(unsigned long long)sho_skin3_fallback);
        fprintf(stderr,"PERF SKIN4 frame=%llu calls=%llu vertices=%llu fallback=%llu\n",(unsigned long long)ngx_stat[7],(unsigned long long)sho_skin4_calls,(unsigned long long)sho_skin4_vertices,(unsigned long long)sho_skin4_fallback);
        extern uint32_t sho_leaf_calls[]; extern uint64_t sho_igcread_calls, sho_igcread_bytes, sho_morph_calls, sho_morph_targets;
        fprintf(stderr,"PERF SKIN952 frame=%llu calls=%llu vertices=%llu fallback=%llu particle_field=%u sprites=%u sprites2=%u tex_rehash_hits=%llu tex_rehash_misses=%llu igcread_calls=%llu igcread_bytes=%llu morph_calls=%llu morph_targets=%llu lit_alpha_scaled=%llu lit_alpha_failed=%llu\n",(unsigned long long)ngx_stat[7],
        (unsigned long long)sho_skin952_calls,(unsigned long long)sho_skin952_vertices,(unsigned long long)sho_skin952_fallback,
        sho_leaf_calls[2],sho_leaf_calls[3],sho_leaf_calls[4],(unsigned long long)ngx_tex_rehash_hits,(unsigned long long)ngx_tex_rehash_misses,(unsigned long long)sho_igcread_calls,(unsigned long long)sho_igcread_bytes,(unsigned long long)sho_morph_calls,(unsigned long long)sho_morph_targets,(unsigned long long)ngx_lit_alpha_scaled,(unsigned long long)ngx_lit_alpha_failed);}
    if(ngx_stat[7]%30==0)fprintf(stderr,"PERF NGX_COMPILE frame=%llu queued=%llu done=%llu queue_full=%llu fvariants=%u vvariants=%u skipped=%llu\n",
        (unsigned long long)ngx_stat[7],(unsigned long long)ngx_cjob_queued,(unsigned long long)ngx_cjob_done,(unsigned long long)ngx_cjob_full,ngx_nfvars,ngx_nvvars,(unsigned long long)ngx_compile_skipped);
    if(ngx_stat[7]%300==0)ngx_wd_report((unsigned long long)ngx_stat[7]);   /* Fable s3b */
    if(ngx_stat[7]%300==0)ngx_f1d_report((unsigned long long)ngx_stat[7]);   /* F1 E5d */
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_DS frame=%llu on=%d none=%llu tested=%llu written=%llu restarts=%llu\n",
        (unsigned long long)ngx_stat[7],SHO_NGX_DS_SCENE,(unsigned long long)ngx_ds_scenes[0],(unsigned long long)ngx_ds_scenes[1],(unsigned long long)ngx_ds_scenes[2],(unsigned long long)ngx_ds_restarts);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_VS1 frame=%llu on=%d variants=%u programs=%u variant_draws=%llu generic_draws=%llu\n",
        (unsigned long long)ngx_stat[7],ngx_vs1_on,ngx_nvvars,ngx_nvprogs,(unsigned long long)ngx_vv_draws,(unsigned long long)ngx_vv_generic);
    if(ngx_stat[7]%10==0){   /* P3: written by the recording thread; a diagnostic read */
        extern uint64_t ngu_vcache_stats[5],ngu_grave_freed,ngu_grave_full,ngu_vcache_kept;   /* N4: kept over a new generation */
        fprintf(stderr,"PERF NGU_VCACHE frame=%llu gpu_hits=%llu gpu_uploaded_kb=%llu gpu_entries=%u pool_kb=%u hits=%llu saved_kb=%llu cached=%llu mismatches=%llu evictions=%llu grave_freed=%llu grave_full=%llu kept=%llu\n",
            (unsigned long long)ngx_stat[7],(unsigned long long)ngx_vup_hits,(unsigned long long)ngx_vup_kb,ngx_nvup,(unsigned)(ngx_bpool_used>>10),(unsigned long long)ngu_vcache_stats[0],(unsigned long long)ngu_vcache_stats[1],(unsigned long long)ngu_vcache_stats[2],
            (unsigned long long)ngu_vcache_stats[3],(unsigned long long)ngu_vcache_stats[4],(unsigned long long)ngu_grave_freed,(unsigned long long)ngu_grave_full,(unsigned long long)ngu_vcache_kept);
        extern uint64_t ngu_image_stats[10], ngu_rw_uv_transforms;   /* P39, P40, P44, P47 */
        fprintf(stderr,"PERF NGU_IMAGE frame=%llu hits=%llu cold=%llu kept=%llu changed=%llu unchecked=%llu evictions=%llu palette_only=%llu same_pixels=%llu decoded_kpx=%llu stale=%llu rw_uv_transforms=%llu\n",
            (unsigned long long)ngx_stat[7],(unsigned long long)ngu_image_stats[0],(unsigned long long)ngu_image_stats[1],(unsigned long long)ngu_image_stats[2],
            (unsigned long long)ngu_image_stats[3],(unsigned long long)ngu_image_stats[4],(unsigned long long)ngu_image_stats[5],
            (unsigned long long)ngu_image_stats[6],(unsigned long long)ngu_image_stats[7],(unsigned long long)(ngu_image_stats[8]>>10),(unsigned long long)ngu_image_stats[9],(unsigned long long)ngu_rw_uv_transforms);
    }
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_REGION frame=%llu gate=%u limited=%llu fog_full=%llu tiles_before=%llu tiles_after=%llu input=complete_frame_scissor_union formats=S8D24 hardware_gate=1\n",
        (unsigned long long)ngx_stat[7],ngx_region_gate,(unsigned long long)ngx_region_limited,(unsigned long long)ngx_region_full,
        (unsigned long long)ngx_region_tiles_before,(unsigned long long)ngx_region_tiles_after);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_VFOG frame=%llu fog=7 program=%d marks=%llu passes=%llu failed=%llu small_fields=%llu mask_records_replaced=%llu main_camera=%d readback_px=%u mean=%.3f over_half=%.3f over_0.9=%.3f zone=%.2f brightness=%.1f particles=%u height=%.2f floor_ge=%.2f\n",
        (unsigned long long)ngx_stat[7],ngx_vfog_fp!=NULL,(unsigned long long)NF.marks,(unsigned long long)NF.passes,(unsigned long long)NF.failed,(unsigned long long)NF.small_fields,
        (unsigned long long)NF.skipped,NF.main_ok,NF.rep_n,NF.rep_mean,NF.rep_half,NF.rep_most,NF.zone,NF.brightness,NF.particles,NF.height,NF.floor_ge);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_SMOKE frame=%llu on=%d records=%llu vertices=%llu composites=%llu fallbacks=%llu frames=%llu\n",   /* fab44 */
        (unsigned long long)ngx_stat[7],ngx_smoke_fp!=NULL,(unsigned long long)NS.records,(unsigned long long)NS.verts,(unsigned long long)NS.composites,(unsigned long long)NS.fallbacks,(unsigned long long)NS.frames);
    {   /* bugsm: plans (one main-scene break each) and the runs they drew; old_runs broke the main scene each; stop = why a plan ended */
        static uint64_t last_frames = ~0ull;
        if (ngx_stat[7] % 10 == 0 && NS.frames != last_frames) {
            last_frames = NS.frames;
            fprintf(stderr, "PERF NGX_SMOKE_PLAN frame=%llu surfaces=%u plans=%llu planned_runs=%llu old_runs=%llu orphans=%llu stop=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu\n",
                (unsigned long long)ngx_stat[7], ngx_smoke_ntiles, (unsigned long long)ngx_smoke_plans, (unsigned long long)ngx_smoke_pwin,
                (unsigned long long)(NS.frames - ngx_smoke_pwin), (unsigned long long)ngx_smoke_orphans,
                (unsigned long long)ngx_smoke_stop[0], (unsigned long long)ngx_smoke_stop[1], (unsigned long long)ngx_smoke_stop[2], (unsigned long long)ngx_smoke_stop[3],
                (unsigned long long)ngx_smoke_stop[4], (unsigned long long)ngx_smoke_stop[5], (unsigned long long)ngx_smoke_stop[6], (unsigned long long)ngx_smoke_stop[7]);
        }
    }
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_VFOGSPR frame=%llu on=%d fields=%llu sprites=%llu stale=%llu late=%llu notex=%llu empty=%llu\n",   /* fab42 */
        (unsigned long long)ngx_stat[7],ngx_vspr_fp!=NULL,(unsigned long long)NF.spr_fields,(unsigned long long)NF.spr_sprites,(unsigned long long)NF.spr_stale,
        (unsigned long long)NF.spr_late,(unsigned long long)NF.spr_notex,(unsigned long long)NF.spr_empty);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_FOG_ALPHA frame=%llu gate=%u opaque_draws=%llu vertices=%llu retained=%llu actual_GPU_input=1 depth_format=S8D24 geometry_skipped=0 waits_added=0\n",
        (unsigned long long)ngx_stat[7],ngx_fog_alpha_gate_ready,(unsigned long long)ngx_fog_alpha_proven,
        (unsigned long long)ngx_fog_alpha_vertices,(unsigned long long)ngx_fog_alpha_retained);
    if(ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_PARTICLE_ALPHA frame=%llu removed=%llu retained=%llu proof=bound_image_and_final_vertices geometry_skipped=0 waits_added=0\n",
        (unsigned long long)ngx_stat[7],(unsigned long long)ngx_particle_alpha_removed,
        (unsigned long long)ngx_particle_alpha_retained);
    if(SHO_NGX_DEBUG_FAST&&ngx_stat[7]%10==0)fprintf(stderr,"PERF NGX_FAST frame=%llu native_scale=%u output_scale=2 fog_enabled=%u fog=%llu composite=%llu particles=%llu shadows=%llu self_copy=%llu exposure_valid=%u\n",
        (unsigned long long)ngx_stat[7],(unsigned)scale,SHO_NGX_RESTORE_FOG,(unsigned long long)ngx_debug_skipped[NGU_DEBUG_FOG],
        (unsigned long long)ngx_debug_skipped[NGU_DEBUG_COMPOSITE],(unsigned long long)ngx_debug_skipped[NGU_DEBUG_PARTICLE],
        (unsigned long long)ngx_debug_skipped[NGU_DEBUG_SHADOW],(unsigned long long)ngx_debug_skipped[NGU_DEBUG_SELF_COPY],
        (atomic_load_explicit(&ngx_debug_exposure_pair,memory_order_acquire)>>16)&1u);
}

static int ngx_debug_exposure(unsigned *a,unsigned *b){
    if(!(SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)||origins_movie_active())return 0;
    uint32_t v=atomic_load_explicit(&ngx_debug_exposure_pair,memory_order_acquire);
    if(!(v&0x10000u))return 0;*a=v&255u;*b=v>>8&255u;return 1;
}
/* CPU0 may omit only effects already absent from the warmed debug output.
 * Publish readiness across the existing producer/consumer boundary. */
int sho_ngx_debug_omit_particles(void){
    return SHO_NGX_DEBUG_FAST&&!SHO_NGX_RESTORE_FOG&&!origins_movie_active()&&
        atomic_load_explicit(&ngx_debug_world_ready,memory_order_acquire)&&
        (atomic_load_explicit(&ngx_debug_exposure_pair,memory_order_acquire)&0x10000u)!=0;
}
/* Called by the existing GXM owner. New layouts warm through legacy once;
   movies, incomplete/unknown frames and absent native output keep fallback. */
static int ngx_debug_native_only_ready(void){
    unsigned a,b;
    if(!(SHO_NGX_DEBUG_FAST||SHO_NGX_CPU_BYPASS)||!ngx_show||!ngx_shown_valid||!ngx_debug_world_ready||NX.ready<=0||!ngx_debug_exposure(&a,&b))return 0;
    uint32_t n;const ngu_record *rec=ngu_ready_records(&n);if(!rec||!n)return 2;
    sho_ngu_debug_filter filter={0};unsigned full_shadow=0,full_light=0;
    for(unsigned i=0;i<n;i++){
        if(SHO_NGX_DEBUG_FAST&&sho_ngu_debug_skip(&filter,rec+i))continue;
        if(!SHO_NGX_DEBUG_FAST&&rec[i].kind==NGU_REC_LIGHT){
            sho_flash293_light light;
            if(!sho_flash293_slot(rec[i].vaddr,rec[i].vtype,&light))return 0;
            switch(light.kind){
            case SHO_FLASH293_SHADOW_BEGIN:if(full_shadow)return 0;full_shadow=1;break;
            case SHO_FLASH293_SHADOW_END:if(!full_shadow)return 0;full_shadow=0;break;
            case SHO_FLASH293_BEGIN:if(full_light)return 0;full_light=1;break;
            case SHO_FLASH293_END:if(!full_light)return 0;full_light=0;break;
            default:return 0;
            }
            continue;
        }
        if(rec[i].kind==NGU_REC_PROBE)continue;   /* g2: draws no pixel, reads no target */
        if(rec[i].kind!=NGU_REC_DRAW&&rec[i].kind!=NGU_REC_CLEAR)return 0;
        const ngu_raster *r=rec[i].blk[NGU_BLK_RASTER];
        if(!r||!rec[i].blk[NGU_BLK_VIEW]||!rec[i].blk[NGU_BLK_XFORM]||
           !rec[i].blk[NGU_BLK_LIGHT]||!rec[i].blk[NGU_BLK_TEX])return 0;
        ngx_target *known=ngx_find_layout(r->fbp,r->fbw?r->fbw:512u,r->psm==3?4u:2u);
        if(!known||!known->rt)return 0;
    }
    return !filter.shadow&&!full_shadow&&!full_light;
}

/* Called before the legacy display import/copy. complete() retains the
 * existing shared-context/stream fence. ngx_show_last retains c350's CPU
 * fallback for unmapped present127 overlays (the c347 GPU hang). */
static int ngx_present_owned(uint32_t addr){
    if(!ngx_show)return 0;
    ngx_async_queued=ngx_async_hold=0;
    if(ngx_async_on()){end_scene();f273_flush();}   /* P7: no full GPU barrier: ngx keeps its own fences */
    else{complete();ngx_async_forget();ngx_last_async=0;}
    ngx_present(addr);
    return ngx_show&&ngx_shown_valid;
}
#if SHO_NGX_DEBUG_FAST
#undef scale
#endif
#undef patcher   /* P15 */
#if SHO_CPUREC_TIMERS
#undef SHO_GPU168
#pragma pop_macro("SHO_GPU168")
#endif
/* gpu3: the recorder macros (ngx_gpu3_wrap.inc) off, the earlier definitions back */
#undef sceGxmSetVertexProgram
#pragma pop_macro("sceGxmSetVertexProgram")
#undef sceGxmSetFragmentProgram
#pragma pop_macro("sceGxmSetFragmentProgram")
#undef sceGxmReserveVertexDefaultUniformBuffer
#pragma pop_macro("sceGxmReserveVertexDefaultUniformBuffer")
#undef sceGxmReserveFragmentDefaultUniformBuffer
#pragma pop_macro("sceGxmReserveFragmentDefaultUniformBuffer")
#undef sceGxmSetVertexStream
#pragma pop_macro("sceGxmSetVertexStream")
#undef sceGxmSetFragmentTexture
#pragma pop_macro("sceGxmSetFragmentTexture")
#undef sceGxmSetFrontDepthFunc
#pragma pop_macro("sceGxmSetFrontDepthFunc")
#undef sceGxmSetFrontDepthWriteEnable
#pragma pop_macro("sceGxmSetFrontDepthWriteEnable")
#undef sceGxmSetFrontStencilFunc
#pragma pop_macro("sceGxmSetFrontStencilFunc")
#undef sceGxmSetFrontStencilRef
#pragma pop_macro("sceGxmSetFrontStencilRef")
#undef sceGxmSetTwoSidedEnable
#pragma pop_macro("sceGxmSetTwoSidedEnable")
#undef sceGxmSetViewport
#pragma pop_macro("sceGxmSetViewport")
#undef sceGxmSetRegionClip
#pragma pop_macro("sceGxmSetRegionClip")
#undef sceGxmSetCullMode
#pragma pop_macro("sceGxmSetCullMode")
#undef sceGxmSetFrontFragmentProgramEnable
#pragma pop_macro("sceGxmSetFrontFragmentProgramEnable")
#undef sceGxmSetBackFragmentProgramEnable
#pragma pop_macro("sceGxmSetBackFragmentProgramEnable")
#undef sceGxmDraw
#pragma pop_macro("sceGxmDraw")
#undef sceGxmBeginScene
#pragma pop_macro("sceGxmBeginScene")
#undef sceGxmEndScene
#pragma pop_macro("sceGxmEndScene")
