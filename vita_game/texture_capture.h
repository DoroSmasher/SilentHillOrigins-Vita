#ifndef SHO_TEXTURE_CAPTURE_H
#define SHO_TEXTURE_CAPTURE_H
#include "texrange173.h"
#include <limits.h>

/* One base-relative span covers decoder borrows AND existing cache-generation
 * queries. This is a per-format extent, not a promise that every byte is read.
 * Keep the historical envelope for unsupported formats/disabled texrange173. */
static inline int sho_texture_capture_extent(const psp_tex_state *t,
 const psp_clut_state *c,int precise,uint32_t *bytes,uint32_t *version){
 if(t->stride<=0||t->stride>4096||t->w<=0||t->w>1024||t->h<=0||t->h>1024)return 0;
 const uint64_t row=(((uint64_t)(t->stride>(unsigned)t->w?t->stride:(unsigned)t->w)*4u)+15u)&~UINT64_C(15);
 const uint64_t envelope=row*(((uint64_t)t->h+7u)&~UINT64_C(7));
 uint32_t generation=(uint32_t)t->stride*(uint32_t)t->h*4u,clut=4096;
 const unsigned hb=(unsigned)sho_tex_halfbytes173(t->fmt);
 if(!precise||!hb){*bytes=(uint32_t)envelope;*version=generation;return envelope<=UINT_MAX;}
 sho_tex_ranges173(t,c,&generation,&clut);
 /* resident181 starts with a 4096-byte generation floor, texture_for does
  * not. Both queries must be covered, even on tiny 8888 textures. */
 uint32_t resident=(uint32_t)t->stride*(uint32_t)t->h*4u;
 if(resident<4096)resident=4096;
 sho_tex_ranges173(t,c,&resident,&clut);
 const uint64_t pitch=(uint64_t)(unsigned)t->stride*hb/2u;
 const uint64_t x=(uint64_t)(unsigned)(t->w-1)*hb/2u,y=(unsigned)(t->h-1);
 const uint64_t off=t->swizzled&&pitch>=16
  ?((y/8u)*(pitch/16u)+x/16u)*128u+(y%8u)*16u+x%16u
  :y*pitch+x;
 uint64_t extent=off+(hb>2?hb/2u:1u);
 if(extent<generation)extent=generation;
 if(extent<resident)extent=resident;
 /* gpu_ram_copy_texture validates a materialised CLUT8 RAM image as a whole,
  * which can be larger than this texture rectangle. Its descriptor belongs
  * to CPU1. Preserve the old envelope for linear CLUT8 so capture cannot
  * silently disable that existing GPU path; a decoder-only extent is not
  * sufficient proof for that consumer. */
 if(t->fmt==5&&!t->swizzled&&extent<envelope)extent=envelope;
 if(extent>UINT_MAX)return 0;
 *bytes=(uint32_t)extent;*version=generation;return 1;
}
#endif
