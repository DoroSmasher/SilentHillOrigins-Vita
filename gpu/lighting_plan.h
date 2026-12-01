/* GPU-independent Origins pass planner. Producer-owned; snapshots are immutable. */
#ifndef SHO_LIGHTING_PLAN_H
#define SHO_LIGHTING_PLAN_H
#include "psprecomp/render.h"
#include <stdint.h>
typedef struct {
 int enabled,mode,active,phase,use_shadows,inspect,forward,forward_mode;
 uint32_t main_target,aux_target;
 float light_vp[16],screen_to_light[16],screen_to_eye[16];
 float light_zs,light_zc,strength,fog_end,fog_range;
 /* Guest square covered by the light-view viewport: 256 in the hallway and
  * hospital, 128 in rooms whose shadow viewport scale is 64. */
 unsigned shadow_size;
 /* Sticky across frames (aux_target resets at each light clear): read by the
  * GE front, which runs ahead of the worker that steps this plan. */
 uint32_t last_aux;
 /* Draw the light clear into SG_SHADOW (route 2, mode 1) instead of skipping it. */
 int gpu_clear;
 /* 256: shadowless variant (truck): the cookie is projected straight onto the
  * main target with depth EQUAL and no light-view pass. cookie_seen marks a
  * cookie draw in this frame, cookie_live one in the previous frame: then the
  * main draws get the beam (no shadows) and the cookie draws are skipped. */
 int cookie_on,cookie_seen,cookie_live,cookie_mode;
 /* 258: confirmed = the previous frame reached phase 5 (seen5). */
 int confirmed,seen5;uint64_t unconfirmed_frames;
 uint64_t cookie_frames,cookie_skips,cookie_beam_draws;
 uint64_t frames,skipped,transfers,restarts,viewport_rejects,beam_draws;
} sho_light_plan;
enum {SHO_LIGHT_CLEAR=1,SHO_CAP_MODEL=1,SHO_CAP_SHADE=2,SHO_CAP_SHADOW=4,SHO_CAP_MANUAL=8};
void sho_light_config(sho_light_plan *p);
int sho_light_step(sho_light_plan *p,uint32_t a,uint32_t s,int f,uint32_t vt,uint32_t t,int tf,int clear,const psp_xform_state *xs,int *action);
int sho_light_transfer(sho_light_plan *p,uint32_t s,uint32_t w,uint32_t h,uint32_t b);
int sho_light_model_ok(unsigned caps,const sho_light_plan *p,const psp_blend_state *b,int fmt);
int sho_light_project(sho_light_plan *p,const psp_xform_state *xs);
int sho_light_view_from(sho_light_plan *p,const psp_xform_state *xs);
int sho_light_from_lamp(sho_light_plan *p,const float lamp[16],const float origin[3],float cone);
#endif
