#include "native_scene_route.h"
#include <string.h>
static uint32_t word(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int read_value(const native_zone_reader *r,uint32_t address,void *out,unsigned bytes){
 return address>=r->address_min&&address<r->address_limit&&bytes<=r->address_limit-address&&r->read(r->context,address,out,bytes)==0;
}
int native_zone_name(const native_zone_reader *r,char out[48],uint32_t *zone_object){
 if(!r||!r->read||r->address_min>=r->address_limit||!out||!zone_object)return NATIVE_FOG_BAD_INPUT;
 unsigned char value[4];char name[48]={0};uint32_t zone=0;
 if(!read_value(r,0x089ef088u,value,4))return NATIVE_FOG_BAD_INPUT;
 uint32_t manager=word(value);
 if(!manager)goto done;
 if(manager>UINT32_MAX-12||!read_value(r,manager+12,value,4))return NATIVE_FOG_BAD_INPUT;
 zone=word(value);if(!zone)goto done;
 if(zone>UINT32_MAX-140||!read_value(r,zone+140,value,4))return NATIVE_FOG_BAD_INPUT;
 uint32_t address=word(value);if(!address)return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<sizeof name;i++){
  if(address>UINT32_MAX-i||!read_value(r,address+i,name+i,1))return NATIVE_FOG_BAD_INPUT;
  if(!name[i])goto done;
  if((unsigned char)name[i]<32||(unsigned char)name[i]>126)return NATIVE_FOG_BAD_INPUT;
 }
 return NATIVE_FOG_BAD_INPUT; /* unterminated names must not route by prefix */
done:
 memcpy(out,name,sizeof name);*zone_object=zone;return 0;
}
void native_scene_route_init(native_scene_route *r){*r=(native_scene_route){.path=NATIVE_ROUTE_EXISTING};}
int native_scene_route_update(native_scene_route *r,const char *zone,uint64_t revision,const native_route_owner *owner){
 if(!r||!zone||!revision||!owner||!owner->drain||!owner->enter_intro||!owner->leave_intro)return NATIVE_FOG_BAD_INPUT;
 if(r->path==NATIVE_ROUTE_FAILED)return r->error;
 if(r->path>NATIVE_ROUTE_FAILED||revision<r->scene_revision)return NATIVE_FOG_BAD_INPUT;
 unsigned target=strcmp(zone,"IntroRoad")==0?NATIVE_ROUTE_INTRO:NATIVE_ROUTE_EXISTING;
 if(revision==r->scene_revision){return target==r->path?0:NATIVE_FOG_FRAME_MISMATCH;}
 if(target==NATIVE_ROUTE_EXISTING&&r->path==NATIVE_ROUTE_EXISTING){r->scene_revision=revision;return 0;}
 int rc=owner->drain(owner->context,r->path);if(rc<0)goto failed;
 if(r->path==NATIVE_ROUTE_INTRO){rc=owner->leave_intro(owner->context);if(rc<0)goto failed;}
 if(target==NATIVE_ROUTE_INTRO){rc=owner->enter_intro(owner->context);if(rc<0)goto failed;}
 r->path=target;r->scene_revision=revision;return 0;
failed:
 r->path=NATIVE_ROUTE_FAILED;r->error=rc;return rc;
}
