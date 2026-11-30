#ifndef SHO_PTX_MC_H
#define SHO_PTX_MC_H
/* PTX-MC (2026-11-20): ptx_native.c's per-set particle update made safe for different
 * particle handles on CPU0, CPU1 and CPU2 at once, for fx_mc.c phase X.
 *
 * Contract (ptx_native.c implements it; fx_mc.c is the caller):
 *   sho_ptx_mc_scan(handle, own_root, emit_dt, refs)   any thread, reads only (no set creation,
 *       no allocation, no game code). Walks the handle's item tree as the update does and
 *       lists the ParticleSets it would write and the frame roots it would read (besides
 *       own_root, the slot's clone root, which fx_mc presyncs in X); the sets of the whole
 *       tree are listed whatever the verdict (fx_mc checks them against every slot). Returns PTXMC_OK,
 *       PTXMC_WARM (a set or its particle buffer does not exist yet, or the tables are not
 *       imported: sho_ptx_mc_prepare on CPU0 first) or PTXMC_NO (stays serial: the native
 *       system is off, a frame root outside the clone is dirty and would need the game's
 *       sync 08979EB8, a parent particle set outside the handle, too many references).
 *   sho_ptx_mc_prepare(handle, own_root, emit_dt, refs)   CPU0 only, serial: as scan, but creates
 *       the missing sets (set_get) and their particle buffers. Returns PTXMC_OK or PTXMC_NO.
 *   sho_ptx_mc_update(handle, emit_dt, sim_dt, st)   any thread, for a handle that scan /
 *       prepare accepted this tick and whose sets / read roots no other job touches: the
 *       same update as sho_ptx_update_handle (088F1E24), its counters into *st, no
 *       sho_prof_fn, no report, no game code (a dirty root is read stale and counted).
 *   sho_ptx_mc_merge(st)                         CPU0: *st into the PERF PTX counters.
 *   sho_ptx_mc_pool_free()                       CPU0: free pool blocks (see below).
 * The particle generator is per set (ptx_native.c "generator"): the result of a handle's
 * update does not depend on which other handles ran before it. */
#include <stdint.h>
enum { PTXMC_OK = 0, PTXMC_WARM = 1, PTXMC_NO = 2 };
enum { PTXMC_SETS = 32, PTXMC_ROOTS = 8 };
typedef struct {
    uint32_t sets[PTXMC_SETS], roots[PTXMC_ROOTS];
    unsigned nsets, nroots;
    int incomplete;   /* more sets than listed (or the game's own system): fx_mc keeps every handle serial */
    unsigned headroom;   /* pool blocks the listed sets can take in this update (emit_dt <= 0: all they lack) */
} sho_ptx_mc_refs;
typedef struct {
    uint32_t updates, items, sims, spawned, stale, missing, pool_full;
    uint32_t us;
} sho_ptx_mc_stats;
int sho_ptx_mc_scan(uint32_t handle, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs);
int sho_ptx_mc_prepare(uint32_t handle, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs);
void sho_ptx_mc_update(uint32_t handle, float emit_dt, float sim_dt, sho_ptx_mc_stats *st);
void sho_ptx_mc_merge(const sho_ptx_mc_stats *st);
/* CPU0: free blocks of the 320-block pool. fx_mc runs particles in X only when the free
 * blocks cover every scanned set's headroom, so no set of the tick can find the pool empty
 * and which job takes a block first cannot change the result. */
unsigned sho_ptx_mc_pool_free(void);
#endif
