#ifndef SHO_NATIVE_INTRO_GAME_H
#define SHO_NATIVE_INTRO_GAME_H
#include "native_frame_gxm.h"
void native_intro_atomic_set(uint32_t,uint32_t);
void native_intro_atomic_destroy(uint32_t);
void native_intro_geometry_destroy(uint32_t);
int native_intro_game_render(uint32_t,uint32_t);
int native_intro_gpu_enter(native_frame_renderer *,native_asset_store *,native_scene_pool *);
int native_intro_gpu_drain(unsigned);
int native_intro_gpu_leave(void);
int native_intro_gpu_submit(native_frame_renderer *,native_scene_lease);
int native_intro_gpu_present(void);
#endif
