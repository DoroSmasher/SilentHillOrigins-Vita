/* The Vita GXM backend: the picture drawn in more than one scene (step 1 fog; vrw_gxm_keep.h).
 * Rules: VRW_RULES_RU.md.
 *
 * A frame whose picture is interrupted by a pass into an effect target (the fog mask) goes on
 * drawing the picture in a second scene (core: vrw_fx_resume_picture). GXM keeps a colour
 * surface's texels between scenes (the memory is the surface), but a depth/stencil surface only
 * when asked: the scene before stores it, the scene after loads it. Three more descriptors of
 * the same memory do that (store; load; load and store); a frame without such passes uses the
 * base surface unchanged (cleared at the start, never stored), as before. */
#include <stdint.h>
#include <stdio.h>
#include <psp2/gxm.h>
#include "vrw_job.h"
#include "vrw_gxm_keep.h"

static SceGxmDepthStencilSurface V[4];   /* bit 0: store at the end, bit 1: load at the start */
static const SceGxmDepthStencilSurface *made_from;
static uint64_t scenes_kept, stores, loads;

SceGxmDepthStencilSurface *vrw_gxm_keep_variant(SceGxmDepthStencilSurface *base, int load, int store){
    const unsigned v = (load ? 2u : 0u) | (store ? 1u : 0u);
    if (!base || !v) return base;
    if (made_from != base) {
        for (unsigned i = 1; i < 4u; i++) {
            V[i] = *base;
            sceGxmDepthStencilSurfaceSetForceStoreMode(&V[i], i & 1u ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
            sceGxmDepthStencilSurfaceSetForceLoadMode(&V[i], i & 2u ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        }
        made_from = base;
    }
    scenes_kept++; stores += v & 1u; loads += v >> 1;
    return &V[v];
}

void vrw_gxm_keep_report(void){
    fprintf(stderr, "VRW GXMKEEP picture_scenes_kept=%llu depth_stores=%llu depth_loads=%llu\n",
            (unsigned long long)scenes_kept, (unsigned long long)stores, (unsigned long long)loads);
}
