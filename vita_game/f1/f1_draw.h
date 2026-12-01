/* F1 native scene renderer: materials, lighting and shader selection (stage E4).
 *
 * For every item of every pass (f1_pass.h) and every mesh of its model, F1
 * produces the draw state the GXM backend (E5) consumes: the shader variant,
 * the fixed-function state (blend, alpha test, depth, cull), the texture and
 * its sampler, the material colours and light set (f1_scene.h) and the uv
 * matrix. Nothing here knows the GE or a guest address; the backend maps the
 * enums below to GXM.
 *
 * Rules (each checked on the PC stand, f1/host/f1h_e4.inc, against the state
 * of every recorded reference draw; the game code they replace is named so
 * the semantics can be traced, they are F1's own rules):
 * - pass state (f1_pass.flags F1_PASSF_ALPHA): the opaque walks and the world
 *   sectors draw without blending and with the alpha test "alpha > 0x80";
 *   the late walks (vertex alpha on, 0887FF4C ...) blend src-alpha /
 *   inverse src-alpha with "alpha > 0". Depth test on (the GE's reversed
 *   GEQUAL is the backend's LEQUAL), depth write on.
 * - cull: world sectors cull back faces; objects by their render class:
 *   cull none (088E0B3C), cull back (088E0A94), the default pipe (089487AC)
 *   leaves the pass's cull off.
 * - the transparent list (088E1034 / 088E0D2C / the 7 list renderers
 *   089F5424[0..6] = 088E1448 .. 088E16A8): depth write off; per entry its
 *   cull flag (+0xC: none, else back) and its render mode (+0x10):
 *     0, 1  src-alpha / inverse src-alpha
 *     2     additive: src-alpha / one
 *     3     subtractive: dst - src x alpha (reverse subtract, 0897F17C(4,2))
 *     4     one / zero (blend unit on, replaces), cull back
 *     5     additive with alpha, set directly on the GE (FIX white dst)
 *     6     two passes: (a) depth only: colour kept (FIX 0 / FIX white),
 *           depth write on; (b) constant alpha a = entry +0: FIX a / FIX
 *           255-a, depth write off, alpha test "alpha >= 0x80" (entry +4 kind
 *           4: always)
 *   after the list the blend is src-alpha / inverse src-alpha again.
 * - texture: the material's (f1_material_state.texture), modulate, RGBA;
 *   world sectors of the interior scene (0887FC84): replace (the vertex and
 *   material colour unused; the torch section lights them);
 *   sampler from the asset texture's filter / addressing words (RW: 1 nearest,
 *   2 linear, 3..6 mip modes; addressing 1 wrap, 2 mirror, 3 clamp).
 * - uv matrix: atomics with UV animation (088DFA74 runs the material's uv
 *   animation before each draw) or a MatFX uv transform use the material's
 *   texture matrix (2x3, the adapter copies the result of the animation);
 *   else the identity.
 * - lighting: the instance's light set and material state (f1_scene.h, E2);
 *   lit vertex colour (the shader's job, reference: f1_draw_eval below) =
 *   clamp(emissive + world ambient x ambient material + sum over lamps of
 *   attenuation x spot x max(N.L, 0) x lamp colour x diffuse material),
 *   world ambient = white and ambient material = vertex colour for prelit
 *   geometry (the world ambient is already in the emissive term), else
 *   black; attenuation 1 / (c + l d + q d^2), directions normalised (the
 *   look compared with the PSP: ngx's light shader); alpha = the
 *   material's (unlit: colour alpha; lit: ambient-light alpha) times the
 *   vertex alpha when the vertex colour drives the ambient.
 * - fog per draw: the pass's fog enable and the view's planes (E3, E2).
 *
 * Truly opaque materials (the flashlight lever, design section 5): at load F1
 * scans every texel of a material's texture (P8 through the palette entries
 * the texels use). A draw is "opaque" when its blend is off and the texture's
 * lowest used alpha passes the alpha test (> 0x80), or its blend is src-alpha
 * and every used alpha is 255 with material alpha 255 and no vertex alpha.
 * Such a draw can go to the GPU without discard and without blending: same
 * picture by construction, and the GPU drops hidden fragments before the
 * shader. */
#ifndef F1_DRAW_H
#define F1_DRAW_H
#include "f1_pass.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================ shader variants */
/* key = vertex source | lighting << 2 | flags << 4 */
enum { F1_VX_STATIC = 0, F1_VX_SKIN_GPU = 1, F1_VX_SKIN_CPU = 2, F1_VX_MORPH = 3 };   /* morph: 089487AC delta-morph faces */
enum { F1_LM_UNLIT = 0, F1_LM_LIT = 1, F1_LM_PRELIT = 2, F1_LM_PRELIT_LIT = 3 };
enum {
    F1_VF_TEXTURE = 1u << 0,     /* textured (modulate, RGBA) */
    F1_VF_UVXFORM = 1u << 1,     /* uv x texture matrix (uv animation / MatFX uv transform) */
    F1_VF_ENV = 1u << 2,         /* reserved (E4: MatFX env folded in the key; since E5 the layer is its own draw, f1_draw.layer) */
    F1_VF_DUAL = 1u << 3,        /* reserved (as F1_VF_ENV) */
    F1_VF_FOG = 1u << 4,
    F1_VF_ATEST = 1u << 5,       /* discard by alpha (off for opaque draws) */
    F1_VF_VALPHA = 1u << 6,      /* vertex colour carries alpha */
    F1_VF_REPLACE = 1u << 7      /* texture replaces the colour (interior world sectors) */
};
#define F1_VARIANT(vx, lm, f) ((uint16_t)((vx) | (lm) << 2 | (f) << 4))
#define F1_VARIANT_VX(k) ((k) & 3u)
#define F1_VARIANT_LM(k) ((k) >> 2 & 3u)
#define F1_VARIANT_FLAGS(k) ((k) >> 4)
/* the variants the recorded data uses (every key the host test met; E5
 * compiles exactly these with psp2cgc). f1_variant_known() = in the table. */
extern const uint16_t f1_variant_table[];
extern const unsigned f1_variant_count;
int f1_variant_known(uint16_t key);
/* "skin_gpu.lit.tex.fog.atest" ...; returns buf */
const char *f1_variant_name(uint16_t key, char *buf, unsigned cap);

/* ============================================================ fixed function */
enum { F1_BL_OFF, F1_BL_ALPHA, F1_BL_ADD, F1_BL_SUB, F1_BL_ONE_ZERO, F1_BL_KEEP, F1_BL_CONST, F1_BL_COUNT };
enum { F1_AT_OFF = 0, F1_AT_GREATER = 1, F1_AT_GEQUAL = 2 };
enum { F1_CULL_NONE = 0, F1_CULL_BACK = 1 };
enum { F1_FILTER_NEAREST = 0, F1_FILTER_LINEAR = 1 };
enum { F1_WRAP_REPEAT = 0, F1_WRAP_CLAMP = 1, F1_WRAP_MIRROR = 2 };

typedef struct {
    uint32_t item;               /* pass item (f1_passes.item) */
    int32_t inst;                /* f1_scene instance, -1: world sector */
    uint16_t mesh, variant;      /* mesh of the model; F1_VARIANT key */
    uint16_t lset, pass;         /* f1_scene light set (objects); pass index */
    uint32_t mat;                /* f1_scene.mat index (objects), ~0 sectors (world material) */
    uint8_t blend, const_alpha, atest, aref;
    uint8_t zwrite, cull, fog, subpass;          /* subpass: 0, or 1 for the second pass of a two-pass entry */
    uint8_t opaque, filter, wrap_u, wrap_v;      /* opaque: can drop discard and blending (see above) */
    uint8_t replace;                             /* texture function: 0 modulate, 1 replace */
    uint8_t layer;                               /* 1: the MatFX second layer of the mesh (E5, see f1_draws_build) */
    uint8_t refuse;                              /* F1_REFUSE_*: the object is not F1's this frame (device: old path, reason logged) */
    uint8_t pad;
    const f1_texture *tex; uint32_t tex_id;      /* NULL: untextured or a runtime texture (tex_id) */
    float uv[6];                                 /* uv' = (u v 1) x [uv0 uv1; uv2 uv3; uv4 uv5] */
} f1_draw;

/* ================================================================== input */
/* per pass object, what the adapter reads besides f1_pass_object */
enum { F1_DRAWOBJ_UVANIM = 1, F1_DRAWOBJ_MORPH = 2 };
typedef struct {
    uint8_t list_mode;           /* transparent list entry +0x10 (0..6) */
    uint8_t list_alpha;          /* entry +0 (mode 6) */
    uint8_t list_kind4;          /* entry +4 low half == 4 (mode 6: no alpha test) */
    uint8_t flags;               /* F1_DRAWOBJ_* */
    const float *uv;             /* per mesh 6 floats (the material's animated texture matrix), NULL identity */
    const float *uv2;            /* per mesh 6 floats: the MatFX dual layer's texture matrix, NULL identity */
} f1_draw_object;
/* why an object's draws are not F1's (device: the old path draws it, the reason is logged) */
enum { F1_REFUSE_NONE = 0, F1_REFUSE_MATFX_TWO_PASS = 1, F1_REFUSE_MATFX_TEXTURE = 2, F1_REFUSE_MATFX_BLEND = 3, F1_REFUSE_COUNT };
/* a visible world sector: its model and per mesh the texture of its world
 * material (the adapter resolves the world's texture dictionary once) */
typedef struct { const f1_model *model; const f1_texture *const *tex; } f1_draw_sector;
typedef struct {
    const f1_scene *scene; const f1_passes *passes;
    const f1_pass_object *obj; const f1_draw_object *dobj; uint32_t nobj;
    const f1_draw_sector *const *sector;   /* per camera (0 main 1 lamp 2 plain): the camera's sector list order */
    const uint32_t *nsector;
} f1_draw_input;

typedef struct {
    f1_draw *draw; uint32_t ndraw, cap;
    uint32_t overflow;
    uint32_t opaque;             /* draws marked opaque */
    uint32_t layers;             /* MatFX layer draws */
    uint32_t refused[F1_REFUSE_COUNT];   /* draws per refusal reason */
    f1_alloc a;
} f1_draws;
int f1_draws_init(f1_draws *d, const f1_alloc *a, uint32_t cap);
void f1_draws_free(f1_draws *d);
/* every non-placeholder pass's items -> draws, in pass and item order (a
 * two-pass list entry gives two draws per mesh); F1_SCENE_OK / OVERFLOW.
 * MatFX second layer (E5; rule checked on every recorded layer draw): after
 * the object's base draws of a subpass, for each mesh in order whose
 * material has an env or dual effect, one more draw of the same stream:
 * blend additive (src alpha / one; subtractive when the base draw is), depth
 * write off, the base's alpha test, cull and fog, the layer texture
 * (f1_material_state.fx_texture: env texture / dual texture) with its
 * sampler; env reads the stream uv as is, dual through its own texture
 * matrix (f1_draw_object.uv2). Not modelled: MatFX objects in a two-pass
 * list entry (the game draws the layer inside both halves): refused. */
int f1_draws_build(f1_draws *d, const f1_draw_input *in);
/* E5d: the draw of mesh m of world sector sm in pass p (the sector branch of
 * f1_draws_build; the device's sector drawing calls it per program kind). x: item and
 * pass already set (zeroed otherwise); tex: the mesh's texture, NULL untextured. */
void f1_draw_sector_mesh(const f1_pass *p, const f1_model *sm, uint32_t m, const f1_texture *tex, f1_draw *x);

/* ======================================================== material analysis */
/* at load: the texture's alpha over the texels it has (P8: through the used
 * palette entries) */
typedef struct { uint8_t min_alpha, max_alpha, all_opaque, pad; } f1_tex_alpha;
void f1_texture_alpha(const f1_texture *t, f1_tex_alpha *out);
/* the opaque rule for one draw state (texture alpha from f1_texture_alpha) */
/* vertex_alpha_min: the mesh's lowest vertex colour alpha when the colour reaches the
 * fragment (255 when the texture replaces the colour or there are no colours) */
int f1_draw_is_opaque(const f1_draw *d, const f1_tex_alpha *ta, uint32_t material_rgba, unsigned vertex_alpha_min);

/* ===================================================== lighting (reference) */
/* The vertex colour the shader computes (E5 implements it in Cg; this is the
 * reference the host test checks against the recorded GE state). Inputs in
 * the view origin's space; colour bytes RGBA. */
typedef struct {
    float emissive[3], ambient_light[4], ambient[4], diffuse[4];
    uint8_t vertex_ambient, nlamp, pad[2];      /* vertex colour drives the ambient material */
    f1_lamp lamp[F1_LIGHT_GPU];
} f1_light_eval;
void f1_light_eval_from(f1_light_eval *e, const f1_scene *s, const f1_instance *x, const f1_material_state *m, const f1_light_set *ls, const float *origin);
/* pos, normal in the space of the lamps (origin-relative world) */
void f1_light_vertex(const f1_light_eval *e, const float *pos, const float *normal, const float *vcolour, float out[4]);

#ifdef __cplusplus
}
#endif
#endif
