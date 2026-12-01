#include "native_frame_gxm.h"
#include <string.h>
int native_frame_gxm_submit(native_frame_renderer *r,SceGxmContext *ctx,const native_fog_scene *surface,
 const SceGxmNotification *done,uint64_t ticket,native_frame_submission *submission){
 if(!r||!r->frames||!r->assets||!r->world||!r->fog||!ctx||!surface||!done||!done->address||!submission||
    !ticket||ticket<=r->frames->last_submitted||ticket<=r->frames->last_completed)return NATIVE_FOG_BAD_INPUT;
 memset(submission,0,sizeof *submission);const native_scene_frame *frame;
 int rc=native_scene_acquire(r->frames,&submission->lease,&frame);if(rc<0)return rc;
 submission->frame_id=frame->id;
 /* The platform's surface descriptor must identify the exact acquired scene,
    not a global 'last camera'. Refuse before sending any draw. */
 if(surface->frame_id!=frame->id||surface->camera_revision!=frame->camera.revision){native_scene_abort(r->frames,submission->lease);return NATIVE_FOG_FRAME_MISMATCH;}
 const native_fog_texture *textures[NATIVE_SCENE_FOG_BATCHES];
 native_frame_storage *s=r->storage+submission->lease.slot;
 /* Preflight all batches before the world sends any work. Each batch owns
    disjoint output spans until this scene's actual GPU completion. */
 if(frame->fog_particle_count&&(!s->fog_vertices||!s->fog_indices||s->fog_vertex_capacity<(size_t)frame->fog_particle_count*4||s->fog_index_capacity<(size_t)frame->fog_particle_count*6)){
  native_scene_abort(r->frames,submission->lease);return NATIVE_FOG_CAPACITY;
 }
 for(unsigned i=0;i<frame->fog_count;i++){
  const native_fog_material *m=&frame->fog_batches[i].material;size_t bytes=0;
  textures[i]=native_assets_get(r->assets,NATIVE_ASSET_TEXTURE,m->texture_asset,m->texture_revision,&bytes);
  if(!textures[i]||bytes!=sizeof *textures[i]||textures[i]->asset_id!=m->texture_asset||textures[i]->revision!=m->texture_revision){native_scene_abort(r->frames,submission->lease);return NATIVE_FOG_ASSET_MISMATCH;}
 }
 rc=native_world_gxm_draw(r->world,ctx,surface,frame,r->assets,&submission->world_draws);if(rc<0)return rc;
 for(unsigned i=0;i<frame->fog_count;i++){
  native_fog_view view;rc=native_scene_fog_view(frame,i,&view);if(rc<0)return rc;
  size_t first=frame->fog_batches[i].first;unsigned quads=0;
  rc=native_fog_gxm_draw_view(r->fog,ctx,surface,&view,textures[i],s->fog_vertices+first*4,(size_t)view.count*4,s->fog_indices+first*6,(size_t)view.count*6,&quads);
  if(rc<0)return rc;
  submission->fog_quads+=quads;
 }
 rc=sceGxmEndScene(ctx,NULL,done);if(rc<0)return rc;
 return native_scene_submit(r->frames,submission->lease,ticket);
}
int native_frame_gxm_completed(native_frame_renderer *r,uint64_t ticket){
 if(!r||!r->frames)return NATIVE_FOG_BAD_INPUT;
 /* Only the platform's actual completed notification is allowed here. No
    frame counter, sleep timeout, or guessed 'two frames old' retirement. */
 return native_scene_retire(r->frames,ticket);
}
