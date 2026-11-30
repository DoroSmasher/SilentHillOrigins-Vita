#ifndef SHO_ANIM_VITA_H
#define SHO_ANIM_VITA_H
/* Fable s2: Vita skeletal animation subsystem (anim_vita.c). The game drives
 * animation through three RenderWare calls per object and frame; each is a
 * boundary into host-side state:
 *   va_advance(interpolator, dt)   "advance clip"     (RW 08945DDC)
 *   va_pose(hierarchy, no_matrix)  "pose skeleton"    (RW 0894A5E4 / 08949D10)
 *   va_billboards(root, camera)    "face the camera"  (game 088E31AC)
 * Each returns 1 when it did the work, 0 when the caller must run the old
 * path (formats the subsystem does not import). */
#include <stdint.h>
int va_advance(uint32_t interpolator, float dt);
int va_pose(uint32_t hierarchy, int no_matrices);
int va_billboards(uint32_t root, uint32_t camera);
/* A2: an effect slot's clip, the three above in one call (anim_vita.c):
 * returns how many of advance, pose, billboards were done, in that order. */
int va_effect_clip(uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera, float dt);
/* FXCLIPX (2026-11-21): va_effect_clip of an effect slot run in fx_mc's parallel phase X
 * (CPU0..CPU2) with the same game-visible result as on the game thread at the slot's turn.
 * The caller (fx_mc.c) owns the order:
 *   va_fx_scan(j, ...)  P, any thread, reads only: the slot's objects fit a job (the
 *                       interpolator format, the hierarchy hangs from no other one, every
 *                       frame the clip writes or walks is in the clump frame's own tree,
 *                       the camera in another tree). j->root = that tree's root.
 *   va_fx_camera(cam)   game thread, before the prepares: the camera tree's sync (what the
 *                       first slot's billboards would do: RwFrameGetLTM).
 *   va_fx_prepare(j,dt) game thread: 0 = this tick's clip stays the game thread's (game
 *                       code ahead: an acquire/release on the clip's reset, a timed or loop
 *                       callback; a lookup failing; the camera tree dirty; the mirror-matrix
 *                       init due). 1 = the host clip / player / skeleton are looked up (the
 *                       imports, allocations and write-generation reads are done here).
 *   va_fx_confirm(j)    game thread, after every prepare of the tick: 0 = a later lookup
 *                       moved this job's host objects (the clip stays the game thread's).
 *   va_fx_run(j)        X, any thread: the clip, writing only the slot's objects; the
 *                       dirty-frame list link it needs is noted in the job.
 *   va_fx_finish(j)     game thread, at the slot's turn: the link, the counters; returns
 *                       what va_effect_clip would (3 all), -1 = the job did not run (the
 *                       caller calls va_effect_clip then). */
enum { VA_FX_STAT_N = 16, VA_FX_A2_N = 12 };
typedef struct va_fx_job {
    uint32_t ipa, ha, clump, cama, root;
    float dt;
    int scan, ready, ran, done;
    uint32_t link_root;      /* X: the root the pose put into the dirty-frame list */
    unsigned link_extra;     /* X: links of another root asked (never: the scan's tree check) */
    void *clip, *player, *skel;
    const void *cursor, *skel_frame;
    unsigned clip_serial;
    uint32_t anim, nodes, interp, skel_nodes, skel_count;
    int rich;
    unsigned long long stat[VA_FX_STAT_N], a2[VA_FX_A2_N];
} va_fx_job;
int va_fx_scan(va_fx_job *j, uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera);
void va_fx_camera(uint32_t camera);
int va_fx_prepare(va_fx_job *j, float dt);
int va_fx_confirm(va_fx_job *j);
void va_fx_run(va_fx_job *j);
int va_fx_finish(va_fx_job *j);
/* counters: prepares, ready, declined by prepare, game code ahead (of declined), lost at
 * confirm, ran, declined in X, partial (done < 3), links made by the finish */
enum { VA_FXC_PREP, VA_FXC_READY, VA_FXC_PREP_NO, VA_FXC_GAME, VA_FXC_LOST, VA_FXC_RAN, VA_FXC_DECLINED, VA_FXC_PARTIAL,
       VA_FXC_LINKS, VA_FX_COUNTERS };
void va_fx_counters(unsigned long long out[VA_FX_COUNTERS]);
/* FXGPU (2026-11-21, fx_mc/fx_gpu.c): a read-only view of the host clip the last advance of
 * this interpolator used (no LRU step, no import, no write-generation read). Track n's keys
 * are time[first[n] .. first[n+1]) with values val[k * VA_VIEW_VALS]: q x y z w, t x y z,
 * s x y z (1 1 1 for standard keys). 0: no host clip (the player is unknown, the clip was
 * evicted or re-imported since). Valid until the next advance / lookup on the game thread. */
enum { VA_VIEW_VALS = 10 };
typedef struct {
    const uint32_t *first;
    const float *time, *val;
    uint32_t anim, nodes, frames;
    int rich;
    unsigned serial;
} va_clip_view;
int va_fxgpu_clip_view(uint32_t interpolator, va_clip_view *v);
/* Guest entries of the replaced tree that still ran (PERF ANIM_VITA). */
enum { VA_G_088E2AB0, VA_G_08976E54, VA_G_08976CA0, VA_G_0894588C,
       VA_G_08945DDC, VA_G_0894A5E4, VA_G_08949D10, VA_G_088E31AC, VA_G_COUNT };
extern unsigned long long va_guest_entries[VA_G_COUNT];
#endif
