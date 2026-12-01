#ifndef SHO_TEXRANGE173_H
#define SHO_TEXRANGE173_H
#include <stdint.h>
#include <psprecomp/render.h>
/* Claude 173: the guest bytes texture_for's decode of level 0 can read, for
 * its change generations. The old ranges were stride*h*4 texel bytes (8x a
 * CLUT4 texture: its neighbours' writes re-decoded it every frame) and 4096
 * CLUT bytes (all packed palettes around it). render.c decode_bulk reads
 * texels at swizzled_byte(x*hb/2, y, pitch) < pitch*roundup(h,8)+128 when a
 * row fits its pitch, and palette entries ((start|mask)+1)*entry_bytes.
 * Anything else keeps the old, larger range. */
static inline int sho_tex_halfbytes173(int fmt){
 static const int hb[8]={4,4,4,8,1,2,4,8};return fmt>=0&&fmt<8?hb[fmt]:0;
}
static inline void sho_tex_ranges173(const psp_tex_state *t,const psp_clut_state *c,uint32_t *tex_bytes,uint32_t *clut_bytes){
 const int hb=sho_tex_halfbytes173(t->fmt);
 if(hb&&t->stride>0&&t->w>0&&t->h>0){
  const uint64_t pitch=(uint64_t)(uint32_t)t->stride*(uint32_t)hb/2,row=(uint64_t)(uint32_t)t->w*(uint32_t)hb/2;
  if(row<=pitch){const uint64_t b=pitch*(((uint64_t)(uint32_t)t->h+7)&~7ull)+128;if(b<*tex_bytes)*tex_bytes=(uint32_t)b;}
 }
 if(t->fmt>=4&&t->fmt<8&&c->mask>=0&&c->mask<=255&&c->start>=0&&c->start<65536){
  const uint64_t n=((uint64_t)(uint32_t)(c->start|c->mask)+1)*(c->fmt==3?4u:2u);if(n<*clut_bytes)*clut_bytes=(uint32_t)n;
 }
}
#endif
