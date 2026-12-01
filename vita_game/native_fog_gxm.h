#ifndef SHO_NATIVE_FOG_GXM_H
#define SHO_NATIVE_FOG_GXM_H
#include <psp2/gxm.h>
#include "native_fog.h"
typedef struct {
 SceGxmVertexProgram *vertex;
 SceGxmFragmentProgram *fragment;
 SceGxmShaderPatcherId vertex_id,fragment_id;
 const SceGxmProgramParameter *matrix,*right,*up;
} native_fog_pipeline;
typedef struct {
 uint64_t frame_id,camera_revision;
 const void *colour_pixels;size_t colour_bytes;
 SceGxmDepthFunc depth_function;
 unsigned depth_attached,width,height;
} native_fog_scene;
typedef struct {
 uint64_t asset_id,revision;
 const SceGxmTexture *texture;
 const void *pixels;size_t bytes;
} native_fog_texture;
/* The caller supplies native shader binaries and frame-owned mapped buffers.
 * No hidden allocation, command decoder, scene transition or wait in draw. */
int native_fog_gxm_init(native_fog_pipeline *,SceGxmShaderPatcher *,const SceGxmProgram *,const SceGxmProgram *);
int native_fog_gxm_draw(const native_fog_pipeline *,SceGxmContext *,const native_fog_scene *,
 const native_fog_frame *,const native_fog_texture *,native_fog_vertex *,size_t,
 uint16_t *,size_t,unsigned *);
int native_fog_gxm_draw_view(const native_fog_pipeline *,SceGxmContext *,const native_fog_scene *,
 const native_fog_view *,const native_fog_texture *,native_fog_vertex *,size_t,
 uint16_t *,size_t,unsigned *);
#endif
