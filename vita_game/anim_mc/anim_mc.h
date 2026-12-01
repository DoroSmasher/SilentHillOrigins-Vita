/* anim_mc: a character's animation advance as native Vita C (round 2, 2026-11-20).
 *
 * What the game runs per character and tick (REA pseudocode):
 *   088048FC tick part of the character handler: 0883D71C (0883DDBC empty; 0880B2AC -> 0880B0AC the
 *            attached model component C+0x48) and, on iMsgRunningTick, 08804700(dt, C).
 *   08804700 animation advance of the two layers:
 *     main layer (C+0x198 == 1): clip clock 08945DDC(C+0x168, speed C+0x190 * scale C+0x2A0 * dt),
 *       root motion 088041D4, the cross-fade of the main layer (08945C98 blend of the two clips' records,
 *       C+0x184 left of C+0x180; at the end 088045D0 starts the target clip and seeks it), the same for the
 *       upper layer's cross-fade (C+0x18C / C+0x188, 08804688), pose 0894A5E4(C+0xE0);
 *     upper layer (C+0x255): clock 08945DDC(C+0x16C, C+0x194 * scale * dt) while C+0x19C == 1, pose (C+0xE4);
 *     then the clip events 088070E0 (effects bound to the clip, spawned when the clip changes or wraps)
 *     and the bone bounding spheres 0880B9B8 (C+0x1D4).
 *   Clip end callbacks the interpolators call from 08945DDC (interpolator +0x18, set by 08945A14; REA lists
 *   every writer: 088051D8, 088061A8, 0888ABA0): 08805EEC (main layer), 08805F98 (upper layer), 08805EE4
 *   (none), 0888B2B4 (the animated prop of 0888ABA0). No game code sets the timed callback (+0x0C): the
 *   only writer of +0x0C in the animation library, 0894C5C4, is the UV-animation's.
 *
 * Native here: 088048FC (tick), 0883D71C/0880B2AC (dispatch), 08804700, 088041D4 (+08972BE4 yaw),
 * 08945C98 (+ blends 0894AEFC, 088E5FCC), 088045D0, 08804688, 08945C44, 08945A54, 088070E0, 08806AD0,
 * 08806714, 0880687C, 088067C8 (+08806790), 0880B9B8 (+0895BA38, 08991E84 = 08991698 / 08992ACC,
 * 089962C8 = 08995EEC), 08805EEC, 08805F98, 08805EE4, 0888B2B4 (+0888ADF4), 088049A0 (+0883E2CC),
 * 08805544, 08805574, 08805E34, 08911CA8.
 *
 * Boundaries (amc_b_*, plain C; anim_mc_game.c binds them on the Vita, the tests bind fakes):
 *   animation engine (anim_vita.c / animation_a1.c): clock advance 08945DDC, clip start 0894588C,
 *     pose 0894A5E4, one track's interpolate (interpolator +0x44), a frame's world matrix 08976CA0;
 *   effects manager (fx): spawn 0886B790, the two "finished" questions 0886BCC0 / 0886BD00, release 08869CB0;
 *   character placement 08821098 (frame, physics part, collision position: charctl/physics), reached only
 *     when a non-repeating clip ends with a pending root move (C+0x253);
 *   the attached model component 0880B0AC (C+0x48: effect model / particle emitters, fx subsystem).
 */
#ifndef ANIM_MC_H
#define ANIM_MC_H
#include <stdint.h>

/* ---- boundaries (other subsystems) ---- */
void amc_b_clock(uint32_t interp, float dt);                 /* 08945DDC */
void amc_b_clip_start(uint32_t interp, uint32_t anim);       /* 0894588C */
void amc_b_pose(uint32_t hierarchy);                         /* 0894A5E4 */
void amc_b_interpolate(uint32_t fn, uint32_t out, uint32_t left, uint32_t right, uint32_t data, float time);   /* interpolator +0x44 */
uint32_t amc_b_frame_ltm(uint32_t frame);                    /* 08976CA0: the frame's world matrix (synced) */
uint32_t amc_b_fx_spawn(uint32_t def, uint32_t owner, uint32_t chr, uint32_t bone, uint32_t *slot);   /* 0886B790 with the
                                                                * owner callbacks of 0880687C: slots filled, *slot the first */
int amc_b_fx_finished(uint32_t slot);                        /* 0886BCC0 || 0886BD00 */
void amc_b_fx_release(uint32_t slot);                        /* 08869CB0 */
void amc_b_place(uint32_t chr, const float m[16]);           /* vtable +0x24 = 08821098 (every character class) */
void amc_b_attached(uint32_t component, uint32_t msg);       /* 0880B0AC */

/* ---- native ---- */
void amc_tick(uint32_t chr, uint32_t msg);                   /* 088048FC */
void amc_advance(uint32_t chr, float dt);                    /* 08804700 */
void amc_seek(uint32_t interp, float time);                  /* 08945C44 */
void amc_step_back(uint32_t interp, float back);             /* 08945A54 */
void amc_blend_layers(float t, uint32_t out, uint32_t from, uint32_t to);   /* 08945C98 */
void amc_root_motion(uint32_t chr);                          /* 088041D4 */
void amc_events(uint32_t chr);                               /* 088070E0 */
void amc_events_stop(uint32_t chr, int all);                 /* 08806AD0 */
void amc_owner_register(uint32_t chr);                       /* 088067C8(*089EE100, chr) */
void amc_bone_bounds(uint32_t self);                         /* 0880B9B8 */
/* Interpolator callbacks: 1 = handled (*keep = the callback's answer: 0 clears the slot), 0 = not one of
 * the game's callbacks (amc_stat.cb_unknown counts it; see anim_mc.c). */
int amc_callback(uint32_t fn, uint32_t interp, uint32_t data, int *keep);

typedef struct {
    unsigned long long advance, clock, fades, fade_ends, seeks, step_backs, poses, events_fired, fx_spawned,
        fx_released, bounds, callbacks, cb_unknown, places, blend_unknown;
} amc_stats;
extern amc_stats amc_stat;

/* Guest addresses the code reads. */
#define AMC_G_RUNNING   0x089F7A90u   /* u8: the game is running (08911CA8) */
#define AMC_G_FXMGR     0x089EECC0u   /* effects manager */
#define AMC_G_OWNERS    0x089EE100u   /* effect owner registry (088067C8) */
#define AMC_G_RW_ENGINE 0x08CF8634u   /* RwEngineInstance */
#define AMC_G_RW_MATOFS 0x08D8AB60u   /* matrix module offset (flags word +4) */
#define AMC_MSG_TICK    0x08D8AC88u   /* *: iMsgRunningTick id */
#endif
