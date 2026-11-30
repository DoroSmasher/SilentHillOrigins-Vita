#ifndef SHO_FX_END_MC_H
#define SHO_FX_END_MC_H
/* FX-END (2026-11-20, round 2): the end of an effect as Vita C - the part of the effect
 * manager's tick 08869E70 after the slot loop: for every slot that is done, in slot
 * order, its end callback (+0x4C)(slot, +0x5C) and the release 08869CB0(manager, slot).
 * fx_end_mc.c has the call tree and the REA addresses.
 *
 * sho_fxe_end(manager, done, n)   game thread; replaces the end loop of hot_c_native.c
 *     fx_tick. 0 when the native end is off (SHO_FIX_FXEND 0, or the one-time check of
 *     the game's tables failed: RenderWare memory functions / plugin destructors not the
 *     ones REA shows; logged once): the caller keeps its loop. 1: done.
 * sho_fxe_release(manager, slot)  08869CB0 alone (the chained slots +0x60 included).
 * sho_fxe_heap_free(p)            the game's free 089109DC (= RwFree 08910A90): small
 *     pool, medium pool, newlib malloc; shares the guest allocator's structures.
 * Every function writes game memory through psp_write* (write stamps), one thread at a
 * time (the game thread, guest token held), no psp_cpu, no psp_func_*. The two calls into
 * game code that stay are listed in fx_end_mc.c ("Boundary") and counted in
 * sho_fxe_stats. */
#include <stdint.h>
#ifndef SHO_FIX_FXEND
#define SHO_FIX_FXEND 1
#endif
int sho_fxe_end(uint32_t manager, const uint32_t *done, unsigned n);
void sho_fxe_release(uint32_t manager, uint32_t slot);
void sho_fxe_end_callback(uint32_t slot);
void sho_fxe_heap_free(uint32_t p);
int sho_fxe_ready(void);   /* the one-time check; 1 = native end usable */
typedef struct {
    uint64_t ends, releases, chained, callbacks, frees, frees_small, frees_medium, frees_dl, trims;
    uint64_t clumps, atomics, frames, lights, cameras, interps, geo_release, geo_destroy_guest, anim_release_guest;
    uint64_t cb_guest, unknown_dtor, fl_frees, fl_blocks;
    uint64_t ws_unlinks, ties, ptx_forget;   /* vrw191b: atomics unlinked through the host world scene; atomic ties freed here; particle sets told to ptx_native */
} sho_fxe_stats_t;
extern sho_fxe_stats_t sho_fxe_stats;
#endif
