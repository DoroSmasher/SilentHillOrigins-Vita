#ifndef SHO_NATIVE_SCENE_ROUTE_H
#define SHO_NATIVE_SCENE_ROUTE_H
#include <stdint.h>
#include "native_fog_adapter.h"
enum {NATIVE_ROUTE_EXISTING=0,NATIVE_ROUTE_INTRO=1,NATIVE_ROUTE_FAILED=2};
typedef struct {
 native_data_read read;void *context;uint32_t address_min,address_limit;
} native_zone_reader;
/* Reads game zone manager089EF088 -> active zone+12 -> name+140. The caller
   holds the game object epoch. Empty name is boot/menu/no active zone. */
int native_zone_name(const native_zone_reader *,char out[48],uint32_t *zone_object);
typedef struct {
 int (*drain)(void *,unsigned old_path);
 int (*enter_intro)(void *);
 int (*leave_intro)(void *);
 void *context;
} native_route_owner;
typedef struct {
 unsigned path;int error;uint64_t scene_revision;
} native_scene_route;
void native_scene_route_init(native_scene_route *);
/* Serialized owner calls at a frame boundary AFTER the old scene producer
   has stopped. Revision is an owner-issued lifetime token, never an address.
   Unknown zones always use existing Claude/NGX. Exact IntroRoad owns the new
   path; initialization errors latch FAILED and never silently fall back. */
int native_scene_route_update(native_scene_route *,const char *zone,uint64_t scene_revision,const native_route_owner *);
#endif
