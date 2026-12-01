/* Diagnostic interchange format. Little endian; fixed-width words only. */
#ifndef SHO_GXM_CAPTURE_H
#define SHO_GXM_CAPTURE_H
#include <stdint.h>
enum { SG_MAGIC=0x31584753, SG_VERSION=1, SG_TEXTURE=1, SG_DRAW=2, SG_CLEAR=3 };
enum { SG_SHADOW=0xFFFFFFFFu };
typedef struct { uint32_t magic,version,display,width,height; } sg_header;
typedef struct { uint32_t type,bytes; } sg_record;
typedef struct { uint32_t id,w,h; } sg_texture;
typedef struct {
 uint32_t target,w,h,guest_w,guest_h,n,texture,texture_addr,texture_fmt,target_fmt;
 int32_t scissor[4],z_test,z_func,z_write;
 int32_t blend,src,dst,eq,write_colour,write_alpha;
 uint32_t fixa,fixb,pixel_mask;
 int32_t stencil,stencil_func,stencil_ref,stencil_mask,op_fail,op_zfail,op_pass;
 int32_t tex_enable,tex_func,tcc,dbl,atest,aref,amask,filter,wrap_s,wrap_t;
 int32_t fog,light,forward,shadows;
 float texscale[2],env[3],fogcolour[3];
 float light_matrix[16],eye_matrix[16];
 float light_zs,light_zc,strength,fog_end,fog_range;
} sg_draw;
/* 13 floats: x,y,z,r,g,b,a,u,v,fog,inv_w,tex_q,lod16. */
#endif
