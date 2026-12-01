/* Exact memory footprints and conservative PSP sprite-copy eligibility.
 * No Vita API: the same guards are exercised by desktop regression tests. */
#ifndef SHO_NATIVE_RESIDENT_H
#define SHO_NATIVE_RESIDENT_H
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <psprecomp/render.h>
typedef struct {int x0,y0,x1,y1;} sho_rect;
typedef struct {unsigned sx,sy,dx,dy,w,h;} sho_copy_rect;
static inline uint32_t sho_unpack_pixel(uint32_t p,int fmt){
 if(fmt==3)return p;
 unsigned r,g,b,a=255;
 if(fmt==0){r=(p&31)*255/31;g=((p>>5)&63)*255/63;b=((p>>11)&31)*255/31;}
 else if(fmt==1){r=(p&31)*255/31;g=((p>>5)&31)*255/31;b=((p>>10)&31)*255/31;a=(p>>15)?255:0;}
 else{r=(p&15)*17;g=((p>>4)&15)*17;b=((p>>8)&15)*17;a=((p>>12)&15)*17;}
 return r|(g<<8)|(b<<16)|(a<<24);
}
/* Fixed-size loads inline on ARM; no variable-length memcpy per texel. */
static inline void sho_expand_row2(uint32_t *out,const void *row,unsigned width,int fmt){
 const unsigned char *p=row;
 if(fmt==3)for(unsigned x=0;x<width;x++){uint32_t raw=0;if(p)memcpy(&raw,p+x*4,4);out[x*2]=out[x*2+1]=raw;}
 else for(unsigned x=0;x<width;x++){uint16_t raw=0;if(p)memcpy(&raw,p+x*2,2);uint32_t c=sho_unpack_pixel(raw,fmt);out[x*2]=out[x*2+1]=c;}
}
/* Read one sample of each 2x texel into cached scratch, then fixed-size stores.
 * Keep guest format rounding identical to the software framebuffer contract. */
static inline void sho_pack_row2(void *out,const uint32_t *in,unsigned x0,unsigned x1,int fmt){
 unsigned char *p=out;
 if(fmt==3){for(unsigned x=x0;x<x1;x++){uint32_t q=in[x*2];memcpy(p+x*4,&q,4);}return;}
 for(unsigned x=x0;x<x1;x++){
  uint32_t c=in[x*2],r=c&255,g=(c>>8)&255,b=(c>>16)&255,a=c>>24;uint16_t q;
  if(fmt==0)q=(r>>3)|((g>>2)<<5)|((b>>3)<<11);
  else if(fmt==1)q=(r>>3)|((g>>3)<<5)|((b>>3)<<10)|((a>>7)<<15);
  else q=(r>>4)|((g>>4)<<4)|((b>>4)<<8)|((a>>4)<<12);
  memcpy(p+x*2,&q,2);
 }
}
static inline uint32_t sho_copy_565(uint32_t c,int d){
 unsigned channel[3];
 for(unsigned k=0;k<3;k++){int v=((c>>(k*8))&255)+d;channel[k]=v<0?0:v>255?255:v;}
 return 0xFF000000u|((channel[0]>>3)*255/31)|(((channel[1]>>2)*255/63)<<8)|(((channel[2]>>3)*255/31)<<16);
}
/* Exact staging conversion, including independent high-resolution samples.
 * x/y are physical destination coordinates; dither belongs to guest pixels.
 * Input/output may be the same cached row. Bounds are proved by copy_plan. */
static inline void sho_copy_row_565(uint32_t *out,const uint32_t *in,unsigned width,
 unsigned x,unsigned y,unsigned scale,const psp_blend_state *blend){
 for(unsigned k=0;k<width;k++){
  int d=blend->dither?blend->dither_m[(y/scale)&3][((x+k)/scale)&3]:0;
  out[k]=sho_copy_565(in[k],d);
 }
}
static inline int sho_rect_hits_range(uint32_t base,unsigned stride,unsigned bpp,
                                     sho_rect r,uint32_t addr,uint32_t bytes){
 if(!bytes||r.x0>=r.x1||r.y0>=r.y1)return 0;
 uint64_t end=(uint64_t)addr+bytes;
 uint64_t first=(uint64_t)base+((uint64_t)r.y0*stride+r.x0)*bpp;
 uint64_t last=(uint64_t)base+((uint64_t)(r.y1-1)*stride+r.x1)*bpp;
 if(end<=first||(uint64_t)addr>=last)return 0;
 /* All rows have the same spacing. Test the row containing addr, then the
    next row if addr lies in padding. No walk through the rectangle's height.
    The bounding rejection above also handles 32-bit addresses without wrap. */
 if((uint64_t)addr<first)return 1;
 uint64_t pitch=(uint64_t)stride*bpp;
 if(!pitch)return 1;
 uint64_t row=((uint64_t)addr-first)/pitch;
 uint64_t height=(uint64_t)(r.y1-r.y0);
 if(row>=height)row=height-1;
 uint64_t lo=first+row*pitch,hi=lo+(uint64_t)(r.x1-r.x0)*bpp;
 return (uint64_t)addr<hi||(row+1<height&&end>lo+pitch);
}
static inline int sho_copy_integer(float value,int *result){
 if(!isfinite(value)||value<0||value>2048||floorf(value)!=value)return 0;
 *result=(int)value;return 1;
}
/* Destination RGB565 has no observable alpha/stencil byte. No blend, test,
 * mask, dither, logic op, fog or light can be discarded by this replacement.
 * Disabled depth testing also disables depth writes (PSP contract). */
static inline unsigned sho_sprite_copy_plan_policy(int primitive,const psp_vertex *v,int n,
 const psp_tex_state *tex,const psp_blend_state *blend,int depth,int fog,int light,
 int destination_fmt,unsigned dw,unsigned dh,const int clip[4],
 sho_copy_rect *out,unsigned capacity,int shader_dither){
 if(primitive!=PSP_PRIM_SPRITES||n<2||(n&1)||(unsigned)n/2>capacity||
    destination_fmt!=0||tex->fmt!=3||tex->func!=3||tex->swizzled||tex->color_double||
    depth||fog||light||tex->max_level||!blend->write_colour||blend->stencil_test||blend->alpha_test||
    blend->colour_test||blend->logic_enable||(blend->dither&&!shader_dither)||(blend->pixel_mask&0xFFFFFFu))return 0;
 if(blend->enable&&!(blend->eq==0&&blend->src==10&&blend->dst==10&&
      (blend->fixa&0xFFFFFFu)==0xFFFFFFu&&(blend->fixb&0xFFFFFFu)==0))return 0;
 unsigned count=0;
 for(int i=0;i<n;i+=2){
  int x0,y0,x1,y1,u0,v0,u1,v1;
  if(!v[i].screen_space||!v[i+1].screen_space||
     !sho_copy_integer(v[i].precise?v[i].precise_x:v[i].x/16.f,&x0)||
     !sho_copy_integer(v[i].precise?v[i].precise_y:v[i].y/16.f,&y0)||
     !sho_copy_integer(v[i+1].precise?v[i+1].precise_x:v[i+1].x/16.f,&x1)||
     !sho_copy_integer(v[i+1].precise?v[i+1].precise_y:v[i+1].y/16.f,&y1)||
     !sho_copy_integer(v[i].u,&u0)||!sho_copy_integer(v[i].v,&v0)||
     !sho_copy_integer(v[i+1].u,&u1)||!sho_copy_integer(v[i+1].v,&v1)||
     x1<=x0||y1<=y0||x1-x0!=u1-u0||y1-y0!=v1-v0||
     u1>tex->w||v1>tex->h||x1>(int)dw||y1>(int)dh)return 0;
  int cx0=x0<clip[0]?clip[0]:x0,cy0=y0<clip[1]?clip[1]:y0;
  int cx1=x1>clip[2]+1?clip[2]+1:x1,cy1=y1>clip[3]+1?clip[3]+1:y1;
  if(cx0>=cx1||cy0>=cy1)continue;
  sho_copy_rect r={(unsigned)(u0+cx0-x0),(unsigned)(v0+cy0-y0),
       (unsigned)cx0,(unsigned)cy0,(unsigned)(cx1-cx0),(unsigned)(cy1-cy0)};
  /* Coalesce adjacent PSP stripes to one hardware transfer. */
  if(count){sho_copy_rect *p=&out[count-1];
   if(p->sy==r.sy&&p->dy==r.dy&&p->h==r.h&&p->sx+p->w==r.sx&&p->dx+p->w==r.dx){p->w+=r.w;continue;}}
  out[count++]=r;
 }
 return count;
}
static inline unsigned sho_sprite_copy_plan(int primitive,const psp_vertex *v,int n,
 const psp_tex_state *tex,const psp_blend_state *blend,int depth,int fog,int light,
 int destination_fmt,unsigned dw,unsigned dh,const int clip[4],sho_copy_rect *out,unsigned capacity){
 return sho_sprite_copy_plan_policy(primitive,v,n,tex,blend,depth,fog,light,destination_fmt,dw,dh,clip,out,capacity,0);
}
#endif
