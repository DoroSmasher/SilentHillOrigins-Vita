#ifndef SHO_NATIVE_WORLD_GXM_H
#define SHO_NATIVE_WORLD_GXM_H
#include <psp2/gxm.h>
#include "native_assets.h"
#include "native_fog_gxm.h"
typedef struct {float position[3],normal[3],uv[2],colour[4],weights[8],bones[8];} native_world_vertex;
typedef struct {
 const native_world_vertex *vertices;size_t vertex_bytes;
 const uint16_t *indices;size_t index_bytes;unsigned vertex_count,index_count,skinned;
 uint64_t preparation_key;unsigned required_bones;
} native_world_mesh;
typedef struct {
 const SceGxmTexture *texture;const void *texture_pixels;size_t texture_bytes;
 float colour[4],alpha_cutoff;SceGxmCullMode cull;
} native_world_material;
typedef struct {
 SceGxmVertexProgram *vertex;SceGxmFragmentProgram *fragment;
 SceGxmShaderPatcherId vertex_id,fragment_id;
 const SceGxmProgramParameter *world,*camera,*bones,*skinned,*colour,*alpha_cutoff;
} native_world_pipeline;
int native_world_gxm_init(native_world_pipeline *,SceGxmShaderPatcher *,const SceGxmProgram *,const SceGxmProgram *);
int native_world_mesh_prepare(native_world_mesh *);
int native_world_mesh_prepared(const native_world_mesh *,unsigned bone_count);
/* Draw into the native frame owner's active scene. Assets must already be
   retained by native_scene_publish and remain so until native_scene_retire. */
int native_world_gxm_draw(const native_world_pipeline *,SceGxmContext *,const native_fog_scene *,
 const native_scene_frame *,native_asset_store *,unsigned *draws);
#endif
