#include "native_world_gxm.h"
#include <math.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
int native_world_gxm_init(native_world_pipeline *p,SceGxmShaderPatcher *patcher,const SceGxmProgram *vp,const SceGxmProgram *fp){
 if(!p||!patcher||!vp||!fp)return NATIVE_FOG_BAD_INPUT;memset(p,0,sizeof *p);
 const char *names[7]={"point","texcoord","colour","weights","boneIndex","extraWeights","extraBoneIndex"};
 const unsigned offsets[7]={offsetof(native_world_vertex,position),offsetof(native_world_vertex,uv),offsetof(native_world_vertex,colour),offsetof(native_world_vertex,weights),offsetof(native_world_vertex,bones),offsetof(native_world_vertex,weights)+4*sizeof(float),offsetof(native_world_vertex,bones)+4*sizeof(float)};
 const unsigned components[7]={3,2,4,4,4,4,4};SceGxmVertexAttribute attrs[7];
 for(unsigned i=0;i<7;i++){
  const SceGxmProgramParameter *a=sceGxmProgramFindParameterByName(vp,names[i]);if(!a)return NATIVE_FOG_BAD_INPUT;
  attrs[i]=(SceGxmVertexAttribute){0,(unsigned short)offsets[i],SCE_GXM_ATTRIBUTE_FORMAT_F32,(unsigned char)components[i],(unsigned short)sceGxmProgramParameterGetResourceIndex(a)};
 }
 p->world=sceGxmProgramFindParameterByName(vp,"world");p->camera=sceGxmProgramFindParameterByName(vp,"viewProjection");
 p->bones=sceGxmProgramFindParameterByName(vp,"boneMatrices");p->skinned=sceGxmProgramFindParameterByName(vp,"skinned");
 p->colour=sceGxmProgramFindParameterByName(fp,"materialColour");
 p->alpha_cutoff=sceGxmProgramFindParameterByName(fp,"alphaCutoff");
 if(!p->world||!p->camera||!p->bones||!p->skinned||!p->colour||!p->alpha_cutoff)return NATIVE_FOG_BAD_INPUT;
 int rc=sceGxmShaderPatcherRegisterProgram(patcher,vp,&p->vertex_id);if(rc<0)return rc;
 rc=sceGxmShaderPatcherRegisterProgram(patcher,fp,&p->fragment_id);if(rc<0){sceGxmShaderPatcherUnregisterProgram(patcher,p->vertex_id);return rc;}
 SceGxmVertexStream stream={sizeof(native_world_vertex),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
 rc=sceGxmShaderPatcherCreateVertexProgram(patcher,p->vertex_id,attrs,7,&stream,1,&p->vertex);if(rc<0)goto failed;
 rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,p->fragment_id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,NULL,vp,&p->fragment);
 if(rc>=0)return 0;sceGxmShaderPatcherReleaseVertexProgram(patcher,p->vertex);
failed:
 sceGxmShaderPatcherUnregisterProgram(patcher,p->fragment_id);sceGxmShaderPatcherUnregisterProgram(patcher,p->vertex_id);memset(p,0,sizeof *p);return rc;
}
static int overlap(const void *a,size_t n,const void *b,size_t m){
 uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
 if(!a||!b||!n||!m||n>UINTPTR_MAX-x||m>UINTPTR_MAX-y)return 1;
 return x<y+m&&y<x+n;
}
static int resolve(native_asset_store *store,const native_scene_model *model,const native_world_mesh **mesh,const native_world_material **material){
 size_t n=0;*mesh=native_assets_get(store,NATIVE_ASSET_MESH,model->mesh,model->mesh_revision,&n);
 if(!*mesh||n!=sizeof **mesh)return NATIVE_FOG_ASSET_MISMATCH;
 *material=native_assets_get(store,NATIVE_ASSET_MATERIAL,model->material,model->material_revision,&n);
 if(!*material||n!=sizeof **material)return NATIVE_FOG_ASSET_MISMATCH;return 0;
}
int native_world_gxm_draw(const native_world_pipeline *p,SceGxmContext *ctx,const native_fog_scene *scene,
 const native_scene_frame *f,native_asset_store *store,unsigned *draws){
 if(!draws)return NATIVE_FOG_BAD_INPUT;*draws=0;
 if(!p||!p->vertex||!p->fragment||!ctx||!scene||!f||!store||!scene->depth_attached||!scene->width||!scene->height||
    (scene->depth_function!=SCE_GXM_DEPTH_FUNC_LESS&&scene->depth_function!=SCE_GXM_DEPTH_FUNC_LESS_EQUAL&&
     scene->depth_function!=SCE_GXM_DEPTH_FUNC_GREATER&&scene->depth_function!=SCE_GXM_DEPTH_FUNC_GREATER_EQUAL)||
    !native_fog_camera_valid(&f->camera)||f->id!=scene->frame_id||f->camera.revision!=scene->camera_revision||f->model_count>NATIVE_SCENE_MODELS)return NATIVE_FOG_BAD_INPUT;
 /* Validate every draw before touching the GPU. A bad late mesh must not
    leave a partly submitted frame which could be mistaken for completion. */
 for(unsigned i=0;i<f->model_count;i++){
  const native_world_mesh *mesh;const native_world_material *mat;const native_scene_model *model=f->models+i;
  if(model->bone_count>NATIVE_SCENE_BONES)return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<16;j++)if(!isfinite(model->world[j]))return NATIVE_FOG_BAD_INPUT;
  for(unsigned bone=0;bone<model->bone_count;bone++)for(unsigned j=0;j<16;j++)if(!isfinite(model->bones[bone][j]))return NATIVE_FOG_BAD_INPUT;
  int rc=resolve(store,model,&mesh,&mat);if(rc<0)return rc;if(!native_world_mesh_prepared(mesh,model->bone_count))return NATIVE_FOG_BAD_INPUT;
  if(!mat->texture||sceGxmTextureGetData(mat->texture)!=mat->texture_pixels||
     overlap(scene->colour_pixels,scene->colour_bytes,mat->texture_pixels,mat->texture_bytes)||
     overlap(scene->colour_pixels,scene->colour_bytes,mesh->vertices,mesh->vertex_bytes)||
     overlap(scene->colour_pixels,scene->colour_bytes,mesh->indices,mesh->index_bytes))return NATIVE_FOG_BAD_INPUT;
  if(mat->cull!=SCE_GXM_CULL_NONE&&mat->cull!=SCE_GXM_CULL_CW&&mat->cull!=SCE_GXM_CULL_CCW)return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<4;j++)if(!isfinite(mat->colour[j])||mat->colour[j]<0||mat->colour[j]>1)return NATIVE_FOG_BAD_INPUT;
  if(!isfinite(mat->alpha_cutoff)||mat->alpha_cutoff<0||mat->alpha_cutoff>1)return NATIVE_FOG_BAD_INPUT;
 }
 /* Convert the unsigned extent before negating: -height wraps in unsigned. */
 sceGxmSetViewport(ctx,scene->width*.5f,scene->width*.5f,scene->height*.5f,-(scene->height*.5f),0,1);
 sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,0,0,scene->width-1,scene->height-1);
 sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
 sceGxmSetFrontDepthFunc(ctx,scene->depth_function);sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_ENABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,0);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetVertexProgram(ctx,p->vertex);sceGxmSetFragmentProgram(ctx,p->fragment);
 for(unsigned i=0;i<f->model_count;i++){
  const native_world_mesh *mesh;const native_world_material *mat;const native_scene_model *model=f->models+i;
  int rc=resolve(store,model,&mesh,&mat);if(rc<0)return rc;
  void *u;rc=sceGxmReserveVertexDefaultUniformBuffer(ctx,&u);if(rc<0)return rc;
  rc=sceGxmSetUniformDataF(u,p->world,0,16,model->world);if(rc<0)return rc;
  rc=sceGxmSetUniformDataF(u,p->camera,0,16,f->camera.view_projection);if(rc<0)return rc;
  float skinned=mesh->skinned!=0;rc=sceGxmSetUniformDataF(u,p->skinned,0,1,&skinned);if(rc<0)return rc;
  if(mesh->skinned){rc=sceGxmSetUniformDataF(u,p->bones,0,model->bone_count*16,&model->bones[0][0]);if(rc<0)return rc;}
  rc=sceGxmReserveFragmentDefaultUniformBuffer(ctx,&u);if(rc<0)return rc;
  rc=sceGxmSetUniformDataF(u,p->colour,0,4,mat->colour);if(rc<0)return rc;
  rc=sceGxmSetUniformDataF(u,p->alpha_cutoff,0,1,&mat->alpha_cutoff);if(rc<0)return rc;
  sceGxmSetCullMode(ctx,mat->cull);rc=sceGxmSetFragmentTexture(ctx,0,mat->texture);if(rc<0)return rc;
  rc=sceGxmSetVertexStream(ctx,0,mesh->vertices);if(rc<0)return rc;
  atomic_thread_fence(memory_order_release);
  rc=sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,mesh->indices,mesh->index_count);if(rc<0)return rc;
  (*draws)++;
 }
 return 0;
}
