/* Core split, stage 1 (P2..P4, 2026-11-20): the frame packet and the second producer of the Vita RenderWare driver.
 *
 * The pipeline:
 *   CPU0 (the game thread, guest tick N+1 + frame_close of frame N, vita_game/frame_close.inc):
 *     each scene pass (every call of 089655D0, world_scene_native.c sho_ws_089655D0) no longer draws: it
 *       1. asks the driver for a mark at this point of frame N's command stream  (vrw_split_mark, driver records a
 *          placeholder and captures its state: camera, view, projection, target, fog, render states, lights),
 *       2. writes what the pass would draw into the packet (sp_pass: its visible sectors and atomics, as copies),
 *       3. does the pass's writes the game needs (objects.md: the "drawn" flag block+0x1C, the resource arena LRU
 *          touches; world.md: the sector LRU touch, PVS stays here),
 *     and goes on; at the frame's end (the show) the frame is closed (vrw_split_close) and CPU0 goes to tick N+1.
 *   CPU1 (the scene builder thread, split/scene_cpu1.c): for frame N, for each sp_pass in order:
 *     vrw_split_begin(frame, mark) - draws the pass from the packet through the driver's ordinary entry points
 *     (vrw_mesh_draw, vrw_state_set, vrw_lights_set, ...) - vrw_split_end(); then vrw_split_frame_done(frame):
 *     the driver splices the marks' commands into frame N's stream and hands it to the render thread (CPU2).
 *   CPU1 never runs guest code and never reads guest memory: only the packet and native resident copies
 *   (world sector copies per zone, the driver's mesh copies per resource entry).
 *
 * Ownership: sp_frame[2] ring; CPU0 fills ring[N & 1] while CPU1 draws ring[(N - 1) & 1]; CPU0 waits only when it
 * would overwrite a packet CPU1 has not finished (sp_wait_free). Frees of guest resources a packet references are
 * deferred until that packet is done (sp_defer_free). */
#ifndef SCENE_PACKET_H
#define SCENE_PACKET_H
#include <stdint.h>

#define SP_PASSES      24u      /* scene passes a frame holds (main, fog mask, rooms, mirror, lamp views) */
#define SP_SECTORS     1024u    /* visible sectors a frame holds, all passes */
#define SP_ATOMICS     2048u    /* drawn atomics a frame holds, all passes, transparent list included */
#define SP_BONES       8192u    /* bone matrices a frame holds; P4: RwMatrix float[16] each (512 KB): the driver takes 16-float
                                   matrices (vrw_mesh.bones / palette) and each skinned atomic's palette is copied once a frame */
#define SP_OBJECTS     1024u    /* P4: distinct atomics a frame copies (an atomic drawn in two passes is copied once) */
#define SP_MESHES      8192u    /* P4: per-frame mesh records (material values) of those atomics */
#define SP_FX          1024u    /* P4: MatFX copies */
#define SP_LIGHTS      512u     /* P4: light copies (world lists per walk, sector lights once a frame) */
#define SP_LIGHT_REFS  8192u    /* P4: per-atomic indices into sp_frame.light */
#define SP_PTX         512u     /* P4 round 2: particle sets of the transparent list (one per ParticleSet drawn) */
#define SP_PTX_QUADS   4096u    /* P4 round 2: their quads (4 vertices of 24 bytes each: 384 KB a packet) */
#define SP_LEASES      4096u    /* resource entries a frame references (freed only after the frame) */

/* ---- world (owner: split/scene_world.c, world.md) ----
 * P3 refinement (2026-11-20): the copy is a pointer to an immutable resident copy (scene_world.c sw_copy: meshes,
 * vertices, indices, mesh matrix in host memory; freed only two packets after it was retired), the lights and the
 * materials' per-frame values live in scene_world.c's per-packet tables (a vrw_lights is ~276 bytes: 1024 of them
 * in every packet would be 280 KB, and most sectors of a pass share one set). */
struct sw_copy;
typedef struct {
    uint32_t sector;            /* guest sector address: identity only (the light owner id), never read on CPU1 */
    const struct sw_copy *copy; /* the native resident copy of the sector's resource entry (scene_world.c) */
    uint32_t mode;              /* 08CF8298 as the walk had it (the pass flags | 0x40000000), what meshes() read */
    uint32_t first_mat;         /* the first of copy->nmesh material values in scene_world.c's table of this packet */
    uint16_t light;             /* the lights set in scene_world.c's table of this packet, 0xFFFF = none (unlit) */
    uint8_t  textured, modulate, prelit, lit;   /* the draw's switches as meshes() derived them (vrw_game.c:441,469) */
} sp_sector;

/* ---- objects (owner: split/scene_objects.c, objects.md) ----
 * P4 (2026-11-20) refined the first draft: the per-atomic copy (sp_object, once a frame) is apart from the draw item
 * (sp_atomic, once per draw: a pass walk's atomic or a transparent list entry), because one atomic is drawn by several
 * passes of a frame (main, fog mask, list) with other render modes / cull / renderer each time (objects.md 4.2 obj_item).
 * Nothing here points into guest memory: guest addresses are keys only (driver caches, light owner); the static mesh
 * data (vertices, indices, mesh matrix, skin bone lists) is in the resident sets of scene_objects.c (host memory,
 * immutable once published, freed 2 packets after their last use), the per-frame values are copied here. */
struct so_set;                  /* scene_objects.c: one RwResEntry's meshes, host copies */
typedef struct {                /* a light as 0896E3E0 / vrw_game.c light_of read it, at the snapshot */
    uint32_t addr;              /* guest light: identity (dedup) */
    uint8_t  type, flags, has_frame, pad;   /* +1 type, +2 flags */
    float    pos[3], at[3];     /* frame +0x80, +0x70 */
    float    colour[3], radius, cone;       /* +0x18, +0x14, +0x28 */
    float    plugin[4];         /* light + *08D856B0: exponent, k0, k1, k2 */
} sp_light;
typedef struct {                /* per mesh, per frame: what the game may change between frames */
    uint32_t raster, filter;    /* material +0 texture: +0 raster, +0x50 filter/addressing (low 16 bits) */
    uint8_t  colour[4];         /* material +4 after 088DFA74 */
    float    ka, kd;            /* material +0x0C, +0x14 */
    uint16_t fx;                /* index into sp_frame.fx + 1, 0 = none */
    uint8_t  has_mat, pad;
} sp_mesh;
typedef struct {                /* RpMatFX of one material (vrw_game_matfx.inc reads these) */
    uint8_t  type;              /* data +0x60 & 7 */
    uint8_t  env_tex, env_has_frame, dual_tex;
    uint8_t  uv_base_on, uv_dual_on, pad[2];   /* the matrix exists and has no identity flag 0x20000 */
    float    env_frame[16];     /* the env effect's frame LTM */
    uint32_t env_raster, env_filter;
    float    env_coef, env_diffuse;            /* +8, +0x10 as stored (rounded on CPU1 as 0894E588) */
    uint32_t dual_raster, dual_src, dual_dst;
    float    uv_base[6], uv_dual[6];           /* m0 m4 m12 m1 m5 m13 (u' = u m0 + v m4 + m12, v' = u m1 + v m5 + m13) */
    float    uv_z, uv_w;                       /* *08CF8030, *08CF8034 */
} sp_fx;
typedef struct {                /* one atomic, once a frame */
    uint32_t atomic, entry, geometry;          /* identity only */
    const struct so_set *set;   /* resident mesh copies (host) */
    uint32_t path;              /* SO_PATH_* (scene_objects.h) */
    uint32_t gflags;            /* geometry +8 */
    float    ltm[16];           /* frame +0x50 after the sync */
    float    local[4];          /* +0x1C model sphere (the light range test builds the world sphere from it, as vrw_game.c) */
    uint32_t bone_first, nbones;               /* the skin palette (*08CF808C after T[6]) in sp_frame.bones */
    uint32_t palette_n;         /* skin +0 bone count (0 or > 64: no whole palette for vrw105) */
    uint32_t light_first, nlights;             /* sector lights (mask-filtered, each once) in sp_frame.light_ref */
    uint32_t mesh_first, nmeshes;              /* sp_frame.mesh */
    uint8_t  light_mask, receiver, has_t7, skin_ok;
    uint8_t  anim_upper, morph_n, cpu_skin, pad;   /* cpu_skin: 08952FFC's branch (the bosses): the indexed skin of the set, palette in bones */
    struct { uint32_t frames; float duration, time; } anim[2][3];   /* vrw106/108: vrw_anim_at's layout (asserted in scene_objects.c) */
    float    anim_blend[2];
    float    morph[8];          /* vrw109 */
    uint8_t  nocaster, pad251[3];   /* vrw257 (B37): the player's atomic or his weapon (+0x1608): casts no flashlight shadow (vrw_game.c) */
} sp_object;
typedef struct {                /* one draw: a walk's atomic or a transparent list entry */
    uint32_t atomic;            /* identity (light owner) */
    uint16_t object;            /* sp_frame.object */
    uint8_t  cull;              /* 0 leave, 1 none, 2 back: set around the draw (walk) / before it (list, not restored) */
    uint8_t  renderer;          /* SO_R_* (blend program of 089F5424[k]), SO_R_NONE: the plain pipeline draw */
    uint32_t mode;              /* 08CF8298 at the walk (0 for the list: 088E1034 runs after the walk cleared it) */
    uint16_t world_first, world_n;             /* the world's lights at this walk in sp_frame.light (none: no world) */
    uint8_t  trans, alpha, alpha_test, room;   /* list entry; fade alpha (block +0) and its test (old mode != 4); room_on */
    uint8_t  has_world, after, pad[2];         /* after: src 5 / dst 6 after the draw (088E0C00) */
    uint16_t ptx_first, ptx_n;                 /* SO_R_PTX: the particle sets of a kind-1 list entry (088F3124) in sp_frame.ptx */
    float    sort_key;          /* camera at . world sphere centre (088E0F1C) */
} sp_atomic;

/* one scene pass = one call of 089655D0 on CPU0 */
typedef struct {
    uint32_t mark;              /* vrw_split_mark's id */
    uint32_t world;             /* guest world address (identity), its native copy index */
    uint32_t world_copy;
    uint32_t pass_kind;         /* 089655D0's arguments (world_scene_native.c) */
    uint32_t first_sector, nsectors;
    uint32_t first_atomic, natomics;
    uint32_t objects;           /* P4: SO_PASS_* (scene_objects.h): a group walk, a transparent list flush, sorted */
} sp_pass;

typedef struct {
    uint32_t frame;             /* frame number (089F0914 at frame_close) */
    volatile uint32_t state;    /* 0 free, 1 CPU0 filling, 2 closed (CPU1 may draw), 3 CPU1 drawing, back to 0 when done */
    uint32_t npasses, nsectors, natomics, nbones, nleases;
    volatile uint32_t nready;   /* vrw187: passes CPU0 is done with (sp_pass_ready / sp_close): CPU1 may draw them while CPU0 still fills */
    uint32_t  ndrawn;           /* vrw187: passes CPU1 has drawn (CPU1 only; reset by sp_open) */
    sp_pass   pass[SP_PASSES];
    sp_sector sector[SP_SECTORS];
    sp_atomic atomic[SP_ATOMICS];
    float     bones[SP_BONES][16];
    /* P4 objects: reset by scene_objects.c itself at the frame's first snapshot (sp_open does not know them) */
    uint32_t  so_stamp, nobjects, nmeshes, nfx, nlights, nlight_refs;
    sp_object object[SP_OBJECTS];
    sp_mesh   mesh[SP_MESHES];
    sp_fx     fx[SP_FX];
    sp_light  light[SP_LIGHTS];
    uint16_t  light_ref[SP_LIGHT_REFS];
    uint32_t  nptx, nptx_quads;
    struct { uint32_t raster, mode, first, quads; } ptx[SP_PTX];   /* first: quad index into ptx_vtx */
    float     ptx_vtx[SP_PTX_QUADS * 4u][6];   /* ptx_batch.h sho_ptx_vertex (x y z u v, colour): world space */
    uint32_t  lease[SP_LEASES];  /* RwResEntry addresses whose frees wait for this frame */
    uint32_t  overflow;          /* anything that did not fit: the pass falls back to the guest walk (counted) */
} sp_frame;

/* ---- packet ring (owner: split/scene_cpu1.c) ---- */
sp_frame *sp_open(uint32_t frame);           /* CPU0: the packet to fill for this frame (waits if both are busy) */
sp_pass  *sp_pass_open(sp_frame *f);         /* CPU0: a new pass (NULL: full -> guest fallback for this pass) */
void      sp_close(sp_frame *f);             /* CPU0: frame done (state 2), wakes CPU1 */
void      sp_pass_ready(sp_frame *f);        /* vrw187, CPU0: every pass opened so far is complete (a scene hook ended): CPU1 may draw them now */
int       sp_lease(sp_frame *f, uint32_t entry);
int       sp_defer_free(uint32_t entry);     /* superseded by sp_defer_call */
int       sp_defer_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t entry);   /* CPU0: 1 = entry is leased by a live packet; the guest call fn(a0, a1) is queued and made by CPU0 after that frame is drawn */
sp_frame *sp_current(void);                 /* CPU0: the packet of the frame being closed, NULL outside frame_close */
void      sp_start(void);                    /* creates the CPU1 thread (mask USER_1 only) once */
int       sp_on(void);                       /* the split is live (debug menu / bench switch); 0 = everything as before */

/* ---- driver: the second producer (owner: vita_game/vrw/, the driver agent; vrw/vrw_draw.c "split", vrw/vrw_internal.h) ----
 * Signatures unchanged; refined meaning:
 * - vrw_split_mark (CPU0): the place = the frame's commands and passes so far; the state = render states, the object's
 *   lights, an open light view, the camera (view x projection, fog range, near / far, eye, its frame matrix, the target
 *   and whether it is displayed / an off-screen buffer), the object blend and blend equation, the depth-only limit, the
 *   mesh-entry change reports so far. The id names the driver's frame (no game frame number needed). Up to 24 a frame.
 * - vrw_split_begin / vrw_split_end (CPU1 only; the first begin registers the thread by its stack): between them the
 *   thread may call vrw_mesh_draw, vrw_state_set / get, vrw_lights_set, vrw_object_blend, vrw_blend_equation,
 *   vrw_mesh_skipped, vrw_depth_limit / objects_only, vrw_camera_view, vrw_draw_target, vrw_view_projection_copy,
 *   vrw_camera_* reads; all on its own state started from the mark's. 2D, Im3D, sprites, effects, passes, spot lights,
 *   visibility tests, the show are refused there (counted, VRW SPLIT refused=). A begin of another frame's mark ends the
 *   previous frame (as frame_done) and waits until that frame is spliced.
 * - vrw_split_close (CPU0, optional, any time after the frame's marks): records the game's frame number for
 *   vrw_split_frame_done. The frame itself is closed by its show (vrw_show_raster -> the driver), not by this call.
 * - vrw_split_frame_done (CPU1): all marks of that frame drawn; when the show happened too, the frame is spliced on this
 *   thread. It is handed to the render thread by the game thread at its next show (default: the platform's present,
 *   vrw_present.inc, touches guest memory), or here when vrw_split_handover(1) was set.
 * - vrw_split_handover(builder): 0 (default) the game thread hands split frames over at its shows, 1 the builder does. */
unsigned  vrw_split_mark(void);              /* CPU0: placeholder at this point of the frame's stream + captured state; ~0u = refused */
void      vrw_split_begin(uint32_t frame, unsigned mark);   /* CPU1: this thread produces the mark's content, state as captured */
void      vrw_split_end(void);               /* CPU1 */
void      vrw_split_close(uint32_t frame);   /* CPU0: the game frame number of the frame whose marks were made last */
void      vrw_split_frame_done(uint32_t frame); /* CPU1: all marks of the frame drawn: spliced (and handed, see above) */
void      vrw_split_handover(int builder);   /* who hands split frames to the render thread: 0 the game thread (default), 1 the builder */
#endif
