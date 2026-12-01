#include "native_image.h"
#include <stdint.h>
static unsigned bytes_per_pixel(unsigned format){return format==NATIVE_IMAGE_RGBA8?4:format<=NATIVE_IMAGE_RGBA4444?2:1;}
static size_t offset(const native_image_source *s,unsigned x,unsigned y,unsigned bpp){
 unsigned bx=s->format==NATIVE_IMAGE_INDEX4?x/2:x*bpp;
 if(!s->swizzled)return (size_t)y*s->row_bytes+bx;
 return (size_t)(y/8)*(s->row_bytes/16)*128+(bx/16)*128+(y%8)*16+bx%16;
}
static unsigned index_at(const native_image_source *s,unsigned x,unsigned y){
 const unsigned char *p=s->bytes;unsigned v=p[offset(s,x,y,1)];
 return s->format==NATIVE_IMAGE_INDEX4?(v>>((x&1)*4))&15:v;
}
int native_image_decode(const native_image_source *s,uint32_t *out,size_t capacity){
 if(!s||!out||!s->bytes||!s->width||!s->height||s->width>4096||s->height>4096||s->format>NATIVE_IMAGE_INDEX8||s->swizzled>1)return -1;
 unsigned bpp=bytes_per_pixel(s->format),minimum=s->format==NATIVE_IMAGE_INDEX4?(s->width+1)/2:s->width*bpp;
 if(s->row_bytes<minimum||(size_t)s->height>SIZE_MAX/s->row_bytes||capacity<(size_t)s->width*s->height)return -1;
 unsigned rows=s->height;
 if(s->swizzled){if(s->row_bytes%16||s->height>UINT32_MAX-7)return -1;rows=(s->height+7)&~7u;}
 if((size_t)rows>SIZE_MAX/s->row_bytes||(size_t)rows*s->row_bytes>s->byte_count)return -1;
 size_t need=(size_t)s->width*s->height*sizeof *out;
 uintptr_t a=(uintptr_t)s->bytes,b=(uintptr_t)out;
 if(need>UINTPTR_MAX-b||s->byte_count>UINTPTR_MAX-a||(a<b+need&&b<a+s->byte_count))return -1;
 if(s->format>=NATIVE_IMAGE_INDEX4){
  if(!s->palette||!s->palette_count||s->palette_count>(s->format==NATIVE_IMAGE_INDEX4?16u:256u))return -1;
  uintptr_t palette=(uintptr_t)s->palette;size_t bytes=(size_t)s->palette_count*4;
  if(bytes>UINTPTR_MAX-palette||(palette<b+need&&b<palette+bytes))return -1;
  for(unsigned y=0;y<s->height;y++)for(unsigned x=0;x<s->width;x++)if(index_at(s,x,y)>=s->palette_count)return -1;
 }
 const unsigned char *data=s->bytes;
 for(unsigned y=0;y<s->height;y++)for(unsigned x=0;x<s->width;x++){
  const unsigned char *p=data+offset(s,x,y,bpp);uint32_t value;
  if(s->format==NATIVE_IMAGE_RGBA8)value=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
  else if(s->format>=NATIVE_IMAGE_INDEX4)value=s->palette[index_at(s,x,y)];
  else{
   unsigned packed=(unsigned)p[0]|(unsigned)p[1]<<8,r,g,b,alpha;
   if(s->format==NATIVE_IMAGE_RGB565){r=packed&31;g=(packed>>5)&63;b=(packed>>11)&31;r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);b=(b<<3)|(b>>2);alpha=255;}
   else if(s->format==NATIVE_IMAGE_RGBA5551){r=packed&31;g=(packed>>5)&31;b=(packed>>10)&31;r=(r<<3)|(r>>2);g=(g<<3)|(g>>2);b=(b<<3)|(b>>2);alpha=(packed&32768)?255:0;}
   else{r=(packed&15)*17;g=((packed>>4)&15)*17;b=((packed>>8)&15)*17;alpha=(packed>>12)*17;}
   value=r|(uint32_t)g<<8|(uint32_t)b<<16|(uint32_t)alpha<<24;
  }
  out[(size_t)y*s->width+x]=value;
 }
 return 0;
}
