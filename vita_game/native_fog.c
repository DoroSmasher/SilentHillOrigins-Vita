#include "native_fog.h"
#include <math.h>
#include <float.h>
#include <string.h>

static int finite_values(const float *p,size_t n){
 for(size_t i=0;i<n;i++)if(!isfinite(p[i]))return 0;
 return 1;
}
int native_fog_camera_valid(const native_fog_camera *c){
 if(!c||!c->revision||!finite_values(c->view_projection,16)||
    !finite_values(c->right,3)||!finite_values(c->up,3))return 0;
 float rr=0,uu=0,ru=0;
 for(unsigned i=0;i<3;i++){rr+=c->right[i]*c->right[i];uu+=c->up[i]*c->up[i];ru+=c->right[i]*c->up[i];}
 if(fabsf(rr-1)>0.001f||fabsf(uu-1)>0.001f||fabsf(ru)>0.001f)return 0;
 /* A cleared/uninitialized projection must not publish a full-screen quad. */
 float magnitude=0;for(unsigned i=0;i<16;i++)magnitude+=fabsf(c->view_projection[i]);
 return isfinite(magnitude)&&magnitude>0;
}
static int material_valid(const native_fog_material *m){
 return m&&m->texture_asset&&m->texture_revision&&finite_values(m->uv_rect,4)&&
  m->uv_rect[0]>=0&&m->uv_rect[1]>=0&&m->uv_rect[2]<=1&&m->uv_rect[3]<=1&&
  m->uv_rect[0]<m->uv_rect[2]&&m->uv_rect[1]<m->uv_rect[3];
}
static int particle_valid(const native_fog_particle *p){
 if(!finite_values(p->centre,3)||!finite_values(p->half_size,2)||!finite_values(p->colour,4)||
    p->half_size[0]<0||p->half_size[1]<0)return 0;
 for(unsigned i=0;i<4;i++)if(p->colour[i]<0||p->colour[i]>1)return 0;
 return 1;
}
static int projection_safe(const native_fog_camera *c,const native_fog_particle *p){
 for(unsigned row=0;row<4;row++){
  double bound=fabs((double)c->view_projection[12+row]);
  for(unsigned k=0;k<3;k++){
   double extent=fabs((double)p->centre[k])+fabs((double)c->right[k])*p->half_size[0]+fabs((double)c->up[k])*p->half_size[1];
   bound+=extent*fabs((double)c->view_projection[k*4+row]);
  }
  if(bound>(double)FLT_MAX/16)return 0;
 }
 return 1;
}
static float field_noise(const float *table,float x,float y){
 float fx=floorf(x),fy=floorf(y),u=x-fx,v=y-fy;
 int ix=(int)fmodf(fx,64),iy=(int)fmodf(fy,64);if(ix<0)ix+=64;if(iy<0)iy+=64;
 unsigned x0=(unsigned)ix,y0=(unsigned)iy,x1=(x0+1)&63u,y1=(y0+1)&63u;
 float a=table[y0*64+x0]*(1-u)+table[y0*64+x1]*u;
 float b=table[y1*64+x0]*(1-u)+table[y1*64+x1]*u;
 return a*(1-v)+b*v;
}
int native_fog_update(native_fog_particle *p,unsigned count,const native_fog_field *f,
 float dt,native_fog_particle *scratch,size_t capacity){
 if(!f||!isfinite(dt)||dt<0||!finite_values(f->centre,3)||!finite_values(f->half_extent,3)||
    !finite_values(f->velocity,3)||!isfinite(f->noise_scale)||!finite_values(f->noise_offset,2)||
    !isfinite(f->turbulence)||(!p&&count)||(!scratch&&count))return NATIVE_FOG_BAD_INPUT;
 if(count>NATIVE_FOG_MAX_PARTICLES||capacity<count)return NATIVE_FOG_CAPACITY;
 size_t bytes=(size_t)count*sizeof *p;uintptr_t a=(uintptr_t)p,b=(uintptr_t)scratch;
 if(bytes&&(bytes>UINTPTR_MAX-a||bytes>UINTPTR_MAX-b||(a<b+bytes&&b<a+bytes)))return NATIVE_FOG_BAD_INPUT;
 for(unsigned k=0;k<3;k++)if(!(f->half_extent[k]>0)||!isfinite(2*f->half_extent[k]))return NATIVE_FOG_BAD_INPUT;
 if(f->noise64&&!finite_values(f->noise64,64*64))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<count;i++){
  if(!particle_valid(p+i))return NATIVE_FOG_BAD_INPUT;
  scratch[i]=p[i];float velocity[3]={f->velocity[0],f->velocity[1],f->velocity[2]};
  if(f->noise64&&f->turbulence!=0){
   float x=p[i].centre[0]*f->noise_scale+f->noise_offset[0];
   float y=p[i].centre[2]*f->noise_scale+f->noise_offset[1];
   if(!isfinite(x)||!isfinite(y))return NATIVE_FOG_BAD_INPUT;
   velocity[1]+=field_noise(f->noise64,x,y)*f->turbulence;
  }
  for(unsigned k=0;k<3;k++){
   float width=2*f->half_extent[k],low=f->centre[k]-f->half_extent[k];
   float advanced=p[i].centre[k]+velocity[k]*dt;
   float relative=advanced-low;if(!isfinite(advanced)||!isfinite(relative))return NATIVE_FOG_BAD_INPUT;
   float wrapped=fmodf(relative,width);if(wrapped<0)wrapped+=width;
   scratch[i].centre[k]=low+wrapped;
   if(!isfinite(scratch[i].centre[k]))return NATIVE_FOG_BAD_INPUT;
  }
 }
 if(count)memcpy(p,scratch,bytes);
 return NATIVE_FOG_OK;
}
int native_fog_capture(native_fog_frame *dst,uint64_t frame_id,
 const native_fog_camera *camera,const native_fog_material *material,
 const native_fog_particle *particles,unsigned count){
 if(!dst||!frame_id||!native_fog_camera_valid(camera)||!material_valid(material)||(!particles&&count))return NATIVE_FOG_BAD_INPUT;
 if(count>NATIVE_FOG_MAX_PARTICLES)return NATIVE_FOG_CAPACITY;
 for(unsigned i=0;i<count;i++)if(!particle_valid(particles+i)||!projection_safe(camera,particles+i))return NATIVE_FOG_BAD_INPUT;
 /* Validate before writing. Publication belongs to the enclosing scene frame,
    rather than a second queue which could pair fog with another camera. */
 dst->frame_id=frame_id;dst->camera=*camera;dst->material=*material;dst->count=count;
 if(count)memmove(dst->particles,particles,(size_t)count*sizeof *particles);
 return NATIVE_FOG_OK;
}
native_fog_view native_fog_frame_view(const native_fog_frame *f){
 if(!f)return (native_fog_view){0};
 return (native_fog_view){f->frame_id,&f->camera,&f->material,f->particles,f->count};
}
int native_fog_view_validate(const native_fog_view *f,uint64_t frame_id,uint64_t camera_revision){
 if(!f||f->count>NATIVE_FOG_MAX_PARTICLES||(!f->particles&&f->count)||!native_fog_camera_valid(f->camera)||!material_valid(f->material))return NATIVE_FOG_BAD_INPUT;
 if(!frame_id||frame_id!=f->frame_id||camera_revision!=f->camera->revision)return NATIVE_FOG_FRAME_MISMATCH;
 for(unsigned k=0;k<f->count;k++)if(!particle_valid(f->particles+k)||!projection_safe(f->camera,f->particles+k))return NATIVE_FOG_BAD_INPUT;
 return NATIVE_FOG_OK;
}
int native_fog_validate(const native_fog_frame *f,uint64_t frame_id,uint64_t revision){
 native_fog_view v=native_fog_frame_view(f);return native_fog_view_validate(&v,frame_id,revision);
}
int native_fog_view_build(const native_fog_view *f,uint64_t frame_id,
 uint64_t camera_revision,uint64_t texture_asset,uint64_t texture_revision,
 native_fog_vertex *v,size_t vc,uint16_t *ix,size_t ic,unsigned *quads){
 if(!quads)return NATIVE_FOG_BAD_INPUT;
 *quads=0;
 int valid=native_fog_view_validate(f,frame_id,camera_revision);if(valid<0)return valid;
 if(texture_asset!=f->material->texture_asset||texture_revision!=f->material->texture_revision)return NATIVE_FOG_ASSET_MISMATCH;
 if(f->count&&(!v||!ix))return NATIVE_FOG_BAD_INPUT;
 /* Require the worst-case capacity. Refusal never publishes a partial effect. */
 if(vc<(size_t)f->count*4||ic<(size_t)f->count*6)return NATIVE_FOG_CAPACITY;
 unsigned out=0;
 for(unsigned k=0;k<f->count;k++){
  const native_fog_particle *p=f->particles+k;
  if(p->half_size[0]==0||p->half_size[1]==0||p->colour[3]==0)continue;
  for(unsigned j=0;j<4;j++){
   native_fog_vertex *a=v+out*4+j;
   memcpy(a->centre,p->centre,sizeof a->centre);memcpy(a->half_size,p->half_size,sizeof a->half_size);
   memcpy(a->colour,p->colour,sizeof a->colour);
   a->corner[0]=(j&1)?1:-1;a->corner[1]=(j&2)?-1:1;
   a->uv[0]=f->material->uv_rect[(j&1)?2:0];a->uv[1]=f->material->uv_rect[(j&2)?3:1];
  }
  const unsigned base=out*4;const unsigned corners[6]={0,1,2,2,1,3};
  for(unsigned j=0;j<6;j++)ix[out*6+j]=(uint16_t)(base+corners[j]);
  out++;
 }
 *quads=out;return NATIVE_FOG_OK;
}
int native_fog_build(const native_fog_frame *f,uint64_t id,uint64_t camera,uint64_t asset,uint64_t revision,
 native_fog_vertex *v,size_t vc,uint16_t *ix,size_t ic,unsigned *quads){
 native_fog_view view=native_fog_frame_view(f);return native_fog_view_build(&view,id,camera,asset,revision,v,vc,ix,ic,quads);
}
