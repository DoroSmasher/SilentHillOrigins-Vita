#include "native_fog_gxm.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>

int native_fog_gxm_init(native_fog_pipeline *p,SceGxmShaderPatcher *patcher,
 const SceGxmProgram *vp,const SceGxmProgram *fp){
 if(!p||!patcher||!vp||!fp)return NATIVE_FOG_BAD_INPUT;
 memset(p,0,sizeof *p);
 const char *names[5]={"centre","corner","halfSize","texcoord","colour"};
 const unsigned offsets[5]={offsetof(native_fog_vertex,centre),offsetof(native_fog_vertex,corner),
  offsetof(native_fog_vertex,half_size),offsetof(native_fog_vertex,uv),offsetof(native_fog_vertex,colour)};
 const unsigned components[5]={3,2,2,2,4};SceGxmVertexAttribute attrs[5];
 for(unsigned i=0;i<5;i++){
  const SceGxmProgramParameter *a=sceGxmProgramFindParameterByName(vp,names[i]);
  if(!a)return NATIVE_FOG_BAD_INPUT;
  attrs[i]=(SceGxmVertexAttribute){0,(unsigned short)offsets[i],SCE_GXM_ATTRIBUTE_FORMAT_F32,
   (unsigned char)components[i],(unsigned short)sceGxmProgramParameterGetResourceIndex(a)};
 }
 p->matrix=sceGxmProgramFindParameterByName(vp,"viewProjection");
 p->right=sceGxmProgramFindParameterByName(vp,"cameraRight");p->up=sceGxmProgramFindParameterByName(vp,"cameraUp");
 if(!p->matrix||!p->right||!p->up)return NATIVE_FOG_BAD_INPUT;
 int rc=sceGxmShaderPatcherRegisterProgram(patcher,vp,&p->vertex_id);if(rc<0)return rc;
 rc=sceGxmShaderPatcherRegisterProgram(patcher,fp,&p->fragment_id);if(rc<0){sceGxmShaderPatcherUnregisterProgram(patcher,p->vertex_id);return rc;}
 SceGxmVertexStream vs={sizeof(native_fog_vertex),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
 rc=sceGxmShaderPatcherCreateVertexProgram(patcher,p->vertex_id,attrs,5,&vs,1,&p->vertex);
 if(rc<0)goto failed;
 SceGxmBlendInfo blend={0};blend.colorMask=SCE_GXM_COLOR_MASK_ALL;
 blend.colorFunc=blend.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 blend.colorSrc=blend.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;
 blend.colorDst=blend.alphaDst=SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
 rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,p->fragment_id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
  SCE_GXM_MULTISAMPLE_NONE,&blend,vp,&p->fragment);
 if(rc>=0)return NATIVE_FOG_OK;
 sceGxmShaderPatcherReleaseVertexProgram(patcher,p->vertex);
failed:
 sceGxmShaderPatcherUnregisterProgram(patcher,p->fragment_id);
 sceGxmShaderPatcherUnregisterProgram(patcher,p->vertex_id);memset(p,0,sizeof *p);return rc;
}
static int ranges_overlap(const void *a,size_t an,const void *b,size_t bn){
 uintptr_t ap=(uintptr_t)a,bp=(uintptr_t)b;
 if(!a||!b||!an||!bn||an>UINTPTR_MAX-ap||bn>UINTPTR_MAX-bp)return 1;
 return ap<bp+bn&&bp<ap+an;
}
int native_fog_gxm_draw_view(const native_fog_pipeline *p,SceGxmContext *ctx,const native_fog_scene *scene,
 const native_fog_view *frame,const native_fog_texture *texture,native_fog_vertex *vertices,size_t vc,
 uint16_t *indices,size_t ic,unsigned *quads){
 if(!quads)return NATIVE_FOG_BAD_INPUT;*quads=0;
 if(!p||!p->vertex||!p->fragment||!ctx||!scene||!scene->depth_attached||!scene->width||!scene->height||
    (scene->depth_function!=SCE_GXM_DEPTH_FUNC_LESS&&scene->depth_function!=SCE_GXM_DEPTH_FUNC_LESS_EQUAL&&
     scene->depth_function!=SCE_GXM_DEPTH_FUNC_GREATER&&scene->depth_function!=SCE_GXM_DEPTH_FUNC_GREATER_EQUAL)||!texture||!texture->texture||
    sceGxmTextureGetData(texture->texture)!=texture->pixels||
    ranges_overlap(scene->colour_pixels,scene->colour_bytes,texture->pixels,texture->bytes))return NATIVE_FOG_BAD_INPUT;
 int rc=native_fog_view_build(frame,scene->frame_id,scene->camera_revision,texture->asset_id,texture->revision,
  vertices,vc,indices,ic,quads);
 if(rc<0||!*quads)return rc;
 /* Caller already owns the native world's active colour/depth scene. Every
    GPU-read buffer and the texture asset remain leased until its frame fence. */
 atomic_thread_fence(memory_order_release);
 /* Convert the unsigned extent before negating: -height wraps in unsigned. */
 sceGxmSetViewport(ctx,scene->width*.5f,scene->width*.5f,scene->height*.5f,-(scene->height*.5f),0,1);
 sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,0,0,scene->width-1,scene->height-1);
 sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontDepthFunc(ctx,scene->depth_function);sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,
  SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,0);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetVertexProgram(ctx,p->vertex);sceGxmSetFragmentProgram(ctx,p->fragment);
 void *uniforms=NULL;rc=sceGxmReserveVertexDefaultUniformBuffer(ctx,&uniforms);if(rc<0)return rc;
 rc=sceGxmSetUniformDataF(uniforms,p->matrix,0,16,frame->camera->view_projection);if(rc<0)return rc;
 rc=sceGxmSetUniformDataF(uniforms,p->right,0,3,frame->camera->right);if(rc<0)return rc;
 rc=sceGxmSetUniformDataF(uniforms,p->up,0,3,frame->camera->up);if(rc<0)return rc;
 rc=sceGxmSetFragmentTexture(ctx,0,texture->texture);if(rc<0)return rc;
 rc=sceGxmSetVertexStream(ctx,0,vertices);if(rc<0)return rc;
 return sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,*quads*6);
}
int native_fog_gxm_draw(const native_fog_pipeline *p,SceGxmContext *ctx,const native_fog_scene *s,
 const native_fog_frame *f,const native_fog_texture *t,native_fog_vertex *v,size_t vc,uint16_t *ix,size_t ic,unsigned *quads){
 native_fog_view view=native_fog_frame_view(f);return native_fog_gxm_draw_view(p,ctx,s,&view,t,v,vc,ix,ic,quads);
}
