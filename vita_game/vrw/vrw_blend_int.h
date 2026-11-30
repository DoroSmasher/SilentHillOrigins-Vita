/* Inside the Vita RenderWare driver only: vrw_blend.c's part in vrw_draw.c (step 1, blend). */
#ifndef VRW_BLEND_INT_H
#define VRW_BLEND_INT_H
#include <stdint.h>
#include "vrw_job.h"
#include "vrw_blend.h"

/* a RenderWare blend function value (1..11) vrw_state_set may keep; other values counted */
int vrw_blend_factor_ok(uint32_t value);
int vrw_blend_factor_valid(uint32_t value);   /* vrw171 */
/* every draw: the blend equation in force; min / max with factors ONE */
void vrw_blend_cmd(vrw_cmd *c);
/* a 3D draw under an object's own blend: returns the factor of its colour alpha (1 = none) */
float vrw_blend_object(vrw_cmd *c, int *translucent, int own_alpha);
/* a frame's end: back to the render states */
void vrw_blend_frame(void);
/* the VRW BLEND log line (every 300th frame) */
void vrw_blend_report(void);
#endif
