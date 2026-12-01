#ifndef SHO_RESIDENT_BATCH95_H
#define SHO_RESIDENT_BATCH95_H
#include <stdint.h>
#include <psprecomp/render.h>
/* Conservative byte intervals: over-rejection costs reuse, never a barrier. */
static int sho_resident95_overlap(uint32_t a,uint64_t n,uint32_t b,uint64_t m){
 return n&&m&&(uint64_t)a<(uint64_t)b+m&&(uint64_t)b<(uint64_t)a+n;
}
/* Absolute indices into the immutable native vertex bank. No bridges between
 * strips/fans: expand each PRIM separately, preserving its triangle ordering. */
static unsigned sho_resident95_count(unsigned prim,unsigned n){
 if(n<3)return 0;
 if(prim==PSP_PRIM_TRIANGLES)return n%3?0:n;
 if(prim==PSP_PRIM_TRIANGLE_STRIP||prim==PSP_PRIM_TRIANGLE_FAN)return 3*(n-2);
 return 0;
}
static unsigned sho_resident95_indices(unsigned prim,unsigned first,unsigned n,
                                       uint16_t *out,unsigned capacity){
 unsigned count=sho_resident95_count(prim,n);
 if(!count||count>capacity||first>65535||n>65536-first)return 0;
 unsigned at=0;
 for(unsigned i=2;i<n;i+=prim==PSP_PRIM_TRIANGLES?3:1){
  unsigned a=prim==PSP_PRIM_TRIANGLE_FAN?0:i-2,b=i-1;
  if(prim==PSP_PRIM_TRIANGLE_STRIP&&((i-2)&1)){unsigned swap=a;a=b;b=swap;}
  out[at++]=(uint16_t)(first+a);out[at++]=(uint16_t)(first+b);out[at++]=(uint16_t)(first+i);
 }
 return at;
}
#endif
