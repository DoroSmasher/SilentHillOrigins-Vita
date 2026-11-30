/* The Vita GXM backend: the picture drawn in more than one scene (step 1 fog, EDITS.md 2).
 * Vita code only: the SDK and the core's vrw_job.h. Nothing here touches the game. */
#ifndef VRW_GXM_KEEP_H
#define VRW_GXM_KEEP_H
#include <psp2/gxm.h>
#include "vrw_job.h"

/* the depth/stencil surface for a scene of the picture: k = -1 its first scene (the commands
 * before the first pass), else the index of a VRW_TARGET_SCENE pass. The picture's depth and
 * stencil are stored at the end of a scene when a later picture scene follows, and loaded at
 * the start of a picture scene that goes on from an earlier one; otherwise `base` as it is
 * (cleared at the start, not stored). Same memory as `base`. */
/* the depth/stencil surface of a picture scene: base, or a descriptor of the same memory that
 * loads it at the start (load: an earlier picture scene of the frame) and / or stores it at the
 * end (store: a later picture scene follows) */
SceGxmDepthStencilSurface *vrw_gxm_keep_variant(SceGxmDepthStencilSurface *base, int load, int store);
/* its counters (VRW GXMFOG ...) */
void vrw_gxm_keep_report(void);
#endif
