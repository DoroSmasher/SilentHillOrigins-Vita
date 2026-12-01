#ifndef SHO_NATIVE_GAME_FRAME_H
#define SHO_NATIVE_GAME_FRAME_H
#include "native_scene_route.h"
#include "native_game_scene.h"
typedef struct {
 native_game_reader reader;native_route_owner route_owner;
 native_scene_pool *frames;native_game_scene_scratch *scratch;
 /* Under the object/resource epoch. Fill native world/actor/fog references;
    frame/camera identity are fixed by this owner, not chosen by callback. */
 int (*build)(void *,uint32_t zone,uint32_t view,native_game_frame_request *);
 /* Outside the source epoch. Actual GXM owner opens/clears scene, uses
    native_frame_gxm_submit and actual completion; resources remain leased. */
 int (*submit)(void *,uint32_t view,native_scene_lease);
 void *context;
 native_scene_route route;
 uint32_t zone_object;char zone_name[48];
 uint64_t scene_revision,frame_revision;
 int error;unsigned armed;
} native_game_frame_owner;
int native_game_frame_arm(native_game_frame_owner *);
int native_game_frame_disarm(native_game_frame_owner *);
/* Stream loader calls on same-address reload as well as scene replacement. */
int native_game_frame_scene_changed(void);
/* Entry08880834 typed bridge:0 executes original body;1 fully handled Intro;
   negative must stop the frame and never call original Intro rendering. */
int native_game_frame_render(uint32_t zone_manager,uint32_t view);
#endif
