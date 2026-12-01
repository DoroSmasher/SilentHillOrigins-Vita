/* Native particle sprite preparation. The game's visibility test, fades,
 * 128-sprite batches and existing GE/ngu emitters are preserved. */
#include "a2_host.h"
typedef struct {float x,y,z;uint32_t payload;} particle_position;
typedef struct {uint16_t u,v;uint32_t colour;float x,y,z;} sprite_vertex;
_Static_assert(sizeof(sprite_vertex)==20,"sprite vertex ABI");
static uint32_t grey(float x){uint32_t c=a2_colour_integer(x);return 0xff000000u|c|(c<<8)|(c<<16);}
void sho_prepare_particle_sprites_entry(void){
 const uint32_t object=r_a0;a2_begin(0x0886432cu);
 if(!a2_word(object+0x4c))return;
 uint32_t camera_owner=a2_word(a2_word(0x08cf8634u)),camera=a2_word(camera_owner+4);
 float *m=a2_span(camera,0x4c),size=a2_float(object+0x64);
 const float forward_x=m[12],forward_y=m[13],forward_z=m[14];
 const float plane=-((m[16]*forward_x+m[17]*forward_y)+m[18]*forward_z);
 const float clip=a2_float(camera_owner+0x80),edge=clip+0.5f;
 const float dx=m[8]*size-m[4]*size,dy=m[9]*size-m[5]*size,dz=m[10]*size-m[6]*size;
 const float base_y=a2_float(a2_word(object+0x38)+0x44);
 /* This is the opaque, guest-addressable input to the unchanged setup
  * emitter, not a MIPS execution frame. Preserve untouched fields and the
  * original lifetime/address so its engine-owned references stay valid. */
 const uint32_t saved_sp=r_sp,scratch=saved_sp-252;
 r_sp=saved_sp-336;
 uint8_t *state=a2_span(scratch,156);
 memset(state+24,0,12);memset(state+60,0,12);memset(state+96,0,12);memset(state+108,0,36);
 a2_mark(scratch,156);
 uint32_t setup[]={scratch,3,0,8};
 if(a2_engine(0x0898b854u,setup,4)){
  const uint32_t mode=5;a2_engine(0x0898bcc0u,&mode,1);a2_engine(0x0898b93cu,0,0);
 }
 const uint32_t full_colour=grey(a2_float(object+0x5c));
 uint32_t particles=a2_word(object+0x4c),allocation=0x1400;
 uint32_t buffer=a2_engine(0x08982bc0u,&allocation,1);unsigned visible=0,mapped_count=0;
 const particle_position *source=0;
 sprite_vertex *vertices=a2_span(buffer,0x1400);
 const uint32_t *object_words=a2_span(object,0x68);
 const float *object_floats=(const float*)object_words,*origin=a2_span(0x08d8b580u,12);
 const float fade_top=a2_float(object+0x58)-a2_float(object+0x60);
 for(int32_t i=0;i<(int32_t)object_words[0x50/4];i++){
  unsigned count=object_words[0x50/4];
  if(count>mapped_count){
   if(count>UINT32_MAX/16)psp_unimplemented(particles,"native A2 particle count overflow");
   source=a2_span(particles,count*16);mapped_count=count;
  }
  const particle_position p=source[i];
  const float world_y=base_y+p.y;
  const float depth=((forward_x*p.x+forward_y*world_y)+forward_z*p.z)+plane;
  if(!(clip<depth))continue;
  float fade=1;
  if(depth<edge)fade=(depth-clip)*2;
  const float fade_height=object_floats[0x60/4];
  if(p.y<fade_height)fade=fade*(p.y/fade_height);
  else if(fade_top<p.y)fade=fade*((object_floats[0x58/4]-p.y)/fade_height);
  float x=p.x-origin[0],y=world_y-origin[1],z=p.z-origin[2];
  uint32_t colour=fade==1?full_colour:grey(fade*object_floats[0x5c/4]);
  sprite_vertex *v=vertices+visible*2;
  v[0]=(sprite_vertex){0,0,colour,x-dx,y-dy,z-dz};
  v[1]=(sprite_vertex){0x8000,0x8000,colour,dx+x,dy+y,dz+z};
  visible++;
  if(visible==128){
   a2_mark(buffer,visible*40);uint32_t args[]={6,0x1200019e,visible*2,0,buffer};
   a2_engine(0x08982e6cu,args,5);visible=0;buffer=a2_engine(0x08982bc0u,&allocation,1);
   vertices=a2_span(buffer,0x1400);
  }
 }
 if(visible){
  a2_mark(buffer,visible*40);uint32_t args[]={6,0x1200019e,visible*2,0,buffer};
  a2_engine(0x08982e6cu,args,5);
 }
 r_sp=saved_sp;
}
void psp_func_0886432C(void){sho_prepare_particle_sprites_entry();}
