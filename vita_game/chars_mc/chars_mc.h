/* chars_mc: the per-frame update of plain enemies (CEnemyBehaviour) run on
 * CPU0-CPU2 at once (F4, 2026-11-20). See chars_mc.c for the design.
 *
 * Game-thread entry points (both on the game thread only):
 *   sho_chars_mc_defer(C, dt)  from the wrapper of 08826D94 (character update),
 *       before sho_mon_tick: 1 = this character's update is taken (deferred to
 *       the next flush, or skipped while a debug freeze is on), 0 = not a plain
 *       enemy / switched off: run the existing path.
 *   sho_chars_mc_flush()       at the entry of the physics step 0889DD80 (end of
 *       the iMsgRunningTick send of this substep) and at the end of the tick
 *       088DAD30 (safety): runs every deferred update. It calls guest code (the
 *       queued services) and moves r_sp / r_ra / argument registers: the caller
 *       saves and restores psp_cpu around it.
 * SHO_CHARS_MC=0 in the environment (read once) turns the whole path off. */
#ifndef SHO_CHARS_MC_H
#define SHO_CHARS_MC_H
#include <stdint.h>
int sho_chars_mc_defer(uint32_t chr, float dt);
void sho_chars_mc_flush(void);
/* Host tests: 1 = force every item onto the serial path (reference of the
 * same code), 0 = normal. */
extern int sho_chars_mc_force_serial;
/* Drop every monster's host state and pending update (host tests; a level
 * change does not need it: unseen monsters age out of the table). */
void sho_chars_mc_reset(void);
typedef struct {
    uint64_t flushes, items, par, serial, cmds, violations, overflow, spans_marked;
    uint64_t why[12];         /* serial reasons, CM_WHY_* in chars_mc.c */
    uint64_t us_par, us_apply;
} sho_chars_mc_stats_t;
extern sho_chars_mc_stats_t sho_chars_mc_stats;
#endif
