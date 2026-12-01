/* Prove the native fog draw's alpha test cannot reject any fragment.
 * Read the final, GPU-owned vertex input, not guest addresses or a hash.
 * A conservative proof failure retains the original discard shader. */
#ifndef SHO_NGU_FOG_ALPHA_H
#define SHO_NGU_FOG_ALPHA_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ngu.h"

static inline int sho_ngu_fog_alpha_address(uint32_t a,uint32_t offset){
 a&=0x0fffffffu;
 return (a<0x00200000u||(a&0x0f000000u)==0x04000000u)&&(a&0x001fffffu)==offset;
}
/* A complete RGB write can use an opaque GXM pass only if it preserves the
 * existing RGB. Track an actually executed zero clear, then only operations
 * that mathematically preserve zero. Never infer colour from an address. */
typedef struct {unsigned known;int rect[4];} sho_ngu_fog_rgb;
static inline int sho_ngu_fog_rgb_layout(const ngu_raster *r){
 return r&&sho_ngu_fog_alpha_address(r->fbp,0x00170000u)&&r->fbw==512&&r->psm==3;
}
static inline void sho_ngu_fog_rgb_step(sho_ngu_fog_rgb *s,const ngu_record *rec,int submitted){
 if(!submitted||!rec||rec->kind>NGU_REC_CLEAR){s->known=0;return;}
 const ngu_raster *r=rec->blk[NGU_BLK_RASTER];const ngu_view *v=rec->blk[NGU_BLK_VIEW];
 if(!r||!v){s->known=0;return;}
 if(!sho_ngu_fog_alpha_address(r->fbp,0x00170000u))return;
 if(!sho_ngu_fog_rgb_layout(r)){s->known=0;return;}
 if(rec->kind==NGU_REC_CLEAR){
  if(!(rec->vtype&1u))return; /* Depth/stencil-only clear does not change RGB. */
  s->known=0;
  if((rec->vaddr&0x00ffffffu)||v->scissor[0]<0||v->scissor[1]<0||
     v->scissor[2]<v->scissor[0]||v->scissor[3]<v->scissor[1])return;
  memcpy(s->rect,v->scissor,sizeof s->rect);s->known=1;return;
 }
 if(!s->known||(r->pixel_mask&0x00ffffffu)==0x00ffffffu)return;
 /* The initial through draw uses reverse subtract with FIX one on both
    sides. clamp(0 - Cs,0,1) remains zero for every nonnegative shader output,
    including textured/alpha-tested pixels and partial depth coverage. */
 if((r->enable&(1u<<NGU_BLEND))&&r->blend_op==2&&r->blend_src==10&&r->blend_dst==10&&
    r->blend_fix_src==0x00ffffffu&&r->blend_fix_dst==0x00ffffffu)return;
 s->known=0;
}
static inline int sho_ngu_fog_rgb_contains(const sho_ngu_fog_rgb *s,const ngu_record *rec){
 if(!s->known||!rec||!sho_ngu_fog_rgb_layout(rec->blk[NGU_BLK_RASTER]))return 0;
 const ngu_view *v=rec->blk[NGU_BLK_VIEW];
 return v&&v->scissor[0]>=s->rect[0]&&v->scissor[1]>=s->rect[1]&&
  v->scissor[2]>=v->scissor[0]&&v->scissor[3]>=v->scissor[1]&&
  v->scissor[2]<=s->rect[2]&&v->scissor[3]<=s->rect[3];
}
static inline int sho_ngu_fog_opaque_alpha(const ngu_record *rec,
 const void *vertices,size_t bytes,unsigned stride,int colour_offset,unsigned nv){
 if(!rec||rec->kind!=NGU_REC_DRAW||rec->prim<3||rec->prim>5||
    (rec->vtype&0x800000u)||((rec->vtype>>18)&7u))return 0;
 const ngu_raster *r=rec->blk[NGU_BLK_RASTER];
 const ngu_light_block *l=rec->blk[NGU_BLK_LIGHT];
 if(!r||!l||!sho_ngu_fog_alpha_address(r->fbp,0x00170000u)||r->fbw!=512||r->psm!=3||
    !sho_ngu_fog_alpha_address(r->zbp,0x001c0000u)||r->pixel_mask!=0x00ffffffu||
    !(r->enable&(1u<<NGU_ALPHA_TEST))||(r->enable&(1u<<NGU_TEXTURE_2D))||
    !(r->enable&(1u<<NGU_DEPTH_TEST))||!r->depth_write||
    /* Only the observed GREATER 0 case is needed. Interpolation of
       constant one cannot approach the zero rejection threshold. */
    r->alpha_func!=6||r->alpha_ref!=0||r->alpha_mask!=255)return 0;
 /* With RGB fully masked, source alpha 1 makes the game's alpha blend
    A = As*As + Ad*(1-As) exactly 1. It can use an opaque GXM pass. */
 if((r->enable&(1u<<NGU_BLEND))&&
    (r->blend_op!=0||r->blend_src!=2||r->blend_dst!=3))return 0;
 if(!vertices||!stride||!nv||nv>bytes/stride)return 0;
 const unsigned kind=rec->vtype>>2&7u;
 /* The vertex shader uses material ambient alpha when no vertex colour
    exists, or lighting is enabled without ambient colour material. */
 if(!kind||((r->enable&(1u<<NGU_LIGHTING))&&!(l->update&1u)))
  return (l->ambient>>24)==255u;
 if(kind<4||kind>7)return 0;
 if(kind==4)return 1; /* RGB565 has no alpha; the shader supplies one. */
 const unsigned width=kind==7?4u:2u;
 if(colour_offset<0||(unsigned)colour_offset>stride||width>stride-(unsigned)colour_offset)return 0;
 const uint8_t *v=vertices;
 for(unsigned i=0;i<nv;i++,v+=stride){
  const uint8_t *c=v+(unsigned)colour_offset;
  if(kind==7){if(c[3]!=255u)return 0;}
  else{uint16_t packed;memcpy(&packed,c,2);
   if(kind==5?!(packed&0x8000u):(packed&0xf000u)!=0xf000u)return 0;
  }
 }
 return 1;
}
#endif
