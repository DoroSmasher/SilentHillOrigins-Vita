/* The Vita GXM backend of the RenderWare driver: drawing a frame on the render thread. Rules:
 * VRW_RULES_RU.md. Moved from vrw/vrw_render.c; the draws (vrw_cmd, vrw_job.h) now carry the
 * driver's neutral values, translated to GXM's here (gxm_prim .. gxm_mask below).
 *
 * One GXM scene into the frame's colour buffer (960x544) from the platform (VRW_SCENE_DIAG: into
 * the driver's SCENE target, then copied into it, see SC below), with the
 * driver's own depth/stencil buffer (cleared to depth 1.0, stencil 0 at the scene's start).
 * The scene starts black (the slot holds an older frame), then the frame's commands
 * (vrw_draw.c) are replayed in the game's order: Im2D draws and camera clears, each with
 * the state it was issued under. Vertex data lives in the driver's own GPU-mapped memory
 * (cached LPDDR: R7 measured it coherent for GPU reads).
 *
 * Shaders: a 2D vertex program (clip-space position, texture u, v, colour) and a 3D one (the
 * same vertex in world or model space, a clip transform and a material colour per draw);
 * fragment programs for textured / untextured, with or without the alpha test, with the
 * texture repeated in the shader where the GPU cannot repeat it, made per vertex program,
 * blend setting and colour mask through the shader patcher and kept. 3D draws use depth
 * -1..1 of the clip space (viewport depth 0.5 +- 0.5), 2D draws depth 0..1. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/gxm.h>
#include <psp2/io/stat.h>
#include "vrw_job.h"
#include "vrw_backend.h"
/* vrw_internal.h: for the diagnostic A/B slots only (VRW_AB_*, as vrw_job.h says) */
#include "vrw_gxm.h"
#include "vrw_gxm_platform.h"
#include "vrw_gxm_keep.h"

#define PROGRAMS 512u   /* vrw122d: 256 -> 512 (the 4X programs of the MSAA A/B too) */
static struct {
    SceGxmRenderTarget *rt; SceGxmVertexProgram *vp, *vp2, *vp3, *vp4, *vp5, *vp6; SceGxmFragmentProgram *fp, *fpm[3];   /* vrw123d: fpm[mode] the fill in a 2X (1) / 4X (2) scene */
    SceGxmShaderPatcherId fid[64]; const SceGxmProgram *v2, *v3, *v4, *v5, *v6;
    /* vrw70 (A/B): the same programs with the colour in half precision (ngx SH2); half_phase: this frame's */
    SceGxmShaderPatcherId fidh[64]; const SceGxmProgramParameter *u_testh[64], *u_fogcolh[64]; int half_ok; unsigned half_phase;
    struct { const SceGxmProgramParameter *clip, *mat, *bone, *world, *surf, *light, *fog, *uv; } lu[2];
    const SceGxmProgramParameter *u_fog, *s_fog;   /* lit programs: static, skinned */
    const SceGxmProgramParameter *u_colour, *u_test[64], *u_fogcol[64], *u_clip, *u_mat, *s_clip, *s_mat, *s_bone;
    const SceGxmProgramParameter *u_uv, *s_uv;   /* vrw52: the texture coordinates' transform (3D, skinned) */
    /* vrw52: the environment-map programs (static, skinned) and their uniforms */
    SceGxmVertexProgram *vpe[2]; const SceGxmProgram *ve[2]; int env_ok;
    struct { const SceGxmProgramParameter *clip, *world, *light, *env, *fog, *bone; } eu[2];
    /* vrw29: the effect fragment programs (fx_index below) and their uniforms */
    SceGxmShaderPatcherId xid[7]; const SceGxmProgramParameter *x_k[7], *x_sel[7];   /* A1: [4] effect program 5; vrw103: [5] the noise, 6; vrw110: [6] the fog slice, 7 */
    /* vrw32: the projected light's programs (static, skinned) and their uniforms */
    SceGxmVertexProgram *vpp[2]; const SceGxmProgram *vp_prog[2]; SceGxmShaderPatcherId pid; const SceGxmProgramParameter *p_k;
    struct { const SceGxmProgramParameter *clip, *world, *proj, *bone; } pu[2]; int proj_ok;
    /* vrw55: a light view's caster programs (static, skinned) and their uniforms, the caster fragment
     * program; the shadowed projected light's fragment program and its uniforms */
    SceGxmVertexProgram *vpc[2]; const SceGxmProgram *vc_prog[2]; SceGxmShaderPatcherId cid; int cast_ok;
    SceGxmShaderPatcherId cidat; const SceGxmProgramParameter *cat_u; int cat_ok;   /* vrw126: cut-out casters */
    /* vrw126: the light map's receivers lit as the game lit them (two point lights per vertex x the pattern) */
    SceGxmVertexProgram *vpo[2]; const SceGxmProgram *vo_prog[2]; struct { const SceGxmProgramParameter *clip, *world, *spot, *bone; } ou[2];
    struct { const SceGxmProgramParameter *clip, *dk, *bone; } cu[2];
    SceGxmShaderPatcherId psid; const SceGxmProgramParameter *ps_k, *ps_sh; int proj_sh_ok;
    /* a spot light (vrw_spot_light): vertex programs (static, skinned), fragment programs by variant
     * (bit 0 textured, 1 patterned, 2 shadowed, 3 alpha-tested) and their uniforms */
    SceGxmVertexProgram *vps[2]; const SceGxmProgram *vs_prog[2]; SceGxmShaderPatcherId sid[16]; int spot_ok;
    const SceGxmProgramParameter *s_s[16], *s_m[16];
    SceGxmShaderPatcherId oid[16]; const SceGxmProgramParameter *o_s[16], *o_m[16]; int lo_ok;   /* vrw79: the light alone, into the light map */
    struct { const SceGxmProgramParameter *clip, *world, *fog, *bone; } su[2];
    /* a lit draw a spot light reaches, lit by it in the same draw: vertex programs (static, skinned: the lit
     * programs' and the world position and normal), fragment programs by variant (bit 0 textured, 1 alpha
     * test "greater than", 2 fog, 3 patterned, 4 shadowed) and their uniforms */
    SceGxmVertexProgram *vpl[2]; const SceGxmProgram *vl_prog[2]; SceGxmShaderPatcherId lid[32]; int lspot_ok;
    /* vrw68: an unlit (static) draw a spot light reaches, lit by it in the same draw: the unlit program and the
     * world position and normal; the fragment programs are the lit ones (lid) */
    SceGxmVertexProgram *vpu; const SceGxmProgram *vu_prog; int uspot_ok;
    struct { const SceGxmProgramParameter *clip, *mat, *world, *fog, *spot; } usu;
    const SceGxmProgramParameter *l_s[32], *l_m[32], *l_fog[32];
    /* vrw73 (A/B): the merged spot light programs with the colour in half precision; spot_phase: this frame's */
    SceGxmShaderPatcherId lidh[32]; const SceGxmProgramParameter *l_sh[32], *l_mh[32], *l_fogh[32]; int lhalf_ok; unsigned spot_phase;
    struct { const SceGxmProgramParameter *clip, *mat, *world, *surf, *light, *fog, *uv, *bone, *spot; } lsu[2];
    SceGxmDepthStencilSurface ds;
    struct { uint32_t key; uint8_t ms; SceGxmFragmentProgram *fp; } prog[PROGRAMS]; unsigned nprog;   /* vrw123d: ms the MSAA mode made for (0 none, 1 2X, 2 4X) */
    float *quad; uint16_t *index; int ready, failed;
} G;
static uint64_t frames, frame_us, no_target, no_clear, no_uniform, draws, draws3d, program_fail, program_full, proj_drawn, proj_lost;
static uint64_t env_drawn, env_lost;   /* vrw52 */
static uint64_t cast_drawn, cast_lost, proj_shadowed, proj_shadow_lost;   /* vrw55 */
static uint64_t spot_drawn, spot_lost, spot_shadowed, spot_clipped, spot_merged, spot_merged_lost, spot_merged_unlit;   /* vrw_spot_light */
/* glare: visibility counters (vrw_job.h VRW_VIS_*). The frame's block is given to GXM before its
 * first scene (VIS.on); a marked draw (vrw_cmd.vis) counts its samples that pass the depth and
 * stencil tests into its counter (GXM writes one part per GPU core: four on the Vita, VRW_VIS_PARTS)
 * and the test is switched off again before the next draw. */
static struct { int on; uint64_t frames, set_fail, draws, lost; } VIS;
static void vis_test(SceGxmContext *ctx, int k){
    if (k >= 0) {
        sceGxmSetFrontVisibilityTestIndex(ctx, (unsigned)k); sceGxmSetBackVisibilityTestIndex(ctx, (unsigned)k);
        sceGxmSetFrontVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT); sceGxmSetBackVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
        sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED); sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
        VIS.draws++;
    } else {
        sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED); sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
    }
}

/* GPU memory of the renderer (vrw_gxm_mem.c, logged there). The old helper rounded every block
 * up to 256 KB, LPDDR ones too: the sizes are asked as they were (the depth buffer in CDRAM,
 * 960x544x4 -> 2 MB; the quad 4 KB -> 256 KB). */
static vrwb_mem depth_mem, quad_mem;
static void *depth_base;   /* vrw88: the picture's depth memory (read as a texture by the foliage pass) */
/* vrw123d (diagnostic): MSAA on the picture, three phases of 300 frames: none, 2X, 4X (VRW MSAA; vrw122d: none / 4X,
 * the truck 16.83 -> 19.1 ms). In an MSAA phase the picture's scenes go into a 2X / 4X render target with its own
 * depth/stencil (2X: 960x1088 samples, 4X: 1920x1088); their colour surfaces (the picture or the screen) are the same
 * memory, downscaled by the GPU when a tile is stored (no resolve pass). ms_cur: the mode of the scene being drawn, its
 * fragment programs' too. The soft fog's depth map reads that depth. The last picture scene marks the phase in the
 * bottom-left corner for screenshots: no square none, one 2X, two 4X. */
#define VRW_MSAA_AB 2   /* vrw129: 4X always (chosen; vrw123d at the truck: none 16.85, 2X 17.2, 4X 19.2 ms); 0 off, 1 the none / 2X / 4X A/B */
static vrwb_mem depthm_mem[3];
static struct { int ok[3]; unsigned on, prev; SceGxmRenderTarget *rt[3]; SceGxmDepthStencilSurface ds[3]; SceGxmColorSurface cs; SceGxmTexture dt[3];
                uint64_t last, fn[3], fus[3], scenes[3]; } MS;
static unsigned ms_mark;
volatile int vrw_debug_msaa_off;   /* 2026-11-25: 1 = the picture without MSAA (the same path as vrw219 phase 1), read once a frame */
/* vrw125d: the flashlight's light map size A/B (core VRW_SPOT_LB_FULL 2): a frame is 0 without light-map draws (spot_lo),
 * 1 with them in a 240 x 136 target, 2 in a 960 x 544 one; the frame time by kind (VRW LBX), the picture's mark (a 32 x 32
 * block bottom left) on full-map frames */
static struct { uint64_t last, fn[3], fus[3]; unsigned prev; } LBX;
static unsigned ms_cur;

/* vrw28 step 1 (POSTFX_DRIVER_DESIGN_RU.md): the scene in its own target. SCENE is a colour
 * surface of the screen's size that the GPU also samples as a texture; a frame drawn through it
 * is the game's scene into SCENE, then SCENE copied into the screen slot (the passes of screen
 * effects will go between the two). VRW_SCENE_DIAG (build flag SHO_VRW_SCENE_DIAG=1, diagnostic):
 * every frame goes through SCENE, and every SCENE_CHECK_EVERY-th frame the same frame is also
 * drawn straight into a check surface and compared pixel by pixel with the slot (CPU, after the
 * GPU is drained), with the GPU time of both ways. Without the flag nothing here is made. */
#ifndef VRW_SCENE_DIAG
#define VRW_SCENE_DIAG 0
#endif
enum { SCENE_W = 960u, SCENE_H = 544u, SCENE_CHECK_EVERY = 300u, FX_TESTS = 5u };
static struct {
    vrwb_mem mem, check_mem, test_mem;
    SceGxmColorSurface cs, check_cs;
    SceGxmTexture tex;
    vrw_vtx *quad;                /* the copy's four vertices: clip-space corners, texture corners, white */
    int ready, check_ready;
    uint64_t frames, checks, check_fail, diff_px, diff_frames, via_us, direct_us, pass_frames;
    uint32_t last_diff, first_x, first_y, first_slot, first_check;
    /* vrw29 diagnostic: the effect self-tests (fx_test below), one per checked frame in turn */
    vrw_vtx *tquad;               /* a second quad: texture corners moved by half a picture texel */
    vrw_fx_param *tfx;            /* the tests' parameters */
    uint64_t truns[FX_TESTS], tbad[FX_TESTS], tfail[FX_TESTS]; uint32_t tmax[FX_TESTS], tfirst[FX_TESTS][4];
} SC;
/* vrw29: the effect targets, made when a pass first uses them (the size the core gave) */
static struct { vrwb_mem mem; SceGxmColorSurface cs; SceGxmTexture tex; SceGxmRenderTarget *rt; uint16_t w, h; int ready, failed;
                vrwb_mem dmem; SceGxmDepthStencilSurface ds; int ds_ready, ds_failed;
                int view_ready; } FT[VRW_FX_TARGETS_MAX];   /* F2: ds for a target with depth; view_ready: made, for the game thread (vrwb_fx_target_view) */
/* the viewport's corner: 0, 0, or a pass into a rectangle of a target (vrw_pass rx, ry) */
static float VOX, VOY;
static unsigned RCLIP[4], RCLIP_ON;   /* and its clip (x0, y0, x1, y1 inclusive): scene_state */
static uint64_t region_passes;
/* a4: a pass into a rectangle of a target begins its scene with GXM's valid region (the tiles from 0, 0 to the
 * rectangle's far corner, rounded up to 32): the tiles outside are neither loaded nor stored. The shadow cell is
 * 256 x 256 of a 1024 x 512 target (64 tiles of 512). VRW_REGION_VALID 0 off, 1 on, 2 A/B: frame / 300 even on,
 * odd off (VRW REGIONVR; the GPUAB line's frame= tells the phase of its target times) */
#ifndef VRW_REGION_VALID
#define VRW_REGION_VALID 0
#endif
static SceGxmValidRegion VREG; static int VREG_ON, VREG_T = -1;
static uint64_t vreg_us[2], vreg_n[2], vreg_fail;
/* vrw31: held frames (held_frame) */
static struct { vrw_vtx *quad[3]; unsigned next; int ok; uint64_t frames, copies, copy_fail, fail; } HOLD;
static uint64_t pass_frames, passes_drawn, pass_fail, picture_copies;
static void *gpu_memory(vrwb_mem *m, unsigned bytes, unsigned flags){
    bytes = (bytes + 0x3FFFFu) & ~0x3FFFFu;
    return vrwb_mem_alloc(m, "vrw_render", bytes, flags) ? m->base : NULL;
}

/* ---- the driver's neutral values (vrw_job.h) -> GXM ---- */
static SceGxmPrimitiveType gxm_prim(unsigned v){
    static const SceGxmPrimitiveType p[4] = { [VRW_PRIM_TRIANGLES] = SCE_GXM_PRIMITIVE_TRIANGLES, [VRW_PRIM_TRIANGLE_STRIP] = SCE_GXM_PRIMITIVE_TRIANGLE_STRIP,
                                              [VRW_PRIM_TRIANGLE_FAN] = SCE_GXM_PRIMITIVE_TRIANGLE_FAN, [VRW_PRIM_LINES] = SCE_GXM_PRIMITIVE_LINES };
    return v < 4u ? p[v] : SCE_GXM_PRIMITIVE_TRIANGLES;
}
static SceGxmStencilFunc gxm_cmp(unsigned v){
    static const SceGxmStencilFunc f[8] = { [VRW_CMP_NEVER] = SCE_GXM_STENCIL_FUNC_NEVER, [VRW_CMP_LESS] = SCE_GXM_STENCIL_FUNC_LESS,
                                            [VRW_CMP_EQUAL] = SCE_GXM_STENCIL_FUNC_EQUAL, [VRW_CMP_LESS_EQUAL] = SCE_GXM_STENCIL_FUNC_LESS_EQUAL,
                                            [VRW_CMP_GREATER] = SCE_GXM_STENCIL_FUNC_GREATER, [VRW_CMP_NOT_EQUAL] = SCE_GXM_STENCIL_FUNC_NOT_EQUAL,
                                            [VRW_CMP_GREATER_EQUAL] = SCE_GXM_STENCIL_FUNC_GREATER_EQUAL, [VRW_CMP_ALWAYS] = SCE_GXM_STENCIL_FUNC_ALWAYS };
    return v < 8u ? f[v] : SCE_GXM_STENCIL_FUNC_ALWAYS;   /* as the old table: an unknown function passes */
}
/* GXM's INCR / DECR saturate, INCR_WRAP / DECR_WRAP wrap (gxm.h) */
static SceGxmStencilOp gxm_stencil_op(unsigned v){
    static const SceGxmStencilOp o[8] = { [VRW_STENCIL_KEEP] = SCE_GXM_STENCIL_OP_KEEP, [VRW_STENCIL_ZERO] = SCE_GXM_STENCIL_OP_ZERO,
                                          [VRW_STENCIL_REPLACE] = SCE_GXM_STENCIL_OP_REPLACE, [VRW_STENCIL_INCR_SAT] = SCE_GXM_STENCIL_OP_INCR,
                                          [VRW_STENCIL_DECR_SAT] = SCE_GXM_STENCIL_OP_DECR, [VRW_STENCIL_INVERT] = SCE_GXM_STENCIL_OP_INVERT,
                                          [VRW_STENCIL_INCR_WRAP] = SCE_GXM_STENCIL_OP_INCR_WRAP, [VRW_STENCIL_DECR_WRAP] = SCE_GXM_STENCIL_OP_DECR_WRAP };
    return v < 8u ? o[v] : SCE_GXM_STENCIL_OP_KEEP;
}
/* blend factors and equations: an unknown value becomes ONE / ADD (as the old tables), first in
 * the driver's own terms, so that the program key below names exactly the program it makes */
static unsigned norm_factor(unsigned v){ return v <= VRW_BLEND_SRC_ALPHA_SATURATE ? v : VRW_BLEND_ONE; }
static unsigned norm_eq(unsigned v){ return v <= VRW_EQ_MAX ? v : VRW_EQ_ADD; }
static SceGxmBlendFactor gxm_factor(unsigned v){
    static const SceGxmBlendFactor f[11] = { [VRW_BLEND_ZERO] = SCE_GXM_BLEND_FACTOR_ZERO, [VRW_BLEND_ONE] = SCE_GXM_BLEND_FACTOR_ONE,
        [VRW_BLEND_SRC_COLOUR] = SCE_GXM_BLEND_FACTOR_SRC_COLOR, [VRW_BLEND_ONE_MINUS_SRC_COLOUR] = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
        [VRW_BLEND_SRC_ALPHA] = SCE_GXM_BLEND_FACTOR_SRC_ALPHA, [VRW_BLEND_ONE_MINUS_SRC_ALPHA] = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        [VRW_BLEND_DST_COLOUR] = SCE_GXM_BLEND_FACTOR_DST_COLOR, [VRW_BLEND_ONE_MINUS_DST_COLOUR] = SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
        [VRW_BLEND_DST_ALPHA] = SCE_GXM_BLEND_FACTOR_DST_ALPHA, [VRW_BLEND_ONE_MINUS_DST_ALPHA] = SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        [VRW_BLEND_SRC_ALPHA_SATURATE] = SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE };
    return f[norm_factor(v)];
}
static SceGxmBlendFunc gxm_eq(unsigned v){
    static const SceGxmBlendFunc e[5] = { [VRW_EQ_ADD] = SCE_GXM_BLEND_FUNC_ADD, [VRW_EQ_SUBTRACT] = SCE_GXM_BLEND_FUNC_SUBTRACT,
                                          [VRW_EQ_REVERSE_SUBTRACT] = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT, [VRW_EQ_MIN] = SCE_GXM_BLEND_FUNC_MIN,
                                          [VRW_EQ_MAX] = SCE_GXM_BLEND_FUNC_MAX };
    return e[norm_eq(v)];
}
/* colour write mask: the driver's R 1, G 2, B 4, A 8 -> GXM's A 1, R 2, G 4, B 8 */
static uint8_t gxm_mask(unsigned v){
    return (uint8_t)((v & VRW_MASK_R ? SCE_GXM_COLOR_MASK_R : 0) | (v & VRW_MASK_G ? SCE_GXM_COLOR_MASK_G : 0) |
                     (v & VRW_MASK_B ? SCE_GXM_COLOR_MASK_B : 0) | (v & VRW_MASK_A ? SCE_GXM_COLOR_MASK_A : 0));
}
_Static_assert(VRW_BLEND_SRC_ALPHA_SATURATE < 16 && VRW_EQ_MAX < 16 && VRW_MASK_ALL < 16, "the program key gives these 4 bits each");

/* the vertex shaders: 2D (already in clip space) and 3D (clip rows and a material colour) */
static const char vs2[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0)"
    "{ oPos = float4(aPos, 1); vCol = aCol; vUv = aUv; }";
/* the fog factor of a 3D vertex: 1 at the fog plane and nearer, 0 at the far plane (its view
 * depth is the clip w of a perspective camera); 1 when the draw has no fog (uFog.z 0) */
#define VRW_FOG " vFog = uFog.z > 0.5 ? saturate((uFog.x - oPos.w) * uFog.y) : 1.0;"
/* vrw144: the skinned vertex and its normal: the weighted sum of the bone rows first, then one transform
 * (the same sum as weighting the eight transformed results; written out because psp2cgc kept the
 * eight-bone loop as a loop: uBone indexed by the counter, read from memory every iteration, 16 reads
 * and ~176 instructions a vertex; written out: no loop, the bones from registers) */
#define VRW_SKIN_QN \
    "  float4 r0 = aW0.x * uBone[0] + aW0.y * uBone[3] + aW0.z * uBone[6] + aW0.w * uBone[9] + aW1.x * uBone[12] + aW1.y * uBone[15] + aW1.z * uBone[18] + aW1.w * uBone[21];" \
    "  float4 r1 = aW0.x * uBone[1] + aW0.y * uBone[4] + aW0.z * uBone[7] + aW0.w * uBone[10] + aW1.x * uBone[13] + aW1.y * uBone[16] + aW1.z * uBone[19] + aW1.w * uBone[22];" \
    "  float4 r2 = aW0.x * uBone[2] + aW0.y * uBone[5] + aW0.z * uBone[8] + aW0.w * uBone[11] + aW1.x * uBone[14] + aW1.y * uBone[17] + aW1.z * uBone[20] + aW1.w * uBone[23];" \
    "  q = float3(dot(r0, p), dot(r1, p), dot(r2, p)); N = float3(dot(r0.xyz, aNrm), dot(r1.xyz, aNrm), dot(r2.xyz, aNrm));"
/* vrw52: the texture coordinates of a 3D vertex through the draw's transform (two rows over (u, v, 1);
 * the identity when the draw has none) */
#define VRW_UV " vUv = float2(dot(uUv[0].xyz, float3(aUv, 1.0)), dot(uUv[1].xyz, float3(aUv, 1.0)));"
static const char vs3[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, uniform float4 uClip[4], uniform float4 uMat, uniform float4 uFog, uniform float4 uUv[2],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); oPos = float4(dot(uClip[0], p), dot(uClip[1], p), dot(uClip[2], p), dot(uClip[3], p)); vCol = aCol * uMat;" VRW_UV VRW_FOG " }";
/* the skinned 3D vertex shader: the vertex moved by its bones (weights of bones 0..7), then the
 * clip transform; bone k is three columns in uBone[3k..3k+2] */
static const char vs4[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float4 aW0, float4 aW1, uniform float4 uClip[4], uniform float4 uMat, uniform float4 uBone[24], uniform float4 uFog, uniform float4 uUv[2],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0);"
    "  float w[8] = { aW0.x, aW0.y, aW0.z, aW0.w, aW1.x, aW1.y, aW1.z, aW1.w };"
    "  for (int k = 0; k < 8; k++) q += w[k] * float3(dot(uBone[3 * k], p), dot(uBone[3 * k + 1], p), dot(uBone[3 * k + 2], p));"
    "  float4 s = float4(q, 1); oPos = float4(dot(uClip[0], s), dot(uClip[1], s), dot(uClip[2], s), dot(uClip[3], s)); vCol = aCol * uMat;" VRW_UV VRW_FOG " }";
/* (vrw21: the loop stops at the set's light count, uLight[16].w: the rest added zero) */
/* the lit 3D vertex programs (the game's lighting, per vertex, in world space; its material
 * setup 089671D0): ambient light x the material's ambient factor (uSurf.x) + the vertex colour
 * when prelit (uSurf.z) + the four lights' colour x max(N.L, 0) x fading x spot cone x the
 * diffuse factor (uSurf.y); the two factors tinted by uMat (the material colour when the
 * geometry modulates, else white), the vertex colour not; clamped to 1; alpha = the vertex
 * alpha when prelit, x uMat's. A light:
 * uLight[4i] position (w 1) or the direction to it (w 0), [4i+1] colour, w = the spot's cosine
 * cut (-2: none), [4i+2] k0 k1 k2 exponent, [4i+3] the spot's axis; uLight[16] ambient. uWorld:
 * the world matrix's columns 0-2. */
/* vrw52: split in three (the world position and normal, the lights' sum d) for the environment
 * map's programs; the lit programs' text is the same as before but for VRW_UV */
#define VRW_WORLD_N \
    " float3 wp = float3(dot(uWorld[0], P), dot(uWorld[1], P), dot(uWorld[2], P));" \
    " float3 n = float3(dot(uWorld[0].xyz, N), dot(uWorld[1].xyz, N), dot(uWorld[2].xyz, N)); float nn = dot(n, n); n = nn > 0.0 ? n * rsqrt(nn) : n;"
#define VRW_LIGHT_SUM \
    " for (int i = 0; i < 4; i++) { if (float(i) >= uLight[16].w) break; float4 pd = uLight[4 * i]; float4 lc = uLight[4 * i + 1]; float4 at = uLight[4 * i + 2]; float3 ax = uLight[4 * i + 3].xyz;" \
    "  float3 v = pd.xyz - wp * pd.w; float dist = length(v); float3 l = v / max(dist, 0.0001);" \
    "  float k = pd.w > 0.5 ? 1.0 / max(at.x + at.y * dist + at.z * dist * dist, 0.0001) : 1.0;" \
    "  float s = dot(-l, ax); float spot = lc.w > -1.5 ? (s >= lc.w ? pow(max(s, 0.0001), at.w) : 0.0) : 1.0;" \
    "  d += lc.rgb * (max(dot(n, l), 0.0) * k * spot); }"
#define VRW_LIGHTING VRW_WORLD_N \
    " float3 c = uSurf.z * aCol.rgb + uLight[16].rgb * (uSurf.x * uMat.rgb); float3 d = float3(0, 0, 0);" VRW_LIGHT_SUM \
    " c += d * (uSurf.y * uMat.rgb); vCol = float4(saturate(c), (uSurf.z > 0.5 ? aCol.a : 1.0) * uMat.a);" VRW_UV
#define VRW_LIT_UNIFORMS " uniform float4 uClip[4], uniform float4 uMat, uniform float4 uWorld[3], uniform float4 uSurf, uniform float4 uLight[17], uniform float4 uFog, uniform float4 uUv[2],"
static const char vs5[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm," VRW_LIT_UNIFORMS
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG " }";
static const char vs6[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0, float4 aW1," VRW_LIT_UNIFORMS " uniform float4 uBone[24],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG " }";
/* vrw32: a projected light (vrw_light_project; uProj: vrw_job.h VRW_PROJ_FLOATS). The position the
 * same as the lit programs' (the same depth); the light of two point lights (N.L, fading), the
 * texture coordinates (s, t, -, q) from the world position; vrw55: alpha = N.L to the first light (1
 * without a normal), for the shadow's bias (fs_proj leaves it out) */
#define VRW_PROJ_LIGHT \
    " float3 wp = float3(dot(uWorld[0], P), dot(uWorld[1], P), dot(uWorld[2], P)); float4 W = float4(wp, 1);" \
    " float3 n = float3(dot(uWorld[0].xyz, N), dot(uWorld[1].xyz, N), dot(uWorld[2].xyz, N)); float nn = dot(n, n); n = nn > 0.0 ? n * rsqrt(nn) : n;" \
    " vTex = float4(dot(uProj[0], W), dot(uProj[1], W), 0, dot(uProj[3], W)); float3 d = float3(0, 0, 0);" \
    " for (int i = 0; i < 2; i++) { if (float(i) >= uProj[10].w) break; float3 v = uProj[4 + 3 * i].xyz - wp; float dist = length(v); float3 l = v / max(dist, 0.0001);" \
    "  float4 at = uProj[6 + 3 * i]; d += uProj[5 + 3 * i].rgb * ((nn > 0.0 ? max(dot(n, l), 0.0) : 1.0) / max(at.x + at.y * dist + at.z * dist * dist, 0.0001)); }" \
    " float3 l0 = uProj[4].xyz - wp; vCol = float4(saturate(d), nn > 0.0 ? saturate(dot(n, l0) * rsqrt(max(dot(l0, l0), 0.000001))) : 1.0);"
static const char vs7[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uProj[11],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float4 vTex : TEXCOORD0)"
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_PROJ_LIGHT " }";
static const char vs8[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0, float4 aW1, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uProj[11],"
    " uniform float4 uBone[24], out float4 oPos : POSITION, out float4 vCol : COLOR0, out float4 vTex : TEXCOORD0)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_PROJ_LIGHT " }";
/* vrw52: an environment-map pass (vrw_driver.h vrw_env_pass; uEnv: vrw_job.h VRW_MFX_FLOATS). The
 * position as the lit programs'; the texture coordinates from the unit normal in the model's space
 * (s = dot(uEnv[0], (n, 1)), t = dot(uEnv[1], (n, 1))); the colour coef + diffuse x the lights' sum
 * (the lit programs' loop; a draw that is not lit gets a set without lights), grey, alpha 1 */
#define VRW_ENV \
    " float mm = dot(N, N); float4 M4 = float4(mm > 0.0 ? N * rsqrt(mm) : N, 1.0);" \
    " vUv = float2(dot(uEnv[0], M4), dot(uEnv[1], M4));" VRW_WORLD_N \
    " float3 d = float3(0, 0, 0);" VRW_LIGHT_SUM \
    " vCol = float4(saturate(uEnv[2].x + uEnv[2].y * d), 1.0);"
#define VRW_ENV_UNIFORMS " uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uLight[17], uniform float4 uEnv[3], uniform float4 uFog,"
static const char vs9[] =
    "void main(float3 aPos, float3 aNrm," VRW_ENV_UNIFORMS
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_ENV VRW_FOG " }";
static const char vs10[] =
    "void main(float3 aPos, float3 aNrm, float4 aW0, float4 aW1," VRW_ENV_UNIFORMS " uniform float4 uBone[24],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_ENV VRW_FOG " }";
static const char fs_proj[] =
    "float4 main(float4 vCol : COLOR0, float4 vTex : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uK) : COLOR"
    "{ float q = vTex.w; float4 t = q > 0.0 ? tex2D(tex, vTex.xy / q) : float4(0, 0, 0, 0); return float4(t.rgb * vCol.rgb * uK.rgb, 1); }";
/* vrw55: a light view's caster (vrw_light_view_begin, vrw_cmd.caster): the position as the 3D
 * programs' (uClip: the light's view x projection), the distance along the light's axis (its clip
 * w) x depth_k (uDk.x) for the fragment, which writes it in 16 bits: R the high byte, G the low */
static const char vs11[] =
    "void main(float3 aPos, float2 aUv, uniform float4 uClip[4], uniform float4 uDk, out float4 oPos : POSITION, out float vD : TEXCOORD0, out float2 vUv : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); oPos = float4(dot(uClip[0], p), dot(uClip[1], p), dot(uClip[2], p), dot(uClip[3], p)); vD = oPos.w * uDk.x; vUv = aUv; }";
static const char vs12[] =
    "void main(float3 aPos, float2 aUv, float4 aW0, float4 aW1, uniform float4 uClip[4], uniform float4 uDk, uniform float4 uBone[24],"
    " out float4 oPos : POSITION, out float vD : TEXCOORD0, out float2 vUv : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0);"
    "  float w[8] = { aW0.x, aW0.y, aW0.z, aW0.w, aW1.x, aW1.y, aW1.z, aW1.w };"
    "  for (int k = 0; k < 8; k++) q += w[k] * float3(dot(uBone[3 * k], p), dot(uBone[3 * k + 1], p), dot(uBone[3 * k + 2], p));"
    "  float4 s = float4(q, 1); oPos = float4(dot(uClip[0], s), dot(uClip[1], s), dot(uClip[2], s), dot(uClip[3], s)); vD = oPos.w * uDk.x; vUv = aUv; }";
static const char fs_cast[] =
    "float4 main(float vD : TEXCOORD0) : COLOR { float h = saturate(vD) * 255.0; float hi = floor(h); return float4(hi / 255.0, h - hi, 0, 1); }";
/* vrw126: a cut-out caster (the game's shadow map draws its cut-outs with their alpha test): uAt.x the reference,
 * .y the material's alpha; "greater than" as the picture's test */
static const char fs_cast_at[] =
    "float4 main(float vD : TEXCOORD0, float2 vUv : TEXCOORD1, uniform sampler2D tex : TEXUNIT0, uniform float4 uAt) : COLOR"
    "{ if (floor(tex2D(tex, vUv).a * uAt.y * 255.0 + 0.5) <= uAt.x) discard;"
    "  float h = saturate(vD) * 255.0; float hi = floor(h); return float4(hi / 255.0, h - hi, 0, 1); }";
/* vrw55: a shadowed projected light (vrw_projected_light shadow_*; uSh: vrw_job.h VRW_PROJ_FLOATS 44..55):
 * as fs_proj, times the share of the 2 x 2 texels of the light view around s / q, t / q (kept inside
 * its rectangle) whose distance (R + G / 255) is not nearer than the fragment's: q x (uSh[1].x -
 * uSh[2].x x tan) - uSh[1].y, at most the view's far end 1; tan = tan of the angle between the
 * normal and the light (cos = vCol.a, at least 0.2) */
static const char fs_proj_sh[] =
    "float4 main(float4 vCol : COLOR0, float4 vTex : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform sampler2D sm : TEXUNIT1, uniform float4 uK, uniform float4 uSh[3]) : COLOR"
    "{ float q = vTex.w; if (q <= 0.0) return float4(0, 0, 0, 1);"
    "  float2 st = vTex.xy / q; float4 t = tex2D(tex, st); float2 o = uSh[1].zw;"
    "  float2 su = clamp(uSh[0].xy + saturate(st) * uSh[0].zw, uSh[0].xy + o, uSh[0].xy + uSh[0].zw - o);"
    "  float cs = max(vCol.a, 0.2); float d = min(q * (uSh[1].x - uSh[2].x * sqrt(1.0 - cs * cs) / cs) - uSh[1].y, 1.0);"
    "  float4 a = tex2D(sm, su - o), b = tex2D(sm, su + float2(o.x, -o.y)), c = tex2D(sm, su + float2(-o.x, o.y)), e = tex2D(sm, su + o);"
    "  float4 s = float4(a.r, b.r, c.r, e.r) + float4(a.g, b.g, c.g, e.g) * (1.0 / 255.0);"
    "  float sl = dot(step(float4(d, d, d, d), s), float4(0.25, 0.25, 0.25, 0.25));"
    "  return float4(t.rgb * vCol.rgb * uK.rgb * sl, 1); }";
/* a spot light (vrw_spot_light; uS: vrw_job.h VRW_SPOT_FLOATS). The position as the 3D programs'; the
 * world position and normal (uWorld), the texture coordinates and the fog factor go to the fragment
 * program, which lights per pixel */
#define VRW_SPOT_OUT \
    " vWp = float3(dot(uWorld[0], P), dot(uWorld[1], P), dot(uWorld[2], P));" \
    " vN = float3(dot(uWorld[0].xyz, N), dot(uWorld[1].xyz, N), dot(uWorld[2].xyz, N)); vUv = aUv;" VRW_FOG
#define VRW_SPOT_VOUT " out float4 oPos : POSITION, out float2 vUv : TEXCOORD0, out float3 vWp : TEXCOORD1, out float3 vN : TEXCOORD2, out float vFog : TEXCOORD3)"
static const char vs13[] =
    "void main(float3 aPos, float2 aUv, float3 aNrm, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uFog," VRW_SPOT_VOUT
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_SPOT_OUT " }";
static const char vs14[] =
    "void main(float3 aPos, float2 aUv, float3 aNrm, float4 aW0, float4 aW1, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uFog,"
    " uniform float4 uBone[24]," VRW_SPOT_VOUT
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_SPOT_OUT " }";
/* vrw126: the light map's receivers lit as the game lit its flashlight (08846B74; R6_flashlight_RU.md 4.4): two point
 * lights, one at the lamp and one 1.5 behind it along its axis, diffuse only, fading 1 / (k0 + k1 d + k2 d^2), summed per
 * vertex and clamped (the colour / 2 in it: the merged draw doubles it, the game's colour doubling); vT the pattern's
 * coordinates x the depth along the axis (u z, v z, z), vL.a the first light's N.L (the shadow's slope bias) */
#define VRW_SPOT_PSP \
    " float3 wp = float3(dot(uWorld[0], P), dot(uWorld[1], P), dot(uWorld[2], P));" \
    " float3 wn = float3(dot(uWorld[0].xyz, N), dot(uWorld[1].xyz, N), dot(uWorld[2].xyz, N)); float nn = dot(wn, wn);" \
    " wn = nn > 0.000001 ? wn * rsqrt(nn) : float3(0, 0, 0);" \
    " float3 r = wp - uS[0].xyz; float z = dot(r, uS[3].xyz);" \
    " float sx = dot(r, uS[1].xyz) * uS[0].w, sy = dot(r, uS[2].xyz) * uS[0].w;" \
    " vT = float4(0.5 * (z + sx), 0.5 * (z - sy), z, 0); vUv = aUv;" \
    " float3 d0 = -r, d1 = -r - 1.5 * uS[3].xyz; float q0 = dot(d0, d0), q1 = dot(d1, d1);" \
    " float i0 = rsqrt(max(q0, 0.000001)), i1 = rsqrt(max(q1, 0.000001));" \
    " float n0 = nn > 0.000001 ? saturate(dot(wn, d0) * i0) : 1.0, n1 = nn > 0.000001 ? saturate(dot(wn, d1) * i1) : 1.0;" \
    " float a0 = 1.0 / max(uS[5].x + uS[5].y * q0 * i0 + uS[5].z * q0, 0.0001), a1 = 1.0 / max(uS[5].x + uS[5].y * q1 * i1 + uS[5].z * q1, 0.0001);" \
    " vL = float4(saturate((n0 * a0 + n1 * a1) * 0.5 * uS[4].rgb), n0);"
#define VRW_SPOT_PSP_OUT " out float4 oPos : POSITION, out float2 vUv : TEXCOORD0, out float4 vT : TEXCOORD1, out float4 vL : TEXCOORD2)"
static const char vs13o[] =
    "void main(float3 aPos, float2 aUv, float3 aNrm, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uS[9]," VRW_SPOT_PSP_OUT
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_SPOT_PSP " }";
static const char vs14o[] =
    "void main(float3 aPos, float2 aUv, float3 aNrm, float4 aW0, float4 aW1, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uS[9],"
    " uniform float4 uBone[24]," VRW_SPOT_PSP_OUT
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_SPOT_PSP " }";
/* the spot light's fragment program, variant v: bit 0 the draw's texture, 1 the light's pattern, 2 its
 * shadow (the light view's distance in R + G / 255, 2 x 2 texels), 3 the draw's alpha test ("greater
 * than" uMat[1].x). The light: colour x pattern x N.L / (k0 + k1 d + k2 d^2) x lit share, times the
 * draw's texture x colour (uMat[0]) and its fog factor, added */
static void spot_source(char *s, unsigned size, unsigned v){
    snprintf(s, size,
             "float4 main(float2 vUv : TEXCOORD0, float3 vWp : TEXCOORD1, float3 vN : TEXCOORD2, float vFog : TEXCOORD3%s%s%s,"
             " uniform float4 uS[9], uniform float4 uMat[2]) : COLOR"
             "{ float3 r = vWp - uS[0].xyz; float z = dot(r, uS[3].xyz);"
             "  float2 st = float2(dot(r, uS[1].xyz), dot(r, uS[2].xyz)) * (uS[0].w / max(z, 0.0001));"
             "  if (z <= 0.0001 || z > uS[8].y || dot(st, st) > 1.0) return float4(0, 0, 0, 1);"   /* vrw260 (P2): the cone (as above) */
             "  float4 a = uMat[0]%s;%s float2 tc = float2(0.5 + 0.5 * st.x, 0.5 - 0.5 * st.y);"
             "  %s"
             "  float d = length(r); float3 l = -r / max(d, 0.0001); float nn = dot(vN, vN);"
             "  float ndl = nn > 0.0 ? saturate(dot(vN * rsqrt(max(nn, 0.000001)), l)) : 1.0;"
             "  float k = 1.0 / max(uS[5].x + uS[5].y * d + uS[5].z * d * d, 0.0001); float sl = 1.0;%s"
             "  return float4(a.rgb * uS[4].rgb * pc * (ndl * k * sl * vFog), 1); }",
             v & 1u ? ", uniform sampler2D tex : TEXUNIT0" : "",
             v & 2u ? ", uniform sampler2D pat : TEXUNIT1" : "",
             v & 4u ? ", uniform sampler2D sm : TEXUNIT2" : "",
             v & 1u ? " * tex2D(tex, vUv)" : "",
             v & 8u ? " if (floor(a.a * 255.0 + 0.5) <= uMat[1].x) discard;" : "",
             v & 2u ? "float3 pc = tex2D(pat, tc).rgb;"
                    : "float3 pc = saturate((1.0 - dot(st, st)) * 4.0) * float3(1, 1, 1);",
             v & 4u ? " float2 o = uS[6].zw; float2 su = clamp(uS[7].xy + saturate(tc) * uS[7].zw, uS[7].xy + o, uS[7].xy + uS[7].zw - o);"
                      " float cs = max(ndl, 0.2); float dd = min(z * (uS[6].x - uS[8].x * sqrt(1.0 - cs * cs) / cs) - uS[6].y, 1.0);"
                      " float4 s0 = tex2D(sm, su - o), s1 = tex2D(sm, su + float2(o.x, -o.y)), s2 = tex2D(sm, su + float2(-o.x, o.y)), s3 = tex2D(sm, su + o);"
                      " float4 sd = float4(s0.r, s1.r, s2.r, s3.r) + float4(s0.g, s1.g, s2.g, s3.g) * (1.0 / 255.0);"
                      " sl = dot(step(float4(dd, dd, dd, dd), sd), float4(0.25, 0.25, 0.25, 0.25));" : "");
}
/* vrw126: a receiver's light into the light map, as the game's (08846B74): the vertex light (vL, two point lights) x the
 * pattern (projected, its square: the cone) x the lit share; variant v: bit 0 its texture (for its alpha test), 1 the
 * pattern, 2 the shadow (2 x 2 texels weighted bilinearly: a soft edge), 3 its alpha test ("greater than" uMat[1].x).
 * vrw79-125d: N.L and the fading per pixel (heavier; the map was cut to 240 x 136 for it: the light smeared) */
static void spot_lo_source(char *s, unsigned size, unsigned v){
    snprintf(s, size,
             "float4 main(float2 vUv : TEXCOORD0, float4 vT : TEXCOORD1, float4 vL : TEXCOORD2%s%s%s,"
             " uniform float4 uS[9], uniform float4 uMat[2]) : COLOR"
             "{%s float z = vT.z; float2 tc = vT.xy / max(z, 0.0001);"
             "  if (z <= 0.0001 || z > uS[8].y || dot(tc - 0.5, tc - 0.5) > 0.25) return float4(0, 0, 0, 1);"   /* vrw260 (P2): the cone, as the PSP's lamp volume (stencil bit 7), not the pattern's square */
             "  %s float sl = 1.0;%s"
             "  return float4(pc * vL.rgb * sl, 1); }",
             v & 1u ? ", uniform sampler2D tex : TEXUNIT0" : "",
             v & 2u ? ", uniform sampler2D pat : TEXUNIT1" : "",
             v & 4u ? ", uniform sampler2D sm : TEXUNIT2" : "",
             v & 8u ? (v & 1u ? " if (floor(uMat[0].a * tex2D(tex, vUv).a * 255.0 + 0.5) <= uMat[1].x) discard;"
                              : " if (floor(uMat[0].a * 255.0 + 0.5) <= uMat[1].x) discard;") : "",
             v & 2u ? "float3 pc = tex2D(pat, tc).rgb;"
                    : "float2 st = float2(2.0 * tc.x - 1.0, 1.0 - 2.0 * tc.y); float3 pc = saturate((1.0 - dot(st, st)) * 4.0) * float3(1, 1, 1);",
             v & 4u ? " float2 o = uS[6].zw; float2 su = clamp(uS[7].xy + saturate(tc) * uS[7].zw, uS[7].xy + o, uS[7].xy + uS[7].zw - o);"
                      " float cs = max(vL.a, 0.2); float dd = min(z * (uS[6].x - uS[8].x * sqrt(1.0 - cs * cs) / cs) - uS[6].y, 1.0);"
                      " float2 e = 2.0 * o; float2 tp = su / e - 0.5; float2 f = frac(tp); float2 bc = (tp - f + 0.5) * e;"
                      " float4 s0 = tex2D(sm, bc), s1 = tex2D(sm, bc + float2(e.x, 0.0)), s2 = tex2D(sm, bc + float2(0.0, e.y)), s3 = tex2D(sm, bc + e);"
                      " float4 sd = float4(s0.r, s1.r, s2.r, s3.r) + float4(s0.g, s1.g, s2.g, s3.g) * (1.0 / 255.0);"
                      " float4 vv = step(float4(dd, dd, dd, dd), sd); sl = lerp(lerp(vv.x, vv.y, f.x), lerp(vv.z, vv.w, f.x), f.y);" : "");
}
/* a lit draw a spot light reaches (vrw_spot_light): the lit programs, and the spot light (uSpot = uS[0..7]) */
/* vrw78 (PowerVR's recommendations for SGX: every texture coordinate a varying, no dependent read): vL the
 * pattern's coordinates x the depth along the axis (u z, v z, z) for tex2Dproj, and from them the fragment's
 * exact distance; vS the shadow map's (the light view's rectangle in the target, x z) for tex2Dproj; vN the
 * normal in the light's axes (zero without one) for N.L per pixel */
/* vrw79: vP the draw's screen position x w (u w, v w, w) for tex2Dproj of the light map */
#define VRW_SPOT_V \
    " vP = float3(0.5 * (oPos.x + oPos.w), 0.5 * (oPos.w - oPos.y), oPos.w);"
static const char vs15[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm," VRW_LIT_UNIFORMS " uniform float4 uSpot[8],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1, out float3 vP : TEXCOORD2)"
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG "" VRW_SPOT_V " }";
static const char vs16[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0, float4 aW1," VRW_LIT_UNIFORMS " uniform float4 uBone[24], uniform float4 uSpot[8],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1, out float3 vP : TEXCOORD2)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG "" VRW_SPOT_V " }";
/* vrw193: the skinned programs for a draw whose vertices weigh bones 0-3 only (vrw_cmd.wslots 1..4; the mesh copy
 * checked every vertex): VRW_SKIN_QN's sums without the terms of bones 4-7, which are 0 x a finite bone (an unused
 * bone slot holds the identity), so the same rows; the weights of bones 4-7 (aW1) are not read and uBone holds bones
 * 0-3 (48 floats). Every pass of such a draw (its spot light, projected light, environment-map copies) takes the
 * 4-bone program of its kind, so their positions agree with each other as the 8-bone ones do (the depth-equal passes);
 * the light view's casters (their own depth) and the light map's receivers (their own depth) keep the 8-bone ones.
 * vs4q: the unlit skinned program in the same written-out form (vs4 kept the eight-bone loop). A/B:
 * ux0:data/sho_native/vrw_skin_old.txt "1" = the 8-bone programs for every draw (read once at boot, VRW SKINV). */
#define VRW_SKIN_R4 \
    "  float4 r0 = aW0.x * uBone[0] + aW0.y * uBone[3] + aW0.z * uBone[6] + aW0.w * uBone[9];" \
    "  float4 r1 = aW0.x * uBone[1] + aW0.y * uBone[4] + aW0.z * uBone[7] + aW0.w * uBone[10];" \
    "  float4 r2 = aW0.x * uBone[2] + aW0.y * uBone[5] + aW0.z * uBone[8] + aW0.w * uBone[11];"
#define VRW_SKIN_QN4 VRW_SKIN_R4 \
    "  q = float3(dot(r0, p), dot(r1, p), dot(r2, p)); N = float3(dot(r0.xyz, aNrm), dot(r1.xyz, aNrm), dot(r2.xyz, aNrm));"
static const char vs4q[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float4 aW0, uniform float4 uClip[4], uniform float4 uMat, uniform float4 uBone[12], uniform float4 uFog, uniform float4 uUv[2],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1);"
    VRW_SKIN_R4
    "  float3 q = float3(dot(r0, p), dot(r1, p), dot(r2, p));"
    "  float4 s = float4(q, 1); oPos = float4(dot(uClip[0], s), dot(uClip[1], s), dot(uClip[2], s), dot(uClip[3], s)); vCol = aCol * uMat;" VRW_UV VRW_FOG " }";
static const char vs6q[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0," VRW_LIT_UNIFORMS " uniform float4 uBone[12],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN4
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG " }";
static const char vs8q[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uProj[11],"
    " uniform float4 uBone[12], out float4 oPos : POSITION, out float4 vCol : COLOR0, out float4 vTex : TEXCOORD0)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN4
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_PROJ_LIGHT " }";
static const char vs10q[] =
    "void main(float3 aPos, float3 aNrm, float4 aW0," VRW_ENV_UNIFORMS " uniform float4 uBone[12],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN4
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_ENV VRW_FOG " }";
static const char vs14q[] =
    "void main(float3 aPos, float2 aUv, float3 aNrm, float4 aW0, uniform float4 uClip[4], uniform float4 uWorld[3], uniform float4 uFog,"
    " uniform float4 uBone[12]," VRW_SPOT_VOUT
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN4
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_SPOT_OUT " }";
static const char vs16q[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, float4 aW0," VRW_LIT_UNIFORMS " uniform float4 uBone[12], uniform float4 uSpot[8],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1, out float3 vP : TEXCOORD2)"
    "{ float4 p = float4(aPos, 1); float3 q = float3(0, 0, 0); float3 N = float3(0, 0, 0);"
    VRW_SKIN_QN4
    "  float4 P = float4(q, 1); oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P));" VRW_LIGHTING VRW_FOG "" VRW_SPOT_V " }";
/* vrw68: an unlit static draw a spot light reaches: the unlit program (vs3, the texture coordinates as they
 * are: draws with a transformed uv are not merged), and the world position and normal as vs15 */
static const char vs17[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, float3 aNrm, uniform float4 uClip[4], uniform float4 uMat, uniform float4 uWorld[3], uniform float4 uFog, uniform float4 uSpot[8],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1, out float3 vP : TEXCOORD2)"
    "{ float4 P = float4(aPos, 1); float3 N = aNrm;"
    "  oPos = float4(dot(uClip[0], P), dot(uClip[1], P), dot(uClip[2], P), dot(uClip[3], P)); vCol = aCol * uMat; vUv = aUv;" VRW_FOG "" VRW_SPOT_V " }";
/* its fragment program, variant v: the lit draw's colour (texture x vertex colour, alpha test "greater
 * than" uM[1].x), plus the spot light inside its cone (as spot_source: colour x pattern x N.L / fading x
 * lit share) x the texture x the draw's colour uM[0], then the fog */
static void lspot_source(char *s, unsigned size, unsigned v){
    /* vrw79: the light from the light map (one projected read, bilinear), times the texture, the draw's
     * colour uM[0] and the light's colour uS; bits 3, 4 (pattern, shadow) are the light map's now */
    snprintf(s, size,
             "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, float vFog : TEXCOORD1, float3 vP : TEXCOORD2%s, uniform sampler2D lb : TEXUNIT1%s,"
             " uniform float4 uS, uniform float4 uM[2]) : COLOR"
             "{ half4 t = %s; half4 c = (half4)vCol * t;%s"
             "  half3 L = (half3)tex2Dproj(lb, vP).rgb;"
             "  c.rgb += t.rgb * (half3)(uM[0].rgb * uS.rgb) * L;"
             "%s return (float4)c; }",
             v & 1u ? ", uniform sampler2D tex : TEXUNIT0" : "",
             v & 4u ? ", uniform float4 uFogCol" : "",
             v & 1u ? "(half4)tex2D(tex, vUv)" : "half4(1, 1, 1, 1)",
             v & 2u ? " if (floor(c.a * 255.0 + 0.5) <= uM[1].x) discard;" : "",
             v & 4u ? " c.rgb = lerp((half3)uFogCol.rgb, c.rgb, (half)vFog);" : "");
}
/* vrw78: the A/B's second set is the same program (vrw73's float / half comparison is over) */
static void lspot_source_h(char *s, unsigned size, unsigned v){ lspot_source(s, size, v); }
/* the fragment shaders. Variants: bit 0 textured, bit 1 alpha test, bits 2 / 3 the texture
 * repeated here along u / v (frac of that coordinate), bit 4 the test is "greater than" alone.
 * The alpha test keeps a fragment when its alpha (0..255) is below / equal to / above the
 * reference as uTest.xyz allow (RenderWare's eight functions are combinations of the three);
 * "greater than", the one the game uses nearly always, is a single compare (the general one is
 * about four times the instructions). */
static void fragment_source(char *s, unsigned size, unsigned v, int h){
    static const char *const uv[4] = { "vUv", "float2(frac(vUv.x), vUv.y)", "float2(vUv.x, frac(vUv.y))", "frac(vUv)" };
    char tex[64];
    snprintf(tex, sizeof tex, h ? " * (half4)tex2D(tex, %s)" : " * tex2D(tex, %s)", uv[v >> 2 & 3u]);
    snprintf(s, size,
             h ? "float4 main(float4 vCol : COLOR0%s%s%s) : COLOR { half4 c = (half4)vCol%s;%s%s return (float4)c; }"
               : "float4 main(float4 vCol : COLOR0%s%s%s) : COLOR { float4 c = vCol%s;%s%s return c; }",
             v & 1u ? ", float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0" : "",
             v & 2u ? ", uniform float4 uTest" : "",
             v & 32u ? ", float vFog : TEXCOORD1, uniform float4 uFogCol" : "",
             v & 1u ? tex : "",
             v & 16u ? " if (floor(c.a * 255.0 + 0.5) <= uTest.w) discard;" :
             v & 2u ? " float a = floor(c.a * 255.0 + 0.5);"
                      " float3 r = float3(a < uTest.w ? 1.0 : 0.0, a == uTest.w ? 1.0 : 0.0, a > uTest.w ? 1.0 : 0.0);"
                      " if (dot(r, uTest.xyz) < 0.5) discard;" : "",
             v & 32u ? (h ? " c.rgb = lerp((half3)uFogCol.rgb, c.rgb, (half)vFog);" : " c.rgb = lerp(uFogCol.rgb, c.rgb, vFog);") : "");
}

/* vrw29: the effect fragment programs (vrw_job.h VRW_FX_*): 0 LUT_RGB, 1 LUT_CHANNEL, 2 CONST
 * textured, 3 CONST untextured. A table entry is read at its texel's centre: index i of 0..255
 * at u = (i + 0.5) / 256. */
static const char *const fx_src[4] = {
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform sampler2D lut : TEXUNIT1, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ float4 s = tex2D(tex, vUv); float3 i = s.rgb * (255.0 / 256.0) + (0.5 / 256.0);"
    "  float4 c = float4(tex2D(lut, float2(i.r, 0.5)).r, tex2D(lut, float2(i.g, 0.5)).g, tex2D(lut, float2(i.b, 0.5)).b, s.a); return c * vCol * uK; }",
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform sampler2D lut : TEXUNIT1, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ float4 s = tex2D(tex, vUv); float i = dot(s.rgb, uSel.rgb) * (255.0 / 256.0) + (0.5 / 256.0); return tex2D(lut, float2(i, 0.5)) * vCol * uK; }",
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ return tex2D(tex, vUv) * vCol * uK + uSel * 0.0; }",
    "float4 main(float4 vCol : COLOR0, uniform float4 uK, uniform float4 uSel) : COLOR { return vCol * uK + uSel * 0.0; }",
};
/* A1 (A/B, vrw_draw.c vrw_a1_mask): the frame's phase in job->ab bits 8-10. Change 3 (bit 2): a
 * LUT_CHANNEL draw whose table is white with alpha = the index (the fog composite: the mask's red as
 * alpha) takes effect program 5, the same computed: no dependent read of the table. Each phase's GPU
 * time of its timed frames (scenes drained before and after, as VRW SCHED): VRW A1 */
#define A1_FX_RAMP 0x41u   /* a backend-only value of vrw_cmd.fx: effect program 5 */
static const char a1_ramp_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ float4 s = tex2D(tex, vUv); return float4(1.0, 1.0, 1.0, dot(s.rgb, uSel.rgb)) * vCol * uK; }";
static int a1_ramp_ok;
static uint64_t a1_ramp_draws;
/* vrw103: effect program 6, VRW_FX_NOISE: a hash of the whole texel u, v x 256 name (no texture read) */
static const char noise_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ float2 p = floor(vUv * 256.0); float3 q = frac(float3(p.x, p.y, p.x) * 0.1031); q += dot(q, q.yzx + 33.33);"
    "  float n = frac((q.x + q.y) * q.z); return float4(n, n, n, 1.0) * vCol * uK + uSel * 0.0; }";
static int noise_ok;
static uint64_t noise_draws;
/* vrw110: effect program 7, VRW_FX_FOG_SLICE: one depth slice of the fog mask over what the nearer ones left.
 * uSel: the slices before it, uK: those and this one (1 or 0 a channel); the result's alpha takes the picture from
 * min(1, sum before) to min(1, sum with this one) of the way to the fog colour */
static const char fog_slice_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uK, uniform float4 uSel) : COLOR"
    "{ return float4(vCol.rgb, saturate(dot(tex2D(tex, vUv).rgb, uK.rgb))) + uSel * 0.0; }";   /* vrw112: the slices' sum only (vrw111's two quads: sel 0) */
static int fog_slice_ok;
static uint64_t fog_slice_draws;
/* vrw114: the soft fog puff's program (vrw_cmd.fogsoft): the puff's texel x colour, faded by how far the scene (the last
 * frame's picture depth, made 128x80 after it: SF.dsm, window depth as R + G / 255) is behind the puff, both made linear
 * with the camera's near and far (uSoft = 1 / fade length, near, far); an alpha 0 texel adds nothing (the game's
 * "greater than 0" test, without a discard). The mask is 128x80: its pixel = the depth texel. */
static const char fogsoft_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, float4 wp : WPOS, uniform sampler2D tex : TEXUNIT0, uniform sampler2D dsm : TEXUNIT1, uniform float4 uSoft) : COLOR"
    "{ float4 c = vCol * tex2D(tex, vUv); float4 s = tex2D(dsm, wp.xy * float2(1.0 / 128.0, 1.0 / 80.0));"
    "  float nf = uSoft.y * uSoft.z, fn = uSoft.z - uSoft.y;"
    "  float ds = nf / max(uSoft.z - (s.r + s.g * (1.0 / 255.0)) * fn, 0.0001), dp = nf / max(uSoft.z - wp.z * fn, 0.0001);"
    "  return c * (saturate((ds - dp) * uSoft.x) * (c.a * 255.0 >= 0.5 ? 1.0 : 0.0)); }";
static struct { int ok, dsm_ok; SceGxmShaderPatcherId id; const SceGxmProgramParameter *u; SceGxmTexture dsm; uint64_t draws, passes, frames, unready; } SF;
static unsigned a1_mask_of(unsigned ph){ (void)ph; return 6u; }   /* vrw86: fixed (vrw_draw.c vrw_a1_mask) */
static int a1_is_ramp(const vrw_fx_param *p){
    static uint8_t r[256][4]; static int made;
    if (!made) { for (unsigned i = 0; i < 256u; i++) { r[i][0] = r[i][1] = r[i][2] = 255u; r[i][3] = (uint8_t)i; } made = 1; }
    return memcmp(p->lut, r, sizeof r) == 0;
}
static struct { unsigned phase; uint32_t frames, timed; uint64_t us, pic_us, ramp0; } A1B;
static void a1_sample(unsigned ph, int timed, uint64_t us, uint64_t pic_us){
    static const char *const name[5] = { "old", "cutout", "grain_swizzled", "fog_computed", "all" };
    if (ph != A1B.phase) {
        const double k = A1B.timed ? 1.0 / 1000.0 / (double)A1B.timed : 0.0;
        if (A1B.timed) fprintf(stderr, "VRW A1 phase=%u %s frames=%u timed=%u gpu_ms=%.3f picture_ms=%.3f rest_ms=%.3f ramp_draws=%llu ramp_ok=%d\n",
                               A1B.phase, A1B.phase < 5u ? name[A1B.phase] : "?", A1B.frames, A1B.timed, (double)A1B.us * k, (double)A1B.pic_us * k,
                               (double)(A1B.us - A1B.pic_us) * k, (unsigned long long)(a1_ramp_draws - A1B.ramp0), a1_ramp_ok);
        memset(&A1B, 0, sizeof A1B); A1B.phase = ph; A1B.ramp0 = a1_ramp_draws;
    }
    A1B.frames++;
    if (timed && A1B.frames > 20u) { A1B.timed++; A1B.us += us; A1B.pic_us += pic_us; }   /* the phase's first frames left out (new programs made) */
}
/* the effect program of a 2D draw: 1 + its index above, 0 = none */
static unsigned fx_index(const vrw_cmd *c){
    if (!c->is3d && c->fx == A1_FX_RAMP) return c->textured ? 5u : 0u;   /* A1 change 3 */
    if (!c->is3d && c->fx == VRW_FX_NOISE) return !c->textured ? 0u : noise_ok ? 6u : 3u;   /* vrw103 (no program: the image as it is) */
    if (!c->is3d && c->fx == VRW_FX_FOG_SLICE) return c->textured && fog_slice_ok ? 7u : 0u;   /* vrw110 (no program: the draw is dropped, counted) */
    if (c->is3d || c->fx == VRW_FX_NONE || c->fx >= VRW_FX_KINDS) return 0;
    if (c->fx == VRW_FX_LUT_RGB) return c->textured ? 1u : 0u;
    if (c->fx == VRW_FX_LUT_CHANNEL) return c->textured ? 2u : 0u;
    return c->textured ? 3u : 4u;
}

/* vrw193: the 4-bone skinned programs (vs4q ...; the comment there) by the kind of draw: unlit, lit, lit with a spot
 * light, a spot light's receiver pass, an environment-map pass, a projected light's draw. All or none (Q4.ok): a draw's
 * passes never mix 4- and 8-bone programs. Q4.on: ok and not the A/B's old mode. Counters per report (VRW SKINV): the
 * skinned draws drawn by kind and program (8 / 4 bones), their indices, and the skinned draws by weight slots in use. */
enum { Q4_S, Q4_L, Q4_LS, Q4_SP, Q4_E, Q4_P, Q4_N };
static struct {
    int on, ok, old; SceGxmVertexProgram *vp[Q4_N]; const SceGxmProgram *prog[Q4_N];
    struct { const SceGxmProgramParameter *clip, *mat, *world, *surf, *light, *fog, *uv, *bone, *spot, *env, *proj; } u[Q4_N];
    uint64_t draws[Q4_N][2], idx[Q4_N][2], ws[9], frames0;
} Q4;
/* one 4-bone vertex program: its attributes by name (the skinned vertex's fields; aW0 = the weights of bones 0-3) */
static int q4_make(SceGxmShaderPatcher *patcher, unsigned k, const char *name, const char *src, const char *const *an, unsigned na){
    SceGxmProgram *p = vrwp_compile(name, src, 0);
    if (!p) { fprintf(stderr, "VRW SKINV program %s refused (compile)\n", name); return 0; }
    SceGxmVertexAttribute at[6];
    for (unsigned i = 0; i < na && i < 6u; i++) {
        const SceGxmProgramParameter *a = sceGxmProgramFindParameterByName(p, an[i]);
        if (!a) { fprintf(stderr, "VRW SKINV program %s without %s\n", name, an[i]); return 0; }
        unsigned short off = (unsigned short)offsetof(vrw_msvtx, x); unsigned char n = 3;
        SceGxmAttributeFormat fmt = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        if (!strcmp(an[i], "aUv")) { off = (unsigned short)offsetof(vrw_msvtx, u); n = 2; }
        else if (!strcmp(an[i], "aCol")) { off = (unsigned short)offsetof(vrw_msvtx, rgba); fmt = SCE_GXM_ATTRIBUTE_FORMAT_U8N; n = 4; }
        else if (!strcmp(an[i], "aNrm")) off = (unsigned short)offsetof(vrw_msvtx, n);
        else if (!strcmp(an[i], "aW0")) { off = (unsigned short)offsetof(vrw_msvtx, w); n = 4; }
        const SceGxmVertexAttribute x = { 0, off, fmt, n, (unsigned short)sceGxmProgramParameterGetResourceIndex(a) };
        at[i] = x;
    }
    static const char *const un[11] = { "uClip", "uMat", "uWorld", "uSurf", "uLight", "uFog", "uUv", "uBone", "uSpot", "uEnv", "uProj" };
    const SceGxmProgramParameter *u[11];
    for (unsigned i = 0; i < 11u; i++) u[i] = sceGxmProgramFindParameterByName(p, un[i]);
    /* the uniforms each kind sets (as the 8-bone program's checks; uSpot optional there too) */
    static const uint16_t need[Q4_N] = { 1u | 2u | 32u | 64u | 128u, 1u | 2u | 4u | 8u | 16u | 32u | 64u | 128u, 1u | 2u | 4u | 8u | 16u | 32u | 64u | 128u,
                                         1u | 4u | 32u | 128u, 1u | 4u | 16u | 32u | 128u | 512u, 1u | 4u | 128u | 1024u };
    for (unsigned i = 0; i < 11u; i++) if ((need[k] >> i & 1u) && !u[i]) { fprintf(stderr, "VRW SKINV program %s without %s\n", name, un[i]); return 0; }
    Q4.u[k].clip = u[0]; Q4.u[k].mat = u[1]; Q4.u[k].world = u[2]; Q4.u[k].surf = u[3]; Q4.u[k].light = u[4]; Q4.u[k].fog = u[5];
    Q4.u[k].uv = u[6]; Q4.u[k].bone = u[7]; Q4.u[k].spot = u[8]; Q4.u[k].env = u[9]; Q4.u[k].proj = u[10];
    SceGxmShaderPatcherId id;
    const SceGxmVertexStream st = { (unsigned short)sizeof(vrw_msvtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherRegisterProgram(patcher, p, &id) < 0 || sceGxmShaderPatcherCreateVertexProgram(patcher, id, at, na, &st, 1, &Q4.vp[k]) < 0) {
        fprintf(stderr, "VRW SKINV program %s refused (patcher)\n", name); return 0;
    }
    Q4.prog[k] = p;
    return 1;
}
static int inv_on(void);   /* vrw206 (replay) */
static void q4_init(SceGxmShaderPatcher *patcher){
    FILE *f = fopen("ux0:data/sho_native/vrw_skin_old.txt", "rb"); char ch = 0;
    if (f) { if (fread(&ch, 1, 1, f) != 1) ch = 0; fclose(f); }
    Q4.old = ch == '1';
    if (!Q4.old) {
        static const char *const a_s[4] = { "aPos", "aUv", "aCol", "aW0" }, *const a_l[5] = { "aPos", "aUv", "aCol", "aNrm", "aW0" },
                          *const a_sp[4] = { "aPos", "aUv", "aNrm", "aW0" }, *const a_e[3] = { "aPos", "aNrm", "aW0" };
        Q4.ok = q4_make(patcher, Q4_S, "vrw_skin4_v.cg", vs4q, a_s, 4u) && q4_make(patcher, Q4_L, "vrw_skin4_lit_v.cg", vs6q, a_l, 5u)
             && q4_make(patcher, Q4_LS, "vrw_lspot_skin4_v.cg", vs16q, a_l, 5u) && q4_make(patcher, Q4_SP, "vrw_spot_skin4_v.cg", vs14q, a_sp, 4u)
             && q4_make(patcher, Q4_E, "vrw_env_skin4_v.cg", vs10q, a_e, 3u) && q4_make(patcher, Q4_P, "vrw_proj_skin4_v.cg", vs8q, a_e, 3u);
    }
    Q4.on = Q4.ok && !Q4.old;
    fprintf(stderr, "VRW SKINV mode=%s ok=%d (ux0:data/sho_native/vrw_skin_old.txt 1 = old: 8 bones always)\n", Q4.on ? "4bone_when_unused" : "old_8bone", Q4.ok);
}

static int init(void){
    static const char vs[] = "void main(float2 aPos, out float4 p : POSITION){ p = float4(aPos, 0, 1); }";
    static const char fs[] = "float4 main(uniform float4 uColour) : COLOR0 { return uColour; }";
    SceGxmProgram *v = vrwp_compile("vrw_clear_v.cg", vs, 0), *f = vrwp_compile("vrw_clear_f.cg", fs, 1);
    if (!v || !f) return 0;
    const SceGxmProgramParameter *a = sceGxmProgramFindParameterByName(v, "aPos");
    G.u_colour = sceGxmProgramFindParameterByName(f, "uColour");
    if (!a || !G.u_colour) return 0;
    SceGxmShaderPatcher *patcher = vrwp_patcher();
    SceGxmShaderPatcherId vi, fi;
    if (sceGxmShaderPatcherRegisterProgram(patcher, v, &vi) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, f, &fi) < 0) return 0;
    const SceGxmVertexAttribute at = { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a) };
    const SceGxmVertexStream st = { 8, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vi, &at, 1, &st, 1, &G.vp) < 0) return 0;
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, fi, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, v, &G.fp) < 0) return 0;
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, fi, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_2X, NULL, v, &G.fpm[1]) < 0) G.fpm[1] = NULL;   /* vrw123d */
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, fi, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_4X, NULL, v, &G.fpm[2]) < 0) G.fpm[2] = NULL;

    /* the 2D programs */
    SceGxmProgram *v2 = vrwp_compile("vrw_2d_v.cg", vs2, 0);
    if (!v2) return 0;
    const SceGxmProgramParameter *pp = sceGxmProgramFindParameterByName(v2, "aPos"), *pu = sceGxmProgramFindParameterByName(v2, "aUv"),
                                 *pc = sceGxmProgramFindParameterByName(v2, "aCol");
    if (!pp || !pu || !pc) return 0;
    SceGxmShaderPatcherId v2i;
    if (sceGxmShaderPatcherRegisterProgram(patcher, v2, &v2i) < 0) return 0;
    const SceGxmVertexAttribute at2[3] = {
        { 0, (unsigned short)offsetof(vrw_vtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(pp) },
        { 0, (unsigned short)offsetof(vrw_vtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(pu) },
        { 0, (unsigned short)offsetof(vrw_vtx, rgba), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(pc) },
    };
    const SceGxmVertexStream st2 = { (unsigned short)sizeof(vrw_vtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, v2i, at2, 3, &st2, 1, &G.vp2) < 0) return 0;
    G.v2 = v2;
    static char src[64][768], names[64][16];
    for (unsigned k = 0; k < 64u; k++) {
        if ((k & 12u) && !(k & 1u)) continue;   /* repeating needs a texture */
        if ((k & 16u) && !(k & 2u)) continue;   /* "greater than" is an alpha test */
        fragment_source(src[k], sizeof src[k], k, 0);
        snprintf(names[k], sizeof names[k], "vrw_f%u.cg", k);
        SceGxmProgram *p = vrwp_compile(names[k], src[k], 1);
        if (!p || sceGxmShaderPatcherRegisterProgram(patcher, p, &G.fid[k]) < 0) return 0;
        G.u_test[k] = k & 2u ? sceGxmProgramFindParameterByName(p, "uTest") : NULL;
        if ((k & 2u) && !G.u_test[k]) return 0;
        G.u_fogcol[k] = k & 32u ? sceGxmProgramFindParameterByName(p, "uFogCol") : NULL;
        if ((k & 32u) && !G.u_fogcol[k]) return 0;
    }
    /* vrw70: the half-precision set (not fatal: without it the A/B phases draw the same programs) */
    static char srch[64][800], namesh[64][16];
    G.half_ok = 1;
    for (unsigned k = 0; k < 64u && G.half_ok; k++) {
        if ((k & 12u) && !(k & 1u)) continue;
        if ((k & 16u) && !(k & 2u)) continue;
        fragment_source(srch[k], sizeof srch[k], k, 1);
        snprintf(namesh[k], sizeof namesh[k], "vrw_fh%u.cg", k);
        SceGxmProgram *p = vrwp_compile(namesh[k], srch[k], 1);
        if (!p || sceGxmShaderPatcherRegisterProgram(patcher, p, &G.fidh[k]) < 0) { G.half_ok = 0; break; }
        G.u_testh[k] = k & 2u ? sceGxmProgramFindParameterByName(p, "uTest") : NULL;
        G.u_fogcolh[k] = k & 32u ? sceGxmProgramFindParameterByName(p, "uFogCol") : NULL;
        if (((k & 2u) && !G.u_testh[k]) || ((k & 32u) && !G.u_fogcolh[k])) G.half_ok = 0;
    }
    fprintf(stderr, "VRW RENDER half_ok=%d\n", G.half_ok);
    /* vrw29: the effect fragment programs (2D vertex program) */
    for (unsigned k = 0; k < 4u; k++) {
        static const char *const xn[4] = { "vrw_fx_lut.cg", "vrw_fx_chan.cg", "vrw_fx_k.cg", "vrw_fx_k0.cg" };
        SceGxmProgram *p = vrwp_compile(xn[k], fx_src[k], 1);
        if (!p || sceGxmShaderPatcherRegisterProgram(patcher, p, &G.xid[k]) < 0) return 0;
        G.x_k[k] = sceGxmProgramFindParameterByName(p, "uK"); G.x_sel[k] = sceGxmProgramFindParameterByName(p, "uSel");   /* uSel: NULL when the compiler dropped it */
        if (!G.x_k[k]) return 0;
    }
    /* A1 change 3: effect program 5, LUT_CHANNEL's white-alpha table computed (optional: refused = never used) */
    {
        SceGxmProgram *p = vrwp_compile("vrw_fx_a1ramp.cg", a1_ramp_src, 1);
        if (p && sceGxmShaderPatcherRegisterProgram(patcher, p, &G.xid[4]) >= 0) {
            G.x_k[4] = sceGxmProgramFindParameterByName(p, "uK"); G.x_sel[4] = sceGxmProgramFindParameterByName(p, "uSel");
            a1_ramp_ok = G.x_k[4] && G.x_sel[4];
        }
        fprintf(stderr, "VRW A1 ramp_ok=%d\n", a1_ramp_ok);
    }
    {   /* vrw103: effect program 6, the noise (optional: refused = the image drawn as it is) */
        SceGxmProgram *p = vrwp_compile("vrw_fx_noise.cg", noise_src, 1);
        if (p && sceGxmShaderPatcherRegisterProgram(patcher, p, &G.xid[5]) >= 0) {
            G.x_k[5] = sceGxmProgramFindParameterByName(p, "uK"); G.x_sel[5] = sceGxmProgramFindParameterByName(p, "uSel");
            noise_ok = G.x_k[5] != NULL;
        }
        fprintf(stderr, "VRW FX noise_ok=%d\n", noise_ok);
    }
    {   /* vrw110: effect program 7, the fog slice (optional: refused = the fog laid as one layer, fog_native.inc) */
        SceGxmProgram *p = vrwp_compile("vrw_fx_fogslice.cg", fog_slice_src, 1);
        if (p && sceGxmShaderPatcherRegisterProgram(patcher, p, &G.xid[6]) >= 0) {
            G.x_k[6] = sceGxmProgramFindParameterByName(p, "uK"); G.x_sel[6] = sceGxmProgramFindParameterByName(p, "uSel");
            fog_slice_ok = G.x_k[6] != NULL;   /* vrw112: uSel unused (dropped by the compiler) */
        }
        fprintf(stderr, "VRW FX fog_slice_ok=%d\n", fog_slice_ok);
    }
    {   /* vrw114: the soft fog puff's program (optional: refused = the puffs as before) */
        SceGxmProgram *p = vrwp_compile("vrw_fogsoft.cg", fogsoft_src, 1);
        if (p && sceGxmShaderPatcherRegisterProgram(patcher, p, &SF.id) >= 0) { SF.u = sceGxmProgramFindParameterByName(p, "uSoft"); SF.ok = SF.u != NULL; }
        fprintf(stderr, "VRW FOGSOFT program_ok=%d\n", SF.ok);
    }
    /* the 3D vertex program: the same vertex layout */
    SceGxmProgram *v3 = vrwp_compile("vrw_3d_v.cg", vs3, 0);
    if (!v3) return 0;
    const SceGxmProgramParameter *qp = sceGxmProgramFindParameterByName(v3, "aPos"), *qu = sceGxmProgramFindParameterByName(v3, "aUv"),
                                 *qc = sceGxmProgramFindParameterByName(v3, "aCol");
    G.u_clip = sceGxmProgramFindParameterByName(v3, "uClip"); G.u_mat = sceGxmProgramFindParameterByName(v3, "uMat"); G.u_fog = sceGxmProgramFindParameterByName(v3, "uFog");
    G.u_uv = sceGxmProgramFindParameterByName(v3, "uUv");
    if (!G.u_fog || !G.u_uv) return 0;
    if (!qp || !qu || !qc || !G.u_clip || !G.u_mat) return 0;
    SceGxmShaderPatcherId v3i;
    if (sceGxmShaderPatcherRegisterProgram(patcher, v3, &v3i) < 0) return 0;
    const SceGxmVertexAttribute at3[3] = {
        { 0, (unsigned short)offsetof(vrw_mvtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(qp) },
        { 0, (unsigned short)offsetof(vrw_mvtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(qu) },
        { 0, (unsigned short)offsetof(vrw_mvtx, rgba), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(qc) },
    };
    const SceGxmVertexStream st3 = { (unsigned short)sizeof(vrw_mvtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, v3i, at3, 3, &st3, 1, &G.vp3) < 0) return 0;
    G.v3 = v3;
    /* the skinned vertex program */
    SceGxmProgram *v4 = vrwp_compile("vrw_skin_v.cg", vs4, 0);
    if (!v4) return 0;
    const SceGxmProgramParameter *sp = sceGxmProgramFindParameterByName(v4, "aPos"), *su = sceGxmProgramFindParameterByName(v4, "aUv"),
                                 *sc = sceGxmProgramFindParameterByName(v4, "aCol"), *w0 = sceGxmProgramFindParameterByName(v4, "aW0"),
                                 *w1 = sceGxmProgramFindParameterByName(v4, "aW1");
    G.s_clip = sceGxmProgramFindParameterByName(v4, "uClip"); G.s_mat = sceGxmProgramFindParameterByName(v4, "uMat"); G.s_bone = sceGxmProgramFindParameterByName(v4, "uBone");
    G.s_fog = sceGxmProgramFindParameterByName(v4, "uFog"); G.s_uv = sceGxmProgramFindParameterByName(v4, "uUv");
    if (!G.s_fog || !G.s_uv) return 0;
    if (!sp || !su || !sc || !w0 || !w1 || !G.s_clip || !G.s_mat || !G.s_bone) return 0;
    SceGxmShaderPatcherId v4i;
    if (sceGxmShaderPatcherRegisterProgram(patcher, v4, &v4i) < 0) return 0;
    const SceGxmVertexAttribute at4[5] = {
        { 0, (unsigned short)offsetof(vrw_msvtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(sp) },
        { 0, (unsigned short)offsetof(vrw_msvtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(su) },
        { 0, (unsigned short)offsetof(vrw_msvtx, rgba), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(sc) },
        { 0, (unsigned short)offsetof(vrw_msvtx, w), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(w0) },
        { 0, (unsigned short)(offsetof(vrw_msvtx, w) + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(w1) },
    };
    const SceGxmVertexStream st4 = { (unsigned short)sizeof(vrw_msvtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, v4i, at4, 5, &st4, 1, &G.vp4) < 0) return 0;
    G.v4 = v4;
    /* the lit programs: the same vertices with their normals */
    for (unsigned sk = 0; sk < 2u; sk++) {
        SceGxmProgram *lv = vrwp_compile(sk ? "vrw_skin_lit_v.cg" : "vrw_3d_lit_v.cg", sk ? vs6 : vs5, 0);
        if (!lv) return 0;
        const SceGxmProgramParameter *a[6] = { sceGxmProgramFindParameterByName(lv, "aPos"), sceGxmProgramFindParameterByName(lv, "aUv"),
                                               sceGxmProgramFindParameterByName(lv, "aCol"), sceGxmProgramFindParameterByName(lv, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(lv, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(lv, "aW1") : NULL };
        G.lu[sk].clip = sceGxmProgramFindParameterByName(lv, "uClip"); G.lu[sk].mat = sceGxmProgramFindParameterByName(lv, "uMat");
        G.lu[sk].world = sceGxmProgramFindParameterByName(lv, "uWorld"); G.lu[sk].surf = sceGxmProgramFindParameterByName(lv, "uSurf");
        G.lu[sk].light = sceGxmProgramFindParameterByName(lv, "uLight"); G.lu[sk].bone = sk ? sceGxmProgramFindParameterByName(lv, "uBone") : NULL;
        G.lu[sk].fog = sceGxmProgramFindParameterByName(lv, "uFog"); G.lu[sk].uv = sceGxmProgramFindParameterByName(lv, "uUv");
        if (!G.lu[sk].fog || !G.lu[sk].uv) return 0;
        if (!a[0] || !a[1] || !a[2] || !a[3] || (sk && (!a[4] || !a[5] || !G.lu[sk].bone)) || !G.lu[sk].clip || !G.lu[sk].mat || !G.lu[sk].world || !G.lu[sk].surf || !G.lu[sk].light) return 0;
        SceGxmShaderPatcherId li;
        if (sceGxmShaderPatcherRegisterProgram(patcher, lv, &li) < 0) return 0;
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_u = sk ? (unsigned short)offsetof(vrw_msvtx, u) : (unsigned short)offsetof(vrw_mvtx, u);
        const unsigned short o_c = sk ? (unsigned short)offsetof(vrw_msvtx, rgba) : (unsigned short)offsetof(vrw_mvtx, rgba);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute la[6] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_c, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[2]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[3]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[4]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[5]) : 0) },
        };
        const SceGxmVertexStream ls = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, li, la, sk ? 6 : 4, &ls, 1, sk ? &G.vp6 : &G.vp5) < 0) return 0;
        if (sk) G.v6 = lv; else G.v5 = lv;
    }
    /* vrw52: the environment-map programs (not fatal: without them the environment-map passes are
     * skipped, counted) */
    G.env_ok = 1;
    for (unsigned sk = 0; sk < 2u && G.env_ok; sk++) {
        SceGxmProgram *ev = vrwp_compile(sk ? "vrw_env_skin_v.cg" : "vrw_env_v.cg", sk ? vs10 : vs9, 0);
        if (!ev) { G.env_ok = 0; break; }
        const SceGxmProgramParameter *a[4] = { sceGxmProgramFindParameterByName(ev, "aPos"), sceGxmProgramFindParameterByName(ev, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(ev, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(ev, "aW1") : NULL };
        G.eu[sk].clip = sceGxmProgramFindParameterByName(ev, "uClip"); G.eu[sk].world = sceGxmProgramFindParameterByName(ev, "uWorld");
        G.eu[sk].light = sceGxmProgramFindParameterByName(ev, "uLight"); G.eu[sk].env = sceGxmProgramFindParameterByName(ev, "uEnv");
        G.eu[sk].fog = sceGxmProgramFindParameterByName(ev, "uFog"); G.eu[sk].bone = sk ? sceGxmProgramFindParameterByName(ev, "uBone") : NULL;
        SceGxmShaderPatcherId ei;
        if (!a[0] || !a[1] || (sk && (!a[2] || !a[3] || !G.eu[sk].bone)) || !G.eu[sk].clip || !G.eu[sk].world || !G.eu[sk].light || !G.eu[sk].env
            || !G.eu[sk].fog || sceGxmShaderPatcherRegisterProgram(patcher, ev, &ei) < 0) { G.env_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute ea[4] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[2]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[3]) : 0) },
        };
        const SceGxmVertexStream es = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, ei, ea, sk ? 4 : 2, &es, 1, &G.vpe[sk]) < 0) { G.env_ok = 0; break; }
        G.ve[sk] = ev;
    }
    fprintf(stderr, "VRW RENDER environment_map=%d\n", G.env_ok);
    /* vrw32: the projected light (not fatal: without it vrw_light_project's draws are skipped) */
    G.proj_ok = 1;
    for (unsigned sk = 0; sk < 2u && G.proj_ok; sk++) {
        SceGxmProgram *pv = vrwp_compile(sk ? "vrw_proj_skin_v.cg" : "vrw_proj_v.cg", sk ? vs8 : vs7, 0);
        if (!pv) { G.proj_ok = 0; break; }
        const SceGxmProgramParameter *a[4] = { sceGxmProgramFindParameterByName(pv, "aPos"), sceGxmProgramFindParameterByName(pv, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(pv, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(pv, "aW1") : NULL };
        G.pu[sk].clip = sceGxmProgramFindParameterByName(pv, "uClip"); G.pu[sk].world = sceGxmProgramFindParameterByName(pv, "uWorld");
        G.pu[sk].proj = sceGxmProgramFindParameterByName(pv, "uProj"); G.pu[sk].bone = sk ? sceGxmProgramFindParameterByName(pv, "uBone") : NULL;
        SceGxmShaderPatcherId pi;
        if (!a[0] || !a[1] || (sk && (!a[2] || !a[3] || !G.pu[sk].bone)) || !G.pu[sk].clip || !G.pu[sk].world || !G.pu[sk].proj
            || sceGxmShaderPatcherRegisterProgram(patcher, pv, &pi) < 0) { G.proj_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute pa[4] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[2]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[3]) : 0) },
        };
        const SceGxmVertexStream ps = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, pi, pa, sk ? 4 : 2, &ps, 1, &G.vpp[sk]) < 0) { G.proj_ok = 0; break; }
        G.vp_prog[sk] = pv;
    }
    if (G.proj_ok) {
        SceGxmProgram *pf = vrwp_compile("vrw_proj_f.cg", fs_proj, 1);
        G.p_k = pf ? sceGxmProgramFindParameterByName(pf, "uK") : NULL;
        if (!pf || !G.p_k || sceGxmShaderPatcherRegisterProgram(patcher, pf, &G.pid) < 0) G.proj_ok = 0;
    }
    fprintf(stderr, "VRW RENDER projected_light=%d\n", G.proj_ok);
    /* vrw55: the light view's casters and the shadowed projected light (not fatal: without them the
     * light views' draws are skipped and the projected lights drawn unshadowed, counted) */
    G.cast_ok = 1;
    for (unsigned sk = 0; sk < 2u && G.cast_ok; sk++) {
        SceGxmProgram *cv = vrwp_compile(sk ? "vrw_cast_skin_v.cg" : "vrw_cast_v.cg", sk ? vs12 : vs11, 0);
        if (!cv) { G.cast_ok = 0; break; }
        const SceGxmProgramParameter *a[4] = { sceGxmProgramFindParameterByName(cv, "aPos"),
                                               sk ? sceGxmProgramFindParameterByName(cv, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(cv, "aW1") : NULL,
                                               sceGxmProgramFindParameterByName(cv, "aUv") };
        G.cu[sk].clip = sceGxmProgramFindParameterByName(cv, "uClip"); G.cu[sk].dk = sceGxmProgramFindParameterByName(cv, "uDk");
        G.cu[sk].bone = sk ? sceGxmProgramFindParameterByName(cv, "uBone") : NULL;
        SceGxmShaderPatcherId ci;
        if (!a[0] || !a[3] || (sk && (!a[1] || !a[2] || !G.cu[sk].bone)) || !G.cu[sk].clip || !G.cu[sk].dk
            || sceGxmShaderPatcherRegisterProgram(patcher, cv, &ci) < 0) { G.cast_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const unsigned short o_cu = sk ? (unsigned short)offsetof(vrw_msvtx, u) : (unsigned short)offsetof(vrw_mvtx, u);
        const SceGxmVertexAttribute ca[4] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_cu, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[3]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[1]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[2]) : 0) },
        };
        const SceGxmVertexStream cs = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, ci, ca, sk ? 4 : 2, &cs, 1, &G.vpc[sk]) < 0) { G.cast_ok = 0; break; }
        G.vc_prog[sk] = cv;
    }
    if (G.cast_ok) {
        SceGxmProgram *cf = vrwp_compile("vrw_cast_f.cg", fs_cast, 1);
        if (!cf || sceGxmShaderPatcherRegisterProgram(patcher, cf, &G.cid) < 0) G.cast_ok = 0;
    }
    if (G.cast_ok) {   /* vrw126 (not fatal: without it cut-out casters are drawn whole, counted) */
        SceGxmProgram *af = vrwp_compile("vrw_cast_at_f.cg", fs_cast_at, 1);
        G.cat_u = af ? sceGxmProgramFindParameterByName(af, "uAt") : NULL;
        G.cat_ok = af && G.cat_u && sceGxmShaderPatcherRegisterProgram(patcher, af, &G.cidat) >= 0;
    }
    fprintf(stderr, "VRW RENDER cast_cutout=%d\n", G.cat_ok);
    G.proj_sh_ok = G.proj_ok;
    if (G.proj_sh_ok) {
        SceGxmProgram *sf = vrwp_compile("vrw_proj_sh_f.cg", fs_proj_sh, 1);
        G.ps_k = sf ? sceGxmProgramFindParameterByName(sf, "uK") : NULL; G.ps_sh = sf ? sceGxmProgramFindParameterByName(sf, "uSh") : NULL;
        if (!sf || !G.ps_k || !G.ps_sh || sceGxmShaderPatcherRegisterProgram(patcher, sf, &G.psid) < 0) G.proj_sh_ok = 0;
    }
    fprintf(stderr, "VRW RENDER light_view=%d shadowed_light=%d\n", G.cast_ok, G.proj_sh_ok);
    /* the spot light (not fatal: without it vrw_spot_light's draws are skipped, counted) */
    G.spot_ok = 1;
    for (unsigned sk = 0; sk < 2u && G.spot_ok; sk++) {
        SceGxmProgram *sv = vrwp_compile(sk ? "vrw_spot_skin_v.cg" : "vrw_spot_v.cg", sk ? vs14 : vs13, 0);
        if (!sv) { G.spot_ok = 0; break; }
        const SceGxmProgramParameter *a[5] = { sceGxmProgramFindParameterByName(sv, "aPos"), sceGxmProgramFindParameterByName(sv, "aUv"),
                                               sceGxmProgramFindParameterByName(sv, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(sv, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(sv, "aW1") : NULL };
        G.su[sk].clip = sceGxmProgramFindParameterByName(sv, "uClip"); G.su[sk].world = sceGxmProgramFindParameterByName(sv, "uWorld");
        G.su[sk].fog = sceGxmProgramFindParameterByName(sv, "uFog"); G.su[sk].bone = sk ? sceGxmProgramFindParameterByName(sv, "uBone") : NULL;
        SceGxmShaderPatcherId si;
        if (!a[0] || !a[1] || !a[2] || (sk && (!a[3] || !a[4] || !G.su[sk].bone)) || !G.su[sk].clip || !G.su[sk].world || !G.su[sk].fog
            || sceGxmShaderPatcherRegisterProgram(patcher, sv, &si) < 0) { G.spot_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_u = sk ? (unsigned short)offsetof(vrw_msvtx, u) : (unsigned short)offsetof(vrw_mvtx, u);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute sa[5] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[2]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[3]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[4]) : 0) },
        };
        const SceGxmVertexStream ss = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, si, sa, sk ? 5 : 3, &ss, 1, &G.vps[sk]) < 0) { G.spot_ok = 0; break; }
        G.vs_prog[sk] = sv;
    }
    for (unsigned sk = 0; sk < 2u && G.spot_ok; sk++) {   /* vrw126: the light map's receivers (the game's vertex light) */
        SceGxmProgram *ov = vrwp_compile(sk ? "vrw_spotlo_skin_v.cg" : "vrw_spotlo_v.cg", sk ? vs14o : vs13o, 0);
        if (!ov) { G.spot_ok = 0; break; }
        const SceGxmProgramParameter *a[5] = { sceGxmProgramFindParameterByName(ov, "aPos"), sceGxmProgramFindParameterByName(ov, "aUv"),
                                               sceGxmProgramFindParameterByName(ov, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(ov, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(ov, "aW1") : NULL };
        G.ou[sk].clip = sceGxmProgramFindParameterByName(ov, "uClip"); G.ou[sk].world = sceGxmProgramFindParameterByName(ov, "uWorld");
        G.ou[sk].spot = sceGxmProgramFindParameterByName(ov, "uS"); G.ou[sk].bone = sk ? sceGxmProgramFindParameterByName(ov, "uBone") : NULL;
        SceGxmShaderPatcherId oi;
        if (!a[0] || !a[1] || !a[2] || (sk && (!a[3] || !a[4] || !G.ou[sk].bone)) || !G.ou[sk].clip || !G.ou[sk].world || !G.ou[sk].spot
            || sceGxmShaderPatcherRegisterProgram(patcher, ov, &oi) < 0) { G.spot_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_u = sk ? (unsigned short)offsetof(vrw_msvtx, u) : (unsigned short)offsetof(vrw_mvtx, u);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute oa[5] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[2]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[3]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[4]) : 0) },
        };
        const SceGxmVertexStream os = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, oi, oa, sk ? 5 : 3, &os, 1, &G.vpo[sk]) < 0) { G.spot_ok = 0; break; }
        G.vo_prog[sk] = ov;
    }
    for (unsigned v = 0; v < 16u && G.spot_ok; v++) {
        char src[2048], name[32];
        spot_source(src, sizeof src, v);
        snprintf(name, sizeof name, "vrw_spot_f%u.cg", v);
        SceGxmProgram *sf = vrwp_compile(name, src, 1);
        G.s_s[v] = sf ? sceGxmProgramFindParameterByName(sf, "uS") : NULL; G.s_m[v] = sf ? sceGxmProgramFindParameterByName(sf, "uMat") : NULL;
        if (!sf || !G.s_s[v] || !G.s_m[v] || sceGxmShaderPatcherRegisterProgram(patcher, sf, &G.sid[v]) < 0) G.spot_ok = 0;
    }
    fprintf(stderr, "VRW RENDER spot_light=%d\n", G.spot_ok);
    /* vrw79: the light alone into the light map (not fatal: without it the map stays black) */
    G.lo_ok = G.spot_ok;
    for (unsigned v = 0; v < 16u && G.lo_ok; v++) {
        char src[2048], name[32];
        spot_lo_source(src, sizeof src, v);
        snprintf(name, sizeof name, "vrw_spotlo_f%u.cg", v);
        SceGxmProgram *of = vrwp_compile(name, src, 1);
        G.o_s[v] = of ? sceGxmProgramFindParameterByName(of, "uS") : NULL; G.o_m[v] = of ? sceGxmProgramFindParameterByName(of, "uMat") : NULL;
        if (!of || !G.o_s[v] || ((v & 8u) && !G.o_m[v]) || sceGxmShaderPatcherRegisterProgram(patcher, of, &G.oid[v]) < 0) G.lo_ok = 0;
    }
    fprintf(stderr, "VRW RENDER spot_lightmap=%d\n", G.lo_ok);
    /* the lit draw with a spot light (not fatal: without it such a draw is drawn lit and its light lost, counted) */
    G.lspot_ok = 1;
    for (unsigned sk = 0; sk < 2u && G.lspot_ok; sk++) {
        SceGxmProgram *lv = vrwp_compile(sk ? "vrw_lspot_skin_v.cg" : "vrw_lspot_v.cg", sk ? vs16 : vs15, 0);
        if (!lv) { G.lspot_ok = 0; break; }
        const SceGxmProgramParameter *a[6] = { sceGxmProgramFindParameterByName(lv, "aPos"), sceGxmProgramFindParameterByName(lv, "aUv"),
                                               sceGxmProgramFindParameterByName(lv, "aCol"), sceGxmProgramFindParameterByName(lv, "aNrm"),
                                               sk ? sceGxmProgramFindParameterByName(lv, "aW0") : NULL, sk ? sceGxmProgramFindParameterByName(lv, "aW1") : NULL };
        G.lsu[sk].clip = sceGxmProgramFindParameterByName(lv, "uClip"); G.lsu[sk].mat = sceGxmProgramFindParameterByName(lv, "uMat");
        G.lsu[sk].world = sceGxmProgramFindParameterByName(lv, "uWorld"); G.lsu[sk].surf = sceGxmProgramFindParameterByName(lv, "uSurf");
        G.lsu[sk].light = sceGxmProgramFindParameterByName(lv, "uLight"); G.lsu[sk].fog = sceGxmProgramFindParameterByName(lv, "uFog");
        G.lsu[sk].uv = sceGxmProgramFindParameterByName(lv, "uUv"); G.lsu[sk].bone = sk ? sceGxmProgramFindParameterByName(lv, "uBone") : NULL;
        G.lsu[sk].spot = sceGxmProgramFindParameterByName(lv, "uSpot");
        SceGxmShaderPatcherId li;
        if (!a[0] || !a[1] || !a[2] || !a[3] || (sk && (!a[4] || !a[5] || !G.lsu[sk].bone)) || !G.lsu[sk].clip || !G.lsu[sk].mat || !G.lsu[sk].world
            || !G.lsu[sk].surf || !G.lsu[sk].light || !G.lsu[sk].fog || !G.lsu[sk].uv || sceGxmShaderPatcherRegisterProgram(patcher, lv, &li) < 0) { G.lspot_ok = 0; break; }
        const unsigned short sz = sk ? (unsigned short)sizeof(vrw_msvtx) : (unsigned short)sizeof(vrw_mvtx);
        const unsigned short o_x = sk ? (unsigned short)offsetof(vrw_msvtx, x) : (unsigned short)offsetof(vrw_mvtx, x);
        const unsigned short o_u = sk ? (unsigned short)offsetof(vrw_msvtx, u) : (unsigned short)offsetof(vrw_mvtx, u);
        const unsigned short o_c = sk ? (unsigned short)offsetof(vrw_msvtx, rgba) : (unsigned short)offsetof(vrw_mvtx, rgba);
        const unsigned short o_n = sk ? (unsigned short)offsetof(vrw_msvtx, n) : (unsigned short)offsetof(vrw_mvtx, n);
        const unsigned short o_w = (unsigned short)offsetof(vrw_msvtx, w);
        const SceGxmVertexAttribute la[6] = {
            { 0, o_x, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, o_u, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, o_c, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[2]) },
            { 0, o_n, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[3]) },
            { 0, o_w, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[4]) : 0) },
            { 0, (unsigned short)(o_w + 16u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, (unsigned short)(sk ? sceGxmProgramParameterGetResourceIndex(a[5]) : 0) },
        };
        const SceGxmVertexStream ls = { sz, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, li, la, sk ? 6 : 4, &ls, 1, &G.vpl[sk]) < 0) { G.lspot_ok = 0; break; }
        G.vl_prog[sk] = lv;
    }
    for (unsigned v = 0; v < 32u && G.lspot_ok; v++) {
        char src[3072], name[32];
        lspot_source(src, sizeof src, v);
        snprintf(name, sizeof name, "vrw_lspot_f%u.cg", v);
        SceGxmProgram *lf = vrwp_compile(name, src, 1);
        G.l_s[v] = lf ? sceGxmProgramFindParameterByName(lf, "uS") : NULL; G.l_m[v] = lf ? sceGxmProgramFindParameterByName(lf, "uM") : NULL;
        G.l_fog[v] = lf && (v & 4u) ? sceGxmProgramFindParameterByName(lf, "uFogCol") : NULL;
        if (!lf || !G.l_s[v] || !G.l_m[v] || ((v & 4u) && !G.l_fog[v]) || sceGxmShaderPatcherRegisterProgram(patcher, lf, &G.lid[v]) < 0) G.lspot_ok = 0;
    }
    fprintf(stderr, "VRW RENDER lit_spot=%d\n", G.lspot_ok);
    /* vrw73: the half-precision set (not fatal: without it the A/B phases draw the float programs) */
    G.lhalf_ok = G.lspot_ok;
    for (unsigned v = 0; v < 32u && G.lhalf_ok; v++) {
        char src[3072], name[32];
        lspot_source_h(src, sizeof src, v);
        snprintf(name, sizeof name, "vrw_lspoth_f%u.cg", v);
        SceGxmProgram *lf = vrwp_compile(name, src, 1);
        G.l_sh[v] = lf ? sceGxmProgramFindParameterByName(lf, "uS") : NULL; G.l_mh[v] = lf ? sceGxmProgramFindParameterByName(lf, "uM") : NULL;
        G.l_fogh[v] = lf && (v & 4u) ? sceGxmProgramFindParameterByName(lf, "uFogCol") : NULL;
        if (!lf || !G.l_sh[v] || !G.l_mh[v] || ((v & 4u) && !G.l_fogh[v]) || sceGxmShaderPatcherRegisterProgram(patcher, lf, &G.lidh[v]) < 0) G.lhalf_ok = 0;
    }
    fprintf(stderr, "VRW RENDER lit_spot_half=%d\n", G.lhalf_ok);
    /* vrw68: the unlit static draw with a spot light (not fatal: without it such a draw gets the additive pass) */
    G.uspot_ok = 0;
    if (G.lspot_ok) do {
        SceGxmProgram *uv = vrwp_compile("vrw_uspot_v.cg", vs17, 0);
        if (!uv) break;
        const SceGxmProgramParameter *a[4] = { sceGxmProgramFindParameterByName(uv, "aPos"), sceGxmProgramFindParameterByName(uv, "aUv"),
                                               sceGxmProgramFindParameterByName(uv, "aCol"), sceGxmProgramFindParameterByName(uv, "aNrm") };
        G.usu.clip = sceGxmProgramFindParameterByName(uv, "uClip"); G.usu.mat = sceGxmProgramFindParameterByName(uv, "uMat");
        G.usu.world = sceGxmProgramFindParameterByName(uv, "uWorld"); G.usu.fog = sceGxmProgramFindParameterByName(uv, "uFog");
        G.usu.spot = sceGxmProgramFindParameterByName(uv, "uSpot");
        SceGxmShaderPatcherId ui;
        if (!a[0] || !a[1] || !a[2] || !G.usu.clip || !G.usu.mat || !G.usu.fog || sceGxmShaderPatcherRegisterProgram(patcher, uv, &ui) < 0) break;
        const SceGxmVertexAttribute ua[4] = {
            { 0, (unsigned short)offsetof(vrw_mvtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[0]) },
            { 0, (unsigned short)offsetof(vrw_mvtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[1]) },
            { 0, (unsigned short)offsetof(vrw_mvtx, rgba), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(a[2]) },
            { 0, (unsigned short)offsetof(vrw_mvtx, n), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)(a[3] ? sceGxmProgramParameterGetResourceIndex(a[3]) : 0) },
        };
        const SceGxmVertexStream us = { (unsigned short)sizeof(vrw_mvtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, ui, ua, a[3] ? 4 : 3, &us, 1, &G.vpu) < 0) break;
        G.vu_prog = uv; G.uspot_ok = 1;
    } while (0);
    fprintf(stderr, "VRW RENDER unlit_spot=%d\n", G.uspot_ok);
    q4_init(patcher);   /* vrw193 (not fatal: without them every skinned draw takes the 8-bone programs) */
    (void)inv_on();   /* vrw206: the switch read here, not at the first draw */

    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = 960; rp.height = 544; rp.scenesPerFrame = 8;   /* vrw29: the picture, effect passes of this size, the screen; step 1 fog: the picture again after each fog mask */ rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (sceGxmCreateRenderTarget(&rp, &G.rt) < 0) { G.rt = NULL; return 0; }
    /* depth and stencil: 960x544 (both multiples of 32), 24-bit depth + 8-bit stencil, tiled, in CDRAM */
    void *depth = gpu_memory(&depth_mem, 960u * 544u * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST);
    depth_base = depth;
    if (!depth || sceGxmDepthStencilSurfaceInit(&G.ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, 960, depth, NULL) < 0) return 0;
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&G.ds, 1.0f); sceGxmDepthStencilSurfaceSetBackgroundStencil(&G.ds, 0);
    uint8_t *mem = gpu_memory(&quad_mem, 4096, VRWB_MEM_GPU_READ);
    if (!mem) return 0;
    static const float q[8] = { -1, -1, 1, -1, 1, 1, -1, 1 };
    static const uint16_t ix[6] = { 0, 1, 2, 0, 2, 3 };
    G.quad = (float *)mem; G.index = (uint16_t *)(mem + 64);
    memcpy(G.quad, q, sizeof q); memcpy(G.index, ix, sizeof ix);
    {   /* vrw29: the picture target (always: effect passes read it); vrw28 made it for the diagnostic only */
        /* the copy's quad after the clear quad and its indices (64 + 12 bytes) */
        static const vrw_vtx cq[4] = { { -1, 1, 0, 0, 0, { 255, 255, 255, 255 } }, { 1, 1, 0, 1, 0, { 255, 255, 255, 255 } },
                                       { 1, -1, 0, 1, 1, { 255, 255, 255, 255 } }, { -1, -1, 0, 0, 1, { 255, 255, 255, 255 } } };
        SC.quad = (vrw_vtx *)(void *)(mem + 128); memcpy(SC.quad, cq, sizeof cq);
        for (unsigned k = 0; k < 3u; k++) { HOLD.quad[k] = (vrw_vtx *)(void *)(mem + 512 + 128 * k); memcpy(HOLD.quad[k], cq, sizeof cq); }   /* vrw31: held frames */
        const unsigned bytes = SCENE_W * SCENE_H * 4u;
        if (vrwb_mem_alloc(&SC.mem, "vrw_picture", bytes, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
            && sceGxmColorSurfaceInit(&SC.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                      SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, SC.mem.base) >= 0
            && sceGxmTextureInitLinear(&SC.tex, SC.mem.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCENE_W, SCENE_H, 0) >= 0) {
            sceGxmTextureSetMinFilter(&SC.tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&SC.tex, SCE_GXM_TEXTURE_FILTER_POINT);
            sceGxmTextureSetUAddrMode(&SC.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&SC.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
            SC.ready = 1;
        }
        if (VRW_SCENE_DIAG && SC.ready) {
            /* the check surface and the self-tests' quad and parameters */
            static const vrw_vtx tq[4] = { { -1, 1, 0, 0.5f / 960.0f, 0.5f / 544.0f, { 255, 255, 255, 255 } }, { 1, 1, 0, 1 + 0.5f / 960.0f, 0.5f / 544.0f, { 255, 255, 255, 255 } },
                                           { 1, -1, 0, 1 + 0.5f / 960.0f, 1 + 0.5f / 544.0f, { 255, 255, 255, 255 } }, { -1, -1, 0, 0.5f / 960.0f, 1 + 0.5f / 544.0f, { 255, 255, 255, 255 } } };
            SC.tquad = (vrw_vtx *)(void *)(mem + 256); memcpy(SC.tquad, tq, sizeof tq);
            if (vrwb_mem_alloc(&SC.check_mem, "vrw_picture_check", bytes, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
                && vrwb_mem_alloc(&SC.test_mem, "vrw_fx_tests", 0x40000u, VRWB_MEM_GPU_READ)
                && sceGxmColorSurfaceInit(&SC.check_cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                          SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, SC.check_mem.base) >= 0) {
                SC.tfx = (vrw_fx_param *)(void *)SC.test_mem.base;
                SC.check_ready = 1;
            }
        }
        /* refused: frames go straight into the slot, effect passes are dropped (logged, counted) */
        fprintf(stderr, "VRW PICTURE ready=%d diag=%d check=%d target=%ux%u\n", SC.ready, VRW_SCENE_DIAG, SC.check_ready, SCENE_W, SCENE_H);
    }
    if (VRW_MSAA_AB && SC.ready) {   /* vrw123d: the 2X and 4X pictures (made once; a refused one is left out of the A/B) */
        MS.cs = SC.cs; sceGxmColorSurfaceSetScaleMode(&MS.cs, SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE);
        for (unsigned m = VRW_MSAA_AB == 2 ? 2u : 1u; m < 3u; m++) {   /* vrw129: 4X only (no 2X depth) */
            const unsigned dw = m == 2u ? 1920u : 960u, dh = 1088u;   /* 2X: samples in Y only; 4X: in X and Y */
            if (!G.fpm[m]) continue;
            SceGxmRenderTargetParams r; memset(&r, 0, sizeof r);
            r.width = 960; r.height = 544; r.scenesPerFrame = 8; r.multisampleMode = m == 2u ? SCE_GXM_MULTISAMPLE_4X : SCE_GXM_MULTISAMPLE_2X; r.driverMemBlock = -1;
            void *d = gpu_memory(&depthm_mem[m], dw * dh * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST);
            if (!d) d = gpu_memory(&depthm_mem[m], dw * dh * 4u, VRWB_MEM_GPU_RW);
            MS.ok[m] = d && sceGxmCreateRenderTarget(&r, &MS.rt[m]) >= 0
                    && sceGxmDepthStencilSurfaceInit(&MS.ds[m], SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, dw, d, NULL) >= 0
                    && sceGxmTextureInitTiled(&MS.dt[m], d, SCE_GXM_TEXTURE_FORMAT_X8U24_SD, dw, dh, 0) >= 0;
            if (MS.ok[m]) {
                sceGxmDepthStencilSurfaceSetBackgroundDepth(&MS.ds[m], 1.0f); sceGxmDepthStencilSurfaceSetBackgroundStencil(&MS.ds[m], 0);
                sceGxmTextureSetMinFilter(&MS.dt[m], SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&MS.dt[m], SCE_GXM_TEXTURE_FILTER_POINT);
                sceGxmTextureSetUAddrMode(&MS.dt[m], SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&MS.dt[m], SCE_GXM_TEXTURE_ADDR_CLAMP);
            }
        }
    }
    fprintf(stderr, "VRW MSAA ready 2x=%d 4x=%d\n", MS.ok[1], MS.ok[2]);
    fprintf(stderr, "VRW RENDER ready target=960x544 depth=S8D24\n");
    return 1;
}

/* the fragment program for a variant, blend setting and colour mask. The key (the driver's
 * neutral values, unknown blend values made ONE / ADD first): bits 0-5 the variant, 6 blend on,
 * 7-10 the colour mask, then when blending 11-14 src, 15-18 dst, 19-22 the equation; 26-29 the
 * vertex program kind */
/* vrw70: whether a draw takes the half-precision program this frame (the plain programs only) */
static unsigned fx_index(const vrw_cmd *c);
static unsigned half_use(const vrw_cmd *c){ return G.half_ok && G.half_phase && !c->proj && !c->caster && !c->spot && !fx_index(c) ? 1u : 0u; }
/* vrw73: whether a merged spot light draw takes the half-precision program this frame */
static unsigned spot_half(const vrw_cmd *c){ return G.lhalf_ok && G.spot_phase && c->spot && (c->lit || c->spot_unlit) ? 1u : 0u; }
/* vrw88: the foliage at the PSP's resolution. vrw87d: the foliage (fol_cand: alpha-tested, blended 3D draws)
 * costs 4.7 ms of the truck's picture, its many layers of mostly transparent leaf cards at 960x544. In
 * mode 1 (FOL.mode, A/B of 300 frames) a picture with foliage is drawn in three scenes:
 *  A  the picture's commands up to the last foliage draw, the foliage left out, depth stored;
 *  F  the foliage alone into its own 480x272 target (cleared to 0, its own depth for the foliage among
 *     itself), each fragment also dropped where the picture's depth (the stored 960x544 depth read as a
 *     texture at its point) is nearer; colour blended as the draw asks, alpha ONE / ONE_MINUS_SRC_ALPHA,
 *     so the target holds the foliage premultiplied with its coverage;
 *  B  the target over the picture (bilinear, ONE / ONE_MINUS_SRC_ALPHA), then the rest of the commands,
 *     depth loaded. */
#define FOLH_W 480u
#define FOLH_H 272u
#define FOLH_SRC (VRW_SRC_FX0 + VRW_FX_TARGETS_MAX)   /* a draw's tsrc: the foliage target (the backend's own) */
static struct { int ready, failed, only, skip, comp; vrwb_mem mem, dmem; SceGxmColorSurface cs; SceGxmTexture tex, dtex; SceGxmRenderTarget *rt;
                SceGxmDepthStencilSurface ds; SceGxmShaderPatcherId fid[64]; uint8_t fid_ok[64], fid_bad[64];
                const SceGxmProgramParameter *u_test[64], *u_fog[64]; struct { uint32_t key; SceGxmFragmentProgram *fp; } prog[64]; unsigned nprog;
                vrw_fx_param xp; uint64_t frames, fail, draws; } FH;
static void folh_source(char *s, unsigned size, unsigned v){
    static const char *const uv[4] = { "vUv", "float2(frac(vUv.x), vUv.y)", "float2(vUv.x, frac(vUv.y))", "frac(vUv)" };
    snprintf(s, size,
             "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0%s, float4 wp : WPOS, uniform sampler2D tex : TEXUNIT0, uniform sampler2D dep : TEXUNIT1, uniform float4 uTest%s) : COLOR"
             "{ float4 c = vCol * tex2D(tex, %s); float d = tex2D(dep, wp.xy * float2(%.9f, %.9f)).x;"
             " if (floor(c.a * 255.0 + 0.5) <= uTest.w || wp.z > d + 0.00005) discard;%s return c; }",
             v & 32u ? ", float vFog : TEXCOORD1" : "", v & 32u ? ", uniform float4 uFogCol" : "", uv[v >> 2 & 3u],
             1.0 / (double)FOLH_W, 1.0 / (double)FOLH_H, v & 32u ? " c.rgb = lerp(uFogCol.rgb, c.rgb, vFog);" : "");
}
static int folh_fid(unsigned v){
    if (FH.fid_ok[v]) return 1;
    if (FH.fid_bad[v]) return 0;
    FH.fid_bad[v] = 1;   /* one try */
    static char src[64][1024], name[64][24];
    folh_source(src[v], sizeof src[v], v);
    snprintf(name[v], sizeof name[v], "vrw_folh%u.cg", v);
    SceGxmProgram *pr = vrwp_compile(name[v], src[v], 1);
    if (!pr || sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), pr, &FH.fid[v]) < 0) { fprintf(stderr, "VRW FOLH program %u refused\n", v); return 0; }
    FH.u_test[v] = sceGxmProgramFindParameterByName(pr, "uTest");
    FH.u_fog[v] = v & 32u ? sceGxmProgramFindParameterByName(pr, "uFogCol") : NULL;
    if (!FH.u_test[v] || ((v & 32u) && !FH.u_fog[v])) { fprintf(stderr, "VRW FOLH program %u without its uniforms\n", v); return 0; }
    FH.fid_ok[v] = 1; FH.fid_bad[v] = 0;
    fprintf(stderr, "VRW FOLH program %u ok\n", v);
    return 1;
}
static SceGxmFragmentProgram *folh_program(unsigned variant, const vrw_cmd *c, int lit){
    const unsigned v = variant & 63u, vk = (c->skin ? 2u : 1u) + (lit ? 2u : 0u);
    const uint32_t key = v | vk << 8;
    for (unsigned k = 0; k < FH.nprog; k++) if (FH.prog[k].key == key) return FH.prog[k].fp;
    if (FH.nprog >= 64u || !folh_fid(v)) { FH.fail++; return NULL; }
    SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
    bi.colorMask = SCE_GXM_COLOR_MASK_ALL; bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    bi.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA; bi.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.alphaDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    SceGxmFragmentProgram *fp = NULL;
    if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), FH.fid[v], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &bi,
                                                 vk == 4u ? G.v6 : vk == 3u ? G.v5 : vk == 2u ? G.v4 : G.v3, &fp) < 0 || !fp) { FH.fail++; return NULL; }
    FH.prog[FH.nprog].key = key; FH.prog[FH.nprog].fp = fp; FH.nprog++;
    return fp;
}
/* vrw189: the death smoke (the particle sets of mode 2: src alpha / one, reverse subtract; vrw_game_im3d.inc) at a
 * quarter of the picture's side. vrw188o: at the carrion mother's death those sets blend up to 40 whole screens a
 * frame at 960x544 (20-21 FPS, the game thread idle at ~340 ms/s); not drawn, 47-48 FPS. Each set takes src * alpha
 * off the picture, the result clamped at 0; for amounts that are never negative that equals the picture minus their
 * sum, clamped once. So a picture with such draws is drawn in three scenes (the frame of vrw88's foliage):
 *  A  its commands up to the last smoke draw, the smoke left out, depth stored;
 *  S  the smoke alone into an SMK_W x SMK_H target cleared to 0, added (src alpha / one, add), each fragment dropped
 *     where the picture's depth (read as a texture, X8U24_SD .x as vrw113d / vrw114 read it) is nearer;
 *  B  the target taken off the picture (bilinear, one / one, reverse subtract), then the rest, depth loaded.
 * Draws between the first and the last smoke draw now come before the subtraction. The debug menu's DEATH SMOKE
 * still leaves the sets out on the game's side (vrw_game_im3d.inc); the backend reads no game state (VRW_PURE). */
#define SMK_W 240u
#define SMK_H 136u
#define SMK_STRIDE 256u   /* the target's row in pixels (32-aligned) */
#define SMK_SRC (FOLH_SRC + 1u)   /* a draw's tsrc: the smoke target (the backend's own) */
#ifndef VRW_SMOKE_LOW
#define VRW_SMOKE_LOW 1   /* 0: the smoke as before (each set at 960x544) */
#endif
static int smk_low(void){ return VRW_SMOKE_LOW; }
static struct { int ready, failed, only, skip, comp; vrwb_mem mem, dmem; SceGxmColorSurface cs; SceGxmTexture tex, dtex; const SceGxmTexture *dcur;
                SceGxmRenderTarget *rt; SceGxmDepthStencilSurface ds; SceGxmShaderPatcherId fid[64]; uint8_t fid_ok[64], fid_bad[64];
                const SceGxmProgramParameter *u_test[64], *u_fog[64]; struct { uint32_t key; SceGxmFragmentProgram *fp; } prog[64]; unsigned nprog;
                vrw_fx_param xp; uint64_t frames, fail, draws, msaa, unready, seen; } SMK;
static int smk_cand(const vrw_cmd *c){
    return c->is3d && !c->spot && !c->proj && !c->caster && !c->env && !c->lines && !c->vis && c->textured && c->tsrc == VRW_SRC_TEXTURE
        && c->blend_on && c->src == VRW_BLEND_SRC_ALPHA && c->dst == VRW_BLEND_ONE && c->eq == VRW_EQ_REVERSE_SUBTRACT
        && !c->zwrite && (c->colour_mask & VRW_MASK_ALL) == VRW_MASK_ALL && c->st_func == VRW_CMP_ALWAYS;
}
static void smk_source(char *s, unsigned size, unsigned v){
    static const char *const uv[4] = { "vUv", "float2(frac(vUv.x), vUv.y)", "float2(vUv.x, frac(vUv.y))", "frac(vUv)" };
    snprintf(s, size,
             "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0%s, float4 wp : WPOS, uniform sampler2D tex : TEXUNIT0, uniform sampler2D dep : TEXUNIT1%s%s) : COLOR"
             "{ float4 c = vCol * tex2D(tex, %s); float d = tex2D(dep, wp.xy * float2(%.9f, %.9f)).x; if (wp.z > d + 0.00005) discard;%s%s return c; }",
             v & 32u ? ", float vFog : TEXCOORD1" : "", v & 2u ? ", uniform float4 uTest" : "", v & 32u ? ", uniform float4 uFogCol" : "", uv[v >> 2 & 3u],
             1.0 / (double)SMK_W, 1.0 / (double)SMK_H,
             v & 16u ? " if (floor(c.a * 255.0 + 0.5) <= uTest.w) discard;" :
             v & 2u ? " float a = floor(c.a * 255.0 + 0.5); float3 r = float3(a < uTest.w ? 1.0 : 0.0, a == uTest.w ? 1.0 : 0.0, a > uTest.w ? 1.0 : 0.0);"
                      " if (dot(r, uTest.xyz) < 0.5) discard;" : "",
             v & 32u ? " c.rgb = lerp(uFogCol.rgb, c.rgb, vFog);" : "");
}
static int smk_fid(unsigned v){
    if (SMK.fid_ok[v]) return 1;
    if (SMK.fid_bad[v]) return 0;
    SMK.fid_bad[v] = 1;   /* one try */
    static char src[64][1280], name[64][24];
    smk_source(src[v], sizeof src[v], v);
    snprintf(name[v], sizeof name[v], "vrw_smk%u.cg", v);
    SceGxmProgram *pr = vrwp_compile(name[v], src[v], 1);
    if (!pr || sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), pr, &SMK.fid[v]) < 0) { fprintf(stderr, "VRW SMK program %u refused\n", v); return 0; }
    SMK.u_test[v] = v & 2u ? sceGxmProgramFindParameterByName(pr, "uTest") : NULL;
    SMK.u_fog[v] = v & 32u ? sceGxmProgramFindParameterByName(pr, "uFogCol") : NULL;
    if (((v & 2u) && !SMK.u_test[v]) || ((v & 32u) && !SMK.u_fog[v])) { fprintf(stderr, "VRW SMK program %u without its uniforms\n", v); return 0; }
    SMK.fid_ok[v] = 1; SMK.fid_bad[v] = 0;
    fprintf(stderr, "VRW SMK program %u ok\n", v);
    return 1;
}
/* the smoke's program: its texel x colour (alpha test, fog as the draw's), added src alpha / one into the target */
static SceGxmFragmentProgram *smk_program(unsigned variant, const vrw_cmd *c, int lit){
    const unsigned v = (variant & 63u) | 1u, vk = (c->skin ? 2u : 1u) + (lit ? 2u : 0u);
    const uint32_t key = v | vk << 8;
    for (unsigned k = 0; k < SMK.nprog; k++) if (SMK.prog[k].key == key) return SMK.prog[k].fp;
    if (SMK.nprog >= 64u || !smk_fid(v)) { SMK.fail++; return NULL; }
    SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
    bi.colorMask = SCE_GXM_COLOR_MASK_ALL; bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    bi.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA; bi.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
    bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO; bi.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    SceGxmFragmentProgram *fp = NULL;
    if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), SMK.fid[v], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &bi,
                                                 vk == 4u ? G.v6 : vk == 3u ? G.v5 : vk == 2u ? G.v4 : G.v3, &fp) < 0 || !fp) { SMK.fail++; return NULL; }
    SMK.prog[SMK.nprog].key = key; SMK.prog[SMK.nprog].fp = fp; SMK.nprog++;
    return fp;
}
/* vrw193: whether a draw takes a 4-bone program (Q4): skinned, its vertices weigh bones 0-3 only; not a light view's
 * caster nor a light map receiver (their own depth: the 8-bone programs), not in the foliage / smoke scenes (their
 * fragment programs are made with the 8-bone vertex programs) */
static int q4_use(const vrw_cmd *c){
    return Q4.on && c->skin && c->wslots >= 1u && c->wslots <= 4u && !c->caster && !(c->spot && c->spot_lo && !(c->lit || c->spot_unlit))
        && !FH.only && !SMK.only;
}
/* its count (VRW SKINV): k the kind (Q4_*), q 1 = the 4-bone program */
static void q4_count(const vrw_cmd *c, unsigned k, int q){ Q4.draws[k][q ? 1 : 0]++; Q4.idx[k][q ? 1 : 0] += c->nidx; Q4.ws[c->wslots <= 8u ? c->wslots : 0u]++; }
static SceGxmFragmentProgram *program(unsigned variant, const vrw_cmd *c, int lit){
    if (FH.only) return folh_program(variant, c, lit);   /* vrw88 */
    if (SMK.only) return smk_program(variant, c, lit);   /* vrw189 */
    const unsigned vk = c->spot && c->spot_unlit ? 15u : c->spot && c->lit ? (c->skin ? 14u : 13u) : c->spot ? (c->skin ? 12u : 11u) : c->caster ? (c->skin ? 10u : 9u) : c->proj ? (c->skin ? 6u : 5u) : c->is3d && c->env ? (c->skin ? 8u : 7u)
                        : c->is3d ? (c->skin ? 2u : 1u) + (lit ? 2u : 0u) : 0u;   /* 0 2D, 1 3D, 2 skinned, 3 lit, 4 lit skinned, 5 / 6 projected light (vrw32), 7 / 8 environment map (vrw52), 9 / 10 light view caster (vrw55) */
    const unsigned sh = c->proj && c->tsrc != VRW_SRC_TEXTURE ? 1u : 0u;   /* vrw55: bit 30 a shadowed projected light */
    const unsigned blend_on = c->blend_on ? 1u : 0u, mask = c->colour_mask & VRW_MASK_ALL;
    const unsigned src = norm_factor(c->src), dst = norm_factor(c->dst), eq = norm_eq(c->eq);
    const unsigned xv = c->proj || c->caster || c->spot ? 0u : fx_index(c);   /* vrw29: bits 23-25 the effect program (the variant is then 0) */
    const unsigned fsoft = c->is3d && c->fogsoft && SF.ok && SF.dsm_ok ? 1u : 0u;   /* vrw114: 3D, so its bits 23-25 (7) are free */
    if (xv || c->proj) variant = 0;
    if (c->caster) variant &= 2u;   /* vrw126: 2 = a cut-out caster */
    const unsigned lo = c->spot && c->spot_lo && !(c->lit || c->spot_unlit) ? 16u : 0u;   /* vrw126: the light map's receivers (G.vpo) */
    if (c->spot) variant &= c->lit || c->spot_unlit ? 31u : 15u;   /* the spot light's own variants (kinds 11 / 12: G.sid; 13 / 14: G.lid) */
    const unsigned q4 = q4_use(c) ? 32u : 0u;   /* vrw193: made with the 4-bone vertex program (kept apart in .ms) */
    const uint32_t key = (variant & 63u) | (uint32_t)vk << 26 | (uint32_t)blend_on << 6 | (uint32_t)mask << 7 | (uint32_t)(fsoft ? 7u : xv) << 23 |
                         (blend_on ? (uint32_t)src << 11 | (uint32_t)dst << 15 | (uint32_t)eq << 19 : 0u) | (uint32_t)sh << 30 | (uint32_t)(half_use(c) | spot_half(c)) << 31;
    for (unsigned k = 0; k < G.nprog; k++) if (G.prog[k].key == key && G.prog[k].ms == (ms_cur | lo | q4)) return G.prog[k].fp;
    if (G.nprog >= PROGRAMS) { program_full++; return NULL; }
    SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
    bi.colorMask = gxm_mask(mask);
    if (blend_on) { bi.colorFunc = bi.alphaFunc = gxm_eq(eq); bi.colorSrc = bi.alphaSrc = gxm_factor(src); bi.colorDst = bi.alphaDst = gxm_factor(dst); }
    else { bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_NONE; bi.colorSrc = bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.colorDst = bi.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO; }
    SceGxmFragmentProgram *fp = NULL;
    if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), c->spot && (c->lit || c->spot_unlit) ? (spot_half(c) ? G.lidh[variant] : G.lid[variant]) : c->spot ? (c->spot_lo ? G.oid[variant] : G.sid[variant]) : c->caster ? (variant ? G.cidat : G.cid) : c->proj ? (sh ? G.psid : G.pid) : fsoft ? SF.id : xv ? G.xid[xv - 1u] : half_use(c) ? G.fidh[variant] : G.fid[variant], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, ms_cur == 2u ? SCE_GXM_MULTISAMPLE_4X : ms_cur == 1u ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE,
                                                 &bi, q4 ? Q4.prog[vk == 14u ? Q4_LS : vk == 12u ? Q4_SP : vk == 8u ? Q4_E : vk == 6u ? Q4_P : vk == 4u ? Q4_L : Q4_S] :
                                                 vk == 15u ? G.vu_prog : vk == 14u ? G.vl_prog[1] : vk == 13u ? G.vl_prog[0] : lo ? G.vo_prog[vk == 12u ? 1 : 0] : vk == 12u ? G.vs_prog[1] : vk == 11u ? G.vs_prog[0] : vk == 10u ? G.vc_prog[1] : vk == 9u ? G.vc_prog[0] : vk == 8u ? G.ve[1] : vk == 7u ? G.ve[0] : vk == 6u ? G.vp_prog[1] : vk == 5u ? G.vp_prog[0] : vk == 4u ? G.v6 : vk == 3u ? G.v5 : vk == 2u ? G.v4 : vk ? G.v3 : G.v2,
                                                 &fp) < 0 || !fp) { program_fail++; return NULL; }
    G.prog[G.nprog].key = key; G.prog[G.nprog].ms = (uint8_t)(ms_cur | lo | q4); G.prog[G.nprog].fp = fp; G.nprog++;
    return fp;
}

/* vrw29: a draw's texture from a target (SCENE or an effect target) with the sampling its
 * parameters ask for; a side that is not a power of two is clamped (counted when asked else) */
static uint64_t fx_draws, fx_no_target, fx_clamped;
static const SceGxmTexture *target_texture(unsigned src);
static SceGxmTextureAddrMode fx_addr(unsigned a, unsigned side){
    /* the targets are linear (strided) textures: GXM clamps them only */
    (void)side;
    if (a != VRW_ADDR_CLAMP && a != VRW_ADDR_BORDER) fx_clamped++;
    return SCE_GXM_TEXTURE_ADDR_CLAMP;
}
/* the commands [first, end) of the job; hw, hh: half the target's size in pixels */
/* vrw66d (diagnostic): the picture's GPU cost by group of draws. On a timed frame the picture is drawn
 * once more first with one group left out (diag_skip = the group); the difference to the real picture's
 * time is the group's cost. Camera clears are never left out. */
enum { DG_NONE, DG_SPOT, DG_CUT, DG_BLEND3D, DG_2D, DG_FOG3D, DG_LIT, DG_TSRC, DG_SKIN, DG_OPAQUE3D, DG_ALL, DG_WRAP, DG_MFX, DG_SPOT_SKIN, DG_SPOT_SHADOW, DG_FOLIAGE, DG_CUT_OTHER, DG_HEM, DG_HEM_SPOT, DG_CARDS, DG_CARDS_SPOT, DG_ANY_SKIN, DG_NOT_SKIN, DG_ADD3D, DG_ALPHA3D, DG_PROJ, DG_ENV, DG_FX2D, DG_PLAIN2D, DG_EMPTYTEX, DG_SPOTLO, DG_CASTER, DG_LUTCH, DG_N };   /* vrw226: the last boss's parts */   /* vrw217: the fire's parts (VRW GPUSKIP) */   /* vrw120d: any skinned draw / any other (the light map A/B) */   /* vrw119d: our hemlock / the conifer cards, their spot light passes */   /* vrw117d: the foliage (fol_cand), the other cut-outs */   /* vrw77: the spot pass of skinned draws, of shadowed ones */
static const char *const dg_name[DG_N] = { "none", "spot", "cutout", "blend3d", "2d", "fog3d", "lit", "target_src", "skinned", "opaque3d", "all", "wrap", "mfx_env_proj", "spot_skinned", "spot_shadowed", "foliage", "cutout_not_foliage", "hemlock", "hemlock_spot", "conifer_cards", "conifer_cards_spot", "any_skinned", "not_skinned", "add3d", "alpha3d", "proj_light", "env_map", "fx2d", "plain2d", "empty_texture", "spot_light_map", "shadow_casters", "lut_channel_2d" };
static unsigned diag_skip;
#define VRW_DIAG_LB 0   /* vrw120d: the light map / fog mask A/B on timed frames (VRW LBAB) */
static double lb_ms; static unsigned lb_v, lb_draws, lb_skin, lb_w; static int lb_pending;
static int fol_cand(const vrw_cmd *c);   /* vrw117d */
/* vrw84d (diagnostic): the picture's GPU cost by texture. On a timed frame the picture is drawn once
 * more first without the draws of one texture (diag_key; their spot light copies with them); the
 * difference is that texture's cost, summed in TA. Key: the texels' GPU address; 1 untextured; 0x10 +
 * source for a draw sampling a target (the fog composite, the picture's copies). Every 8th timed frame
 * leaves nothing out (the bias of the extra picture). The heaviest textures' texels are written to
 * ux0:data/sho_native/texab/ once (header TXAB, w, h, format, type; texels; palette). */
#define VRW_DIAG_TEX 0   /* vrw90: off (vrw89d had it on: Gillespie's house, the last boss) */
#define TA_MAX 192u
static struct { uint32_t key, n, stamp, draws, idx, w, h, fmt, type; uint8_t flags, dumped; double ms; const void *data, *pal; } TA[TA_MAX];
static unsigned ta_n, ta_samples, ta_bias_n, ta_reports;
static double ta_bias_ms;
static uint32_t diag_key;
static uint32_t cmd_key(const vrw_cmd *c){
    if (c->clear) return 0u;
    if (c->tsrc != VRW_SRC_TEXTURE && !c->spot) return 0x10u + c->tsrc;
    if (!c->textured) return 1u;
    return (uint32_t)(uintptr_t)sceGxmTextureGetData(vrw_gxm_ctex(&c->tex));
}
static int fa_empty(const vrw_cmd *c);   /* vrw219 (below, with VRW FIRE) */
static int tr_draw(SceGxmContext *ctx, const vrw_cmd *c, const float *fx);   /* vrw220 (below, VRW TRIM) */
static int sm_draw(SceGxmContext *ctx, const vrw_job *job, uint32_t k);   /* vrw224 (below, VRW SMERGE) */
static int dm_now;   /* vrw225: VRW DMERGE merges this frame */
static int gc_now;   /* vrw228: VRW GRAIN computes this frame */
static int gc_draw(SceGxmContext *ctx, const vrw_job *job, const vrw_cmd *c, float hw, float hh);
static int dm_pair_ok(const vrw_job *job, uint32_t k, uint32_t end); static int dm_draw(SceGxmContext *ctx, const vrw_job *job, uint32_t k, float hw, float hh);
static uint32_t sm_k = UINT32_MAX;   /* vrw224: the merged pass's A draw this frame (SM.k) */
static int diag_hit(const vrw_cmd *c, unsigned g){
    if (c->clear) return 0;
    if (diag_key) return cmd_key(c) == diag_key;
    const int cut = c->at_on && !c->at_redundant;
    switch (g) {
    case DG_SPOT: return c->spot != 0;
    case DG_CUT: return cut && !c->spot;
    case DG_BLEND3D: return c->is3d && c->blend_on && !c->spot;
    case DG_2D: return !c->is3d;
    case DG_FOG3D: return c->is3d && c->fog && !c->spot;
    case DG_LIT: return c->lit && !c->spot;
    case DG_TSRC: return c->tsrc != VRW_SRC_TEXTURE && !c->spot;
    case DG_SKIN: return c->skin != 0 && !c->spot;
    case DG_OPAQUE3D: return c->is3d && !c->spot && !c->blend_on && !cut;
    case DG_ALL: return 1;
    case DG_WRAP: return c->wrap != 0 && !c->spot;
    case DG_MFX: return (c->mfx || c->env || c->proj) && !c->spot;
    case DG_SPOT_SKIN: return c->spot != 0 && c->skin != 0;
    case DG_SPOT_SHADOW: return c->spot != 0 && c->tsrc != VRW_SRC_TEXTURE;
    case DG_FOLIAGE: return fol_cand(c);   /* vrw117d: its spot copies stay (spot_* groups) */
    case DG_CUT_OTHER: return cut && !c->spot && !fol_cand(c);
    case DG_HEM: return c->veg == 1u && !c->spot;
    case DG_HEM_SPOT: return c->veg == 1u && c->spot;
    case DG_CARDS: return c->veg == 2u && !c->spot;
    case DG_CARDS_SPOT: return c->veg == 2u && c->spot;
    case DG_ANY_SKIN: return c->skin != 0;
    case DG_NOT_SKIN: return c->skin == 0;
    case DG_ADD3D: return c->is3d && c->blend_on && c->dst == VRW_BLEND_ONE && !c->spot;    /* vrw217: glow, flames (additive) */
    case DG_ALPHA3D: return c->is3d && c->blend_on && c->dst != VRW_BLEND_ONE && !c->spot;  /* smoke, alpha sprites */
    case DG_PROJ: return c->proj != 0 && !c->spot;                                          /* projected lights' draws */
    case DG_ENV: return c->env != 0 && !c->spot;                                            /* environment-map passes */
    case DG_FX2D: return !c->is3d && c->fx != 0;                                            /* 2D with an effect program */
    case DG_PLAIN2D: return !c->is3d && c->fx == 0;
    case DG_EMPTYTEX: return fa_empty(c);   /* vrw219: blended 3D with a texture at least 70% alpha 0 */
    case DG_SPOTLO: return c->spot != 0 && c->spot_lo;   /* vrw226: a draw into the flashlight's light map */
    case DG_CASTER: return c->caster != 0;   /* vrw226: a light view's draw (the flashlight's shadow) */
    case DG_LUTCH: return !c->is3d && c->fx == VRW_FX_LUT_CHANNEL;   /* vrw226: a 2D table draw (the boss's grain) */
    default: return 0;
    }
}
/* vrw86 (A/B): the foliage. A 3D draw alpha-tested "greater than" and blended SRC_ALPHA / ONE_MINUS_SRC_ALPHA
 * (ferns, bushes, grass: vrw84d measured 6.7 ms of the truck's picture; vrw85: without the blend -0.15 ms,
 * the cost is the discard, not the blend). Three modes of 300 frames (FOL.mode, passes_draw):
 *  0 as before;
 *  1 depth first: the draw once with no colour written, its alpha test kept, depth written; then again
 *    with its colour and blend, no alpha test, depth tested (equal passes) and not written: the second
 *    pass has no discard, the GPU drops what is hidden before shading it;
 *  2 no discard at all: blended, no alpha test, depth not written (diagnostic only: what the discard costs;
 *    what is drawn after the foliage may show through it in these frames).
 * VRW FOL: the picture's GPU ms on timed frames per mode. */
/* vrw87 (diagnostic): mode 1 = the foliage not drawn at all (300 frames drawn, 300 not): whether its
 * 6.7 ms (vrw84d) really leave the frame. Per mode: the picture's and all scenes' GPU ms on timed frames,
 * the frame interval on the render thread. */
static struct { unsigned mode; uint64_t n[3], us[3], draws[3], gn[3], gus[3], fn[3], fus[3], last; } FOL;
static int fol_cand(const vrw_cmd *c){
    return c->is3d && !c->spot && !c->proj && !c->caster && !c->env && !c->lines && !c->vis && c->textured && c->tsrc == VRW_SRC_TEXTURE
        && c->at_on && !c->at_redundant && c->at_gt && !c->at_lt && !c->at_eq
        && c->blend_on && c->src == VRW_BLEND_SRC_ALPHA && c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA && c->eq == VRW_EQ_ADD
        && c->ztest && c->zwrite && (c->colour_mask & VRW_MASK_ALL) == VRW_MASK_ALL && c->st_func == VRW_CMP_ALWAYS;
}
/* vrw93d (diagnostic): the fog mask's depth pass (fog_native.inc, on in odd 300-frame phases) costs
 * ~5 ms of GPU on the effect targets at the truck (vrw90-92d); neither its far meshes (vrw91d) nor its
 * vertex programs (vrw92d: the light view's position-only programs, no change) are the cost. A frame's
 * mode: 1 = its job has the depth pass (8 or more depth-only draws), 0 = not. Per mode: the frame
 * interval, all scenes' and the picture's GPU ms, and each target's GPU ms and draws (VRW DEPTHPROG,
 * VRW DEPTHTGT). A depth-only draw: no colour written, no blend, no alpha test that cuts, depth tested
 * and written, stencil untouched. */
#define DZ_T 18u
static struct { unsigned mode; uint64_t fn[2], fus[2], last, gn[2], gus[2], draws[2], pn[2], pus[2];
                uint64_t tn[2][DZ_T], tus[2][DZ_T], tdraws[2][DZ_T]; uint16_t tw[DZ_T], th[DZ_T]; } DZ;
static int dz_cand(const vrw_cmd *c){
    return c->is3d && !c->caster && !c->proj && !c->spot && !c->lines && !c->vis && !c->env && !c->clear
        && (c->colour_mask & VRW_MASK_ALL) == 0u && !c->blend_on && (!c->at_on || c->at_redundant) && c->ztest && c->zwrite
        && c->st_func == VRW_CMP_ALWAYS && c->st_fail == VRW_STENCIL_KEEP && c->st_zfail == VRW_STENCIL_KEEP && c->st_pass == VRW_STENCIL_KEEP;
}
/* vrw206: blended 3D draws that change no pixel, left out. A 3D draw's colour alpha uMat.a (u3d[19]: the material's
 * alpha, a fade's opacity in it) multiplies every fragment's alpha: the unlit and skinned vertex programs give
 * vCol = aCol x uMat, the lit ones vCol.a = (prelit ? aCol.a : 1) x uMat.a, the fragment programs multiply the texel
 * in and fog changes rgb only. At uMat.a == 0 every fragment's alpha is 0; with the source factor SRC_ALPHA, the
 * destination factor ONE or ONE_MINUS_SRC_ALPHA (colour and alpha alike, program()) and the equation ADD or
 * REVERSE_SUBTRACT the blend writes the destination back unchanged (src x 0 = 0, dst x 1 = dst); with no depth and no
 * stencil written no buffer changes: the draw is not sent. The fight's effect clones (the Tesla rifle) keep about 10
 * such atomics a frame (colour keys at alpha 0: VRW MATALPHA "0:"), each drawn full size into the 4X picture.
 * Not taken: environment-map passes (their alpha is 1, not uMat's), projected and spot light passes, light-view
 * casters (separate commands, still drawn: shadows unchanged), visibility tests, soft fog puffs, effect programs.
 * A/B: ux0:data/sho_native/vrw_skip_invisible.txt "0" = every draw sent as before; "1" or no file = left out
 * (default). Read once, at the renderer's start (init). VRW INVIS (vrwb_report): a frame's candidates (alpha 0) and
 * left-out draws, and the screen area of the picture's blended 3D draws of that blend without depth write (triangles
 * of up to 64 indices, clamped to the screen, overlaps counted, in whole 960 x 544 screens): alpha above 0 and alpha 0
 * (the latter counted with the switch off too: what leaving them out saves). */
static int inv_skip = -1;   /* the switch (-1: not read yet); apart from the counters, which the report clears */
static struct { uint64_t frames0, cand, skipped, measured, unmeasured, behind; double px_seen, px_zero; } INV;
static int inv_on(void){
    if (inv_skip < 0) {
        int on = 1;
        FILE *f = fopen("ux0:data/sho_native/vrw_skip_invisible.txt", "rb");
        if (f) { char ch = 0; if (fread(&ch, 1, 1, f) == 1 && ch == '0') on = 0; fclose(f); }
        inv_skip = on;
        fprintf(stderr, "VRW INVIS skip=%d (ux0:data/sho_native/vrw_skip_invisible.txt 0 = drawn as before, 1 or none = blended draws of alpha 0 left out)\n", on);
    }
    return inv_skip;
}
/* a blended 3D draw whose result at fragment alpha 0 is the destination, nothing else written (above) */
static int inv_blend(const vrw_cmd *c){
    const int stencil_w = (c->st_fail != VRW_STENCIL_KEEP || c->st_zfail != VRW_STENCIL_KEEP || c->st_pass != VRW_STENCIL_KEEP) && c->st_wmask;
    return c->blend_on && c->src == VRW_BLEND_SRC_ALPHA && (c->dst == VRW_BLEND_ONE || c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA)
        && (c->eq == VRW_EQ_ADD || c->eq == VRW_EQ_REVERSE_SUBTRACT) && !c->zwrite && !stencil_w;
}
/* diagnostic: the draw's triangles' screen area in pixels (clamped to the pass, overlaps counted); -1 not measured
 * (skinned, more than 64 indices, a vertex behind the camera) */
static double inv_area(const vrw_job *job, const vrw_cmd *c, float hw, float hh){
    if (c->skin || !c->vbuf || !c->ibuf || c->nidx < 3u || c->nidx > 64u || c->lines) return -1.0;
    const float *u = job->u3d + VRW_U3D * c->u3d;
    const vrw_mvtx *v = (const vrw_mvtx *)c->vbuf;
    float sx[64], sy[64];
    for (uint32_t k = 0; k < c->nidx; k++) {
        const vrw_mvtx *p = &v[c->ibuf[k]];
        const float cx = u[0] * p->x + u[1] * p->y + u[2] * p->z + u[3], cy = u[4] * p->x + u[5] * p->y + u[6] * p->z + u[7];
        const float cw = u[12] * p->x + u[13] * p->y + u[14] * p->z + u[15];
        if (!(cw > 0.0001f)) { INV.behind++; return -1.0; }
        float x = hw + hw * cx / cw, y = hh - hh * cy / cw;
        sx[k] = x < 0.0f ? 0.0f : x > 2.0f * hw ? 2.0f * hw : x; sy[k] = y < 0.0f ? 0.0f : y > 2.0f * hh ? 2.0f * hh : y;
    }
    double a = 0.0;
    const uint32_t nt = c->prim == VRW_PRIM_TRIANGLES ? c->nidx / 3u : c->nidx - 2u;
    for (uint32_t t = 0; t < nt; t++) {
        const uint32_t i0 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t : c->prim == VRW_PRIM_TRIANGLE_FAN ? 0u : t;
        const uint32_t i1 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 1u : t + 1u, i2 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 2u : t + 2u;
        const double d = ((double)sx[i1] - sx[i0]) * ((double)sy[i2] - sy[i0]) - ((double)sx[i2] - sx[i0]) * ((double)sy[i1] - sy[i0]);
        a += d < 0.0 ? -0.5 * d : 0.5 * d;
    }
    return a;
}
static void inv_report(void){
    const double f = frames > INV.frames0 ? (double)(frames - INV.frames0) : 1.0, scr = (double)SCENE_W * (double)SCENE_H;
    fprintf(stderr, "VRW INVIS skip=%d frames=%llu cand_per_frame=%.2f skipped_per_frame=%.2f | picture blended 3D no-zwrite: measured_per_frame=%.2f "
            "visible_screens=%.3f alpha0_screens=%.3f unmeasured_per_frame=%.2f behind=%llu\n",
            inv_skip, (unsigned long long)(frames - INV.frames0), (double)INV.cand / f, (double)INV.skipped / f, (double)INV.measured / f,
            INV.px_seen / scr / f, INV.px_zero / scr / f, (double)INV.unmeasured / f, (unsigned long long)INV.behind);
    memset(&INV, 0, sizeof INV); INV.frames0 = frames;
}
static void replay(SceGxmContext *ctx, const vrw_job *job, uint32_t first, uint32_t end, float hw, float hh){
    if (!job->cmds || first >= end) return;
    const unsigned ab = job->ab & 0xFFu;   /* the A/B phase (vrw21, vrw_internal.h); A1: bits 8-10 */
    const unsigned a1m = a1_mask_of(job->ab >> 8 & 7u);
    sceGxmSetFrontPointLineWidth(ctx, 2);   /* one PSP pixel is two of ours */
    /* vrw44: the cull mode GXM holds is unknown here (a scene's later command range starts where the
     * last range's last draw left it, e.g. a projected light's culling): the first draw sets it */
    int mode = -1, cull = -1;
    int vis_on = 0;   /* glare: the visibility test is on for the draw before (vis_test) */
    int spot_clip = 0;   /* a spot light's draw set the region clip to its cone's rectangle */
    vrw_cmd plain_copy;   /* a merged spot light's draw drawn plain (its programs missing) */
    vrw_cmd a1_copy;   /* A1 change 3: a draw whose table is computed */
    vrw_cmd fol_copy; int fol_stage = 0;   /* vrw86: the foliage draw as this mode draws it; 1 = its depth pass done, its colour pass next */
    vrw_cmd dz_copy;   /* vrw92: a depth-only draw as a light view's */
    for (uint32_t k = first; k < end; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (diag_skip && diag_hit(c, diag_skip)) continue;
        if (k == sm_k && k + 2u < end && sm_draw(ctx, job, k)) { k += 2u; mode = -1; continue; }   /* vrw224: VRW SMERGE */
        if (dz_cand(c)) DZ.draws[DZ.mode]++;   /* vrw93d: counted only (vrw92d's light view programs: no gain) */
        (void)dz_copy;
        if (FH.skip || FH.only) {   /* vrw88: the picture without its foliage / the foliage alone */
            const int f = fol_cand(c);
            if (FH.skip ? f : !f) continue;
            if (FH.only) FH.draws++;
        }
        if (SMK.skip || SMK.only) {   /* vrw189: the picture without its death smoke / the smoke alone */
            const int f = smk_cand(c);
            if (SMK.skip ? f : !f) continue;
            if (SMK.only) SMK.draws++;
        }
        if (vis_on) { vis_test(ctx, -1); vis_on = 0; }
        if (dm_now && c->veg == 3u && !FH.only && !SMK.only && dm_pair_ok(job, k, end) && dm_draw(ctx, job, k, hw, hh)) { k++; mode = -1; cull = -1; continue; }   /* vrw225: VRW DMERGE */
        if (gc_now && !c->is3d && c->fx == VRW_FX_LUT_CHANNEL && !FH.only && !SMK.only && gc_draw(ctx, job, c, hw, hh)) { mode = -1; cull = -1; continue; }   /* vrw228: VRW GRAIN */
        if (c->caster) {   /* vrw55: a light view's draw: depth tested and written, both sides, no stencil */
            if (!G.cast_ok || !job->u3d) { cast_lost++; continue; }
            const int sk = c->skin ? 1 : 0, m = 9 + sk;
            if (m != mode) { mode = m; sceGxmSetVertexProgram(ctx, G.vpc[sk]); sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f); }
            if (cull != 0) { cull = 0; sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE); }
            const unsigned cav = c->at_on && !c->at_redundant && c->textured && G.cat_ok ? 2u : 0u;   /* vrw126: a cut-out caster */
            SceGxmFragmentProgram *cf = program(cav, c, 0);
            if (!cf) continue;
            sceGxmSetFragmentProgram(ctx, cf);
            sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
            sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
            sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
            sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 255);
            void *vu = NULL;
            if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu) { no_uniform++; continue; }
            const float *u = job->u3d + VRW_U3D * c->u3d;
            sceGxmSetUniformDataF(vu, G.cu[sk].clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.cu[sk].dk, 0, 4, u + 16);
            if (sk) sceGxmSetUniformDataF(vu, G.cu[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            if (cav) {
                void *fu = NULL;
                if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; continue; }
                const float at[4] = { c->at_ref, u[17], 0.0f, 0.0f };
                sceGxmSetUniformDataF(fu, G.cat_u, 0, 4, at);
                sceGxmSetFragmentTexture(ctx, 0, vrw_gxm_ctex(&c->tex));
            }
            sceGxmSetVertexStream(ctx, 0, c->vbuf);
            sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
            draws3d++; draws++; cast_drawn++;
            continue;
        }
        if (c->spot && !c->lit && !c->spot_unlit) {   /* vrw_spot_light: a receiver again, lit per pixel by the spot light, added */
            if (!G.spot_ok || !job->spot || !job->ulit || !job->u3d || (c->spot_lo && !G.lo_ok)) { spot_lost++; continue; }
            const float *sp = job->spot + VRW_SPOT_FLOATS * (c->spot - 1u);
            const SceGxmTexture *smt = c->tsrc != VRW_SRC_TEXTURE && sp[7] > 0.5f ? target_texture(c->tsrc) : NULL;
            const int pat = sp[11] > 0.5f && job->spot_pattern, cut = c->at_on && !c->at_redundant;
            const unsigned v = (c->textured ? 1u : 0u) | (pat ? 2u : 0u) | (smt ? 4u : 0u) | (cut ? 8u : 0u);
            const int sk = c->skin ? 1 : 0, q4 = q4_use(c), m = q4 ? 21 : c->spot_lo ? 16 + sk : 11 + sk;   /* vrw193: 21 the 4-bone receiver */
            if (m != mode) { mode = m; sceGxmSetVertexProgram(ctx, q4 ? Q4.vp[Q4_SP] : c->spot_lo ? G.vpo[sk] : G.vps[sk]); sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f); }
            if (c->cull != cull) { cull = c->cull; sceGxmSetCullMode(ctx, cull == 1 ? SCE_GXM_CULL_CW : cull == 2 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE); }
            SceGxmFragmentProgram *sf = program(v, c, 0);
            if (!sf) continue;
            if (sp[36] <= sp[38]) {   /* only the cone's rectangle (in the pass's pixels, inside its own clip) */
                int cx0 = (int)(VOX + hw * (1.0f + sp[36])), cx1 = (int)(VOX + hw * (1.0f + sp[38])) + 1;
                int cy0 = (int)(VOY + hh * (1.0f - sp[39])), cy1 = (int)(VOY + hh * (1.0f - sp[37])) + 1;
                if (RCLIP_ON) { if (cx0 < (int)RCLIP[0]) cx0 = (int)RCLIP[0]; if (cy0 < (int)RCLIP[1]) cy0 = (int)RCLIP[1]; if (cx1 > (int)RCLIP[2]) cx1 = (int)RCLIP[2]; if (cy1 > (int)RCLIP[3]) cy1 = (int)RCLIP[3]; }
                if (cx0 < 0) cx0 = 0;
                if (cy0 < 0) cy0 = 0;
                if (cx1 < cx0 || cy1 < cy0) continue;
                sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, (unsigned)cx0, (unsigned)cy0, (unsigned)cx1, (unsigned)cy1);
                spot_clip = 1; spot_clipped++;
            }
            sceGxmSetFragmentProgram(ctx, sf);
            sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
            sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
            sceGxmSetFrontDepthWriteEnable(ctx, c->spot_lo ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);   /* vrw79: the light map's own depth */
            /* vrw75: the draw's stencil (only inside the light's volume, vrw_spot_light) */
            sceGxmSetFrontStencilFunc(ctx, gxm_cmp(c->st_func), gxm_stencil_op(c->st_fail), gxm_stencil_op(c->st_zfail), gxm_stencil_op(c->st_pass), c->st_mask, c->st_wmask);
            sceGxmSetFrontStencilRef(ctx, c->st_ref);
            if (c->textured) sceGxmSetFragmentTexture(ctx, 0, vrw_gxm_ctex(&c->tex));
            if (pat) sceGxmSetFragmentTexture(ctx, 1, vrw_gxm_ctex(&job->spot_pattern[c->spot - 1u]));
            if (smt) { sceGxmSetFragmentTexture(ctx, 2, smt); spot_shadowed++; }
            void *fu = NULL, *vu = NULL;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu || sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu) { no_uniform++; continue; }
            const float *u = job->u3d + VRW_U3D * c->u3d;
            const float mat[8] = { u[16], u[17], u[18], u[19], c->at_ref, 0.0f, 0.0f, 0.0f };
            sceGxmSetUniformDataF(fu, c->spot_lo ? G.o_s[v] : G.s_s[v], 0, VRW_SPOT_FS_FLOATS, sp);
            if (!c->spot_lo || G.o_m[v]) sceGxmSetUniformDataF(fu, c->spot_lo ? G.o_m[v] : G.s_m[v], 0, 8, mat);
            if (c->spot_lo) {   /* vrw126 */
                sceGxmSetUniformDataF(vu, G.ou[sk].clip, 0, 16, u);
                sceGxmSetUniformDataF(vu, G.ou[sk].world, 0, 12, job->ulit + 16u * c->u3d);
                sceGxmSetUniformDataF(vu, G.ou[sk].spot, 0, VRW_SPOT_FS_FLOATS, sp);
                if (sk) sceGxmSetUniformDataF(vu, G.ou[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            } else if (q4) {   /* vrw193 */
                sceGxmSetUniformDataF(vu, Q4.u[Q4_SP].clip, 0, 16, u);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_SP].world, 0, 12, job->ulit + 16u * c->u3d);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_SP].fog, 0, 4, u + 20);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_SP].bone, 0, 48, job->bones + 96u * (c->skin - 1u));
            } else {
            sceGxmSetUniformDataF(vu, G.su[sk].clip, 0, 16, u);
            sceGxmSetUniformDataF(vu, G.su[sk].world, 0, 12, job->ulit + 16u * c->u3d);
            sceGxmSetUniformDataF(vu, G.su[sk].fog, 0, 4, u + 20);
            if (sk) sceGxmSetUniformDataF(vu, G.su[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            }
            if (sk && !c->spot_lo) q4_count(c, Q4_SP, q4);
            sceGxmSetVertexStream(ctx, 0, c->vbuf);
            sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
            draws3d++; draws++; spot_drawn++;
            continue;
        }
        if (spot_clip) {   /* after a spot light's draws: the pass's own clip again */
            spot_clip = 0;
            if (RCLIP_ON) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, RCLIP[0], RCLIP[1], RCLIP[2], RCLIP[3]);
            else sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
        }
        if (c->proj) {   /* vrw32: a projected light's draw */
            if (!G.proj_ok || !job->proj || !job->ulit || !job->u3d) { proj_lost++; continue; }
            /* vrw55: its shadow (a light view's target); without the program or the target: unshadowed */
            const SceGxmTexture *smt = c->tsrc != VRW_SRC_TEXTURE ? target_texture(c->tsrc) : NULL;
            vrw_cmd pc_unshadowed;
            const vrw_cmd *pc = c;
            if (c->tsrc != VRW_SRC_TEXTURE && (!G.proj_sh_ok || !smt)) { proj_shadow_lost++; pc_unshadowed = *c; pc_unshadowed.tsrc = VRW_SRC_TEXTURE; pc = &pc_unshadowed; smt = NULL; }
            const int sk = c->skin ? 1 : 0, q4 = q4_use(c), m = q4 ? 22 : 5 + sk;   /* vrw193: 22 the 4-bone one */
            if (m != mode) { mode = m; sceGxmSetVertexProgram(ctx, q4 ? Q4.vp[Q4_P] : G.vpp[sk]); sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f); }
            if (c->cull != cull) { cull = c->cull; sceGxmSetCullMode(ctx, cull == 1 ? SCE_GXM_CULL_CW : cull == 2 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE); }
            SceGxmFragmentProgram *pf = program(0, pc, 1);
            if (!pf) continue;
            sceGxmSetFragmentProgram(ctx, pf);
            sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
            sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
            sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
            sceGxmSetFrontStencilFunc(ctx, gxm_cmp(c->st_func), gxm_stencil_op(c->st_fail), gxm_stencil_op(c->st_zfail), gxm_stencil_op(c->st_pass), c->st_mask, c->st_wmask);
            sceGxmSetFrontStencilRef(ctx, c->st_ref);
            sceGxmSetFragmentTexture(ctx, 0, vrw_gxm_ctex(&c->tex));
            const float *pp = job->proj + VRW_PROJ_FLOATS * (c->proj - 1u);
            void *fu = NULL, *vu = NULL;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu || sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu) { no_uniform++; continue; }
            sceGxmSetUniformDataF(fu, smt ? G.ps_k : G.p_k, 0, 4, pp + 40);
            if (smt) { sceGxmSetUniformDataF(fu, G.ps_sh, 0, VRW_PROJ_FLOATS - VRW_PROJ_VS_FLOATS, pp + VRW_PROJ_VS_FLOATS); sceGxmSetFragmentTexture(ctx, 1, smt); proj_shadowed++; }
            if (q4) {   /* vrw193 */
                sceGxmSetUniformDataF(vu, Q4.u[Q4_P].clip, 0, 16, job->u3d + VRW_U3D * c->u3d);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_P].world, 0, 12, job->ulit + 16u * c->u3d);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_P].proj, 0, VRW_PROJ_VS_FLOATS, pp);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_P].bone, 0, 48, job->bones + 96u * (c->skin - 1u));
            } else {
            sceGxmSetUniformDataF(vu, G.pu[sk].clip, 0, 16, job->u3d + VRW_U3D * c->u3d);
            sceGxmSetUniformDataF(vu, G.pu[sk].world, 0, 12, job->ulit + 16u * c->u3d);
            sceGxmSetUniformDataF(vu, G.pu[sk].proj, 0, VRW_PROJ_VS_FLOATS, pp);   /* vrw55: uProj[11]; the shadow's floats are the fragment program's */
            if (sk) sceGxmSetUniformDataF(vu, G.pu[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            }
            if (sk) q4_count(c, Q4_P, q4);
            sceGxmSetVertexStream(ctx, 0, c->vbuf);
            sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
            draws3d++; draws++; proj_drawn++;
            continue;
        }
        if (c->spot && (c->lit || c->spot_unlit) && !(c->is3d && c->env && c->mfx)) {   /* vrw_spot_light: a lit (vrw68: or unlit static) draw lit by a spot light in the same draw */
            const int ul = c->spot_unlit != 0;
            if (!G.lspot_ok || (ul && !G.uspot_ok) || !job->spot || !job->ulit || !job->u3d || (!ul && !job->lsets)) { spot_merged_lost++; plain_copy = *c; plain_copy.spot = 0; plain_copy.tsrc = VRW_SRC_TEXTURE; c = &plain_copy; goto plain; }
            const float *sp = job->spot + VRW_SPOT_FLOATS * (c->spot - 1u);
            /* vrw79: its light from the light map (tsrc), read bilinear */
            const SceGxmTexture *lbt = c->tsrc != VRW_SRC_TEXTURE ? target_texture(c->tsrc) : NULL;
            if (!lbt) { spot_merged_lost++; plain_copy = *c; plain_copy.spot = 0; plain_copy.spot_unlit = 0; plain_copy.tsrc = VRW_SRC_TEXTURE; c = &plain_copy; goto plain; }
            SceGxmTexture lbx = *lbt;
            sceGxmTextureSetMinFilter(&lbx, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&lbx, SCE_GXM_TEXTURE_FILTER_LINEAR);
            const int at = c->at_on && !c->at_redundant;
            const unsigned v = (c->textured ? 1u : 0u) | (at ? 2u : 0u) | (c->fog ? 4u : 0u);
            const int sk = c->skin ? 1 : 0, q4 = !ul && q4_use(c), m = q4 ? 23 : ul ? 15 : 13 + sk;   /* vrw193: 23 the 4-bone one */
            if (m != mode) { mode = m; sceGxmSetVertexProgram(ctx, q4 ? Q4.vp[Q4_LS] : ul ? G.vpu : G.vpl[sk]); sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f); }
            if (c->cull != cull) { cull = c->cull; sceGxmSetCullMode(ctx, cull == 1 ? SCE_GXM_CULL_CW : cull == 2 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE); }
            SceGxmFragmentProgram *lf = program(v, c, 1);
            if (!lf) continue;
            sceGxmSetFragmentProgram(ctx, lf);
            sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
            sceGxmSetFrontDepthFunc(ctx, c->ztest ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS);
            sceGxmSetFrontDepthWriteEnable(ctx, c->zwrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
            sceGxmSetFrontStencilFunc(ctx, gxm_cmp(c->st_func), gxm_stencil_op(c->st_fail), gxm_stencil_op(c->st_zfail), gxm_stencil_op(c->st_pass), c->st_mask, c->st_wmask);
            sceGxmSetFrontStencilRef(ctx, c->st_ref);
            if (c->textured) sceGxmSetFragmentTexture(ctx, 0, vrw_gxm_ctex(&c->tex));
            sceGxmSetFragmentTexture(ctx, 1, &lbx);
            if (c->vis) { if (VIS.on) { vis_test(ctx, (int)c->vis - 1); vis_on = 1; } else VIS.lost++; }   /* glare */
            void *fu = NULL, *vu = NULL;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu || sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu) { no_uniform++; continue; }
            const float *u = job->u3d + VRW_U3D * c->u3d, *w = job->ulit + 16u * c->u3d;
            const float mat[8] = { u[16], u[17], u[18], u[19], c->at_ref, 0.0f, 0.0f, 0.0f };
            const unsigned sh_ = spot_half(c);   /* vrw73 */
            static const float two[4] = { 2.0f, 2.0f, 2.0f, 1.0f };   /* vrw126: the map holds the light clamped (the colour / 2 in it), x 2 as the game's doubling */
            sceGxmSetUniformDataF(fu, sh_ ? G.l_sh[v] : G.l_s[v], 0, 4, two);
            sceGxmSetUniformDataF(fu, sh_ ? G.l_mh[v] : G.l_m[v], 0, 8, mat);
            if (v & 4u) sceGxmSetUniformDataF(fu, sh_ ? G.l_fogh[v] : G.l_fog[v], 0, 4, u + 24);
            if (ul) {
                sceGxmSetUniformDataF(vu, G.usu.clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.usu.mat, 0, 4, u + 16);
                if (G.usu.world) sceGxmSetUniformDataF(vu, G.usu.world, 0, 12, w);
                sceGxmSetUniformDataF(vu, G.usu.fog, 0, 4, u + 20);
                if (G.usu.spot) sceGxmSetUniformDataF(vu, G.usu.spot, 0, 32, sp);
                sceGxmSetVertexStream(ctx, 0, c->vbuf);
                sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
                draws3d++; draws++; spot_merged++; spot_merged_unlit++;
                continue;
            }
            static const float uv_id[8] = { 1, 0, 0, 0, 0, 1, 0, 0 };
            if (q4) {   /* vrw193 */
                sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].clip, 0, 16, u); sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].mat, 0, 4, u + 16);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].world, 0, 12, w); sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].surf, 0, 4, w + 12);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].fog, 0, 4, u + 20); sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].uv, 0, 8, uv_id);
                if (Q4.u[Q4_LS].spot) sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].spot, 0, 32, sp);
                sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].light, 0, VRW_LSET_FLOATS, job->lsets + VRW_LSET_FLOATS * (c->lit - 1u));
                sceGxmSetUniformDataF(vu, Q4.u[Q4_LS].bone, 0, 48, job->bones + 96u * (c->skin - 1u));
                q4_count(c, Q4_LS, 1);
                sceGxmSetVertexStream(ctx, 0, c->vbuf);
                sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
                draws3d++; draws++; spot_merged++;
                continue;
            }
            if (sk) q4_count(c, Q4_LS, 0);
            sceGxmSetUniformDataF(vu, G.lsu[sk].clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.lsu[sk].mat, 0, 4, u + 16);
            sceGxmSetUniformDataF(vu, G.lsu[sk].world, 0, 12, w); sceGxmSetUniformDataF(vu, G.lsu[sk].surf, 0, 4, w + 12);
            sceGxmSetUniformDataF(vu, G.lsu[sk].fog, 0, 4, u + 20); sceGxmSetUniformDataF(vu, G.lsu[sk].uv, 0, 8, uv_id);
            if (G.lsu[sk].spot) sceGxmSetUniformDataF(vu, G.lsu[sk].spot, 0, 32, sp);
            sceGxmSetUniformDataF(vu, G.lsu[sk].light, 0, VRW_LSET_FLOATS, job->lsets + VRW_LSET_FLOATS * (c->lit - 1u));
            if (sk) sceGxmSetUniformDataF(vu, G.lsu[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            sceGxmSetVertexStream(ctx, 0, c->vbuf);
            sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
            draws3d++; draws++; spot_merged++;
            continue;
        }
    plain:;
        if (c->is3d && !c->clear && !c->caster && !c->proj && !c->spot && !c->env && !c->vis && !c->fogsoft && !fx_index(c) && job->u3d && inv_blend(c)) {   /* vrw206 */
            const int inv = job->u3d[VRW_U3D * c->u3d + 19u] == 0.0f;
            if (inv) INV.cand++;
            if (hw == 0.5f * (float)SCENE_W && hh == 0.5f * (float)SCENE_H) {   /* the picture's size: its area (diagnostic) */
                const double a = inv_area(job, c, hw, hh);
                if (a < 0.0) INV.unmeasured++; else { INV.measured++; if (inv) INV.px_zero += a; else INV.px_seen += a; }
            }
            if (inv && inv_on()) { INV.skipped++; continue; }
        }
        if (FOL.mode == 2u && !diag_skip && fol_cand(c)) {   /* vrw86 (mode 2 unused since vrw87d) */
            fol_copy = *c;
            if (FOL.mode == 2u) { fol_copy.at_on = 0; fol_copy.zwrite = 0; FOL.draws[2]++; }
            else if (!fol_stage) { fol_copy.colour_mask = 0; fol_copy.blend_on = 0; fol_stage = 1; k--; FOL.draws[1]++; }   /* the depth pass; the same command again next */
            else { fol_copy.at_on = 0; fol_copy.zwrite = 0; fol_stage = 0; }   /* the colour pass: depth less-equal passes its own depth */
            c = &fol_copy;
        }
        if ((a1m & 4u) && a1_ramp_ok && !c->is3d && c->fx == VRW_FX_LUT_CHANNEL && c->textured && job->fx && a1_is_ramp(&job->fx[c->fx_slot])) {
            a1_copy = *c; a1_copy.fx = A1_FX_RAMP; c = &a1_copy; a1_ramp_draws++;   /* A1 change 3 */
        }
        const int lit = c->lit != 0;
        const int env = c->is3d && c->env && c->mfx;   /* vrw52: an environment-map pass */
        if (env && (!G.env_ok || !job->mfx || !job->ulit)) { env_lost++; continue; }
        const int tex = c->textured;
        /* fix 1 (vrw21): a redundant alpha test is not run; phases 1 and 3 run it, phase 4 drops every 3D one */
        const int fsoft = c->is3d && c->fogsoft && SF.ok && SF.dsm_ok;   /* vrw114: its own program, no test, no fog */
        if (c->is3d && c->fogsoft && !fsoft) SF.unready++;
        const int at = !fsoft && c->at_on && !(c->at_redundant && ab != 1u && ab != 3u) && !(c->is3d && ab == 4u);
        const int fog = !fsoft && c->is3d && c->fog;
        const int q4 = c->is3d && q4_use(c);   /* vrw193: the 4-bone programs (modes 24 environment map, 25 lit, 26 unlit) */
        const int m = c->is3d ? (q4 ? (env ? 24 : lit ? 25 : 26) : env ? 7 + (c->skin ? 1 : 0) : (c->skin ? 2 : 1) + (lit ? 2 : 0)) : 0;
        if (m != mode) {
            mode = m;
            sceGxmSetVertexProgram(ctx, mode == 24 ? Q4.vp[Q4_E] : mode == 25 ? Q4.vp[Q4_L] : mode == 26 ? Q4.vp[Q4_S] :
                                   mode == 8 ? G.vpe[1] : mode == 7 ? G.vpe[0] : mode == 4 ? G.vp6 : mode == 3 ? G.vp5 : mode == 2 ? G.vp4 : mode ? G.vp3 : G.vp2);
            if (mode) sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f); else sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0, 1);
        }
        const unsigned variant = (tex ? 1u : 0u) | (at ? 2u : 0u) | (tex ? (c->wrap & 3u) << 2 : 0u)
                                 | (at && c->at_gt && !c->at_lt && !c->at_eq ? 16u : 0u) | (fog ? 32u : 0u);
        const int want_cull = c->is3d ? c->cull : 0;
        if (want_cull != cull) { cull = want_cull; sceGxmSetCullMode(ctx, cull == 1 ? SCE_GXM_CULL_CW : cull == 2 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE); }
        SceGxmFragmentProgram *fp = program(variant, c, lit);
        if (!fp) continue;
        sceGxmSetFragmentProgram(ctx, fp);
        if (fsoft) {   /* vrw114 */
            void *fu = NULL;
            if (!job->u3d || sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; continue; }
            sceGxmSetUniformDataF(fu, SF.u, 0, 4, job->u3d + VRW_U3D * c->u3d + 24u);
            sceGxmSetFragmentTexture(ctx, 1, &SF.dsm);
            SF.draws++;
        }
        sceGxmSetFrontPolygonMode(ctx, c->lines ? SCE_GXM_POLYGON_MODE_LINE : SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
        sceGxmSetFrontDepthFunc(ctx, c->ztest == 2u && !c->is3d ? SCE_GXM_DEPTH_FUNC_GREATER : c->ztest ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS);   /* vrw111: 2 an effect draw's greater */
        sceGxmSetFrontDepthWriteEnable(ctx, c->zwrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetFrontStencilFunc(ctx, gxm_cmp(c->st_func), gxm_stencil_op(c->st_fail), gxm_stencil_op(c->st_zfail),
                                  gxm_stencil_op(c->st_pass), c->st_mask, c->st_wmask);
        sceGxmSetFrontStencilRef(ctx, c->st_ref);
        const unsigned xv = fx_index(c);
        if (!c->is3d && c->fx == VRW_FX_FOG_SLICE && xv != 7u) { fx_no_target++; continue; }   /* vrw110: no slice program: dropped */
        const vrw_fx_param *xp = (xv || c->tsrc) && job->fx ? &job->fx[c->fx_slot] : NULL;
        if (tex && c->tsrc != VRW_SRC_TEXTURE && !c->spot) {   /* vrw29: a target drawn earlier in the frame (a spot light's draw: its shadow) */
            const SceGxmTexture *tt = target_texture(c->tsrc);
            if (!tt || !xp) { fx_no_target++; continue; }
            SceGxmTexture t = *tt;
            const SceGxmTextureFilter f = xp->filter == VRW_FILTER_LINEAR ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
            sceGxmTextureSetMinFilter(&t, f); sceGxmTextureSetMagFilter(&t, f);
            sceGxmTextureSetUAddrMode(&t, fx_addr(xp->addr_u, sceGxmTextureGetWidth(&t)));
            sceGxmTextureSetVAddrMode(&t, fx_addr(xp->addr_v, sceGxmTextureGetHeight(&t)));
            if (xp->pad & 1u) sceGxmTextureSetFormat(&t, SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR);   /* postfx (vrw_fx_alpha_one): the colour only, alpha 1 */
            sceGxmSetFragmentTexture(ctx, 0, &t);
        } else if (tex) sceGxmSetFragmentTexture(ctx, 0, vrw_gxm_ctex(&c->tex));
        if (xv) {   /* vrw29: the effect program's table and factors */
            if (!xp) { fx_no_target++; continue; }
            if (xv <= 2u) {
                SceGxmTexture lt;
                if (sceGxmTextureInitLinear(&lt, xp->lut, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 256, 1, 0) < 0) { fx_no_target++; continue; }
                sceGxmTextureSetMinFilter(&lt, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&lt, SCE_GXM_TEXTURE_FILTER_POINT);
                sceGxmTextureSetUAddrMode(&lt, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&lt, SCE_GXM_TEXTURE_ADDR_CLAMP);
                sceGxmSetFragmentTexture(ctx, 1, &lt);
            }
            void *fu = NULL;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; continue; }
            sceGxmSetUniformDataF(fu, G.x_k[xv - 1u], 0, 4, xp->k);
            if (G.x_sel[xv - 1u]) sceGxmSetUniformDataF(fu, G.x_sel[xv - 1u], 0, 4, xp->sel);
            fx_draws++;
            if (xv == 6u) noise_draws++;
            if (xv == 7u) fog_slice_draws++;
        } else if (at || (variant & 32u)) {
            void *fu = NULL;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; continue; }
            const unsigned hf = half_use(c);
            if (at) { const float t[4] = { c->at_lt, c->at_eq, c->at_gt, c->at_ref }; sceGxmSetUniformDataF(fu, SMK.only ? SMK.u_test[variant | 1u] : FH.only ? FH.u_test[variant] : hf ? G.u_testh[variant] : G.u_test[variant], 0, 4, t); }
            if (variant & 32u) sceGxmSetUniformDataF(fu, SMK.only ? SMK.u_fog[variant | 1u] : FH.only ? FH.u_fog[variant] : hf ? G.u_fogcolh[variant] : G.u_fogcol[variant], 0, 4, job->u3d + VRW_U3D * c->u3d + 24u);
        }
        if (c->vis) { if (VIS.on) { vis_test(ctx, (int)c->vis - 1); vis_on = 1; } else VIS.lost++; }   /* glare */
        if (c->is3d) {
            void *vu = NULL;
            if (!job->u3d || sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu) { no_uniform++; continue; }
            const float *u = job->u3d + VRW_U3D * c->u3d;
            /* vrw52: the draw's material-effect parameters (a transformed uv: rows 0, 1), else the identity */
            static const float uv_identity[8] = { 1, 0, 0, 0, 0, 1, 0, 0 };
            static const float no_lights[VRW_LSET_FLOATS] = { 0 };   /* no light: its count [67] is 0 */
            const float *fx = c->mfx && job->mfx ? job->mfx + VRW_MFX_FLOATS * (c->mfx - 1u) : uv_identity;
            if (q4) {   /* vrw193: the same uniforms as the 8-bone programs below, bones 0-3 */
                const unsigned k = env ? Q4_E : lit ? Q4_L : Q4_S;
                if (env) {
                    sceGxmSetUniformDataF(vu, Q4.u[k].clip, 0, 16, u); sceGxmSetUniformDataF(vu, Q4.u[k].world, 0, 12, job->ulit + 16u * c->u3d);
                    sceGxmSetUniformDataF(vu, Q4.u[k].light, 0, VRW_LSET_FLOATS, lit ? job->lsets + VRW_LSET_FLOATS * (c->lit - 1u) : no_lights);
                    sceGxmSetUniformDataF(vu, Q4.u[k].env, 0, VRW_MFX_FLOATS, fx); sceGxmSetUniformDataF(vu, Q4.u[k].fog, 0, 4, u + 20);
                    env_drawn++;
                } else if (lit) {
                    const float *w = job->ulit + 16u * c->u3d;
                    sceGxmSetUniformDataF(vu, Q4.u[k].clip, 0, 16, u); sceGxmSetUniformDataF(vu, Q4.u[k].mat, 0, 4, u + 16);
                    sceGxmSetUniformDataF(vu, Q4.u[k].world, 0, 12, w); sceGxmSetUniformDataF(vu, Q4.u[k].surf, 0, 4, w + 12);
                    sceGxmSetUniformDataF(vu, Q4.u[k].fog, 0, 4, u + 20); sceGxmSetUniformDataF(vu, Q4.u[k].uv, 0, 8, fx);
                    const float *ls = job->lsets + VRW_LSET_FLOATS * (c->lit - 1u);
                    if (ab == 2u || ab == 3u) {   /* fix 2 off: all four lights computed */
                        float all[VRW_LSET_FLOATS]; memcpy(all, ls, sizeof all); all[67] = 4.0f;
                        sceGxmSetUniformDataF(vu, Q4.u[k].light, 0, VRW_LSET_FLOATS, all);
                    } else sceGxmSetUniformDataF(vu, Q4.u[k].light, 0, VRW_LSET_FLOATS, ls);
                } else {
                    sceGxmSetUniformDataF(vu, Q4.u[k].clip, 0, 16, u); sceGxmSetUniformDataF(vu, Q4.u[k].mat, 0, 4, u + 16); sceGxmSetUniformDataF(vu, Q4.u[k].fog, 0, 4, u + 20);
                    sceGxmSetUniformDataF(vu, Q4.u[k].uv, 0, 8, fx);
                }
                sceGxmSetUniformDataF(vu, Q4.u[k].bone, 0, 48, job->bones + 96u * (c->skin - 1u));
                q4_count(c, k, 1);
            } else if (env) {
                const unsigned sk = c->skin ? 1u : 0u;
                if (sk) q4_count(c, Q4_E, 0);
                sceGxmSetUniformDataF(vu, G.eu[sk].clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.eu[sk].world, 0, 12, job->ulit + 16u * c->u3d);
                sceGxmSetUniformDataF(vu, G.eu[sk].light, 0, VRW_LSET_FLOATS, lit ? job->lsets + VRW_LSET_FLOATS * (c->lit - 1u) : no_lights);
                sceGxmSetUniformDataF(vu, G.eu[sk].env, 0, VRW_MFX_FLOATS, fx); sceGxmSetUniformDataF(vu, G.eu[sk].fog, 0, 4, u + 20);
                if (sk) sceGxmSetUniformDataF(vu, G.eu[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
                env_drawn++;
            } else if (lit) {
                const unsigned sk = c->skin ? 1u : 0u; const float *w = job->ulit + 16u * c->u3d;
                if (sk) q4_count(c, Q4_L, 0);
                sceGxmSetUniformDataF(vu, G.lu[sk].clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.lu[sk].mat, 0, 4, u + 16);
                sceGxmSetUniformDataF(vu, G.lu[sk].world, 0, 12, w); sceGxmSetUniformDataF(vu, G.lu[sk].surf, 0, 4, w + 12);
                sceGxmSetUniformDataF(vu, G.lu[sk].fog, 0, 4, u + 20); sceGxmSetUniformDataF(vu, G.lu[sk].uv, 0, 8, fx);
                const float *ls = job->lsets + VRW_LSET_FLOATS * (c->lit - 1u);
                if (ab == 2u || ab == 3u) {   /* fix 2 off: all four lights computed */
                    float all[VRW_LSET_FLOATS]; memcpy(all, ls, sizeof all); all[67] = 4.0f;
                    sceGxmSetUniformDataF(vu, G.lu[sk].light, 0, VRW_LSET_FLOATS, all);
                } else sceGxmSetUniformDataF(vu, G.lu[sk].light, 0, VRW_LSET_FLOATS, ls);
                if (sk) sceGxmSetUniformDataF(vu, G.lu[sk].bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            } else if (c->skin) {
                q4_count(c, Q4_S, 0);
                sceGxmSetUniformDataF(vu, G.s_clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.s_mat, 0, 4, u + 16); sceGxmSetUniformDataF(vu, G.s_fog, 0, 4, u + 20);
                sceGxmSetUniformDataF(vu, G.s_uv, 0, 8, fx);
                sceGxmSetUniformDataF(vu, G.s_bone, 0, 96, job->bones + 96u * (c->skin - 1u));
            } else {
                sceGxmSetUniformDataF(vu, G.u_clip, 0, 16, u); sceGxmSetUniformDataF(vu, G.u_mat, 0, 4, u + 16); sceGxmSetUniformDataF(vu, G.u_fog, 0, 4, u + 20);
                sceGxmSetUniformDataF(vu, G.u_uv, 0, 8, fx);
            }
            if (!(!q4 && !env && !lit && !c->skin && !xv && tr_draw(ctx, c, fx))) {   /* vrw220: a mostly empty texture's draw, clipped (VRW TRIM) */
                sceGxmSetVertexStream(ctx, 0, c->vbuf);
                sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, c->ibuf, c->nidx);
            }
            draws3d++;
        } else {
            sceGxmSetVertexStream(ctx, 0, job->vtx + c->first_vtx);
            sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, job->idx + c->first_idx, c->nidx);
        }
        draws++;
    }
    if (vis_on) vis_test(ctx, -1);
}

/* the state every scene starts with (the draws set the rest); hw, hh: half the target's size */
static void scene_state(SceGxmContext *ctx, float hw, float hh){
    sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0, 1);
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED); sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 255);
    sceGxmSetFrontFragmentProgramEnable(ctx, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    if (RCLIP_ON) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, RCLIP[0], RCLIP[1], RCLIP[2], RCLIP[3]);   /* only the pass's rectangle */
    else sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
}
/* a full-target quad of one colour (R, G, B, A 0..1) */
static void fill(SceGxmContext *ctx, const float rgba[4]){
    sceGxmSetVertexProgram(ctx, G.vp); sceGxmSetFragmentProgram(ctx, ms_cur ? G.fpm[ms_cur] : G.fp);
    void *fu = NULL;
    if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) >= 0 && fu) {
        sceGxmSetUniformDataF(fu, G.u_colour, 0, 4, rgba);
        sceGxmSetVertexStream(ctx, 0, G.quad);
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
    } else no_uniform++;
}
/* the commands [first, end) into `cs` (w x h, render target `rt`, depth/stencil `ds` or NULL):
 * first cleared to `clear_rgba` when `clear`, else black when `black`; 1 = issued (EndScene with
 * `done`) */
/* ---- vrw173 (diagnostic): the GPU's own time, every frame (VRW GPUT) ----
 * The old timing (SCENE_TIME_EVERY: every 60th frame, each scene between two sceGxmFinish) counts the render thread's
 * building of the scene and the drains, and stalls that frame (vrw170d at the theatre: "gpu 21.8 ms" in 18.7 ms frames).
 * Here nothing waits: every scene ends with a notification of its own (words 384..447 of the notification region; the
 * frame's last scene keeps the display slot's), and a watcher thread (gpu_watch) waits for them in order and stamps
 * each one's end. A scene's GPU time = its end - max(the previous scene's end, the moment it was handed over by
 * sceGxmEndScene): the GPU works scene after scene, and a scene's pixels start only once it is handed over. Per frame
 * (up to the scene carrying the display notification): GPU busy, the frame's wall time between two such ends, idle =
 * wall - busy; per kind of scene (picture, screen, effect target by size) the busy ms. */
#include <psp2/kernel/threadmgr.h>
#define GT_RING 256u
#define GT_NOTES 64u
#define GT_NOTE_FIRST 384u
typedef struct { volatile unsigned int *addr; unsigned value; uint16_t w, h; uint8_t tag, frame_end; uint64_t t_sub; } gt_rec;
static gt_rec GTR[GT_RING];
static uint32_t gt_w __attribute__((aligned(64)));
static uint32_t gt_r __attribute__((aligned(64)));
static volatile unsigned int *gt_region; static unsigned gt_val, gt_slot; static SceUID gt_sem = -1; static int gt_state;
static unsigned gt_tag = 9u;   /* the scene loop's kind (SEG_*) of the scene being built; 9 other */
#define GT_KEYS 16u
static struct { uint64_t frames, scenes, busy_us, wall_us, dropped, max_busy, lost; uint32_t key[GT_KEYS]; uint64_t kus[GT_KEYS], kn[GT_KEYS]; uint32_t fb[300]; } GTS;
static void gt_report(void){
    const double f = GTS.frames ? (double)GTS.frames : 1.0;
    uint32_t v[300]; const unsigned n = GTS.frames < 300u ? (unsigned)GTS.frames : 300u; memcpy(v, GTS.fb, n * sizeof v[0]);
    for (unsigned i = 1; i < n; i++) { const uint32_t x = v[i]; unsigned j = i; while (j && v[j - 1] > x) { v[j] = v[j - 1]; j--; } v[j] = x; }
    const double p50 = n ? v[n / 2u] / 1000.0 : 0.0, p95 = n ? v[(n * 95u) / 100u] / 1000.0 : 0.0;
    char ks[640]; size_t kl = 0; ks[0] = 0;
    for (unsigned i = 0; i < GT_KEYS && GTS.key[i]; i++) {
        const uint32_t k = GTS.key[i], tag = k >> 24, w = k >> 12 & 0xFFFu, h = k & 0xFFFu;
        kl += (size_t)snprintf(ks + kl, sizeof ks - kl, " %s%ux%u=%.3f/%.1f", tag == 0u ? "picture:" : tag == 1u ? "screen:" : tag == 2u ? "target:" : "other:", w, h,
                               (double)GTS.kus[i] / f / 1000.0, (double)GTS.kn[i] / f);
    }
    fprintf(stderr, "VRW GPUT frames=%llu wall_ms=%.3f gpu_busy_ms=%.3f idle_ms=%.3f busy_pct=%.1f busy_p50=%.3f busy_p95=%.3f busy_max=%.3f scenes=%.1f dropped=%llu "
            "| busy ms/scenes a frame by scene:%s\n",
            (unsigned long long)GTS.frames, (double)GTS.wall_us / f / 1000.0, (double)GTS.busy_us / f / 1000.0, (double)(GTS.wall_us > GTS.busy_us ? GTS.wall_us - GTS.busy_us : 0u) / f / 1000.0,
            GTS.wall_us ? 100.0 * (double)GTS.busy_us / (double)GTS.wall_us : 0.0, p50, p95, (double)GTS.max_busy / 1000.0, (double)GTS.scenes / f, (unsigned long long)GTS.dropped, ks);
    memset(&GTS, 0, sizeof GTS);
}
/* vrw230: the tour point's GPU, from the same notifications (no drains): the render thread asks (gpt_cmd 1 start, 2 end), the
 * watcher sums whole frames and the scenes by kind and size, and at the end appends one row to run/points-gpu.csv */
#define GPT_FRAMES 1024u
static struct { int on; uint64_t frames, busy, wall, max; uint32_t key[GT_KEYS]; uint64_t kus[GT_KEYS], kn[GT_KEYS]; uint32_t fb[GPT_FRAMES]; } GPT;
static volatile int gpt_cmd; static volatile unsigned gpt_zone; static volatile float gpt_task_ms; static unsigned gpt_rows;
static FILE *pt_open(const char *leaf, const char *header){
    char path[128]; snprintf(path, sizeof path, "ux0:data/sho_native/run/%s", leaf);
    FILE *t = fopen(path, "rb"); const int fresh = !t; if (t) fclose(t);
    FILE *f = fopen(path, "ab");
    if (f && fresh) fprintf(f, "%s", header);
    return f;
}
static void gpt_write(void){
    const double fr = GPT.frames ? (double)GPT.frames : 1.0;
    static uint32_t v[GPT_FRAMES]; const unsigned n = GPT.frames < GPT_FRAMES ? (unsigned)GPT.frames : GPT_FRAMES; memcpy(v, GPT.fb, n * sizeof v[0]);
    for (unsigned i = 1; i < n; i++) { const uint32_t x = v[i]; unsigned j = i; while (j && v[j - 1] > x) { v[j] = v[j - 1]; j--; } v[j] = x; }
    double pic = 0, pics = 0, tgt = 0, scr = 0, oth = 0; char ks[640]; size_t kl = 0; ks[0] = 0;
    for (unsigned i = 0; i < GT_KEYS && GPT.key[i]; i++) {
        const uint32_t k = GPT.key[i], tag = k >> 24; const double ms = (double)GPT.kus[i] / fr / 1000.0;
        if (tag == 0u) { pic += ms; pics += (double)GPT.kn[i] / fr; } else if (tag == 1u) scr += ms; else if (tag == 2u) tgt += ms; else oth += ms;
        kl += (size_t)snprintf(ks + kl, sizeof ks - kl, "%s%s%ux%u=%.3f/%.1f", i ? ";" : "", tag == 0u ? "picture:" : tag == 1u ? "screen:" : tag == 2u ? "target:" : "other:",
                               (unsigned)(k >> 12 & 0xFFFu), (unsigned)(k & 0xFFFu), ms, (double)GPT.kn[i] / fr);
    }
    FILE *f = pt_open("points-gpu.csv", "row,zone,frames,wall_ms,gpu_busy_ms,gpu_idle_ms,busy_p50,busy_p95,busy_max,render_thread_ms,picture_ms,picture_scenes,targets_ms,screen_ms,other_ms,scenes\n");
    if (f) {
        fprintf(f, "%u,%u,%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,%.3f,%.3f,%.3f,%s\n", gpt_rows, (unsigned)gpt_zone, (unsigned long long)GPT.frames,
                (double)GPT.wall / fr / 1000.0, (double)GPT.busy / fr / 1000.0, (double)(GPT.wall > GPT.busy ? GPT.wall - GPT.busy : 0u) / fr / 1000.0,
                n ? v[n / 2u] / 1000.0 : 0.0, n ? v[(n * 95u) / 100u] / 1000.0 : 0.0, (double)GPT.max / 1000.0, (double)gpt_task_ms, pic, pics, tgt, scr, oth, ks);
        fclose(f);
    }
    gpt_rows++;
}
static int gt_entry(SceSize a, void *argp){
    (void)a; (void)argp;
    uint64_t last_end = 0, last_frame = 0, fbusy = 0;
    for (;;) {
        if (sceKernelWaitSema(gt_sem, 1, NULL) < 0) return 0;
        while (gt_r != __atomic_load_n(&gt_w, __ATOMIC_ACQUIRE)) {
            const gt_rec e = GTR[gt_r % GT_RING];
            /* vrw233: polled with a limit (was sceGxmNotificationWait: one notification that never came stopped the watcher
             * for good at the 21st tour point of vrw232; points-gpu.csv had 21 rows of 222) */
            { unsigned spins = 0; while ((int32_t)(*(volatile uint32_t *)e.addr - e.value) < 0 && spins < 2500u) { sceKernelDelayThread(200); spins++; }
              if (spins >= 2500u) { GTS.lost++; fprintf(stderr, "VRW GPUT lost notification tag=%u %ux%u frame_end=%d value=%u now=%u lost=%llu\n", (unsigned)e.tag, (unsigned)e.w, (unsigned)e.h, (int)e.frame_end,
                                            (unsigned)e.value, (unsigned)*(volatile uint32_t *)e.addr, (unsigned long long)GTS.lost); } }
            const uint64_t t = sceKernelGetProcessTimeWide();
            const uint64_t start = e.t_sub > last_end ? e.t_sub : last_end;
            const uint64_t busy = t > start ? t - start : 0u;
            last_end = t; fbusy += busy; GTS.scenes++;
            const uint32_t key = (uint32_t)e.tag << 24 | (uint32_t)(e.w & 0xFFFu) << 12 | (uint32_t)(e.h & 0xFFFu);
            for (unsigned i = 0; i < GT_KEYS; i++) if (!GTS.key[i] || GTS.key[i] == key) { GTS.key[i] = key; GTS.kus[i] += busy; GTS.kn[i]++; break; }
            if (GPT.on) for (unsigned i = 0; i < GT_KEYS; i++) if (!GPT.key[i] || GPT.key[i] == key) { GPT.key[i] = key; GPT.kus[i] += busy; GPT.kn[i]++; break; }   /* vrw230 */
            if (e.frame_end) {
                if (gpt_cmd == 1) { memset(&GPT, 0, sizeof GPT); GPT.on = 1; gpt_cmd = 0; }   /* vrw230 */
                else if (gpt_cmd == 2) { if (GPT.on) gpt_write(); GPT.on = 0; gpt_cmd = 0; }
                else if (GPT.on && last_frame && t - last_frame < 200000u) {
                    if (GPT.frames < GPT_FRAMES) GPT.fb[GPT.frames] = (uint32_t)fbusy;
                    GPT.frames++; GPT.busy += fbusy; GPT.wall += t - last_frame; if (fbusy > GPT.max) GPT.max = fbusy;
                }
                if (last_frame && t - last_frame < 200000u) {
                    if (GTS.frames < 300u) GTS.fb[GTS.frames] = (uint32_t)fbusy;
                    GTS.frames++; GTS.busy_us += fbusy; GTS.wall_us += t - last_frame; if (fbusy > GTS.max_busy) GTS.max_busy = fbusy;
                    if (GTS.frames == 300u) gt_report();
                }
                last_frame = t; fbusy = 0;
            }
            __atomic_store_n(&gt_r, gt_r + 1u, __ATOMIC_RELEASE);
        }
    }
}
static int gt_start(void){
    gt_state = -1;
    gt_region = sceGxmGetNotificationRegion();
    if (!gt_region) return 0;
    for (unsigned i = 0; i < GT_NOTES; i++) gt_region[GT_NOTE_FIRST + i] = 0;
    gt_sem = sceKernelCreateSema("vrw_gput", 0, 0, 100000, NULL);
    if (gt_sem < 0) return 0;
    const SceUID t = sceKernelCreateThread("vrw_gpu_watch", gt_entry, 0x10000100, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) { fprintf(stderr, "VRW GPUT watcher refused %08X\n", (unsigned)t); return 0; }
    fprintf(stderr, "VRWG THREAD vrw_gpu_watch tid=%08X priority=10000100 mask=%X\n", (unsigned)t, (unsigned)(SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2));
    gt_state = 1;
    return 1;
}
/* sceGxmEndScene with a notification to time it (the given one when there is one: the frame's last scene) */
static int gt_end_scene(SceGxmContext *ctx, SceGxmNotification *done, unsigned w, unsigned h){
    if (!gt_state) (void)gt_start();
    if (gt_state <= 0 || gt_w - __atomic_load_n(&gt_r, __ATOMIC_ACQUIRE) >= GT_RING || gt_w - __atomic_load_n(&gt_r, __ATOMIC_ACQUIRE) >= GT_NOTES - 4u) {
        if (gt_state > 0) GTS.dropped++;
        return sceGxmEndScene(ctx, NULL, done);
    }
    SceGxmNotification own, *n = done;
    if (!n) { own.address = gt_region + GT_NOTE_FIRST + gt_slot++ % GT_NOTES; own.value = ++gt_val; n = &own; }
    const int r = sceGxmEndScene(ctx, NULL, n);
    if (r >= 0) {
        gt_rec *e = &GTR[gt_w % GT_RING];
        e->addr = n->address; e->value = n->value; e->w = (uint16_t)w; e->h = (uint16_t)h; e->tag = (uint8_t)gt_tag; e->frame_end = done != NULL;
        e->t_sub = sceKernelGetProcessTimeWide();
        __atomic_store_n(&gt_w, gt_w + 1u, __ATOMIC_RELEASE);
        sceKernelSignalSema(gt_sem, 1);
    }
    return r;
}
static int pass_draw(SceGxmContext *ctx, const vrw_job *job, const SceGxmColorSurface *cs, SceGxmRenderTarget *rt, SceGxmDepthStencilSurface *ds,
                     uint32_t first, uint32_t end, unsigned w, unsigned h, int clear, uint32_t clear_rgba, int black, SceGxmNotification *done, uint64_t *replay_us){
    if (sceGxmBeginScene(ctx, 0, rt, NULL, NULL, NULL, cs, ds) < 0) return 0;
    scene_state(ctx, (float)w * 0.5f, (float)h * 0.5f);
    if (clear) {
        const float c[4] = { (float)(clear_rgba & 0xFFu) / 255.0f, (float)(clear_rgba >> 8 & 0xFFu) / 255.0f,
                             (float)(clear_rgba >> 16 & 0xFFu) / 255.0f, (float)(clear_rgba >> 24) / 255.0f };
        fill(ctx, c);
    } else if (black) {   /* vrw22: the target holds an older frame; only when the game does not clear the image itself */
        no_clear++;
        static const float k[4] = { 0, 0, 0, 1 };
        fill(ctx, k);
    }
    const uint64_t at = sceKernelGetProcessTimeWide();
    replay(ctx, job, first, end, (float)w * 0.5f, (float)h * 0.5f);
    if (replay_us) *replay_us += sceKernelGetProcessTimeWide() - at;
    if (gt_end_scene(ctx, done, w, h) < 0) { sceGxmFinish(ctx); if (done) *done->address = done->value; }
    return 1;
}
/* the game's whole frame into `cs` (the screen's size, with depth/stencil) */
static int scene_draw(SceGxmContext *ctx, const vrw_job *job, const SceGxmColorSurface *cs, SceGxmNotification *done, uint64_t *replay_us){
    return pass_draw(ctx, job, cs, G.rt, &G.ds, 0, job->ncmds, SCENE_W, SCENE_H, 0, 0, !(job->clear_flags & 1u), done, replay_us);
}
/* vrw29: a target's texture; an effect target made at its first use with the core's size
 * (render target, CDRAM surface with a 32-pixel stride, strided texture on it) */
/* vrw233: this frame's light-map corner view (vrw_job.h lbv_*): a strided texture over the rectangle of the full map */
static struct { unsigned k; int ok; SceGxmTexture tex; uint64_t frames, fail; } LBV;
static const SceGxmTexture *target_texture(unsigned src){
    if (LBV.ok && src == VRW_SRC_FX0 + LBV.k) return &LBV.tex;   /* vrw233 */
    if (src == FOLH_SRC) return FH.ready ? &FH.tex : NULL;   /* vrw88 */
    if (src == SMK_SRC) return SMK.ready ? &SMK.tex : NULL;   /* vrw189 */
    if (src == VRW_SRC_SCENE) return SC.ready ? &SC.tex : NULL;
    if (src >= VRW_SRC_FX0 && src < VRW_SRC_FX0 + VRW_FX_TARGETS_MAX) return FT[src - VRW_SRC_FX0].ready ? &FT[src - VRW_SRC_FX0].tex : NULL;
    return NULL;
}
/* vrw232 (diagnostic): per depth target, sampled every 8th frame (VRW FXDEPTH every 600) */
static struct { uint64_t scenes, draws, ztest, zwrite, stencil; } FXDU[VRW_FX_TARGETS_MAX]; static uint64_t FXDU_last;
/* vrw231 (B39): an effect target's memory: CDRAM, else LPDDR without the CPU cache (slower for the GPU, but the
 * effect is drawn: a refused target drew the cutscene filter of SA_1_MommasRoom_D black) */
static uint64_t fx_lpddr;
static int fx_mem(vrwb_mem *m, const char *name, uint32_t bytes, unsigned k){
    if (vrwb_mem_alloc(m, name, bytes, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)) return 1;
    if (!vrwb_mem_alloc(m, name, bytes, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED)) return 0;
    fx_lpddr++;
    fprintf(stderr, "VRW FX target %u %s in LPDDR (CDRAM refused) n=%llu\n", k, name, (unsigned long long)fx_lpddr);
    return 1;
}
/* vrw231 (B39): at a location change (vrw_job.h fx_release) every effect target is let go: no longer handed to
 * the game thread (view_ready 0), made again at its next use (one try again). Its memory and render target are freed
 * 4 frames later, the GPU drained first: a job recorded before may still sample the old memory. */
#define FXR_MAX (2u * VRW_FX_TARGETS_MAX)
static struct { vrwb_mem m[FXR_MAX]; SceGxmRenderTarget *rt[FXR_MAX]; unsigned n, wait; uint64_t releases; uint32_t bytes; } FXR;
static void fxr_free(SceGxmContext *ctx){
    if (!FXR.n) return;
    sceGxmFinish(ctx);
    for (unsigned i = 0; i < FXR.n; i++) { if (FXR.rt[i]) sceGxmDestroyRenderTarget(FXR.rt[i]); vrwb_mem_free(&FXR.m[i]); }
    fprintf(stderr, "VRW FXREL freed blocks=%u mb=%.1f releases=%llu\n", FXR.n, (double)FXR.bytes / 1048576.0, (unsigned long long)FXR.releases);
    FXR.n = 0; FXR.wait = 0; FXR.bytes = 0;
}
static void fx_release_tick(SceGxmContext *ctx, const vrw_job *job){
    if (FXR.n && FXR.wait && --FXR.wait == 0u) fxr_free(ctx);
    if (job->fx_drop && !job->fx_release) {   /* vrw233: single targets let go (the small light map), freed 4 frames later as above */
        for (unsigned k = 0; k < VRW_FX_TARGETS_MAX; k++) if (job->fx_drop >> k & 1u) {
            __atomic_store_n(&FT[k].view_ready, 0, __ATOMIC_RELEASE);
            if (FT[k].mem.base && FXR.n < FXR_MAX) { FXR.m[FXR.n] = FT[k].mem; FXR.rt[FXR.n] = FT[k].rt; FXR.bytes += FT[k].mem.bytes; FXR.n++; }
            if (FT[k].dmem.base && FXR.n < FXR_MAX) { FXR.m[FXR.n] = FT[k].dmem; FXR.rt[FXR.n] = NULL; FXR.bytes += FT[k].dmem.bytes; FXR.n++; }
            memset(&FT[k], 0, sizeof FT[k]);
            fprintf(stderr, "VRW LBC drop target=%u (freed in 4 frames)\n", k);
        }
        if (FXR.n && !FXR.wait) FXR.wait = 4u;
    }
    if (!job->fx_release) return;
    fxr_free(ctx);   /* an earlier release not freed yet */
    for (unsigned k = 0; k < VRW_FX_TARGETS_MAX; k++) {
        __atomic_store_n(&FT[k].view_ready, 0, __ATOMIC_RELEASE);
        if (FT[k].mem.base && FXR.n < FXR_MAX) { FXR.m[FXR.n] = FT[k].mem; FXR.rt[FXR.n] = FT[k].rt; FXR.bytes += FT[k].mem.bytes; FXR.n++; }
        if (FT[k].dmem.base && FXR.n < FXR_MAX) { FXR.m[FXR.n] = FT[k].dmem; FXR.rt[FXR.n] = NULL; FXR.bytes += FT[k].dmem.bytes; FXR.n++; }
        memset(&FT[k], 0, sizeof FT[k]);
    }
    FXR.releases++; FXR.wait = 4u;
    fprintf(stderr, "VRW FXREL release=%llu blocks=%u mb=%.1f (freed in 4 frames)\n", (unsigned long long)FXR.releases, FXR.n, (double)FXR.bytes / 1048576.0);
}
static int fx_target(unsigned k, unsigned w, unsigned h);
/* vrw233: the corner view of this frame (the full map made by its pass above or before) */
static void lbv_view(const vrw_job *job){
    if (!job->lbv_k || LBV.ok) return;
    const unsigned k = job->lbv_k - 1u;
    if (k >= VRW_FX_TARGETS_MAX || !FT[k].ready || job->lbv_w > FT[k].w || job->lbv_h > FT[k].h) { LBV.fail++; return; }
    const unsigned stride = ((unsigned)FT[k].w + 31u) & ~31u;
    if (sceGxmTextureInitLinearStrided(&LBV.tex, FT[k].mem.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, job->lbv_w, job->lbv_h, stride * 4u) < 0) { LBV.fail++; return; }
    sceGxmTextureSetMinFilter(&LBV.tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&LBV.tex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&LBV.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&LBV.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    LBV.ok = 1;
}
/* vrw233 (check): the small map drawn the old way against the full one's corner, after the frame (GPU drained) */
static uint64_t lbc_checks, lbc_bad;
static void lbc_compare(SceGxmContext *ctx, const vrw_job *job){
    if (!job->lbc_small || !job->lbc_big) return;
    const unsigned a = job->lbc_small - 1u, b = job->lbc_big - 1u;
    if (a >= VRW_FX_TARGETS_MAX || b >= VRW_FX_TARGETS_MAX || !FT[a].ready || !FT[b].ready || FT[a].w != 512u || FT[a].h != 320u || FT[b].w < 512u || FT[b].h < 320u) {
        fprintf(stderr, "VRW LBC check skipped (targets not made)\n"); return; }
    sceGxmFinish(ctx);
    const unsigned sa = ((unsigned)FT[a].w + 31u) & ~31u, sb = ((unsigned)FT[b].w + 31u) & ~31u;
    const uint8_t *pa = (const uint8_t *)FT[a].mem.base, *pb = (const uint8_t *)FT[b].mem.base;
    uint32_t diff = 0, maxd = 0, fx = 0, fy = 0;
    for (unsigned y = 0; y < 320u; y++) for (unsigned x = 0; x < 512u; x++) {
        const uint8_t *qa = pa + ((size_t)y * sa + x) * 4u, *qb = pb + ((size_t)y * sb + x) * 4u;
        unsigned m = 0; for (unsigned c = 0; c < 4u; c++) { const unsigned d = qa[c] > qb[c] ? qa[c] - qb[c] : qb[c] - qa[c]; if (d > m) m = d; }
        if (m) { if (!diff) { fx = x; fy = y; } diff++; if (m > maxd) maxd = m; }
    }
    lbc_checks++; if (diff) lbc_bad++;
    fprintf(stderr, "VRW LBC check n=%llu diff_px=%u of 163840 max_channel=%u first=%u,%u bad_checks=%llu\n", (unsigned long long)lbc_checks, diff, maxd, fx, fy, (unsigned long long)lbc_bad);
}
/* vrw234 (check): the full light map at 480 x 272 (the small target's corner) against the full one at 960 x 544, the half
 * one read as the receivers read it (bilinear, pixel centres) for every full pixel; after the frame (GPU drained) */
static uint64_t lbh_checks;
static void lbh_compare(SceGxmContext *ctx, const vrw_job *job){
    if (!job->lbh_small || !job->lbh_big) return;
    const unsigned a = job->lbh_small - 1u, b = job->lbh_big - 1u;
    if (a >= VRW_FX_TARGETS_MAX || b >= VRW_FX_TARGETS_MAX || !FT[a].ready || !FT[b].ready || FT[a].w < 480u || FT[a].h < 272u || FT[b].w != 960u || FT[b].h != 544u) {
        fprintf(stderr, "VRW LBH check skipped (targets not made)\n"); return; }
    sceGxmFinish(ctx);
    const unsigned sa = ((unsigned)FT[a].w + 31u) & ~31u, sb = ((unsigned)FT[b].w + 31u) & ~31u;
    const uint8_t *pa = (const uint8_t *)FT[a].mem.base, *pb = (const uint8_t *)FT[b].mem.base;
    uint64_t sum = 0; uint32_t maxd = 0, d8 = 0, d32 = 0, lit = 0, mx = 0, my = 0;
    for (unsigned y = 0; y < 544u; y++) {
        float fy = ((float)y + 0.5f) * 0.5f - 0.5f; if (fy < 0.0f) fy = 0.0f;
        unsigned y0 = (unsigned)fy; if (y0 > 271u) y0 = 271u;
        const unsigned y1 = y0 < 271u ? y0 + 1u : 271u; const float wy = fy - (float)y0;
        for (unsigned x = 0; x < 960u; x++) {
            float fx = ((float)x + 0.5f) * 0.5f - 0.5f; if (fx < 0.0f) fx = 0.0f;
            unsigned x0 = (unsigned)fx; if (x0 > 479u) x0 = 479u;
            const unsigned x1 = x0 < 479u ? x0 + 1u : 479u; const float wx = fx - (float)x0;
            const uint8_t *q00 = pa + ((size_t)y0 * sa + x0) * 4u, *q01 = pa + ((size_t)y0 * sa + x1) * 4u;
            const uint8_t *q10 = pa + ((size_t)y1 * sa + x0) * 4u, *q11 = pa + ((size_t)y1 * sa + x1) * 4u;
            const uint8_t *qb = pb + ((size_t)y * sb + x) * 4u;
            unsigned m = 0, any = 0;
            for (unsigned c = 0; c < 4u; c++) {
                const float v = ((float)q00[c] * (1.0f - wx) + (float)q01[c] * wx) * (1.0f - wy) + ((float)q10[c] * (1.0f - wx) + (float)q11[c] * wx) * wy;
                const int iv = (int)(v + 0.5f), d = iv > (int)qb[c] ? iv - (int)qb[c] : (int)qb[c] - iv;
                if ((unsigned)d > m) m = (unsigned)d;
                if (c < 3u && qb[c]) any = 1;
            }
            sum += m; if (m > 8u) d8++; if (m > 32u) d32++; if (any) lit++;
            if (m > maxd) { maxd = m; mx = x; my = y; }
        }
    }
    lbh_checks++;
    fprintf(stderr, "VRW LBH check n=%llu px=522240 lit_px=%u mean_diff=%.2f max_channel=%u at=%u,%u diff_gt8=%u diff_gt32=%u\n",
            (unsigned long long)lbh_checks, lit, (double)sum / 522240.0, maxd, mx, my, d8, d32);
}
static int fx_target(unsigned k, unsigned w, unsigned h){
    if (k >= VRW_FX_TARGETS_MAX) return 0;
    if (FT[k].ready) return FT[k].w == w && FT[k].h == h;
    if (FT[k].failed || !w || !h || w > 1024u || h > 1024u) return 0;
    FT[k].failed = 1;   /* one try */
    const unsigned stride = (w + 31u) & ~31u;
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = w; rp.height = h; rp.scenesPerFrame = 4; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (!fx_mem(&FT[k].mem, "vrw_fx_target", stride * h * 4u, k)
        || sceGxmColorSurfaceInit(&FT[k].cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                  SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, stride, FT[k].mem.base) < 0
        || sceGxmTextureInitLinearStrided(&FT[k].tex, FT[k].mem.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, stride * 4u) < 0
        || sceGxmCreateRenderTarget(&rp, &FT[k].rt) < 0) {
        fprintf(stderr, "VRW FX target %u %ux%u refused\n", k, w, h);
        return 0;
    }
    sceGxmTextureSetMinFilter(&FT[k].tex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&FT[k].tex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&FT[k].tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&FT[k].tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    FT[k].w = (uint16_t)w; FT[k].h = (uint16_t)h; FT[k].ready = 1; FT[k].failed = 0;
    __atomic_store_n(&FT[k].view_ready, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "VRW FX target %u %ux%u stride %u\n", k, w, h, stride);
    return 1;
}
/* vrw50: the job's read-back (vrw_job.h): the GPU drained (only frames that ask: a menu's picture),
 * then the target's rows copied */
static uint64_t reads_done, reads_failed;
static void target_read(SceGxmContext *ctx, const vrw_job *job){
    if (!job->read_dst) return;
    const unsigned k = (unsigned)job->read_target - VRW_TARGET_FX0;
    if (job->read_target < VRW_TARGET_FX0 || k >= VRW_FX_TARGETS_MAX || !FT[k].ready || job->read_w > FT[k].w || job->read_h > FT[k].h) { reads_failed++; return; }
    sceGxmFinish(ctx);
    const unsigned stride = ((unsigned)FT[k].w + 31u) & ~31u;
    const uint8_t *src = (const uint8_t *)FT[k].mem.base;
    for (unsigned y = 0; y < job->read_h; y++) memcpy(job->read_dst + (size_t)y * job->read_stride, src + (size_t)y * stride * 4u, (size_t)job->read_w * 4u);
    reads_done++;
    fprintf(stderr, "VRW READ target %u %ux%u done=%llu failed=%llu\n", k, (unsigned)job->read_w, (unsigned)job->read_h, (unsigned long long)reads_done, (unsigned long long)reads_failed);
}
/* a rectangle of target k as a strided texture over its memory (the game thread; the target's
 * memory and size never change once made) */
int vrwb_fx_target_view(unsigned k, uint32_t x, uint32_t y, uint32_t w, uint32_t h, vrwb_texdesc *out){
    if (k >= VRW_FX_TARGETS_MAX || !__atomic_load_n(&FT[k].view_ready, __ATOMIC_ACQUIRE)) return 0;
    if (!w || !h || x + w > FT[k].w || y + h > FT[k].h) return 0;
    const unsigned stride = ((unsigned)FT[k].w + 31u) & ~31u;
    memset(out, 0, sizeof *out);
    uint8_t *base = (uint8_t *)FT[k].mem.base + ((size_t)y * stride + x) * 4u;
    if (sceGxmTextureInitLinearStrided(vrw_gxm_tex(out), base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, stride * 4u) < 0) return 0;
    return 1;
}
/* F2: target k's own depth and stencil (24 + 8 bits, tiled, sides rounded up to 32), made once on
 * first use; cleared to depth 1, stencil 0 at each scene's start (not loaded, not stored) */
static SceGxmDepthStencilSurface *fx_target_depth(unsigned k){
    if (k >= VRW_FX_TARGETS_MAX || !FT[k].ready) return NULL;
    if (FT[k].ds_ready) return &FT[k].ds;
    if (FT[k].ds_failed) return NULL;
    FT[k].ds_failed = 1;   /* one try */
    const unsigned w = ((unsigned)FT[k].w + 31u) & ~31u, h = ((unsigned)FT[k].h + 31u) & ~31u;
    if (!fx_mem(&FT[k].dmem, "vrw_fx_depth", w * h * 4u, k)
        || sceGxmDepthStencilSurfaceInit(&FT[k].ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, w, FT[k].dmem.base, NULL) < 0) {
        fprintf(stderr, "VRW FX target %u depth refused\n", k);
        return NULL;
    }
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&FT[k].ds, 1.0f); sceGxmDepthStencilSurfaceSetBackgroundStencil(&FT[k].ds, 0);
    FT[k].ds_ready = 1; FT[k].ds_failed = 0;
    fprintf(stderr, "VRW FX target %u depth %ux%u\n", k, w, h);
    return &FT[k].ds;
}
/* vrw29: a frame with effect passes: the picture (the commands before the first pass) into the
 * picture target, then each pass into its target; the screen pass draws what the effects make of
 * it (an effect that keeps the picture under it copies it first, as any other draw). The last
 * scene signals `done`; with no screen pass the picture is copied onto the screen last. */
static int picture_copy(SceGxmContext *ctx, const SceGxmColorSurface *cs, SceGxmNotification *done);
/* vrw31: a frame's scenes. The job's command list is cut into segments: the picture (the
 * commands before the first pass, and every VRW_TARGET_SCENE pass: the picture again), the
 * screen passes and the effect target passes. They are drawn in this order:
 *  - first the effect target passes that sample no target (only ordinary textures; vrw55: or only
 *    targets whose passes so far all went first, the lamp shadows' light views) and whose
 *    target nothing earlier in the frame samples: they do not depend on the picture, so they
 *    go before it (the fog mask: else the picture's scene is cut in two, and a tiled GPU stores
 *    and reloads all its colour and depth tiles);
 *  - then the others in the frame's order; picture segments that now follow each other are one
 *    scene (several command ranges);
 *  - when no command samples the picture and no pass draws the screen, the picture is drawn
 *    straight into the screen (no picture target, no copy at the end).
 * Depth and stencil are stored / loaded only between picture scenes that are still apart.
 * Every SCENE_TIME_EVERY-th frame each scene is timed on the GPU (drained before and after). */
#define MAX_SEG (VRW_MAX_PASSES + 1u)
/* vrw218 (diagnostic, ux0:data/sho_native/vrw_firedump.txt "1"): how the fire is drawn. Once every 600 frames the
 * picture's blended 3D draws (no spot, projected light, environment map, caster) grouped by texture: draws, indices,
 * screen area in whole 960 x 544 screens (triangles of up to 1024 indices, clamped, overlaps counted; skinned or larger
 * draws counted as unmeasured), the blend, which of them are additive / UV-animated / fogged / alpha-tested / wrapped,
 * and the texture: size, format, the share of its texels that are fully transparent (alpha 0) and nearly (alpha < 16),
 * read once per texture. One VRW FIRE line per texture (the 12 largest by area) and a total. */
#define FD_TEX 64u
typedef struct {
    const void *data; uint32_t w, h, fmt; int alpha_ok; float a0, alow;
    unsigned draws, idx, unmeasured, add, uvanim, fog, at, wrap, msrc, mdst, meq; double area;
} fd_row;
static struct { uint64_t base, dual, pairs, add_pairs; double a_base, a_dual, a_pairs, a_add_pairs; const void *pv; const uint16_t *pi; uint32_t pn; double pa; int padd, have; } FDD;   /* vrw224 */
static fd_row FD[FD_TEX]; static unsigned fd_n; static int fd_on = -1, fd_take, fd_have; static uint32_t fd_frame;
static struct { const void *data; int ok; float a0, alow; } FDA[128]; static unsigned fda_n;
static int fd_alpha_of(unsigned a, unsigned *z, unsigned *lo){ if (a == 0u) (*z)++; if (a < 16u) (*lo)++; return 0; }
static void fd_alpha(fd_row *r, const SceGxmTexture *t){
    for (unsigned i = 0; i < fda_n; i++) if (FDA[i].data == r->data) { r->alpha_ok = FDA[i].ok; r->a0 = FDA[i].a0; r->alow = FDA[i].alow; return; }
    const uint32_t fmt = (uint32_t)sceGxmTextureGetFormat(t), base = fmt & 0x9F000000u, sw = fmt & 0x00007000u;
    const uint8_t *d = (const uint8_t *)r->data; const uint8_t *pal = (const uint8_t *)sceGxmTextureGetPalette(t);
    const uint32_t n = r->w * r->h; unsigned z = 0, lo = 0; int ok = 1;
    const unsigned abyte = (sw == 0x0000u || sw == 0x1000u) ? 3u : (sw == 0x2000u || sw == 0x3000u) ? 0u : 9u;   /* 9: no alpha (1BGR, 1RGB) */
    if (!d || !n || n > 1024u * 1024u) ok = 0;
    else if (base == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8) { for (uint32_t i = 0; i < n; i++) (void)fd_alpha_of(abyte == 9u ? 255u : d[4u * i + abyte], &z, &lo); }
    else if (base == SCE_GXM_TEXTURE_BASE_FORMAT_P8 && pal) { for (uint32_t i = 0; i < n; i++) (void)fd_alpha_of(abyte == 9u ? 255u : pal[4u * d[i] + abyte], &z, &lo); }
    else if (base == SCE_GXM_TEXTURE_BASE_FORMAT_P4 && pal) {
        for (uint32_t i = 0; i < n; i++) { const unsigned ix = i & 1u ? d[i >> 1] >> 4 : d[i >> 1] & 15u; (void)fd_alpha_of(abyte == 9u ? 255u : pal[4u * ix + abyte], &z, &lo); }
    } else if (base == SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4) {
        for (uint32_t i = 0; i < n; i++) { const unsigned v = (unsigned)d[2u * i] | (unsigned)d[2u * i + 1u] << 8; const unsigned a4 = sw == 0x0000u || sw == 0x1000u ? v >> 12 : v & 15u; (void)fd_alpha_of(17u * a4, &z, &lo); }
    } else ok = 0;
    r->alpha_ok = ok; r->a0 = ok ? (float)z / (float)n : -1.0f; r->alow = ok ? (float)lo / (float)n : -1.0f;
    if (fda_n < 128u) { FDA[fda_n].data = r->data; FDA[fda_n].ok = ok; FDA[fda_n].a0 = r->a0; FDA[fda_n].alow = r->alow; fda_n++; }
}
static double fd_area(const vrw_job *job, const vrw_cmd *c, float hw, float hh){
    if (c->skin || !c->vbuf || !c->ibuf || c->nidx < 3u || c->nidx > 1024u || c->lines || !job->u3d) return -1.0;
    const float *u = job->u3d + VRW_U3D * c->u3d;
    const vrw_mvtx *v = (const vrw_mvtx *)c->vbuf;
    static float sx[1024], sy[1024];
    for (uint32_t k = 0; k < c->nidx; k++) {
        const vrw_mvtx *p = &v[c->ibuf[k]];
        const float cx = u[0] * p->x + u[1] * p->y + u[2] * p->z + u[3], cy = u[4] * p->x + u[5] * p->y + u[6] * p->z + u[7];
        const float cw = u[12] * p->x + u[13] * p->y + u[14] * p->z + u[15];
        if (!(cw > 0.0001f)) return -1.0;
        const float x = hw + hw * cx / cw, y = hh - hh * cy / cw;
        sx[k] = x < 0.0f ? 0.0f : x > 2.0f * hw ? 2.0f * hw : x; sy[k] = y < 0.0f ? 0.0f : y > 2.0f * hh ? 2.0f * hh : y;
    }
    double a = 0.0;
    const uint32_t nt = c->prim == VRW_PRIM_TRIANGLES ? c->nidx / 3u : c->nidx - 2u;
    for (uint32_t t = 0; t < nt; t++) {
        const uint32_t i0 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t : c->prim == VRW_PRIM_TRIANGLE_FAN ? 0u : t;
        const uint32_t i1 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 1u : t + 1u, i2 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 2u : t + 2u;
        const double d = ((double)sx[i1] - sx[i0]) * ((double)sy[i2] - sy[i0]) - ((double)sx[i2] - sx[i0]) * ((double)sy[i1] - sy[i0]);
        a += d < 0.0 ? -0.5 * d : 0.5 * d;
    }
    return a / ((double)(2.0f * hw) * (double)(2.0f * hh));
}
static void fd_begin(uint32_t frame){
    if (fd_on < 0) {
        FILE *fp = fopen("ux0:data/sho_native/vrw_firedump.txt", "rb"); int ch = 0;
        if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
        fd_on = ch == '1';
        fprintf(stderr, "VRW FIRE on=%d (ux0:data/sho_native/vrw_firedump.txt 1 = on; one frame in 600)\n", fd_on);
    }
    if (fd_have) {
        fd_have = 0;
        unsigned draws = 0, um = 0; double area = 0.0;
        for (unsigned i = 0; i < fd_n; i++) { draws += FD[i].draws; um += FD[i].unmeasured; area += FD[i].area; }
        fprintf(stderr, "VRW FIRE frame=%u textures=%u draws=%u area_screens=%.3f unmeasured=%u msaa=%u\n", (unsigned)fd_frame, fd_n, draws, area, um, MS.on);
        fprintf(stderr, "VRW FIRE DUAL base_layers=%llu area=%.3f second_layers=%llu area=%.3f pairs=%llu area=%.3f both_additive=%llu area=%.3f (MatFX dual: base 3, second 4; area of the second layers)\n",
                (unsigned long long)FDD.base, FDD.a_base, (unsigned long long)FDD.dual, FDD.a_dual, (unsigned long long)FDD.pairs, FDD.a_pairs, (unsigned long long)FDD.add_pairs, FDD.a_add_pairs);
        memset(&FDD, 0, sizeof FDD);
        for (unsigned shown = 0; shown < 12u && shown < fd_n; shown++) {
            unsigned b = FD_TEX;
            for (unsigned i = 0; i < fd_n; i++) if (FD[i].draws && (b == FD_TEX || FD[i].area > FD[b].area)) b = i;
            if (b == FD_TEX) break;
            const fd_row *r = &FD[b];
            fprintf(stderr, "VRW FIRE tex=%08X %ux%u fmt=%08X draws=%u idx=%u area=%.3f unmeasured=%u blend=%u/%u/%u add=%u uvanim=%u fog=%u at=%u wrap=%u alpha0=%.1f%% alpha_lt16=%.1f%%\n",
                    (unsigned)(uintptr_t)r->data, (unsigned)r->w, (unsigned)r->h, (unsigned)r->fmt, r->draws, r->idx, r->area, r->unmeasured, r->msrc, r->mdst, r->meq,
                    r->add, r->uvanim, r->fog, r->at, r->wrap, r->alpha_ok ? 100.0f * r->a0 : -1.0f, r->alpha_ok ? 100.0f * r->alow : -1.0f);
            FD[b].draws = 0;
        }
    }
    fd_take = fd_on > 0 && frame % 600u == 300u;
    if (fd_take) { fd_n = 0; fd_frame = frame; }
}
static void fd_collect(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr){
    if (!fd_take) return;
    fd_have = 1;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (!c->is3d || c->clear || !c->blend_on || c->spot || c->proj || c->env || c->caster || c->vis) continue;
        const SceGxmTexture *t = c->textured ? vrw_gxm_ctex(&c->tex) : NULL;
        const void *data = t ? sceGxmTextureGetData(t) : NULL;
        unsigned i = 0;
        while (i < fd_n && FD[i].data != data) i++;
        if (i == fd_n) {
            if (fd_n == FD_TEX) continue;
            memset(&FD[i], 0, sizeof FD[i]); FD[i].data = data; fd_n++;
            if (t) { FD[i].w = sceGxmTextureGetWidth(t); FD[i].h = sceGxmTextureGetHeight(t); FD[i].fmt = (uint32_t)sceGxmTextureGetFormat(t); fd_alpha(&FD[i], t); }
            FD[i].msrc = c->src; FD[i].mdst = c->dst; FD[i].meq = c->eq;
        }
        fd_row *q = &FD[i];
        q->draws++; q->idx += c->nidx;
        const double a = fd_area(job, c, 0.5f * (float)SCENE_W, 0.5f * (float)SCENE_H);
        if (a < 0.0) q->unmeasured++; else q->area += a;
        {   /* vrw224: the draw, and the MatFX dual pairs (scene_objects.c mx_dual marks veg 3 / 4) */
            const int add = c->dst == VRW_BLEND_ONE && c->eq == VRW_EQ_ADD && (c->src == VRW_BLEND_ONE || c->src == VRW_BLEND_SRC_ALPHA);
            fprintf(stderr, "VRW FIRED cmd=%u layer=%u vbuf=%08X idx=%08X nidx=%u tex=%08X %ux%u blend=%u/%u/%u uvanim=%u fog=%u at=%u z=%u/%u area=%.3f\n", (unsigned)k, c->veg,
                    (unsigned)(uintptr_t)c->vbuf, (unsigned)(uintptr_t)c->ibuf, (unsigned)c->nidx, (unsigned)(uintptr_t)data, q->w, q->h, c->src, c->dst, c->eq, c->mfx ? 1u : 0u, c->fog,
                    c->at_on && !c->at_redundant, c->ztest, c->zwrite, a);
            const double aa = a < 0.0 ? 0.0 : a;
            if (c->veg == 3u) { FDD.base++; FDD.a_base += aa; FDD.pv = c->vbuf; FDD.pi = c->ibuf; FDD.pn = c->nidx; FDD.pa = aa; FDD.padd = add; FDD.have = 1; }
            else if (c->veg == 4u) {
                FDD.dual++; FDD.a_dual += aa;
                if (FDD.have && FDD.pv == c->vbuf && FDD.pi == c->ibuf && FDD.pn == c->nidx) { FDD.pairs++; FDD.a_pairs += aa; if (add && FDD.padd) { FDD.add_pairs++; FDD.a_add_pairs += aa; } }
                FDD.have = 0;
            } else FDD.have = 0;
        }
        if (c->dst == VRW_BLEND_ONE) q->add++;
        if (c->mfx) q->uvanim++;
        if (c->fog) q->fog++;
        if (c->at_on && !c->at_redundant) q->at++;
        if (c->wrap) q->wrap++;
    }
}

/* vrw219 (diagnostic, ux0:data/sho_native/vrw_fireab.txt "1"): what the fire can give, 600 frames a phase:
 *   0 as always (4X), 1 the whole frame without MSAA, 2 the blended 3D draws of mostly empty textures (70% or more of
 *   the texels alpha 0) not drawn: what trimming them to their visible part can give at most, 3 every additive 3D draw
 *   not drawn (the fire with MSAA), 4 no MSAA and no additive 3D draws (with 1: the fire without MSAA).
 * VRW GPUT's busy ms of each window is the frame so. Off without the file. */
static int fa_on = -1; static uint32_t fa_frames; static unsigned fa_cur, fa_last = 99u;
static unsigned fa_tick(void){
    if (fa_on < 0) {
        FILE *fp = fopen("ux0:data/sho_native/vrw_fireab.txt", "rb"); int ch = 0;
        if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
        fa_on = ch == '1';
        fprintf(stderr, "VRW FIREAB on=%d (ux0:data/sho_native/vrw_fireab.txt 1 = on; 0 as always, 1 no MSAA, 2 no empty textures, 3 no additive, 4 no MSAA and no additive; 600 frames each)\n", fa_on);
    }
    if (!fa_on) return 0u;
    fa_cur = fa_frames++ / 600u % 5u;
    if (fa_cur != fa_last) { fa_last = fa_cur; fprintf(stderr, "VRW FIREAB phase=%u\n", fa_cur); }
    return fa_cur;
}
static int fa_empty(const vrw_cmd *c){
    if (!c->is3d || !c->blend_on || !c->textured || c->spot || c->proj || c->env || c->caster) return 0;
    const SceGxmTexture *t = vrw_gxm_ctex(&c->tex);
    fd_row r; memset(&r, 0, sizeof r);
    r.data = sceGxmTextureGetData(t); r.w = sceGxmTextureGetWidth(t); r.h = sceGxmTextureGetHeight(t);
    fd_alpha(&r, t);
    return r.alpha_ok && r.a0 >= 0.70f;
}
/* vrw220: blended 3D draws of mostly empty textures drawn only where their texture has something (VRW TRIM).
 * The shrine's fire (vrw218 VRW FIRE): a flame texture 74.5% alpha 0 in 42 draws over 1.25 screens, a 1024 x 512
 * quad 97.5% empty over 0.5 screens; not drawing them at all gave the GPU 1.56 ms (vrw219 VRW FIREAB phase 2).
 * Each triangle of such a draw is clipped, in the texture coordinates the vertex program makes (uUv), to the
 * rectangle of the texture's texels that are not empty, two texels wider on every side (bilinear filtering reads
 * one beyond; repeat reads the opposite edge, so a rectangle touching one edge reaches the other); the rest of the
 * triangle can only add nothing: with SRC_ALPHA as the source factor (destination ONE or ONE_MINUS_SRC_ALPHA, add
 * or reverse subtract) a texel of alpha 0 leaves colour and alpha as they were, with ONE / ONE (no fog) a texel of
 * all four 0 does. Positions, texture coordinates, colours and normals are cut along the same line (all linear
 * over the triangle), so the pixels left are drawn as before. Taken only: textured, no depth or stencil write,
 * unlit, not skinned, no effect program, environment map, projected or spot light, caster, visibility test,
 * soft fog; triangles or a strip; a linear U8U8U8U8 texture of one level; per axis REPEAT (a triangle inside one
 * repeat) or CLAMP (inside 0..1); the texture's empty share 40% or more. A triangle that does not fit is drawn
 * whole. The clipped vertices go to a ring of 6 frames. ux0:data/sho_native/vrw_trim.txt "1": on (vrw222: off by default, vrw221 found nothing to cut). */
static float tr_floor(float x){ const float t = (float)(int)x; return t > x ? t - 1.0f : t; }   /* |x| small: texture repeats */
#define TR_SEGS 6u
#define TR_SEG_BYTES (256u * 1024u)
#define TR_TEX 64u
static struct {
    int on, ready; vrwb_mem mem, imem; uint16_t *seq; uint8_t *base; uint32_t seg, used, frame;
    uint32_t umask, urep, uclamp, vmask, vrep, vclamp;
    struct { const void *data; uint32_t w, h, rule, sum, stamp; int ok; float u0, u1, v0, v1, empty; } tex[TR_TEX]; unsigned ntex, next;
    uint64_t cand, trimmed, whole_tex, tri_in, tri_whole, tri_cut, tri_gone, verts_out, full, lit_cand, frames;
    uint64_t why[6]; uint32_t first_type, first_fmt, first_w, first_h; int first_set;   /* vrw221: 0 size, 1 format, 2 type, 3 swizzle order, 4 little empty, 5 taken */
    int ab_on; unsigned ab_phase;   /* vrw221: ux0:data/sho_native/vrw_trimab.txt "1": 600 frames off, 600 on */
} TR = { .on = -1 };
static void tr_init(void){
    if (TR.on >= 0) return;
    FILE *fp = fopen("ux0:data/sho_native/vrw_trim.txt", "rb"); int ch = 0;
    if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
    TR.on = ch == '1';   /* vrw222: off by default */
    { FILE *fa = fopen("ux0:data/sho_native/vrw_trimab.txt", "rb"); unsigned char b2 = 0; if (fa) { if (fread(&b2, 1, 1, fa) != 1u) b2 = 0; fclose(fa); } TR.ab_on = b2 == '1'; }
    if (TR.on && vrwb_mem_alloc(&TR.mem, "vrw_trim", TR_SEGS * TR_SEG_BYTES, VRWB_MEM_GPU_RW) && TR.mem.base
        && vrwb_mem_alloc(&TR.imem, "vrw_trim_idx", 65536u * 2u, VRWB_MEM_GPU_RW) && TR.imem.base) {
        TR.base = TR.mem.base; TR.seq = (uint16_t *)(void *)TR.imem.base;
        for (uint32_t i = 0; i < 65536u; i++) TR.seq[i] = (uint16_t)i;
        /* the addressing bits of a texture's control words, found by setting them (no layout assumed) */
        SceGxmTexture a, b, c;
        if (sceGxmTextureInitLinear(&a, TR.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 0) >= 0) {
            b = a; c = a;
            sceGxmTextureSetUAddrMode(&b, SCE_GXM_TEXTURE_ADDR_REPEAT); sceGxmTextureSetUAddrMode(&c, SCE_GXM_TEXTURE_ADDR_CLAMP);
            const uint32_t *wb = (const uint32_t *)(const void *)&b, *wc = (const uint32_t *)(const void *)&c;
            TR.umask = wb[0] ^ wc[0];
            SceGxmTexture d = b; sceGxmTextureSetUAddrMode(&d, SCE_GXM_TEXTURE_ADDR_MIRROR); TR.umask |= ((const uint32_t *)(const void *)&d)[0] ^ wb[0];
            TR.urep = wb[0] & TR.umask; TR.uclamp = wc[0] & TR.umask;
            b = a; c = a;
            sceGxmTextureSetVAddrMode(&b, SCE_GXM_TEXTURE_ADDR_REPEAT); sceGxmTextureSetVAddrMode(&c, SCE_GXM_TEXTURE_ADDR_CLAMP);
            TR.vmask = wb[0] ^ wc[0];
            d = b; sceGxmTextureSetVAddrMode(&d, SCE_GXM_TEXTURE_ADDR_MIRROR); TR.vmask |= ((const uint32_t *)(const void *)&d)[0] ^ wb[0];
            TR.vrep = wb[0] & TR.vmask; TR.vclamp = wc[0] & TR.vmask;
            /* both modes must differ in word 0 alone, else nothing is trimmed */
            TR.ready = TR.umask && TR.vmask && TR.urep != TR.uclamp && TR.vrep != TR.vclamp && !(TR.umask & TR.vmask);
        }
    }
    fprintf(stderr, "VRW TRIM ab=%d (ux0:data/sho_native/vrw_trimab.txt 1 = 600 frames off, 600 on)\n", TR.ab_on);
    fprintf(stderr, "VRW TRIM on=%d ready=%d umask=%08X rep=%08X clamp=%08X vmask=%08X rep=%08X clamp=%08X (ux0:data/sho_native/vrw_trim.txt 1 = on)\n",
            TR.on, TR.ready, (unsigned)TR.umask, (unsigned)TR.urep, (unsigned)TR.uclamp, (unsigned)TR.vmask, (unsigned)TR.vrep, (unsigned)TR.vclamp);
}
static void tr_frame(uint32_t frame){
    tr_init();
    if (!TR.ready) return;
    TR.frame = frame; TR.seg = frame % TR_SEGS; TR.used = 0; TR.frames++;
    if (TR.ab_on) { const unsigned ph = frame / 600u & 1u; if (ph != TR.ab_phase || TR.frames == 1u) { TR.ab_phase = ph; fprintf(stderr, "VRW TRIMAB phase=%u trim=%u frame=%u\n", ph, ph, (unsigned)frame); } }
    if (TR.frames % 600u == 0u) {
        fprintf(stderr, "VRW TRIM frames=600 cand=%.1f trimmed=%.1f whole_texture=%.1f lit_cand=%.1f tri_in=%.1f whole=%.1f cut=%.1f gone=%.1f verts=%.1f full=%llu textures=%u why size/format/type/order/little/taken=%llu/%llu/%llu/%llu/%llu/%llu first_refused type=%08X fmt=%08X %ux%u (a frame)\n",
                TR.cand / 600.0, TR.trimmed / 600.0, TR.whole_tex / 600.0, TR.lit_cand / 600.0, TR.tri_in / 600.0, TR.tri_whole / 600.0, TR.tri_cut / 600.0,
                TR.tri_gone / 600.0, TR.verts_out / 600.0, (unsigned long long)TR.full, TR.ntex, (unsigned long long)TR.why[0], (unsigned long long)TR.why[1], (unsigned long long)TR.why[2], (unsigned long long)TR.why[3],
                (unsigned long long)TR.why[4], (unsigned long long)TR.why[5], (unsigned)TR.first_type, (unsigned)TR.first_fmt, (unsigned)TR.first_w, (unsigned)TR.first_h);
        memset(TR.why, 0, sizeof TR.why);
        for (unsigned i = 0; i < TR.ntex; i++) if (TR.tex[i].ok)
            fprintf(stderr, "VRW TRIM tex=%08X %ux%u rule=%u empty=%.1f%% keep u %.4f..%.4f v %.4f..%.4f\n", (unsigned)(uintptr_t)TR.tex[i].data, (unsigned)TR.tex[i].w,
                    (unsigned)TR.tex[i].h, (unsigned)TR.tex[i].rule, 100.0f * TR.tex[i].empty, TR.tex[i].u0, TR.tex[i].u1, TR.tex[i].v0, TR.tex[i].v1);
        TR.cand = TR.trimmed = TR.whole_tex = TR.lit_cand = TR.tri_in = TR.tri_whole = TR.tri_cut = TR.tri_gone = TR.verts_out = 0; TR.full = 0;
    }
}
/* a checksum of 256 of the texture's words (spread over it): its memory holding another texture is seen */
static uint32_t tr_sum(const uint8_t *d, uint32_t n){
    uint32_t s = 2166136261u;
    for (uint32_t i = 0; i < 256u; i++) { uint32_t w; memcpy(&w, d + 4u * ((uint64_t)i * n / 256u), 4); s = (s ^ w) * 16777619u; }
    return s;
}
/* rule 1: alpha 0 is empty; rule 2: all four 0 */
static int tr_rect(const SceGxmTexture *t, uint32_t rule, float *u0, float *u1, float *v0, float *v1){
    const void *data = sceGxmTextureGetData(t);
    const uint32_t w = sceGxmTextureGetWidth(t), h = sceGxmTextureGetHeight(t), fmt = (uint32_t)sceGxmTextureGetFormat(t);
    const uint32_t type = (uint32_t)sceGxmTextureGetType(t);
    if (!TR.first_set) { TR.first_set = 1; TR.first_type = type; TR.first_fmt = fmt; TR.first_w = w; TR.first_h = h; }
    if (!data || w < 8u || h < 8u || w > 1024u || h > 1024u) { TR.why[0]++; return 0; }
    if ((fmt & 0x9F000000u) != SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8) { TR.why[1]++; return 0; }
    const int swz = type == (uint32_t)SCE_GXM_TEXTURE_SWIZZLED;
    if (type != (uint32_t)SCE_GXM_TEXTURE_LINEAR && !swz) { TR.why[2]++; return 0; }
    if (swz && ((w & (w - 1u)) || (h & (h - 1u)))) { TR.why[3]++; return 0; }
    const uint32_t sw = fmt & 0x00007000u;
    if (sw != 0x0000u && sw != 0x1000u) { TR.why[1]++; return 0; }   /* ABGR / ARGB: alpha the high byte */
    const uint32_t n = w * h;
    unsigned i = 0;
    while (i < TR.ntex && !(TR.tex[i].data == data && TR.tex[i].w == w && TR.tex[i].h == h && TR.tex[i].rule == rule)) i++;
    if (i < TR.ntex && TR.frame - TR.tex[i].stamp < 60u) goto have;
    {
        const uint8_t *d = (const uint8_t *)data;
        const uint32_t sum = tr_sum(d, n);
        if (i < TR.ntex && TR.tex[i].sum == sum) { TR.tex[i].stamp = TR.frame; goto have; }
        if (i == TR.ntex) { if (TR.ntex < TR_TEX) TR.ntex++; else { i = TR.next; TR.next = (TR.next + 1u) % TR_TEX; } }
        uint32_t x0 = w, x1 = 0, y0 = h, y1 = 0, empty = 0;
        for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
            uint32_t at = y * w + x;
            if (swz) {   /* vrw221: vrw_gxm_texture.c swizzled(), the one maker of swizzled U8U8U8U8 textures here */
                const uint32_t sm = w < h ? w : h; uint32_t kb = 0; while ((1u << kb) < sm) kb++;
                uint32_t mx = 0, my = 0; const uint32_t lx = x & (sm - 1u), ly = y & (sm - 1u);
                for (uint32_t b = 0; b < kb; b++) { mx |= ((lx >> b) & 1u) << (2u * b + 1u); my |= ((ly >> b) & 1u) << (2u * b); }
                at = mx + my + (w > h ? (x >> kb) * sm * sm : (y >> kb) * sm * sm);
            }
            const uint8_t *p = d + 4u * at;
            const int e = rule == 1u ? p[3] == 0u : (p[0] | p[1] | p[2] | p[3]) == 0u;
            if (e) { empty++; continue; }
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
        TR.tex[i].data = data; TR.tex[i].w = w; TR.tex[i].h = h; TR.tex[i].rule = rule; TR.tex[i].sum = sum; TR.tex[i].stamp = TR.frame;
        TR.tex[i].empty = (float)empty / (float)n;
        if (x0 > x1) { TR.tex[i].ok = 1; TR.tex[i].u0 = TR.tex[i].u1 = TR.tex[i].v0 = TR.tex[i].v1 = -1.0f; goto have; }   /* all empty: nothing to draw */
        /* two texels wider; touching an edge: the opposite edge too (repeat filtering) */
        int ax0 = (int)x0 - 2, ax1 = (int)x1 + 3, ay0 = (int)y0 - 2, ay1 = (int)y1 + 3;
        if (ax0 <= 0 || ax1 >= (int)w) { if (ax0 <= 0) ax1 = (int)w; if (ax1 >= (int)w) ax0 = 0; }
        if (ay0 <= 0 || ay1 >= (int)h) { if (ay0 <= 0) ay1 = (int)h; if (ay1 >= (int)h) ay0 = 0; }
        if (ax0 < 0) ax0 = 0; if (ay0 < 0) ay0 = 0; if (ax1 > (int)w) ax1 = (int)w; if (ay1 > (int)h) ay1 = (int)h;
        TR.tex[i].u0 = (float)ax0 / (float)w; TR.tex[i].u1 = (float)ax1 / (float)w; TR.tex[i].v0 = (float)ay0 / (float)h; TR.tex[i].v1 = (float)ay1 / (float)h;
        TR.tex[i].ok = TR.tex[i].empty >= 0.40f && (TR.tex[i].u1 - TR.tex[i].u0) * (TR.tex[i].v1 - TR.tex[i].v0) < 0.85f;
    }
have:
    if (!TR.tex[i].ok) { TR.why[4]++; return 0; }
    TR.why[5]++;
    *u0 = TR.tex[i].u0; *u1 = TR.tex[i].u1; *v0 = TR.tex[i].v0; *v1 = TR.tex[i].v1;
    return 1;
}
static void tr_lerp(vrw_mvtx *o, const vrw_mvtx *a, const vrw_mvtx *b, float t){
    o->x = a->x + (b->x - a->x) * t; o->y = a->y + (b->y - a->y) * t; o->z = a->z + (b->z - a->z) * t;
    o->u = a->u + (b->u - a->u) * t; o->v = a->v + (b->v - a->v) * t;
    for (unsigned k = 0; k < 4u; k++) { const float c = (float)a->rgba[k] + ((float)b->rgba[k] - (float)a->rgba[k]) * t; o->rgba[k] = (uint8_t)(c < 0.0f ? 0.0f : c > 255.0f ? 255.0f : c + 0.5f); }
    for (unsigned k = 0; k < 3u; k++) o->n[k] = a->n[k] + (b->n[k] - a->n[k]) * t;
}
/* the draw, clipped: 1 drawn (or nothing left), 0 not taken (the caller draws it as before) */
static int tr_draw(SceGxmContext *ctx, const vrw_cmd *c, const float *fx){
    if (TR.ab_on && !TR.ab_phase) return 0;
    if (!TR.ready || !c->is3d || !c->textured || c->tsrc != VRW_SRC_TEXTURE || !c->blend_on || c->zwrite || c->skin || c->env || c->proj || c->spot
        || c->caster || c->vis || c->fogsoft || c->wrap || c->lines || !c->vbuf || !c->ibuf || c->nidx < 3u) return 0;
    if (c->st_wmask && (c->st_fail != VRW_STENCIL_KEEP || c->st_zfail != VRW_STENCIL_KEEP || c->st_pass != VRW_STENCIL_KEEP)) return 0;
    if (c->prim != VRW_PRIM_TRIANGLES && c->prim != VRW_PRIM_TRIANGLE_STRIP) return 0;
    if (c->eq != VRW_EQ_ADD && c->eq != VRW_EQ_REVERSE_SUBTRACT) return 0;
    uint32_t rule = 0;
    if (c->src == VRW_BLEND_SRC_ALPHA && (c->dst == VRW_BLEND_ONE || c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA)) rule = 1u;
    else if (c->src == VRW_BLEND_ONE && c->dst == VRW_BLEND_ONE && !c->fog) rule = 2u;
    if (!rule) return 0;
    const SceGxmTexture *t = vrw_gxm_ctex(&c->tex);
    const uint32_t w0 = ((const uint32_t *)(const void *)t)[0];
    const int urep = (w0 & TR.umask) == TR.urep, ucl = (w0 & TR.umask) == TR.uclamp, vrep = (w0 & TR.vmask) == TR.vrep, vcl = (w0 & TR.vmask) == TR.vclamp;
    if (!(urep || ucl) || !(vrep || vcl)) return 0;
    TR.cand++;
    float r0, r1, s0, s1;
    if (!tr_rect(t, rule, &r0, &r1, &s0, &s1)) { TR.whole_tex++; return 0; }
    const vrw_mvtx *v = (const vrw_mvtx *)c->vbuf;
    const uint32_t nt = c->prim == VRW_PRIM_TRIANGLES ? c->nidx / 3u : c->nidx - 2u;
    const uint32_t room = TR_SEG_BYTES / (uint32_t)sizeof(vrw_mvtx);
    if (TR.used + nt * 15u > room || nt * 15u > 65535u) { TR.full++; return 0; }   /* each triangle at most 5 after the cut */
    vrw_mvtx *out = (vrw_mvtx *)(void *)(TR.base + (size_t)TR.seg * TR_SEG_BYTES) + TR.used;
    uint32_t no = 0;
    const int all_empty = r0 < 0.0f;
    for (uint32_t k = 0; k < nt; k++) {
        uint32_t i0, i1, i2;
        if (c->prim == VRW_PRIM_TRIANGLES) { i0 = c->ibuf[3u * k]; i1 = c->ibuf[3u * k + 1u]; i2 = c->ibuf[3u * k + 2u]; }
        else { i0 = c->ibuf[k]; i1 = c->ibuf[k + 1u]; i2 = c->ibuf[k + 2u]; if (k & 1u) { const uint32_t s = i1; i1 = i2; i2 = s; } }
        if (i0 == i1 || i1 == i2 || i0 == i2) continue;   /* a strip's joint: nothing drawn */
        TR.tri_in++;
        if (all_empty) { TR.tri_gone++; continue; }
        vrw_mvtx P[9], Q[9]; float U[9], V[9], UQ[9], VQ[9]; unsigned np = 3, nq;
        P[0] = v[i0]; P[1] = v[i1]; P[2] = v[i2];
        float umin = 1e30f, umax = -1e30f, vmin = 1e30f, vmax = -1e30f;
        for (unsigned j = 0; j < 3u; j++) {
            U[j] = fx[0] * P[j].u + fx[1] * P[j].v + fx[2]; V[j] = fx[4] * P[j].u + fx[5] * P[j].v + fx[6];
            if (U[j] < umin) umin = U[j]; if (U[j] > umax) umax = U[j]; if (V[j] < vmin) vmin = V[j]; if (V[j] > vmax) vmax = V[j];
        }
        float ku = 0.0f, kv = 0.0f; int fits = 1;
        if (urep) { ku = tr_floor(umin); fits &= umax <= ku + 1.0f; } else fits &= umin >= 0.0f && umax <= 1.0f;
        if (vrep) { kv = tr_floor(vmin); fits &= vmax <= kv + 1.0f; } else fits &= vmin >= 0.0f && vmax <= 1.0f;
        if (!fits || !(umax - umin < 1e6f)) { out[no++] = P[0]; out[no++] = P[1]; out[no++] = P[2]; TR.tri_whole++; continue; }
        const float lim[4] = { ku + r0, ku + r1, kv + s0, kv + s1 };
        if (umin >= lim[0] && umax <= lim[1] && vmin >= lim[2] && vmax <= lim[3]) { out[no++] = P[0]; out[no++] = P[1]; out[no++] = P[2]; TR.tri_whole++; continue; }
        for (unsigned e = 0; e < 4u && np; e++) {   /* u >= lim0, u <= lim1, v >= lim2, v <= lim3 */
            nq = 0;
            for (unsigned j = 0; j < np; j++) {
                const unsigned jn = (j + 1u) % np;
                const float a = e < 2u ? U[j] : V[j], b = e < 2u ? U[jn] : V[jn];
                const float da = (e & 1u) ? lim[e] - a : a - lim[e], db = (e & 1u) ? lim[e] - b : b - lim[e];
                if (da >= 0.0f) { Q[nq] = P[j]; UQ[nq] = U[j]; VQ[nq] = V[j]; nq++; }
                if ((da >= 0.0f) != (db >= 0.0f)) {
                    const float tt = da / (da - db);
                    tr_lerp(&Q[nq], &P[j], &P[jn], tt); UQ[nq] = U[j] + (U[jn] - U[j]) * tt; VQ[nq] = V[j] + (V[jn] - V[j]) * tt; nq++;
                }
            }
            np = nq; memcpy(P, Q, np * sizeof P[0]); memcpy(U, UQ, np * sizeof U[0]); memcpy(V, VQ, np * sizeof V[0]);
        }
        if (np < 3u) { TR.tri_gone++; continue; }
        TR.tri_cut++;
        for (unsigned j = 1; j + 1u < np; j++) { out[no++] = P[0]; out[no++] = P[j]; out[no++] = P[j + 1u]; }
    }
    TR.trimmed++; TR.verts_out += no;
    if (!no) return 1;
    TR.used += no;
    sceGxmSetVertexStream(ctx, 0, out);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, TR.seq, no);
    return 1;
}

#define SCENE_TIME_EVERY 60u   /* vrw193: 60 again; vrw192d: 30 (the group A/B in fights); vrw121: 60 again; vrw120d: 10 (the light map / fog mask A/B); vrw119d: 10 (the group A/B); vrw118: 60 again; vrw117d: 10 (the group A/B, 17 groups); vrw95: 60 again; vrw93d: 10 (the fog depth A/B, per target); vrw90: 60 (no texture A/B); vrw73: 60, 5 timed frames a spot A/B phase; vrw84d: 10 (the textures' A/B) */
#define VRW_DIAG_GROUPS 0      /* vrw193: off; vrw192d: on (fight GPU cost by group); vrw66d: 1 = the picture drawn again without a group of draws on timed frames (GPUAB) */
enum { SEG_PICTURE, SEG_SCREEN, SEG_TARGET };
static uint64_t sched_frames, sched_hoisted, sched_merged, sched_direct, sched_split;
static struct { uint64_t n, us; } scene_time[3];
static uint32_t scene_time_frames, scene_time_samples;
/* ---- vrw222 (diagnostic, ux0:data/sho_native/vrw_fillb.txt "1"): VRW FILLB, the GPU's fill ceiling; VRW FX2D, the screen effects ----
 * FILLB: 6 phases of 300 frames, then off. Every frame of a phase two extra scenes into a 960 x 544 target of our own (nothing
 * reads it): 2 and 10 full-screen quads of one texture (our own pattern). VRW GPUT's keys other:<1000 + 10 x phase>x<quads> give
 * each scene's ms; (ms of 10 - ms of 2) / 8 = one full screen's fill. Phases: 0 4X, 64x128 linear, ONE/ONE; 1 the same without
 * MSAA; 2 4X SRC_ALPHA/ONE; 3 4X no blend; 4 4X 1024x512 linear ONE/ONE; 5 4X 64x128 swizzled ONE/ONE; vrw223: 6 4X untextured
 * ONE/ONE (white vertex colour); 7 4X 64x128 linear point-sampled ONE/ONE. 8 phases, then off.
 * vrw223 FX2D detail: in the dump frame every draw of a screen segment and every fog slice draw: its whole state (VRW FX2DD).
 * FX2D: one frame in 600 (frame % 600 == 450) every scene segment in drawing order: kind, target, size, its region, draws
 * (3D / 2D / 2D with an effect program), the 2D area in whole targets, and its 2D draws grouped by (effect, source, blend). */
static int fb_on = -1, fb_ok; static uint32_t fb_frames; static unsigned fb_last = 99u;
static vrwb_mem fb_cmem, fb_tmem; static SceGxmColorSurface fb_cs, fb_cs4; static SceGxmTexture fb_small, fb_big, fb_swz, fb_point;
static void fb_tex_state(SceGxmTexture *t){
    sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
}
static void fb_init(void){
    FILE *fp = fopen("ux0:data/sho_native/vrw_fillb.txt", "rb"); int ch = 0;
    if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
    fb_on = ch == '1';
    if (fb_on && SC.ready) {
        void *c = gpu_memory(&fb_cmem, SCENE_W * SCENE_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST);
        if (!c) c = gpu_memory(&fb_cmem, SCENE_W * SCENE_H * 4u, VRWB_MEM_GPU_RW);
        const uint32_t n = 1024u * 512u + 64u * 128u;
        uint8_t *t = (uint8_t *)gpu_memory(&fb_tmem, n * 4u, VRWB_MEM_GPU_READ);
        if (c && t) {
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t x = i & 63u, y = i >> 6 & 127u;
                t[4u * i] = (uint8_t)(x * 4u); t[4u * i + 1u] = (uint8_t)(y * 2u); t[4u * i + 2u] = 64u; t[4u * i + 3u] = (uint8_t)((x ^ y) * 3u);
            }
            fb_ok = sceGxmColorSurfaceInit(&fb_cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                           SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, c) >= 0
                 && sceGxmTextureInitLinear(&fb_small, t, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 64, 128, 0) >= 0
                 && sceGxmTextureInitSwizzled(&fb_swz, t, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 64, 128, 0) >= 0
                 && sceGxmTextureInitLinear(&fb_big, t + 64u * 128u * 4u, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 1024, 512, 0) >= 0;
            if (fb_ok) {
                fb_cs4 = fb_cs; sceGxmColorSurfaceSetScaleMode(&fb_cs4, SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE);
                fb_tex_state(&fb_small); fb_tex_state(&fb_swz); fb_tex_state(&fb_big);
                fb_point = fb_small; sceGxmTextureSetMinFilter(&fb_point, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&fb_point, SCE_GXM_TEXTURE_FILTER_POINT);
            }
        }
    }
    fprintf(stderr, "VRW FILLB on=%d ok=%d msaa4x=%d (ux0:data/sho_native/vrw_fillb.txt 1 = on; 8 phases of 300 frames, then off)\n", fb_on, fb_ok, MS.ok[2]);
}
static void fb_scene(SceGxmContext *ctx, unsigned ph, unsigned quads){
    const unsigned ms = ph == 1u || !MS.ok[2] ? 0u : 2u;
    const unsigned keep_rc = RCLIP_ON; RCLIP_ON = 0;
    if (sceGxmBeginScene(ctx, 0, ms ? MS.rt[2] : G.rt, NULL, NULL, NULL, ms ? &fb_cs4 : &fb_cs, NULL) < 0) { RCLIP_ON = keep_rc; return; }
    scene_state(ctx, (float)SCENE_W * 0.5f, (float)SCENE_H * 0.5f);
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.textured = ph == 6u ? 0u : 1u; c.colour_mask = VRW_MASK_ALL;
    if (ph != 3u) { c.blend_on = 1; c.src = ph == 2u ? VRW_BLEND_SRC_ALPHA : VRW_BLEND_ONE; c.dst = VRW_BLEND_ONE; c.eq = VRW_EQ_ADD; }
    const unsigned keep_ms = ms_cur; ms_cur = ms;
    SceGxmFragmentProgram *fp = program(ph == 6u ? 0u : 1u, &c, 0);   /* 2D, textured (6: not), no test */
    ms_cur = keep_ms;
    if (fp) {
        sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, fp);
        if (ph != 6u) sceGxmSetFragmentTexture(ctx, 0, ph == 4u ? &fb_big : ph == 5u ? &fb_swz : ph == 7u ? &fb_point : &fb_small);
        sceGxmSetVertexStream(ctx, 0, SC.quad);
        for (unsigned q = 0; q < quads; q++) sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
    }
    const unsigned keep_tag = gt_tag; gt_tag = 9u;
    (void)gt_end_scene(ctx, NULL, 1000u + 10u * ph, quads);
    gt_tag = keep_tag; RCLIP_ON = keep_rc;
}
static void fb_frame(SceGxmContext *ctx){
    if (fb_on < 0) fb_init();
    if (!fb_on || !fb_ok) return;
    const unsigned ph = fb_frames++ / 300u;
    if (ph != fb_last && fb_last != 8u) {
        fb_last = ph < 8u ? ph : 8u;
        if (ph < 8u) fprintf(stderr, "VRW FILLB phase=%u msaa=%s tex=%s blend=%s keys=other:%ux2,other:%ux10 frame=%u\n", ph, ph == 1u ? "none" : "4x",
                             ph == 4u ? "1024x512_linear" : ph == 5u ? "64x128_swizzled" : ph == 6u ? "none" : ph == 7u ? "64x128_linear_point" : "64x128_linear", ph == 2u ? "srcalpha_one" : ph == 3u ? "off" : "one_one",
                             1000u + 10u * ph, 1000u + 10u * ph, (unsigned)scene_time_frames);
        else fprintf(stderr, "VRW FILLB done frame=%u\n", (unsigned)scene_time_frames);
    }
    if (ph >= 8u) return;
    fb_scene(ctx, ph, 2u); fb_scene(ctx, ph, 10u);
}
/* ---- vrw224: the screen pass merged (VRW SMERGE). The game's last screen pass (vrw223 VRW FX2DD) is three full-screen
 * draws: A the picture copied (CONST, not blended), B the bloom target over it (CONST, 1 - dst colour / one), C the grain
 * texture over that (no effect program, one / source alpha). Drawn as one draw, not blended, the same sum:
 *   d = A + B (1 - A), out = C.rgb + d x C.a (alpha: the same with the alphas)
 * A, B, C each clamped to 0..1 as the GPU stores them (the 8-bit rounding between them is the only difference). Taken only
 * when the three are exactly that: consecutive, 2D, triangles of 6 indices, the same positions; B's u, v = A's; C's an
 * axis-wise linear map of A's; one colour each; A, B effect parameters without the alpha-one flag; colour mask all, no
 * depth, stencil or alpha test. Anything else is drawn as before.
 * ux0:data/sho_native/vrw_scrmerge.txt: "0" off; "1" 600 frames off / 600 on (VRW SMERGE phase lines); no file: on.
 * With "1" also, once every 600 frames in an on phase (frame % 600 == 900 % 600 + 0, the phase's middle), the pass is drawn
 * both ways into two surfaces of our own and compared on the CPU (one frame stalls): VRW SMERGE CHECK. */
static struct {
    int on, ab, ok; unsigned phase; uint32_t k;    /* k: the A draw of this frame's merge, UINT32_MAX none */
    int force_off;
    SceGxmShaderPatcherId id; SceGxmFragmentProgram *fp; const SceGxmProgramParameter *ua, *ub, *uc, *ut; SceGxmVertexProgram *vp;   /* vrw225: ut in the vertex program */
    float a[4], b[4], c[4], t[4];                  /* the colours (vertex colour x k), C's u, v map: u0, v0, du, dv */
    uint64_t frames, merged, refused, why[8];
    vrwb_mem cm[2]; SceGxmColorSurface cs[2]; int check_ok; uint64_t checks;
} SM = { .on = -1, .k = UINT32_MAX };
static const char sm_src[] =   /* vrw225: C's u, v from the vertex program (no texture read on computed coordinates) */
    "float4 main(float2 vUv : TEXCOORD0, float2 vUv2 : TEXCOORD1, uniform sampler2D tA : TEXUNIT0, uniform sampler2D tB : TEXUNIT1, uniform sampler2D tC : TEXUNIT2,"
    " uniform float4 uA, uniform float4 uB, uniform float4 uC) : COLOR"
    "{ float4 a = saturate(tex2D(tA, vUv) * uA); float4 b = saturate(tex2D(tB, vUv) * uB);"
    "  float4 c = saturate(tex2D(tC, vUv2) * uC);"
    "  float4 d = a + b * (1.0 - a); return c + d * c.a; }";
static const char sm_vs[] =
    "void main(float3 aPos, float2 aUv, uniform float4 uT, out float4 oPos : POSITION, out float2 vUv : TEXCOORD0, out float2 vUv2 : TEXCOORD1)"
    "{ oPos = float4(aPos, 1); vUv = aUv; vUv2 = uT.xy + aUv * uT.zw; }";
static void sm_init(void){
    FILE *fp = fopen("ux0:data/sho_native/vrw_scrmerge.txt", "rb"); int ch = 0;
    if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
    SM.on = ch == '1' || ch == '2'; SM.ab = ch == '1';   /* vrw225: off by default; 2 = on */
    if (SM.on) {
        SceGxmProgram *p = vrwp_compile("vrw_smerge.cg", sm_src, 1), *pv = vrwp_compile("vrw_smerge_v.cg", sm_vs, 0);
        const SceGxmProgramParameter *qp = pv ? sceGxmProgramFindParameterByName(pv, "aPos") : NULL, *qu = pv ? sceGxmProgramFindParameterByName(pv, "aUv") : NULL;
        SceGxmShaderPatcherId vid;
        SM.ok = p && pv && qp && qu && (SM.ut = sceGxmProgramFindParameterByName(pv, "uT")) && sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), pv, &vid) >= 0;
        if (SM.ok) {
            const SceGxmVertexAttribute at[2] = { { 0, (unsigned short)offsetof(vrw_vtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(qp) },
                                                  { 0, (unsigned short)offsetof(vrw_vtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(qu) } };
            const SceGxmVertexStream st = { (unsigned short)sizeof(vrw_vtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
            SM.ok = sceGxmShaderPatcherCreateVertexProgram(vrwp_patcher(), vid, at, 2, &st, 1, &SM.vp) >= 0;
        }
        SM.ok = SM.ok && sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), p, &SM.id) >= 0
             && (SM.ua = sceGxmProgramFindParameterByName(p, "uA")) && (SM.ub = sceGxmProgramFindParameterByName(p, "uB"))
             && (SM.uc = sceGxmProgramFindParameterByName(p, "uC"))
             && sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), SM.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, pv, &SM.fp) >= 0 && SM.fp;
        if (SM.ok && SM.ab) {
            SM.check_ok = 1;
            for (unsigned i = 0; i < 2u; i++) {
                void *m = gpu_memory(&SM.cm[i], SCENE_W * SCENE_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED);
                SM.check_ok = SM.check_ok && m && sceGxmColorSurfaceInit(&SM.cs[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                                                         SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, m) >= 0;
            }
        }
    }
    fprintf(stderr, "VRW SMERGE on=%d ab=%d ok=%d check=%d (ux0:data/sho_native/vrw_scrmerge.txt 1 = 600 frames off / on, 2 = on; else off)\n", SM.on, SM.ab, SM.ok, SM.check_ok);
}
static int sm_colour(const vrw_job *job, const vrw_cmd *c, const float *k, float out[4]){
    const vrw_vtx *v0 = &job->vtx[c->first_vtx + job->idx[c->first_idx]];
    for (uint32_t i = 1; i < 6u; i++) if (memcmp(job->vtx[c->first_vtx + job->idx[c->first_idx + i]].rgba, v0->rgba, 4)) return 0;
    for (unsigned j = 0; j < 4u; j++) out[j] = (float)v0->rgba[j] / 255.0f * (k ? k[j] : 1.0f);
    return 1;
}
static int sm_plain(const vrw_cmd *c){
    return !c->clear && !c->is3d && c->textured && !c->lines && c->prim == VRW_PRIM_TRIANGLES && c->nidx == 6u && !c->wrap && c->colour_mask == VRW_MASK_ALL
        && !c->ztest && !c->zwrite && c->st_func == VRW_CMP_ALWAYS && !c->at_on && !c->spot && !c->proj && !c->vis;
}
/* the A draw's index in [first, end) when the pass is the three draws, else UINT32_MAX (and the reason counted) */
static uint32_t sm_match(const vrw_job *job, uint32_t first, uint32_t end){
    uint32_t k = first;
    while (k < end && k < job->ncmds && job->cmds[k].clear) k++;
    if (k + 3u != end || end > job->ncmds || !job->vtx || !job->idx || !job->fx) { SM.why[0]++; return UINT32_MAX; }
    const vrw_cmd *a = &job->cmds[k], *b = a + 1, *c = a + 2;
    if (!sm_plain(a) || !sm_plain(b) || !sm_plain(c)) { SM.why[1]++; return UINT32_MAX; }
    if (a->fx != VRW_FX_CONST || a->tsrc != VRW_SRC_SCENE || a->blend_on
        || b->fx != VRW_FX_CONST || b->tsrc < VRW_SRC_FX0 || !b->blend_on || b->src != VRW_BLEND_ONE_MINUS_DST_COLOUR || b->dst != VRW_BLEND_ONE || b->eq != VRW_EQ_ADD
        || c->fx != VRW_FX_NONE || c->tsrc != VRW_SRC_TEXTURE || !c->blend_on || c->src != VRW_BLEND_ONE || c->dst != VRW_BLEND_SRC_ALPHA || c->eq != VRW_EQ_ADD) { SM.why[2]++; return UINT32_MAX; }
    const vrw_fx_param *xa = &job->fx[a->fx_slot], *xb = &job->fx[b->fx_slot];
    if ((xa->pad & 1u) || (xb->pad & 1u)) { SM.why[3]++; return UINT32_MAX; }
    float ua[6], va[6];
    for (uint32_t i = 0; i < 6u; i++) {
        const vrw_vtx *p = &job->vtx[a->first_vtx + job->idx[a->first_idx + i]], *q = &job->vtx[b->first_vtx + job->idx[b->first_idx + i]],
                      *r = &job->vtx[c->first_vtx + job->idx[c->first_idx + i]];
        if (p->x != q->x || p->y != q->y || p->x != r->x || p->y != r->y || p->u != q->u || p->v != q->v) { SM.why[4]++; return UINT32_MAX; }
        ua[i] = p->u; va[i] = p->v;
    }
    /* C's u, v = t0 + A's x dt per axis: from the extremes of A's, then checked at every vertex */
    unsigned lo = 0, hi = 0, vlo = 0, vhi = 0;
    for (unsigned i = 1; i < 6u; i++) { if (ua[i] < ua[lo]) lo = i; if (ua[i] > ua[hi]) hi = i; if (va[i] < va[vlo]) vlo = i; if (va[i] > va[vhi]) vhi = i; }
    if (!(ua[hi] > ua[lo]) || !(va[vhi] > va[vlo])) { SM.why[5]++; return UINT32_MAX; }
    const vrw_vtx *cl = &job->vtx[c->first_vtx + job->idx[c->first_idx + lo]], *ch = &job->vtx[c->first_vtx + job->idx[c->first_idx + hi]];
    const vrw_vtx *cvl = &job->vtx[c->first_vtx + job->idx[c->first_idx + vlo]], *cvh = &job->vtx[c->first_vtx + job->idx[c->first_idx + vhi]];
    const float du = (ch->u - cl->u) / (ua[hi] - ua[lo]), dv = (cvh->v - cvl->v) / (va[vhi] - va[vlo]);
    const float u0 = cl->u - ua[lo] * du, v0 = cvl->v - va[vlo] * dv;
    for (uint32_t i = 0; i < 6u; i++) {
        const vrw_vtx *r = &job->vtx[c->first_vtx + job->idx[c->first_idx + i]];
        const float eu = r->u - (u0 + ua[i] * du), ev = r->v - (v0 + va[i] * dv);
        if (eu > 1e-5f || eu < -1e-5f || ev > 1e-5f || ev < -1e-5f) { SM.why[6]++; return UINT32_MAX; }
    }
    if (!sm_colour(job, a, xa->k, SM.a) || !sm_colour(job, b, xb->k, SM.b) || !sm_colour(job, c, NULL, SM.c)) { SM.why[7]++; return UINT32_MAX; }
    SM.t[0] = u0; SM.t[1] = v0; SM.t[2] = du; SM.t[3] = dv;
    return k;
}
static int sm_target_tex(const vrw_job *job, const vrw_cmd *c, SceGxmTexture *t){   /* as replay samples a target (vrw29) */
    const SceGxmTexture *tt = target_texture(c->tsrc);
    if (!tt) return 0;
    const vrw_fx_param *xp = &job->fx[c->fx_slot];
    *t = *tt;
    const SceGxmTextureFilter f = xp->filter == VRW_FILTER_LINEAR ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
    sceGxmTextureSetMinFilter(t, f); sceGxmTextureSetMagFilter(t, f);
    sceGxmTextureSetUAddrMode(t, fx_addr(xp->addr_u, sceGxmTextureGetWidth(t))); sceGxmTextureSetVAddrMode(t, fx_addr(xp->addr_v, sceGxmTextureGetHeight(t)));
    return 1;
}
/* in replay: the merged draw for draws k .. k + 2; 1 = drawn */
static int sm_draw(SceGxmContext *ctx, const vrw_job *job, uint32_t k){
    const vrw_cmd *a = &job->cmds[k], *b = a + 1, *c = a + 2;
    SceGxmTexture ta, tb; const SceGxmTexture *tc = vrw_gxm_ctex(&c->tex);
    if (!tc || !sm_target_tex(job, a, &ta) || !sm_target_tex(job, b, &tb)) { SM.refused++; return 0; }
    void *fu = NULL, *vu = NULL;
    sceGxmSetVertexProgram(ctx, SM.vp); sceGxmSetFragmentProgram(ctx, SM.fp);
    if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu || sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; SM.refused++; return 0; }
    sceGxmSetUniformDataF(vu, SM.ut, 0, 4, SM.t);
    sceGxmSetUniformDataF(fu, SM.ua, 0, 4, SM.a); sceGxmSetUniformDataF(fu, SM.ub, 0, 4, SM.b);
    sceGxmSetUniformDataF(fu, SM.uc, 0, 4, SM.c);
    sceGxmSetFragmentTexture(ctx, 0, &ta); sceGxmSetFragmentTexture(ctx, 1, &tb); sceGxmSetFragmentTexture(ctx, 2, tc);
    sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 255);
    sceGxmSetVertexStream(ctx, 0, job->vtx + a->first_vtx);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, job->idx + a->first_idx, 6);
    SM.merged++;
    return 1;
}
/* the frame's screen pass [first, end): decides SM.k (before its scene); the A/B phase, the check */
static void sm_frame(SceGxmContext *ctx, const vrw_job *job, uint32_t first, uint32_t end){
    if (SM.on < 0) sm_init();
    SM.k = sm_k = UINT32_MAX;
    if (!SM.on || !SM.ok) return;
    SM.frames++;
    if (SM.ab) {
        const unsigned ph = (unsigned)(scene_time_frames / 600u & 1u);
        if (ph != SM.phase || SM.frames == 1u) { SM.phase = ph; fprintf(stderr, "VRW SMERGE phase=%u merge=%u frame=%u\n", ph, ph, (unsigned)scene_time_frames); }
        if (!ph) return;
    }
    const uint32_t k = sm_match(job, first, end);
    if (k == UINT32_MAX) return;
    if (SM.ab && SM.check_ok && scene_time_frames % 600u == 300u) {   /* both ways into our two surfaces, compared */
        for (unsigned w = 0; w < 2u; w++) {
            SM.k = sm_k = w ? k : UINT32_MAX;
            (void)pass_draw(ctx, job, &SM.cs[w], G.rt, NULL, first, end, SCENE_W, SCENE_H, 0, 0, 0, NULL, NULL);
        }
        sceGxmFinish(ctx);
        const uint32_t *p = (const uint32_t *)(const void *)SM.cm[0].base, *q = (const uint32_t *)(const void *)SM.cm[1].base;
        uint64_t diff = 0, over1 = 0, over2 = 0; unsigned worst = 0;
        for (uint32_t i = 0; i < SCENE_W * SCENE_H; i++) {
            if (p[i] == q[i]) continue;
            diff++;
            unsigned m = 0;
            for (unsigned ch = 0; ch < 3u; ch++) { const int d = (int)(p[i] >> 8 * ch & 0xFFu) - (int)(q[i] >> 8 * ch & 0xFFu); const unsigned ad = (unsigned)(d < 0 ? -d : d); if (ad > m) m = ad; }
            if (m > 1u) over1++;
            if (m > 2u) over2++;
            if (m > worst) worst = m;
        }
        SM.checks++;
        fprintf(stderr, "VRW SMERGE CHECK frame=%u pixels=%u differ=%llu rgb_over1=%llu rgb_over2=%llu worst_rgb=%u\n", (unsigned)scene_time_frames, SCENE_W * SCENE_H,
                (unsigned long long)diff, (unsigned long long)over1, (unsigned long long)over2, worst);
    }
    SM.k = sm_k = k;
}
static void sm_report(void){
    if (!SM.on || !SM.ok || !SM.frames || SM.frames % 600u) return;
    fprintf(stderr, "VRW SMERGE frames=600 merged=%llu refused=%llu why count/kinds/fx_alpha/positions/uv_flat/uv_map/colours=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu\n",
            (unsigned long long)SM.merged, (unsigned long long)SM.refused, (unsigned long long)SM.why[0], (unsigned long long)SM.why[1], (unsigned long long)SM.why[2],
            (unsigned long long)SM.why[3], (unsigned long long)SM.why[4], (unsigned long long)SM.why[5], (unsigned long long)SM.why[6], (unsigned long long)SM.why[7]);
    SM.merged = SM.refused = 0; memset(SM.why, 0, sizeof SM.why);
}
/* ---- vrw225: a MatFX dual material's two layers in one draw (VRW DMERGE). scene_objects.c mx_dual draws a dual material's
 * mesh twice (vrw224 marks: veg 3 the base layer, 4 the second): the same vertices and indices, its own texture and uv
 * transform each. When both layers are added to the picture (one / one or source alpha / one, equation add) the picture gets
 * dst + s1 + s2 either way (s = the layer's colour after its fog, x its alpha for source alpha; clamped once instead of twice,
 * the same for sums of positive terms; the 8-bit rounding of s1 and s2 apart is the only difference). Taken only when the
 * two are consecutive commands, unlit, not skinned, textured from a raster, no effect program, no environment map, projected
 * or spot light, caster, visibility test, soft fog, wrap in the shader or alpha test; the same mesh, cull, depth, stencil,
 * colour mask, fog and 3D uniforms. Anything else is drawn as before.
 * ux0:data/sho_native/vrw_dualmerge.txt: "1" 1200 frames off / 1200 on (VRW DMERGE phase lines; the screen merge's A/B
 * goes by 600, so the four pairs of phases come in turn), "2" on; else off. With "1", once every 1200 frames in an on phase
 * every pair of the frame is drawn alone (no depth test, on black) both ways into two surfaces of our own and compared
 * (VRW DMERGE CHECK; that frame stalls). */
static struct {
    int on, ab, ok, now; unsigned phase;
    SceGxmVertexProgram *vp; const SceGxmProgram *vprog; SceGxmShaderPatcherId fid; SceGxmFragmentProgram *fp[3][16];
    const SceGxmProgramParameter *uclip, *umat, *ufog, *uuv, *uuv2, *ufc, *uf;
    uint64_t frames, pairs, merged, refused, why[4];
    vrwb_mem cm[2]; SceGxmColorSurface cs[2]; int check_ok;
} DM = { .on = -1 };
static const char dm_vs[] =
    "void main(float3 aPos, float2 aUv, float4 aCol, uniform float4 uClip[4], uniform float4 uMat, uniform float4 uFog, uniform float4 uUv[2], uniform float4 uUv2[2],"
    " out float4 oPos : POSITION, out float4 vCol : COLOR0, out float2 vUv : TEXCOORD0, out float vFog : TEXCOORD1, out float2 vUv2 : TEXCOORD2)"
    "{ float4 p = float4(aPos, 1); oPos = float4(dot(uClip[0], p), dot(uClip[1], p), dot(uClip[2], p), dot(uClip[3], p)); vCol = aCol * uMat;" VRW_UV VRW_FOG
    " vUv2 = float2(dot(uUv2[0].xyz, float3(aUv, 1.0)), dot(uUv2[1].xyz, float3(aUv, 1.0))); }";
static const char dm_fs[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, float vFog : TEXCOORD1, float2 vUv2 : TEXCOORD2, uniform sampler2D t1 : TEXUNIT0, uniform sampler2D t2 : TEXUNIT1,"
    " uniform float4 uFogCol, uniform float4 uF) : COLOR"
    "{ float4 a = vCol * tex2D(t1, vUv); float4 b = vCol * tex2D(t2, vUv2); float f = lerp(1.0, vFog, uF.z);"
    "  a.rgb = lerp(uFogCol.rgb, a.rgb, f); b.rgb = lerp(uFogCol.rgb, b.rgb, f);"
    "  float wa = lerp(1.0, a.a, uF.x); float wb = lerp(1.0, b.a, uF.y); return float4(a.rgb * wa + b.rgb * wb, a.a * wa + b.a * wb); }";
static void dm_init(void){
    FILE *fp = fopen("ux0:data/sho_native/vrw_dualmerge.txt", "rb"); int ch = 0;
    if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
    DM.on = ch == '1' || ch == '2'; DM.ab = ch == '1';
    if (DM.on) do {
        SceGxmShaderPatcher *patcher = vrwp_patcher();
        SceGxmProgram *v = vrwp_compile("vrw_dmerge_v.cg", dm_vs, 0), *f = vrwp_compile("vrw_dmerge_f.cg", dm_fs, 1);
        if (!v || !f) break;
        const SceGxmProgramParameter *qp = sceGxmProgramFindParameterByName(v, "aPos"), *qu = sceGxmProgramFindParameterByName(v, "aUv"), *qc = sceGxmProgramFindParameterByName(v, "aCol");
        DM.uclip = sceGxmProgramFindParameterByName(v, "uClip"); DM.umat = sceGxmProgramFindParameterByName(v, "uMat"); DM.ufog = sceGxmProgramFindParameterByName(v, "uFog");
        DM.uuv = sceGxmProgramFindParameterByName(v, "uUv"); DM.uuv2 = sceGxmProgramFindParameterByName(v, "uUv2");
        DM.ufc = sceGxmProgramFindParameterByName(f, "uFogCol"); DM.uf = sceGxmProgramFindParameterByName(f, "uF");
        if (!qp || !qu || !qc || !DM.uclip || !DM.umat || !DM.ufog || !DM.uuv || !DM.uuv2 || !DM.ufc || !DM.uf) break;
        SceGxmShaderPatcherId vi;
        if (sceGxmShaderPatcherRegisterProgram(patcher, v, &vi) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, f, &DM.fid) < 0) break;
        const SceGxmVertexAttribute at[3] = {
            { 0, (unsigned short)offsetof(vrw_mvtx, x), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, (unsigned short)sceGxmProgramParameterGetResourceIndex(qp) },
            { 0, (unsigned short)offsetof(vrw_mvtx, u), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)sceGxmProgramParameterGetResourceIndex(qu) },
            { 0, (unsigned short)offsetof(vrw_mvtx, rgba), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)sceGxmProgramParameterGetResourceIndex(qc) },
        };
        const SceGxmVertexStream st = { (unsigned short)sizeof(vrw_mvtx), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
        if (sceGxmShaderPatcherCreateVertexProgram(patcher, vi, at, 3, &st, 1, &DM.vp) < 0) break;
        DM.vprog = v; DM.ok = 1;
        if (DM.ab) {
            DM.check_ok = 1;
            for (unsigned i = 0; i < 2u; i++) {
                void *m = gpu_memory(&DM.cm[i], SCENE_W * SCENE_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED);
                DM.check_ok = DM.check_ok && m && sceGxmColorSurfaceInit(&DM.cs[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                                                         SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, m) >= 0;
            }
        }
    } while (0);
    fprintf(stderr, "VRW DMERGE on=%d ab=%d ok=%d check=%d (ux0:data/sho_native/vrw_dualmerge.txt 1 = 1200 frames off / on, 2 = on)\n", DM.on, DM.ab, DM.ok, DM.check_ok);
}
static SceGxmFragmentProgram *dm_prog(unsigned mask){
    const unsigned m = ms_cur <= 2u ? ms_cur : 0u, k = mask & 15u;
    if (!DM.fp[m][k]) {
        SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
        bi.colorMask = gxm_mask(k); bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        bi.colorSrc = bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.colorDst = bi.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
        if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), DM.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     m == 2u ? SCE_GXM_MULTISAMPLE_4X : m == 1u ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE, &bi, DM.vprog, &DM.fp[m][k]) < 0) DM.fp[m][k] = NULL;
    }
    return DM.fp[m][k];
}
static int dm_one(const vrw_cmd *c){
    return c->is3d && !c->clear && !c->skin && !c->lit && !c->env && !c->proj && !c->spot && !c->spot_unlit && !c->caster && !c->vis && !c->fogsoft && !c->lines
        && c->textured && c->tsrc == VRW_SRC_TEXTURE && !c->fx && !c->wrap && !(c->at_on && !c->at_redundant) && c->vbuf && c->ibuf
        && c->blend_on && c->dst == VRW_BLEND_ONE && c->eq == VRW_EQ_ADD && (c->src == VRW_BLEND_ONE || c->src == VRW_BLEND_SRC_ALPHA);
}
/* draws k (base) and k + 1 (second layer) mergeable */
static int dm_pair_ok(const vrw_job *job, uint32_t k, uint32_t end){
    if (k + 1u >= end || k + 1u >= job->ncmds || !job->u3d) return 0;
    const vrw_cmd *a = &job->cmds[k], *b = a + 1;
    if (a->veg != 3u || b->veg != 4u) return 0;
    DM.pairs++;
    if (!dm_one(a) || !dm_one(b)) { DM.why[0]++; return 0; }
    if (a->vbuf != b->vbuf || a->ibuf != b->ibuf || a->nidx != b->nidx || a->prim != b->prim) { DM.why[1]++; return 0; }
    if (a->cull != b->cull || a->ztest != b->ztest || a->zwrite != b->zwrite || a->colour_mask != b->colour_mask || a->fog != b->fog
        || a->st_func != b->st_func || a->st_fail != b->st_fail || a->st_zfail != b->st_zfail || a->st_pass != b->st_pass
        || a->st_ref != b->st_ref || a->st_mask != b->st_mask || a->st_wmask != b->st_wmask) { DM.why[2]++; return 0; }
    if (a->u3d != b->u3d && memcmp(job->u3d + VRW_U3D * a->u3d, job->u3d + VRW_U3D * b->u3d, VRW_U3D * sizeof(float))) { DM.why[3]++; return 0; }
    return 1;
}
static int dm_draw(SceGxmContext *ctx, const vrw_job *job, uint32_t k, float hw, float hh){
    const vrw_cmd *a = &job->cmds[k], *b = a + 1;
    const SceGxmTexture *t1 = vrw_gxm_ctex(&a->tex), *t2 = vrw_gxm_ctex(&b->tex);
    SceGxmFragmentProgram *fp = dm_prog(a->colour_mask);
    if (!t1 || !t2 || !fp) { DM.refused++; return 0; }
    sceGxmSetVertexProgram(ctx, DM.vp); sceGxmSetFragmentProgram(ctx, fp);
    sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0.5f, 0.5f);
    sceGxmSetCullMode(ctx, a->cull == 1u ? SCE_GXM_CULL_CW : a->cull == 2u ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE);
    sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetFrontDepthFunc(ctx, a->ztest ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, a->zwrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, gxm_cmp(a->st_func), gxm_stencil_op(a->st_fail), gxm_stencil_op(a->st_zfail), gxm_stencil_op(a->st_pass), a->st_mask, a->st_wmask);
    sceGxmSetFrontStencilRef(ctx, a->st_ref);
    sceGxmSetFragmentTexture(ctx, 0, t1); sceGxmSetFragmentTexture(ctx, 1, t2);
    void *vu = NULL, *fu = NULL;
    if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &vu) < 0 || !vu || sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; DM.refused++; return 0; }
    static const float uv_identity[8] = { 1, 0, 0, 0, 0, 1, 0, 0 };
    const float *u = job->u3d + VRW_U3D * a->u3d;
    const float *fa = a->mfx && job->mfx ? job->mfx + VRW_MFX_FLOATS * (a->mfx - 1u) : uv_identity;
    const float *fb = b->mfx && job->mfx ? job->mfx + VRW_MFX_FLOATS * (b->mfx - 1u) : uv_identity;
    sceGxmSetUniformDataF(vu, DM.uclip, 0, 16, u); sceGxmSetUniformDataF(vu, DM.umat, 0, 4, u + 16); sceGxmSetUniformDataF(vu, DM.ufog, 0, 4, u + 20);
    sceGxmSetUniformDataF(vu, DM.uuv, 0, 8, fa); sceGxmSetUniformDataF(vu, DM.uuv2, 0, 8, fb);
    const float wf[4] = { a->src == VRW_BLEND_SRC_ALPHA ? 1.0f : 0.0f, b->src == VRW_BLEND_SRC_ALPHA ? 1.0f : 0.0f, a->fog ? 1.0f : 0.0f, 0.0f };
    sceGxmSetUniformDataF(fu, DM.ufc, 0, 4, u + 24); sceGxmSetUniformDataF(fu, DM.uf, 0, 4, wf);
    sceGxmSetVertexStream(ctx, 0, a->vbuf);
    sceGxmDraw(ctx, gxm_prim(a->prim), SCE_GXM_INDEX_FORMAT_U16, a->ibuf, a->nidx);
    DM.merged++;
    return 1;
}
/* once a frame, before its scenes: the phase; the check */
static void dm_frame(SceGxmContext *ctx, const vrw_job *job){
    if (DM.on < 0) dm_init();
    dm_now = 0;
    if (!DM.on || !DM.ok) return;
    DM.frames++;
    if (DM.frames % 600u == 0u) {
        fprintf(stderr, "VRW DMERGE frames=600 pairs=%llu merged=%llu refused=%llu why kinds/mesh/state/uniforms=%llu/%llu/%llu/%llu\n", (unsigned long long)DM.pairs,
                (unsigned long long)DM.merged, (unsigned long long)DM.refused, (unsigned long long)DM.why[0], (unsigned long long)DM.why[1], (unsigned long long)DM.why[2], (unsigned long long)DM.why[3]);
        DM.pairs = DM.merged = DM.refused = 0; memset(DM.why, 0, sizeof DM.why);
    }
    if (DM.ab) {
        const unsigned ph = (unsigned)(scene_time_frames / 1200u & 1u);
        if (ph != DM.phase || DM.frames == 1u) { DM.phase = ph; fprintf(stderr, "VRW DMERGE phase=%u merge=%u frame=%u\n", ph, ph, (unsigned)scene_time_frames); }
        if (!ph) return;
    }
    if (DM.ab && DM.check_ok && scene_time_frames % 1200u == 600u) {   /* every pair alone, both ways */
        static vrw_cmd tmp[256]; uint32_t n = 0;
        for (uint32_t k = 0; k + 1u < job->ncmds && n + 2u <= 256u; k++) {
            if (job->cmds[k].veg != 3u || !dm_pair_ok(job, k, job->ncmds)) continue;
            for (unsigned j = 0; j < 2u; j++) {
                vrw_cmd *t = &tmp[n++]; *t = job->cmds[k + j];
                t->ztest = 0; t->zwrite = 0; t->st_func = VRW_CMP_ALWAYS; t->st_fail = t->st_zfail = t->st_pass = VRW_STENCIL_KEEP; t->st_mask = t->st_wmask = 0xFF;
            }
            k++;
        }
        if (n) {
            vrw_job tj = *job; tj.cmds = tmp; tj.ncmds = n;
            const unsigned keep_rc = RCLIP_ON, keep_ms = ms_cur; RCLIP_ON = 0; ms_cur = 0;
            for (unsigned w = 0; w < 2u; w++) { dm_now = (int)w; (void)pass_draw(ctx, &tj, &DM.cs[w], G.rt, NULL, 0, n, SCENE_W, SCENE_H, 0, 0, 1, NULL, NULL); }
            RCLIP_ON = keep_rc; ms_cur = keep_ms;
            sceGxmFinish(ctx);
            const uint32_t *p = (const uint32_t *)(const void *)DM.cm[0].base, *q = (const uint32_t *)(const void *)DM.cm[1].base;
            uint64_t lit = 0, diff = 0, over1 = 0, over2 = 0; unsigned worst = 0;
            for (uint32_t i = 0; i < SCENE_W * SCENE_H; i++) {
                if ((p[i] & 0xFFFFFFu) != 0u) lit++;
                if (p[i] == q[i]) continue;
                diff++;
                unsigned m = 0;
                for (unsigned c = 0; c < 3u; c++) { const int d = (int)(p[i] >> 8 * c & 0xFFu) - (int)(q[i] >> 8 * c & 0xFFu); const unsigned ad = (unsigned)(d < 0 ? -d : d); if (ad > m) m = ad; }
                if (m > 1u) over1++;
                if (m > 2u) over2++;
                if (m > worst) worst = m;
            }
            fprintf(stderr, "VRW DMERGE CHECK frame=%u pairs=%u lit_pixels=%llu differ=%llu rgb_over1=%llu rgb_over2=%llu worst_rgb=%u\n", (unsigned)scene_time_frames, n / 2u,
                    (unsigned long long)lit, (unsigned long long)diff, (unsigned long long)over1, (unsigned long long)over2, worst);
        }
    }
    dm_now = 1;
}
/* ---- vrw228: a 2D table draw (LUT_CHANNEL) whose table is a formula, computed (VRW GRAIN). The last boss's grain
 * (vrw227: the whole table every frame, 92% of frames a new one) is, per channel, v(i) = clamp(floor(i x s + o), 0, 255)
 * with its own s, o each frame. The table program reads the image, then the table at the value read (a dependent read,
 * ~2.1 ms on the whole screen at the boss). Here the CPU finds s, o for each channel of the frame's table (the slope
 * that leaves the widest room for o: the room is concave in s, so a ternary search; then every entry checked in float as
 * the GPU computes it, with a margin from the integer steps), and the program computes the entry instead of reading it:
 *   i = floor(dot(image.rgb, sel.rgb) x 255 + 0.5), v = clamp(floor(i x s + o), 0, 255) / 255, x vertex colour x k
 * the same entry, the same output. Taken only when sel is one channel at 1, every channel fits, alpha is one value, no
 * alpha test, the image is a raster; else the table program as before.
 * ux0:data/sho_native/vrw_grain.txt: "1" 600 frames off / 600 on + a pixel check once in each on phase (the draw alone,
 * both ways, compared: VRW GRAIN CHECK; that frame stalls); "2" on; else off. */
static struct {
    int on, ab, ok, now; unsigned phase;
    SceGxmShaderPatcherId id; const SceGxmProgramParameter *uk, *usel, *us, *uo;
    struct { uint32_t key; unsigned ms; SceGxmFragmentProgram *fp; } prog[8]; unsigned nprog;
    uint32_t hash; int fit_ok; float s[4], o[4];
    uint64_t frames, drawn, refused, fits, misfits, why[4];
    vrwb_mem cm[2]; SceGxmColorSurface cs[2]; int check_ok;
} GC = { .on = -1 };
static const char gc_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D tex : TEXUNIT0, uniform float4 uK, uniform float4 uSel,"
    " uniform float4 uS, uniform float4 uO) : COLOR"
    "{ float4 t = tex2D(tex, vUv); float i = floor(dot(t.rgb, uSel.rgb) * 255.0 + 0.5);"
    "  float4 v = clamp(floor(i * uS + uO), 0.0, 255.0) * (1.0 / 255.0); return v * vCol * uK; }";
static void gc_init(void){
    FILE *fp = fopen("ux0:data/sho_native/vrw_grain.txt", "rb"); int ch = 0;
    if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
    GC.on = ch == '1' || ch == '2'; GC.ab = ch == '1';
    if (GC.on) {
        SceGxmProgram *p = vrwp_compile("vrw_grain.cg", gc_src, 1);
        GC.ok = p && sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), p, &GC.id) >= 0
             && (GC.uk = sceGxmProgramFindParameterByName(p, "uK")) && (GC.usel = sceGxmProgramFindParameterByName(p, "uSel"))
             && (GC.us = sceGxmProgramFindParameterByName(p, "uS")) && (GC.uo = sceGxmProgramFindParameterByName(p, "uO"));
        if (GC.ok && GC.ab) {
            GC.check_ok = 1;
            for (unsigned i = 0; i < 2u; i++) {
                void *m = gpu_memory(&GC.cm[i], SCENE_W * SCENE_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED);
                GC.check_ok = GC.check_ok && m && sceGxmColorSurfaceInit(&GC.cs[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                                                         SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCENE_W, SCENE_H, SCENE_W, m) >= 0;
            }
        }
    }
    fprintf(stderr, "VRW GRAIN on=%d ab=%d ok=%d check=%d (ux0:data/sho_native/vrw_grain.txt 1 = 600 frames off / on, 2 = on)\n", GC.on, GC.ab, GC.ok, GC.check_ok);
}
/* vrw229: only the steps bind. For a rising table, of each run of one value v the first index gives the tightest
 * s i + o >= v and the last the tightest s i + o < v + 1 (s >= 0); ~25 steps instead of 256 entries (vrw228's search over
 * all 256 took ~45 ms a frame of the render thread: the table changes nearly every frame) */
typedef struct { float lx[256], lv[256], ux[256], uv[256]; unsigned nl, nu; } gc_cons;
static void gc_cons_make(const uint8_t (*lut)[4], unsigned ch, gc_cons *k){
    k->nl = k->nu = 0;
    for (unsigned i = 0; i < 256u; i++) {
        const unsigned v = lut[i][ch];
        if (v >= 1u && (i == 0u || lut[i - 1u][ch] != v)) { k->lx[k->nl] = (float)i; k->lv[k->nl] = (float)v; k->nl++; }
        if (v < 255u && (i == 255u || lut[i + 1u][ch] != v)) { k->ux[k->nu] = (float)i; k->uv[k->nu] = (float)(v + 1u); k->nu++; }
    }
}
/* the room for o at slope s: min(U - s x) - max(L - s x); *mid its middle */
static float gc_room(const gc_cons *k, float s, float *mid){
    float lo = -1e30f, hi = 1e30f;
    for (unsigned j = 0; j < k->nl; j++) { const float t = k->lv[j] - s * k->lx[j]; if (t > lo) lo = t; }
    for (unsigned j = 0; j < k->nu; j++) { const float t = k->uv[j] - s * k->ux[j]; if (t < hi) hi = t; }
    *mid = 0.5f * (lo + hi);
    return hi - lo;
}
static int gc_fit_channel(const uint8_t (*lut)[4], unsigned ch, float *s_out, float *o_out){
    for (unsigned i = 1; i < 256u; i++) if (lut[i][ch] < lut[i - 1u][ch]) return 0;   /* rising only */
    static gc_cons k;
    gc_cons_make(lut, ch, &k);
    float a = 0.0f, b = 2.0f, m;
    for (unsigned it = 0; it < 40u; it++) {
        const float c1 = a + (b - a) / 3.0f, c2 = b - (b - a) / 3.0f;
        if (gc_room(&k, c1, &m) < gc_room(&k, c2, &m)) a = c1; else b = c2;
    }
    const float s = 0.5f * (a + b), w = gc_room(&k, s, &m);
    if (!(w > 0.002f)) return 0;
    for (unsigned i = 0; i < 256u; i++) {   /* every entry, as the GPU computes it, with room from the steps */
        const float y = (float)i * s + m; const float f = tr_floor(y);
        int q = (int)f; if (q < 0) q = 0; if (q > 255) q = 255;
        if ((unsigned)q != lut[i][ch]) return 0;
        if (f >= 0.0f && f <= 254.0f && (y - f < 0.0005f || y - f > 0.9995f)) return 0;
    }
    *s_out = s; *o_out = m;
    return 1;
}
static int gc_fit(const vrw_fx_param *xp){
    const uint8_t *b = &xp->lut[0][0]; uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 1024u; i++) h = (h ^ b[i]) * 16777619u;
    if (GC.fits + GC.misfits && h == GC.hash) return GC.fit_ok;
    GC.hash = h; GC.fit_ok = 1;
    for (unsigned ch = 0; ch < 3u && GC.fit_ok; ch++) {
        unsigned same = ch;
        for (unsigned e = 0; e < ch && same == ch; e++) { unsigned i = 0; while (i < 256u && xp->lut[i][e] == xp->lut[i][ch]) i++; if (i == 256u) same = e; }   /* vrw229 */
        if (same != ch) { GC.s[ch] = GC.s[same]; GC.o[ch] = GC.o[same]; continue; }
        GC.fit_ok = gc_fit_channel(xp->lut, ch, &GC.s[ch], &GC.o[ch]);
    }
    for (unsigned i = 1; i < 256u && GC.fit_ok; i++) if (xp->lut[i][3] != xp->lut[0][3]) GC.fit_ok = 0;
    GC.s[3] = 0.0f; GC.o[3] = (float)xp->lut[0][3] + 0.5f;
    if (GC.fit_ok) GC.fits++; else GC.misfits++;
    return GC.fit_ok;
}
static SceGxmFragmentProgram *gc_prog(const vrw_cmd *c){
    const unsigned src = norm_factor(c->src), dst = norm_factor(c->dst), eq = norm_eq(c->eq), mask = c->colour_mask & VRW_MASK_ALL;
    const uint32_t key = (c->blend_on ? 1u : 0u) | src << 1 | dst << 5 | eq << 9 | mask << 12;
    for (unsigned k = 0; k < GC.nprog; k++) if (GC.prog[k].key == key && GC.prog[k].ms == ms_cur) return GC.prog[k].fp;
    if (GC.nprog >= 8u) return NULL;
    SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
    bi.colorMask = gxm_mask(mask);
    if (c->blend_on) { bi.colorFunc = bi.alphaFunc = gxm_eq(eq); bi.colorSrc = bi.alphaSrc = gxm_factor(src); bi.colorDst = bi.alphaDst = gxm_factor(dst); }
    else { bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_NONE; bi.colorSrc = bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.colorDst = bi.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO; }
    SceGxmFragmentProgram *fp = NULL;
    if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), GC.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                 ms_cur == 2u ? SCE_GXM_MULTISAMPLE_4X : ms_cur == 1u ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE, &bi, G.v2, &fp) < 0 || !fp) return NULL;
    GC.prog[GC.nprog].key = key; GC.prog[GC.nprog].ms = ms_cur; GC.prog[GC.nprog].fp = fp; GC.nprog++;
    return fp;
}
/* in replay: draw c computed; 1 = drawn */
static int gc_draw(SceGxmContext *ctx, const vrw_job *job, const vrw_cmd *c, float hw, float hh){
    if (c->is3d || c->fx != VRW_FX_LUT_CHANNEL || !c->textured || c->tsrc != VRW_SRC_TEXTURE || !job->fx || !job->vtx || !job->idx || c->lines) return 0;
    const vrw_fx_param *xp = &job->fx[c->fx_slot];
    unsigned one = 0, hot = 0;
    for (unsigned j = 0; j < 3u; j++) { if (xp->sel[j] == 1.0f) { one++; hot = j; } else if (xp->sel[j] != 0.0f) one = 9u; }
    (void)hot;
    if (one != 1u) { GC.why[0]++; return 0; }
    if (c->at_on && !c->at_redundant) { GC.why[1]++; return 0; }
    if (!gc_fit(xp)) { GC.why[2]++; return 0; }
    const SceGxmTexture *t = vrw_gxm_ctex(&c->tex);
    SceGxmFragmentProgram *fp = gc_prog(c);
    if (!t || !fp) { GC.why[3]++; return 0; }
    sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, fp);
    sceGxmSetViewport(ctx, VOX + hw, hw, VOY + hh, -hh, 0, 1);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetFrontDepthFunc(ctx, c->ztest == 2u ? SCE_GXM_DEPTH_FUNC_GREATER : c->ztest ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, c->zwrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, gxm_cmp(c->st_func), gxm_stencil_op(c->st_fail), gxm_stencil_op(c->st_zfail), gxm_stencil_op(c->st_pass), c->st_mask, c->st_wmask);
    sceGxmSetFrontStencilRef(ctx, c->st_ref);
    sceGxmSetFragmentTexture(ctx, 0, t);
    void *fu = NULL;
    if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fu) < 0 || !fu) { no_uniform++; GC.why[3]++; return 0; }
    sceGxmSetUniformDataF(fu, GC.uk, 0, 4, xp->k); sceGxmSetUniformDataF(fu, GC.usel, 0, 4, xp->sel);
    sceGxmSetUniformDataF(fu, GC.us, 0, 4, GC.s); sceGxmSetUniformDataF(fu, GC.uo, 0, 4, GC.o);
    sceGxmSetVertexStream(ctx, 0, job->vtx + c->first_vtx);
    sceGxmDraw(ctx, gxm_prim(c->prim), SCE_GXM_INDEX_FORMAT_U16, job->idx + c->first_idx, c->nidx);
    GC.drawn++;
    return 1;
}
/* once a frame, before its scenes */
static void gc_frame(SceGxmContext *ctx, const vrw_job *job){
    if (GC.on < 0) gc_init();
    gc_now = 0;
    if (!GC.on || !GC.ok) return;
    GC.frames++;
    if (GC.frames % 600u == 0u) {
        fprintf(stderr, "VRW GRAIN frames=600 drawn=%llu table_fits=%llu misfits=%llu why sel/alpha_test/fit/program=%llu/%llu/%llu/%llu s=%.6f,%.6f,%.6f o=%.4f,%.4f,%.4f a=%.1f\n",
                (unsigned long long)GC.drawn, (unsigned long long)GC.fits, (unsigned long long)GC.misfits, (unsigned long long)GC.why[0], (unsigned long long)GC.why[1],
                (unsigned long long)GC.why[2], (unsigned long long)GC.why[3], GC.s[0], GC.s[1], GC.s[2], GC.o[0], GC.o[1], GC.o[2], GC.o[3]);
        GC.drawn = GC.fits = GC.misfits = 0; memset(GC.why, 0, sizeof GC.why);
    }
    if (GC.ab) {
        const unsigned ph = (unsigned)(scene_time_frames / 600u & 1u);
        if (ph != GC.phase || GC.frames == 1u) { GC.phase = ph; fprintf(stderr, "VRW GRAIN phase=%u computed=%u frame=%u\n", ph, ph, (unsigned)scene_time_frames); }
        if (!ph) return;
    }
    if (GC.ab && GC.check_ok && scene_time_frames % 600u == 300u && job->fx) {   /* the frame's table draws alone, both ways, compared */
        static vrw_cmd tmp[8]; uint32_t n = 0;
        for (uint32_t k = 0; k < job->ncmds && n < 8u; k++) {
            const vrw_cmd *c = &job->cmds[k];
            if (c->is3d || c->clear || c->fx != VRW_FX_LUT_CHANNEL || !c->textured) continue;
            tmp[n] = *c; tmp[n].ztest = 0; tmp[n].zwrite = 0; tmp[n].st_func = VRW_CMP_ALWAYS; tmp[n].st_fail = tmp[n].st_zfail = tmp[n].st_pass = VRW_STENCIL_KEEP; n++;
        }
        if (n) {
            vrw_job tj = *job; tj.cmds = tmp; tj.ncmds = n;
            const unsigned keep_rc = RCLIP_ON, keep_ms = ms_cur; RCLIP_ON = 0; ms_cur = 0;
            for (unsigned w = 0; w < 2u; w++) { gc_now = (int)w; (void)pass_draw(ctx, &tj, &GC.cs[w], G.rt, NULL, 0, n, SCENE_W, SCENE_H, 0, 0, 1, NULL, NULL); }
            RCLIP_ON = keep_rc; ms_cur = keep_ms;
            sceGxmFinish(ctx);
            const uint32_t *p = (const uint32_t *)(const void *)GC.cm[0].base, *q = (const uint32_t *)(const void *)GC.cm[1].base;
            uint64_t diff = 0, lit = 0; unsigned worst = 0;
            for (uint32_t i = 0; i < SCENE_W * SCENE_H; i++) {
                if ((p[i] & 0xFFFFFFu) != 0u) lit++;
                if (p[i] == q[i]) continue;
                diff++;
                for (unsigned c = 0; c < 4u; c++) { const int d = (int)(p[i] >> 8 * c & 0xFFu) - (int)(q[i] >> 8 * c & 0xFFu); const unsigned ad = (unsigned)(d < 0 ? -d : d); if (ad > worst) worst = ad; }
            }
            fprintf(stderr, "VRW GRAIN CHECK frame=%u draws=%u lit_pixels=%llu differ=%llu worst=%u\n", (unsigned)scene_time_frames, n, (unsigned long long)lit, (unsigned long long)diff, worst);
        }
    }
    gc_now = 1;
}
static double fb_area2d(const vrw_job *job, const vrw_cmd *c){
    if (c->is3d || c->lines || c->prim == VRW_PRIM_LINES || !job->vtx || !job->idx || c->nidx < 3u) return 0.0;
    const vrw_vtx *v = job->vtx + c->first_vtx; const uint16_t *ix = job->idx + c->first_idx;
    const uint32_t nt = c->prim == VRW_PRIM_TRIANGLES ? c->nidx / 3u : c->nidx - 2u;
    double a = 0.0;
    for (uint32_t t = 0; t < nt && t < 4096u; t++) {
        const uint32_t i0 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t : c->prim == VRW_PRIM_TRIANGLE_FAN ? 0u : t;
        const uint32_t i1 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 1u : t + 1u, i2 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 2u : t + 2u;
        float x[3], y[3]; const uint32_t id[3] = { ix[i0], ix[i1], ix[i2] };
        for (unsigned k = 0; k < 3u; k++) {
            const float px = v[id[k]].x, py = v[id[k]].y;
            x[k] = px < -1.0f ? -1.0f : px > 1.0f ? 1.0f : px; y[k] = py < -1.0f ? -1.0f : py > 1.0f ? 1.0f : py;
        }
        const double d = ((double)x[1] - x[0]) * ((double)y[2] - y[0]) - ((double)x[2] - x[0]) * ((double)y[1] - y[0]);
        a += d < 0.0 ? -0.5 * d : 0.5 * d;
    }
    return a / 4.0;   /* clip space is 2 x 2 */
}
/* vrw227: the 2D table draws' tables (LUT_CHANNEL): frames seen, frames whose table differs from the frame before */
static struct { uint32_t last; uint64_t frames, changed, none; } LW;
static void lut_watch(const vrw_job *job){
    if (!job->fx) return;
    for (uint32_t k = 0; k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (c->is3d || c->clear || c->fx != VRW_FX_LUT_CHANNEL) continue;
        const uint8_t *b = &job->fx[c->fx_slot].lut[0][0]; uint32_t h = 2166136261u;
        for (unsigned i = 0; i < 1024u; i++) h = (h ^ b[i]) * 16777619u;
        if (LW.frames && h != LW.last) LW.changed++;
        LW.last = h; LW.frames++;
        return;
    }
    LW.none++;
}
static void fb_segment(const vrw_job *job, unsigned o, unsigned kind, unsigned target, unsigned w, unsigned h, unsigned rw, unsigned rh, uint32_t first, uint32_t end){
    unsigned d3 = 0, d2 = 0, dfx = 0; double a2 = 0.0;
    unsigned n_lo = 0, n_cast = 0, n_spot = 0, n_skin = 0, n_blend = 0, n_um = 0; double a3 = 0.0;   /* vrw226 */
    struct { uint32_t key; unsigned n; double a; } gr[8]; unsigned ng = 0;
    for (uint32_t k = first; k < end && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (c->clear) continue;
        if (c->is3d) {
            d3++; n_lo += c->spot && c->spot_lo; n_cast += c->caster != 0; n_spot += c->spot != 0; n_skin += c->skin != 0; n_blend += c->blend_on != 0;
            const double a = fd_area(job, c, 0.5f * (float)(rw ? rw : w), 0.5f * (float)(rh ? rh : h)); if (a < 0.0) n_um++; else a3 += a;
            if (c->spot && c->spot_lo && n_lo <= 80u) {   /* vrw227: VRW LMAP */
                const float *sp = job->spot ? job->spot + VRW_SPOT_FLOATS * (c->spot - 1u) : NULL;
                fprintf(stderr, "VRW LMAP seg=%u cmd=%u nidx=%u prim=%u skin=%u lit=%u at=%u/%u textured=%u tsrc=%u shadowed=%.0f patterned=%.0f cull=%u z=%u/%u blend=%u wslots=%u area=%.4f\n",
                        o, (unsigned)k, (unsigned)c->nidx, c->prim, c->skin != 0, c->lit != 0, c->at_on, c->at_redundant, c->textured, c->tsrc, sp ? sp[7] : -1.0f, sp ? sp[11] : -1.0f,
                        c->cull, c->ztest, c->zwrite, c->blend_on, c->wslots, a);
            }
            continue;
        }
        d2++;
        const double a = fb_area2d(job, c); a2 += a;
        if (c->fx) dfx++;
        const uint32_t key = (uint32_t)c->fx << 24 | (uint32_t)c->tsrc << 16 | (uint32_t)(c->blend_on ? 1u : 0u) << 12 | (uint32_t)c->src << 8 | (uint32_t)c->dst << 4 | c->eq;
        unsigned g = 0; while (g < ng && gr[g].key != key) g++;
        if (g == ng) { if (ng == 8u) continue; gr[g].key = key; gr[g].n = 0; gr[g].a = 0.0; ng++; }
        gr[g].n++; gr[g].a += a;
    }
    char gs[400]; size_t gl = 0; gs[0] = 0;
    for (unsigned g = 0; g < ng; g++)
        gl += (size_t)snprintf(gs + gl, sizeof gs - gl, " [fx=%u src=%u blend=%u:%u/%u/%u n=%u area=%.2f]", gr[g].key >> 24, gr[g].key >> 16 & 0xFFu,
                               gr[g].key >> 12 & 1u, gr[g].key >> 8 & 15u, gr[g].key >> 4 & 15u, gr[g].key & 15u, gr[g].n, gr[g].a);
    for (uint32_t k = first; k < end && k < job->ncmds; k++) {   /* vrw223: VRW FX2DD */
        const vrw_cmd *c = &job->cmds[k];
        if (c->clear || c->is3d || !(kind == SEG_SCREEN || c->fx == VRW_FX_FOG_SLICE)) continue;
        uint32_t tw = 0, th = 0, tf = 0, tt = 0;
        const SceGxmTexture *t = !c->textured ? NULL : c->tsrc != VRW_SRC_TEXTURE ? target_texture(c->tsrc) : vrw_gxm_ctex(&c->tex);
        if (t) { tw = sceGxmTextureGetWidth(t); th = sceGxmTextureGetHeight(t); tf = (uint32_t)sceGxmTextureGetFormat(t); tt = (uint32_t)sceGxmTextureGetType(t); }
        const vrw_fx_param *xp = job->fx && (c->fx || c->tsrc) ? &job->fx[c->fx_slot] : NULL;
        fprintf(stderr, "VRW FX2DD seg=%u cmd=%u fx=%u tsrc=%u textured=%u tex=%ux%u fmt=%08X type=%08X blend=%u:%u/%u/%u mask=%X z=%u/%u st=%u at=%u/%u prim=%u nidx=%u wrap=%u",
                o, (unsigned)k, c->fx, c->tsrc, c->textured, (unsigned)tw, (unsigned)th, (unsigned)tf, (unsigned)tt, c->blend_on, c->src, c->dst, c->eq, c->colour_mask,
                c->ztest, c->zwrite, c->st_func, c->at_on, (unsigned)c->at_ref, c->prim, (unsigned)c->nidx, c->wrap);
        if (xp) fprintf(stderr, " k=%.4f,%.4f,%.4f,%.4f sel=%.4f,%.4f,%.4f,%.4f filter=%u addr=%u/%u pad=%u", xp->k[0], xp->k[1], xp->k[2], xp->k[3],
                        xp->sel[0], xp->sel[1], xp->sel[2], xp->sel[3], xp->filter, xp->addr_u, xp->addr_v, xp->pad);
        if (xp && (c->fx == VRW_FX_LUT_RGB || c->fx == VRW_FX_LUT_CHANNEL)) {   /* vrw226: the table */
            fprintf(stderr, " ramp=%d", a1_is_ramp(xp));
            static const unsigned at[7] = { 0u, 32u, 64u, 128u, 192u, 224u, 255u };
            for (unsigned i = 0; i < 7u; i++) fprintf(stderr, " lut%u=%02X%02X%02X%02X", at[i], xp->lut[at[i]][0], xp->lut[at[i]][1], xp->lut[at[i]][2], xp->lut[at[i]][3]);
            static char all[256u * 8u + 1u]; size_t al = 0;   /* vrw227: the whole table, RGBA a texel */
            for (unsigned i = 0; i < 256u; i++) al += (size_t)snprintf(all + al, sizeof all - al, "%02X%02X%02X%02X", xp->lut[i][0], xp->lut[i][1], xp->lut[i][2], xp->lut[i][3]);
            fprintf(stderr, " lut_changed_frames=%llu/%llu lutall=%s", (unsigned long long)LW.changed, (unsigned long long)LW.frames, all);
        }
        if (job->vtx && job->idx) for (uint32_t i = 0; i < c->nidx && i < 6u; i++) {
            const vrw_vtx *v = &job->vtx[c->first_vtx + job->idx[c->first_idx + i]];
            fprintf(stderr, " v%u=%.4f,%.4f,%.4f|%.5f,%.5f|%02X%02X%02X%02X", (unsigned)job->idx[c->first_idx + i], v->x, v->y, v->z, v->u, v->v, v->rgba[0], v->rgba[1], v->rgba[2], v->rgba[3]);
        }
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "VRW FX2D seg=%u kind=%s target=%u %ux%u region=%ux%u draws3d=%u (light_map=%u casters=%u spot=%u skinned=%u blended=%u area3d=%.2f unmeasured=%u) draws2d=%u fx2d=%u area2d=%.2f%s\n", o,
            kind == SEG_PICTURE ? "picture" : kind == SEG_SCREEN ? "screen" : "target", target, w, h, rw, rh, d3, n_lo, n_cast, n_spot, n_skin, n_blend, a3, n_um, d2, dfx, a2, gs);
}
/* vrw259 (DIAGNOSTIC: in a real build): why one silhouette pass (VRW GPUT target:128x128) and the fog
 * mask (target:128x80) cost ~1 ms of GPU each while the 64x40 depth map is cheap. VRW FXPASS every 600 frames for each
 * such scene: its 3D draws, indices, skinned / casters / blended / alpha-tested / textured draws, the depth test and
 * write in force, the measured 3D area (screens), its 2D draws and their area, and its five largest 3D draws by indices.
 * Read only. */
static void fxpass_segment(const vrw_job *job, unsigned o, unsigned w, unsigned h, unsigned rw, unsigned rh, uint32_t first, uint32_t end){
    unsigned d3 = 0, d2 = 0, sk = 0, cast = 0, bl = 0, at = 0, tx = 0, zt = 0, zw = 0, um = 0; uint64_t idx = 0; double a3 = 0.0, a2 = 0.0;
    uint32_t top[5] = { 0 }, topk[5] = { 0 };
    for (uint32_t k = first; k < end && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (c->clear) continue;
        if (!c->is3d) { d2++; a2 += fb_area2d(job, c); continue; }
        d3++; idx += c->nidx; sk += c->skin != 0; cast += c->caster != 0; bl += c->blend_on != 0; at += c->at_on != 0; tx += c->textured != 0; zt += c->ztest != 0; zw += c->zwrite != 0;
        const double a = fd_area(job, c, 0.5f * (float)(rw ? rw : w), 0.5f * (float)(rh ? rh : h)); if (a < 0.0) um++; else a3 += a;
        for (unsigned t = 0; t < 5u; t++) if (c->nidx > top[t]) { for (unsigned u = 4u; u > t; u--) { top[u] = top[u - 1u]; topk[u] = topk[u - 1u]; } top[t] = c->nidx; topk[t] = k; break; }
    }
    fprintf(stderr, "VRW FXPASS seg=%u %ux%u region=%ux%u draws3d=%u indices=%llu skinned=%u casters=%u blended=%u alphatest=%u textured=%u ztest=%u zwrite=%u area3d=%.2f unmeasured=%u draws2d=%u area2d=%.2f top:",
            o, w, h, rw, rh, d3, (unsigned long long)idx, sk, cast, bl, at, tx, zt, zw, a3, um, d2, a2);
    for (unsigned t = 0; t < 5u && top[t]; t++) { const vrw_cmd *c = &job->cmds[topk[t]]; fprintf(stderr, " %u(prim=%u skin=%u wslots=%u)", top[t], c->prim, c->skin != 0, c->wslots); }
    fprintf(stderr, "\n");
}
static vrwb_point PW; static int pw_timed; static uint64_t pw_r0;   /* vrw134 (vrw_backend.h vrwb_point) */
/* vrw230: the point's CPU numbers (vrw_frame.c vrw_point_end, game thread) and the render-side events, written by the render
 * thread at the point's end: run/points-cpu.csv, run/points-render.csv */
void vrwb_mem_counts(uint32_t *fails, uint32_t *cdram_bytes);
static struct { volatile unsigned zone; char label[48]; float v[15]; volatile int ready; } PCPU;
static void vrwb_point_cpu(unsigned zone, const char *label, const float *v, unsigned n){   /* vrw230: from the job (vrw_job.h point_cpu) */
    PCPU.zone = zone; snprintf(PCPU.label, sizeof PCPU.label, "%s", label ? label : "?");
    for (unsigned i = 0; i < 15u; i++) PCPU.v[i] = i < n ? v[i] : 0.0f;
    __atomic_store_n(&PCPU.ready, 1, __ATOMIC_RELEASE);
}
static struct { uint64_t smk_frames, smk_seen, prog_fail, no_uni, fx_nt, no_tgt, sa_new; uint32_t mem_fail; } PEV;
static void pev_snap(void){ PEV.smk_frames = SMK.frames; PEV.smk_seen = SMK.seen; PEV.prog_fail = program_fail; PEV.no_uni = no_uniform; PEV.fx_nt = fx_no_target; PEV.no_tgt = no_target; vrwb_mem_counts(&PEV.mem_fail, NULL); }
static void pev_write(unsigned zone, double task){
    if (__atomic_load_n(&PCPU.ready, __ATOMIC_ACQUIRE)) {
        FILE *f = pt_open("points-cpu.csv", "row,zone,label,frames,frame_ms,fps,game_code_ms,driver_ms,show_ms,mesh_ms,im3d_ms,im2d_ms,state_ms,lights_ms,spot_ms,fx_ms,texture_ms,fog_ms,render_thread_ms\n");
        if (f) {
            fprintf(f, "%u,%u,%s,%.0f,%.3f,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", gpt_rows, PCPU.zone, PCPU.label, PCPU.v[0], PCPU.v[1], PCPU.v[2], PCPU.v[3],
                    PCPU.v[4], PCPU.v[5], PCPU.v[6], PCPU.v[7], PCPU.v[8], PCPU.v[9], PCPU.v[10], PCPU.v[11], PCPU.v[12], PCPU.v[13], PCPU.v[14], task);
            fclose(f);
        }
        PCPU.ready = 0;
    }
    uint32_t mf = 0, cd = 0; vrwb_mem_counts(&mf, &cd);
    FILE *f = pt_open("points-render.csv", "row,zone,picture_split_frames,darkening_frames,program_fail,no_uniform,fx_no_target,no_target,mem_refused,cdram_given_mb\n");
    if (f) {
        fprintf(f, "%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%u,%.1f\n", gpt_rows, zone, (unsigned long long)(SMK.frames - PEV.smk_frames), (unsigned long long)(SMK.seen - PEV.smk_seen),
                (unsigned long long)(program_fail - PEV.prog_fail), (unsigned long long)(no_uniform - PEV.no_uni), (unsigned long long)(fx_no_target - PEV.fx_nt),
                (unsigned long long)(no_target - PEV.no_tgt), mf - PEV.mem_fail, (double)cd / 1048576.0);
        fclose(f);
    }
}
static void pw_answer(const vrw_job *job){   /* vrw134: the tour point's GPU part (vrw_job.h point_req) */
    const uint32_t req = job->point_req, zone = job->point_zone;
    if (!req) return;
    if (req == 2u) vrwb_point_cpu(zone, job->point_label, job->point_cpu, 15u);   /* vrw230 */
    if (req == 1u) { pev_snap(); gpt_cmd = 1; }   /* vrw230 */
    if (req == 2u) {
        const double tf = PW.tframes ? (double)PW.tframes : 1.0;
        const double task = PW.frames ? (double)PW.task_us / 1000.0 / (double)PW.frames : 0.0;
        const double ttask = PW.tframes ? (double)PW.ttask_us / 1000.0 / (double)PW.tframes : 0.0;
        const double extra = PW.tframes && PW.frames ? (ttask - task) * (double)PW.tframes / ((double)PW.frames + (double)PW.tframes) : 0.0;
        char tg[640]; size_t n = 0; tg[0] = 0;
        for (unsigned t = 0; t < VRWB_POINT_T && n < sizeof tg - 48u; t++)
            if (PW.tn[t]) n += (size_t)snprintf(tg + n, sizeof tg - n, " fx%u:%ux%u=%.2f/cpu%.2f", t, PW.tw[t], PW.th[t], (double)PW.tus[t] / 1000.0 / tf, (double)PW.tcpu[t] / 1000.0 / tf);
        const double gp = (double)PW.us[0] / 1000.0 / tf, gs = (double)PW.us[1] / 1000.0 / tf, gt = (double)PW.us[2] / 1000.0 / tf;
        fprintf(stderr, "VRW POINTGPU zone=%u render_thread_ms=%.2f frames=%llu | gpu timed=%llu: picture=%.2f/cpu%.2f targets=%.2f/cpu%.2f screen=%.2f/cpu%.2f all=%.2f | targets:%s | measuring: timed_extra_ms=%.2f\n",
                (unsigned)zone, task, (unsigned long long)PW.frames, (unsigned long long)PW.tframes, gp, (double)PW.cpu_us[0] / 1000.0 / tf,
                gt, (double)PW.cpu_us[2] / 1000.0 / tf, gs, (double)PW.cpu_us[1] / 1000.0 / tf, gp + gt + gs, tg, extra);
        pev_write((unsigned)zone, task); gpt_zone = (unsigned)zone; gpt_task_ms = (float)task; gpt_cmd = 2;   /* vrw230 */
    }
    memset(&PW, 0, sizeof PW);
}
static int seg_samples(const vrw_job *job, uint32_t first, uint32_t end, unsigned tsrc){
    for (uint32_t i = first; i < end && i < job->ncmds; i++) if (job->cmds[i].tsrc == tsrc) return 1;
    return 0;
}
/* vrw79: the same, not counting a spot light's draws: they read its shadow map and light map of this
 * frame, so the passes that make them may (and must) go before the picture (vrw78 read last frame's
 * shadow and cut the picture in two) */
static int seg_samples_ns(const vrw_job *job, uint32_t first, uint32_t end, unsigned tsrc){
    for (uint32_t i = first; i < end && i < job->ncmds; i++) if (job->cmds[i].tsrc == tsrc && !job->cmds[i].spot) return 1;
    return 0;
}
/* vrw55: the targets the commands sample: bit k effect target k, bit 31 anything else (the picture) */
static uint32_t seg_target_mask(const vrw_job *job, uint32_t first, uint32_t end){
    uint32_t m = 0;
    for (uint32_t i = first; i < end && i < job->ncmds; i++) {
        const unsigned s = job->cmds[i].tsrc;
        if (s == VRW_SRC_TEXTURE) continue;
        m |= s >= VRW_SRC_FX0 && s < VRW_SRC_FX0 + VRW_FX_TARGETS_MAX ? 1u << (s - VRW_SRC_FX0) : 0x80000000u;
    }
    return m;
}
/* vrw88: the foliage target, its depth and the picture's depth as a texture (made once) */
static int folh_ready(void){
    if (FH.ready) return 1;
    if (FH.failed || !depth_base) return 0;
    FH.failed = 1;   /* one try */
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = FOLH_W; rp.height = FOLH_H; rp.scenesPerFrame = 4; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    const unsigned dh = (FOLH_H + 31u) & ~31u;
    if (!vrwb_mem_alloc(&FH.mem, "vrw_folh", FOLH_W * FOLH_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
        || !vrwb_mem_alloc(&FH.dmem, "vrw_folh_depth", FOLH_W * dh * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
        || sceGxmColorSurfaceInit(&FH.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                  SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, FOLH_W, FOLH_H, FOLH_W, FH.mem.base) < 0
        || sceGxmTextureInitLinearStrided(&FH.tex, FH.mem.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, FOLH_W, FOLH_H, FOLH_W * 4u) < 0
        || sceGxmDepthStencilSurfaceInit(&FH.ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, FOLH_W, FH.dmem.base, NULL) < 0
        || sceGxmTextureInitTiled(&FH.dtex, depth_base, SCE_GXM_TEXTURE_FORMAT_U24X8_DS, SCENE_W, SCENE_H, 0) < 0
        || sceGxmCreateRenderTarget(&rp, &FH.rt) < 0) {
        fprintf(stderr, "VRW FOLH target refused\n");
        return 0;
    }
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&FH.ds, 1.0f); sceGxmDepthStencilSurfaceSetBackgroundStencil(&FH.ds, 0);
    sceGxmTextureSetMinFilter(&FH.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&FH.tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&FH.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&FH.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetMinFilter(&FH.dtex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&FH.dtex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&FH.dtex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&FH.dtex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    memset(&FH.xp, 0, sizeof FH.xp);
    for (unsigned i = 0; i < 4u; i++) FH.xp.k[i] = 1.0f;
    FH.xp.filter = VRW_FILTER_LINEAR; FH.xp.addr_u = FH.xp.addr_v = VRW_ADDR_CLAMP;
    FH.ready = 1; FH.failed = 0;
    fprintf(stderr, "VRW FOLH target %ux%u ready\n", FOLH_W, FOLH_H);
    return 1;
}
/* the last foliage draw of the picture's ranges (0: none) */
static int folh_last(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr, uint32_t *last){
    int found = 0;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++)
        if (fol_cand(&job->cmds[k])) { *last = k; found = 1; }
    return found;
}
/* the foliage target over the picture: premultiplied, ONE / ONE_MINUS_SRC_ALPHA, bilinear */
static void folh_composite(SceGxmContext *ctx){
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.prim = VRW_PRIM_TRIANGLES; c.nidx = 6; c.textured = 1; c.colour_mask = VRW_MASK_ALL;
    c.st_func = VRW_CMP_ALWAYS; c.st_fail = c.st_zfail = c.st_pass = VRW_STENCIL_KEEP; c.st_mask = c.st_wmask = 0xFF;
    c.tsrc = FOLH_SRC; c.fx = VRW_FX_CONST; c.fx_slot = 0;
    c.blend_on = 1; c.src = VRW_BLEND_ONE; c.dst = VRW_BLEND_ONE_MINUS_SRC_ALPHA; c.eq = VRW_EQ_ADD;
    vrw_job tj; memset(&tj, 0, sizeof tj);
    tj.cmds = &c; tj.ncmds = 1; tj.idx = G.index; tj.vtx = SC.quad; tj.fx = &FH.xp;
    replay(ctx, &tj, 0, 1, (float)SCENE_W * 0.5f, (float)SCENE_H * 0.5f);
}
/* vrw189: the smoke target, its depth and the 960x544 picture's depth as a texture (made once; refused: the smoke as before) */
static int smk_ready(void){
    if (SMK.ready) return 1;
    if (SMK.failed || !depth_base) return 0;
    SMK.failed = 1;   /* one try */
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = SMK_W; rp.height = SMK_H; rp.scenesPerFrame = 4; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    const unsigned dh = (SMK_H + 31u) & ~31u;
    if (!vrwb_mem_alloc(&SMK.mem, "vrw_smk", SMK_STRIDE * SMK_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
        || !vrwb_mem_alloc(&SMK.dmem, "vrw_smk_depth", SMK_STRIDE * dh * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_FAST)
        || sceGxmColorSurfaceInit(&SMK.cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                  SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SMK_W, SMK_H, SMK_STRIDE, SMK.mem.base) < 0
        || sceGxmTextureInitLinearStrided(&SMK.tex, SMK.mem.base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SMK_W, SMK_H, SMK_STRIDE * 4u) < 0
        || sceGxmDepthStencilSurfaceInit(&SMK.ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, SMK_STRIDE, SMK.dmem.base, NULL) < 0
        || sceGxmTextureInitTiled(&SMK.dtex, depth_base, SCE_GXM_TEXTURE_FORMAT_X8U24_SD, SCENE_W, SCENE_H, 0) < 0
        || sceGxmCreateRenderTarget(&rp, &SMK.rt) < 0) {
        fprintf(stderr, "VRW SMK target refused\n");
        return 0;
    }
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&SMK.ds, 1.0f); sceGxmDepthStencilSurfaceSetBackgroundStencil(&SMK.ds, 0);
    sceGxmTextureSetMinFilter(&SMK.tex, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&SMK.tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&SMK.tex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&SMK.tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetMinFilter(&SMK.dtex, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&SMK.dtex, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&SMK.dtex, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&SMK.dtex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    memset(&SMK.xp, 0, sizeof SMK.xp);
    for (unsigned i = 0; i < 4u; i++) SMK.xp.k[i] = 1.0f;
    SMK.xp.filter = VRW_FILTER_LINEAR; SMK.xp.addr_u = SMK.xp.addr_v = VRW_ADDR_CLAMP;
    SMK.ready = 1; SMK.failed = 0;
    fprintf(stderr, "VRW SMK target %ux%u ready\n", SMK_W, SMK_H);
    return 1;
}
/* the last smoke draw of the picture's ranges (0: none) */
static int smk_last(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr, uint32_t *last){
    int found = 0;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++)
        if (smk_cand(&job->cmds[k])) { *last = k; found = 1; }
    return found;
}
/* vrw189b: the picture's smoke area in whole 960x544 screens (each triangle's on-screen area, overlaps counted: the
 * pixels blended). vrw189: one small set is in nearly every frame (~0.05 screens), and the three scenes (the 4X depth
 * and colour stored and loaded once more) cost the picture 2-3 ms of GPU every frame; the split pays only for a big
 * cloud (vrw188o: up to 40 screens). A triangle through the camera plane, or a draw this can't read: the whole limit. */
#define SMK_MIN_SCREENS 1.0f
static float smk_area(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr){
    float sum = 0.0f;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (!smk_cand(c)) continue;
        if (c->lit || c->skin || c->prim != VRW_PRIM_TRIANGLES || !c->vbuf || !c->ibuf || !job->u3d) return SMK_MIN_SCREENS;
        const float *m = job->u3d + VRW_U3D * c->u3d;
        const vrw_mvtx *v = (const vrw_mvtx *)c->vbuf;
        for (uint32_t t = 0; t + 3u <= c->nidx; t += 3u) {
            float sx[3], sy[3];
            for (unsigned j = 0; j < 3u; j++) {
                const vrw_mvtx *p = &v[c->ibuf[t + j]];
                const float w = m[12] * p->x + m[13] * p->y + m[14] * p->z + m[15];
                if (!(w > 0.0001f)) return SMK_MIN_SCREENS;
                const float x = (m[0] * p->x + m[1] * p->y + m[2] * p->z + m[3]) / w, y = (m[4] * p->x + m[5] * p->y + m[6] * p->z + m[7]) / w;
                sx[j] = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x; sy[j] = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
            }
            const float a = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
            sum += (a < 0.0f ? -a : a) * 0.125f;   /* half the cross product over the 2 x 2 clip square */
            if (sum >= SMK_MIN_SCREENS) return sum;
        }
    }
    return sum;
}
/* vrw228 (VRW SMKAREA): the darkening draws' area measured, not guessed. smk_area above returns the whole limit for any
 * strip or fan, and for a triangle through the camera plane; at the last boss (vrw227) a few small subtracting quads
 * (a 32 x 32 texture, 4 indices) cut the picture in three scenes every frame (~1.9 ms). Here strips and fans are walked
 * as triangles, and each triangle is clipped at w = 0.0001 before it is projected (its corners then clamped to the
 * screen as before). Lit, skinned or unreadable draws still count as the whole limit.
 * ux0:data/sho_native/vrw_smkarea.txt: "1" 600 frames the old measure / 600 the new (VRW SMKAREA phase lines), "2" the new;
 * else the old. Every 600 frames: frames with darkening draws, split by the old / the new measure, the new's largest. */
static struct { int on, ab; unsigned phase; uint64_t frames, seen, old_split, new_split; float new_max; } SA = { .on = -1 };
static float sa_tri(const float (*q)[3]){   /* q: 3 corners (clip x, y, w): the clipped, projected, clamped area in screens */
    float in[3][3], poly[4][3]; unsigned n = 0;
    memcpy(in, q, sizeof in);
    for (unsigned i = 0; i < 3u; i++) {
        const float *a = in[i], *b = in[(i + 1u) % 3u];
        const int ia = a[2] > 0.0001f, ib = b[2] > 0.0001f;
        if (ia) { memcpy(poly[n], a, sizeof poly[n]); n++; }
        if (ia != ib) {
            const float t = (0.0001f - a[2]) / (b[2] - a[2]);
            for (unsigned j = 0; j < 3u; j++) poly[n][j] = a[j] + t * (b[j] - a[j]);
            n++;
        }
    }
    if (n < 3u) return 0.0f;
    float sx[4], sy[4];
    for (unsigned i = 0; i < n; i++) {
        const float x = poly[i][0] / poly[i][2], y = poly[i][1] / poly[i][2];
        sx[i] = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x; sy[i] = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
    }
    float a2 = 0.0f;
    for (unsigned i = 0; i < n; i++) { const unsigned j = (i + 1u) % n; a2 += sx[i] * sy[j] - sx[j] * sy[i]; }
    return (a2 < 0.0f ? -a2 : a2) * 0.125f;   /* half the cross product sum over the 2 x 2 clip square */
}
static float smk_area_new(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr){
    float sum = 0.0f;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        if (!smk_cand(c)) continue;
        if (c->lit || c->skin || c->prim == VRW_PRIM_LINES || !c->vbuf || !c->ibuf || !job->u3d || c->nidx < 3u) return SMK_MIN_SCREENS;
        const float *m = job->u3d + VRW_U3D * c->u3d;
        const vrw_mvtx *v = (const vrw_mvtx *)c->vbuf;
        const uint32_t nt = c->prim == VRW_PRIM_TRIANGLES ? c->nidx / 3u : c->nidx - 2u;
        for (uint32_t t = 0; t < nt; t++) {
            const uint32_t i0 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t : c->prim == VRW_PRIM_TRIANGLE_FAN ? 0u : t;
            const uint32_t i1 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 1u : t + 1u, i2 = c->prim == VRW_PRIM_TRIANGLES ? 3u * t + 2u : t + 2u;
            const uint32_t id[3] = { c->ibuf[i0], c->ibuf[i1], c->ibuf[i2] };
            float q[3][3];
            for (unsigned j = 0; j < 3u; j++) {
                const vrw_mvtx *p = &v[id[j]];
                q[j][0] = m[0] * p->x + m[1] * p->y + m[2] * p->z + m[3];
                q[j][1] = m[4] * p->x + m[5] * p->y + m[6] * p->z + m[7];
                q[j][2] = m[12] * p->x + m[13] * p->y + m[14] * p->z + m[15];
            }
            sum += sa_tri((const float (*)[3])q);
            if (sum >= SMK_MIN_SCREENS) return sum;
        }
    }
    return sum;
}
static int smk_big(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr){
    if (SA.on < 0) {
        FILE *fp = fopen("ux0:data/sho_native/vrw_smkarea.txt", "rb"); int ch = 0;
        if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
        SA.on = ch != '0'; SA.ab = ch == '1';   /* vrw230: the new measure by default (vrw229: ~-2 ms at the last boss) */
        fprintf(stderr, "VRW SMKAREA on=%d ab=%d (ux0:data/sho_native/vrw_smkarea.txt 0 = the old measure, 1 = 1200 frames old / new; else the new)\n", SA.on, SA.ab);
    }
    const float ao = smk_area(job, rg, nr), an = smk_area_new(job, rg, nr);
    SA.seen++; SA.old_split += ao >= SMK_MIN_SCREENS; SA.new_split += an >= SMK_MIN_SCREENS; if (an > SA.new_max) SA.new_max = an;
    int use_new = SA.on;
    if (SA.ab) {
        const unsigned ph = (unsigned)(scene_time_frames / 1200u & 1u);   /* vrw229: 1200 (the grain's A/B goes by 600) */
        if (ph != SA.phase || SA.frames == 0u) { SA.phase = ph; fprintf(stderr, "VRW SMKAREA phase=%u new=%u frame=%u\n", ph, ph, (unsigned)scene_time_frames); }
        use_new = (int)ph;
    }
    if (++SA.frames % 600u == 0u) {
        fprintf(stderr, "VRW SMKAREA frames=600 with_darkening=%llu split_old=%llu split_new=%llu new_max_screens=%.3f\n", (unsigned long long)SA.seen,
                (unsigned long long)SA.old_split, (unsigned long long)SA.new_split, SA.new_max);
        SA.seen = SA.old_split = SA.new_split = 0; SA.new_max = 0.0f;
    }
    return (use_new ? an : ao) >= SMK_MIN_SCREENS;
}
/* the smoke target taken off the picture: one / one, reverse subtract, bilinear */
static void smk_composite(SceGxmContext *ctx){
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.prim = VRW_PRIM_TRIANGLES; c.nidx = 6; c.textured = 1; c.colour_mask = VRW_MASK_ALL;
    c.st_func = VRW_CMP_ALWAYS; c.st_fail = c.st_zfail = c.st_pass = VRW_STENCIL_KEEP; c.st_mask = c.st_wmask = 0xFF;
    c.tsrc = SMK_SRC; c.fx = VRW_FX_CONST; c.fx_slot = 0;
    c.blend_on = 1; c.src = VRW_BLEND_ONE; c.dst = VRW_BLEND_ONE; c.eq = VRW_EQ_REVERSE_SUBTRACT;
    vrw_job tj; memset(&tj, 0, sizeof tj);
    tj.cmds = &c; tj.ncmds = 1; tj.idx = G.index; tj.vtx = SC.quad; tj.fx = &SMK.xp;
    replay(ctx, &tj, 0, 1, (float)SCENE_W * 0.5f, (float)SCENE_H * 0.5f);
}
static int scene_ranges(SceGxmContext *ctx, const vrw_job *job, const SceGxmColorSurface *cs, SceGxmRenderTarget *rt, SceGxmDepthStencilSurface *ds,
                        const uint32_t (*rg)[2], unsigned nr, unsigned w, unsigned h, int clear, uint32_t clear_rgba, int black,
                        SceGxmNotification *done, uint64_t *replay_us){
    const SceGxmValidRegion *vr = VREG_ON ? &VREG : NULL;
    if (sceGxmBeginScene(ctx, 0, rt, vr, NULL, NULL, cs, ds) < 0) {
        if (!vr) return 0;
        vreg_fail++; VREG_T = -1;   /* refused: the whole target, as before */
        if (sceGxmBeginScene(ctx, 0, rt, NULL, NULL, NULL, cs, ds) < 0) return 0;
    }
    scene_state(ctx, (float)w * 0.5f, (float)h * 0.5f);
    if (clear) {
        const float c[4] = { (float)(clear_rgba & 0xFFu) / 255.0f, (float)(clear_rgba >> 8 & 0xFFu) / 255.0f,
                             (float)(clear_rgba >> 16 & 0xFFu) / 255.0f, (float)(clear_rgba >> 24) / 255.0f };
        fill(ctx, c);
    } else if (black) {
        no_clear++;
        static const float k[4] = { 0, 0, 0, 1 };
        fill(ctx, k);
    }
    if (FH.only) sceGxmSetFragmentTexture(ctx, 1, &FH.dtex);   /* vrw88: the picture's depth for the foliage pass */
    if (FH.comp) { FH.comp = 0; folh_composite(ctx); }        /* vrw88: the foliage first in the picture's second scene */
    if (SMK.only && SMK.dcur) sceGxmSetFragmentTexture(ctx, 1, SMK.dcur);   /* vrw189: the picture's depth for the smoke pass */
    if (SMK.comp) { SMK.comp = 0; smk_composite(ctx); }        /* vrw189: the smoke first in the picture's second scene */
    const uint64_t at = sceKernelGetProcessTimeWide();
    for (unsigned r = 0; r < nr; r++) if (rg[r][1] > rg[r][0]) replay(ctx, job, rg[r][0], rg[r][1], (float)w * 0.5f, (float)h * 0.5f);
    if (replay_us) *replay_us += sceKernelGetProcessTimeWide() - at;
    for (unsigned q = 0; q < ms_mark; q++) {   /* vrw123d: the MSAA phase's squares, bottom left (8 x 8 px, 6 px apart) */
        static const float wh[4] = { 1, 1, 1, 1 };
        scene_state(ctx, (float)w * 0.5f, (float)h * 0.5f);
        sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 6u + 14u * q, h - 14u, 13u + 14u * q, h - 7u);
        fill(ctx, wh);
    }
    if (gt_end_scene(ctx, done, w, h) < 0) { sceGxmFinish(ctx); if (done) *done->address = done->value; }
    return 1;
}
static void ta_dump(unsigned i){
    TA[i].dumped = 1;
    { static uint32_t done[1024]; static unsigned nd;   /* vrw89d: each texture written once per boot (the table is reset per report) */
      for (unsigned k = 0; k < nd; k++) if (done[k] == TA[i].key) return;
      if (nd < 1024u) done[nd++] = TA[i].key; }
    if (TA[i].key < 0x100u || !TA[i].data || TA[i].w > 1024u || TA[i].h > 1024u) return;
    const uint32_t bf = TA[i].fmt & 0xFF000000u;
    uint32_t bits = bf == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 ? 32u : bf == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8 ? 24u
                  : bf == SCE_GXM_TEXTURE_BASE_FORMAT_P8 ? 8u : bf == SCE_GXM_TEXTURE_BASE_FORMAT_P4 ? 4u : 16u;
    const uint32_t bytes = TA[i].w * TA[i].h * bits / 8u;
    sceIoMkdir("ux0:data/sho_native/texab", 0777);
    char path[96]; snprintf(path, sizeof path, "ux0:data/sho_native/texab/%08X.bin", (unsigned)TA[i].key);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const uint32_t head[6] = { 0x42415854u, TA[i].w, TA[i].h, TA[i].fmt, TA[i].type, bytes };
    fwrite(head, 1, sizeof head, f);
    fwrite(TA[i].data, 1, bytes, f);
    if (TA[i].pal && (bits == 8u || bits == 4u)) fwrite(TA[i].pal, 1, bits == 8u ? 1024u : 64u, f);
    fclose(f);
}
static void ta_report(void){
    const double bias = ta_bias_n ? ta_bias_ms / (double)ta_bias_n : 0.0;
    unsigned ord[TA_MAX], m = 0;
    for (unsigned i = 0; i < ta_n; i++) if (TA[i].n) ord[m++] = i;
    for (unsigned a = 1; a < m; a++) for (unsigned b = a; b > 0 && TA[ord[b]].ms / TA[ord[b]].n > TA[ord[b - 1]].ms / TA[ord[b - 1]].n; b--) { const unsigned t = ord[b]; ord[b] = ord[b - 1]; ord[b - 1] = t; }
    fprintf(stderr, "VRW TEXAB report=%u frame=%u samples=%u keys=%u bias_ms=%.2f bias_n=%u (ms = picture - picture without the texture, minus bias; flags 1 3d 2 blend 4 cutout 8 fog 16 lit 32 skin 64 spot)\n",
            ta_reports, (unsigned)scene_time_frames, ta_samples, ta_n, bias, ta_bias_n);
    for (unsigned r = 0; r < m && r < 30u; r++) {
        const unsigned i = ord[r];
        fprintf(stderr, "VRW TEXAB key=%08X ms=%.2f n=%u draws=%u idx=%u flags=%u w=%u h=%u fmt=%08X type=%08X\n", (unsigned)TA[i].key,
                TA[i].ms / TA[i].n - bias, TA[i].n, TA[i].draws, TA[i].idx, TA[i].flags, TA[i].w, TA[i].h, (unsigned)TA[i].fmt, (unsigned)TA[i].type);
        if (r < 16u && !TA[i].dumped) ta_dump(i);
    }
    ta_reports++;
    ta_n = 0; ta_bias_ms = 0.0; ta_bias_n = 0;   /* vrw89d: each report its own stretch of play (one place) */
}
/* the key a timed frame leaves out: the frame's textures entered (draws, indices, flags of this frame),
 * the one sampled least; 0 = nothing (bias) every 8th sample */
static uint32_t ta_pick(const vrw_job *job, const uint32_t (*rg)[2], unsigned nr, unsigned *slot){
    static uint32_t stamp;
    stamp++;
    for (unsigned r = 0; r < nr; r++) for (uint32_t k = rg[r][0]; k < rg[r][1] && k < job->ncmds; k++) {
        const vrw_cmd *c = &job->cmds[k];
        const uint32_t key = cmd_key(c);
        if (!key) continue;
        unsigned i = 0;
        while (i < ta_n && TA[i].key != key) i++;
        if (i == ta_n) { if (ta_n == TA_MAX) continue; memset(&TA[i], 0, sizeof TA[i]); TA[i].key = key; ta_n++; }
        if (TA[i].stamp != stamp) { TA[i].stamp = stamp; TA[i].draws = 0; TA[i].idx = 0; TA[i].flags = 0; }
        TA[i].draws++; TA[i].idx += c->nidx;
        TA[i].flags |= (c->is3d ? 1u : 0u) | (c->blend_on ? 2u : 0u) | (c->at_on && !c->at_redundant ? 4u : 0u) | (c->fog ? 8u : 0u)
                     | (c->lit ? 16u : 0u) | (c->skin ? 32u : 0u) | (c->spot ? 64u : 0u);
        if (key >= 0x100u && !TA[i].data) {
            const SceGxmTexture *t = vrw_gxm_ctex(&c->tex);
            TA[i].data = sceGxmTextureGetData(t); TA[i].pal = sceGxmTextureGetPalette(t);
            TA[i].w = sceGxmTextureGetWidth(t); TA[i].h = sceGxmTextureGetHeight(t);
            TA[i].fmt = (uint32_t)sceGxmTextureGetFormat(t); TA[i].type = (uint32_t)sceGxmTextureGetType(t);
        }
    }
    if (ta_samples % 8u == 7u) { *slot = TA_MAX; return 0u; }
    unsigned best = TA_MAX;
    for (unsigned i = 0; i < ta_n; i++) if (TA[i].stamp == stamp && (best == TA_MAX || TA[i].n < TA[best].n)) best = i;
    *slot = best;
    return best == TA_MAX ? 0u : TA[best].key;
}
/* vrw113d (diagnostic): can the picture's depth be read as a texture (the fog by depth, each puff tested against the
 * scene as on the PSP, without drawing the scene again)? vrw88 read it as U24X8_DS .x and every foliage fragment was
 * dropped (the foliage gone): maybe the wrong channel. Here:
 *  - every DP_READ_EVERY frames of phase 1 the stored 960x544 depth is read into two 128x80 targets, one per texture
 *    format (U24X8_DS, X8U24_SD), each texel = (floor(x * 255) / 255, frac(x * 255), the same of y); the CPU waits
 *    (sceGxmFinish), decodes and logs (VRW DEPTHREAD), the first time also writes them to ux0:data/sho_native/depthprobe.bin;
 *  - the cost, A/B of 300 frames: phase 1 stores the picture's depth every frame and reads it 40 times over a 128x80
 *    target (~410k reads, a mask's worth of puff fragments), added; phase 0 neither. VRW DEPTHPROBE: the frame interval
 *    per phase (the render thread's);
 *  - where the fog mask's pass lies in the frame: the 3D draws of the picture before and after it (VRW DEPTHPROBE). */
#define DP_W 64u   /* vrw115: the CPU's depth map (64 x 40) */
#define DP_H 40u
static const char dp_src[] =
    "float4 main(float4 vCol : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D dep : TEXUNIT0) : COLOR"
    "{ float4 t = tex2D(dep, vUv); float hx = floor(t.x * 255.0), hy = floor(t.y * 255.0);"
    "  return float4(hx / 255.0, t.x * 255.0 - hx, hy / 255.0, t.y * 255.0 - hy) + vCol * 0.0; }";
static struct { int ready, failed; vrwb_mem mem[2]; SceGxmColorSurface cs[2]; SceGxmRenderTarget *rt; SceGxmTexture dt[2];
                SceGxmFragmentProgram *fp[2]; unsigned phase; int dumped;
                uint64_t last, fn[2], fus[2], reads, costs, frames; uint64_t m_frames, m_none, m_before, m_after; } DP;
static int dp_ready(void){
    if (DP.ready) return 1;
    if (DP.failed || !depth_base) return 0;
    DP.failed = 1;   /* one try */
    SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp);
    rp.width = DP_W; rp.height = DP_H; rp.scenesPerFrame = 4; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    for (unsigned k = 0; k < 1u; k++)   /* vrw114: one target, the depth map */
        if (!vrwb_mem_alloc(&DP.mem[k], k ? "vrw_dp1" : "vrw_dp0", DP_W * DP_H * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED)
            || sceGxmColorSurfaceInit(&DP.cs[k], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                      SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, DP_W, DP_H, DP_W, DP.mem[k].base) < 0) { fprintf(stderr, "VRW DEPTHPROBE target %u refused\n", k); return 0; }
    if (sceGxmCreateRenderTarget(&rp, &DP.rt) < 0) { fprintf(stderr, "VRW DEPTHPROBE render target refused\n"); return 0; }
    memset(DP.mem[0].base, 0xFF, DP_W * DP_H * 4u);   /* vrw114: far until the first map */
    if (sceGxmTextureInitLinear(&SF.dsm, DP.mem[0].base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, DP_W, DP_H, 0) < 0) { fprintf(stderr, "VRW FOGSOFT map texture refused\n"); return 0; }
    sceGxmTextureSetMinFilter(&SF.dsm, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&SF.dsm, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&SF.dsm, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&SF.dsm, SCE_GXM_TEXTURE_ADDR_CLAMP);
    static const SceGxmTextureFormat fmt[2] = { SCE_GXM_TEXTURE_FORMAT_U24X8_DS, SCE_GXM_TEXTURE_FORMAT_X8U24_SD };
    for (unsigned k = 0; k < 2u; k++) {
        if (sceGxmTextureInitTiled(&DP.dt[k], depth_base, fmt[k], SCENE_W, SCENE_H, 0) < 0) { fprintf(stderr, "VRW DEPTHPROBE texture %u refused\n", k); return 0; }
        sceGxmTextureSetMinFilter(&DP.dt[k], SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&DP.dt[k], SCE_GXM_TEXTURE_FILTER_POINT);
        sceGxmTextureSetUAddrMode(&DP.dt[k], SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&DP.dt[k], SCE_GXM_TEXTURE_ADDR_CLAMP);
    }
    SceGxmProgram *p = vrwp_compile("vrw_depthprobe.cg", dp_src, 1);
    SceGxmShaderPatcherId id;
    if (!p || sceGxmShaderPatcherRegisterProgram(vrwp_patcher(), p, &id) < 0) { fprintf(stderr, "VRW DEPTHPROBE program refused\n"); return 0; }
    for (unsigned k = 0; k < 2u; k++) {   /* [0] written as it is, [1] added (the cost passes) */
        SceGxmBlendInfo bi; memset(&bi, 0, sizeof bi);
        bi.colorMask = SCE_GXM_COLOR_MASK_ALL;
        if (k) { bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_ADD; bi.colorSrc = bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.colorDst = bi.alphaDst = SCE_GXM_BLEND_FACTOR_ONE; }
        else { bi.colorFunc = bi.alphaFunc = SCE_GXM_BLEND_FUNC_NONE; bi.colorSrc = bi.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; bi.colorDst = bi.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO; }
        if (sceGxmShaderPatcherCreateFragmentProgram(vrwp_patcher(), id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &bi, G.v2, &DP.fp[k]) < 0 || !DP.fp[k]) {
            fprintf(stderr, "VRW DEPTHPROBE fragment program %u refused\n", k); return 0; }
    }
    DP.ready = 1; DP.failed = 0;
    fprintf(stderr, "VRW DEPTHPROBE ready %ux%u\n", DP_W, DP_H);
    return 1;
}
/* vrw115: DP target 0 on the frame's map memory (the core's); 1 = ready */
static uint8_t *dp_mem0;
static int dp_target(uint8_t *mem){
    if (!dp_ready()) return 0;
    if (mem == dp_mem0) return 1;
    if (sceGxmColorSurfaceInit(&DP.cs[0], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, DP_W, DP_H, DP_W, mem) < 0) return 0;
    dp_mem0 = mem;
    return 1;
}
/* one scene into DP target k sampling the depth as texture format f, n quads (n > 1: added) */
static int dp_scene(SceGxmContext *ctx, unsigned k, unsigned f, unsigned n){
    if (sceGxmBeginScene(ctx, 0, DP.rt, NULL, NULL, NULL, &DP.cs[k], NULL) < 0) return 0;
    scene_state(ctx, (float)DP_W * 0.5f, (float)DP_H * 0.5f);
    if (n > 1u) { static const float z[4] = { 0, 0, 0, 0 }; fill(ctx, z); }
    sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, DP.fp[n > 1u ? 1 : 0]);
    sceGxmSetFragmentTexture(ctx, 0, MS.on && f == 1u ? &MS.dt[MS.on] : &DP.dt[f]);   /* vrw123d: the MSAA depth in an MSAA phase */
    sceGxmSetVertexStream(ctx, 0, SC.quad);
    for (unsigned i = 0; i < n; i++) sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
    if (gt_end_scene(ctx, NULL, DP_W, DP_H) < 0) { sceGxmFinish(ctx); return 0; }
    return 1;
}
/* vrw114: after the frame's last picture scene (its depth stored when DP.phase: the frame has soft fog puffs) the depth
 * map for the next frame's puffs (X8U24_SD .x: vrw113d's read, U24X8_DS gives no depth) */
static void dp_after_picture(SceGxmContext *ctx){
    if (!DP.phase || !dp_ready()) return;
    DP.frames++;
    if (dp_scene(ctx, 0, 1, 1)) { SF.passes++; SF.dsm_ok = 1; }
}
static void passes_draw(SceGxmContext *ctx, const vrw_job *job, const SceGxmColorSurface *screen, SceGxmNotification *done, uint64_t *replay_us){
    pass_frames++; sched_frames++;
    {   /* vrw122d: the MSAA phase (300 frames off, 300 on) and the frame time by phase */
        static uint32_t msf; const unsigned m = msf++ / 300u % 3u; MS.on = VRW_MSAA_AB == 2 ? (MS.ok[2] ? 2u : 0u) : VRW_MSAA_AB && m && MS.ok[m] ? m : 0u;   /* vrw123d: none, 2X, 4X; vrw129: 4X */
        { const unsigned fa = fa_tick(); if (fa == 1u || fa == 4u || vrw_debug_msaa_off) MS.on = 0u; }   /* vrw219 */
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (MS.last && now - MS.last < 200000u && MS.prev == MS.on) { MS.fn[MS.on]++; MS.fus[MS.on] += now - MS.last; }
        MS.last = now; MS.prev = MS.on;
    }
    SceGxmColorSurface scr4; memset(&scr4, 0, sizeof scr4);
    if (screen) { scr4 = *screen; sceGxmColorSurfaceSetScaleMode(&scr4, SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE); }
    const uint32_t n = job->npasses < VRW_MAX_PASSES ? job->npasses : VRW_MAX_PASSES;
    /* the segments in the frame's order */
    struct { uint8_t kind, target, clear, depth, early; uint32_t first, end, rgba; uint16_t w, h, rx, ry, rw, rh; } S[MAX_SEG];
    unsigned ns = 0;
    memset(S, 0, sizeof S);
    S[0].kind = SEG_PICTURE; S[0].target = VRW_TARGET_SCENE; S[0].end = job->passes[0].first_cmd; ns = 1;
    for (uint32_t k = 0; k < n; k++) {
        const vrw_pass *p = &job->passes[k];
        const uint32_t end = k + 1u < n ? job->passes[k + 1u].first_cmd : job->ncmds;
        S[ns].kind = p->target == VRW_TARGET_SCREEN ? SEG_SCREEN : p->target == VRW_TARGET_SCENE ? SEG_PICTURE : SEG_TARGET;
        S[ns].target = p->target; S[ns].clear = p->clear; S[ns].first = p->first_cmd; S[ns].end = end; S[ns].rgba = p->clear_rgba; S[ns].w = p->w; S[ns].h = p->h; S[ns].depth = p->depth;
        S[ns].rx = p->rx; S[ns].ry = p->ry; S[ns].rw = p->rw; S[ns].rh = p->rh; S[ns].early = p->early;
        ns++;
    }
    {   /* vrw114: a frame with soft fog puffs stores its picture's depth and makes the map after it */
        const int soft = job->depth_map != NULL && dp_target(job->depth_map);   /* vrw115: asked by the frame (the fog's puffs, tested on the CPU), drawn into its memory */
        DP.phase = (unsigned)soft; SF.frames += (uint64_t)soft;
    }
    unsigned lbm = 0;   /* vrw125d: 0 no light map, 1 240 x 136, 2 960 x 544 */
    for (unsigned i = 0; i < ns && lbm < 2u; i++) {
        if (S[i].kind != SEG_TARGET) continue;
        for (uint32_t k = S[i].first; k < S[i].end && k < job->ncmds; k++)
            if (job->cmds[k].spot_lo) { const unsigned f = S[i].w == 960u && S[i].h == 544u ? 2u : 1u; if (f > lbm) lbm = f; break; }
    }
    {
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (LBX.last && now - LBX.last < 200000u && LBX.prev == lbm) { LBX.fn[lbm]++; LBX.fus[lbm] += now - LBX.last; }
        LBX.last = now; LBX.prev = lbm;
    }
    /* the order: independent target passes first */
    unsigned order[MAX_SEG], no = 0; uint8_t used[MAX_SEG]; memset(used, 0, sizeof used);
    /* vrw59: a pass that samples targets goes first only when they are light views (their passes
     * draw casters) all of whose passes went first; any other sampling keeps it in place, as before */
    uint32_t first_fx = 0, views = 0;   /* effect targets every pass of which so far went first; light-view targets */
    for (unsigned i = 0; i < ns; i++) {
        if (S[i].kind != SEG_TARGET || !(S[i].target >= VRW_TARGET_FX0 && S[i].target < VRW_TARGETS)) continue;
        for (uint32_t k = S[i].first; k < S[i].end && k < job->ncmds; k++) if (job->cmds[k].caster) { views |= 1u << (S[i].target - VRW_TARGET_FX0); break; }
    }
    /* vrw127: early passes first: light views, then the rest (a spot light's map reads its view) */
    for (unsigned e = 0; e < 2u; e++)
        for (unsigned i = 0; i < ns; i++) {
            if (S[i].kind != SEG_TARGET || !S[i].early || used[i] || !(S[i].target >= VRW_TARGET_FX0 && S[i].target < VRW_TARGETS)) continue;
            const uint32_t bit = 1u << (S[i].target - VRW_TARGET_FX0);
            if (S[i].early != (e == 0u ? 2u : 1u)) continue;   /* 2: a light view (core spot_views_flush), 1: the rest */
            order[no++] = i; used[i] = 1; sched_hoisted++; first_fx |= bit;
        }
    for (unsigned i = 0; i < ns; i++) {
        if (S[i].kind != SEG_TARGET || used[i]) continue;
        const uint32_t bit = S[i].target >= VRW_TARGET_FX0 && S[i].target < VRW_TARGETS ? 1u << (S[i].target - VRW_TARGET_FX0) : 0u;
        int read_before = 0;
        for (unsigned j = 0; j < i && !read_before; j++) read_before = seg_samples_ns(job, S[j].first, S[j].end, S[i].target);
        const uint32_t reads = seg_target_mask(job, S[i].first, S[i].end);
        if (read_before || (reads & ~(first_fx & views))) { first_fx &= ~bit; continue; }
        order[no++] = i; used[i] = 1; sched_hoisted++; first_fx |= bit;
    }
    for (unsigned i = 0; i < ns; i++) if (!used[i]) order[no++] = i;
    /* the picture straight onto the screen? */
    int any_screen = 0, reads_picture = 0;
    for (unsigned i = 0; i < ns; i++) { any_screen |= S[i].kind == SEG_SCREEN; reads_picture |= seg_samples(job, S[i].first, S[i].end, VRW_SRC_SCENE); }
    const int direct = !any_screen && !reads_picture;
    if (direct) sched_direct++;
    /* the scenes: runs of picture segments in `order` become one scene */
    static struct { uint8_t kind; unsigned seg, nr; uint32_t rg[MAX_SEG][2]; } C2[MAX_SEG];
    unsigned nsc = 0;
    for (unsigned o = 0; o < no; o++) {
        const unsigned i = order[o];
        if (S[i].kind == SEG_PICTURE && nsc && C2[nsc - 1u].kind == SEG_PICTURE) {
            C2[nsc - 1u].rg[C2[nsc - 1u].nr][0] = S[i].first; C2[nsc - 1u].rg[C2[nsc - 1u].nr][1] = S[i].end; C2[nsc - 1u].nr++;
            sched_merged++;
            continue;
        }
        C2[nsc].kind = S[i].kind; C2[nsc].seg = i; C2[nsc].nr = 1; C2[nsc].rg[0][0] = S[i].first; C2[nsc].rg[0][1] = S[i].end;
        nsc++;
    }
    unsigned pictures = 0;
    for (unsigned c = 0; c < nsc; c++) pictures += C2[c].kind == SEG_PICTURE;
    if (pictures > 1u) sched_split++;
    /* the last scene signals the frame when it ends on the screen; else the copy at the end does */
    int last_screen = -1;
    for (unsigned c = 0; c < nsc; c++) if (C2[c].kind == SEG_SCREEN || (direct && C2[c].kind == SEG_PICTURE)) last_screen = (int)c;
    ++scene_time_frames; const int timed = 0;   /* vrw212: no drained timed frames (they stalled one frame a second; VRW GPUT measures without waiting) */
    pw_timed = timed;   /* vrw134 */
    fd_begin(scene_time_frames);   /* vrw218 */
    tr_frame(scene_time_frames);   /* vrw220 */
    fb_frame(ctx);   /* vrw222: VRW FILLB */
    SM.k = sm_k = UINT32_MAX;   /* vrw224: set by the screen pass only */
    dm_frame(ctx, job);   /* vrw225: VRW DMERGE */
    gc_frame(ctx, job);   /* vrw228: VRW GRAIN */
    static int fx2d_on = -1;   /* vrw226: ux0:data/sho_native/vrw_fx2d.txt "1": VRW FX2D without the fill bench */
    if (fx2d_on < 0) { FILE *fp = fopen("ux0:data/sho_native/vrw_fx2d.txt", "rb"); unsigned char b1 = 0; if (fp) { if (fread(&b1, 1, 1, fp) != 1u) b1 = 0; fclose(fp); } fx2d_on = b1 == '1'; fprintf(stderr, "VRW FX2D switch=%d (ux0:data/sho_native/vrw_fx2d.txt 1 = on)\n", fx2d_on); }
    if (fx2d_on > 0) lut_watch(job);   /* vrw227 */
    if ((fb_on > 0 || fx2d_on > 0) && scene_time_frames % 600u == 450u) {   /* vrw222: VRW FX2D, the segments in drawing order */
        fprintf(stderr, "VRW FX2D frame=%u segments=%u scenes=%u direct=%d msaa=%u\n", (unsigned)scene_time_frames, no, nsc, direct, MS.on);
        {   /* vrw227: the scenes in order (P picture, S screen, T target: its number), the soft-fog depth phase, the smoke path's frames so far */
            char sc[160]; size_t sl = 0; sc[0] = 0;
            for (unsigned c = 0; c < nsc && sl + 8u < sizeof sc; c++)
                sl += (size_t)snprintf(sc + sl, sizeof sc - sl, " %s%u(%u)", C2[c].kind == SEG_PICTURE ? "P" : C2[c].kind == SEG_SCREEN ? "S" : "T",
                                       C2[c].kind == SEG_TARGET ? (unsigned)S[C2[c].seg].target : 0u, C2[c].nr);
            fprintf(stderr, "VRW FX2D scenes:%s pictures=%u depth_map=%u smoke_split_frames=%llu smoke_seen=%llu\n", sc, pictures, DP.phase,
                    (unsigned long long)SMK.frames, (unsigned long long)SMK.seen);
        }
        for (unsigned o = 0; o < no; o++) {
            const unsigned i = order[o];
            const unsigned w = S[i].w ? S[i].w : SCENE_W, h = S[i].h ? S[i].h : SCENE_H;
            fb_segment(job, o, S[i].kind, S[i].target, w, h, S[i].rw, S[i].rh, S[i].first, S[i].end);
        }
    }
    if (scene_time_frames % 600u == 450u || scene_time_frames % 600u == 451u) for (unsigned o = 0; o < no; o++) {   /* vrw259: VRW FXPASS (the silhouette, the fog mask); vrw260: two frames (the silhouette every second one) */
        const unsigned i = order[o];
        if (S[i].kind != SEG_TARGET) continue;
        const unsigned w = S[i].w ? S[i].w : SCENE_W, h = S[i].h ? S[i].h : SCENE_H, rw = S[i].rw ? S[i].rw : w, rh = S[i].rh ? S[i].rh : h;
        if ((rw == 128u && (rh == 128u || rh == 80u)) || (w == 128u && (h == 128u || h == 80u))) fxpass_segment(job, o, w, h, S[i].rw, S[i].rh, S[i].first, S[i].end);
    }
    {   /* vrw215 (diagnostic, ux0:data/sho_native/vrw_gpuskip.txt "1"): every 600 frames the next group of draws is not drawn at
         * all (the picture and every scene), so VRW GPUT's busy ms of that window is the frame without it; the order below,
         * none first, all last (the frame's fixed cost). Off without the file. */
        static int gs_on = -1; static uint32_t gs_frames; static unsigned gs_phase = 99u;
        static const unsigned gs_list1[] = { 0u, DG_ADD3D, DG_ALPHA3D, DG_PROJ, DG_ENV, DG_FX2D, DG_PLAIN2D, DG_FOG3D, DG_CUT, DG_ALL, 0u };   /* vrw217: the fire's parts */
        static const unsigned gs_list2[] = { 0u, DG_SPOTLO, DG_CASTER, DG_SPOT, DG_LUTCH, DG_FX2D, DG_ANY_SKIN, DG_OPAQUE3D, DG_BLEND3D, DG_ALL, 0u };   /* vrw226: the last boss */
        static int gs_set = 1;
        const unsigned *gs_list = gs_set == 2 ? gs_list2 : gs_list1;
        const unsigned GS_N = gs_set == 2 ? (unsigned)(sizeof gs_list2 / sizeof gs_list2[0]) : (unsigned)(sizeof gs_list1 / sizeof gs_list1[0]);
        if (gs_on < 0) {
            FILE *fp = fopen("ux0:data/sho_native/vrw_gpuskip.txt", "rb"); int ch = 0;
            if (fp) { unsigned char b1 = 0; if (fread(&b1, 1, 1, fp) == 1u) ch = b1; fclose(fp); }
            gs_on = ch == '1' || ch == '2'; gs_set = ch == '2' ? 2 : 1;
            fprintf(stderr, "VRW GPUSKIP on=%d set=%d (ux0:data/sho_native/vrw_gpuskip.txt 1 = the fire's groups, 2 = the last boss's; 600 frames a group)\n", gs_on, gs_set);
        }
        if (gs_on) {
            const unsigned ph = gs_frames++ / 600u % GS_N;
            if (ph != gs_phase) { gs_phase = ph; fprintf(stderr, "VRW GPUSKIP phase=%u skip=%s frame=%u\n", ph, dg_name[gs_list[ph]], (unsigned)scene_time_frames); }
            diag_skip = gs_list[ph];
        } else if (fa_on > 0) diag_skip = fa_cur == 2u ? DG_EMPTYTEX : fa_cur >= 3u ? DG_ADD3D : 0u;   /* vrw219 */
    }

    { uint32_t n = 0; for (uint32_t k = 0; k < job->ncmds; k++) n += dz_cand(&job->cmds[k]) ? 1u : 0u; DZ.mode = n >= 1u ? 1u : 0u; }   /* vrw93d; vrw94: any (objects only: fewer) */
    { const uint64_t now = sceKernelGetProcessTimeWide(); if (DZ.last && now - DZ.last < 200000u) { DZ.fn[DZ.mode]++; DZ.fus[DZ.mode] += now - DZ.last; } DZ.last = now; }
    FOL.mode = 0u;   /* vrw89d: the foliage as before (vrw88's PSP-resolution pass failed: the foliage gone, +8.7 ms) */
    { const uint64_t now = sceKernelGetProcessTimeWide(); if (FOL.last && now - FOL.last < 200000u) { FOL.fn[FOL.mode]++; FOL.fus[FOL.mode] += now - FOL.last; } FOL.last = now; }
    G.half_phase = 1u;   /* vrw71: half precision always (vrw70 A/B at the truck: 17.4 -> 17.0 ms GPU) */
    G.spot_phase = 1u;   /* vrw212: half precision always (was the vrw73 A/B, float / half every 300 frames) */
    if (timed) scene_time_samples++;
    /* vrw66d: this timed frame's line (VRW GPUAB): the group left out of the extra picture, its time, the
     * real picture's, the draws of the group, then every target scene: target:w x h:region w x h:cmds:ms */
    static unsigned dg_turn; unsigned dg = 0; double dg_ms = -1.0, dg_full = -1.0; unsigned dg_draws = 0, dg_total = 0, dg_hem = 0, dg_cards = 0;
    char dg_targets[512]; size_t dg_tn = 0; dg_targets[0] = 0;
    if (VRW_DIAG_GROUPS && timed && pictures == 1u) dg = dg_turn++ % DG_N;
    unsigned ta_slot = TA_MAX; uint32_t ta_key = 0; double ta_ms = -1.0;
    uint64_t a1_us = 0, a1_pic_us = 0;   /* A1: this timed frame's scenes */
    int signalled = 0; unsigned picture_seen = 0;
    for (unsigned c = 0; c < nsc; c++) {
        const unsigned i = C2[c].seg;
        SceGxmNotification *nd = (int)c == last_screen && c + 1u == nsc ? done : NULL;
        gt_tag = C2[c].kind;   /* vrw173 */
        uint64_t t0 = 0;
        if (VRW_DIAG_TEX && timed && C2[c].kind == SEG_PICTURE && pictures == 1u) {   /* vrw84d: the extra picture without one texture */
            ta_key = ta_pick(job, (const uint32_t (*)[2])C2[c].rg, C2[c].nr, &ta_slot);
            sceGxmFinish(ctx); const uint64_t a = sceKernelGetProcessTimeWide();
            diag_key = ta_key; diag_skip = ta_key ? DG_N : 0u;
            scene_ranges(ctx, job, direct ? screen : &SC.cs, G.rt, vrw_gxm_keep_variant(&G.ds, 0, 0), (const uint32_t (*)[2])C2[c].rg, C2[c].nr,
                         SCENE_W, SCENE_H, 0, 0, !(job->clear_flags & 1u), NULL, NULL);
            diag_key = 0; diag_skip = 0;
            sceGxmFinish(ctx); ta_ms = (double)(sceKernelGetProcessTimeWide() - a) / 1000.0;
        }
        if (VRW_DIAG_GROUPS && timed && C2[c].kind == SEG_PICTURE && pictures == 1u) {   /* vrw66d: the extra picture without group dg, drawn first (the real one covers it) */
            for (unsigned r = 0; r < C2[c].nr; r++) for (uint32_t k = C2[c].rg[r][0]; k < C2[c].rg[r][1] && k < job->ncmds; k++) {
                if (job->cmds[k].clear) continue;
                dg_total++; if (diag_hit(&job->cmds[k], dg)) dg_draws++;
                if (job->cmds[k].veg == 1u) dg_hem++; else if (job->cmds[k].veg == 2u) dg_cards++;   /* vrw119d: which phase */
            }
            sceGxmFinish(ctx); const uint64_t a = sceKernelGetProcessTimeWide();
            diag_skip = dg;
            scene_ranges(ctx, job, direct ? screen : &SC.cs, G.rt, vrw_gxm_keep_variant(&G.ds, 0, 0), (const uint32_t (*)[2])C2[c].rg, C2[c].nr,
                         SCENE_W, SCENE_H, 0, 0, !(job->clear_flags & 1u), NULL, NULL);
            diag_skip = 0;
            sceGxmFinish(ctx); dg_ms = (double)(sceKernelGetProcessTimeWide() - a) / 1000.0;
        }
        if (timed) { sceGxmFinish(ctx); t0 = sceKernelGetProcessTimeWide(); pw_r0 = replay_us ? *replay_us : 0u; }
        int ok;
        if (C2[c].kind == SEG_PICTURE) fd_collect(job, (const uint32_t (*)[2])C2[c].rg, C2[c].nr);   /* vrw218 */
        if (C2[c].kind == SEG_PICTURE) {
            const int load = picture_seen > 0u, store = picture_seen + 1u < pictures || DP.phase;   /* vrw114: stored when the frame has soft fog puffs */
            uint32_t fl = 0, sl = 0;
            if (smk_low() && smk_last(job, (const uint32_t (*)[2])C2[c].rg, C2[c].nr, &sl)
                && (SMK.seen++, smk_big(job, (const uint32_t (*)[2])C2[c].rg, C2[c].nr))
                && (smk_ready() || (SMK.unready++, 0))) {   /* vrw189; vrw189b: a big cloud only */
                uint32_t ra[MAX_SEG][2], rb[MAX_SEG][2]; unsigned na = 0, nb = 0;
                for (unsigned r = 0; r < C2[c].nr; r++) {
                    const uint32_t a0 = C2[c].rg[r][0], a1 = C2[c].rg[r][1];
                    if (a0 <= sl && a1 > a0) { ra[na][0] = a0; ra[na][1] = a1 < sl + 1u ? a1 : sl + 1u; na++; }
                    if (a1 > sl + 1u) { rb[nb][0] = a0 > sl + 1u ? a0 : sl + 1u; rb[nb][1] = a1; nb++; }
                }
                const unsigned msm = MS.on;
                SceGxmRenderTarget *brt = msm ? MS.rt[msm] : G.rt;
                SceGxmDepthStencilSurface *bds = msm ? &MS.ds[msm] : &G.ds;
                const SceGxmColorSurface *bcs = msm ? (direct ? &scr4 : &MS.cs) : (direct ? screen : &SC.cs);
                ms_mark = 0u;
                if (msm) MS.scenes[msm]++;
                ms_cur = msm; SMK.skip = 1;
                ok = scene_ranges(ctx, job, bcs, brt, vrw_gxm_keep_variant(bds, load, 1), (const uint32_t (*)[2])ra, na,
                                  SCENE_W, SCENE_H, 0, 0, !load && !(job->clear_flags & 1u), NULL, replay_us);
                SMK.skip = 0; ms_cur = 0u; SMK.only = 1; SMK.dcur = msm ? &MS.dt[msm] : &SMK.dtex;
                ok = scene_ranges(ctx, job, &SMK.cs, SMK.rt, &SMK.ds, (const uint32_t (*)[2])ra, na, SMK_W, SMK_H, 1, 0u, 0, NULL, replay_us) && ok;
                SMK.only = 0; SMK.comp = 1; ms_cur = msm;
                ok = scene_ranges(ctx, job, bcs, brt, vrw_gxm_keep_variant(bds, 1, store), (const uint32_t (*)[2])rb, nb,
                                  SCENE_W, SCENE_H, 0, 0, 0, nd, replay_us) && ok;
                SMK.comp = 0; ms_cur = 0u; SMK.frames++; SMK.msaa += msm ? 1u : 0u;
            } else if (FOL.mode == 1u && pictures == 1u && folh_ready() && folh_last(job, (const uint32_t (*)[2])C2[c].rg, C2[c].nr, &fl)) {   /* vrw88 */
                uint32_t ra[MAX_SEG][2], rb[MAX_SEG][2]; unsigned na = 0, nb = 0;
                for (unsigned r = 0; r < C2[c].nr; r++) {
                    const uint32_t a0 = C2[c].rg[r][0], a1 = C2[c].rg[r][1];
                    if (a0 <= fl && a1 > a0) { ra[na][0] = a0; ra[na][1] = a1 < fl + 1u ? a1 : fl + 1u; na++; }
                    if (a1 > fl + 1u) { rb[nb][0] = a0 > fl + 1u ? a0 : fl + 1u; rb[nb][1] = a1; nb++; }
                }
                FH.skip = 1;
                ok = scene_ranges(ctx, job, direct ? screen : &SC.cs, G.rt, vrw_gxm_keep_variant(&G.ds, load, 1), (const uint32_t (*)[2])ra, na,
                                  SCENE_W, SCENE_H, 0, 0, !load && !(job->clear_flags & 1u), NULL, replay_us);
                FH.skip = 0; FH.only = 1;
                ok = scene_ranges(ctx, job, &FH.cs, FH.rt, &FH.ds, (const uint32_t (*)[2])ra, na, FOLH_W, FOLH_H, 1, 0u, 0, NULL, replay_us) && ok;
                FH.only = 0; FH.comp = 1;
                ok = scene_ranges(ctx, job, direct ? screen : &SC.cs, G.rt, vrw_gxm_keep_variant(&G.ds, 1, store), (const uint32_t (*)[2])rb, nb,
                                  SCENE_W, SCENE_H, 0, 0, 0, nd, replay_us) && ok;
                FH.comp = 0; FH.frames++;
            } else if (MS.on) {   /* vrw123d: the 2X / 4X picture */
                ms_cur = MS.on; MS.scenes[MS.on]++; ms_mark = VRW_MSAA_AB == 1 && picture_seen + 1u == pictures ? MS.on : 0u;   /* vrw129: no mark */
                ok = scene_ranges(ctx, job, direct ? &scr4 : &MS.cs, MS.rt[MS.on], vrw_gxm_keep_variant(&MS.ds[MS.on], load, store), (const uint32_t (*)[2])C2[c].rg, C2[c].nr,
                                  SCENE_W, SCENE_H, 0, 0, !load && !(job->clear_flags & 1u), nd, replay_us);
                ms_cur = 0u; ms_mark = 0u;
            } else {
                ms_mark = 0u;
                ok = scene_ranges(ctx, job, direct ? screen : &SC.cs, G.rt, vrw_gxm_keep_variant(&G.ds, load, store), (const uint32_t (*)[2])C2[c].rg, C2[c].nr,
                                  SCENE_W, SCENE_H, 0, 0, !load && !(job->clear_flags & 1u), nd, replay_us);
                ms_mark = 0u;
            }
            picture_seen++;
            if (picture_seen == pictures) dp_after_picture(ctx);   /* vrw114 */
        } else if (C2[c].kind == SEG_SCREEN) {
            sm_frame(ctx, job, C2[c].rg[0][0], C2[c].rg[0][1]);   /* vrw224 */
            ok = scene_ranges(ctx, job, screen, G.rt, &G.ds, (const uint32_t (*)[2])C2[c].rg, 1, SCENE_W, SCENE_H, S[i].clear, S[i].rgba, 0, nd, replay_us);
            SM.k = sm_k = UINT32_MAX; sm_report();
        } else if (S[i].target >= VRW_TARGET_FX0 && S[i].target < VRW_TARGETS && fx_target(S[i].target - VRW_TARGET_FX0, S[i].w, S[i].h)) {
            SceGxmDepthStencilSurface *tds = S[i].depth ? fx_target_depth(S[i].target - VRW_TARGET_FX0) : NULL;
            const int region = S[i].rw && S[i].rh && S[i].rx + S[i].rw <= S[i].w && S[i].ry + S[i].rh <= S[i].h;
            if (region) { VOX = (float)S[i].rx; VOY = (float)S[i].ry; RCLIP[0] = S[i].rx; RCLIP[1] = S[i].ry; RCLIP[2] = S[i].rx + S[i].rw - 1u; RCLIP[3] = S[i].ry + S[i].rh - 1u; RCLIP_ON = 1; region_passes++; }
            VREG_ON = region && (VRW_REGION_VALID == 1 || (VRW_REGION_VALID == 2 && !((scene_time_frames / 300u) & 1u)));
            VREG_T = region ? VREG_ON : -1;
            if (VREG_ON) { const unsigned xm = (S[i].rx + S[i].rw + 31u) & ~31u, ym = (S[i].ry + S[i].rh + 31u) & ~31u;
                           VREG.xMax = (xm < S[i].w ? xm : S[i].w) - 1u; VREG.yMax = (ym < S[i].h ? ym : S[i].h) - 1u; }
            /* vrw120d (diagnostic): the flashlight's light map (240 x 136) and the fog mask (128 x 80) drawn once more first on a
             * timed frame, timed: 0 nothing but the clear (the cost of a scene and of timing it), 1 without skinned draws,
             * 2 with skinned draws only, 3 all again (the same as the real one: the repeat's own error). VRW LBAB per sample. */
            if (VRW_DIAG_LB && timed && (!S[i].depth || tds) && ((S[i].w == 240u && S[i].h == 136u) || (S[i].w == 128u && S[i].h == 80u))) {
                static unsigned lb_turn; const unsigned v = lb_turn++ % 4u;
                unsigned nd_all = 0, nd_skin = 0;
                for (uint32_t k = C2[c].rg[0][0]; k < C2[c].rg[0][1] && k < job->ncmds; k++) if (!job->cmds[k].clear) { nd_all++; if (job->cmds[k].skin) nd_skin++; }
                sceGxmFinish(ctx); const uint64_t a = sceKernelGetProcessTimeWide();
                diag_skip = v == 1u ? DG_ANY_SKIN : v == 2u ? DG_NOT_SKIN : 0u;
                (void)scene_ranges(ctx, job, &FT[S[i].target - VRW_TARGET_FX0].cs, FT[S[i].target - VRW_TARGET_FX0].rt, tds, (const uint32_t (*)[2])C2[c].rg, v == 0u ? 0u : 1u,
                                   region ? S[i].rw : S[i].w, region ? S[i].rh : S[i].h, S[i].clear, S[i].rgba, 0, NULL, NULL);
                diag_skip = 0;
                sceGxmFinish(ctx);
                lb_ms = (double)(sceKernelGetProcessTimeWide() - a) / 1000.0; lb_v = v; lb_draws = nd_all; lb_skin = nd_skin; lb_w = S[i].w; lb_pending = 1;
                t0 = sceKernelGetProcessTimeWide();   /* the real scene's time from here (after the extra one) */
            }
            lbv_view(job);   /* vrw233: harmless before the map exists (made at the next scene) */
            if (tds && (scene_time_frames & 7u) == 0u) {   /* vrw232 (diagnostic): the draws of a depth target that test, write depth or stencil */
                const unsigned k = S[i].target - VRW_TARGET_FX0;
                FXDU[k].scenes++;
                for (unsigned r = 0; r < C2[c].nr; r++) for (uint32_t q = C2[c].rg[r][0]; q < C2[c].rg[r][1] && q < job->ncmds; q++) {
                    const vrw_cmd *cm = &job->cmds[q]; FXDU[k].draws++;
                    if (cm->ztest) FXDU[k].ztest++; if (cm->zwrite) FXDU[k].zwrite++; if (cm->st_wmask) FXDU[k].stencil++;
                }
                if (scene_time_frames - FXDU_last >= 600u) {
                    FXDU_last = scene_time_frames;
                    for (unsigned t = 0; t < VRW_FX_TARGETS_MAX; t++) if (FXDU[t].scenes)
                        fprintf(stderr, "VRW FXDEPTH k=%u %ux%u sampled_scenes=%llu draws=%llu ztest=%llu zwrite=%llu stencil_write=%llu\n", t, (unsigned)FT[t].w, (unsigned)FT[t].h,
                                (unsigned long long)FXDU[t].scenes, (unsigned long long)FXDU[t].draws, (unsigned long long)FXDU[t].ztest, (unsigned long long)FXDU[t].zwrite, (unsigned long long)FXDU[t].stencil);
                    memset(FXDU, 0, sizeof FXDU);
                }
            }
            if (S[i].depth && !tds) ok = 0; else
            ok = scene_ranges(ctx, job, &FT[S[i].target - VRW_TARGET_FX0].cs, FT[S[i].target - VRW_TARGET_FX0].rt, tds, (const uint32_t (*)[2])C2[c].rg, 1,
                              region ? S[i].rw : S[i].w, region ? S[i].rh : S[i].h, S[i].clear, S[i].rgba, 0, NULL, replay_us);
            VOX = VOY = 0.0f; RCLIP_ON = 0; VREG_ON = 0;
        } else ok = 0;
        if (timed) {
            sceGxmFinish(ctx);
            const uint64_t us = sceKernelGetProcessTimeWide() - t0;
            scene_time[C2[c].kind].n++; scene_time[C2[c].kind].us += us;
            {   /* vrw134 */
                const unsigned kd = C2[c].kind < 3u ? C2[c].kind : 2u; const uint64_t cu = replay_us ? *replay_us - pw_r0 : 0u;
                PW.n[kd]++; PW.us[kd] += us; PW.cpu_us[kd] += cu;
                if (C2[c].kind == SEG_TARGET) { const int t = (int)S[i].target - (int)VRW_TARGET_FX0;
                    if (t >= 0 && t < (int)VRWB_POINT_T) { PW.tn[t]++; PW.tus[t] += us; PW.tcpu[t] += cu; PW.tw[t] = (uint16_t)S[i].w; PW.th[t] = (uint16_t)S[i].h; } }
            }
            FOL.gus[FOL.mode] += us; if (c == 0u) FOL.gn[FOL.mode]++;   /* vrw87 */
            DZ.gus[DZ.mode] += us; if (c == 0u) DZ.gn[DZ.mode]++;   /* vrw92 */
            if (C2[c].kind == SEG_PICTURE) { DZ.pn[DZ.mode]++; DZ.pus[DZ.mode] += us; }   /* vrw93d */
            else {
                const int t = C2[c].kind == SEG_SCREEN ? 0 : (int)S[i].target - (int)VRW_TARGET_FX0 + 1;
                if (t >= 0 && t < (int)DZ_T) { DZ.tn[DZ.mode][t]++; DZ.tus[DZ.mode][t] += us; DZ.tdraws[DZ.mode][t] += S[i].end - S[i].first; DZ.tw[t] = S[i].w; DZ.th[t] = S[i].h; }
            }
            a1_us += us; if (C2[c].kind == SEG_PICTURE) a1_pic_us += us;   /* A1 */
            if (C2[c].kind == SEG_TARGET && VREG_T >= 0) { vreg_us[VREG_T] += us; vreg_n[VREG_T]++; }
            VREG_T = -1;
            if (lb_pending) {   /* vrw120d */
                static const char *const vn[4] = { "empty", "no_skinned", "skinned_only", "all_again" };
                fprintf(stderr, "VRW LBAB target=%ux%u variant=%s ms=%.3f real_ms=%.3f draws=%u skinned=%u\n", lb_w, lb_w == 240u ? 136u : 80u, vn[lb_v], lb_ms, (double)us / 1000.0, lb_draws, lb_skin);
                lb_pending = 0;
            }
            if (C2[c].kind == SEG_PICTURE) { dg_full = (double)us / 1000.0; FOL.n[FOL.mode]++; FOL.us[FOL.mode] += us; }
            else if (dg_tn < sizeof dg_targets - 48u) {
                const int t = C2[c].kind == SEG_SCREEN ? -1 : (int)S[i].target - (int)VRW_TARGET_FX0;
                dg_tn += (size_t)snprintf(dg_targets + dg_tn, sizeof dg_targets - dg_tn, " %d:%ux%u:%ux%u:%u:%.2f", t, S[i].w, S[i].h, S[i].rw, S[i].rh,
                                          (unsigned)(S[i].end - S[i].first), (double)us / 1000.0);
            }
        }
        if (ok) { passes_drawn++; if (nd) signalled = 1; } else pass_fail++;
    }
    gt_tag = 9u;   /* vrw173 */
    a1_sample(job->ab >> 8 & 7u, timed, a1_us, a1_pic_us);   /* A1 */
    if (VRW_DIAG_TEX && timed && ta_ms >= 0.0 && dg_full >= 0.0) {
        ta_samples++;
        if (!ta_key) { ta_bias_ms += dg_full - ta_ms; ta_bias_n++; }
        else if (ta_slot < TA_MAX) { TA[ta_slot].ms += dg_full - ta_ms; TA[ta_slot].n++; }
        if (ta_samples % 300u == 0u) ta_report();   /* vrw89d: ~1 min of play each */
    }
    if (VRW_DIAG_GROUPS && timed) fprintf(stderr, "VRW GPUAB half=%u spoth=%u frame=%u pictures=%u skip=%s skip_draws=%u/%u hemlock=%u cards=%u picture_ms=%.2f without_ms=%.2f targets%s\n",
                       G.half_ok ? G.half_phase : 9u, G.lhalf_ok ? G.spot_phase : 9u, (unsigned)scene_time_frames, pictures, dg_name[dg], dg_draws, dg_total, dg_hem, dg_cards, dg_full, dg_ms, dg_targets);
    if (!direct && !any_screen) { picture_copies++; signalled = picture_copy(ctx, screen, done); }
    if (!signalled) { sceGxmFinish(ctx); *done->address = done->value; }   /* the screen scene was not last or failed: the frame ends here */
}
/* the scheduler's counters and the GPU time per timed frame of each kind of scene (VRW SCHED) */
static void sched_report(void){
    for (unsigned m = 0; m < 2u; m++) {   /* vrw93d */
        fprintf(stderr, "VRW DEPTHPROG %s frame_ms=%.3f frames=%llu all_scenes_gpu_ms=%.3f picture_gpu_ms=%.3f timed=%llu depth_only_draws_per_frame=%.1f\n", m ? "depth_on" : "depth_off",
                DZ.fn[m] ? (double)DZ.fus[m] / 1000.0 / (double)DZ.fn[m] : 0.0, (unsigned long long)DZ.fn[m],
                DZ.gn[m] ? (double)DZ.gus[m] / 1000.0 / (double)DZ.gn[m] : 0.0, DZ.pn[m] ? (double)DZ.pus[m] / 1000.0 / (double)DZ.pn[m] : 0.0,
                (unsigned long long)DZ.gn[m], DZ.fn[m] ? (double)DZ.draws[m] / (double)DZ.fn[m] : 0.0);
        for (unsigned t = 0; t < DZ_T; t++) if (DZ.tn[m][t])
            fprintf(stderr, "VRW DEPTHTGT %s target=%d size=%ux%u gpu_ms_per_frame=%.3f draws_per_frame=%.1f scenes=%llu\n", m ? "depth_on" : "depth_off", (int)t - 1,
                    (unsigned)DZ.tw[t], (unsigned)DZ.th[t], DZ.gn[m] ? (double)DZ.tus[m][t] / 1000.0 / (double)DZ.gn[m] : 0.0,
                    DZ.gn[m] ? (double)DZ.tdraws[m][t] / (double)DZ.gn[m] : 0.0, (unsigned long long)DZ.tn[m][t]);
    }
    memset(&DZ.fn, 0, sizeof DZ.fn); memset(&DZ.fus, 0, sizeof DZ.fus); memset(&DZ.gn, 0, sizeof DZ.gn); memset(&DZ.gus, 0, sizeof DZ.gus);
    memset(&DZ.draws, 0, sizeof DZ.draws); memset(&DZ.pn, 0, sizeof DZ.pn); memset(&DZ.pus, 0, sizeof DZ.pus);
    memset(&DZ.tn, 0, sizeof DZ.tn); memset(&DZ.tus, 0, sizeof DZ.tus); memset(&DZ.tdraws, 0, sizeof DZ.tdraws);
    fprintf(stderr, "VRW MSAA none_ms=%.3f (%llu) 2x_ms=%.3f (%llu) 4x_ms=%.3f (%llu) scenes 2x=%llu 4x=%llu programs=%u\n",
            MS.fn[0] ? (double)MS.fus[0] / 1000.0 / (double)MS.fn[0] : 0.0, (unsigned long long)MS.fn[0],
            MS.fn[1] ? (double)MS.fus[1] / 1000.0 / (double)MS.fn[1] : 0.0, (unsigned long long)MS.fn[1],
            MS.fn[2] ? (double)MS.fus[2] / 1000.0 / (double)MS.fn[2] : 0.0, (unsigned long long)MS.fn[2],
            (unsigned long long)MS.scenes[1], (unsigned long long)MS.scenes[2], G.nprog);
    memset(MS.fn, 0, sizeof MS.fn); memset(MS.fus, 0, sizeof MS.fus);
    fprintf(stderr, "VRW LBX no_map_ms=%.3f (%llu) map512_ms=%.3f (%llu) map960_ms=%.3f (%llu)\n",
            LBX.fn[0] ? (double)LBX.fus[0] / 1000.0 / (double)LBX.fn[0] : 0.0, (unsigned long long)LBX.fn[0],
            LBX.fn[1] ? (double)LBX.fus[1] / 1000.0 / (double)LBX.fn[1] : 0.0, (unsigned long long)LBX.fn[1],
            LBX.fn[2] ? (double)LBX.fus[2] / 1000.0 / (double)LBX.fn[2] : 0.0, (unsigned long long)LBX.fn[2]);
    memset(LBX.fn, 0, sizeof LBX.fn); memset(LBX.fus, 0, sizeof LBX.fus);
    for (unsigned m = 0; m < 2u; m++)
        fprintf(stderr, "VRW FOLX %s frame_ms=%.3f frames=%llu picture_gpu_ms=%.3f all_scenes_gpu_ms=%.3f timed=%llu draws_skipped=%llu\n", m ? "foliage_psp_res" : "foliage_full_res",
                FOL.fn[m] ? (double)FOL.fus[m] / 1000.0 / (double)FOL.fn[m] : 0.0, (unsigned long long)FOL.fn[m],
                FOL.n[m] ? (double)FOL.us[m] / 1000.0 / (double)FOL.n[m] : 0.0, FOL.gn[m] ? (double)FOL.gus[m] / 1000.0 / (double)FOL.gn[m] : 0.0,
                (unsigned long long)FOL.gn[m], (unsigned long long)FOL.draws[m]);
    fprintf(stderr, "VRW FOLH ready=%d frames=%llu draws=%llu programs=%u fail=%llu\n", FH.ready, (unsigned long long)FH.frames, (unsigned long long)FH.draws, FH.nprog, (unsigned long long)FH.fail);
    fprintf(stderr, "VRW SMK low=%d ready=%d seen=%llu frames=%llu msaa=%llu draws=%llu programs=%u fail=%llu unready=%llu target=%ux%u\n", smk_low(), SMK.ready,
            (unsigned long long)SMK.seen, (unsigned long long)SMK.frames, (unsigned long long)SMK.msaa, (unsigned long long)SMK.draws, SMK.nprog, (unsigned long long)SMK.fail,
            (unsigned long long)SMK.unready, SMK_W, SMK_H);   /* vrw189 */
    fprintf(stderr, "VRW FOL old_ms=%.3f old_n=%llu depth_first_ms=%.3f depth_first_n=%llu no_discard_ms=%.3f no_discard_n=%llu draws=%llu/%llu (picture GPU ms on timed frames by foliage mode)\n",
            FOL.n[0] ? (double)FOL.us[0] / 1000.0 / (double)FOL.n[0] : 0.0, (unsigned long long)FOL.n[0], FOL.n[1] ? (double)FOL.us[1] / 1000.0 / (double)FOL.n[1] : 0.0, (unsigned long long)FOL.n[1],
            FOL.n[2] ? (double)FOL.us[2] / 1000.0 / (double)FOL.n[2] : 0.0, (unsigned long long)FOL.n[2], (unsigned long long)FOL.draws[1], (unsigned long long)FOL.draws[2]);
    const double k = scene_time_samples ? 1.0 / 1000.0 / (double)scene_time_samples : 0.0;
    fprintf(stderr, "VRW SCHED frames=%llu hoisted=%llu merged=%llu direct=%llu split=%llu regions=%llu timed_frames=%u gpu_ms_picture=%.3f gpu_ms_targets=%.3f gpu_ms_screen=%.3f\n",
            (unsigned long long)sched_frames, (unsigned long long)sched_hoisted, (unsigned long long)sched_merged, (unsigned long long)sched_direct,
            (unsigned long long)sched_split, (unsigned long long)region_passes, (unsigned)scene_time_samples,
            (double)scene_time[SEG_PICTURE].us * k, (double)scene_time[SEG_TARGET].us * k, (double)scene_time[SEG_SCREEN].us * k);
    fprintf(stderr, "VRW REGIONVR mode=%d on_ms=%.3f on_n=%llu off_ms=%.3f off_n=%llu fail=%llu (timed passes into a rectangle, GPU ms each, since boot)\n", VRW_REGION_VALID,
            vreg_n[1] ? (double)vreg_us[1] / 1000.0 / (double)vreg_n[1] : 0.0, (unsigned long long)vreg_n[1],
            vreg_n[0] ? (double)vreg_us[0] / 1000.0 / (double)vreg_n[0] : 0.0, (unsigned long long)vreg_n[0], (unsigned long long)vreg_fail);
    memset(scene_time, 0, sizeof scene_time); scene_time_samples = 0;
}
/* the picture copied into the slot `cs` (no depth): a full-screen textured quad, point sampled, one
 * texel a pixel, opaque: 1 = issued */
static int picture_copy(SceGxmContext *ctx, const SceGxmColorSurface *cs, SceGxmNotification *done){
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.textured = 1; c.colour_mask = VRW_MASK_ALL;
    SceGxmFragmentProgram *fp = program(1u, &c, 0);   /* textured, no test, no blend */
    if (!fp || sceGxmBeginScene(ctx, 0, G.rt, NULL, NULL, NULL, cs, NULL) < 0) return 0;
    scene_state(ctx, SCENE_W * 0.5f, SCENE_H * 0.5f);
    sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, fp);
    sceGxmSetFragmentTexture(ctx, 0, &SC.tex);
    sceGxmSetVertexStream(ctx, 0, SC.quad);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
    if (gt_end_scene(ctx, done, SCENE_W, SCENE_H) < 0) { sceGxmFinish(ctx); if (done) *done->address = done->value; }
    return 1;
}
/* the check (VRW_SCENE_DIAG): the slot (through SCENE) against the same frame drawn straight */
static void scene_compare(const uint32_t *slot, unsigned pitch){
    const uint32_t *chk = (const uint32_t *)(const void *)SC.check_mem.base;
    uint32_t diff = 0;
    for (uint32_t y = 0; y < SCENE_H; y++) {
        const uint32_t *a = slot + (size_t)y * pitch, *b = chk + (size_t)y * SCENE_W;
        if (!memcmp(a, b, SCENE_W * 4u)) continue;
        for (uint32_t x = 0; x < SCENE_W; x++) if (a[x] != b[x]) {
            if (!diff && !SC.diff_frames) { SC.first_x = x; SC.first_y = y; SC.first_slot = a[x]; SC.first_check = b[x]; }
            diff++;
        }
    }
    SC.checks++; SC.last_diff = diff; SC.diff_px += diff; if (diff) SC.diff_frames++;
}

/* vrw29 diagnostic: the effect self-tests, one per checked frame in turn, through the same pass
 * and replay code as the game's effects, on the frame's picture (in SC.mem after the check), into
 * the check surface; the result compared on the CPU with what the test must give:
 *   0 LUT_RGB identity       = the picture
 *   1 LUT_RGB 255 - x        = each colour channel inverted, alpha kept
 *   2 LUT_CHANNEL green      = table[g] with table[i] = (i, 255 - i, i / 2, 255 - i)
 *   3 CONST k (0.5, 0.25, 1, 1) = r / 2, g / 4 (one step of rounding allowed), b, a
 *   4 effect target 3, 480 x 272: the picture point-sampled into it (texel 2i + 1, 2j + 1), then
 *     back onto the full size = the picture at (2 (x / 2) + 1, 2 (y / 2) + 1) */
static uint8_t test_lut(unsigned t, unsigned i, unsigned ch){
    if (t == 0) return (uint8_t)i;
    if (t == 1) return ch == 3u ? 255u : (uint8_t)(255u - i);
    const uint8_t e[4] = { (uint8_t)i, (uint8_t)(255u - i), (uint8_t)(i >> 1), (uint8_t)(255u - i) };
    return e[ch];
}
static uint32_t test_expect(unsigned t, const uint32_t *pic, uint32_t x, uint32_t y){
    if (t == 4u) { x = (x & ~1u) + 1u; y = (y & ~1u) + 1u; if (x >= SCENE_W) x = SCENE_W - 1u; if (y >= SCENE_H) y = SCENE_H - 1u; return pic[(size_t)y * SCENE_W + x]; }
    const uint32_t p = pic[(size_t)y * SCENE_W + x];
    const unsigned r = p & 0xFFu, g = p >> 8 & 0xFFu, b = p >> 16 & 0xFFu, a = p >> 24;
    if (t <= 1u) return (uint32_t)test_lut(t, r, 0) | (uint32_t)test_lut(t, g, 1) << 8 | (uint32_t)test_lut(t, b, 2) << 16 | (uint32_t)(t == 0u ? a : a) << 24;
    if (t == 2u) return (uint32_t)test_lut(2, g, 0) | (uint32_t)test_lut(2, g, 1) << 8 | (uint32_t)test_lut(2, g, 2) << 16 | (uint32_t)test_lut(2, g, 3) << 24;
    return (uint32_t)((r + 1u) / 2u) | (uint32_t)((g + 2u) / 4u) << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;   /* 3: nearest, the GPU may round either way */
}
static void fx_test(SceGxmContext *ctx){
    if (!SC.check_ready || !SC.tfx) return;
    const unsigned t = (unsigned)(SC.checks % FX_TESTS);
    vrw_fx_param *fx = SC.tfx;
    memset(fx, 0, 2u * sizeof *fx);
    for (unsigned i = 0; i < 256u; i++) for (unsigned ch = 0; ch < 4u; ch++) fx[0].lut[i][ch] = test_lut(t < 3u ? t : 0u, i, ch);
    for (unsigned i = 0; i < 4u; i++) { fx[0].k[i] = 1.0f; fx[1].k[i] = 1.0f; }
    if (t == 2u) fx[0].sel[1] = 1.0f;
    if (t == 3u) { fx[0].k[0] = 0.5f; fx[0].k[1] = 0.25f; }
    fx[0].filter = fx[1].filter = VRW_FILTER_NEAREST; fx[0].addr_u = fx[0].addr_v = fx[1].addr_u = fx[1].addr_v = VRW_ADDR_CLAMP;
    vrw_cmd c[2]; memset(c, 0, sizeof c);
    for (unsigned k = 0; k < 2u; k++) {
        c[k].prim = VRW_PRIM_TRIANGLES; c[k].nidx = 6; c[k].textured = 1; c[k].colour_mask = VRW_MASK_ALL;
        c[k].st_func = VRW_CMP_ALWAYS; c[k].st_fail = c[k].st_zfail = c[k].st_pass = VRW_STENCIL_KEEP; c[k].st_mask = c[k].st_wmask = 0xFF;
        c[k].fx_slot = (uint16_t)k;
    }
    c[0].tsrc = VRW_SRC_SCENE; c[0].fx = t == 0u || t == 1u ? VRW_FX_LUT_RGB : t == 2u ? VRW_FX_LUT_CHANNEL : VRW_FX_CONST;
    c[1].tsrc = VRW_SRC_FX0 + VRW_FX_TARGETS_MAX - 1u; c[1].fx = VRW_FX_CONST;   /* the backend's own target (the core gives out the others) */
    vrw_job tj; memset(&tj, 0, sizeof tj);
    tj.cmds = c; tj.ncmds = 1; tj.idx = G.index; tj.fx = fx; tj.clear_flags = 1;
    int ok;
    if (t < 4u) { tj.vtx = SC.quad; ok = pass_draw(ctx, &tj, &SC.check_cs, G.rt, NULL, 0, 1, SCENE_W, SCENE_H, 0, 0, 0, NULL, NULL); }
    else {
        tj.vtx = SC.tquad;   /* into the target: texture corners half a picture texel on */
        ok = fx_target(VRW_FX_TARGETS_MAX - 1u, SCENE_W / 2u, SCENE_H / 2u) && pass_draw(ctx, &tj, &FT[VRW_FX_TARGETS_MAX - 1u].cs, FT[VRW_FX_TARGETS_MAX - 1u].rt, NULL, 0, 1, SCENE_W / 2u, SCENE_H / 2u, 0, 0, 0, NULL, NULL);
        vrw_job tb = tj; tb.cmds = c + 1; tb.vtx = SC.quad;
        ok = ok && pass_draw(ctx, &tb, &SC.check_cs, G.rt, NULL, 0, 1, SCENE_W, SCENE_H, 0, 0, 0, NULL, NULL);
    }
    sceGxmFinish(ctx);
    SC.truns[t]++;
    if (!ok) { SC.tfail[t]++; return; }
    const uint32_t *pic = (const uint32_t *)(const void *)SC.mem.base, *chk = (const uint32_t *)(const void *)SC.check_mem.base;
    uint64_t bad = 0;
    for (uint32_t y = 0; y < SCENE_H; y++) for (uint32_t x = 0; x < SCENE_W; x++) {
        const uint32_t want = test_expect(t, pic, x, y), got = chk[(size_t)y * SCENE_W + x];
        if (want == got) continue;
        uint32_t worst = 0;
        for (unsigned ch = 0; ch < 4u; ch++) { const int d = (int)(want >> 8 * ch & 0xFFu) - (int)(got >> 8 * ch & 0xFFu); const uint32_t ad = (uint32_t)(d < 0 ? -d : d); if (ad > worst) worst = ad; }
        if (worst > SC.tmax[t]) SC.tmax[t] = worst;
        if (t == 3u && worst <= 1u) continue;   /* rounding */
        if (!SC.tbad[t] && !bad) { SC.tfirst[t][0] = x; SC.tfirst[t][1] = y; SC.tfirst[t][2] = got; SC.tfirst[t][3] = want; }
        bad++;
    }
    SC.tbad[t] += bad;
}

/* vrw31: a held frame (vrw_job.hold, core: vrw_fade_frame). First the last frame shown is copied
 * into the picture target (the slot it is in goes on being reused), then the picture target is
 * drawn onto the screen with its colour times hold_k (a grey vertex colour on the copy's quad). */
/* vrw236: the loading screen's icon (vrw_job.h icon_*): its triangles from a ring of 3 vertex blocks (a block is not
 * rewritten while an earlier frame may still read it), the first icon_main opaque, the rest added, clipped to its rectangle */
static vrwb_mem icon_mem; static uint8_t *icon_gpu; static unsigned icon_next; static uint64_t icon_frames, icon_fail;
static void icon_draw(SceGxmContext *ctx, const vrw_job *job){
    if (!icon_gpu) {
        icon_gpu = gpu_memory(&icon_mem, 3u * 4096u + 512u, VRWB_MEM_GPU_READ);
        if (icon_gpu) { uint16_t *ix = (uint16_t *)(void *)(icon_gpu + 3u * 4096u); for (unsigned k = 0; k < 144u; k++) ix[k] = (uint16_t)k; }
    }
    const unsigned n = job->icon_n > 144u ? 144u : job->icon_n, m = job->icon_main > n ? n : job->icon_main;
    const SceGxmTexture *t0 = vrw_gxm_ctex(&job->icon_tex);
    vrw_cmd c; memset(&c, 0, sizeof c); c.textured = 1; c.colour_mask = VRW_MASK_ALL;
    SceGxmFragmentProgram *fo = program(1u, &c, 0);
    c.blend_on = 1; c.src = VRW_BLEND_ONE; c.dst = VRW_BLEND_ONE; c.eq = VRW_EQ_ADD;
    SceGxmFragmentProgram *fa = program(1u, &c, 0);
    if (!icon_gpu || !t0 || !fo || !fa) { icon_fail++; return; }
    vrw_vtx *q = (vrw_vtx *)(void *)(icon_gpu + 4096u * (icon_next++ % 3u));
    memcpy(q, job->icon_v, n * sizeof *q);
    const uint16_t *ix = (const uint16_t *)(const void *)(icon_gpu + 3u * 4096u);
    SceGxmTexture t = *t0;
    sceGxmTextureSetMinFilter(&t, SCE_GXM_TEXTURE_FILTER_LINEAR); sceGxmTextureSetMagFilter(&t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    const unsigned x0 = job->icon_clip[0], y0 = job->icon_clip[1], x1 = job->icon_clip[2], y1 = job->icon_clip[3];
    if (x1 > x0 && y1 > y0) sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, x0, y0, x1 - 1u, y1 - 1u);
    sceGxmSetVertexProgram(ctx, G.vp2);
    sceGxmSetFragmentTexture(ctx, 0, &t);
    sceGxmSetVertexStream(ctx, 0, q);
    if (m >= 3u) { sceGxmSetFragmentProgram(ctx, fo); sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ix, m / 3u * 3u); }
    if (n - m >= 3u) { sceGxmSetFragmentProgram(ctx, fa); sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ix + m, (n - m) / 3u * 3u); }
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    if (++icon_frames % 120u == 1u) fprintf(stderr, "VRW ICON drawn frames=%llu fail=%llu n=%u main=%u\n", (unsigned long long)icon_frames, (unsigned long long)icon_fail, n, m);
}
static void held_frame(SceGxmContext *ctx, const vrw_job *job, const SceGxmColorSurface *screen, SceGxmNotification *done){
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.textured = 1; c.colour_mask = VRW_MASK_ALL;
    SceGxmFragmentProgram *fp = program(1u, &c, 0);   /* textured, no test, no blend */
    if ((job->hold == 2u || !HOLD.ok) && SC.ready && fp) {
        unsigned pitch = 0;
        const uint32_t *src = vrwg_last_shown(&pitch);
        SceGxmTexture t;
        if (src && sceGxmTextureInitLinearStrided(&t, src, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCENE_W, SCENE_H, pitch * 4u) >= 0
            && sceGxmBeginScene(ctx, 0, G.rt, NULL, NULL, NULL, &SC.cs, NULL) >= 0) {
            sceGxmTextureSetMinFilter(&t, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&t, SCE_GXM_TEXTURE_FILTER_POINT);
            scene_state(ctx, SCENE_W * 0.5f, SCENE_H * 0.5f);
            sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, fp);
            sceGxmSetFragmentTexture(ctx, 0, &t);
            sceGxmSetVertexStream(ctx, 0, SC.quad);
            sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
            gt_end_scene(ctx, NULL, SCENE_W, SCENE_H);
            HOLD.ok = 1; HOLD.copies++;
        } else HOLD.copy_fail++;
    }
    vrw_vtx *q = HOLD.quad[HOLD.next++ % 3u];
    const uint8_t g = (uint8_t)(job->hold_k * 255.0f + 0.5f);
    for (unsigned k = 0; k < 4u; k++) { q[k].rgba[0] = q[k].rgba[1] = q[k].rgba[2] = g; q[k].rgba[3] = 255; }
    if (sceGxmBeginScene(ctx, 0, G.rt, NULL, NULL, NULL, screen, NULL) < 0) { *done->address = done->value; HOLD.fail++; return; }
    scene_state(ctx, SCENE_W * 0.5f, SCENE_H * 0.5f);
    if (HOLD.ok && fp) {
        sceGxmSetVertexProgram(ctx, G.vp2); sceGxmSetFragmentProgram(ctx, fp);
        sceGxmSetFragmentTexture(ctx, 0, &SC.tex);
        sceGxmSetVertexStream(ctx, 0, q);
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, G.index, 6);
    } else { static const float black[4] = { 0, 0, 0, 1 }; fill(ctx, black); }
    if (job->icon_n) icon_draw(ctx, job);   /* vrw236 */
    if (gt_end_scene(ctx, done, SCENE_W, SCENE_H) < 0) { sceGxmFinish(ctx); *done->address = done->value; }
    HOLD.frames++;
}
/* vrw51: the frame's screen (960 x 544, A8B8G8R8, `pitch` pixels a row) once the GPU has drawn it,
 * each 2 x 2 averaged, into a 24-bit BMP of 480 x 272 (rows bottom up) */
static uint64_t shots_done, shots_failed;
static void screen_shot(SceGxmContext *ctx, const char *path, const uint32_t *pixels, unsigned pitch){
    sceGxmFinish(ctx);
    FILE *f = fopen(path, "wb");
    if (!f) { shots_failed++; fprintf(stderr, "VRW SHOT failed %s\n", path); return; }
    enum { W = 480, H = 272, ROW = W * 3 };
    uint8_t head[54]; memset(head, 0, sizeof head);
    const uint32_t size = 54u + (uint32_t)ROW * H, v[] = { size, 0, 54, 40, W, H };
    head[0] = 'B'; head[1] = 'M';
    for (unsigned i = 0; i < 6; i++) memcpy(head + 2 + 4 * i, &v[i], 4);
    head[26] = 1; head[28] = 24; memcpy(head + 34, &(uint32_t){ (uint32_t)ROW * H }, 4);
    fwrite(head, 1, sizeof head, f);
    static uint8_t row[ROW];
    for (int y = H - 1; y >= 0; y--) {
        const uint32_t *a = pixels + (size_t)(2 * y) * pitch, *b = a + pitch;
        for (unsigned x = 0; x < W; x++) {
            const uint32_t p0 = a[2 * x], p1 = a[2 * x + 1], p2 = b[2 * x], p3 = b[2 * x + 1];
            for (unsigned c = 0; c < 3; c++) {   /* BMP: blue, green, red; ours: red in the low byte */
                const unsigned sh = 8u * (2u - c);
                row[3 * x + c] = (uint8_t)(((p0 >> sh & 255u) + (p1 >> sh & 255u) + (p2 >> sh & 255u) + (p3 >> sh & 255u) + 2u) / 4u);
            }
        }
        fwrite(row, 1, ROW, f);
    }
    fclose(f);
    shots_done++;
    fprintf(stderr, "VRW SHOT %s done=%llu failed=%llu\n", path, (unsigned long long)shots_done, (unsigned long long)shots_failed);
}
void vrw_gxm_render_frame(void){
    const uint64_t at = sceKernelGetProcessTimeWide();
    vrw_job *job = &vrw_current_job;
    job->fence = NULL; job->fence_value = 0;
    if (!G.ready && !G.failed) { G.ready = init(); G.failed = !G.ready; if (G.failed) fprintf(stderr, "VRW RENDER init failed\n"); }
    if (!G.ready) return;
    unsigned pitch = 0; SceGxmNotification *done = NULL;
    uint32_t *pixels = vrwp_target(&pitch, &done);
    const uint64_t claimed = sceKernelGetProcessTimeWide(); vrw_ab_add(VRW_AB_CLAIM, claimed - at);
    if (!pixels || !done) { no_target++; return; }
    SceGxmContext *ctx = vrwp_context();
    fx_release_tick(ctx, job);   /* vrw231 (B39) */
    LBV.ok = 0;   /* vrw233: the corner view, made once the target exists (lbv_view below, before the readers) */
    if (job->lbv_k) { LBV.k = job->lbv_k - 1u; LBV.frames++; }
    if (job->hold) {   /* vrw31: a held frame, not the game's draws */
        SceGxmColorSurface hs;
        if (sceGxmColorSurfaceInit(&hs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, pitch, pixels) < 0) { *done->address = done->value; vrwp_target_done(); return; }
        held_frame(ctx, job, &hs, done);
        job->fence = (volatile uint32_t *)done->address; job->fence_value = done->value;
        vrwp_target_done();
        frames++;
        return;
    }
    /* vrw20b: every 15th frame the GPU's own time of the frame: the GPU drained first, the frame
     * waited for after its end */
    /* glare: the frame's visibility counter block (zeroed by the core), set outside any scene */
    VIS.on = 0;
    if (job->vis) { if (sceGxmSetVisibilityBuffer(ctx, job->vis, VRW_VIS_STRIDE) >= 0) { VIS.on = 1; VIS.frames++; } else VIS.set_fail++; }
    const int gpu_sample = 0;   /* vrw22: off (it waits for the GPU); vrw20b measured it */
    if (gpu_sample) sceGxmFinish(ctx);
    const uint64_t gpu_at = sceKernelGetProcessTimeWide();
    SceGxmColorSurface cs;
    if (sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, pitch, pixels) < 0) { *done->address = done->value; vrwp_target_done(); return; }
    uint64_t replay_us = 0;
    if (job->npasses && job->passes && SC.ready) { passes_draw(ctx, job, &cs, done, &replay_us); target_read(ctx, job); lbc_compare(ctx, job); lbh_compare(ctx, job); }   /* vrw29: effects; vrw50: a read-back; vrw233 */
    else if (job->npasses && job->passes) {   /* no picture target: the picture alone, straight; the effects dropped */
        pass_fail++;
        if (!pass_draw(ctx, job, &cs, G.rt, &G.ds, 0, job->passes[0].first_cmd, SCENE_W, SCENE_H, 0, 0, !(job->clear_flags & 1u), done, &replay_us)) { *done->address = done->value; vrwp_target_done(); return; }
    } else if (VRW_SCENE_DIAG && SC.check_ready) {
        /* through SCENE; every SCENE_CHECK_EVERY-th frame timed (the GPU drained before, waited for
         * after) and checked against the same frame drawn straight */
        const int check = SC.frames++ % SCENE_CHECK_EVERY == SCENE_CHECK_EVERY - 1u;
        if (check) sceGxmFinish(ctx);
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        const int ok = scene_draw(ctx, job, &SC.cs, NULL, &replay_us) && picture_copy(ctx, &cs, done);
        if (!ok) { sceGxmFinish(ctx); *done->address = done->value; vrwp_target_done(); return; }
        if (check) {
            sceGxmFinish(ctx);
            const uint64_t t1 = sceKernelGetProcessTimeWide();
            if (scene_draw(ctx, job, &SC.check_cs, NULL, NULL)) {
                sceGxmFinish(ctx);
                const uint64_t t2 = sceKernelGetProcessTimeWide();
                SC.via_us += t1 - t0; SC.direct_us += t2 - t1;
                scene_compare(pixels, pitch);
                fx_test(ctx);   /* vrw29: one effect self-test (the picture target still holds this frame) */
            } else SC.check_fail++;
        }
    } else if (!scene_draw(ctx, job, &cs, done, &replay_us)) { *done->address = done->value; vrwp_target_done(); return; }
    /* vrw28: REPLAY is the replay alone, END the rest of the issue (scene starts, the black, ends;
     * before vrw28 the scene start and the black counted in REPLAY: microseconds) */
    vrw_ab_add(VRW_AB_REPLAY, replay_us);
    vrw_ab_add(VRW_AB_END, sceKernelGetProcessTimeWide() - claimed - replay_us);
    if (gpu_sample) { sceGxmFinish(ctx); vrw_ab_add(VRW_AB_GPU, sceKernelGetProcessTimeWide() - gpu_at); vrw_ab_add(VRW_AB_GPUN, 1); }
    if (job->shot_path[0]) screen_shot(ctx, job->shot_path, pixels, pitch);   /* vrw51 */
    job->fence = (volatile uint32_t *)done->address; job->fence_value = done->value;
    vrwp_target_done();
    frames++; frame_us += sceKernelGetProcessTimeWide() - at;
    { const uint64_t d = sceKernelGetProcessTimeWide() - at; if (pw_timed) { PW.tframes++; PW.ttask_us += d; } else { PW.frames++; PW.task_us += d; } pw_timed = 0; pw_answer(job); }   /* vrw134 */
}

void vrwb_report(void){
    fprintf(stderr, "VRW RENDER frames=%llu task_ms_avg=%.3f no_target=%llu no_clear=%llu no_uniform=%llu draws=%llu draws3d=%llu programs=%u program_fail=%llu program_full=%llu ready=%d\n",
            (unsigned long long)frames, frames ? frame_us / 1000.0 / frames : 0.0, (unsigned long long)no_target, (unsigned long long)no_clear,
            (unsigned long long)no_uniform, (unsigned long long)draws, (unsigned long long)draws3d, G.nprog, (unsigned long long)program_fail, (unsigned long long)program_full, G.ready);
    fprintf(stderr, "VRW RENDER2 projected_ok=%d proj_drawn=%llu proj_lost=%llu env_ok=%d env_drawn=%llu env_lost=%llu\n", G.proj_ok, (unsigned long long)proj_drawn,
            (unsigned long long)proj_lost, G.env_ok, (unsigned long long)env_drawn, (unsigned long long)env_lost);
    fprintf(stderr, "VRW RENDER4 spot_ok=%d spot_drawn=%llu spot_lost=%llu spot_shadowed=%llu spot_clipped=%llu lit_spot_ok=%d merged=%llu merged_lost=%llu unlit_spot_ok=%d merged_unlit=%llu\n", G.spot_ok, (unsigned long long)spot_drawn,
            (unsigned long long)spot_lost, (unsigned long long)spot_shadowed, (unsigned long long)spot_clipped,
            G.lspot_ok, (unsigned long long)spot_merged, (unsigned long long)spot_merged_lost, G.uspot_ok, (unsigned long long)spot_merged_unlit);
    fprintf(stderr, "VRW RENDER3 light_view_ok=%d cast_drawn=%llu cast_lost=%llu shadowed_ok=%d proj_shadowed=%llu proj_shadow_lost=%llu\n", G.cast_ok,
            (unsigned long long)cast_drawn, (unsigned long long)cast_lost, G.proj_sh_ok, (unsigned long long)proj_shadowed, (unsigned long long)proj_shadow_lost);
    {   /* vrw193: per report: skinned draws a frame by kind, 8-bone / 4-bone program, and their indices a frame; the skinned draws
         * by weight slots in use (0 unknown = 8) */
        const double f = frames > Q4.frames0 ? (double)(frames - Q4.frames0) : 1.0;
        static const char *const kn[Q4_N] = { "unlit", "lit", "lit_spot", "spot_recv", "env", "proj" };
        char line[640]; unsigned n = 0;
        n += (unsigned)snprintf(line + n, sizeof line - n, "VRW SKINV on=%d ok=%d old=%d frames=%llu", Q4.on, Q4.ok, Q4.old, (unsigned long long)(frames - Q4.frames0));
        for (unsigned k = 0; k < Q4_N && n < sizeof line - 80u; k++)
            n += (unsigned)snprintf(line + n, sizeof line - n, " %s=%.1f/%.1f idx=%.0f/%.0f", kn[k], (double)Q4.draws[k][0] / f, (double)Q4.draws[k][1] / f,
                                    (double)Q4.idx[k][0] / f, (double)Q4.idx[k][1] / f);
        if (n < sizeof line - 80u) n += (unsigned)snprintf(line + n, sizeof line - n, " | wslots/f");
        for (unsigned k = 0; k < 9u && n < sizeof line - 16u; k++) n += (unsigned)snprintf(line + n, sizeof line - n, " %u:%.1f", k, (double)Q4.ws[k] / f);
        fprintf(stderr, "%s\n", line);
        memset(Q4.draws, 0, sizeof Q4.draws); memset(Q4.idx, 0, sizeof Q4.idx); memset(Q4.ws, 0, sizeof Q4.ws); Q4.frames0 = frames;
    }
    fprintf(stderr, "VRW VISGPU frames=%llu set_fail=%llu draws=%llu lost=%llu\n", (unsigned long long)VIS.frames, (unsigned long long)VIS.set_fail,
            (unsigned long long)VIS.draws, (unsigned long long)VIS.lost);
    inv_report();   /* vrw206 */
    /* VRW_SCENE_DIAG: frames through SCENE; checks, pixels that differed (all checks, the last
     * one), the first differing pixel (slot / straight); the GPU ms of a checked frame both ways */
    if (VRW_SCENE_DIAG)
        fprintf(stderr, "VRW SCENE ready=%d frames=%llu checks=%llu check_fail=%llu diff_frames=%llu diff_px=%llu last_diff=%u first=%u,%u slot=%08X straight=%08X via_ms=%.3f direct_ms=%.3f\n",
                SC.ready, (unsigned long long)SC.frames, (unsigned long long)SC.checks, (unsigned long long)SC.check_fail,
                (unsigned long long)SC.diff_frames, (unsigned long long)SC.diff_px, SC.last_diff, SC.first_x, SC.first_y, SC.first_slot, SC.first_check,
                SC.checks ? SC.via_us / 1000.0 / (double)SC.checks : 0.0, SC.checks ? SC.direct_us / 1000.0 / (double)SC.checks : 0.0);
    if (VRW_SCENE_DIAG)
        for (unsigned t = 0; t < FX_TESTS; t++)
            fprintf(stderr, "VRW FXTEST %u runs=%llu fail=%llu bad_px=%llu max_diff=%u first=%u,%u got=%08X want=%08X\n", t,
                    (unsigned long long)SC.truns[t], (unsigned long long)SC.tfail[t], (unsigned long long)SC.tbad[t], SC.tmax[t],
                    SC.tfirst[t][0], SC.tfirst[t][1], SC.tfirst[t][2], SC.tfirst[t][3]);
    vrw_gxm_keep_report(); sched_report();
    fprintf(stderr, "VRW HOLD frames=%llu copies=%llu copy_fail=%llu fail=%llu\n", (unsigned long long)HOLD.frames, (unsigned long long)HOLD.copies,
            (unsigned long long)HOLD.copy_fail, (unsigned long long)HOLD.fail);
    fprintf(stderr, "VRW PASSES frames=%llu drawn=%llu fail=%llu picture_copies=%llu fx_draws=%llu fx_no_target=%llu fx_clamped=%llu fog_slice_draws=%llu fogsoft_frames=%llu fogsoft_draws=%llu fogsoft_unready=%llu depth_maps=%llu depth_map_ready=%d\n",
            (unsigned long long)pass_frames, (unsigned long long)passes_drawn, (unsigned long long)pass_fail, (unsigned long long)picture_copies,
            (unsigned long long)fx_draws, (unsigned long long)fx_no_target, (unsigned long long)fx_clamped, (unsigned long long)fog_slice_draws,
            (unsigned long long)SF.frames, (unsigned long long)SF.draws, (unsigned long long)SF.unready, (unsigned long long)SF.passes, DP.ready);
}
