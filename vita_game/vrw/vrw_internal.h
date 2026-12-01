/* Inside the Vita RenderWare driver only. */
#ifndef VRW_INTERNAL_H
#define VRW_INTERNAL_H
#include <stdint.h>
#include "vrw_driver.h"
/* vrw_job.h: the frame, its draws and vertices (shared with the backend);
 * vrw_backend.h: the platform (time, GPU memory, textures, present) */
#include "vrw_job.h"
#include "vrw_backend.h"
/* vrw171: the driver queue (vrw_mesh.c). The game thread hands vrw_mesh_draw, vrw_state_set and
 * vrw_lights_set to the recorder thread (CPU1 + CPU2), in order; every other entry of the driver waits first until the
 * recorder has done all handed (VQ_SYNC, on the game thread only), so the driver's state is touched by one thread at a
 * time. vq_on_rec: the calling code runs on the recorder (its stack). */
extern volatile int vq_live;
extern uintptr_t vq_rlo, vq_rhi;
void vq_sync_(const char *who);
#define VQ_SYNC() do { if (vq_live) vq_sync_(__func__); } while (0)
static inline int vq_on_rec(void){ const uintptr_t sp = (uintptr_t)__builtin_frame_address(0); return sp >= vq_rlo && sp < vq_rhi; }
int vq_take(void);                                      /* 1 = this call is queued (game thread, queue on) */
void vq_put_state(uint32_t state, uint32_t value);
void vq_put_lights(vrw_id owner, const vrw_lights *in);
int vrw_state_apply(uint32_t state, uint32_t value);  /* vrw_draw.c: what vrw_state_set does, the recorder's */
int vrw_state_valid(uint32_t state, uint32_t value);  /* its answer, without doing it */
void vrw_lights_apply(vrw_id owner, const vrw_lights *in);
void vq_report(void);
void vq_put_eq(unsigned value);                         /* vrw172 */
int vrw_blend_equation_apply(unsigned value);
void vq_states_stale(void);                             /* vrw_draw.c: the game's copy of the states */
void vq_states_fresh(void);

/* ---- split (core split stage 1, 2026-11-20; vita_game/split/scene_packet.h, the driver section) ----
 * A second producer: the scene builder thread (CPU1) records the content of the scene passes of frame N while the game
 * thread (CPU0) records the rest of N and goes on to N+1. CPU0 leaves a mark in its command stream (vrw_split_mark: the
 * place and the state the pass's draws need); between vrw_split_begin and vrw_split_end every entry the builder calls
 * records into the builder's own arrays (vrw_draw.c SPS) under its own state (the X1 / CAM1 / BL1 / DS1 copies, started
 * from the mark's); once CPU0 closed the frame (its show) and the builder said it is done, the marks' commands go into the
 * frame at their places (vrw_draw.c split_splice) and the frame is handed to the render thread in order (vrw_frame.c).
 * Which thread calls: the builder is known by its stack (vrw_sp_here); every other thread is "CPU0" as before. No mark
 * in a frame and nothing pending: everything as before (one test a call). */
#define VRW_SPLIT_MARKS 24u   /* = SP_PASSES (split/scene_packet.h; the core does not include it) */
/* the builder's stack: lo starts at the top of the address space and hi at 0, so a reader that sees one of them new and
 * the other old gets an empty range (never a false "here") without a barrier */
extern uintptr_t vrw_sp_lo, vrw_sp_hi;
static inline int vrw_sp_here(void){ const uintptr_t sp = (uintptr_t)__builtin_frame_address(0); return sp >= vrw_sp_lo && sp < vrw_sp_hi; }
/* a mark was made once: from then on the caches both producers use (vrw_mesh.c copies, vrw_texture.c table, vrw_own.c,
 * vrw_veg.c) take their lock; before that there is one producer and no lock is taken (set by CPU0 before its first mark
 * is published, so the builder can only see it set) */
extern int vrw_sp_used;
/* a small spin lock (the two producers run on their own cores: a short spin, then the CPU given away); 1 = taken */
static inline int vrw_lock_take(int *l){
    if (!__atomic_load_n(&vrw_sp_used, __ATOMIC_RELAXED)) return 0;
    unsigned spins = 0;
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) { if (++spins >= 200u) { vrwb_sleep_us(20); spins = 0; } }
    return 1;
}
static inline void vrw_lock_give(int *l, int took){ if (took) __atomic_store_n(l, 0, __ATOMIC_RELEASE); }
/* a call the builder may not make (it records only 3D draws, states and lights of its marks): counted, refused */
void vrw_sp_refused(const char *who);
#define VRW_CPU0_ONLY(ret) do { if (vrw_sp_here()) { vrw_sp_refused(__func__); return ret; } } while (0)
/* what a mark captures of each part's state (the builder's copy starts from it) */
typedef struct {
    vrw_id camera; int displayed, off_buffer; uint32_t w, h;
    float vp[16], eye[3], fog_start, fog_end, cam_near, cam_far, ltm[16];
    uint8_t vp_ok, eye_ok, fog_ok, nf_ok, ltm_ok;
} vrw_cam_state;                                     /* vrw_frame.c */
typedef struct { unsigned kind, alpha, test, ref; uint8_t eq; } vrw_blend_state;   /* vrw_blend.c */
/* vrw_mesh.c: the depth-only draws' limit (vrw91, vrw94) and the last mesh-entry change report (vrw20 dirty serial) the
 * mark's frame knows of: the builder draws frame N while the game thread may already report changes of frame N+1 */
typedef struct { float eye[3], far; int objects_only; uint32_t dirty_cap; } vrw_depth_state;
void vrw_cam_capture(vrw_cam_state *out);            /* CPU0's state now */
void vrw_cam_use(const vrw_cam_state *in);           /* the builder's state from now */
void vrw_blend_capture(vrw_blend_state *out);
void vrw_blend_use(const vrw_blend_state *in);
void vrw_depth_capture(vrw_depth_state *out);
void vrw_depth_use(const vrw_depth_state *in);
/* vrw_draw.c, for vrw_frame.c's show: 1 = this frame goes the split way (it has marks, or a frame before it is not handed
 * yet); close it (its own job fields: clear, depth map, A/B phase); the next frame to hand in order (1 = *job filled,
 * then vrw_draw_split_handed once it is handed); 1 = one is ready (a hand-over may be due) */
int vrw_draw_split_need(void);
void vrw_draw_split_close(const vrw_job *f);
int vrw_draw_split_take(vrw_job *job);
void vrw_draw_split_handed(void);
int vrw_draw_split_takeable(void);
/* vrw_frame.c: hand every finished frame over in order (any thread; wait = 1: wait for another thread's hand-over) */
void vrw_split_pump(int wait);
void vrw_split_unblock(void);                         /* vrw_frame.c (vrw185): the game thread shows what was published (builder hands) */
int vrw_split_builder_hands(void);                   /* vrw_frame.c: the builder hands frames over (vrw_split_handover) */
uint32_t vrw_draw_split_rec_seq(void);              /* vrw_draw.c: the game thread's frame serial now */
uint32_t vrw_draw_split_hand_seq(void);             /* vrw_draw.c: the next frame serial to hand over */
void vrw_texture_split_tick(void);                  /* vrw_texture.c: deferred raster destroys whose frames are handed over (vrw_draw_next) */
int vrw_draw_split_where(unsigned *k, uint32_t *seq);  /* vrw_draw.c (P4 round 2): the builder's mark's buffer set and frame serial */
int vrw_im3d_split_ready(void);                     /* vrw_im3d.c (P4 round 2): the builder's Im3D sets exist (made on the calling thread) */

/* a lit 3D draw: the model's world matrix (16 floats, row vectors) and the material's ambient,
 * diffuse factors, prelit (1 = the vertex colour is the base colour) */
/* vrw52: mfx = the draw's material-effect parameters (VRW_MFX_FLOATS, vrw_job.h; NULL = none), env = they
 * describe an environment-map pass */
typedef struct { const float *world; float ka, kd, prelit; uint8_t light, receiver; const float *mfx; uint8_t env;
                 const float *bsph; uint8_t nocast; } vrw_draw_lit;   /* A3: bsph = the mesh copy's model-space bounding sphere (x, y, z, r), NULL = unknown (a skin) */   /* vrw33b: light 0 = not lit, the world matrix kept only */
/* vrw_frame.c: the current camera's fog range (start, end along the view); 0 = none */
int vrw_fog_range(float *start, float *end);
int vrw_camera_near_far(float *n, float *f);   /* vrw114 */
/* the current object's lights for its draws (vrw_draw.c): 1 when owner has lights that light it */
int vrw_lights_for(vrw_id owner);
/* vrw95: our own vegetation (vrw_veg.c). A texture file's name -> its kind (0 = none); a raster's kind;
 * our own RGBA8 texture; a mesh of a kind drawn as our models (1 = drawn, 0 = refused, -1 = draw the mesh) */
unsigned vrw_veg_kind_of_name(const char *name, uint32_t n);
unsigned vrw_texture_veg(vrw_id r);
int vrw_texture_own(vrw_id r, uint32_t w, uint32_t h, const uint8_t *rgba);
int vrw_texture_own_pal(vrw_id r, uint32_t w, uint32_t h, uint32_t depth, const uint8_t *palette, const uint8_t *texels);   /* PS2 pack */
int vrw_veg_mesh(const vrw_mesh *m, vrw_id key, const vrw_mvtx *v, uint32_t nverts, const float *world, unsigned kind);
void vrw_veg_report(void);
/* vrw119d (diagnostic, vrw_draw.c): the frame's commands so far; mark those from `from` on as vegetation (vrw_cmd.veg) */
uint32_t vrw_draw_ncmds(void);
void vrw_draw_mark_veg(uint32_t from, unsigned v);
void vrw_draw_mark_nocast(uint32_t from);   /* vrw128 */
void vrw_draw_mark_wslots(uint32_t from, unsigned n);   /* vrw193: vrw_cmd.wslots of the skinned draws from `from` on */
/* vrw105: our own models (vrw_own.c): a texture file's name -> the model it belongs to (0 = none); a
 * raster's model; a mesh of that model drawn as ours (1 = drawn or already drawn in this pass, 0 =
 * refused, -1 = draw the mesh) */
unsigned vrw_own_kind_of_name(const char *name, uint32_t n);
unsigned vrw_texture_own_kind(vrw_id r);
int vrw_own_mesh(const vrw_mesh *m, const float *world, unsigned kind);
void vrw_own_report(void);
/* PS2 pack (vrw_own.c): a raster whose name a model has (vrw_texture.c); 1 = a raster may have such a name (a quick
 * test without a lock, for rigid meshes); 1 = the mesh with these vertices was drawn as ours this frame (its later
 * material passes draw nothing) */
void vrw_own_note_raster(vrw_id r, unsigned kind);
int vrw_own_rigid_maybe(vrw_id r);
int vrw_own_replaced(vrw_id key);
const vrwb_texdesc *vrw_texture_of(vrw_id r);   /* vrw_texture.c */
/* for a draw: the raster's texture (0 = none), whether it is a camera texture and whether its
 * format has alpha */
int vrw_texture_for_draw(vrw_id r, vrwb_texdesc *out, int *camera_texture, int *has_alpha);
/* vrw_frame.c: the current camera's raster size, 0 = no camera or not the displayed target */
int vrw_draw_target(uint32_t *w, uint32_t *h);
/* vrw_frame.c: the size of the displayed camera's raster (the screen in game pixels), 0 = not known yet */
int vrw_screen_size(uint32_t *w, uint32_t *h);
/* vrw_texture.c: what the driver knows of a raster, for the log */
void vrw_texture_describe(vrw_id r, char *out, unsigned size);
/* vrw_draw.c: the frame's draws for the job, then the next frame's buffers */
void vrw_draw_job(vrw_job *job);
void vrw_draw_next(void);
/* after the render thread issued a frame: its fence goes to the frame buffer set it used */
void vrw_draw_fence(const vrw_job *job);
void vrw_draw_clear(uint32_t mode, uint32_t rgba);
void vrw_draw_report(void);
/* vrw_frame.c: the current camera's view x projection (row vectors), NULL = none */
const float *vrw_view_projection(void);
/* vrw52: the current camera's frame matrix (RwMatrix, 16 floats, as vrw_camera_view got it), NULL = none */
const float *vrw_camera_ltm(void);
/* vrw_draw.c: a 3D draw of a mesh copy: 1 drawn, 0 the frame is full, -1 not drawn (no texture
 * in the driver, a camera texture) */
int vrw_draw_3d(const void *v, const uint16_t *idx, uint32_t nidx, uint32_t prim, const float mvp[16], const uint8_t colour[4],
                vrw_id raster, uint32_t filter_addressing, int translucent, const float *const *bones, uint32_t nbones, const vrw_draw_lit *lit);
void vrw_mesh_report(void);
void vrw_texture_report(void);
/* diagnostic (vrw7c): counts every driver entry; once a second (by the clock, not by frames)
 * logs the calls of the last second */
void vrw_tick(unsigned which);
/* postfx (vrw_draw.c, for vrw_fx2.c): an effect draw as it is given (clip-space vertices, a
 * triangle list of indices into them, `c` its state) with the effect fields of the next draws;
 * this frame's passes (vrw_fx2.c may send a screen pass into an effect target) and draws so far */
int vrw_draw_fx(const vrw_vtx *v, uint32_t n, const uint16_t *idx, uint32_t ni, vrw_cmd *c);
vrw_pass *vrw_draw_passes(uint32_t *n);
const vrw_cmd *vrw_draw_cmds(uint32_t *n);
/* vrw_fx2.c: a new frame (vrw_draw_next) */
void vrw_fx2_next(void);
/* glare (vrw_draw.c, for vrw_im3d.c): command `cmd` of this frame also counts into visibility
 * counter k (vrw_job.h VRW_VIS_*): 1 = marked, 0 = refused (counted by the caller) */
int vrw_draw_vis_mark(uint32_t cmd, unsigned k);
/* vrw_draw.c: a refused visibility test, counted with the others (vrw_vis_counts) */
void vrw_draw_vis_refused(void);
/* vrw_blend.c: the own blend in force (vrw91: the depth-only draws' limit, vrw_mesh.c) */
unsigned vrw_object_blend_kind(void);
#endif
