/* fog3: the mask pass itself (see ngx_vfog.inc).
 *
 * fog2 sampled its clouds at fixed distances from the camera: a sphere that
 * moved with the player, so the clouds swam. fog3 integrates the clouds over
 * 16 slices 1.5 units apart, planes across the camera's horizontal forward
 * axis snapped to the game world (GE + origin), the first and last faded by
 * the camera's fraction: walking moves the camera through the clouds instead
 * of the clouds with it. Frame 312: error to a dense 64-step integration
 * 0.037; change beyond true parallax on a 1-unit step 0.020 (claude-wt
 * research/fog/fog3c_312.py).
 *
 * fog4, after fog3 on the device: the noise was 2D, sheared by
 * height, so every cloud was a leaning column, light shafts on screen
 * (correlation 1.0 along the shear, 3 units apart). Now 3D: layers 1.5 units
 * apart in height, each a differently offset read, blended smoothly (-0.02).
 * And clouds faded in from 3 to 9 units: next to the camera fog3 hid Travis
 * and the truck at some places in the field (surfaces under 6 units: mean
 * 0.39, p95 0.92 over 24 places; fog4 0.07, p95 0.24; the game 0.13).
 * research/fog/fog4_312.py.
 *
 * fog6, the same look for less GPU (fog5 15.4 ms a frame, GPU205): 11 slices
 * of 2.5 instead of 17 of 1.5 (frame 312: mean difference 0.024, distance
 * curve within 0.03; research/fog/fog6_steps.py), both height layers from one
 * read (green holds the noise one layer offset on), the loop ends at the
 * surface, and the stretch opens 04170000 without depth over its rectangle.
 *
 * fog7, after the fog raced backwards while running sideways
 * (P42 log: the camera orbits Travis ~3 degrees a frame and moves 0.03
 * units, so world camera . forward, the slices' phase, moved 2.5-2.8 units
 * a frame: a whole slice). The slices no longer follow the view: each ray
 * crosses planes across the world X or Z axis, whichever it runs along,
 * blended over +-0.15 near the diagonals. Frame 312 (n1-wt
 * research/fog/fog7_axis.py): change under a 1-degree yaw beyond the true change
 * 0.009 at any world position (fog6 0.015-0.022 at 50-300 units); amount
 * mean 0.303 vs 0.312, per pixel 0.026 (fog6's own step change 0.024).
 *
 * Like the game's own mask it runs at mask resolution (256x160) into a
 * private surface; a second pass stretches it bilinearly over the 512x320
 * rectangle of 04170000 that the game's composite reads. */
static const char ngx_vfog_vsrc[] =
"void main(float2 aPos, float2 aUv, out float4 oPos : POSITION, out float4 oUv : TEXCOORD0)\n"
"{ oPos = float4(aPos, 0.5, 1.0); oUv = float4(aUv, 0.0, 0.0); }\n";
static const char ngx_vfog_src[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D zt : TEXUNIT0, uniform sampler2D vnoise : TEXUNIT1,\n"
"  uniform float4 uQ[4],   /* ndc -> GE world, rows (row vector convention) */\n"
"  uniform float4 uScr,    /* mask uv -> ndc xy: scale x, y, offset x, y */\n"
"  uniform float4 uZ,      /* depth -> ndc z: scale, offset; mask uv -> depth texture uv: x, y */\n"
"  uniform float4 uCam,    /* camera (GE world), its position along uFw in the game world */\n"
"  uniform float4 uFw,     /* GE -> world offset x, z; -; slice step */\n"
"  uniform float4 uF0,     /* k, d0, cloud density, cloud threshold */\n"
"  uniform float4 uF1,     /* layer floor (GE), height falloff, noise scale, - */\n"
"  uniform float4 uF2) : COLOR   /* GE -> noise space offset x, z (origin minus wind) */\n"
"{\n"
"  float2 s = uvf.xy;\n"
"  float z = tex2D(zt, s * uZ.zw).r;\n"
"  float3 n = float3(s.x * uScr.x + uScr.z, s.y * uScr.y + uScr.w, z * uZ.x + uZ.y);\n"
"  float4 h = n.x * uQ[0] + n.y * uQ[1] + n.z * uQ[2] + uQ[3];\n"
"  float3 v = h.xyz / h.w - uCam.xyz;\n"
"  float d = length(v);\n"
"  float3 dir = v / max(d, 0.0001);\n"
"  if (abs(h.w) < 0.000001 || !(d < 60.0)) d = 60.0;   /* cleared depth, beyond the far plane */\n"
"  float hm = max(uCam.y + dir.y * min(d, 12.0) * 0.5 - uF1.x, 0.0);\n"
"  float S = uFw.w;\n"
"  float hx = abs(dir.x), hz = abs(dir.z);\n"
"  float wx = smoothstep(-0.15, 0.15, (hx - hz) / max(sqrt(hx * hx + hz * hz), 0.000001));   /* fog7: X planes for rays along X, Z planes along Z */\n"
"  float ax = 0.0, az = 0.0;\n"
"  if (wx > 0.001) {   /* planes across the world X axis */\n"
"    float sg = dir.x < 0.0 ? -1.0 : 1.0, c0 = (uCam.x + uFw.x) * sg;\n"
"    float base = floor(c0 / S), fr = c0 / S - base;\n"
"    float cosf = max(hx, 0.2), stp = S / cosf, t0 = (base * S - c0) / cosf;\n"
"    for (int k = 1; k <= 11; k++) {\n"
"      float t = t0 + k * stp;\n"
"      if (t > d) break;   /* behind the surface: nothing more on this ray */\n"
"      float w = k == 1 ? 1.0 - fr : (k == 11 ? fr : 1.0);\n"
"      float seg = min(d - t, stp);\n"
"      float3 q = uCam.xyz + dir * t;\n"
"      float2 p = float2(q.x + uF2.x, q.z + uF2.y) * uF1.z;\n"
"      float yl = (q.y - uF1.x) / 1.5, yi = floor(yl), yf = yl - yi;\n"
"      float2 nl = tex2D(vnoise, p + yi * float2(81.0 / 256.0, 149.0 / 256.0)).rg;   /* layer yi in r, yi+1 in g */\n"
"      float nz = lerp(nl.x, nl.y, yf * yf * (3.0 - 2.0 * yf));\n"
"      ax += w * seg * smoothstep(3.0, 9.0, t) * saturate((nz - uF0.w) / (1.0 - uF0.w)) * exp(-max(q.y - uF1.x, 0.0) / uF1.y);\n"
"    }\n"
"  }\n"
"  if (wx < 0.999) {   /* planes across the world Z axis */\n"
"    float sg = dir.z < 0.0 ? -1.0 : 1.0, c0 = (uCam.z + uFw.y) * sg;\n"
"    float base = floor(c0 / S), fr = c0 / S - base;\n"
"    float cosf = max(hz, 0.2), stp = S / cosf, t0 = (base * S - c0) / cosf;\n"
"    for (int k = 1; k <= 11; k++) {\n"
"      float t = t0 + k * stp;\n"
"      if (t > d) break;\n"
"      float w = k == 1 ? 1.0 - fr : (k == 11 ? fr : 1.0);\n"
"      float seg = min(d - t, stp);\n"
"      float3 q = uCam.xyz + dir * t;\n"
"      float2 p = float2(q.x + uF2.x, q.z + uF2.y) * uF1.z;\n"
"      float yl = (q.y - uF1.x) / 1.5, yi = floor(yl), yf = yl - yi;\n"
"      float2 nl = tex2D(vnoise, p + yi * float2(81.0 / 256.0, 149.0 / 256.0)).rg;\n"
"      float nz = lerp(nl.x, nl.y, yf * yf * (3.0 - 2.0 * yf));\n"
"      az += w * seg * smoothstep(3.0, 9.0, t) * saturate((nz - uF0.w) / (1.0 - uF0.w)) * exp(-max(q.y - uF1.x, 0.0) / uF1.y);\n"
"    }\n"
"  }\n"
"  float acc = wx * ax + (1.0 - wx) * az;\n"
"  float tau = uF0.x * max(d - uF0.y, 0.0) * (0.5 + 0.5 * exp(-hm / uF1.y)) + uF0.z * acc;\n"
"  float amt = 1.0 - exp(-tau);\n"
"  return float4(amt, amt, amt, 1.0);\n"
"}\n";
/* P79: the same integration with the per-step work cut: the noise position
 * and height advance linearly with t, the divisions are hoisted (offline:
 * 20000 rays, largest difference 4e-6 of 32, float rounding). */
static const char ngx_vfog_src79[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D zt : TEXUNIT0, uniform sampler2D vnoise : TEXUNIT1,\n"
"  uniform float4 uQ[4], uniform float4 uScr, uniform float4 uZ, uniform float4 uCam,\n"
"  uniform float4 uFw, uniform float4 uF0, uniform float4 uF1, uniform float4 uF2) : COLOR\n"
"{\n"
"  float2 s = uvf.xy;\n"
"  float z = tex2D(zt, s * uZ.zw).r;\n"
"  float3 n = float3(s.x * uScr.x + uScr.z, s.y * uScr.y + uScr.w, z * uZ.x + uZ.y);\n"
"  float4 h = n.x * uQ[0] + n.y * uQ[1] + n.z * uQ[2] + uQ[3];\n"
"  float3 v = h.xyz / h.w - uCam.xyz;\n"
"  float d = length(v);\n"
"  float3 dir = v / max(d, 0.0001);\n"
"  if (abs(h.w) < 0.000001 || !(d < 60.0)) d = 60.0;\n"
"  float hm = max(uCam.y + dir.y * min(d, 12.0) * 0.5 - uF1.x, 0.0);\n"
"  float S = uFw.w;\n"
"  float hx = abs(dir.x), hz = abs(dir.z);\n"
"  float wx = smoothstep(-0.15, 0.15, (hx - hz) / max(sqrt(hx * hx + hz * hz), 0.000001));\n"
"  float2 pB = float2(uCam.x + uF2.x, uCam.z + uF2.y) * uF1.z, pD = dir.xz * uF1.z;\n"
"  float yB = uCam.y - uF1.x, iF = 1.0 / uF1.y, tA = 1.0 / (1.0 - uF0.w), tB = -uF0.w * tA;\n"
"  const float2 lo = float2(81.0 / 256.0, 149.0 / 256.0);\n"
"  float ax = 0.0, az = 0.0;\n"
"  if (wx > 0.001) {\n"
"    float sg = dir.x < 0.0 ? -1.0 : 1.0, c0 = (uCam.x + uFw.x) * sg;\n"
"    float base = floor(c0 / S), fr = c0 / S - base;\n"
"    float cosf = max(hx, 0.2), stp = S / cosf, t0 = (base * S - c0) / cosf;\n"
"    for (int k = 1; k <= 11; k++) {\n"
"      float t = t0 + k * stp;\n"
"      if (t > d) break;\n"
"      float w = k == 1 ? 1.0 - fr : (k == 11 ? fr : 1.0);\n"
"      float hy = yB + dir.y * t;\n"
"      float yl = hy * (1.0 / 1.5), yi = floor(yl), yf = yl - yi;\n"
"      float2 nl = tex2D(vnoise, pB + pD * t + yi * lo).rg;\n"
"      float nz = lerp(nl.x, nl.y, yf * yf * (3.0 - 2.0 * yf));\n"
"      ax += w * min(d - t, stp) * smoothstep(3.0, 9.0, t) * saturate(nz * tA + tB) * exp(-max(hy, 0.0) * iF);\n"
"    }\n"
"  }\n"
"  if (wx < 0.999) {\n"
"    float sg = dir.z < 0.0 ? -1.0 : 1.0, c0 = (uCam.z + uFw.y) * sg;\n"
"    float base = floor(c0 / S), fr = c0 / S - base;\n"
"    float cosf = max(hz, 0.2), stp = S / cosf, t0 = (base * S - c0) / cosf;\n"
"    for (int k = 1; k <= 11; k++) {\n"
"      float t = t0 + k * stp;\n"
"      if (t > d) break;\n"
"      float w = k == 1 ? 1.0 - fr : (k == 11 ? fr : 1.0);\n"
"      float hy = yB + dir.y * t;\n"
"      float yl = hy * (1.0 / 1.5), yi = floor(yl), yf = yl - yi;\n"
"      float2 nl = tex2D(vnoise, pB + pD * t + yi * lo).rg;\n"
"      float nz = lerp(nl.x, nl.y, yf * yf * (3.0 - 2.0 * yf));\n"
"      az += w * min(d - t, stp) * smoothstep(3.0, 9.0, t) * saturate(nz * tA + tB) * exp(-max(hy, 0.0) * iF);\n"
"    }\n"
"  }\n"
"  float acc = wx * ax + (1.0 - wx) * az;\n"
"  float tau = uF0.x * max(d - uF0.y, 0.0) * (0.5 + 0.5 * exp(-hm * iF)) + uF0.z * acc;\n"
"  float amt = 1.0 - exp(-tau);\n"
"  return float4(amt, amt, amt, 1.0);\n"
"}\n";
static const char ngx_vfog_up_src[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D src : TEXUNIT0) : COLOR { return tex2D(src, uvf.xy); }\n";
/* fab42: the mask from the game's own cloud sprites (flash293.c snapshots
 * 0886432C's sprites; claude-wt research/fog: the game's mask is cleared to 0
 * and is nothing but these sprites, ONE/ONE, depth-tested against a redraw of
 * the world). Here each sprite is a quad in the 256x160 surface, tested against
 * the main scene's depth instead of the redraw. Frame 312: 1818 sprites, 0.98
 * million pixels at 256x160 (24 screens). Gate SHO_NGX_FOG_SPRITES (0: fog7). */
#ifndef SHO_NGX_FOG_SPRITES
#define SHO_NGX_FOG_SPRITES 1
#endif
/* Chain step E: the sprites' vertices built on the cloud worker, see ngx_vj_job.
 * Same value in cloud_native.c and flash293.c; a mismatch is a link error. */
#ifndef SHO_FIX_CHAINE
#define SHO_FIX_CHAINE 1
#endif
#if SHO_FIX_CHAINE
static void ngx_vj_init(void);
#endif
static const char ngx_vspr_vsrc[] =
"void main(float2 aPos, float4 aUv, float2 aZuv, out float4 oPos : POSITION, out float4 oUv : TEXCOORD0, out float4 oZ : TEXCOORD1)\n"
"{ oPos = float4(aPos, 0.5, 1.0); oUv = aUv; oZ = float4(aZuv, 0.0, 0.0); }\n";
/* uv.xy texture, uv.z grey, uv.w the sprite's depth; uF.x +1 the sprite must
 * be at or in front of the scene (GEQUAL, larger is nearer), -1 the other way, 0 no test */
static const char ngx_vspr_src[] =
"float4 main(float4 uv : TEXCOORD0, float4 zuv : TEXCOORD1, uniform sampler2D tx : TEXUNIT0, uniform sampler2D zt : TEXUNIT1, uniform float4 uF) : COLOR\n"
"{\n"
"  float z = tex2D(zt, zuv.xy).r;\n"
"  if (uF.x * (uv.w - z) < 0.0) discard;\n"
"  float4 c = tex2D(tx, uv.xy);\n"
"  return float4(c.rgb * uv.z, c.a);\n"
"}\n";
static const char ngx_vspr_clear_src[] =
"float4 main(float4 uvf : TEXCOORD0) : COLOR { return float4(0.0, 0.0, 0.0, 1.0); }\n";
static SceGxmVertexProgram *ngx_vspr_vp;
static SceGxmFragmentProgram *ngx_vspr_fp, *ngx_vspr_clear_fp;
static const SceGxmProgramParameter *ngx_vspr_uf;
static uint16_t *ngx_vspr_ix;   /* 0 1 2, 2 1 3 per quad */
#define NGX_VFOG_W 256u
#define NGX_VFOG_H 160u
static SceGxmTexture ngx_vfog_noise;
static SceGxmVertexProgram *ngx_vfog_vp;
static SceGxmFragmentProgram *ngx_vfog_fp, *ngx_vfog_up_fp, *ngx_vfog_fp79;
static const SceGxmProgramParameter *ngx_vfog_u[8], *ngx_vfog_u79[8];   /* uQ uScr uZ uCam uFw uF0 uF1 uF2 */
typedef struct { SceGxmRenderTarget *rt; SceGxmColorSurface cs; SceGxmTexture tex; void *px; unsigned w, h; } ngx_vfog_surface;
static ngx_vfog_surface ngx_vfog_low, ngx_vfog_half;   /* 256x160; P79 128x80 */
/* fab48b (Fable, 2026-11-03): the mask's sprites cost 7.4 ms (fab48 bench).
 * ~1 million fragments a frame, each with a discard, which on PowerVR breaks
 * the deferred hidden-surface path. The blend is ONE/ONE, so a fragment
 * that adds 0 changes nothing: the candidate multiplies by the test result
 * instead of discarding. It is drawn ONLY into ngx_vfog_cmp on bench frames,
 * timed against the shown way, and the two masks compared pixel by pixel
 * (VFOG NDCMP). The screen keeps the old program until diff_px is 0. */
static ngx_vfog_surface ngx_vfog_cmp;
static SceGxmFragmentProgram *ngx_vspr_nd_fp;
static const SceGxmProgramParameter *ngx_vspr_nd_uf;
static int ngx_vspr_cmp_scenes;
static uint64_t ngx_vspr_us[2];   /* bench: shown, candidate */
/* fab48c: no-discard is shown (fab48b: 0 differing pixels in 11 bench frames,
 * 7.7 -> 6.4 ms). Bench frames alternate the check: odd ones redraw the old
 * discard program (the shown mask must still match it), even ones try the
 * small point-sampled depth (fab48 showed it wrong: 33k pixels) off screen
 * only, and log what that F32 surface holds. */
static int ngx_vspr_variant;   /* this bench frame's check: 0 old program; fog2: 1 HALF1, 4 HALF4 (the half mask) */
static unsigned ngx_vspr_bench_n;
/* fog2 HALF (Claude, 2026-11-03): the sprites at 128x80, four mask pixels per texel.
 *
 * fab48c dropped the discard (6.4 ms at the truck, NDCMP shown_us 6455) but
 * the pass still shades ~1 million fragments a frame; fab48c's own check
 * showed that reading a small copy of the depth instead of the main one
 * saves almost nothing (2555 -> 2485 us), so the cost is the fragment count.
 * fab48's small depth went wrong (fab51 VFOG ZCOPY: 37695 of 40960 pixels
 * differed; the copied values' low 13-15 mantissa bits were zero, as if the
 * copy went through half precision); nothing here copies depth.
 *
 * Each 128x80 fragment stands for the 2x2 mask pixels under it: it reads the
 * main depth at each of the four pixels' own sample points (the full mask's
 * points exactly), tests each against the sprite, tests each pixel centre
 * against the sprite's rectangle (the quad is drawn one mask pixel larger so
 * every pixel a sprite covers is reached), and adds the sprite's grey (green
 * of its texture at the clamped centre, times the vertex grey) into R, G, B,
 * A: one channel per mask pixel, ONE/ONE as the full mask. A full-screen
 * unpack writes the 256x160 mask (each pixel its channel, as grey; the
 * composite reads RGB only, TCC RGB) and the stretch reads it as before.
 * Two variants. HALF4 reads the texture at each of the four pixels' own
 * uv (u, v are linear in the pixel position on a sprite): the same sum as
 * the full mask, term by term; in the offline model (claude scratch
 * halfsim4.py: 1800 sprites, a truck and a pole in the depth) 0 of 40960
 * pixels differ. On the GPU interpolation may round differently: measured.
 * HALF1 reads it once at the 2x2 centre (cheaper; model: mean 1.6-1.8 of
 * 255, largest 11, silhouettes exact). Only grey survives (the composite
 * reads RGB, TCC RGB; logged: nongrey_full_px). A quarter of the fragments.
 *
 * Bench frames draw them off screen (HALF4 twice, HALF1 once in three) and
 * log VFOG HALFCMP (variant, pixels differing in RGB, over 4 / 16 of 255,
 * largest, mean difference, both masks' mean, GPU us of each, an empty
 * scene's us). HALF4 is shown after 4 checks with 0 differing pixels and no
 * failure (proofs.txt half4=); ux0:data/sho_native/fog_half.txt "0" never,
 * "1" HALF1 always, "4" HALF4 always, absent = HALF4 after proof. While a
 * half mask is shown, the full one is the off-screen check. */
static ngx_vfog_surface ngx_vspr_q;   /* 128x80 packed */
static SceGxmVertexProgram *ngx_vspr_qvp;
static SceGxmFragmentProgram *ngx_vspr_qfp, *ngx_vspr_q4fp, *ngx_vspr_unpack_fp;
static const SceGxmProgramParameter *ngx_vspr_q_uf, *ngx_vspr_q_uk, *ngx_vspr_q4_uf, *ngx_vspr_q4_uk;
static int ngx_vspr_q_scenes, ngx_vfog_half_cfg = -2;
static unsigned ngx_vfog_h4_pass, ngx_vfog_h4_fail; static int ngx_vfog_h4_proven;   /* HALF4's proof (ngx_proofs.inc: half4) */
static unsigned ngx_vfog_half_checks, ngx_vfog_check_slots;
static uint64_t ngx_vspr_unpack_us; static unsigned ngx_vspr_frame_q;   /* sprites drawn this frame */
static int ngx_file_digit(const char *path, int dflt);   /* ngx_bench.inc */
static void ngx_vfog_half_config(void){
    if (ngx_vfog_half_cfg != -2) return;
    ngx_vfog_half_cfg = 0;   /* tour1b: no background proofs (spikes); proven on device fab50-fab57b */
    FILE *f = fopen("ux0:data/sho_native/fog_half.txt", "r");
    if (f) { const int ch = fgetc(f); fclose(f); ngx_vfog_half_cfg = ch == '0' ? 0 : ch == '1' ? 1 : ch == '4' ? 4 : -1; }
    fprintf(stderr, "VFOG HALF CONFIG cfg=%d (fog_half.txt 0 never, 1 HALF1, 4 HALF4, absent = HALF4 after 4 exact checks)\n", ngx_vfog_half_cfg);
}
/* the half mask shown this frame: 0 the full one, 1 HALF1, 4 HALF4 */
static int ngx_vfog_half_shown(void){
    ngx_vfog_half_config();
    if (!ngx_vspr_qfp) return 0;
    if (ngx_vfog_half_cfg == 1) return 1;
    if (ngx_vfog_half_cfg == 4 || (ngx_vfog_half_cfg == -1 && ngx_vfog_h4_proven && !ngx_vfog_h4_fail)) return ngx_vspr_q4fp ? 4 : 0;
    return 0;
}
static int ngx_vfog_h4_open(void){ ngx_vfog_half_config(); return ngx_vspr_q4fp && ngx_vfog_half_cfg == -1 && !ngx_vfog_h4_proven && !ngx_vfog_h4_fail; }
/* ngx_bench.inc: a bench slot for the fog checks (FOGC1 without a verdict, the first 40 half-mask
 * comparisons); at most 80 such slots a launch, so places without fog do not stall every 150 frames */
static int ngx_diag_on(void);   /* ngx_bench.inc */
static int ngx_vfog_check_open(void){
    if (ngx_vfog_check_slots >= 80u) return 0;
    ngx_vfog_half_config(); ngx_fogc1_config();
    if (!ngx_diag_on() && ngx_vfog_half_cfg == 0 && ngx_fogc1_cfg == 0) return 0;   /* tour1b: no fog check slots unless asked */
    const int want = ngx_fogc1_open() || ngx_vfog_h4_open() || (ngx_vspr_qfp && ngx_vfog_half_checks < 40u);
    ngx_vfog_check_slots += (unsigned)want;
    return want;
}
static const char ngx_vspr_q_vsrc[] =
"void main(float2 aP, float4 aRect, float4 aUvp, float2 aGz, out float4 oPos : POSITION, out float4 oP : TEXCOORD0, out float4 oR : TEXCOORD1, out float4 oU : TEXCOORD2)\n"
"{ oPos = float4(aP.x * (2.0 / 256.0) - 1.0, 1.0 - aP.y * (2.0 / 160.0), 0.5, 1.0); oP = float4(aP, aGz); oR = aRect; oU = aUvp; }\n";
/* pg: mask-pixel position (this texel's centre = the corner of its four pixels), grey, sprite depth;
 * rc: the sprite's rectangle in mask pixels; up: u, v at x = 0, y = 0 and per mask pixel;
 * uF.x as ngx_vspr_src; uK: mask pixel -> main depth uv */
static const char ngx_vspr_q_src[] =
"float4 main(float4 pg : TEXCOORD0, float4 rc : TEXCOORD1, float4 up : TEXCOORD2, uniform sampler2D tx : TEXUNIT0, uniform sampler2D zt : TEXUNIT1,\n"
"  uniform float4 uF, uniform float4 uK) : COLOR\n"
"{\n"
"  float2 cc = clamp(pg.xy, rc.xy, rc.zw);\n"
"  float c = tex2D(tx, up.xy + cc * up.zw).g * pg.z;\n"
"  float4 sx = pg.xxxx + float4(-0.5, 0.5, -0.5, 0.5), sy = pg.yyyy + float4(-0.5, -0.5, 0.5, 0.5);\n"
"  float4 z = float4(tex2D(zt, float2(sx.x, sy.x) * uK.xy).r, tex2D(zt, float2(sx.y, sy.y) * uK.xy).r,\n"
"                    tex2D(zt, float2(sx.z, sy.z) * uK.xy).r, tex2D(zt, float2(sx.w, sy.w) * uK.xy).r);\n"
"  float4 cov = step(rc.xxxx, sx) * (1.0 - step(rc.zzzz, sx)) * step(rc.yyyy, sy) * (1.0 - step(rc.wwww, sy));\n"
"  return c * cov * step(0.0, uF.xxxx * (pg.wwww - z));\n"
"}\n";
/* HALF4: the texture at each pixel's own uv */
static const char ngx_vspr_q4_src[] =
"float4 main(float4 pg : TEXCOORD0, float4 rc : TEXCOORD1, float4 up : TEXCOORD2, uniform sampler2D tx : TEXUNIT0, uniform sampler2D zt : TEXUNIT1,\n"
"  uniform float4 uF, uniform float4 uK) : COLOR\n"
"{\n"
"  float4 sx = pg.xxxx + float4(-0.5, 0.5, -0.5, 0.5), sy = pg.yyyy + float4(-0.5, -0.5, 0.5, 0.5);\n"
"  float4 c = float4(tex2D(tx, up.xy + float2(sx.x, sy.x) * up.zw).g, tex2D(tx, up.xy + float2(sx.y, sy.y) * up.zw).g,\n"
"                    tex2D(tx, up.xy + float2(sx.z, sy.z) * up.zw).g, tex2D(tx, up.xy + float2(sx.w, sy.w) * up.zw).g) * pg.z;\n"
"  float4 z = float4(tex2D(zt, float2(sx.x, sy.x) * uK.xy).r, tex2D(zt, float2(sx.y, sy.y) * uK.xy).r,\n"
"                    tex2D(zt, float2(sx.z, sy.z) * uK.xy).r, tex2D(zt, float2(sx.w, sy.w) * uK.xy).r);\n"
"  float4 cov = step(rc.xxxx, sx) * (1.0 - step(rc.zzzz, sx)) * step(rc.yyyy, sy) * (1.0 - step(rc.wwww, sy));\n"
"  return c * cov * step(0.0, uF.xxxx * (pg.wwww - z));\n"
"}\n";
/* 256x160 from the packed 128x80 (point sampled): pixel (x, y) is channel (x & 1) + 2 (y & 1) */
static const char ngx_vspr_unpack_src[] =
"float4 main(float4 uvf : TEXCOORD0, uniform sampler2D q : TEXUNIT0) : COLOR\n"
"{\n"
"  float4 v = tex2D(q, uvf.xy);\n"
"  float2 o = frac(floor(uvf.xy * float2(256.0, 160.0)) * 0.5) * 2.0;\n"
"  float a = lerp(lerp(v.x, v.y, o.x), lerp(v.z, v.w, o.x), o.y);\n"
"  return float4(a, a, a, a);\n"
"}\n";
static const char ngx_vspr_nd_src[] =
"float4 main(float4 uv : TEXCOORD0, float4 zuv : TEXCOORD1, uniform sampler2D tx : TEXUNIT0, uniform sampler2D zt : TEXUNIT1, uniform float4 uF) : COLOR\n"
"{\n"
"  float z = tex2D(zt, zuv.xy).r;\n"
"  float k = step(0.0, uF.x * (uv.w - z));\n"
"  float4 c = tex2D(tx, uv.xy);\n"
"  return float4(c.rgb * uv.z, c.a) * k;\n"
"}\n";
/* P79 variant: 0 fog7 as it was, 1 the cheaper integration, 2 that at 128x80 */
#ifndef SHO_AB79
#define SHO_AB79 0
#endif
static int ngx_vfog_variant = 2;   /* P80: the 128x80 fog (P79: 40.7 -> 33.8 ms at the truck) */
static int ngx_vfog_surface_init(ngx_vfog_surface *o, unsigned w, unsigned h){
    o->px = alloc_gpu(w * h * 4, 1, 0, NULL);
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = w; rp.height = h; rp.scenesPerFrame = 1; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (!o->px || sceGxmCreateRenderTarget(&rp, &o->rt) < 0 ||
        sceGxmColorSurfaceInit(&o->cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, w, o->px) < 0 ||
        sceGxmTextureInitLinear(&o->tex, o->px, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, w, h, 0) < 0) return 0;
    sceGxmTextureSetMinFilter(&o->tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&o->tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    o->w = w; o->h = h;
    return 1;
}
static SceGxmFragmentProgram *ngx_vfog_fragment(const char *name, const char *src, SceGxmProgram *vprog, SceGxmProgram **out){
    SceGxmProgram *p = ngx_compile(name, src, 1); SceGxmShaderPatcherId id; SceGxmFragmentProgram *fp = NULL;
    if (!p || sceGxmShaderPatcherRegisterProgram(patcher, p, &id) < 0 ||
        sceGxmShaderPatcherCreateFragmentProgram(patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, vprog, &fp) < 0) return NULL;
    *out = p; return fp;
}
/* 256x256 tiling value noise, four octaves; the programs; the 256x160 surface. All at boot. */
static void ngx_vfog_init(void){
    uint32_t *px = alloc_gpu(256 * 256 * 4, 0, 0, NULL);
    if (!px) return;
    static uint8_t lattice[4][64 * 64];
    uint32_t seed = 0x2F6B1D35u;
    for (int o = 0; o < 4; o++) for (int i = 0; i < 64 * 64; i++) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; lattice[o][i] = (uint8_t)seed; }
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) {
        float v = 0.0f, amp = 0.5f, sum = 0.0f;
        for (int o = 0; o < 4; o++) {
            const int cells = 8 << o, step = 256 / cells;   /* tiles at 256 */
            const float fx = (float)(x % step) / (float)step, fy = (float)(y % step) / (float)step;
            const int cx = x / step, cy = y / step, nx = (cx + 1) % cells, ny = (cy + 1) % cells;
            const float sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
            const uint8_t *l = lattice[o];
            const float a = l[cy * 64 + cx], b = l[cy * 64 + nx], c = l[ny * 64 + cx], d = l[ny * 64 + nx];
            const float top = a + (b - a) * sx, bottom = c + (d - c) * sx;
            v += amp * (top + (bottom - top) * sy) / 255.0f; sum += amp; amp *= 0.5f;
        }
        px[y * 256 + x] = (uint32_t)(v / sum * 255.0f + 0.5f);
    }
    /* fog6: green holds the same noise 81,149 texels on, the shader's offset
     * between height layers: one read gives two layers (fog5 read twice). */
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) {
        const uint32_t g = px[y * 256 + x] & 0xFFu, g2 = px[((y + 149) & 255) * 256 + ((x + 81) & 255)] & 0xFFu;
        px[y * 256 + x] = 0xFF000000u | g2 << 8 | g | g << 16;
    }
    if (sceGxmTextureInitLinear(&ngx_vfog_noise, px, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 256, 256, 0) < 0) return;
    sceGxmTextureSetMinFilter(&ngx_vfog_noise, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&ngx_vfog_noise, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&ngx_vfog_noise, SCE_GXM_TEXTURE_ADDR_REPEAT);
    sceGxmTextureSetVAddrMode(&ngx_vfog_noise, SCE_GXM_TEXTURE_ADDR_REPEAT);
    const uint64_t at = sceKernelGetProcessTimeWide();
    /* the vertex program: clip-space position and uv, 16-byte vertices */
    SceGxmProgram *vprog = ngx_compile("ngx_vfog_v.cg", ngx_vfog_vsrc, 0); SceGxmShaderPatcherId vid;
    if (!vprog || sceGxmShaderPatcherRegisterProgram(patcher, vprog, &vid) < 0) { fprintf(stderr, "NGX VFOG vertex program failed\n"); return; }
    const SceGxmProgramParameter *ap = sceGxmProgramFindParameterByName(vprog, "aPos"), *au = sceGxmProgramFindParameterByName(vprog, "aUv");
    if (!ap || !au) { fprintf(stderr, "NGX VFOG vertex inputs missing\n"); return; }
    const SceGxmVertexAttribute at2[2] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(ap) },
                                           { 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(au) } };
    const SceGxmVertexStream st = { 16, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vid, at2, 2, &st, 1, &ngx_vfog_vp) < 0) { ngx_vfog_vp = NULL; fprintf(stderr, "NGX VFOG vertex patch failed\n"); return; }
    SceGxmProgram *fprog, *uprog;
    ngx_vfog_fp = ngx_vfog_fragment("ngx_vfog3.cg", ngx_vfog_src, vprog, &fprog);
    ngx_vfog_up_fp = ngx_vfog_fragment("ngx_vfog_up.cg", ngx_vfog_up_src, vprog, &uprog);
    if (!ngx_vfog_fp || !ngx_vfog_up_fp) { ngx_vfog_fp = NULL; fprintf(stderr, "NGX VFOG fragment programs failed\n"); return; }
    static const char *names[8] = { "uQ", "uScr", "uZ", "uCam", "uFw", "uF0", "uF1", "uF2" };
    for (int i = 0; i < 8; i++) ngx_vfog_u[i] = sceGxmProgramFindParameterByName(fprog, names[i]);
    {   /* P79 */
        SceGxmProgram *p79; ngx_vfog_fp79 = ngx_vfog_fragment("ngx_vfog79.cg", ngx_vfog_src79, vprog, &p79);
        if (ngx_vfog_fp79) for (int i = 0; i < 8; i++) if (!(ngx_vfog_u79[i] = sceGxmProgramFindParameterByName(p79, names[i]))) ngx_vfog_fp79 = NULL;
        if (!ngx_vfog_fp79 || !ngx_vfog_surface_init(&ngx_vfog_half, NGX_VFOG_W / 2u, NGX_VFOG_H / 2u)) { ngx_vfog_fp79 = NULL; fprintf(stderr, "NGX VFOG79 failed\n"); }
        else fprintf(stderr, "NGX VFOG79 ready half=%ux%u\n", NGX_VFOG_W / 2u, NGX_VFOG_H / 2u);
    }
    /* the mask-resolution surface */
    ngx_vfog_low.px = alloc_gpu(NGX_VFOG_W * NGX_VFOG_H * 4, 1, 0, NULL);
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = NGX_VFOG_W; rp.height = NGX_VFOG_H; rp.scenesPerFrame = 1; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (!ngx_vfog_low.px || sceGxmCreateRenderTarget(&rp, &ngx_vfog_low.rt) < 0 ||
        sceGxmColorSurfaceInit(&ngx_vfog_low.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, NGX_VFOG_W, NGX_VFOG_H, NGX_VFOG_W, ngx_vfog_low.px) < 0 ||
        sceGxmTextureInitLinear(&ngx_vfog_low.tex, ngx_vfog_low.px, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, NGX_VFOG_W, NGX_VFOG_H, 0) < 0) {
        ngx_vfog_fp = NULL; fprintf(stderr, "NGX VFOG surface failed\n"); return;
    }
    sceGxmTextureSetMinFilter(&ngx_vfog_low.tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&ngx_vfog_low.tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    ngx_vfog_low.w = NGX_VFOG_W; ngx_vfog_low.h = NGX_VFOG_H;
    if (SHO_NGX_FOG_SPRITES) {   /* fab42 */
        SceGxmProgram *sv = ngx_compile("ngx_vspr_v.cg", ngx_vspr_vsrc, 0), *sf = NULL, *sc = NULL; SceGxmShaderPatcherId svid, sfid, scid;
        const SceGxmProgramParameter *pp = sv ? sceGxmProgramFindParameterByName(sv, "aPos") : NULL, *pu = sv ? sceGxmProgramFindParameterByName(sv, "aUv") : NULL,
                                     *pz = sv ? sceGxmProgramFindParameterByName(sv, "aZuv") : NULL;
        ngx_vspr_ix = alloc_gpu(SHO_FOGSPR_MAX * 6u * 2u, 0, 0, NULL);
        if (sv && pp && pu && pz && ngx_vspr_ix && sceGxmShaderPatcherRegisterProgram(patcher, sv, &svid) >= 0) {
            const SceGxmVertexAttribute sa[3] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(pp) },
                                                  { 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(pu) },
                                                  { 0, 24, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(pz) } };
            const SceGxmVertexStream ss = { 32, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
            if (sceGxmShaderPatcherCreateVertexProgram(patcher, svid, sa, 3, &ss, 1, &ngx_vspr_vp) < 0) ngx_vspr_vp = NULL;
        }
        sf = ngx_compile("ngx_vspr.cg", ngx_vspr_src, 1); sc = ngx_compile("ngx_vspr_clear.cg", ngx_vspr_clear_src, 1);
        if (ngx_vspr_vp && sf && sc && sceGxmShaderPatcherRegisterProgram(patcher, sf, &sfid) >= 0 && sceGxmShaderPatcherRegisterProgram(patcher, sc, &scid) >= 0) {
            SceGxmBlendInfo b; memset(&b, 0, sizeof b);   /* the game's ONE/ONE (FIX FFFFFF both) */
            b.colorMask = SCE_GXM_COLOR_MASK_ALL; b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
            b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
            if (sceGxmShaderPatcherCreateFragmentProgram(patcher, sfid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, sv, &ngx_vspr_fp) < 0 ||
                sceGxmShaderPatcherCreateFragmentProgram(patcher, scid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, sv, &ngx_vspr_clear_fp) < 0 ||
                !(ngx_vspr_uf = sceGxmProgramFindParameterByName(sf, "uF"))) ngx_vspr_fp = NULL;
        }
        if (ngx_vspr_fp) for (unsigned q = 0; q < SHO_FOGSPR_MAX; q++) {
            uint16_t *o = ngx_vspr_ix + 6u * q; const uint16_t b0 = (uint16_t)(4u * q);
            o[0] = b0; o[1] = (uint16_t)(b0 + 1u); o[2] = (uint16_t)(b0 + 2u); o[3] = (uint16_t)(b0 + 2u); o[4] = (uint16_t)(b0 + 1u); o[5] = (uint16_t)(b0 + 3u);
        }
        if (ngx_vspr_fp) {   /* fab48b: the no-discard candidate and its check surface */
            SceGxmProgram *np = ngx_compile("ngx_vspr_nd.cg", ngx_vspr_nd_src, 1); SceGxmShaderPatcherId nid;
            SceGxmBlendInfo b; memset(&b, 0, sizeof b);
            b.colorMask = SCE_GXM_COLOR_MASK_ALL; b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
            b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
            if (!np || sceGxmShaderPatcherRegisterProgram(patcher, np, &nid) < 0 ||
                sceGxmShaderPatcherCreateFragmentProgram(patcher, nid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, sv, &ngx_vspr_nd_fp) < 0 ||
                !(ngx_vspr_nd_uf = sceGxmProgramFindParameterByName(np, "uF")) || !ngx_vfog_surface_init(&ngx_vfog_cmp, NGX_VFOG_W, NGX_VFOG_H)) ngx_vspr_nd_fp = NULL;
            fprintf(stderr, "NGX VSPR nodiscard_shown=%d (bench frames check it against the old program)\n", ngx_vspr_nd_fp != NULL);
            if (ngx_vspr_nd_fp) {   /* fog2 HALF: the packed 128x80 mask, its programs, the unpack */
                SceGxmProgram *qv = ngx_compile("ngx_vspr_qv.cg", ngx_vspr_q_vsrc, 0), *qf = NULL, *upk = NULL; SceGxmShaderPatcherId qvid, qfid;
                const SceGxmProgramParameter *a0 = qv ? sceGxmProgramFindParameterByName(qv, "aP") : NULL, *a1 = qv ? sceGxmProgramFindParameterByName(qv, "aRect") : NULL,
                                             *a2 = qv ? sceGxmProgramFindParameterByName(qv, "aUvp") : NULL, *a3 = qv ? sceGxmProgramFindParameterByName(qv, "aGz") : NULL;
                if (qv && a0 && a1 && a2 && a3 && sceGxmShaderPatcherRegisterProgram(patcher, qv, &qvid) >= 0) {
                    const SceGxmVertexAttribute qa[4] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a0) },
                                                          { 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(a1) },
                                                          { 0, 24, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(a2) },
                                                          { 0, 40, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a3) } };
                    const SceGxmVertexStream qs = { 48, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
                    if (sceGxmShaderPatcherCreateVertexProgram(patcher, qvid, qa, 4, &qs, 1, &ngx_vspr_qvp) < 0) ngx_vspr_qvp = NULL;
                }
                qf = ngx_vspr_qvp ? ngx_compile("ngx_vspr_q.cg", ngx_vspr_q_src, 1) : NULL;
                if (qf && sceGxmShaderPatcherRegisterProgram(patcher, qf, &qfid) >= 0 &&
                    sceGxmShaderPatcherCreateFragmentProgram(patcher, qfid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, qv, &ngx_vspr_qfp) >= 0 &&
                    (ngx_vspr_q_uf = sceGxmProgramFindParameterByName(qf, "uF")) && (ngx_vspr_q_uk = sceGxmProgramFindParameterByName(qf, "uK")))
                    ngx_vspr_unpack_fp = ngx_vfog_fragment("ngx_vspr_unpack.cg", ngx_vspr_unpack_src, vprog, &upk);
                else ngx_vspr_qfp = NULL;
                if (ngx_vspr_qfp) {   /* HALF4 */
                    SceGxmProgram *q4 = ngx_compile("ngx_vspr_q4.cg", ngx_vspr_q4_src, 1); SceGxmShaderPatcherId q4id;
                    if (!q4 || sceGxmShaderPatcherRegisterProgram(patcher, q4, &q4id) < 0 ||
                        sceGxmShaderPatcherCreateFragmentProgram(patcher, q4id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &b, qv, &ngx_vspr_q4fp) < 0 ||
                        !(ngx_vspr_q4_uf = sceGxmProgramFindParameterByName(q4, "uF")) || !(ngx_vspr_q4_uk = sceGxmProgramFindParameterByName(q4, "uK"))) ngx_vspr_q4fp = NULL;
                }
                if (!ngx_vspr_qfp || !ngx_vspr_unpack_fp || !ngx_vfog_surface_init(&ngx_vspr_q, NGX_VFOG_W / 2u, NGX_VFOG_H / 2u)) ngx_vspr_qfp = ngx_vspr_q4fp = NULL;
                else { sceGxmTextureSetMinFilter(&ngx_vspr_q.tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&ngx_vspr_q.tex, SCE_GXM_TEXTURE_FILTER_POINT); }
                fprintf(stderr, "NGX VSPR half1=%d half4=%d half_shown=%d (bench frames compare the 128x80 masks with the full one)\n",
                        ngx_vspr_qfp != NULL, ngx_vspr_q4fp != NULL, ngx_vfog_half_shown());
            }
        }
#if SHO_FIX_CHAINE
        if (ngx_vspr_fp) ngx_vj_init();
#endif
        { extern uint32_t sho_flash293_fog_sprites_on; sho_flash293_fog_sprites_on = ngx_vspr_fp != NULL; }
        fprintf(stderr, "NGX VFOG sprites=%d\n", ngx_vspr_fp != NULL);
    }
    fprintf(stderr, "NGX VFOG ready fog3 compile_us=%llu params=%d%d%d%d%d%d%d%d mask=%ux%u slices=16 step=1.5\n", (unsigned long long)(sceKernelGetProcessTimeWide() - at),
            !!ngx_vfog_u[0], !!ngx_vfog_u[1], !!ngx_vfog_u[2], !!ngx_vfog_u[3], !!ngx_vfog_u[4], !!ngx_vfog_u[5], !!ngx_vfog_u[6], !!ngx_vfog_u[7], NGX_VFOG_W, NGX_VFOG_H);
}
/* Row-vector 4x4 inverse (Gauss-Jordan); 0 when singular. */
static int ngx_vfog_inverse(float o[4][4], const float m[4][4]){
    float a[4][8];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? m[i][j] : (j - 4 == i);
    for (int c = 0; c < 4; c++) {
        int p = c; for (int r = c + 1; r < 4; r++) if (fabsf(a[r][c]) > fabsf(a[p][c])) p = r;
        if (fabsf(a[p][c]) < 1e-12f) return 0;
        if (p != c) for (int j = 0; j < 8; j++) { const float t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
        const float f = 1.0f / a[c][c]; for (int j = 0; j < 8; j++) a[c][j] *= f;
        for (int r = 0; r < 4; r++) if (r != c) { const float g = a[r][c]; for (int j = 0; j < 8; j++) a[r][j] -= g * a[c][j]; }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o[i][j] = a[i][j + 4];
    return 1;
}
/* A quad in clip space with uv, from (x0, y0) to (x1, y1). */
static void *ngx_vfog_quad(float x0, float y0, float x1, float y1){
    float *q = ngx_alloc(4 * 4 * sizeof(float));
    if (!q) return NULL;
    const float v[4][4] = { { x0, y0, 0, 0 }, { x1, y0, 1, 0 }, { x0, y1, 0, 1 }, { x1, y1, 1, 1 } };
    memcpy(q, v, sizeof v); return q;
}
static void ngx_vfog_state(void){
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0, 0);
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
}
static ngx_target *ngx_vfog_mask;   /* the mask target the pass wrote this frame */
/* The first record into the mask target: the fog at 256x160, then stretched into the mask. */
static int ngx_vfog_pass(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    ngx_depth *zd = NULL;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == NF.zbp) zd = &ngx_depths[i];
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    if (!ngx_vfog_fp || !NF.main_ok || !zd || !zd->sampled || !t) return 0;
    float M[4][4] = { { 0 } }, Pi[4][4], Mi[4][4], Q[4][4];
    for (int i = 0; i < 4; i++) { for (int j = 0; j < 3; j++) M[i][j] = NF.view[i][j]; M[i][3] = i == 3; }
    if (!ngx_vfog_inverse(Pi, NF.proj) || !ngx_vfog_inverse(Mi, M)) return 0;
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) Q[i][j] = Pi[i][0] * Mi[0][j] + Pi[i][1] * Mi[1][j] + Pi[i][2] * Mi[2][j] + Pi[i][3] * Mi[3][j];
    float cam[3], fw[3] = { -NF.view[0][2], 0.0f, -NF.view[2][2] };   /* eye -z, horizontal */
    for (int i = 0; i < 3; i++) cam[i] = -(NF.view[i][0] * NF.view[3][0] + NF.view[i][1] * NF.view[3][1] + NF.view[i][2] * NF.view[3][2]);
    const float fl = sqrtf(fw[0] * fw[0] + fw[2] * fw[2]);
    if (fl < 1e-4f) { fw[0] = 0; fw[2] = 1; } else { fw[0] /= fl; fw[2] /= fl; }
    const float along = (cam[0] + NF.origin[0]) * fw[0] + (cam[2] + NF.origin[2]) * fw[2];   /* in the game world: the slices do not move with the GE origin */
    void *lq = ngx_vfog_quad(-1, 1, 1, -1);
    float *uq = ngx_vfog_quad(-1, 1, -1 + 2.0f * 256.0f / (float)t->w, 1 - 2.0f * 160.0f / (float)t->h);
    if (!lq || !uq) return 0;
    /* 1: the fog at mask resolution, from the main depth */
    ngx_end_scene();
    const int var = ngx_vfog_fp79 ? ngx_vfog_variant : 0;
    ngx_vfog_surface *low = var == 2 ? &ngx_vfog_half : &ngx_vfog_low;
    const float lw = (float)(var == 2 ? NGX_VFOG_W / 2u : NGX_VFOG_W), lh = (float)(var == 2 ? NGX_VFOG_H / 2u : NGX_VFOG_H);
    const SceGxmProgramParameter *const *U = var ? ngx_vfog_u79 : ngx_vfog_u;
    if (sceGxmBeginScene(ctx, 0, low->rt, NULL, NULL, NULL, &low->cs, NULL) < 0) return 0;
    sceGxmSetViewport(ctx, lw * 0.5f, lw * 0.5f, lh * 0.5f, -lh * 0.5f, 0.0f, 1.0f);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, var ? ngx_vfog_fp79 : ngx_vfog_fp); ngx_vfog_state();
    void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
    const float zf = NF.zone, H = 4.0f * NF.height / 5.5f;
    const float scr[4] = { 480.0f / NF.vs[0], 272.0f / NF.vs[1], -NF.vc[0] / NF.vs[0], -NF.vc[1] / NF.vs[1] };
    const float zz[4] = { 1.0f / NF.tz, -NF.tw / NF.tz, 480.0f * (float)scale / (float)zd->dw, 272.0f * (float)scale / (float)zd->dh };
    const float cm[4] = { cam[0], cam[1], cam[2], along }, fwu[4] = { NF.origin[0], NF.origin[2], 0.0f, 2.5f };   /* fog7: GE -> world x, z; fog6: 11 slices of 2.5 */
    /* fog5: fog4 looked like a wall past ~8 units (a surface at 10 units
     * 83% fogged, at 15 97%; research/fog/fog5_curve.py). Now 45% at 10 (27..63
     * by the clouds), 86% at 20, 94% at 30. */
    const float f0[4] = { 0.03f * zf, 2.0f, 0.9f * zf, 0.35f }, f1[4] = { NF.floor_ge, H, 0.06f, 0 };
    const float f2[4] = { NF.origin[0] - NF.wind[0], NF.origin[2] - NF.wind[1], 0, 0 };
    ngx_uset(u, U[0], 16, &Q[0][0]); ngx_uset(u, U[1], 4, scr); ngx_uset(u, U[2], 4, zz); ngx_uset(u, U[3], 4, cm);
    ngx_uset(u, U[4], 4, fwu); ngx_uset(u, U[5], 4, f0); ngx_uset(u, U[6], 4, f1); ngx_uset(u, U[7], 4, f2);
    sceGxmSetFragmentTexture(ctx, 0, &zd->tex);
    sceGxmSetFragmentTexture(ctx, 1, &ngx_vfog_noise);
    sceGxmSetVertexStream(ctx, 0, lq);
    const int drawn = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) >= 0;
    {   /* its own GPU205 timing, site -320000 */
        unsigned nv, nf; end125_poll(&nv, &nf);
        const int slot = end125_reserve(); SceGxmNotification vn = { 0 }, fn = { 0 };
        if (slot >= 0) { vn = (SceGxmNotification){ end125_region + 2 * slot, end125_slots[slot].value }; fn = (SceGxmNotification){ end125_region + 2 * slot + 1, end125_slots[slot].value }; }
        CHECK(sceGxmEndScene(ctx, slot >= 0 ? &vn : NULL, slot >= 0 ? &fn : NULL));
        tl205_publish(0x04170000u, -320000, &vn, &fn, ngx_now());
        if (slot >= 0) end125_slots[slot].active = 1;
    }
    if (!drawn) return 0;
    /* 2: stretched over the mask rectangle the game's composite reads; no depth, that rectangle only */
    const SceGxmValidRegion area = { 256u * (unsigned)scale - 1u, 160u * (unsigned)scale - 1u };
    ngx_begin_ex(t, r->zbp, &area, 0);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vfog_up_fp); ngx_vfog_state();
    sceGxmSetFragmentTexture(ctx, 0, &low->tex);
    sceGxmSetVertexStream(ctx, 0, uq);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) < 0) return 0;
    t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++; ngx_vfog_mask = t;
    return 1;
}
/* fab42: the first record into the mask opens it: the main scene ends (its
 * depth is read), the sprites of the fields (SHO_FLASH293_SPRITES records)
 * go into the 256x160 surface, ngx_vfog_close stretches it into the mask. */
static int ngx_vfog_open(const ngu_record *rec){
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    ngx_depth *zd = NULL;
    for (unsigned i = 0; i < ngx_ndepths; i++) if (ngx_depths[i].zbp == NF.zbp) zd = &ngx_depths[i];
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    if (!ngx_vspr_fp || !NF.main_ok || !zd || !zd->sampled || !t) return 0;
    ngx_end_scene();
    NF.open = 1; NF.spr_scenes = 0; NF.t = t; NF.zd = zd; NF.mzbp = r->zbp; ngx_vspr_cmp_scenes = 0;
    ngx_vspr_variant = !ngx_vspr_qfp ? 0 : ngx_vspr_q4fp && ngx_vspr_bench_n % 3u != 2u ? 4 : 1;   /* fog2: bench frames check a half mask (0: the old discard program) */
    ngx_vspr_q_scenes = 0; ngx_vspr_frame_q = 0;
    return 1;
}
static void ngx_vspr_scene_on(ngx_vfog_surface *o, int *scenes){   /* a mask surface (256x160; fog2: 128x80) as the current scene, cleared to 0 the first time this frame */
    ngx_end_scene();
    CHECK(sceGxmBeginScene(ctx, 0, o->rt, NULL, NULL, NULL, &o->cs, NULL));
    sceGxmSetViewport(ctx, o->w * 0.5f, o->w * 0.5f, o->h * 0.5f, -(float)o->h * 0.5f, 0.0f, 1.0f);
    ngx_vfog_state();
    if (!(*scenes)++) {
        void *q = ngx_vfog_quad(-1, 1, 1, -1);
        if (q) { sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vspr_clear_fp); sceGxmSetVertexStream(ctx, 0, q);
                 sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4); }
    }
}
static void ngx_vspr_scene(void){ int n = (int)NF.spr_scenes; ngx_vspr_scene_on(&ngx_vfog_low, &n); NF.spr_scenes = n; }
static void ngx_vspr_end(void){   /* with its own GPU205 timing, site -320000 as the fog pass */
    unsigned nv, nf; end125_poll(&nv, &nf);
    const int slot = end125_reserve(); SceGxmNotification vn = { 0 }, fn = { 0 };
    if (slot >= 0) { vn = (SceGxmNotification){ end125_region + 2 * slot, end125_slots[slot].value }; fn = (SceGxmNotification){ end125_region + 2 * slot + 1, end125_slots[slot].value }; }
    CHECK(sceGxmEndScene(ctx, slot >= 0 ? &vn : NULL, slot >= 0 ? &fn : NULL));
    tl205_publish(0x04170000u, -320000, &vn, &fn, ngx_now());
    if (slot >= 0) end125_slots[slot].active = 1;
}
/* truckab3: the mask drawn before the frame's first scene (ngx_vfog_pre), from
 * this frame's sprites and the previous frame's depth, so the main scene is not
 * closed and reopened around the mask. truckab: no mask at all merges 143 + 23
 * draws into one scene; truckab2: a quarter of the sprite fragments saves only
 * 3.2 of the fog's 8.3 ms. pre_on: 1 drawing, 2 drawn; the records then only go by.
 * small = the same program and sprites into the 128x80 surface: their positions
 * and depth uv do not depend on its size. */
static int ngx_vfog_pre_on, ngx_vfog_pre_ready;
static int ngx_abfog_small(void){ return ngx_abfog == 2 && ngx_vspr_qfp; }
#if SHO_FIX_CHAINE
/* Chain step E: the vertex loop of ngx_vfog_sprites off the render thread.
 *
 * When the inputs exist. The sprites are snapshotted on the game thread at the
 * mask (sho_cloud_draw_mask), the camera is in the same marker record. The
 * frame is published only at the swap, after the composite, the lit clouds and
 * the HUD, and ngx_vfog_pre runs after that, so the worker has that whole
 * stretch. Only what the render thread alone knows is later: the texture's uv
 * (ngx_texture) and the depth constants of the frame before (NF.tz, NF.tw).
 * These hardly ever change, so the job takes the values the last draw used
 * (ngx_vj_spec).
 *
 * Exactness. The render thread computes every input as before and uses a job
 * only if all of them match the job's bit for bit and the job read the same
 * sprite generation. Both ways run the one ngx_vspr_build. Otherwise it builds
 * the vertices itself, as before.
 *
 * Synchronisation. The render thread never waits. A job not finished when it
 * is needed is cancelled or abandoned and the vertices are built here: the
 * cost of a miss is the old cost. States (one word per job):
 *   FREE -> POSTED      game thread, the only one that fills a FREE job
 *   POSTED -> BUSY      worker       POSTED -> FREE  render thread, cancelled
 *   BUSY -> DONE        worker       BUSY -> DROP    render thread, abandoned
 *   DROP -> FREE        worker, its write is over and no GPU ever saw it
 *   DONE -> GPU         render thread, drawn         DONE -> FREE  not usable
 *   GPU -> FREE         render thread, see below
 * A job older than the one asked for belongs to a frame that was dropped
 * (ngu_frame_publish_root): frames run in publication order, so it is reclaimed.
 *
 * Lifetime. Exactly the scratch bank's: a job drawn in a frame goes free at the
 * start of the next frame of the same parity, after ngx_async_frame_begin waited
 * for that bank's fence (ngx_vfog_frame runs after it). A job is in flight from
 * its snapshot to that point: two frames on the GPU side (this one and the one
 * before), the frame waiting for the executor, the one being recorded, and one
 * more for a waiting frame replaced by a newer one. 5 jobs of 2048 sprites,
 * 256 KiB each, 1.25 MiB. No free job: no post, the frame builds its own.
 *
 * Only the full-size vertices: the half mask's (shown_half, bench frames) are
 * built here. One ngx_vj_spec: fields with different textures in one frame
 * would miss every time (the truck has one field). */
#define NGX_VJ_JOBS 5u
#define NGX_VJ_FLOATS (SHO_FOGSPR_MAX * 4u * 8u)
enum { NGX_VJ_FREE, NGX_VJ_POSTED, NGX_VJ_BUSY, NGX_VJ_DONE, NGX_VJ_DROP, NGX_VJ_GPU };
typedef struct { float kx, ky, us, vs, uo, vo, tw, tz; } ngx_vj_spec_t;
typedef struct { float m[4][4], sx, sy, cx, cy; ngx_vj_spec_t k; } ngx_vj_in;
typedef struct {
    uint32_t state, buf, gen, q, parity; int ok;
    ngx_vj_in in; float *vb;
} ngx_vj_job;
static ngx_vj_job ngx_vj[NGX_VJ_JOBS];
static uint32_t ngx_vj_on;
static ngx_vj_spec_t ngx_vj_spec[2]; static uint32_t ngx_vj_spec_at;   /* 0 none yet, else the entry + 1; render thread writes */
static uint32_t ngx_vj_hit, ngx_vj_late_posted, ngx_vj_late_busy, ngx_vj_mismatch, ngx_vj_old;   /* render thread */
static uint32_t ngx_vj_full;   /* game thread */
static uint32_t ngx_vj_built, ngx_vj_us;   /* worker */
static void ngx_vj_init(void){
    float *p = alloc_gpu_try(NGX_VJ_JOBS * NGX_VJ_FLOATS * sizeof(float), "ngx-chaine", 0, 0);   /* as the scratch banks: uncached, GPU mapped */
    if (p) {
        for (unsigned i = 0; i < NGX_VJ_JOBS; i++) ngx_vj[i].vb = p + i * NGX_VJ_FLOATS;
        __atomic_store_n(&ngx_vj_on, 1u, __ATOMIC_RELEASE);
    }
    fprintf(stderr, "NGX CHAINE ready=%d jobs=%u bytes=%u\n", p != NULL, NGX_VJ_JOBS, (unsigned)(NGX_VJ_JOBS * NGX_VJ_FLOATS * sizeof(float)));
}
/* The loop of ngx_vfog_sprites, on either thread; not inlined, so both run the same code. */
static __attribute__((noinline)) void ngx_vspr_build(const sho_fogspr *s, int n, const ngx_vj_in *a, float *vb, float *vbq, unsigned *out_q, unsigned *out_qq){
    const float (*m)[4] = a->m;
    const float sx = a->sx, sy = a->sy, cx = a->cx, cy = a->cy, kx = a->k.kx, ky = a->k.ky, us = a->k.us, vs = a->k.vs, uo = a->k.uo, vo = a->k.vo, tw = a->k.tw, tz = a->k.tz;
    unsigned q = 0, qq = 0;
    for (int i = 0; i < n; i++) {
        float c[2][4];
        for (int e = 0; e < 2; e++) {
            const float *p = e ? s[i].b : s[i].a;
            for (int k = 0; k < 4; k++) c[e][k] = p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k] + m[3][k];
        }
        if (!(c[0][3] > 0.0f) || !(c[1][3] > 0.0f)) continue;   /* behind the eye: the GE draws nothing */
        float px[2], py[2];
        for (int e = 0; e < 2; e++) { px[e] = c[e][0] / c[e][3] * sx + cx; py[e] = c[e][1] / c[e][3] * sy + cy; }
        if ((px[0] < 0 && px[1] < 0) || (px[0] > NGX_VFOG_W && px[1] > NGX_VFOG_W) || (py[0] < 0 && py[1] < 0) || (py[0] > NGX_VFOG_H && py[1] > NGX_VFOG_H)) continue;
        const float z = tw + tz * (c[1][2] / c[1][3]), g = (float)s[i].grey / 255.0f;
        float *o = vb + q * 32u;
        for (int k = 0; k < 4; k++) {   /* corners: a, (b.x, a.y), (a.x, b.y), b */
            const int bx = k & 1, by = k >> 1;
            const float X = px[bx], Y = py[by];
            o[8 * k + 0] = X * (2.0f / NGX_VFOG_W) - 1.0f; o[8 * k + 1] = 1.0f - Y * (2.0f / NGX_VFOG_H);
            o[8 * k + 2] = (float)bx * us + uo; o[8 * k + 3] = (float)by * vs + vo; o[8 * k + 4] = g; o[8 * k + 5] = z;
            o[8 * k + 6] = X * kx; o[8 * k + 7] = Y * ky;
        }
        q++;
        if (vbq) {   /* the rectangle in mask pixels, the quad one pixel larger, u and v linear in x and y */
            const float x0 = fminf(px[0], px[1]), x1 = fmaxf(px[0], px[1]), y0 = fminf(py[0], py[1]), y1 = fmaxf(py[0], py[1]);
            if (x1 - x0 > 1e-6f && y1 - y0 > 1e-6f) {
                const float dudx = us / (px[1] - px[0]), dvdy = vs / (py[1] - py[0]);
                float *e = vbq + qq * 48u;
                for (int k = 0; k < 4; k++, e += 12) {
                    e[0] = (k & 1) ? x1 + 1.0f : x0 - 1.0f; e[1] = (k >> 1) ? y1 + 1.0f : y0 - 1.0f;
                    e[2] = x0; e[3] = y0; e[4] = x1; e[5] = y1;
                    e[6] = uo - px[0] * dudx; e[7] = vo - py[0] * dvdy; e[8] = dudx; e[9] = dvdy;
                    e[10] = g; e[11] = z;
                }
                qq++;
            }
        }
    }
    *out_q = q; *out_qq = qq;
}
/* Render thread: the values this draw used, for the next jobs. */
static void ngx_vj_spec_put(const ngx_vj_spec_t *k){
    const uint32_t at = ngx_vj_spec_at;
    if (at && !memcmp(&ngx_vj_spec[at - 1u], k, sizeof *k)) return;
    const uint32_t next = at == 1u ? 2u : 1u;
    ngx_vj_spec[next - 1u] = *k;
    __atomic_store_n(&ngx_vj_spec_at, next, __ATOMIC_RELEASE);
}
/* Game thread, right after the snapshot. The marker's world is the identity
 * (ngu_light_mark, ngu_mask_pending), its view the current one; the expressions
 * are those of ngx_vfog_sprites, whose result the job is compared with. */
int sho_ngx_vspr_post(unsigned buf, uint32_t gen, const void *view){
    const ngu_view *v = view; const sho_fogspr *s;
    if (!v || !__atomic_load_n(&ngx_vj_on, __ATOMIC_ACQUIRE)) return 0;
    const uint32_t at = __atomic_load_n(&ngx_vj_spec_at, __ATOMIC_ACQUIRE);
    if (!at || sho_flash293_sprites(buf, gen, &s) <= 0) return 0;
    ngx_vj_job *j = NULL;
    for (unsigned i = 0; i < NGX_VJ_JOBS && !j; i++) if (__atomic_load_n(&ngx_vj[i].state, __ATOMIC_ACQUIRE) == NGX_VJ_FREE) j = &ngx_vj[i];
    if (!j) { ngx_vj_full++; return 0; }
    static const float world[4][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } };
    float wv[4][3];
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++)
        wv[i][k] = world[i][0] * v->view.r[0][k] + world[i][1] * v->view.r[1][k] + world[i][2] * v->view.r[2][k] + (i == 3 ? v->view.r[3][k] : 0.0f);
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++)
        j->in.m[i][k] = wv[i][0] * v->proj.r[0][k] + wv[i][1] * v->proj.r[1][k] + wv[i][2] * v->proj.r[2][k] + (i == 3 ? v->proj.r[3][k] : 0.0f);
    j->in.sx = v->vp_scale[0]; j->in.sy = v->vp_scale[1]; j->in.cx = v->vp_centre[0] - v->off[0]; j->in.cy = v->vp_centre[1] - v->off[1];
    j->in.k = ngx_vj_spec[at - 1u];   /* torn by a change meanwhile: the comparison refuses it */
    j->buf = buf; j->gen = gen;
    __atomic_store_n(&j->state, NGX_VJ_POSTED, __ATOMIC_RELEASE);
    return 1;
}
/* Worker: every posted job, oldest first. */
void sho_ngx_vspr_work(void){
    for (;;) {
        ngx_vj_job *j = NULL;
        for (unsigned i = 0; i < NGX_VJ_JOBS; i++)
            if (__atomic_load_n(&ngx_vj[i].state, __ATOMIC_ACQUIRE) == NGX_VJ_POSTED && (!j || (int32_t)(ngx_vj[i].gen - j->gen) < 0)) j = &ngx_vj[i];
        if (!j) return;
        uint32_t st = NGX_VJ_POSTED;
        if (!__atomic_compare_exchange_n(&j->state, &st, NGX_VJ_BUSY, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;   /* cancelled */
        const uint64_t at = sceKernelGetProcessTimeWide();
        const sho_fogspr *s; const int n = sho_flash293_sprites(j->buf, j->gen, &s);
        unsigned q = 0, qq = 0; int ok = n > 0;
        if (ok) {
            ngx_vspr_build(s, n, &j->in, j->vb, NULL, &q, &qq);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            ok = sho_flash293_sprites(j->buf, j->gen, &s) == n;   /* rewritten while read: the ring holds 8 fields */
        }
        j->q = q; j->ok = ok;
#if defined(__arm__)
        __asm__ volatile("dsb" ::: "memory");   /* uncached stores of this core reach memory before the draw on another core kicks the GPU */
#endif
        st = NGX_VJ_BUSY;
        if (!__atomic_compare_exchange_n(&j->state, &st, NGX_VJ_DONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) __atomic_store_n(&j->state, NGX_VJ_FREE, __ATOMIC_RELEASE);   /* abandoned */
        ngx_vj_built++; ngx_vj_us += (uint32_t)(sceKernelGetProcessTimeWide() - at);
    }
}
/* Render thread: the finished job of generation gen, if its inputs are `in`.
 * Reclaims that generation's job and all older ones either way. Never waits. */
static int ngx_vj_take(uint32_t gen, const ngx_vj_in *in, int usable, float **vb, unsigned *q){
    int hit = 0;
    for (unsigned i = 0; i < NGX_VJ_JOBS; i++) {
        ngx_vj_job *j = &ngx_vj[i];
        uint32_t st = __atomic_load_n(&j->state, __ATOMIC_ACQUIRE);
        if (st == NGX_VJ_FREE || st == NGX_VJ_DROP || st == NGX_VJ_GPU) continue;
        const int32_t age = (int32_t)(j->gen - gen);
        if (age > 0) continue;   /* a later frame's */
        if (st == NGX_VJ_POSTED && __atomic_compare_exchange_n(&j->state, &st, NGX_VJ_FREE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (age) ngx_vj_old++; else ngx_vj_late_posted++;
            continue;
        }
        if (st == NGX_VJ_BUSY && __atomic_compare_exchange_n(&j->state, &st, NGX_VJ_DROP, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (age) ngx_vj_old++; else ngx_vj_late_busy++;
            continue;
        }
        /* DONE, perhaps only just */
        if (!age && usable && j->ok && !memcmp(&j->in, in, sizeof *in)) {
            *vb = j->vb; *q = j->q; j->parity = ngx_scratch_parity; hit = 1; ngx_vj_hit++;
            __atomic_store_n(&j->state, NGX_VJ_GPU, __ATOMIC_RELEASE);
        } else {
            if (age) ngx_vj_old++; else ngx_vj_mismatch++;
            __atomic_store_n(&j->state, NGX_VJ_FREE, __ATOMIC_RELEASE);
        }
    }
    return hit;
}
/* Render thread, frame start, after ngx_async_frame_begin: this bank's last frame has completed. */
static void ngx_vj_frame(void){
    for (unsigned i = 0; i < NGX_VJ_JOBS; i++)
        if (__atomic_load_n(&ngx_vj[i].state, __ATOMIC_ACQUIRE) == NGX_VJ_GPU && ngx_vj[i].parity == ngx_scratch_parity)
            __atomic_store_n(&ngx_vj[i].state, NGX_VJ_FREE, __ATOMIC_RELEASE);
}
#endif
/* One field's sprites (flash293.c), as the GE draws 3D GU_SPRITES: both
 * corners projected, the screen rectangle between them, depth and colour of
 * the second corner. The record carries the state 0886432C's Im3D flush left:
 * the field's texture, the mask's camera and viewport (256x160). */
static void ngx_vfog_sprites(const ngu_record *rec, const sho_flash293_light *l){
    if (ngx_vfog_pre_on == 2) return;
    if (!NF.open) { NF.spr_late++; return; }
    const sho_fogspr *s; const int n = sho_flash293_sprites(l->spr_buf, l->spr_gen, &s);
    if (n < 0) { NF.spr_stale++; return; }
    NF.spr_fields++;
    if (!n) return;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    ngx_depth *zd = NF.zd;
    SceGxmTexture tex; float mul[4];
    ngx_end_scene();   /* the texture lookup may end a scene of its own; none of ours is open */
    if (!r || !tx || !x || !v || !(r->enable >> NGU_TEXTURE_2D & 1) || !tx->addr[0] || !ngx_texture(rec, tx, NF.t, &tex, mul)) { NF.spr_notex++; return; }
    float m[4][4];   /* world x view x proj, row vectors */
    {   float wv[4][3];
        for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++)
            wv[i][k] = x->world.r[i][0] * v->view.r[0][k] + x->world.r[i][1] * v->view.r[1][k] + x->world.r[i][2] * v->view.r[2][k] + (i == 3 ? v->view.r[3][k] : 0.0f);
        for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++)
            m[i][k] = wv[i][0] * v->proj.r[0][k] + wv[i][1] * v->proj.r[1][k] + wv[i][2] * v->proj.r[2][k] + (i == 3 ? v->proj.r[3][k] : 0.0f); }
    const float sx = v->vp_scale[0], sy = v->vp_scale[1], cx = v->vp_centre[0] - v->off[0], cy = v->vp_centre[1] - v->off[1];
    const float kx = 480.0f * (float)scale / (float)zd->dw / (float)NGX_VFOG_W, ky = 272.0f * (float)scale / (float)zd->dh / (float)NGX_VFOG_H;
    const float us = tx->uv_scale[0] * mul[0], vs = tx->uv_scale[1] * mul[1], uo = tx->uv_off[0] * mul[0] + mul[2], vo = tx->uv_off[1] * mul[1] + mul[3];
#if SHO_FIX_CHAINE
    const int shown_half = ngx_vfog_half_shown(), cmp = ngx_bench_frame && ngx_vspr_nd_fp;   /* 0, 1 HALF1, 4 HALF4 */
    const int need_q = shown_half || (cmp && ngx_vspr_variant);
    ngx_vj_in in;
    memcpy(in.m, m, sizeof in.m); in.sx = sx; in.sy = sy; in.cx = cx; in.cy = cy;
    in.k = (ngx_vj_spec_t){ kx, ky, us, vs, uo, vo, NF.tw, NF.tz };
    ngx_vj_spec_put(&in.k);
    float *vb = NULL, *vbq = NULL;   /* fog2 HALF: 4 corners x 12 floats a sprite */
    unsigned q = 0, qq = 0;
    if (!ngx_vj_take(l->spr_gen, &in, !need_q, &vb, &q)) {
        vb = ngx_alloc((uint32_t)n * 4u * 8u * sizeof(float));
        if (!vb) { NF.spr_notex++; return; }
        if (need_q) {
            vbq = ngx_alloc((uint32_t)n * 4u * 12u * sizeof(float));
            if (!vbq) { NF.spr_notex++; return; }
        }
        ngx_vspr_build(s, n, &in, vb, vbq, &q, &qq);
    }
#else
    float *vb = ngx_alloc((uint32_t)n * 4u * 8u * sizeof(float));
    if (!vb) { NF.spr_notex++; return; }
    const int shown_half = ngx_vfog_half_shown(), cmp = ngx_bench_frame && ngx_vspr_nd_fp;   /* 0, 1 HALF1, 4 HALF4 */
    float *vbq = NULL;   /* fog2 HALF: 4 corners x 12 floats a sprite */
    if (shown_half || (cmp && ngx_vspr_variant)) {
        vbq = ngx_alloc((uint32_t)n * 4u * 12u * sizeof(float));
        if (!vbq) { NF.spr_notex++; return; }
    }
    unsigned q = 0, qq = 0;
    for (int i = 0; i < n; i++) {
        float c[2][4];
        for (int e = 0; e < 2; e++) {
            const float *p = e ? s[i].b : s[i].a;
            for (int k = 0; k < 4; k++) c[e][k] = p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k] + m[3][k];
        }
        if (!(c[0][3] > 0.0f) || !(c[1][3] > 0.0f)) continue;   /* behind the eye: the GE draws nothing */
        float px[2], py[2];
        for (int e = 0; e < 2; e++) { px[e] = c[e][0] / c[e][3] * sx + cx; py[e] = c[e][1] / c[e][3] * sy + cy; }
        if ((px[0] < 0 && px[1] < 0) || (px[0] > NGX_VFOG_W && px[1] > NGX_VFOG_W) || (py[0] < 0 && py[1] < 0) || (py[0] > NGX_VFOG_H && py[1] > NGX_VFOG_H)) continue;
        const float z = NF.tw + NF.tz * (c[1][2] / c[1][3]), g = (float)s[i].grey / 255.0f;
        float *o = vb + q * 32u;
        for (int k = 0; k < 4; k++) {   /* corners: a, (b.x, a.y), (a.x, b.y), b */
            const int bx = k & 1, by = k >> 1;
            const float X = px[bx], Y = py[by];
            o[8 * k + 0] = X * (2.0f / NGX_VFOG_W) - 1.0f; o[8 * k + 1] = 1.0f - Y * (2.0f / NGX_VFOG_H);
            o[8 * k + 2] = (float)bx * us + uo; o[8 * k + 3] = (float)by * vs + vo; o[8 * k + 4] = g; o[8 * k + 5] = z;
            o[8 * k + 6] = X * kx; o[8 * k + 7] = Y * ky;
        }
        q++;
        if (vbq) {   /* the rectangle in mask pixels, the quad one pixel larger, u and v linear in x and y */
            const float x0 = fminf(px[0], px[1]), x1 = fmaxf(px[0], px[1]), y0 = fminf(py[0], py[1]), y1 = fmaxf(py[0], py[1]);
            if (x1 - x0 > 1e-6f && y1 - y0 > 1e-6f) {
                const float dudx = us / (px[1] - px[0]), dvdy = vs / (py[1] - py[0]);
                float *e = vbq + qq * 48u;
                for (int k = 0; k < 4; k++, e += 12) {
                    e[0] = (k & 1) ? x1 + 1.0f : x0 - 1.0f; e[1] = (k >> 1) ? y1 + 1.0f : y0 - 1.0f;
                    e[2] = x0; e[3] = y0; e[4] = x1; e[5] = y1;
                    e[6] = uo - px[0] * dudx; e[7] = vo - py[0] * dvdy; e[8] = dudx; e[9] = dvdy;
                    e[10] = g; e[11] = z;
                }
                qq++;
            }
        }
    }
#endif
    if (sho_flash293_sprites(l->spr_buf, l->spr_gen, &s) < 0) { NF.spr_stale++; return; }   /* rewritten while read */
    if (!q) { NF.spr_empty++; return; }
    const int df = r->enable >> NGU_DEPTH_TEST & 1 ? r->depth_func : 1;
    const float uf[4] = { df == 6 || df == 7 ? 1.0f : df == 4 || df == 5 ? -1.0f : 0.0f, 0, 0, 0 };
    for (int pass = 0; pass < (cmp ? 2 : 1); pass++) {   /* pass 1 (bench frames): the check, off screen */
        const int half = pass ? (shown_half ? 0 : ngx_vspr_variant) : shown_half, old = pass && !ngx_vspr_variant;
        uint64_t at = 0;
        if (cmp) { sceGxmFinish(ctx); at = ngx_now(); }
        if (half) {   /* fog2 HALF */
            ngx_vspr_scene_on(&ngx_vspr_q, &ngx_vspr_q_scenes);
            if (qq) {
                sceGxmSetVertexProgram(ctx, ngx_vspr_qvp); sceGxmSetFragmentProgram(ctx, half == 4 ? ngx_vspr_q4fp : ngx_vspr_qfp);
                const float uk[4] = { kx, ky, 0, 0 };
                void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u));
                ngx_uset(u, half == 4 ? ngx_vspr_q4_uf : ngx_vspr_q_uf, 4, uf); ngx_uset(u, half == 4 ? ngx_vspr_q4_uk : ngx_vspr_q_uk, 4, uk);
                sceGxmSetFragmentTexture(ctx, 0, &tex); sceGxmSetFragmentTexture(ctx, 1, &zd->tex);
                sceGxmSetVertexStream(ctx, 0, vbq);
                sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_vspr_ix, qq * 6u);
            }
        } else {
            if (pass) ngx_vspr_scene_on(&ngx_vfog_cmp, &ngx_vspr_cmp_scenes);
            else if (ngx_abfog_small()) ngx_vspr_scene_on(&ngx_vspr_q, &ngx_vspr_q_scenes);
            else ngx_vspr_scene();
            SceGxmFragmentProgram *fp = ngx_vspr_nd_fp && !old ? ngx_vspr_nd_fp : ngx_vspr_fp;   /* shown: no-discard; check: the old program, or no-discard against the shown half */
            sceGxmSetVertexProgram(ctx, ngx_vspr_vp); sceGxmSetFragmentProgram(ctx, fp);
            void *u; CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u)); ngx_uset(u, fp == ngx_vspr_nd_fp ? ngx_vspr_nd_uf : ngx_vspr_uf, 4, uf);
            sceGxmSetFragmentTexture(ctx, 0, &tex); sceGxmSetFragmentTexture(ctx, 1, &zd->tex);
            sceGxmSetVertexStream(ctx, 0, vb);
            sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_vspr_ix, q * 6u);
        }
        if (pass) CHECK(sceGxmEndScene(ctx, NULL, NULL)); else ngx_vspr_end();
        if (cmp) { sceGxmFinish(ctx); ngx_vspr_us[pass] += ngx_now() - at; }
    }
    NF.spr_sprites += q; ngx_vspr_frame_q += q;
    static unsigned logged;
    if (logged < 4 || ngx_stat[7] % 300 == 0) { logged++;
        fprintf(stderr, "NGX VFOGSPR frame=%llu particles=%u sprites=%d drawn=%u tex=%08X fmt=%d %dx%d vp=%g,%g,%g,%g dr=%g,%g zf=%d en=%X blend=%d/%d/%d fix=%06X/%06X\n",
                (unsigned long long)ngx_stat[7], l->particles, n, q, (unsigned)tx->addr[0], tx->format, 1 << tx->w[0], 1 << tx->h[0], sx, sy, cx, cy,
                v->depth_range[0], v->depth_range[1], df, (unsigned)r->enable, r->blend_op, r->blend_src, r->blend_dst, (unsigned)r->blend_fix_src, (unsigned)r->blend_fix_dst);
#if SHO_FIX_CHAINE
        /* totals: hit the worker's vertices drawn; late_* built here, job not started / still running; mismatch inputs differed; old jobs of dropped frames; full no free job; us worker time */
        fprintf(stderr, "NGX CHAINE frame=%llu hit=%u late_posted=%u late_busy=%u mismatch=%u old=%u full=%u built=%u us=%u\n", (unsigned long long)ngx_stat[7],
                ngx_vj_hit, ngx_vj_late_posted, ngx_vj_late_busy, ngx_vj_mismatch, ngx_vj_old, ngx_vj_full, ngx_vj_built, ngx_vj_us);
#endif
    }
}
/* fog2 HALF: the packed 128x80 mask (cleared if no field drew) unpacked into a 256x160 surface */
static void ngx_vspr_unpack(ngx_vfog_surface *dst, int *dst_scenes, int shown){
    if (!ngx_vspr_q_scenes) { ngx_vspr_scene_on(&ngx_vspr_q, &ngx_vspr_q_scenes); CHECK(sceGxmEndScene(ctx, NULL, NULL)); }
    void *quad = ngx_vfog_quad(-1, 1, 1, -1);
    uint64_t at = 0;
    if (ngx_bench_frame) { sceGxmFinish(ctx); at = ngx_now(); }
    ngx_vspr_scene_on(dst, dst_scenes);
    if (quad) {
        sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vspr_unpack_fp);
        sceGxmSetFragmentTexture(ctx, 0, &ngx_vspr_q.tex); sceGxmSetVertexStream(ctx, 0, quad);
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4);
    }
    if (shown) ngx_vspr_end(); else CHECK(sceGxmEndScene(ctx, NULL, NULL));
    if (ngx_bench_frame) { sceGxmFinish(ctx); ngx_vspr_unpack_us = ngx_now() - at; }
}
/* The mask's last record went by: the surface (cleared, if no field drew) stretched into the mask. */
static void ngx_vfog_close(void){
    if (!NF.open) return;
    NF.open = 0;
    ngx_target *t = NF.t;
    const int shown_half = ngx_vfog_half_shown();
    const int ab_small = ngx_abfog_small();
    if (shown_half) { int sc = (int)NF.spr_scenes; ngx_vspr_unpack(&ngx_vfog_low, &sc, 1); NF.spr_scenes = sc; }
    else if (ab_small) { if (!ngx_vspr_q_scenes) { ngx_vspr_scene_on(&ngx_vspr_q, &ngx_vspr_q_scenes); ngx_vspr_end(); } }
    else if (!NF.spr_scenes) { ngx_vspr_scene(); ngx_vspr_end(); }
    if (ngx_bench_frame && ngx_vspr_nd_fp) {   /* fab48b: the shown mask against the check's; fog2: the half mask against the full one */
        if (ngx_vspr_variant && !shown_half) ngx_vspr_unpack(&ngx_vfog_cmp, &ngx_vspr_cmp_scenes, 0);
        else if (!ngx_vspr_cmp_scenes) { ngx_vspr_scene_on(&ngx_vfog_cmp, &ngx_vspr_cmp_scenes); CHECK(sceGxmEndScene(ctx, NULL, NULL)); }
        sceGxmFinish(ctx);
        uint64_t empty_us = ngx_now();   /* an empty 256x160 scene: the fixed cost inside each *_us */
        CHECK(sceGxmBeginScene(ctx, 0, ngx_vfog_cmp.rt, NULL, NULL, NULL, &ngx_vfog_cmp.cs, NULL)); CHECK(sceGxmEndScene(ctx, NULL, NULL)); sceGxmFinish(ctx);
        empty_us = ngx_now() - empty_us;
        const uint8_t *a = ngx_vfog_low.px, *b = ngx_vfog_cmp.px;
        const unsigned N = NGX_VFOG_W * NGX_VFOG_H;
        if (ngx_vspr_variant) {
            const uint8_t *fu = shown_half ? b : a, *ha = shown_half ? a : b;
            unsigned diff = 0, o4 = 0, o16 = 0, maxd = 0, nongrey = 0; uint64_t sad = 0, sf = 0, sh = 0;
            for (unsigned i = 0; i < N; i++) {
                unsigned d = 0;
                for (int c = 0; c < 3; c++) { const unsigned e = fu[4 * i + c] > ha[4 * i + c] ? fu[4 * i + c] - ha[4 * i + c] : ha[4 * i + c] - fu[4 * i + c]; if (e > d) d = e; }
                diff += d != 0; o4 += d > 4u; o16 += d > 16u; if (d > maxd) maxd = d;
                const unsigned r0 = fu[4 * i], g0 = fu[4 * i + 1], b0 = fu[4 * i + 2], r1 = ha[4 * i];
                sad += r0 > r1 ? r0 - r1 : r1 - r0; sf += r0; sh += r1;
                nongrey += (r0 > g0 ? r0 - g0 : g0 - r0) > 1u || (g0 > b0 ? g0 - b0 : b0 - g0) > 1u;
            }
            ngx_vfog_half_checks++;
            const int hv = shown_half ? shown_half : ngx_vspr_variant;   /* the half variant compared */
            if (hv == 4 && ngx_vfog_half_cfg == -1) {
                if (!shown_half) { if (diff) ngx_vfog_h4_fail++; else ngx_vfog_h4_pass++; }
                else if (diff) ngx_vfog_h4_fail++;   /* shown after proof and now differs: off */
                const int was = ngx_vfog_h4_proven;
                ngx_vfog_h4_proven = ngx_vfog_h4_pass >= 4u && !ngx_vfog_h4_fail;
                if (was != ngx_vfog_h4_proven) fprintf(stderr, "VFOG HALF4 %s frame=%llu pass=%u fail=%u\n", ngx_vfog_h4_proven ? "PROVEN shown=1" : "WITHDRAWN shown=0",
                                                       (unsigned long long)ngx_stat[7], ngx_vfog_h4_pass, ngx_vfog_h4_fail);
                ngx_pf_note();
            }
            fprintf(stderr, "VFOG HALFCMP frame=%llu variant=half%d shown=%s diff_px=%u of %u over4=%u over16=%u max_diff=%u mean_abs=%.3f full_mean=%.2f half_mean=%.2f nongrey_full_px=%u "
                            "full_us=%llu half_us=%llu unpack_us=%llu empty_us=%llu sprites=%u check=%u h4_pass=%u h4_fail=%u\n",
                    (unsigned long long)ngx_stat[7], hv, shown_half ? "half" : "full", diff, N, o4, o16, maxd, (double)sad / N, (double)sf / N, (double)sh / N, nongrey,
                    (unsigned long long)ngx_vspr_us[shown_half ? 1 : 0], (unsigned long long)ngx_vspr_us[shown_half ? 0 : 1], (unsigned long long)ngx_vspr_unpack_us,
                    (unsigned long long)empty_us, ngx_vspr_frame_q, ngx_vfog_half_checks, ngx_vfog_h4_pass, ngx_vfog_h4_fail);
        } else {
            unsigned diff = 0, maxd = 0;
            for (unsigned i = 0; i < N; i++) {
                unsigned d = 0;
                for (int c = 0; c < 4; c++) { const unsigned e = a[4 * i + c] > b[4 * i + c] ? a[4 * i + c] - b[4 * i + c] : b[4 * i + c] - a[4 * i + c]; if (e > d) d = e; }
                diff += d != 0; if (d > maxd) maxd = d;
            }
            fprintf(stderr, "VFOG NDCMP frame=%llu check=old_discard diff_px=%u of %u max_diff=%u shown_us=%llu check_us=%llu empty_us=%llu sprites=%u\n",
                    (unsigned long long)ngx_stat[7], diff, N, maxd, (unsigned long long)ngx_vspr_us[0], (unsigned long long)ngx_vspr_us[1], (unsigned long long)empty_us, ngx_vspr_frame_q);
        }
        ngx_vspr_us[0] = ngx_vspr_us[1] = 0; ngx_vspr_unpack_us = 0; ngx_vspr_bench_n++;
    }
#if SHO_FIX_CHAINBC_C
    if (ab_small && !shown_half && ngx_cbc_mask_direct(t)) return;   /* chain C: the composite reads ngx_vspr_q, no stretch scene */
#endif
    float *uq = ngx_vfog_quad(-1, 1, -1 + 2.0f * 256.0f / (float)t->w, 1 - 2.0f * 160.0f / (float)t->h);
    if (!uq) return;
    const SceGxmValidRegion area = { 256u * (unsigned)scale - 1u, 160u * (unsigned)scale - 1u };
    ngx_begin_ex(t, NF.mzbp, &area, 0);
    sceGxmSetVertexProgram(ctx, ngx_vfog_vp); sceGxmSetFragmentProgram(ctx, ngx_vfog_up_fp); ngx_vfog_state();
    SceGxmTexture small_tex = ngx_vspr_q.tex;   /* truckab2: the surface is POINT for the unpack; the stretch filters */
    sceGxmTextureSetMinFilter(&small_tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&small_tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmSetFragmentTexture(ctx, 0, ab_small ? &small_tex : &ngx_vfog_low.tex);
    sceGxmSetVertexStream(ctx, 0, uq);
    if (sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 4) < 0) return;
    t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial; t->drawn++; ngx_vfog_mask = t;
}
/* fab42: while the mask is open, records into it and LIGHT records keep it open. */
static void ngx_vfog_boundary(const ngu_record *rec){
    if (!NF.open || rec->kind == NGU_REC_LIGHT) return;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    if ((rec->kind == NGU_REC_DRAW || rec->kind == NGU_REC_CLEAR) && r && ngx_vram(r->fbp) == 0x04170000u && rec->copy[0] != NGU_GRAB_MARK) return;   /* bug56: not the screen grab */
    ngx_vfog_close();
}
/* Every record into the mask target: the pass replaces them all. */
static int ngx_vfog_record(const ngu_record *rec){
    if (!NF.seen || (rec->kind != NGU_REC_DRAW && rec->kind != NGU_REC_CLEAR)) return 0;
    if (rec->copy[0] == NGU_GRAB_MARK) return 0;   /* bug56: the screen grab (REA 088E910C) draws into 04170000 after the composite read the mask */
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    if (!r || ngx_vram(r->fbp) != 0x04170000u) return 0;
    if (ngx_ab78 == 1) { NF.skipped++; return 1; }   /* P78 diagnostic: no fog pass, mask not drawn */
    if (!NF.done) {
        NF.done = 1;
        if (ngx_vfog_pre_on == 2 || (ngx_vspr_fp ? ngx_vfog_open(rec) : ngx_vfog_pass(rec))) { NF.passes++; sho_ngx_vfog_live = 1; }
        else { NF.failed++; NF.seen = 0; sho_ngx_vfog_live = 0; return 0; }   /* the game's own mask, this frame */
    }
    NF.skipped++;
    return 1;
}
/* Frame start: read back last frame's mask (finished by now) every 30th frame,
 * a 1-in-4 grid of the 512x320 rectangle; then reset. */
static void ngx_vfog_frame(void){
#if SHO_FIX_CHAINE
    ngx_vj_frame();
#endif
    if (ngx_vfog_mask && NF.done && ngx_stat[7] % 30 == 0 && ngx_vfog_mask->pixels) {
        const uint32_t *p = ngx_vfog_mask->pixels; const unsigned pitch = ngx_vfog_mask->pitch;
        uint64_t sum = 0; unsigned n = 0, half = 0, most = 0;
        for (unsigned y = 2; y < 160u * (unsigned)scale; y += 4) for (unsigned x = 2; x < 256u * (unsigned)scale; x += 4) {
            const unsigned g = p[y * pitch + x] & 255u; sum += g; n++; half += g >= 128; most += g >= 230;
        }
        if (n) { NF.rep_n = n; NF.rep_mean = (float)sum / (float)n / 255.0f; NF.rep_half = (float)half / (float)n; NF.rep_most = (float)most / (float)n; }
    }
    ngx_vfog_pre_ready = NF.done && NF.main_ok; ngx_vfog_pre_on = 0;   /* the last frame's depth and camera constants are usable */
    NF.seen = NF.done = NF.main_ok = NF.open = 0; ngx_vfog_mask = NULL;
}
/* truckab3: before the frame's first record. Only right after a frame with a good
 * mask; anything missing leaves the frame to the old way. */
static void ngx_vfog_pre(const ngu_record *rec, uint32_t n){
    if (!ngx_abfog || !ngx_vfog_pre_ready || !ngx_vspr_fp) return;
    const ngu_record *m = NULL; int any = 0;
    for (uint32_t i = 0; i < n; i++) {
        const ngu_record *q = &rec[i];
        if (q->kind == NGU_REC_LIGHT) { sho_flash293_light l; any |= sho_flash293_slot(q->vaddr, q->vtype, &l) && l.kind == SHO_FLASH293_SPRITES; }
        else if (!m && (q->kind == NGU_REC_DRAW || q->kind == NGU_REC_CLEAR) && q->copy[0] != NGU_GRAB_MARK) {
            const ngu_raster *r = q->blk[NGU_BLK_RASTER];
            if (r && ngx_vram(r->fbp) == 0x04170000u) m = q;
        }
    }
    if (!m || !any) return;
    NF.main_ok = 1; const int ok = ngx_vfog_open(m); NF.main_ok = 0;
    if (!ok) return;
    ngx_vfog_pre_on = 1;
    for (uint32_t i = 0; i < n; i++) {
        sho_flash293_light l;
        if (rec[i].kind == NGU_REC_LIGHT && sho_flash293_slot(rec[i].vaddr, rec[i].vtype, &l) && l.kind == SHO_FLASH293_SPRITES) ngx_vfog_sprites(&rec[i], &l);
    }
    ngx_vfog_close();
    ngx_vfog_pre_on = 2;
}
