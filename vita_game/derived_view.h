/* Claude 208: the CPU halves of the native palette pass (derived_view.inc).
 *
 * A CLUT16/CLUT32 texture read from a render target takes each texel's index
 * as ((word >> shift) & mask) | start (render.h set_clut). mask is at most 255,
 * so the index depends only on the byte v = (word >> shift) & 255. The pass
 * splits that in two: the shader extracts v from the target's pixel bytes,
 * and a 256-entry table built here maps v to the palette colour, mask and
 * start included. tests/derived_view_test.c checks both halves together
 * against the actual decoder (repo/src/render.c). */
#ifndef SHO_DERIVED_VIEW_H
#define SHO_DERIVED_VIEW_H
#include <stdint.h>
#include <string.h>

/* render.c expand16: a 16-bit palette entry to RGBA8 (R in the low byte). */
static inline uint32_t sho_palette_expand16(uint32_t p,int fmt){
 uint32_t r,g,b,a;
 if(fmt==0){r=p&0x1F;r=(r<<3)|(r>>2);g=(p>>5)&0x3F;g=(g<<2)|(g>>4);b=(p>>11)&0x1F;b=(b<<3)|(b>>2);a=0xFF;}
 else if(fmt==1){r=p&0x1F;r=(r<<3)|(r>>2);g=(p>>5)&0x1F;g=(g<<3)|(g>>2);b=(p>>10)&0x1F;b=(b<<3)|(b>>2);a=(p>>15)?0xFF:0;}
 else{r=p&0xF;r=(r<<4)|r;g=(p>>4)&0xF;g=(g<<4)|g;b=(p>>8)&0xF;b=(b<<4)|b;a=(p>>12)&0xF;a=(a<<4)|a;}
 return (a<<24)|(b<<16)|(g<<8)|r;
}
/* Palette entries the table reads: indices 0..(start|mask). */
static inline uint32_t sho_palette_bytes(int fmt,int mask,int start){
 return ((uint32_t)(start|mask)+1u)*(fmt==3?4u:2u);
}
/* lut[v] = palette[(v & mask) | start] as RGBA8. clut holds
 * sho_palette_bytes(fmt,mask,start) bytes of the guest palette. */
static inline void sho_palette_lut_build(uint32_t lut[256],const uint8_t *clut,int fmt,int mask,int start){
 for(unsigned v=0;v<256;v++){
  const unsigned index=(v&(unsigned)mask)|(unsigned)start;uint32_t raw=0;
  if(fmt==3)memcpy(&raw,clut+(size_t)index*4,4);
  else{uint16_t h;memcpy(&h,clut+(size_t)index*2,2);raw=sho_palette_expand16(h,fmt);}
  lut[v]=raw;
 }
}
/* The shader's index byte: one-hot selectors pick byte shift/8 (lo) and the
 * next byte (hi, zero past the word); v = floor((lo + 256*hi) * 2^-(shift%8))
 * mod 256. Every intermediate is an integer below 2^16, exact in float32. */
static inline void sho_palette_selectors(int shift,float lo[4],float hi[4],float *scale){
 for(int i=0;i<4;i++){lo[i]=i==shift/8?1.f:0.f;hi[i]=i==shift/8+1?1.f:0.f;}
 *scale=1.f/(float)(1u<<(shift%8));
}
/* The same arithmetic in C, in float32, as the test's model of the shader. */
static inline unsigned sho_palette_index_byte(const float bytes[4],int shift){
 float lo[4],hi[4],scale;sho_palette_selectors(shift,lo,hi,&scale);
 float l=0,h=0;for(int i=0;i<4;i++){l+=bytes[i]*lo[i];h+=bytes[i]*hi[i];}
 float v=(float)(int)((l+h*256.f)*scale);   /* floor: non-negative */
 v=v-(float)(int)(v/256.f)*256.f;
 return (unsigned)v;
}
/* Palette table slots. A table may be rewritten only when no queued GPU work
 * can still read it: it was last BOUND before the latest full drain
 * (gpu_epoch advances on each drain). The epoch is stamped at the actual
 * binding, after every drain the pass can do, never at lookup: a drain
 * between lookup and binding would otherwise leave a table bound in the new
 * epoch carrying the old one, and the next lookup would overwrite it while
 * the draw is pending (Sol review of 2c8da97). */
typedef struct {uint32_t addr;int fmt,mask,start;uint64_t generation,epoch;int valid;} sho_lut_slot;
/* Index of the slot holding this palette (*hit=1), else of a slot that may be
 * rebuilt (*hit=0), else -1: every slot is bound in the current epoch. */
static inline int sho_lut_find(const sho_lut_slot *s,unsigned n,uint32_t addr,int fmt,int mask,int start,uint64_t generation,uint64_t epoch,int *hit){
 int free_slot=-1;*hit=0;
 for(unsigned i=0;i<n;i++){
  if(s[i].valid&&s[i].addr==addr&&s[i].fmt==fmt&&s[i].mask==mask&&s[i].start==start&&s[i].generation==generation){*hit=1;return (int)i;}
  if(free_slot<0&&(!s[i].valid||s[i].epoch!=epoch))free_slot=(int)i;
 }
 return free_slot;
}
/* Vertex stream: a pass needing `required` vertices past `used` of
 * `capacity` must first drain the GPU (complete) before the stream restarts
 * at offset 0; queued draws still read the earlier bytes until then. */
static inline int sho_stream_restart_needed(unsigned used,unsigned capacity,unsigned required){
 return used>capacity||required>capacity-used;
}
#endif
