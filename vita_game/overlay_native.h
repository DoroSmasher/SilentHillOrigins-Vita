#ifndef SHO_OVERLAY_NATIVE_H
#define SHO_OVERLAY_NATIVE_H
/* Overlay storage is cached RAM; display pixels can be uncached CDRAM.
 * Never read display pixels and never write them one pixel at a time when
 * a contiguous opaque run can be sent with wide stores. Nonzero has the
 * same overwrite semantics as the original compositor (no alpha blending). */
#include <stdint.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
typedef struct { uint32_t bits[17]; } sho_overlay_rows;
static inline void sho_overlay_mark(sho_overlay_rows *rows,int a,int b){
 if(a<0)a=0;if(b>544)b=544;
 for(int y=a;y<b;y++)rows->bits[(unsigned)y/32]|=1u<<((unsigned)y%32);
}
static inline int sho_overlay_dirty(const sho_overlay_rows *rows,unsigned y){
 return (rows->bits[y/32]>>(y%32))&1u;
}
static inline void sho_overlay_reset(sho_overlay_rows *rows){memset(rows,0,sizeof *rows);}
static inline void sho_overlay_clear(uint32_t *overlay,sho_overlay_rows *rows){
 for(unsigned y=0;y<544;y++)if(sho_overlay_dirty(rows,y))memset(overlay+y*1024u,0,960u*4);
 sho_overlay_reset(rows);
}
static inline void sho_overlay_copy(uint32_t *dst,const uint32_t *src,unsigned count){
#if defined(__ARM_NEON)
 while(count>=16){
  uint32x4_t a=vld1q_u32(src),b=vld1q_u32(src+4),c=vld1q_u32(src+8),d=vld1q_u32(src+12);
  vst1q_u32(dst,a);vst1q_u32(dst+4,b);vst1q_u32(dst+8,c);vst1q_u32(dst+12,d);
  src+=16;dst+=16;count-=16;
 }
 while(count>=4){vst1q_u32(dst,vld1q_u32(src));src+=4;dst+=4;count-=4;}
 while(count--)*dst++=*src++;
#else
 memcpy(dst,src,(size_t)count*4);
#endif
}
/* Return the actual dirty-row count, not the bounding rectangle height. */
static inline unsigned sho_overlay_merge(uint32_t *pixels,const uint32_t *overlay,const sho_overlay_rows *rows){
 unsigned touched=0;
 for(unsigned y=0;y<544;y++)if(sho_overlay_dirty(rows,y)){
  touched++;const uint32_t *src=overlay+y*1024u;unsigned x=0;
  while(x<960){
   while(x<960&&!src[x])x++;
   unsigned begin=x;while(x<960&&src[x])x++;
   if(x>begin)sho_overlay_copy(pixels+y*1024u+begin,src+begin,x-begin);
  }
 }
 return touched;
}
#endif
