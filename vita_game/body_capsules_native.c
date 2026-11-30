/* Fable A2 (2026-11-02), round 2 (2026-11-20): 088087F8, the per-frame update
 * of a character's collision capsules (SHO_BODY_CAPSULES_NATIVE=1; build.py
 * renames the generated psp_func_088087F8 to body_capsules_reference_088087F8,
 * which nothing calls any more).
 *
 * The update itself is services_mc.c svc_capsules_step (plain C; the native
 * enemy path calls it directly). This file is only the entry for the guest
 * callers that remain (0884FE78, 08822CE4: the player / generic character
 * update): it takes a0 and returns. Round 1 called 0899EFA4 / 0899F340 back
 * through the guest ABI and fell back to the generated body when an object
 * did not map; both are gone: the broadphase box goes to the physics C entry
 * g1_broadphase_replace_bounds, the pose (0899F340/0899DB40/08972B04) is
 * services_mc.c's, an unmapped capsule is skipped and counted
 * (sho_svc_stats.unmapped). Why it was not default: build.py adds this object
 * only with SHO_BODY_CAPSULES_NATIVE=1 (every fix_vrw18x profile sets it). */
#include <psprecomp/cpu.h>
#include "services_mc/services_mc.h"
#ifndef SHO_BODY_CAPSULES_NATIVE
#define SHO_BODY_CAPSULES_NATIVE 1
#endif
void body_capsules_reference_088087F8(void);

void psp_func_088087F8(void) {
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
    extern volatile uint32_t sho_prof_fn;
    sho_prof_fn = 0x088087F8u;
#endif
    svc_capsules_step(psp_cpu.r[4]);
}
