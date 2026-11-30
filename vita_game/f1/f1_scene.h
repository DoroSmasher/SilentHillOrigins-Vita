/* F1 native scene renderer: the per-frame scene snapshot (stage E2).
 *
 * Once per frame the platform adapter reads what the game's scene objects
 * hold (cameras, atomics, frames, lights, materials, sectors) into the input
 * rows below; f1_scene_build turns them into the snapshot the rest of F1
 * works from: views (origin, view, projection, viewport, fog), instances
 * (model, world matrix relative to the view origin, skin palette, light set,
 * per-mesh material state), the frame's lights and the visible sectors. The
 * core never sees a game address: identities are opaque ids the adapter
 * hands in, models and textures are F1 assets (f1_asset.h).
 *
 * Semantics (what the game's renderer computes, rewritten as F1's own model;
 * every rule is checked on the PC stand against the recorded reference,
 * f1/host/f1h_e2.inc):
 * - view origin: floor of the camera position. Every world-space position
 *   the GPU sees (instance translation, lamp position, eye) is relative to
 *   it, so float precision stays near the camera.
 * - view matrix: the inverse of the camera frame (orthonormalised: forward =
 *   the frame's at, up = its up), eye = position + view offset along right /
 *   up; projection from the view window, offset, near and far (perspective)
 *   or the reciprocal window (parallel). Viewport: the camera raster's
 *   rectangle, in game pixels (the backend applies the resolution scale).
 * - world: the atomic's frame LTM; translation minus the view origin.
 * - skin palette: bone b = unpack x inverse_bind[b] x hierarchy[b] (all
 *   affine, row vectors; unpack only for GPU-skinned native streams) when
 *   the hierarchy matrices are in the space of the atomic's frame; inverse_bind[b] x hierarchy[b] x LTM^-1 when they are in
 *   world space. The instance world is applied after the palette.
 * - lights: per atomic, the world list's (as collected) directional lights and ambient sum
 *   (lights whose flags meet the atomic's light mask), then every light tied
 *   to the atomic's sectors whose radius reaches the atomic's bounding sphere,
 *   each light once, in that order, at most F1_LIGHT_SLOTS. The atomic is lit
 *   when its geometry is lit (geometry flag 0x20) and anything reached it.
 * - material: lit: emissive = ambient coefficient x world ambient, diffuse =
 *   diffuse coefficient, both times the material colour when the geometry
 *   modulates (flag 0x40); unlit: the material colour is the ambient light,
 *   no lamps. Prelit geometry (flag 0x08) takes its ambient from the vertex
 *   colour.
 * - fog: linear from the camera's fog plane to its far plane, colour and on
 *   flag from the world's fog state at the camera begin.
 *
 * Memory: one f1_scene per frame slot, arrays sized once (f1_scene_init),
 * nothing allocated per frame; a full array makes the builder return
 * F1_SCENE_OVERFLOW with the counter set (the device falls back for that
 * frame and logs the reason). Plain C: NEON on the Vita is a later change of
 * the matrix helpers only. */
#ifndef F1_SCENE_H
#define F1_SCENE_H
#include "f1_asset.h"

#ifdef __cplusplus
extern "C" {
#endif

#define F1_LIGHT_SLOTS 8u          /* lights considered per atomic (game: its slot table) */
#define F1_LIGHT_GPU 4u            /* lights the current look uses per draw (first 4 in game order) */

/* ===================================================================== input */
/* What the adapter reads, once per frame. On the Vita the adapter is
 * f1_rw_adapter.c (stage E3+, the only F1 file that knows guest layouts); on
 * the PC the stand fills the same rows from the recording (.shrec).
 *
 * Adapter interface (design; no device code yet):
 *   f1_adapter_frame_begin(f1_scene_input *in)
 *     engine +0 camera / +4 world; world fog 08D8B430/08D8B434; world light
 *     list (world +60, light +52 links) -> in->light.
 *   per camera begin (08980444 today; F1's own pass list from E3):
 *     RwCamera +0x14 projection, +0x68 view window, +0x78 view offset,
 *     +0x80/+0x84 near/far, +0x88 fog plane, +0x60 raster (+12/+16 size,
 *     +28/+30 sub-raster offset), frame +0x50 LTM, fog colour 08D8B434 (RW
 *     packed A<<24|R<<16|G<<8|B, converted to RGBA bytes) -> f1_in_camera.
 *   per atomic the walk reaches (E3 replaces 08965B9C/0887FC84 and reads the
 *   same objects): atomic +4 frame (LTM +0x50), +0x2C world sphere, +0x18
 *   geometry (+8 flags; model by the content hash of its resource vertex
 *   stream, memoised per geometry + revision, f1_model.content), +0x62 light
 *   mask, +100 sector ties -> each sector +64 light ties -> f1_in_light
 *   (once per frame, referenced by index from sector_lights); the world
 *   list (world +60) as it is when the atomic is collected -> world_lights
 *   (the game changes it between passes: 08846984 adds/removes lights);
 *   skin: atomic + *08CF8084 hierarchy (+0 flags, +8 matrices) -> bones;
 *   per mesh the material: +0 texture (-> f1_texture by name + dictionary,
 *   resolved once per texture object), +4 colour, +12/+16/+20 coefficients.
 *   frames: the clump's frame list (frame +0x10 modelling matrix, parent
 *   links, the dirty list) -> f1_frame_tree; F1 computes the LTMs (and,
 *   until F4 is native, writes them back to frame +0x50; marked "remove").
 *   runtime streams: a mesh whose vertex bytes the game rewrites (effects,
 *   colour fades) is flagged by the adapter from the write generation of
 *   its stream (F1_MAT_RUNTIME_STREAM) until F2 owns those streams.
 * Nothing in the input points into guest memory: matrices and colours are
 * copied (bones into in->bones). */
enum { F1_PROJ_PERSPECTIVE = 1, F1_PROJ_PARALLEL = 2 };
typedef struct {
    uint32_t id;                         /* adapter identity (opaque) */
    uint32_t target;                     /* render target identity (opaque) */
    uint8_t projection;                  /* F1_PROJ_* */
    uint8_t fog_on;
    uint16_t raster_w, raster_h;
    int16_t raster_x, raster_y;          /* sub-raster offset in its root */
    float ltm[16];                       /* camera frame LTM: right, up, at, pos rows (w ignored) */
    float view_window[2], view_offset[2], near_, far_;
    float fog_start, fog_end;            /* camera fog plane, far plane */
    uint32_t fog_rgba;                   /* RGBA bytes, R in the low byte */
} f1_in_camera;

enum { F1_LIGHT_DIRECTIONAL = 1, F1_LIGHT_AMBIENT = 2, F1_LIGHT_POINT = 0x80, F1_LIGHT_SPOT = 0x81, F1_LIGHT_SOFTSPOT = 0x82 };
typedef struct {
    uint32_t id;
    uint8_t type, flags, pad[2];         /* F1_LIGHT_*, light flags (masked by the atomic) */
    float radius, colour[4], cone;       /* cone: cosine as the game stores it (negative) */
    float pos[3], at[3];                 /* frame LTM position and at row */
    float exponent, att[3];              /* soft spot exponent, attenuation (constant, linear, quadratic) */
} f1_in_light;

enum { F1_MAT_RUNTIME_STREAM = 1, F1_MAT_RUNTIME_COLOUR = 2 };
typedef struct {
    uint32_t rgba;                       /* runtime material colour */
    float ambient, specular, diffuse;
    const f1_texture *texture;           /* NULL: untextured or not an archive texture */
    uint32_t texture_id;                 /* adapter identity of the bound texture (render targets ...) */
    uint8_t flags;                       /* F1_MAT_RUNTIME_* */
    const f1_texture *fx_texture;        /* MatFX layer texture (env: the env texture, dual: the second one), NULL none */
} f1_in_material;

typedef struct {
    uint32_t id;                         /* adapter identity of the atomic */
    const f1_model *model;               /* NULL: no F1 model (listed by the caller) */
    uint16_t camera;                     /* index into in->camera */
    uint8_t light_mask;
    uint8_t bones_world;                 /* hierarchy matrices in world space (HAnim flags without 0x4000) */
    uint32_t geometry_flags;
    float ltm[16];                       /* frame LTM (from f1_frame_tree or the game) */
    float sphere[4];                     /* world bounding sphere */
    const float (*bones)[16];            /* skin hierarchy matrices (local space), NULL none */
    uint16_t bone_count;
    uint16_t mesh_count;                 /* = model->mesh_count */
    const f1_in_material *mat;           /* per mesh */
    const uint16_t *world_lights;        /* indices into in->light: the world's list as it was when the atomic was collected */
    uint16_t world_light_count;
    const uint16_t *sector_lights;       /* indices into in->light, in tie order */
    uint16_t sector_light_count;
} f1_in_atomic;

typedef struct {
    const f1_in_camera *camera; uint32_t ncamera;
    const f1_in_light *light; uint32_t nlight;
    const f1_in_atomic *atomic; uint32_t natomic;
} f1_scene_input;

/* ================================================================== snapshot */
typedef struct {
    uint32_t camera_id, target;
    float origin[3];                     /* integer: floor of the camera position */
    float view[12];                      /* 4x3 rows: world (origin-relative) -> view */
    float proj[16];
    int32_t viewport[4];                 /* x, y, w, h in the target, game pixels (the backend scales) */
    int32_t scissor[4];                  /* x0 y0 x1 y1 inclusive */
    float near_, far_;
    uint8_t projection, fog_on, pad[2];
    float fog_colour[3], fog_start, fog_end;
} f1_view;

enum { F1_LAMP_DIRECTIONAL = 0, F1_LAMP_POINT = 1, F1_LAMP_SPOT = 2, F1_LAMP_AMBIENT = 3 };
typedef struct {
    uint32_t light;                      /* index into the input lights */
    uint8_t type, pad[3];                /* F1_LAMP_* */
    float colour[3];
    float pos[3];                        /* world (directional: unused) */
    float dir[3];                        /* direction the light travels (directional, spot) */
    float att[3];                        /* constant, linear, quadratic in world units */
    float cos_cutoff, exponent;
} f1_lamp;

typedef struct {
    uint8_t lit, count, ambient_on, pad;
    float ambient[4];                    /* world ambient sum (clamped to 1), w 1 */
    uint32_t first;                      /* count lamps from scene.lamp[first] */
} f1_light_set;

typedef struct {
    uint32_t rgba;
    float emissive[4];                   /* lit: emissive rgb + ambient-light alpha; unlit: colour */
    float diffuse[4];
    uint8_t lit, vertex_colour, flags, pad;   /* vertex_colour: prelit ambient; flags F1_MAT_RUNTIME_* */
    const f1_texture *texture; uint32_t texture_id;
    const f1_texture *fx_texture;        /* MatFX layer texture (E5) */
} f1_material_state;

typedef struct {
    const f1_model *model;
    uint32_t atomic_id;
    uint16_t view, light_set;
    float world[12];                     /* 4x3, translation relative to the view origin */
    uint32_t palette_first;              /* model->skin.bones entries in scene.palette, ~0 none */
    uint32_t mat_first;                  /* model->mesh_count states in scene.mat */
} f1_instance;

enum { F1_SCENE_OK = 0, F1_SCENE_OVERFLOW = -1, F1_SCENE_BAD = -2 };
typedef struct {
    uint32_t views, instances, lamps, light_sets, palette, materials;   /* capacities */
} f1_scene_caps;
typedef struct {
    f1_scene_caps cap;
    f1_view *view; uint32_t nview;
    f1_instance *inst; uint32_t ninst;
    f1_lamp *lamp; uint32_t nlamp;
    f1_light_set *lset; uint32_t nlset;
    float (*palette)[12]; uint32_t npalette;
    f1_material_state *mat; uint32_t nmat;
    uint32_t overflow;                   /* items dropped this frame */
    uint32_t no_model;                   /* atomics without an F1 model (not instanced) */
    void *block; f1_alloc a;
} f1_scene;

int f1_scene_init(f1_scene *s, const f1_alloc *a, const f1_scene_caps *caps);
void f1_scene_free(f1_scene *s);
/* The whole snapshot of one frame: views for every input camera (same
 * index), then one instance per atomic with a model (instance i of atomic j
 * is reported through inst_of_atomic[j], -1 none; may be NULL). */
int f1_scene_build(f1_scene *s, const f1_scene_input *in, int32_t *inst_of_atomic);

/* the pieces, for the adapter and the stand */
void f1_view_from_camera(f1_view *v, const f1_in_camera *c);
/* affine products, 4x4 row-major RW layout (row vectors; column 3 ignored and set 0,0,0,1) */
void f1_affine_mul(float *d, const float *a, const float *b);
/* inverse of an affine 4x4; 0 when singular */
int f1_affine_inverse(float *d, const float *m);

/* ============================================================== frame tree */
/* The frame hierarchy as F1 keeps it: modelling matrices (4x3 rows) and
 * parent links, nodes stored parents first. f1_frame_tree_update computes
 * every LTM = modelling x parent LTM (root: modelling x root_ltm, identity
 * when NULL). Dirty tracking (only moved subtrees) comes with the adapter. */
typedef struct {
    float model[12];                     /* modelling matrix rows right, up, at, pos */
    float ltm[16];
    int32_t parent;                      /* index of a node before this one, -1 root */
    uint8_t pad[4];
} f1_frame_node_rt;
typedef struct { f1_frame_node_rt *node; uint32_t count; } f1_frame_tree;
/* nodes from an asset clump (bind pose), parents before children; 0 or -1
 * when the clump's frame list is not ordered */
int f1_frame_tree_from_clump(f1_frame_tree *t, f1_frame_node_rt *storage, uint32_t cap, const f1_clump *c);
void f1_frame_tree_update(f1_frame_tree *t, const float *root_ltm);

#ifdef __cplusplus
}
#endif
#endif
