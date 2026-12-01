/* Explicit performance-first debug profile. Normal builds keep all effects. */
#ifndef SHO_NGU_DEBUG_H
#define SHO_NGU_DEBUG_H
#include <stddef.h>
#include <stdint.h>
#include "ngu.h"
#include "flash293.h"
#ifndef SHO_NGX_CPU_BYPASS
#define SHO_NGX_CPU_BYPASS 0
#endif
#ifndef SHO_NGX_NATIVE_SCALE
#define SHO_NGX_NATIVE_SCALE 1
#endif
#ifndef SHO_NGX_RESTORE_FOG
#define SHO_NGX_RESTORE_FOG 0
#endif
enum {NGU_DEBUG_FOG=1,NGU_DEBUG_COMPOSITE,NGU_DEBUG_PARTICLE,NGU_DEBUG_SHADOW,
      NGU_DEBUG_LIGHT,NGU_DEBUG_SELF_COPY,NGU_DEBUG_REASONS};
typedef struct {unsigned shadow;} sho_ngu_debug_filter;
static inline uint32_t sho_ngu_debug_vram(uint32_t a){
 a&=0x0fffffffu;
 return a<0x00200000u||(a&0x0f000000u)==0x04000000u?0x04000000u|(a&0x001fffffu):a;
}
static inline unsigned sho_ngu_debug_skip(sho_ngu_debug_filter *s,const ngu_record *rec){
 if(rec->kind==NGU_REC_LIGHT){
  if(rec->vtype==SHO_FLASH293_SHADOW_BEGIN)s->shadow=1;
  if(rec->vtype==SHO_FLASH293_SHADOW_END)s->shadow=0;
  return NGU_DEBUG_LIGHT;
 }
 if(s->shadow)return NGU_DEBUG_SHADOW;
 if(rec->kind!=NGU_REC_DRAW&&rec->kind!=NGU_REC_CLEAR)return 0;
 const ngu_raster *r=rec->blk[NGU_BLK_RASTER];if(!r)return 0;
 const uint32_t target=sho_ngu_debug_vram(r->fbp);
 if(!SHO_NGX_RESTORE_FOG&&target==0x04170000u)return NGU_DEBUG_FOG;
 if(rec->kind!=NGU_REC_DRAW)return 0;
 /* The sprite field is part of the visible fog, not an independent effect
    that can remain omitted when restoring its mask/composite. */
 if(!SHO_NGX_RESTORE_FOG&&rec->prim==6&&!(rec->vtype&0x800000u))return NGU_DEBUG_PARTICLE;
 const ngu_texture *tx=rec->blk[NGU_BLK_TEX];
 if(tx&&(r->enable&(1u<<NGU_TEXTURE_2D))){
  const uint32_t source=sho_ngu_debug_vram(tx->addr[0]);
  if(!SHO_NGX_RESTORE_FOG&&source==0x04170000u)return NGU_DEBUG_COMPOSITE;
  if(rec->prim==6&&(rec->vtype&0x800000u)&&target==0x0404c000u&&source==target)
   return NGU_DEBUG_SELF_COPY;
 }
 return 0;
}
/* POINT exposure bytes are guest pixels 480/481 at either native scale. */
static inline uint32_t sho_ngu_debug_exposure_pair(const uint32_t *row,unsigned width,unsigned scale){
 if(!row||(scale!=1&&scale!=2)||width<482u*scale)return 0;
 return 0x10000u|(row[480u*scale]&255u)|((row[481u*scale]&255u)<<8);
}
/* Read each source pixel once; all display destinations, including c347's
 * unmapped overlays, are written by CPU. Row padding remains untouched. */
static inline int sho_ngu_debug_upscale(uint32_t *dst,unsigned dp,unsigned dh,
 const uint32_t *src,unsigned sp,unsigned sh,unsigned w,unsigned h){
 if(!dst||!src||!w||!h||w>sp||h>sh||w>dp/2u||h>dh/2u)return 0;
 for(unsigned y=0;y<h;y++){
  uint32_t *a=dst+(size_t)(2u*y)*dp,*b=a+dp;const uint32_t *row=src+(size_t)y*sp;
  for(unsigned x=0;x<w;x++){uint32_t p=row[x]|0xff000000u;a[2*x]=a[2*x+1]=b[2*x]=b[2*x+1]=p;}
 }
 return 1;
}
#endif
