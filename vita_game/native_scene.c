#include "native_scene.h"
#include <math.h>
#include <string.h>

void native_scene_init(native_scene_pool *p,native_asset_retain retain,native_asset_release release,void *ctx){
 memset(p,0,sizeof *p);p->retain=retain;p->release=release;p->asset_context=ctx;
 for(unsigned i=0;i<NATIVE_SCENE_SLOTS;i++){atomic_init(&p->slots[i].state,NATIVE_SLOT_FREE);atomic_init(&p->slots[i].generation,0);}
}
static native_scene_slot *get_slot(native_scene_pool *p,native_scene_lease l){
 return p&&l.slot<NATIVE_SCENE_SLOTS&&atomic_load_explicit(&p->slots[l.slot].generation,memory_order_acquire)==l.generation?&p->slots[l.slot]:NULL;
}
int native_scene_begin(native_scene_pool *p,uint64_t id,const native_fog_camera *camera,native_scene_lease *lease,native_scene_frame **frame){
 if(!p||!lease||!frame||!id||id<=p->last_published||!native_fog_camera_valid(camera)||!p->retain||!p->release)return NATIVE_FOG_BAD_INPUT;
 *frame=NULL;
 for(unsigned i=0;i<NATIVE_SCENE_SLOTS;i++){
  unsigned state=NATIVE_SLOT_FREE;
  if(!atomic_compare_exchange_strong_explicit(&p->slots[i].state,&state,NATIVE_SLOT_WRITING,memory_order_acquire,memory_order_relaxed))continue;
  native_scene_slot *s=p->slots+i;if(++s->generation==0)++s->generation;
  s->frame.id=id;s->frame.camera=*camera;s->frame.model_count=s->frame.fog_count=s->frame.fog_particle_count=0;
  s->retained_models=s->fog_retained=0;s->fence=0;
  *lease=(native_scene_lease){i,s->generation};*frame=&s->frame;return 0;
 }
 return NATIVE_SCENE_BUSY;
}
static void release_assets(native_scene_pool *p,native_scene_slot *s){
 for(unsigned i=0;i<s->retained_models;i++){
  const native_scene_model *m=s->frame.models+i;
  p->release(p->asset_context,NATIVE_ASSET_MATERIAL,m->material,m->material_revision);
  p->release(p->asset_context,NATIVE_ASSET_MESH,m->mesh,m->mesh_revision);
 }
 for(unsigned i=0;i<s->fog_retained;i++){
  const native_fog_material *m=&s->frame.fog_batches[i].material;
  p->release(p->asset_context,NATIVE_ASSET_TEXTURE,m->texture_asset,m->texture_revision);
 }
 s->retained_models=s->fog_retained=0;
}
static int model_valid(const native_scene_model *m){
 if(!m->mesh||!m->mesh_revision||!m->material||!m->material_revision||m->bone_count>NATIVE_SCENE_BONES)return 0;
 for(unsigned j=0;j<16;j++)if(!isfinite(m->world[j]))return 0;
 for(unsigned k=0;k<m->bone_count;k++)for(unsigned j=0;j<16;j++)if(!isfinite(m->bones[k][j]))return 0;
 return 1;
}
int native_scene_fog_view(const native_scene_frame *f,unsigned i,native_fog_view *out){
 if(!f||!out||f->fog_count>NATIVE_SCENE_FOG_BATCHES||i>=f->fog_count||f->fog_particle_count>NATIVE_FOG_MAX_PARTICLES)return NATIVE_FOG_BAD_INPUT;
 const native_scene_fog_batch *b=f->fog_batches+i;
 if(b->first>f->fog_particle_count||b->count>f->fog_particle_count-b->first)return NATIVE_FOG_BAD_INPUT;
 *out=(native_fog_view){f->id,&f->camera,&b->material,f->fog_particles+b->first,b->count};return 0;
}
int native_scene_append_fog(native_scene_frame *f,const native_fog_frame *fog){
 if(!f||!fog)return NATIVE_FOG_BAD_INPUT;
 int rc=native_fog_validate(fog,f->id,f->camera.revision);if(rc<0)return rc;
 if(memcmp(&f->camera,&fog->camera,sizeof f->camera))return NATIVE_FOG_FRAME_MISMATCH;
 if(f->fog_count>=NATIVE_SCENE_FOG_BATCHES||f->fog_particle_count>NATIVE_FOG_MAX_PARTICLES||fog->count>NATIVE_FOG_MAX_PARTICLES-f->fog_particle_count)return NATIVE_FOG_CAPACITY;
 if(!fog->count)return 0;
 native_scene_fog_batch b={fog->material,f->fog_particle_count,fog->count};
 memcpy(f->fog_particles+b.first,fog->particles,(size_t)b.count*sizeof *f->fog_particles);
 f->fog_batches[f->fog_count++]=b;f->fog_particle_count+=b.count;return 0;
}
int native_scene_publish(native_scene_pool *p,native_scene_lease lease){
 native_scene_slot *s=get_slot(p,lease);if(!s)return NATIVE_SCENE_STALE;
 if(atomic_load_explicit(&s->state,memory_order_relaxed)!=NATIVE_SLOT_WRITING)return NATIVE_SCENE_BAD_STATE;
 native_scene_frame *f=&s->frame;
 if(f->id<=p->last_published||f->model_count>NATIVE_SCENE_MODELS||f->fog_count>NATIVE_SCENE_FOG_BATCHES||f->fog_particle_count>NATIVE_FOG_MAX_PARTICLES||!native_fog_camera_valid(&f->camera))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<f->model_count;i++)if(!model_valid(f->models+i))return NATIVE_FOG_BAD_INPUT;
 unsigned end=0;
 for(unsigned i=0;i<f->fog_count;i++){
  native_fog_view view;int rc=native_scene_fog_view(f,i,&view);if(rc<0)return rc;
  if(f->fog_batches[i].first!=end||!view.count)return NATIVE_FOG_BAD_INPUT;
  end+=view.count;
  rc=native_fog_view_validate(&view,f->id,f->camera.revision);if(rc<0)return rc;
 }
 if(end!=f->fog_particle_count)return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<f->model_count;i++){
  const native_scene_model *m=f->models+i;
  if(p->retain(p->asset_context,NATIVE_ASSET_MESH,m->mesh,m->mesh_revision)<0)goto failed;
  if(p->retain(p->asset_context,NATIVE_ASSET_MATERIAL,m->material,m->material_revision)<0){p->release(p->asset_context,NATIVE_ASSET_MESH,m->mesh,m->mesh_revision);goto failed;}
  s->retained_models++;
 }
 for(unsigned i=0;i<f->fog_count;i++){
  const native_fog_material *m=&f->fog_batches[i].material;
  if(p->retain(p->asset_context,NATIVE_ASSET_TEXTURE,m->texture_asset,m->texture_revision)<0)goto failed;s->fog_retained++;
 }
 p->last_published=f->id;atomic_store_explicit(&s->state,NATIVE_SLOT_READY,memory_order_release);return 0;
failed:
 release_assets(p,s);return NATIVE_SCENE_ASSET_FAILED;
}
int native_scene_acquire(native_scene_pool *p,native_scene_lease *lease,const native_scene_frame **frame){
 if(!p||!lease||!frame)return NATIVE_FOG_BAD_INPUT;
 *frame=NULL;unsigned best=NATIVE_SCENE_SLOTS;uint64_t id=UINT64_MAX;
 for(unsigned i=0;i<NATIVE_SCENE_SLOTS;i++)if(atomic_load_explicit(&p->slots[i].state,memory_order_acquire)==NATIVE_SLOT_READY&&p->slots[i].frame.id<id){best=i;id=p->slots[i].frame.id;}
 if(best==NATIVE_SCENE_SLOTS)return NATIVE_SCENE_BUSY;
 native_scene_slot *s=p->slots+best;unsigned expected=NATIVE_SLOT_READY;
 if(!atomic_compare_exchange_strong_explicit(&s->state,&expected,NATIVE_SLOT_READING,memory_order_acquire,memory_order_relaxed))return NATIVE_SCENE_BUSY;
 *lease=(native_scene_lease){best,s->generation};*frame=&s->frame;return 0;
}
int native_scene_submit(native_scene_pool *p,native_scene_lease lease,uint64_t fence){
 native_scene_slot *s=get_slot(p,lease);if(!s)return NATIVE_SCENE_STALE;
 if(atomic_load_explicit(&s->state,memory_order_relaxed)!=NATIVE_SLOT_READING||!fence||fence<=p->last_submitted||fence<=p->last_completed)return NATIVE_SCENE_BAD_STATE;
 s->fence=fence;p->last_submitted=fence;atomic_store_explicit(&s->state,NATIVE_SLOT_GPU,memory_order_release);return 0;
}
int native_scene_abort(native_scene_pool *p,native_scene_lease lease){
 native_scene_slot *s=get_slot(p,lease);if(!s)return NATIVE_SCENE_STALE;
 unsigned state=atomic_load_explicit(&s->state,memory_order_acquire);
 if(state!=NATIVE_SLOT_WRITING&&state!=NATIVE_SLOT_READING)return NATIVE_SCENE_BAD_STATE;
 release_assets(p,s);atomic_store_explicit(&s->state,NATIVE_SLOT_FREE,memory_order_release);return 0;
}
int native_scene_retire(native_scene_pool *p,uint64_t completed){
 if(!p||completed<p->last_completed||completed>p->last_submitted)return NATIVE_SCENE_BAD_STATE;
 p->last_completed=completed;
 for(unsigned i=0;i<NATIVE_SCENE_SLOTS;i++){
  native_scene_slot *s=p->slots+i;
  if(atomic_load_explicit(&s->state,memory_order_acquire)==NATIVE_SLOT_GPU&&s->fence<=completed){release_assets(p,s);atomic_store_explicit(&s->state,NATIVE_SLOT_FREE,memory_order_release);}
 }
 return 0;
}
