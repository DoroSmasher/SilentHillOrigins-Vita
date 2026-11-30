/* The Vita RenderWare driver: one block of GPU-readable memory for effect animation data
 * (FXGPU stage 1, 2026-11-21). Rules: VRW_RULES_RU.md.
 *
 * The caller (the game side, fx_mc/fx_gpu.c) packs an effect's clip keys and its node rig as
 * plain floats and writes them into slots of this block; a later effect vertex program reads
 * them (not built yet: stage 2). The driver only owns the memory: one allocation of the size
 * the first call asks for, GPU read, preferring the GPU's local memory (VRWB_MEM_FAST: CDRAM
 * on the Vita), logged once. A refusal is final (NULL from then on: the caller keeps its data
 * on the CPU side only). Nothing in this file knows what the floats mean. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_driver.h"
#include "vrw_backend.h"

static vrwb_mem KM;
static int km_state;   /* 0 not asked, 1 ready, -1 refused */

void *vrw_fx_keys_block(uint32_t bytes, uint32_t *given){
    if (given) *given = 0;
    if (!km_state) {
        km_state = bytes && vrwb_mem_alloc(&KM, "vrw_fx_keys", bytes, VRWB_MEM_GPU_READ | VRWB_MEM_FAST) && KM.base ? 1 : -1;
        if (km_state < 0 && bytes) km_state = vrwb_mem_alloc(&KM, "vrw_fx_keys", bytes, VRWB_MEM_GPU_READ) && KM.base ? 1 : -1;
        fprintf(stderr, "VRW FXKEYS block bytes=%u result=%s\n", (unsigned)bytes, km_state > 0 ? "ok" : "refused");
        if (km_state > 0) memset(KM.base, 0, KM.bytes);
    }
    if (km_state <= 0) return NULL;
    if (given) *given = KM.bytes;
    return KM.base;
}
