#ifndef SHO_NGX_OUTPUT_H
#define SHO_NGX_OUTPUT_H
#include <stdint.h>
#include <string.h>
/* A native frame owns the region its screen-copy draw actually wrote.
 * The other renderer's current SetFrameBuf can belong to another frame. */
typedef struct {
 uint32_t canvas,address,stride,bpp,x,y;
 unsigned valid;
} sho_ngx_output;
static float sho_ngx_output_component(const uint8_t *p,unsigned kind){
 if(kind==3){float v;memcpy(&v,p,4);return v;}
 if(kind==2){int16_t v;memcpy(&v,p,2);return (float)v;}
 return (float)(int8_t)*p;
}
/* Expanded through sprites, four vertices per strip in 00,10,01,11 order.
 * Accept only a complete, contiguous screen rectangle inside this canvas. */
static int sho_ngx_output_region(sho_ngx_output *out,uint32_t canvas,unsigned stride,
 unsigned bpp,unsigned w,unsigned h,uint32_t requested,const void *vertices,
 unsigned vertex_count,unsigned vertex_stride,unsigned pos_offset,unsigned kind){
 const unsigned size=kind==1?1:kind==2?2:kind==3?4:0;
 if(!out||!vertices||!size||!vertex_count||vertex_count%4||!bpp||stride<w||w<480||h<272||
    pos_offset>vertex_stride||vertex_stride-pos_offset<3*size)return 0;
 const uint64_t end=(uint64_t)canvas+(uint64_t)stride*h*bpp;
 if(requested<canvas||(uint64_t)requested>=end)return 0;
 const uint8_t *v=vertices;float start=0,top=0,last=0;
 for(unsigned i=0;i<vertex_count;i+=4){
  float x[4],y[4];
  for(unsigned j=0;j<4;j++){
   const uint8_t *p=v+(size_t)(i+j)*vertex_stride+pos_offset;
   x[j]=sho_ngx_output_component(p,kind);y[j]=sho_ngx_output_component(p+size,kind);
  }
  if(!i){start=last=x[0];top=y[0];}
  if(!(x[0]==last&&x[2]==x[0]&&x[3]==x[1]&&x[1]>x[0]&&
       y[0]==top&&y[1]==top&&y[2]==top+272&&y[3]==y[2]))return 0;
  last=x[1];
 }
 if(!(start>=0&&start<=w-480&&top>=0&&top<=h-272&&last==start+480))return 0;
 const unsigned x=(unsigned)start,y=(unsigned)top;
 if((float)x!=start||(float)y!=top)return 0;
 const uint64_t a=(uint64_t)canvas+((uint64_t)y*stride+x)*bpp;
 if(a>UINT32_MAX)return 0;
 *out=(sho_ngx_output){canvas,(uint32_t)a,stride,bpp,x,y,1};return 1;
}
#endif
