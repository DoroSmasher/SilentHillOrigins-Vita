#ifndef SHO_NATIVE_FRAME_GXM_H
#define SHO_NATIVE_FRAME_GXM_H
#include "native_world_gxm.h"
typedef struct {
 native_fog_vertex *fog_vertices;size_t fog_vertex_capacity;
 uint16_t *fog_indices;size_t fog_index_capacity;
} native_frame_storage;
typedef struct {
 native_scene_pool *frames;native_asset_store *assets;
 const native_world_pipeline *world;const native_fog_pipeline *fog;
 native_frame_storage storage[NATIVE_SCENE_SLOTS];
} native_frame_renderer;
typedef struct {native_scene_lease lease;uint64_t frame_id;unsigned world_draws,fog_quads;} native_frame_submission;
/* The native platform opens/clears its scene before this call. This executor
   draws world and fog from the same acquired frame, ends it with the caller's
   actual completion notification, and leases all resources to fence_ticket.
   On any GPU error it deliberately keeps the frame acquired: the platform
   must drain/quarantine it before aborting, never recycle partly submitted input. */
int native_frame_gxm_submit(native_frame_renderer *,SceGxmContext *,const native_fog_scene *,
 const SceGxmNotification *,uint64_t fence_ticket,native_frame_submission *);
int native_frame_gxm_completed(native_frame_renderer *,uint64_t completed_ticket);
#endif
