/* Ordinary game owner: immutable native assets, live object matrices and pose.
   No draw callback, GU state, command list or CPU vertex packing is consumed. */
#include "native_intro_game.h"
#include "native_game_frame.h"
#include "native_gpu_vita.h"
#include "native_intro_assets.h"
#include <psprecomp/mem.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum {INTRO_OBJECTS=1024};
static struct {uint32_t object,geometry;} objects[INTRO_OBJECTS];
static _Atomic int track_error;
static _Atomic unsigned epoch;
static native_game_frame_owner *owner;
static native_asset_store *assets;
static native_scene_model *models;
static native_frame_renderer renderer;
static native_gpu_vita gpu_owner;
static native_gpu_allocator allocator;
static native_mesh_binding bindings[512];
static native_fog_frame *fog_values,*fog_scratch;
static const native_fog_frame *fog_batches[NATIVE_SCENE_FOG_BATCHES];
static uint32_t fog_rasters[NATIVE_SCENE_FOG_BATCHES];
static unsigned fog_raster_count,loaded,fog_enabled=1,stick_held;
static uint32_t camera_frame,camera_root;static float camera_matrix[16];
static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
void native_intro_atomic_set(uint32_t object,uint32_t geometry){
 unsigned expected=0;if(!atomic_compare_exchange_strong(&epoch,&expected,2)){track_error=-101;return;}
 if(!object){track_error=-102;atomic_store(&epoch,0);return;}
 unsigned empty=INTRO_OBJECTS;
 for(unsigned i=0;i<INTRO_OBJECTS;i++){
  if(objects[i].object==object){objects[i].geometry=geometry;atomic_store(&epoch,0);return;}
  if(!objects[i].object)empty=i;
 }
 if(!geometry){atomic_store(&epoch,0);return;}
 if(empty==INTRO_OBJECTS){track_error=-102;atomic_store(&epoch,0);return;}
 objects[empty].object=object;objects[empty].geometry=geometry;
 atomic_store(&epoch,0);
}
void native_intro_atomic_destroy(uint32_t object){
 unsigned expected=0;if(!atomic_compare_exchange_strong(&epoch,&expected,2)){track_error=-101;return;}
 for(unsigned i=0;i<INTRO_OBJECTS;i++)if(objects[i].object==object)objects[i].object=objects[i].geometry=0;
 atomic_store(&epoch,0);
}
void native_intro_geometry_destroy(uint32_t geometry){
 unsigned expected=0;if(!atomic_compare_exchange_strong(&epoch,&expected,2)){track_error=-101;return;}
 for(unsigned i=0;i<INTRO_OBJECTS;i++)if(objects[i].geometry==geometry)objects[i].object=objects[i].geometry=0;
 atomic_store(&epoch,0);
}
static int raw(uint32_t address,void *out,size_t bytes){
 if(address<PSP_RAM_BASE||address>=PSP_RAM_BASE+PSP_RAM_SIZE||bytes>PSP_RAM_BASE+PSP_RAM_SIZE-address)return NATIVE_FOG_BAD_INPUT;
 const void *p=psp_mem_read_ptr(address,(unsigned)bytes);if(!p)return NATIVE_FOG_BAD_INPUT;
 memcpy(out,p,bytes);return 0;
}
static uint32_t word(uint32_t address){uint32_t v=0;if(raw(address,&v,4)<0)track_error=-103;return v;}
static int read_data(void *ctx,uint32_t address,void *out,size_t bytes){
 (void)ctx;
 if(camera_frame&&address==camera_frame+80&&bytes==64){memcpy(out,camera_matrix,64);return 0;}
 if(camera_root&&address==camera_root+3&&bytes==1){unsigned char v;if(raw(address,&v,1)<0)return NATIVE_FOG_BAD_INPUT;*(unsigned char*)out=v&~1u;return 0;}
 return raw(address,out,bytes);
}
static int begin(void *ctx){(void)ctx;unsigned expected=0;if(!atomic_compare_exchange_strong(&epoch,&expected,1))return -101;camera_frame=camera_root=0;return 0;}
static void end(void *ctx){(void)ctx;atomic_store(&epoch,0);}
static void multiply(float out[16],const float a[16],const float b[16]){
 float result[16]={0};for(unsigned c=0;c<4;c++)for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++)result[c*4+r]+=a[k*4+r]*b[c*4+k];memcpy(out,result,64);
}
static int matrix(uint32_t address,float out[16]){
 if(raw(address,out,64)<0)return NATIVE_FOG_BAD_INPUT;
 out[3]=out[7]=out[11]=0;out[15]=1;
 for(unsigned i=0;i<16;i++)if(!isfinite(out[i]))return NATIVE_FOG_BAD_INPUT;return 0;
}
static int ltm(uint32_t frame,float out[16]){
 uint32_t chain[128];unsigned count=0;
 while(frame){
  if(count==128)return NATIVE_FOG_CAPACITY;
  for(unsigned i=0;i<count;i++)if(chain[i]==frame)return NATIVE_FOG_BAD_INPUT;
  if(frame>UINT32_MAX-160)return NATIVE_FOG_BAD_INPUT;
  chain[count++]=frame;frame=word(frame+4);if(track_error)return track_error;
 }
 if(!count)return NATIVE_FOG_BAD_INPUT;
 memcpy(out,identity,64);
 while(count){float local[16];int rc=matrix(chain[--count]+16,local);if(rc<0)return rc;multiply(out,out,local);}
 return 0;
}
static int inverse(float out[16],const float m[16]){
 float d=m[0]*(m[5]*m[10]-m[9]*m[6])-m[4]*(m[1]*m[10]-m[9]*m[2])+m[8]*(m[1]*m[6]-m[5]*m[2]);
 if(!isfinite(d)||fabsf(d)<1e-12f)return NATIVE_FOG_BAD_INPUT;
 memcpy(out,identity,64);
 out[0]=(m[5]*m[10]-m[9]*m[6])/d;out[4]=(m[8]*m[6]-m[4]*m[10])/d;out[8]=(m[4]*m[9]-m[8]*m[5])/d;
 out[1]=(m[9]*m[2]-m[1]*m[10])/d;out[5]=(m[0]*m[10]-m[8]*m[2])/d;out[9]=(m[8]*m[1]-m[0]*m[9])/d;
 out[2]=(m[1]*m[6]-m[5]*m[2])/d;out[6]=(m[4]*m[2]-m[0]*m[6])/d;out[10]=(m[0]*m[5]-m[4]*m[1])/d;
 for(unsigned r=0;r<3;r++)out[12+r]=-(out[r]*m[12]+out[4+r]*m[13]+out[8+r]*m[14]);return 0;
}
static void *file_data(const char *path,size_t *bytes){
 char name[192];snprintf(name,sizeof name,"app0:/%s",path);FILE *f=fopen(name,"rb");if(!f)return NULL;
 if(fseek(f,0,SEEK_END)){fclose(f);return NULL;}long size=ftell(f);rewind(f);
 if(size<=0||size>16*1024*1024){fclose(f);return NULL;}void *p=malloc((size_t)size);
 if(!p){fclose(f);return NULL;}size_t got=fread(p,1,(size_t)size,f);fclose(f);if(got!=(size_t)size){free(p);return NULL;}*bytes=got;return p;
}
static int enter_intro(void *ctx){
 (void)ctx;int rc=native_intro_gpu_enter(&renderer,assets,owner->frames);if(rc<0)return rc;if(loaded)return 0;
 fprintf(stderr,"INTRO assets begin world=%u actor_parts=%u\n",INTRO_WORLD_MESHES,(unsigned)(sizeof intro_meshes/sizeof *intro_meshes)-INTRO_WORLD_MESHES);
 uint32_t white=UINT32_MAX;native_image_source solid={&white,4,1,1,4,NATIVE_IMAGE_RGBA8,0,NULL,0};
 rc=native_load_texture(assets,&allocator,1,1,&solid,0,0);if(rc<0)return rc;
 for(unsigned i=0;i<sizeof intro_textures/sizeof *intro_textures;i++){
  const intro_texture *t=intro_textures+i;size_t bytes=0;void *p=file_data(t->file,&bytes);if(!p)return -104;
  native_image_source image={p,bytes,t->width,t->height,t->width*4,NATIVE_IMAGE_RGBA8,0,NULL,0};
  rc=native_load_texture(assets,&allocator,t->id,1,&image,t->linear,t->repeat);free(p);if(rc<0)return rc;
 }
 for(unsigned i=0;i<sizeof intro_materials/sizeof *intro_materials;i++){rc=native_load_material(assets,intro_materials[i].id,1,&intro_materials[i].value);if(rc<0)return rc;}
 for(unsigned i=0;i<sizeof intro_meshes/sizeof *intro_meshes;i++){
  const intro_mesh *m=intro_meshes+i;size_t bytes=0;void *p=file_data(m->file,&bytes);if(!p)return -104;
  rc=native_load_mesh_file(assets,&allocator,m->id,1,p,bytes,bindings+i);free(p);if(rc<0)return rc;
  if(bindings[i].resource_id!=m->resource||bindings[i].split_order!=m->split)return -105;
 }
 loaded=1;fprintf(stderr,"INTRO assets ready bytes=%u\n",atomic_load(&gpu_owner.bytes));return 0;
}
static int drain(void *ctx,unsigned path){(void)ctx;return native_intro_gpu_drain(path);}
static int leave_intro(void *ctx){
 (void)ctx;camera_frame=camera_root=0;int rc=native_intro_gpu_leave();if(rc<0)return rc;
 for(unsigned i=0;i<fog_raster_count;i++){rc=native_assets_remove(assets,NATIVE_ASSET_TEXTURE,0x40000u+i,1);if(rc<0)return rc;}
 fog_raster_count=0;return 0;
}
static int unused_resolve(void *ctx,uint32_t o,uint32_t g,native_game_binding *b){(void)ctx;(void)o;(void)g;(void)b;return NATIVE_FOG_ASSET_MISMATCH;}
/* Runtime mesh resource header: geometry+84 RwResEntry, payload+24,
   resource u16+28 / split count u16+30 (089534A8,0896B82C,mesh116).
   This is immutable asset identity, never a generated draw descriptor. */
static unsigned actor_resource(uint32_t geometry,unsigned *splits){
 uint32_t entry=0;unsigned char data[8];*splits=0;
 if(geometry>UINT32_MAX-84||raw(geometry+84,&entry,4)<0||!entry||entry>UINT32_MAX-32||raw(entry+24,data,8)<0)return 0;
 unsigned id=data[4]|(unsigned)data[5]<<8;*splits=data[6]|(unsigned)data[7]<<8;
 if(!id||!*splits||*splits>512)return 0;return id;
}
static int actor_match(uint32_t geometry,const intro_actor *a){
 if(word(geometry+36)!=a->materials)return 0;
 if(a->vertices){
  /* Ordinary and reduced native cutscene geometry can have no textures and
     no usable RwResEntry yet. Match its retail metadata, including the bind
     sphere which distinguishes mirrored eyes and four tiny helper meshes. */
  if((word(geometry+8)&0xffff)!=(a->flags&0xffff)||word(geometry+20)!=a->vertices||word(geometry+16)!=a->triangles)return 0;
  uint32_t offset=word(0x08cf8088u),skin=offset?word(geometry+offset):0;
  if(!skin||word(skin)!=a->bones)return 0;
  uint32_t morph=word(geometry+92);float sphere[4];
  if(!morph||morph>UINT32_MAX-20||raw(morph+4,sphere,sizeof sphere)<0)return 0;
  for(unsigned i=0;i<4;i++)if(!isfinite(sphere[i])||fabsf(sphere[i]-a->sphere[i])>1e-5f)return 0;
 }
 unsigned splits=0,id=actor_resource(geometry,&splits);
 if(id&&!a->vertices){
  /* File-local identifiers for ordinary geometry are deliberately excluded.
     A live native ID must agree; texture names can be changed by streaming. */
  if(a->resource>=65536||id!=a->resource||splits!=a->count)return 0;
  uint32_t offset=word(0x08cf8088u),skin=offset?word(geometry+offset):0;
  return skin&&word(skin)==a->bones;
 }
 uint32_t list=word(geometry+32);if(!list)return 0;
 for(unsigned i=0;i<a->materials;i++){
  uint32_t material=word(list+4*i),texture=material?word(material):0;char name[33]={0};
  if(!material)return 0;
  if(a->vertices&&word(material+4)!=a->colours[i])return 0;
  if(!a->names[i]){if(texture)return 0;continue;}
  if(!texture||raw(texture+16,name,32)<0||strcmp(name,a->names[i]))return 0;
 }
 return 1;
}
static void actor_diagnostic(uint32_t object,uint32_t geometry){
 unsigned splits,id=actor_resource(geometry,&splits);uint32_t offset=word(0x08cf8088u),skin=offset?word(geometry+offset):0;
 unsigned materials=word(geometry+36);uint32_t list=word(geometry+32);
 fprintf(stderr,"INTRO unresolved identity object=%08X geometry=%08X clump=%08X callback=%08X resource=%u splits=%u skin_offset=%u skin=%08X bones=%u materials=%u list=%08X flags=%08X vertices=%u\n",
  object,geometry,word(object+60),word(object+72),id,splits,offset,skin,skin?word(skin):0,materials,list,word(geometry+8),word(geometry+20));
 for(unsigned i=0;list&&i<materials&&i<16;i++){
  uint32_t material=word(list+4*i),texture=material?word(material):0;char name[33]={0};
  int rc=texture&&texture<=UINT32_MAX-48?raw(texture+16,name,32):-1;
  /* Preserve exact name bytes without format/control character ambiguity. */
  fprintf(stderr,"INTRO unresolved material slot=%u material=%08X texture=%08X read=%d name_hex=",i,material,texture,rc);
  for(unsigned n=0;n<32;n++)fprintf(stderr,"%02X",(unsigned char)name[n]);fputc('\n',stderr);
 }
 fflush(stderr);
}
static int pose(uint32_t object,uint32_t geometry,const intro_actor *a,const float world[16],float bones[128][16]){
 uint32_t plugin=word(0x08cf8088u),skin=word(geometry+plugin);
 if(!skin||word(skin)!=a->bones)return -106;
 uint32_t offset=word(0x08cf8084u),hierarchy=word(object+offset);
 if(!hierarchy){for(unsigned i=0;i<a->bones;i++)memcpy(bones[i],identity,64);return 0;}
 if(word(hierarchy+4)!=a->bones)return -106;
 uint32_t flags=word(hierarchy),nodes=word(hierarchy+16),matrices=word(hierarchy+8);
 float inv[16];int rc=inverse(inv,world);if(rc<0)return rc;
 for(unsigned i=0;i<a->bones;i++){
  float current[16],relative[16];
  if(flags&2){rc=ltm(word(nodes+i*16+12),current);if(rc<0)return rc;}
  else{rc=matrix(matrices+i*64,current);if(rc<0)return rc;}
  if(flags&0x4000u)memcpy(relative,current,64);else multiply(relative,inv,current);
  multiply(bones[i],relative,a->bind[i]);
 }
 return track_error?track_error:0;
}
static int fog_asset(void *ctx,uint32_t raster,native_fog_material *material){
 (void)ctx;unsigned i;for(i=0;i<fog_raster_count;i++)if(fog_rasters[i]==raster)break;
 if(i==fog_raster_count){
  if(i==NATIVE_SCENE_FOG_BATCHES)return NATIVE_FOG_CAPACITY;
  native_raster_reader reader={read_data,NULL,PSP_RAM_BASE,PSP_RAM_BASE+PSP_RAM_SIZE,word(0x08d8cbc0u),NATIVE_IMAGE_RGBA8};
  int rc=native_load_raster(assets,&allocator,0x40000u+i,1,&reader,raster,1,0);if(rc<0)return rc;
  fog_rasters[fog_raster_count++]=raster;
 }
 *material=(native_fog_material){.texture_asset=0x40000u+i,.texture_revision=1,.uv_rect={0,0,1,1}};return 0;
}
static int build(void *ctx,uint32_t zone,uint32_t view,native_game_frame_request *request){
 (void)ctx;(void)zone;
 if(track_error)return track_error;
 uint32_t camera=word(view+12);camera_frame=word(camera+4);camera_root=word(camera_frame+160);
 int rc=ltm(camera_frame,camera_matrix);if(rc<0)return rc;
 unsigned count=0,actor_count=0;
 for(unsigned i=0;i<INTRO_WORLD_MESHES;i++){
  models[count]=(native_scene_model){.mesh=intro_meshes[i].id,.mesh_revision=1,.material=intro_meshes[i].material,.material_revision=1};memcpy(models[count++].world,identity,64);
 }
 for(unsigned i=0;i<INTRO_OBJECTS;i++)if(objects[i].object&&objects[i].geometry){
  uint32_t object=objects[i].object,geometry=objects[i].geometry;unsigned char header[100];
  if(raw(object,header,sizeof header)<0)return -103;
  if(!(header[2]&4)||(header[99]&&!(header[99]&0x3f)))continue;
  const intro_actor *actor=NULL;
  for(unsigned j=0;j<sizeof intro_actors/sizeof *intro_actors;j++)if(actor_match(geometry,intro_actors+j)){
   if(actor)return -107;actor=intro_actors+j;
  }
  /* Non-Travis metadata includes UI/effect helper atomics. They do not become
     world geometry. An unrecognised skinned actor is an explicit test failure. */
  if(!actor){uint32_t skin_offset=word(0x08cf8088u);if(skin_offset&&word(geometry+skin_offset)){actor_diagnostic(object,geometry);fprintf(stderr,"INTRO unsupported actor object=%08X geometry=%08X\n",object,geometry);return -108;}continue;}
  if(count+actor->count>NATIVE_SCENE_MODELS)return NATIVE_FOG_CAPACITY;
  float world[16],bones[128][16];rc=ltm(word(object+4),world);if(rc<0)return rc;
  rc=pose(object,geometry,actor,world,bones);if(rc<0){fprintf(stderr,"INTRO pose error object=%08X geometry=%08X rc=%d\n",object,geometry,rc);return rc;}
  for(unsigned j=0;j<actor->count;j++){
   unsigned k=actor->first+j;native_mesh_binding *b=bindings+k;native_scene_model *m=models+count++;
   *m=(native_scene_model){.mesh=intro_meshes[k].id,.mesh_revision=1,.material=intro_meshes[k].material,.material_revision=1,.bone_count=b->palette_count};memcpy(m->world,world,64);
   for(unsigned n=0;n<b->palette_count;n++)memcpy(m->bones[n],bones[b->palette[n]],64);
  }
  actor_count++;
 }
 SceCtrlData pad={.rx=128,.ry=128};sceCtrlPeekBufferPositive(0,&pad,1);
 if(pad.ry>216&&!stick_held){fog_enabled=!fog_enabled;stick_held=1;fprintf(stderr,"INTRO fog=%u input=right_stick_down\n",fog_enabled);}
 if(pad.ry>=96&&pad.ry<=160)stick_held=0;
 unsigned fog_count=0;uint32_t field=fog_enabled?word(0x089eec48u):0,seen[32];
 native_fog_adapter adapter={read_data,fog_asset,NULL,PSP_RAM_BASE,PSP_RAM_BASE+PSP_RAM_SIZE};native_fog_capture_context camera_capture;
 const float origin[3]={0};
 rc=native_fog_import_camera(&adapter,camera,owner->frame_revision+1,owner->frame_revision+1,origin,0,0,&camera_capture);if(rc<0)return rc;
 while(field){
  if(fog_count==32)return NATIVE_FOG_CAPACITY;
  for(unsigned i=0;i<fog_count;i++)if(seen[i]==field)return NATIVE_FOG_BAD_INPUT;
  seen[fog_count]=field;rc=native_fog_import_field(&adapter,field,&camera_capture,fog_values+fog_count,fog_scratch);if(rc<0)return rc;
  fog_batches[fog_count]=fog_values+fog_count;fog_count++;field=word(field+64);
 }
 *request=(native_game_frame_request){.world_models=models,.world_model_count=count,.fog_batches=fog_batches,.fog_count=fog_count,.atomic_group_mask=0x3f};
 if(owner->frame_revision<4||!(owner->frame_revision%60))fprintf(stderr,"INTRO capture frame=%llu camera=%08X world=%u actors=%u parts=%u fields=%u\n",(unsigned long long)owner->frame_revision+1,camera,INTRO_WORLD_MESHES,actor_count,count-INTRO_WORLD_MESHES,fog_count);
 return track_error?track_error:0;
}
static int submit(void *ctx,uint32_t view,native_scene_lease lease){(void)ctx;(void)view;return native_intro_gpu_submit(&renderer,lease);}
int native_intro_game_render(uint32_t manager,uint32_t view){
 if(!owner){
  native_zone_reader zones={read_data,NULL,PSP_RAM_BASE,PSP_RAM_BASE+PSP_RAM_SIZE};char name[48];uint32_t zone;
  int status=native_zone_name(&zones,name,&zone);if(status<0)return status;
  if(strcmp(name,"IntroRoad"))return 0;
  owner=calloc(1,sizeof *owner);assets=malloc(sizeof *assets);models=calloc(NATIVE_SCENE_MODELS,sizeof *models);
  if(!owner||!assets||!models)return -109;
  owner->frames=malloc(sizeof *owner->frames);owner->scratch=malloc(sizeof *owner->scratch);
  fog_values=calloc(NATIVE_SCENE_FOG_BATCHES,sizeof *fog_values);fog_scratch=malloc(sizeof *fog_scratch);
  if(!owner->frames||!owner->scratch||!fog_values||!fog_scratch)return -109;
  allocator=native_gpu_vita_init(&gpu_owner);native_assets_init(assets);native_scene_init(owner->frames,native_assets_retain,native_assets_release,assets);
  owner->reader=(native_game_reader){read_data,begin,end,unused_resolve,NULL,PSP_RAM_BASE,PSP_RAM_BASE+PSP_RAM_SIZE};
  owner->route_owner=(native_route_owner){drain,enter_intro,leave_intro,NULL};owner->build=build;owner->submit=submit;
  int rc=native_game_frame_arm(owner);if(rc<0)return rc;
  fprintf(stderr,"INTRO native game owner armed game_runtime=1 world_GU_GE=0 x2=960x544\n");
 }
 return native_game_frame_render(manager,view);
}
