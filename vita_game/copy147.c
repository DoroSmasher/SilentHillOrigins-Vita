/* Exact cached host RGB565 conversion. Never accesses guest RAM or GPU state.
 * DMA and uncached/cached staging are owned by renderer.c outside the pool. */
#include <stdint.h>
#include <string.h>
#include "claude_pool.h"
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

typedef struct {
 uint32_t *pixels,*transfer;unsigned w,h,pitch,dx,dy,scale;
 int dither;int8_t matrix[4][4];
} copy147_job;

#if defined(__ARM_NEON)
static uint16x8_t div_small147(uint16x8_t v,unsigned reciprocal){
 uint16x4_t r=vdup_n_u16(reciprocal);
 return vcombine_u16(vshrn_n_u32(vmull_u16(vget_low_u16(v),r),16),
                    vshrn_n_u32(vmull_u16(vget_high_u16(v),r),16));
}
static uint8x8_t quant147(uint8x8_t bytes,int16x8_t d,int green){
 int16x8_t sum=vaddq_s16(vreinterpretq_s16_u16(vmovl_u8(bytes)),d);
 uint16x8_t clamped=vreinterpretq_u16_s16(vmaxq_s16(vdupq_n_s16(0),vminq_s16(vdupq_n_s16(255),sum)));
 uint16x8_t q=green?vshrq_n_u16(clamped,2):vshrq_n_u16(clamped,3);
 uint16x8_t correction=green?div_small147(q,3121):div_small147(vmulq_n_u16(q,7),2115);
 return vmovn_u16(vaddq_u16(green?vshlq_n_u16(q,2):vshlq_n_u16(q,3),correction));
}
#endif

static void row147(uint32_t *pixels,unsigned w,unsigned dx,unsigned gy,unsigned scale,
                   int enabled,const int8_t matrix[4][4]){
 unsigned x=0;
#if defined(__ARM_NEON)
 /* Scale 1/2 makes the dither period divide eight. The same vector can be
  * reused for all eight-pixel groups; no per-pixel division/modulo. */
 int16_t ds[8];for(unsigned i=0;i<8;i++)ds[i]=enabled?matrix[gy&3][(dx+i/scale)&3]:0;
 int16x8_t d=vld1q_s16(ds);
 for(;x+8<=w;x+=8){
  uint8x8x4_t rgba=vld4_u8((const uint8_t*)(pixels+x));
  rgba.val[0]=quant147(rgba.val[0],d,0);
  rgba.val[1]=quant147(rgba.val[1],d,1);
  rgba.val[2]=quant147(rgba.val[2],d,0);
  rgba.val[3]=vdup_n_u8(255);vst4_u8((uint8_t*)(pixels+x),rgba);
 }
#endif
 for(;x<w;x++){
  uint32_t p=pixels[x],out=0xff000000u;
  int d=enabled?matrix[gy&3][(dx+x/scale)&3]:0;
  for(unsigned c=0;c<3;c++){
   int v=(int)((p>>(8*c))&255)+d;if(v<0)v=0;if(v>255)v=255;
   unsigned shift=c==1?2:3,max=c==1?63:31;
   out|=((unsigned)(v>>shift)*255/max)<<(8*c);
  }
  pixels[x]=out;
 }
}

static void lane147(void *opaque,unsigned lane){
 const copy147_job *j=opaque;
 unsigned first=j->h*lane/SHO_POOL_LANES,end=j->h*(lane+1)/SHO_POOL_LANES;
 for(unsigned y=first;y<end;y++){
  uint32_t *cached=j->pixels+y*j->pitch,*transfer=j->transfer+y*j->pitch;
  memcpy(cached,transfer,j->w*4);
  row147(cached,j->w,j->dx,j->dy+y/j->scale,j->scale,j->dither,j->matrix);
  memcpy(transfer,cached,j->w*4);
 }
 __sync_synchronize(); /* Publish uncached writes before this lane signals join. */
}

void sho_copy147_process(uint32_t *pixels,uint32_t *transfer,unsigned w,unsigned h,unsigned pitch,
                         unsigned dx,unsigned dy,unsigned scale,int dither,const int8_t matrix[4][4]){
 copy147_job j={pixels,transfer,w,h,pitch,dx,dy,scale,dither,{{0}}};
 memcpy(j.matrix,matrix,sizeof j.matrix);sho_pool_run(SHO_POOL_COPY147,lane147,&j);
 __sync_synchronize();
}

unsigned sho_copy147_selftest(void){
 unsigned errors=0;
 for(unsigned byte=0;byte<256;byte++)for(int d=-8;d<8;d++){
  uint32_t pixels[8];int8_t matrix[4][4];memset(matrix,d,sizeof matrix);
  for(unsigned i=0;i<8;i++)pixels[i]=byte|(byte<<8)|(byte<<16);
  row147(pixels,8,3,2,2,1,matrix);
  int v=(int)byte+d;if(v<0)v=0;if(v>255)v=255;
  unsigned r=(unsigned)(v>>3)*255/31,g=(unsigned)(v>>2)*255/63;
  uint32_t expected=0xff000000u|r|(g<<8)|(r<<16);
  for(unsigned i=0;i<8;i++)errors+=pixels[i]!=expected;
 }
 return errors;
}
