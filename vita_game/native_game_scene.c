#include "native_game_scene.h"
#include <math.h>
#include <string.h>

static uint32_t word(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static float scalar(const unsigned char *p){uint32_t n=word(p);float f;memcpy(&f,&n,4);return f;}
static int read_object(const native_game_reader *r,uint32_t a,void *out,size_t bytes){
 return a>=r->address_min&&a<r->address_limit&&bytes<=r->address_limit-a&&r->read(r->context,a,out,bytes)==0;
}
static int frame_synced(const native_game_reader *r,uint32_t frame){
 unsigned char bytes[4],flags;
 if(!frame||frame>UINT32_MAX-160||!read_object(r,frame+160,bytes,4))return NATIVE_FOG_BAD_INPUT;
 uint32_t root=word(bytes);
 if(!root||root>UINT32_MAX-3||!read_object(r,root+3,&flags,1))return NATIVE_FOG_BAD_INPUT;
 return flags&1?NATIVE_GAME_DIRTY_FRAME:0;
}
static int matrix_valid(const float *m){
 for(unsigned i=0;i<16;i++)if(!isfinite(m[i]))return 0;
 return m[3]==0&&m[7]==0&&m[11]==0&&m[15]==1;
}
static int model_valid(const native_scene_model *m){
 if(!m->mesh||!m->mesh_revision||!m->material||!m->material_revision||m->bone_count>NATIVE_SCENE_BONES||!matrix_valid(m->world))return 0;
 for(unsigned i=0;i<m->bone_count;i++)if(!matrix_valid(m->bones[i]))return 0;
 return 1;
}
static int append_atomic(const native_game_reader *r,uint32_t object,const unsigned char *header,
 const float origin[3],unsigned groups,native_game_scene_scratch *scratch){
 if(!(header[2]&4)||(header[99]&&!(header[99]&groups)))return 0;
 uint32_t frame=word(header+4),geometry=word(header+24);
 unsigned char raw[64];
 int rc=frame_synced(r,frame);if(rc<0)return rc;
 if(!geometry||frame>UINT32_MAX-80||!read_object(r,frame+80,raw,sizeof raw))return NATIVE_FOG_BAD_INPUT;
 float world[16]={0};world[15]=1;
 for(unsigned col=0;col<4;col++)for(unsigned row=0;row<3;row++)world[col*4+row]=scalar(raw+col*16+row*4);
 for(unsigned row=0;row<3;row++)world[12+row]-=origin[row];
 if(!matrix_valid(world))return NATIVE_FOG_BAD_INPUT;
 native_game_binding binding={0};
 rc=r->resolve(r->context,object,geometry,&binding);if(rc<0)return rc;
 if(binding.part_count>NATIVE_SCENE_MODELS-scratch->frame.model_count)return NATIVE_FOG_CAPACITY;
 if(!binding.parts||!binding.part_count||
    binding.bone_count>NATIVE_GAME_SKELETON_BONES||(binding.bone_count&&!binding.bones))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<binding.bone_count;i++)if(!matrix_valid(binding.bones[i]))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<binding.part_count;i++){
  const native_game_part *part=binding.parts+i;
  if(part->palette_count>NATIVE_SCENE_BONES)return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<part->palette_count;j++){
   if(part->palette[j]>=binding.bone_count)return NATIVE_FOG_BAD_INPUT;
   for(unsigned k=0;k<j;k++)if(part->palette[j]==part->palette[k])return NATIVE_FOG_BAD_INPUT;
  }
  native_scene_model *m=scratch->frame.models+scratch->frame.model_count;
  *m=(native_scene_model){.mesh=part->mesh,.mesh_revision=part->mesh_revision,.material=part->material,.material_revision=part->material_revision,.bone_count=part->palette_count};
  memcpy(m->world,world,sizeof world);
  for(unsigned j=0;j<part->palette_count;j++)memcpy(m->bones[j],binding.bones[part->palette[j]],sizeof m->bones[j]);
  if(!model_valid(m))return NATIVE_FOG_BAD_INPUT;
  scratch->frame.model_count++;
 }
 scratch->atomic_count++;return 0;
}
static int append_clump(const native_game_reader *r,uint32_t clump,const float origin[3],unsigned groups,native_game_scene_scratch *scratch){
 if(clump>UINT32_MAX-8)return NATIVE_FOG_BAD_INPUT;
 uint32_t sentinel=clump+8;unsigned char list[8];
 if(!read_object(r,sentinel,list,sizeof list))return NATIVE_FOG_BAD_INPUT;
 uint32_t link=word(list),tail=word(list+4),previous=sentinel;
 while(link!=sentinel){
  if(link<64||scratch->visited_count==NATIVE_SCENE_MODELS)return NATIVE_FOG_BAD_INPUT;
  for(unsigned i=0;i<scratch->visited_count;i++)if(scratch->visited[i]==link)return NATIVE_FOG_BAD_INPUT;
  scratch->visited[scratch->visited_count++]=link;
  unsigned char object[100];
  if(!read_object(r,link-64,object,sizeof object)||word(object+68)!=previous)return NATIVE_FOG_BAD_INPUT;
  int rc=append_atomic(r,link-64,object,origin,groups,scratch);if(rc<0)return rc;
  previous=link;link=word(object+64);
 }
 return previous==tail?0:NATIVE_FOG_BAD_INPUT;
}
int native_game_scene_publish(const native_game_reader *r,const native_game_frame_request *request,
 native_scene_pool *pool,native_game_scene_scratch *scratch,native_scene_lease *out){
 if(!r||!r->read||!r->begin_read||!r->end_read||!r->resolve||r->address_min>=r->address_limit||
    !request||!pool||!scratch||!out||!request->frame_id||!request->camera_revision||
    request->clump_count>NATIVE_GAME_MAX_CLUMPS||(request->clump_count&&!request->clumps)||
    request->world_model_count>NATIVE_SCENE_MODELS||(request->world_model_count&&!request->world_models)||
    request->fog_count>NATIVE_SCENE_FOG_BATCHES||(request->fog_count&&!request->fog_batches))return NATIVE_FOG_BAD_INPUT;
 if(!request->atomic_group_mask||request->atomic_group_mask>255)return NATIVE_FOG_BAD_INPUT;
 /* Prevent scratch aliasing a writable or GPU-owned pool slot. */
 uintptr_t p=(uintptr_t)pool,s=(uintptr_t)scratch;
 if(p>UINTPTR_MAX-sizeof *pool||s>UINTPTR_MAX-sizeof *scratch||(s<p+sizeof *pool&&p<s+sizeof *scratch))return NATIVE_FOG_BAD_INPUT;
 int rc=r->begin_read(r->context);if(rc<0)return rc;
 unsigned char camera_frame[4];
 if(request->camera_object>UINT32_MAX-4||!read_object(r,request->camera_object+4,camera_frame,4)){rc=NATIVE_FOG_BAD_INPUT;goto done;}
 rc=frame_synced(r,word(camera_frame));if(rc<0)goto done;
 native_fog_adapter camera_reader={.read=r->read,.context=r->context,.address_min=r->address_min,.address_limit=r->address_limit};
 native_fog_capture_context camera;
 rc=native_fog_import_camera(&camera_reader,request->camera_object,request->frame_id,request->camera_revision,
                            request->origin,request->orthographic,request->reverse_depth,&camera);
 if(rc<0)goto done;
 scratch->frame.id=request->frame_id;scratch->frame.camera=camera.camera;
 scratch->frame.model_count=scratch->frame.fog_count=scratch->frame.fog_particle_count=0;
 scratch->visited_count=scratch->atomic_count=0;
 for(unsigned i=0;i<request->world_model_count;i++){
  const native_scene_model *m=request->world_models+i;
  if(!model_valid(m)){rc=NATIVE_FOG_BAD_INPUT;goto done;}
  native_scene_model *dest=scratch->frame.models+scratch->frame.model_count++;*dest=*m;
  for(unsigned j=0;j<3;j++)dest->world[12+j]-=request->origin[j];
  if(!model_valid(dest)){rc=NATIVE_FOG_BAD_INPUT;goto done;}
 }
 for(unsigned i=0;i<request->clump_count;i++){
  rc=append_clump(r,request->clumps[i],request->origin,request->atomic_group_mask,scratch);if(rc<0)goto done;
 }
 for(unsigned i=0;i<request->fog_count;i++){
  if(!request->fog_batches[i]){rc=NATIVE_FOG_BAD_INPUT;goto done;}
  rc=native_scene_append_fog(&scratch->frame,request->fog_batches[i]);if(rc<0)goto done;
 }
 native_scene_frame *frame;native_scene_lease lease;
 rc=native_scene_begin(pool,request->frame_id,&camera.camera,&lease,&frame);if(rc<0)goto done;
 /* Publish while the read epoch still pins exact resource bindings. No
    mutable object pointer or game address survives in the renderer frame. */
 frame->model_count=scratch->frame.model_count;frame->fog_count=scratch->frame.fog_count;
 frame->fog_particle_count=scratch->frame.fog_particle_count;
 memcpy(frame->models,scratch->frame.models,(size_t)frame->model_count*sizeof *frame->models);
 memcpy(frame->fog_batches,scratch->frame.fog_batches,(size_t)frame->fog_count*sizeof *frame->fog_batches);
 memcpy(frame->fog_particles,scratch->frame.fog_particles,(size_t)frame->fog_particle_count*sizeof *frame->fog_particles);
 rc=native_scene_publish(pool,lease);
 if(rc<0)native_scene_abort(pool,lease);else *out=lease;
done:
 r->end_read(r->context);return rc;
}
