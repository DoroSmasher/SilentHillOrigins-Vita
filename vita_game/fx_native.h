#ifndef SHO_FX_NATIVE_H
#define SHO_FX_NATIVE_H
/* F2 (2026-11-18): the effect manager's per-slot tick as Vita C (fx_native.c).
 * hot_c_native.c's tick loop (08869E70) offers each live slot here first:
 *   sho_fxn_slot  1: the slot was ticked here; 0: nothing was changed, the caller
 *                 runs its old path (the reason is counted, PERF FXNATIVE).
 *   sho_fxn_tick_end  once per manager tick, after the slots (statistics line). */
#include <stdint.h>
#ifndef SHO_FIX_FXNATIVE
#define SHO_FIX_FXNATIVE 1
#endif
int sho_fxn_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt);
void sho_fxn_tick_end(void);
#endif
