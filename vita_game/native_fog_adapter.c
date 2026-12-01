#include "native_fog_adapter.h"
#include <math.h>
#include <string.h>
static int read_data(const native_fog_adapter *a,uint32_t address,void *out,size_t bytes){
 return a&&a->read&&address>=a->address_min&&address<a->address_limit&&bytes<=a->address_limit-address&&a->read(a->context,address,out,bytes)==0;
}
static uint32_t u32(const unsigned char *p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static float f32(const unsigned char *p){uint32_t n=u32(p);float f;memcpy(&f,&n,4);return f;}
int native_fog_import_camera(const native_fog_adapter *a,uint32_t object,uint64_t id,uint64_t revision,
 const float origin[3],unsigned orthographic,unsigned reverse,native_fog_capture_context *out){
 if(!out||!origin||!id||!revision||orthographic>1||reverse>1)return NATIVE_FOG_BAD_INPUT;
 unsigned char camera[136],matrix[64];
 if(!read_data(a,object,camera,sizeof camera))return NATIVE_FOG_BAD_INPUT;
 uint32_t frame=u32(camera+4);if(!frame||frame>UINT32_MAX-80||!read_data(a,frame+80,matrix,sizeof matrix))return NATIVE_FOG_BAD_INPUT;
 native_camera_pose p={.revision=revision,.orthographic=orthographic,.reverse_depth=reverse,
  .near_plane=f32(camera+128),.far_plane=f32(camera+132),.view_window={f32(camera+104),f32(camera+108)},.view_offset={f32(camera+120),f32(camera+124)}};
 for(unsigned j=0;j<3;j++){
  p.right[j]=f32(matrix+j*4);p.up[j]=f32(matrix+16+j*4);p.forward[j]=f32(matrix+32+j*4);
  p.position[j]=f32(matrix+48+j*4);p.origin[j]=origin[j];
 }
 native_fog_capture_context result={.frame_id=id,.near_plane=p.near_plane};
 int rc=native_camera_build(&p,&result.camera);if(rc<0)return rc;
 memcpy(result.camera_origin,origin,sizeof result.camera_origin);memcpy(result.camera_position,p.position,sizeof result.camera_position);
 memcpy(result.camera_forward,p.forward,sizeof result.camera_forward);*out=result;return 0;
}
int native_fog_import_field(const native_fog_adapter *a,uint32_t object,const native_fog_capture_context *c,
 native_fog_frame *dst,native_fog_frame *scratch){
 if(!a||!a->asset||!c||!dst||!scratch||dst==scratch||!c->frame_id||!native_fog_camera_valid(&c->camera)||
    !isfinite(c->near_plane)||c->near_plane<0||!isfinite(c->height_offset))return NATIVE_FOG_BAD_INPUT;
 float forward_norm=0;
 for(unsigned j=0;j<3;j++){
  if(!isfinite(c->camera_origin[j])||!isfinite(c->camera_position[j])||!isfinite(c->camera_forward[j]))return NATIVE_FOG_BAD_INPUT;
  forward_norm+=c->camera_forward[j]*c->camera_forward[j];
 }
 if(fabsf(forward_norm-1)>0.001f)return NATIVE_FOG_BAD_INPUT;
 unsigned char data[104];if(!read_data(a,object,data,sizeof data))return NATIVE_FOG_BAD_INPUT;
 uint32_t base=u32(data+76),count=u32(data+80),raster=u32(data+72);
 float height_offset=c->height_offset;uint32_t object_frame=u32(data+56);
 if(object_frame){
  unsigned char value[4];if(object_frame>UINT32_MAX-68||!read_data(a,object_frame+68,value,sizeof value))return NATIVE_FOG_BAD_INPUT;
  height_offset+=f32(value);if(!isfinite(height_offset))return NATIVE_FOG_BAD_INPUT;
 }
 float height=f32(data+88),intensity=f32(data+92),fade=f32(data+96),radius=f32(data+100);
 if(count>NATIVE_FOG_MAX_PARTICLES)return NATIVE_FOG_CAPACITY;
 if(!isfinite(height)||height<0||!isfinite(intensity)||intensity<0||intensity>255||
    !isfinite(fade)||fade<0||fade>height*.5f||!isfinite(radius)||radius<0)return NATIVE_FOG_BAD_INPUT;
 native_fog_material material;
 if(a->asset(a->context,raster,&material)<0)return NATIVE_FOG_ASSET_MISMATCH;
 scratch->frame_id=c->frame_id;scratch->camera=c->camera;scratch->material=material;scratch->count=0;
 if(count&&(!base||base<a->address_min||base>=a->address_limit||(size_t)count*16>a->address_limit-base))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<count;i++){
  unsigned char point[16];if(!read_data(a,base+i*16,point,sizeof point))return NATIVE_FOG_BAD_INPUT;
  float x=f32(point),y=f32(point+4),z=f32(point+8);
  if(!isfinite(x)||!isfinite(y)||!isfinite(z))return NATIVE_FOG_BAD_INPUT;
  float absolute[3]={x,y+height_offset,z};float distance=0;
  for(unsigned j=0;j<3;j++)distance+=(absolute[j]-c->camera_position[j])*c->camera_forward[j];
  if(!isfinite(distance))return NATIVE_FOG_BAD_INPUT;
  if(distance<=c->near_plane)continue;
  float visibility=fminf(1,(distance-c->near_plane)*4);
  if(fade>0)visibility*=fmaxf(0,fminf(1,fminf(y/fade,(height-y)/fade)));
  if(visibility<=0)continue;
  float luminance=intensity/255;
  native_fog_particle *p=scratch->particles+scratch->count++;
  for(unsigned j=0;j<3;j++)p->centre[j]=absolute[j]-c->camera_origin[j];
  p->half_size[0]=p->half_size[1]=radius;
  p->colour[0]=p->colour[1]=p->colour[2]=luminance;p->colour[3]=visibility;
 }
 int rc=native_fog_validate(scratch,c->frame_id,c->camera.revision);if(rc<0)return rc;
 /* No GPU submission/guest writes. Publish only after the entire capture was
    validated; malformed later particles cannot replace a valid old frame. */
 memcpy(dst,scratch,offsetof(native_fog_frame,particles)+(size_t)scratch->count*sizeof(native_fog_particle));
 return 0;
}
int native_fog_import_fields(const native_fog_adapter *a,uint32_t head,const native_fog_capture_context *c,
 native_scene_frame *scene,native_fog_frame *capture,native_fog_frame *scratch){
 if(!a||!c||!scene||!capture||!scratch||capture==scratch||scene->id!=c->frame_id||
    memcmp(&scene->camera,&c->camera,sizeof c->camera)||scene->fog_count>NATIVE_SCENE_FOG_BATCHES||scene->fog_particle_count>NATIVE_FOG_MAX_PARTICLES)return NATIVE_FOG_BAD_INPUT;
 unsigned old_batches=scene->fog_count,old_particles=scene->fog_particle_count,n=0;
 uint32_t seen[NATIVE_SCENE_FOG_BATCHES];int rc=0;
 while(head){
  if(n==NATIVE_SCENE_FOG_BATCHES){rc=NATIVE_FOG_CAPACITY;break;}
  for(unsigned i=0;i<n;i++)if(seen[i]==head){rc=NATIVE_FOG_BAD_INPUT;goto failed;}
  seen[n++]=head;unsigned char next[4];
  if(head>UINT32_MAX-64||!read_data(a,head+64,next,sizeof next)){rc=NATIVE_FOG_BAD_INPUT;break;}
  rc=native_fog_import_field(a,head,c,capture,scratch);if(rc<0)break;
  rc=native_scene_append_fog(scene,capture);if(rc<0)break;
  head=u32(next);
 }
 if(rc==0)return 0;
failed:
 scene->fog_count=old_batches;scene->fog_particle_count=old_particles;return rc;
}
