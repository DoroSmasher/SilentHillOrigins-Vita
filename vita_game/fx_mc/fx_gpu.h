#ifndef SHO_FX_GPU_H
#define SHO_FX_GPU_H
/* FXGPU stage 1 (2026-11-21): an effect clone's node pose as data a GPU program can evaluate.
 *
 * Today (anim_vita.c va_effect_clip) the CPU computes every node of an effect clone each tick:
 * keyframe interpolation per track, the bone locals, the billboard walk over the frame tree,
 * and writes the results into the game's RwFrames, which the renderer reads. Stage 1 makes
 * the same result a pure function of data that is packed once per clip and once per clone:
 *
 *   world[i] = fxg_eval(clip keys, rig, clip time t, root world, camera world)
 *
 * The packed data (floats; indices are exact small integers stored as floats; the matrix
 * flags word is the RwMatrix's own 32 bits stored in its float slot):
 *   CLIP  [0] tracks  [1] keys  [2] rich (scaled keys)  [3] 0
 *         per track 4: [first key, key count, 0, 0]
 *         per key 12:  time, q x y z w, t x y z, s x y z (1 1 1 standard), 0
 *   RIG   [0] frames  [1] bones  [2] root billboard scale  [3..5] RwMatrix tolerances
 *         (normal, orthogonal, identity)  [6] bone locals from keys (hierarchy flag 0x1000)
 *         [7] 0
 *         per frame 24 (frame 0 = the clone's root, parents before children):
 *         [parent, kind 0-3, bone (-1 none), billboard scale, billboard position x y z, 0,
 *          static local: 16 floats (RwMatrix rows; used by kind 0 frames that are not bones)]
 * Semantics are va_effect_clip's (anim_vita.c: va_advance_k sample, va_pose_k bone locals,
 * va_bb_run / va_fused_frame billboard walk) for a clone that qualifies (fx_gpu.c rig_build):
 * every frame of the tree under the clump frame walked, kinds 0-3, a camera in another tree.
 *
 * Switch ux0:data/sho_native/fx_gpu.txt, read once at the first effect tick:
 *   absent / "0"  off (default): nothing runs, the old path only.
 *   "1"           pack + upload only: clips and rigs packed and written into the driver's GPU
 *                 block (vrw_fxkeys.c, CDRAM); draws unchanged (the effect vertex program that
 *                 reads it is stage 2). Measures the packing / memory cost (PERF FXGPU).
 *   "2"           "1" + comparison: after each clip va_effect_clip finished (all three parts),
 *                 fxg_eval runs over the uploaded bytes and its matrices are compared with
 *                 what the CPU wrote into the frames; PERF FXGPU logs the maximum difference.
 * The CPU path is untouched in every mode (modes 1 and 2 only read game memory). */
#include <stdint.h>

enum { FXG_MAX_FRAMES = 96, FXG_RIG_HDR = 8, FXG_RIG_STRIDE = 24, FXG_CLIP_HDR = 4, FXG_KEY_STRIDE = 12,
       FXG_RIG_FLOATS = FXG_RIG_HDR + FXG_MAX_FRAMES * FXG_RIG_STRIDE, FXG_CLIP_FLOATS = 16384 };

/* the GPU-equivalent evaluation: clip and rig as packed above, out[16 * frames] (frame 0 = the
 * root world given); returns the number of frames, 0 when clip and rig do not fit together */
unsigned fxg_eval(const float *clip, const float *rig, float t, const float root_world[16], const float cam_world[16], float *out);
/* fx_mc.c: after a slot's clip, game thread (modes 1 and 2; mode 0 returns at once) */
void fxg_after_clip(uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera);
/* the mode read from fx_gpu.txt (0 before the first effect tick) */
int fxg_mode(void);
/* counters (tests; the device reads PERF FXGPU): why[] by fx_gpu.c's reason order */
typedef struct {
    unsigned long long checks, frames, exact, flag_diff, big, keyed, kind[4], why[16], rig_changed, rig_packs, clip_packs, uploads;
    double max_rot, max_pos;
} fxg_stats_t;
void fxg_stats(fxg_stats_t *out);
void fxg_report_now(void);
#endif
