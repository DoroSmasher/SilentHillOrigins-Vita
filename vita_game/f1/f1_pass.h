/* F1 native scene renderer: visibility and the frame's pass list (stage E3).
 *
 * F1 owns the frame's pass structure instead of the game's scene walk. From
 * the snapshot (f1_scene.h: views) and the frame's objects (the atomics the
 * game keeps in its world: group bits, render class, bounding sphere) it
 * produces the pass list: per pass its kind, logical target, viewport, the
 * render states the pass code sets (fog enable, alpha/blend set, stencil) and
 * the draw list (objects and world sectors), with the game's order semantics.
 * Replaced (semantics read from REA, written here as F1's own rules):
 *   0887FC84 main scene (interior), 0887FC08 simple scene, 08880008 fog-mask
 *   scene, 0884641C lamp pass (walk part), 089655D0 collect, 08965B9C group
 *   walk, 089621B8 sector geometry (as an item), 088E0B3C / 088E0A94 /
 *   088E0400 render callbacks (draw now or defer), 088E0E88 / 088E1034 /
 *   088E0F1C / 088E0E9C transparent list and its sort, 08880230 its pass.
 *
 * Rules (each checked on the PC stand, f1/host/f1h_e3.inc, over every recorded frame):
 * - collect (per camera, once per camera frame): an object is a candidate of
 *   a camera when its render flag is on and its world sphere is not outside
 *   the camera frustum (F1 builds the frustum from its own view x projection;
 *   outside = centre farther than the radius behind any plane); the game's
 *   small-object cull (radius / distance under a global threshold) is an input.
 *   Objects come from the visible sectors (camera's sector list, kept in the
 *   adapter's collection rank: sector order, then the sector's tie list).
 * - group walk (mask, mode): for each set bit, lowest first, the candidates in
 *   that group, last collected first (the game's lists are LIFO). Each object
 *   is drawn now or deferred by its render class: DEFER always goes to the
 *   transparent list; CULL_NONE / CULL_BACK go there when the object is
 *   translucent-capable (atomic plugin flag) and a material alpha is not 255,
 *   else they draw now with cull none / back; PIPE draws now. Mode 7 (lamp
 *   walk) draws every object through the default pipe (no deferral).
 * - transparent list: emptied where the game empties it (before the main
 *   opaque walk, at the start of the simple scene, before the fog mask), so
 *   objects deferred before that point are not drawn; drawn last, in its own
 *   pass, sorted far to near by depth = camera at . sphere centre (the camera
 *   frame's at row, world coordinates), equal depths in collection order;
 *   unsorted: last deferred first.
 * - sectors: a scene pass without flag 0x10 draws the geometry of every
 *   visible sector that has polygons, in the camera's sector order, before
 *   the walks of that camera.
 * - pass states: fog on for the world, the first walks and the mirror walk;
 *   off for the late walks (0x22, 0x20, 2), shadow passes, the fog mask; the
 *   transparent pass takes the scene's flag (+0xB0 == 4); the opaque walk 3
 *   and later run with vertex alpha and src-alpha blending (the simple scene
 *   throughout, E4); the interior's world sectors draw texture-replace (E4,
 *   F1_PASSF_REPLACE); the mirror walk
 *   runs under the stencil when the game names a mirror stencil reference.
 * - passes F1 does not own yet are placeholders in their place: the torch
 *   section (E6), glare probe and draw (E7), fog-mask composite (E7), 2D (E7).
 *
 * Write-back until F4 (the game still reads these; each marked "remove at F4"
 * on the device, none implemented here, specification only):
 * - transparent list: the game's own non-atomic entries (088E0D2C kinds 1-4:
 *   effects, particles, custom callbacks, queued by game code into 089F5444
 *   with the per-object link at plugin offset *089F5440 + 0x20) are read by
 *   the adapter at the transparent pass, sorted in by the same depth key
 *   (entry +0x2C), drawn by their owner (F2) at their place; afterwards
 *   089F5444 = 0 (088E1034's end state).
 * - sector ties: atomic +100 / sector +64 tie records stay written by the
 *   host tree (world_scene_native.c) because the game's lighting 0896E3E0
 *   and E2's adapter read them; object stamp +0x60 (camera frame of the last
 *   test) written as the game does.
 * - group lists 08D7B0F0[8], batch cursors 08CF829C..08CF82C8, the scene
 *   flags 08CF8298 (mode | 0x40000000 while a walk runs: read by the object
 *   pipelines) and the high-water marks: written while guest renderers run;
 *   with F1 drawing every object none is read, so they go with E8.
 * Nothing here knows a guest address; the adapter fills the input. */
#ifndef F1_PASS_H
#define F1_PASS_H
#include "f1_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ===================================================================== input */
/* the scene program the game chose this frame (adapter: the caller of 0890D978's branch) */
enum { F1_PROG_NONE = 0, F1_PROG_INTERIOR = 1 /* 0887FC84 */, F1_PROG_SIMPLE = 2 /* 0887FC08 */, F1_PROG_FOG_MASK = 3 /* 08880008 */ };
/* frame flags (adapter: game globals; see f1_pass_input) */
enum {
    F1_FRAME_LAMP_SHADOW = 1u << 0,      /* lamp pass runs (0884641C: lamp object +0x158, shadow size 089EE908) */
    F1_FRAME_LAMP_NO_SECTORS = 1u << 1,  /* the lamp collect skips sector geometry (flags with 0x10) */
    F1_FRAME_TORCH_ON = 1u << 2,         /* 089EE905 (interior) / scene +0xB4 (fog mask): torch section */
    F1_FRAME_MIRROR_STENCIL = 1u << 3,   /* 08849058 returned a stencil reference: mirror walk under stencil */
    F1_FRAME_TRANSPARENT_FOG = 1u << 4,  /* scene +0xB0 == 4: fog on around the transparent list */
    F1_FRAME_SORT_TRANSPARENT = 1u << 5, /* 089F5420: the list is depth-sorted */
    F1_FRAME_GLARE_PROBE = 1u << 6,      /* !089EE90F: 088EB4E4 */
    F1_FRAME_GLARE_DRAW = 1u << 7,       /* 089EE90C: 088EB970 */
    F1_FRAME_TORCH_REDRAW = 1u << 8      /* fog-mask scene: lit redraw walk 8 mode 7 (088470C4) */
};
/* how the object's render callback treats it (adapter: atomic +0x48) */
enum { F1_DRAW_CULL_NONE = 0 /* 088E0B3C */, F1_DRAW_CULL_BACK = 1 /* 088E0A94 */, F1_DRAW_DEFER = 2 /* 088E0400 */, F1_DRAW_PIPE = 3 /* default pipe, 089487AC */ };
enum {
    F1_OBJ_RENDER = 1,        /* object +2 & 4 */
    F1_OBJ_TRANSLUCENT = 2,   /* atomic plugin flag (+*089F54A8): may go to the transparent list */
    F1_OBJ_ALPHA = 4,         /* a material colour alpha is not 255 */
    F1_OBJ_LIST_CULL_NONE = 8 /* list entry +0xC: drawn from the list with cull none (else back) */
};
typedef struct {
    uint32_t id;              /* adapter identity of the atomic */
    int32_t inst;             /* f1_scene instance, -1 none (effects F2, models not resolved) */
    float sphere[4];          /* world bounding sphere (absolute world coordinates) */
    uint32_t rank;            /* collection rank (camera sector order, then tie order); lower = collected first */
    uint8_t groups;           /* group bits (atomic +0x63) */
    uint8_t cls;              /* F1_DRAW_* */
    uint8_t flags;            /* F1_OBJ_* */
    uint8_t pad;
} f1_pass_object;
/* polygons: the sector has geometry (u16 +0x84 != 0, world_scene_native.c); hidden: the
 * view sector's PVS map leaves it out (f1_pvs_sees == 0): the game's sector renderer
 * 0894EAF0 returns 0, so neither its geometry nor the objects collected through it are
 * drawn (the adapter leaves those objects out of f1_pass_input.obj) */
typedef struct { uint32_t id; uint8_t polygons, hidden, pad[2]; } f1_pass_sector;
typedef struct {
    uint16_t view;            /* f1_scene view index (frustum, target, viewport) */
    uint16_t present;
    float at[3];              /* camera frame at row (transparent depth) */
    const f1_pass_sector *sector; uint32_t nsector;   /* visible sectors in the camera's order */
} f1_pass_camera;
typedef struct {
    uint16_t view;            /* the shadow camera's view */
    uint16_t size;            /* target size in game pixels (square) */
    const uint32_t *obj;      /* objects the game's shadow code draws (casters), in its order */
    uint32_t nobj;
} f1_pass_caster_set;
typedef struct {
    uint8_t program;          /* F1_PROG_* */
    uint16_t flags;           /* F1_FRAME_* */
    uint16_t lamp_size;       /* lamp shadow map size (089EE908: 64..256) */
    float size_cull;          /* the game's small-object threshold (0 = off) */
    f1_pass_camera main, lamp, plain;
    const f1_pass_caster_set *foot; uint32_t nfoot;   /* foot shadows, in the game's order */
    const f1_pass_object *obj; uint32_t nobj;
    const f1_scene *scene;
} f1_pass_input;

/* ==================================================================== output */
enum {
    F1_PK_FOOT_SHADOW, F1_PK_LAMP_SHADOW, F1_PK_WORLD, F1_PK_GROUPS, F1_PK_TORCH, F1_PK_GLARE_PROBE,
    F1_PK_MIRROR, F1_PK_GLARE, F1_PK_FOG_MASK, F1_PK_TRANSPARENT, F1_PK_PLAIN, F1_PK_UI, F1_PK_COUNT
};
enum { F1_TGT_MAIN, F1_TGT_LAMP_SHADOW, F1_TGT_FOOT_SHADOW, F1_TGT_FOG_MASK, F1_TGT_GLARE, F1_TGT_UI };
enum {
    F1_PASSF_SECTORS = 1,     /* draws the visible sectors' geometry first */
    F1_PASSF_CLEAR = 2,       /* clears its target (colour + depth) */
    F1_PASSF_STENCIL = 4,     /* draws under the mirror stencil */
    F1_PASSF_ALPHA = 8,       /* vertex alpha on, blend src alpha / inv src alpha, alpha ref 0 (else off, ref 0x80) */
    F1_PASSF_SORTED = 16,     /* item order is the depth sort */
    F1_PASSF_PLACEHOLDER = 32,/* owned by a later stage (owner): items/state not final */
    F1_PASSF_REPLACE = 64     /* sectors: the texture replaces the colour (interior world: the torch section lights them, E4) */
};
enum { F1_ITEM_OBJECT = 0, F1_ITEM_SECTOR = 1 };
typedef struct {
    uint32_t ref;             /* object index (input) or sector index (camera list) */
    float depth;              /* transparent depth key */
    uint8_t kind, group, cull, pad;   /* F1_ITEM_*, the group bit it came from, cull: 0 pass default, 1 none, 2 back */
} f1_item;
typedef struct {
    uint8_t kind, target, target_index, owner;   /* F1_PK_*, F1_TGT_*, n-th of its target, owning stage (3, 6, 7) */
    uint8_t fog_on, mode, group_mask, flags;     /* mode: the walk's object-renderer mode; F1_PASSF_* */
    uint16_t view, camera;                       /* scene view; 0 main 1 lamp 2 plain 3+ foot */
    uint8_t atest_off, pad2[3];                  /* E5 input after f1_passes_build: the game's alpha-test enable is off
                                                  * when the pass begins (left off by code F1 does not own: 2D, effects;
                                                  * the walk sets only the function and reference). The rule:
                                                  * repeat it as the game draws it (texels <= the reference drawn solid).
                                                  * Adapter: the state in force at the pass start. */
    int32_t viewport[4];                         /* x y w h in the target, game pixels */
    uint32_t first, count;                       /* items */
} f1_pass;

#define F1_PASS_MAX 32u
typedef struct {
    f1_pass pass[F1_PASS_MAX]; uint32_t npass;
    f1_item *item; uint32_t nitem, cap;
    uint32_t overflow;        /* items or passes dropped (the device falls back for the frame) */
    uint32_t dropped;         /* deferred objects whose list was emptied before it was drawn (game semantics) */
    /* work arrays, sized with the item capacity */
    uint32_t *work; uint8_t *vis; uint32_t work_cap;
    f1_alloc a; void *block;
} f1_passes;

int f1_passes_init(f1_passes *p, const f1_alloc *a, uint32_t items, uint32_t objects);
void f1_passes_free(f1_passes *p);
/* the whole pass list of one frame; F1_SCENE_OK or F1_SCENE_OVERFLOW / F1_SCENE_BAD */
int f1_passes_build(f1_passes *p, const f1_pass_input *in);
/* E5d: the world-sector pass a main scene program opens (F1_PROG_*): kind, fog and
 * flags exactly as f1_passes_build opens it (view, viewport, items left 0); 0 when the
 * program has no such pass. The device's sector drawing (f1_sector_draw.h) takes the
 * sector state from here, so it is the state the stand's E3-E5 checks cover. */
int f1_pass_world_of(unsigned program, f1_pass *out);

/* pieces for the stand: frustum of a view (6 planes a,b,c,d over origin-relative
 * world coordinates, inside >= 0, normalised) and the sphere test (0 outside) */
void f1_view_frustum(float planes[6][4], const f1_view *v);
int f1_sphere_visible(const float planes[6][4], const f1_view *v, const float *sphere, float size_cull);
const char *f1_pass_kind_name(unsigned kind);

#ifdef __cplusplus
}
#endif
#endif
