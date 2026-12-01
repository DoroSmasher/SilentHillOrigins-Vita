#ifndef SHO_NATIVE_SCENE_H
#define SHO_NATIVE_SCENE_H
#include <stdatomic.h>
#include "native_fog.h"
enum {NATIVE_SCENE_SLOTS=3,NATIVE_SCENE_MODELS=512,NATIVE_SCENE_BONES=8,NATIVE_SCENE_FOG_BATCHES=32};
enum {NATIVE_ASSET_MESH=1,NATIVE_ASSET_MATERIAL=2,NATIVE_ASSET_TEXTURE=3};
typedef struct {
 uint64_t mesh,mesh_revision,material,material_revision;
 float world[16];unsigned bone_count;float bones[NATIVE_SCENE_BONES][16];
} native_scene_model;
typedef struct {native_fog_material material;unsigned first,count;} native_scene_fog_batch;
typedef struct {
 uint64_t id;native_fog_camera camera;
 unsigned model_count,fog_count,fog_particle_count;
 native_scene_model models[NATIVE_SCENE_MODELS];
 native_scene_fog_batch fog_batches[NATIVE_SCENE_FOG_BATCHES];
 native_fog_particle fog_particles[NATIVE_FOG_MAX_PARTICLES];
} native_scene_frame;
typedef int (*native_asset_retain)(void *,unsigned,uint64_t,uint64_t);
typedef void (*native_asset_release)(void *,unsigned,uint64_t,uint64_t);
typedef struct {unsigned slot;uint32_t generation;} native_scene_lease;
enum {NATIVE_SLOT_FREE,NATIVE_SLOT_WRITING,NATIVE_SLOT_READY,NATIVE_SLOT_READING,NATIVE_SLOT_GPU};
typedef struct {
 _Atomic unsigned state;_Atomic uint32_t generation;uint64_t fence;
 unsigned retained_models,fog_retained;
 native_scene_frame frame;
} native_scene_slot;
typedef struct {
 native_scene_slot slots[NATIVE_SCENE_SLOTS];
 uint64_t last_published,last_submitted,last_completed;
 native_asset_retain retain;native_asset_release release;void *asset_context;
} native_scene_pool;
/* Single scene producer and single GXM owner. acquire/submit/retire run on
   the GXM owner; retain/release callbacks support both owners. A returned
   writable frame pointer is invalid after publish/abort. */
enum {NATIVE_SCENE_BUSY=-10,NATIVE_SCENE_STALE=-11,NATIVE_SCENE_BAD_STATE=-12,NATIVE_SCENE_ASSET_FAILED=-13};
void native_scene_init(native_scene_pool *,native_asset_retain,native_asset_release,void *);
int native_scene_begin(native_scene_pool *,uint64_t,const native_fog_camera *,native_scene_lease *,native_scene_frame **);
int native_scene_publish(native_scene_pool *,native_scene_lease);
int native_scene_append_fog(native_scene_frame *,const native_fog_frame *);
int native_scene_fog_view(const native_scene_frame *,unsigned,native_fog_view *);
int native_scene_acquire(native_scene_pool *,native_scene_lease *,const native_scene_frame **);
int native_scene_submit(native_scene_pool *,native_scene_lease,uint64_t);
int native_scene_abort(native_scene_pool *,native_scene_lease);
int native_scene_retire(native_scene_pool *,uint64_t);
#endif
