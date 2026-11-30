/* Inside the Vita RenderWare driver only: what vrw_draw.c gives the driver's other parts
 * (vrw_sprites.c) of the frame it records. Defined in vrw_draw.c. */
#ifndef VRW_DRAW_INT_H
#define VRW_DRAW_INT_H
#include <stdint.h>
#include "vrw_job.h"

/* the state of a 2D draw from the current render states (as an Im2D draw gets it) */
void vrw_draw_states(vrw_cmd *c, int has_alpha);
/* the current texture raster as an Im2D draw samples it: 1 = c->tex set (c->textured) or no
 * raster set; 0 = the raster cannot be drawn (no texels, a camera texture: counted as Im2D's) */
int vrw_draw_raster(vrw_cmd *c, int *has_alpha);
/* room in this frame's buffers for nv vertices and ni indices (written by the caller, indices
 * from 0 at the first vertex), NULL = full (counted); then the command is appended with them */
vrw_vtx *vrw_draw_reserve(uint32_t nv, uint32_t ni, uint16_t **ix);
int vrw_draw_commit(vrw_cmd *c, uint32_t nv, uint32_t ni);
/* passes this frame can still take */
unsigned vrw_draw_pass_room(void);
/* 1 = the current pass draws into an effect target */
int vrw_draw_in_target(void);
/* F2: the current pass is an effect target with its own depth (it takes the game's draws) */
int vrw_draw_in_depth_target(void);
/* an effect parameter slot for the next commands (the vrw_fx_* state then takes a new slot of
 * its own): 1 = done, *slot set */
int vrw_draw_fx_slot(const vrw_fx_param *p, uint16_t *slot);
/* vrw55: the open light view (vrw_light_view_begin): its view x projection (row vectors) and, when w
 * and h are given, its rectangle's size; NULL = none open */
const float *vrw_draw_light_view(uint32_t *w, uint32_t *h);
#endif
