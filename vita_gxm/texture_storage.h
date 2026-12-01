/* Native SGX RGBA8 storage. No shader/material/UV changes.
 * Independent implementation of rectangular Morton order: Y occupies the
 * low bit, X the next; excess bits of the longer axis follow the square.
 * GXM alignment/API: VitaSDK psp2/gxm.h. Layout convention cross-checked
 * against vitaGL source/utils/texture_swizzler.cpp; no code copied from it.
 */
#ifndef SHO_TEXTURE_STORAGE_H
#define SHO_TEXTURE_STORAGE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define SHO_TEXTURE_SLOTS 256u
#define SHO_TEXTURE_POOL_LIMIT (64u*1024u*1024u)
#define SHO_TEXTURE_SUBALIGN 64u
#define SHO_TEXTURE_VARIANTS 3u
typedef struct {
 unsigned w,h,stride,linear_offset,swizzled_offset,linear_bytes,swizzled_bytes;
} sho_texture_entry;
typedef struct {
 sho_texture_entry entries[SHO_TEXTURE_SLOTS];
 unsigned linear_bytes,swizzled_bytes,count;
} sho_texture_plan;
static inline int sho_texture_power2(unsigned n){return n&&!(n&(n-1));}
static inline int sho_texture_reserve(unsigned *end,unsigned bytes,unsigned *offset){
 if(!bytes||*end>SHO_TEXTURE_POOL_LIMIT-SHO_TEXTURE_SUBALIGN)return 0;
 unsigned start=(*end+SHO_TEXTURE_SUBALIGN-1)&~(SHO_TEXTURE_SUBALIGN-1);
 if(bytes>SHO_TEXTURE_POOL_LIMIT-start)return 0;
 *offset=start;*end=start+bytes;return 1;
}
static inline int sho_texture_add(sho_texture_plan *plan,unsigned id,unsigned w,unsigned h){
 if(!id||id>=SHO_TEXTURE_SLOTS||plan->entries[id].w||!w||!h||w>2048||h>2048)return 0;
 /* Non-POT captures need a separate arbitrary-layout experiment, not silent
  * padding that would change the sampled dimensions. Refuse before allocation. */
 if(!sho_texture_power2(w)||!sho_texture_power2(h))return 0;
 sho_texture_entry e={0};e.w=w;e.h=h;e.stride=(w+7)&~7u;
 e.linear_bytes=e.stride*h*4;e.swizzled_bytes=w*h*4;
 unsigned linear=plan->linear_bytes,swizzled=plan->swizzled_bytes;
 if(!sho_texture_reserve(&linear,e.linear_bytes,&e.linear_offset)||
    !sho_texture_reserve(&swizzled,e.swizzled_bytes,&e.swizzled_offset))return 0;
 plan->linear_bytes=linear;plan->swizzled_bytes=swizzled;
 plan->entries[id]=e;plan->count++;return 1;
}
static inline unsigned sho_texture_index(unsigned x,unsigned y,unsigned w,unsigned h){
 unsigned out=0,dst=0;
 for(unsigned bit=1;bit<w||bit<h;bit<<=1){
  if(bit<h){if(y&bit)out|=1u<<dst;dst++;}
  if(bit<w){if(x&bit)out|=1u<<dst;dst++;}
 }
 return out;
}
static inline void sho_texture_swizzle(void *destination,const void *source,const sho_texture_entry *e){
 unsigned xo[2048],yo[2048];unsigned char *d=destination;const unsigned char *s=source;
 for(unsigned x=0;x<e->w;x++)xo[x]=sho_texture_index(x,0,e->w,e->h);
 for(unsigned y=0;y<e->h;y++)yo[y]=sho_texture_index(0,y,e->w,e->h);
 for(unsigned y=0;y<e->h;y++)for(unsigned x=0;x<e->w;x++)
  memcpy(d+4*(xo[x]|yo[y]),s+4*(y*e->stride+x),4);
}
static inline int sho_texture_verify(const void *linear,const void *packed,const sho_texture_entry *e){
 const unsigned char *a=linear,*b=packed;unsigned xo[2048],yo[2048];
 for(unsigned x=0;x<e->w;x++)xo[x]=sho_texture_index(x,0,e->w,e->h);
 for(unsigned y=0;y<e->h;y++)yo[y]=sho_texture_index(0,y,e->w,e->h);
 for(unsigned y=0;y<e->h;y++)for(unsigned x=0;x<e->w;x++)
  if(memcmp(a+4*(y*e->stride+x),b+4*(xo[x]|yo[y]),4))return 0;
 return 1;
}
#endif
