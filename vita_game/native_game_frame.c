#include "native_game_frame.h"
#include <string.h>
static native_game_frame_owner *owner;
static uint32_t word(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int read_value(native_game_frame_owner *o,uint32_t address,void *out,unsigned bytes){
 return address>=o->reader.address_min&&address<o->reader.address_limit&&bytes<=o->reader.address_limit-address&&o->reader.read(o->reader.context,address,out,bytes)==0;
}
int native_game_frame_arm(native_game_frame_owner *o){
 if(owner||!o||o->armed||!o->reader.read||!o->reader.begin_read||!o->reader.end_read||!o->reader.resolve||!o->frames||!o->scratch||
    !o->build||!o->submit||!o->route_owner.drain||!o->route_owner.enter_intro||!o->route_owner.leave_intro)return NATIVE_FOG_BAD_INPUT;
 native_scene_route_init(&o->route);o->zone_object=0;memset(o->zone_name,0,sizeof o->zone_name);
 o->scene_revision=1;o->frame_revision=0;o->error=0;o->armed=1;owner=o;return 0;
}
int native_game_frame_disarm(native_game_frame_owner *o){
 if(!o||owner!=o)return NATIVE_FOG_BAD_INPUT;
 /* Real owner must have drained/left Intro first; never silently release a
    scene with active GPU resource ownership. Failed owner needs explicit
    platform recovery, it cannot be disarmed as a fallback. */
 if(o->route.path!=NATIVE_ROUTE_EXISTING||o->error)return NATIVE_SCENE_BUSY;
 owner=NULL;o->armed=0;return 0;
}
int native_game_frame_scene_changed(void){
 if(!owner)return NATIVE_SCENE_BAD_STATE;
 if(owner->scene_revision==UINT64_MAX){owner->error=NATIVE_FOG_BAD_INPUT;return owner->error;}
 owner->scene_revision++;return 0;
}
/* Borrowed nested epoch: the outer frame owner holds the REAL object and
   resource locks until scene publication has retained its exact leases. */
static int borrowed_begin(void *context){(void)context;return 0;}
static void borrowed_end(void *context){(void)context;}
int native_game_frame_render(uint32_t manager,uint32_t view){
 native_game_frame_owner *o=owner;if(!o)return 0;if(o->error)return o->error;
 char name[48];uint32_t zone;int rc=o->reader.begin_read(o->reader.context);if(rc<0)goto failed;
 native_zone_reader zones={o->reader.read,o->reader.context,o->reader.address_min,o->reader.address_limit};
 rc=native_zone_name(&zones,name,&zone);o->reader.end_read(o->reader.context);if(rc<0)goto failed;
 if(zone!=o->zone_object||strcmp(name,o->zone_name)){
  if(o->scene_revision==UINT64_MAX){rc=NATIVE_FOG_BAD_INPUT;goto failed;}
  o->scene_revision++;o->zone_object=zone;memcpy(o->zone_name,name,sizeof name);
 }
 rc=native_scene_route_update(&o->route,name,o->scene_revision,&o->route_owner);if(rc<0)goto failed;
 if(o->route.path==NATIVE_ROUTE_EXISTING)return 0;
 rc=o->reader.begin_read(o->reader.context);if(rc<0)goto failed;
 /* Revalidate after route preparation/drain (which may have yielded). The
    Intro root must belong to the manager passed to this rendering call. */
 char confirmed[48];uint32_t current;unsigned char value[4];native_game_frame_request request={0};
 rc=native_zone_name(&zones,confirmed,&current);
 if(rc<0||current!=zone||strcmp(name,confirmed)){if(rc>=0)rc=NATIVE_FOG_FRAME_MISMATCH;goto end_read;}
 if(manager>UINT32_MAX-12||!read_value(o,manager+12,value,4)||word(value)!=zone){rc=NATIVE_FOG_FRAME_MISMATCH;goto end_read;}
 if(view>UINT32_MAX-12||!read_value(o,view+12,value,4)||!word(value)){rc=NATIVE_FOG_BAD_INPUT;goto end_read;}
 uint32_t camera=word(value);
 if(o->frame_revision==UINT64_MAX){rc=NATIVE_FOG_BAD_INPUT;goto end_read;}
 rc=o->build(o->context,zone,view,&request);if(rc<0)goto end_read;
 request.frame_id=++o->frame_revision;request.camera_revision=request.frame_id;request.camera_object=camera;
 native_game_reader borrowed=o->reader;borrowed.begin_read=borrowed_begin;borrowed.end_read=borrowed_end;
 native_scene_lease lease;
 rc=native_game_scene_publish(&borrowed,&request,o->frames,o->scratch,&lease);
 o->reader.end_read(o->reader.context);if(rc<0)goto failed;
 rc=o->submit(o->context,view,lease);if(rc<0)goto failed;
 return 1;
end_read:
 o->reader.end_read(o->reader.context);
failed:
 o->error=rc;o->route.path=NATIVE_ROUTE_FAILED;o->route.error=rc;return rc;
}
