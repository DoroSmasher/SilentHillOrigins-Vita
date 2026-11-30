/* F1 native scene renderer: the GXM mapping (stage E5).
 *
 * What the GXM backend needs for one F1 draw (f1_draw.h), in plain C so the
 * PC stand checks it on every recorded draw:
 * - the fixed-function state: blend info (GXM bakes it into the fragment
 *   program through the shader patcher), colour mask, depth function and
 *   write, cull mode, sampler filters and address modes;
 * - the program keys: one vertex program per vertex key, one fragment
 *   program per fragment key, one patched fragment program per (fragment key,
 *   blend info);
 * - the shader sources (Cg) of both keys;
 * - the uniform block of a draw (layout below) and a C evaluation of exactly
 *   what the vertex and fragment programs compute from it (the stand compares
 *   that with the GE reference: screen position, window depth, lit colour,
 *   fog).
 * The enum values equal the SceGxm ones (psp2/gxm.h); the Vita backend
 * asserts that at compile time. Nothing here includes a Vita header.
 *
 * Mapping rules (f1_draw blend classes; GE semantics kept, alpha channel
 * blended with the colour's factors as the old path does):
 *   OFF, ONE_ZERO  no blend info (the program writes its output)
 *   ALPHA          add, src alpha / one minus src alpha
 *   ADD            add, src alpha / one
 *   SUB            reverse subtract (dst - src x alpha), src alpha / one
 *   KEEP           no blend, colour mask none (depth only)
 *   CONST          (constant 0: as KEEP) as ALPHA; the fragment program outputs the constant alpha
 *                  (list mode 6: FIX a / FIX 255-a; GXM has no constant
 *                  blend factor) after the alpha test of the texel alpha
 * Depth: the GE's reversed test (GEQUAL) on the shared depth buffer, window
 * depth = (zc + zs x z/w) / 65535 with the game's depth range (the old path's
 * convention, the depth buffer is shared in the transitional mode).
 * Cull: back faces of the GE's front face (counter-clockwise) -> CULL_CW in
 * the target's y-down space, as the old path maps it.
 * Alpha test: in the fragment program (discard), function in the key,
 * reference in the uniforms. */
#ifndef F1_GXM_H
#define F1_GXM_H
#include "f1_draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* SceGxm values */
enum { F1G_FUNC_NONE = 0, F1G_FUNC_ADD = 1, F1G_FUNC_SUBTRACT = 2, F1G_FUNC_REVERSE_SUBTRACT = 3 };
enum { F1G_FACTOR_ZERO = 0, F1G_FACTOR_ONE = 1, F1G_FACTOR_SRC_ALPHA = 4, F1G_FACTOR_ONE_MINUS_SRC_ALPHA = 5 };
enum { F1G_MASK_NONE = 0, F1G_MASK_ALL = 15 };
#define F1G_DEPTH_GREATER_EQUAL 0x01800000u
#define F1G_DEPTH_ALWAYS 0x01C00000u
enum { F1G_CULL_NONE = 0, F1G_CULL_CW = 1, F1G_CULL_CCW = 2 };
enum { F1G_FILTER_POINT = 0, F1G_FILTER_LINEAR = 1 };
enum { F1G_ADDR_REPEAT = 0, F1G_ADDR_MIRROR = 1, F1G_ADDR_CLAMP = 2 };
/* SceGxmAttributeFormat */
enum { F1G_ATTR_U8 = 0, F1G_ATTR_S8 = 1, F1G_ATTR_U16 = 2, F1G_ATTR_S16 = 3, F1G_ATTR_U8N = 4, F1G_ATTR_F32 = 9 };

/* blend info classes (the patched fragment programs of a fragment key) */
enum { F1G_BI_NONE, F1G_BI_ALPHA, F1G_BI_ADD, F1G_BI_REVSUB, F1G_BI_DEPTH_ONLY, F1G_BI_COUNT };

typedef struct {
    uint8_t bi;                  /* F1G_BI_* */
    uint8_t blend_on;            /* 0: blend info NULL (or colour mask only) */
    uint8_t color_func, alpha_func, color_src, color_dst, alpha_src, alpha_dst, color_mask;
    uint8_t depth_write, cull, pad;
    uint32_t depth_func;
    uint8_t min_filter, mag_filter, addr_u, addr_v;
    uint8_t textured, replace, fog, discard;   /* discard: 0 none, 1 alpha > ref, 2 alpha >= ref */
    uint8_t aref, const_alpha_on, const_alpha, pad2;
    uint16_t vkey, fkey;
} f1_gxm_state;

/* backend capability: why a draw cannot go to the GXM backend (old path) */
enum { F1G_OK = 0, F1G_REFUSE_SKIN_SOURCE = 1, F1G_REFUSE_MORPH = 2, F1G_REFUSE_RUNTIME_TEXTURE = 3, F1G_REFUSE_BONES = 4,
       F1G_REFUSE_WEIGHTS = 5, F1G_REFUSE_DRAW = 6, F1G_REFUSE_COUNT };
const char *f1_gxm_refuse_name(unsigned code);
/* the state of one draw; F1G_OK or a F1G_REFUSE_* (state still filled) */
int f1_gxm_map(const f1_draw *d, const f1_mesh *m, f1_gxm_state *o);

/* ---- program keys ------------------------------------------------------------ */
/* vertex key: GPU skin | lamps (lit with normals) << 2 | vertex colour drives the
 * ambient << 3 | uv transform << 4 | fog << 5 | textured (uv attribute) << 6 */
#define F1G_VK_SKIN 1u
#define F1G_VK_LAMPS 4u
#define F1G_VK_VCOL 8u
#define F1G_VK_UVX 16u
#define F1G_VK_FOG 32u
#define F1G_VK_TEX 64u
/* fragment key: textured | replace << 1 | fog << 2 | discard (0..2) << 3 | constant alpha << 5 */
#define F1G_FK_TEX 1u
#define F1G_FK_REPLACE 2u
#define F1G_FK_FOG 4u
#define F1G_FK_DISCARD_SHIFT 3
#define F1G_FK_CONST 32u
uint16_t f1_gxm_vkey(const f1_draw *d, const f1_mesh *m);
uint16_t f1_gxm_fkey(const f1_draw *d);
/* every program the recorded data needs (the stand e5 checks each used key is
 * here); the device compiles, registers and patches exactly these at boot */
extern const uint16_t f1_gxm_vkeys[]; extern const unsigned f1_gxm_nvkeys;
extern const uint16_t f1_gxm_fprogs[]; extern const unsigned f1_gxm_nfprogs;   /* fragment key << 8 | F1G_BI_* */
int f1_gxm_vkey_known(uint16_t vkey);
int f1_gxm_fprog_known(uint16_t fkey, unsigned bi);
/* the Cg source of a key (NUL-terminated; returns its length, 0 when cap is too small) */
unsigned f1_gxm_vertex_source(uint16_t vkey, char *buf, unsigned cap);
unsigned f1_gxm_fragment_source(uint16_t fkey, char *buf, unsigned cap);
void f1_gxm_vkey_name(uint16_t vkey, char *buf, unsigned cap);
void f1_gxm_fkey_name(uint16_t fkey, char *buf, unsigned cap);

/* ---- uniforms ------------------------------------------------------------------ */
/* Vertex uniform block, float4 slots (the Cg parameter of each range named):
 *    0- 3 uWorld[4]   instance world rows (r0 r1 r2 t), origin-relative
 *    4- 7 uVP[4]      view x projection rows (clip = wp.x*r0 + wp.y*r1 + wp.z*r2 + r3)
 *    8    uViewZ      view matrix z column (ez = dot(wp, xyz) + w)
 *    9    uScreen     viewport w/2, -h/2, x + w/2, y + h/2 (target pixels, game scale)
 *   10    uTarget     2/target w, 2/target h, zs/65535, zc/65535
 *   11    uScale      position, uv, normal, weight scale of the stream
 *   12    uFog        fog end, 1/(end - start), 0, 0
 *   13-14 uUv[2]      u' = dot(u, v, 1 | uUv[0].xyz), v' = dot(.. | uUv[1].xyz)
 *   15    uEmis       emissive rgb, w: vertex colour drives the ambient (1/0)
 *   16    uAmbL       ambient light rgba
 *   17    uAmb        ambient material rgba (when not the vertex colour)
 *   18    uDif        diffuse material rgba
 *   19-34 uLamp[16]   4 lamps x {pos.xyz type, dir.xyz cos_cutoff, att.xyz exponent, colour.rgb on}
 *   35-58 uBone[24]   8 bone slots x 3 columns (float4(r0[c], r1[c], r2[c], t[c])), slot = weight index
 *   59-60 uWMask[2]   1 for the weights the stream has (GXM pads missing components)
 * Fragment uniform block:
 *    0    uFogCol     fog rgb
 *    1    uAlpha      reference/255 (0..1 in steps), constant alpha, shade, 0
 *                     shade (f1d3): 1 = a REPLACE program multiplies the texel's rgb by the
 *                     lit vertex colour (the dark lamp scene, f1d_view.dark), else 0 */
#define F1G_VU_FLOATS (61 * 4)
#define F1G_FU_FLOATS (2 * 4)
enum { F1G_VU_WORLD = 0, F1G_VU_VP = 4, F1G_VU_VIEWZ = 8, F1G_VU_SCREEN = 9, F1G_VU_TARGET = 10, F1G_VU_SCALE = 11, F1G_VU_FOG = 12,
       F1G_VU_UV = 13, F1G_VU_EMIS = 15, F1G_VU_AMBL = 16, F1G_VU_AMB = 17, F1G_VU_DIF = 18, F1G_VU_LAMP = 19, F1G_VU_BONE = 35, F1G_VU_WMASK = 59 };
/* the game's depth range (sceGuDepthRange of every camera begin; the stand checks
 * every recorded draw has it): near 65535, far 0 is the GE's reversed depth */
#define F1G_DEPTH_NEAR 65535.0f
#define F1G_DEPTH_FAR 0.0f
typedef struct {
    float target_w, target_h;        /* the target's size in game pixels */
    float depth_near, depth_far;     /* the game's depth range (GE units 0..65535) */
} f1_gxm_frame;
/* the uniform blocks of one draw (scene, view of its pass, instance, material, light set) */
int f1_gxm_uniforms(const f1_scene *s, const f1_passes *p, const f1_draw *d, const f1_mesh *m, const f1_model *md,
                    const f1_gxm_frame *fr, const float *sector_rgba, float *vu, float *fu);

/* ---- evaluation (C transliteration of the programs, for the stand) ------------- */
typedef struct { double x, y, z, w; double sx, sy, depth; double col[4]; double fog; double u, v; } f1_gxm_vout;
/* one vertex of the mesh stream (raw bytes, the mesh's attribute table) */
void f1_gxm_eval_vertex(uint16_t vkey, const float *vu, const f1_mesh *m, const uint8_t *vertex, f1_gxm_vout *o);
/* f1d3: the fragment program of key k on one fragment: the interpolated colour, the texel (rgba
 * 0..1, ignored untextured), the fog factor (1 = no fog); out = the colour written before blending */
void f1_gxm_eval_fragment(uint16_t fkey, const float *fu, const double col[4], const double tex[4], double fogf, double out[4]);
/* the GXM attribute format of an F1 attribute type */
unsigned f1_gxm_attr_format(unsigned f1_type);

#ifdef __cplusplus
}
#endif
#endif
