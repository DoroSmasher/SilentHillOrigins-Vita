#ifndef SHO_FX_MC_H
#define SHO_FX_MC_H
/* F2-MC (2026-11-20): the effect manager's per-frame slot loop (game 08869E70, inside
 * 0886A1AC's tick branch) split into phases so the per-slot work of most effects runs
 * on CPU0, CPU1 and CPU2 at once (vita_game/jobs/sho_jobs.c). fx_mc.c has the details.
 *
 * sho_fxmc_tick(manager, camera, dt, serial, done, max_done)
 *   replaces the slot loop of hot_c_native.c fx_tick (from "uint32_t slot = manager +
 *   FM_SLOTS" to the end of the for loop). Game thread only, guest token held.
 *   serial(manager, slot, camera, dt): the caller's old per-slot path (sho_fxn_slot,
 *   else the generated 0886982C); fx_mc calls it on the game thread, in slot order,
 *   for every slot it does not tick itself.
 *   done[]: the slots with +0x2C set after their tick, in slot order (as 08869E70's
 *   local list); the return value is their number. The caller runs the end callbacks
 *   (+0x4C) and the release 08869CB0 over them as before.
 * 0 from SHO_FIX_FXMC or a build without fx_mc.o: the caller keeps its loop. */
#include <stdint.h>
#ifndef SHO_FIX_FXMC
#define SHO_FIX_FXMC 1
#endif
typedef void (*sho_fxmc_serial_fn)(uint32_t manager, uint32_t slot, uint32_t camera, float dt);
unsigned sho_fxmc_tick(uint32_t manager, uint32_t camera, float dt, sho_fxmc_serial_fn serial, uint32_t *done, unsigned max_done);
/* 1 (default): the jobs spread the parallel phases; 0: same phases inline on CPU0 (A/B) */
extern volatile int sho_fxmc_parallel;
/* PTX-MC: 1 (default): a slot's particle handle runs in X when R clears it (fx_mc/ptx_mc.h);
 * 0: in the tail on CPU0 as before (A/B) */
extern volatile int sho_fxmc_ptx_parallel;
/* FXUV (2026-11-21): 1 (default): material UV animations (RpUVAnim 0x1C0 / 0x1C1) are
 * advanced by fx_mc like the colour ones, so such a slot takes the PAR lane; 0: the slot
 * takes the old path (reason mat_format). Set once from ux0:data/sho_native/fx_old.txt
 * ("1" = 0) at the first tick; every 32nd tick runs the old path anyway (PERF FXUV). */
extern volatile int sho_fxmc_uv;
/* FXCLIPX (2026-11-21): 1 (default): a PAR slot's clip (anim_vita.c va_effect_clip: advance,
 * pose, billboards) runs in its X job when nothing before it in slot order can see the
 * difference (fx_mc.c fm_clip_plan); the tail makes its dirty-frame link. 0: every clip in
 * the tail on CPU0 as before. Set once from ux0:data/sho_native/fxclip_old.txt ("1" = 0);
 * every 64th tick runs the old way anyway (PERF FXCLIP cpu0 old). */
extern volatile int sho_fxmc_clipx;
/* FXWAVE (2026-11-21): 1 (default): after the tail of a slot that stops FXCLIPX (SERIAL, a
 * clip kept in the tail), the clips up to the next such slot run as one more wave of jobs
 * (fx_mc.c fm_wave). 0: they stay in the tail. ux0:data/sho_native/fxwave_old.txt ("1" = 0). */
extern volatile int sho_fxmc_wave;
/* FXLEAN (2026-11-21): 1 (default): X advances the material animations from the plan's list
 * (no second walk of the clone's atomics). ux0:data/sho_native/fxlean_old.txt ("1" = 0). */
extern volatile int sho_fxmc_lean;
#endif
