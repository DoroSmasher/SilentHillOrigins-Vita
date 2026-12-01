/* Eliminate an alpha test only when the bound pixels and final vertex stream
 * prove that it cannot reject a fragment. No scene/address recognition. */
#ifndef SHO_NGX_PARTICLE_ALPHA_H
#define SHO_NGX_PARTICLE_ALPHA_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ngu.h"

enum {NGX_ALPHA_GREATER_NO_FLOOR=1u<<8};
static inline unsigned ngx_alpha_comparison_variant(unsigned key,const ngu_raster *r){
    /* floor(x)>integer_ref iff x>=integer_ref+1. Keep exactly x=As*255+.5;
       do not move the half-step or clamp As as part of this transformation. */
    /* Scope: alpha/depth-only occluders and additive, non-Z-writing layers.
       Ordinary main-world material programs keep their existing selection. */
    const int fog_raster=r&&(r->pixel_mask==0x00ffffffu||
        ((r->enable&(1u<<NGU_BLEND))&&!r->depth_write&&r->blend_op==0&&
         r->blend_src==10&&r->blend_dst==10&&
         r->blend_fix_src==0x00ffffffu&&r->blend_fix_dst==0x00ffffffu));
    if(fog_raster&&(key&8u)&&!(key&16u)&&r->alpha_func==6&&r->alpha_mask==255&&
       r->alpha_ref>=0&&r->alpha_ref<=255)return key|NGX_ALPHA_GREATER_NO_FLOOR;
    return key;
}

static inline int ngx_rgba_alpha_is_one(const void *pixels,size_t bytes,
                                      unsigned width,unsigned height){
    if(!pixels||!width||!height||(uint64_t)width*height>bytes/4u)return 0;
    const uint8_t *p=pixels;
    for(size_t i=0,n=(size_t)width*height;i<n;i++)if(p[4u*i+3u]!=255u)return 0;
    return 1;
}

/* The existing through vertex program produces normalized RGBA8 colour,
 * uvf.z=uvf.w=1, without lighting. MODULATE/RGBA gives As=Av*At. A linear or
 * point sample of an image whose every alpha is one is also one. With every
 * fetched vertex alpha one, round(As*255)>0 is unconditionally true.
 *
 * Keep the existing colour program, blend, depth test and particle order.
 * Removing V_ALPHA selects its already existing non-discard shader; unlike
 * the old solid-geometry experiment, this does not change the colour mask,
 * blend operation, depth writes, or any RGB expression. */
static inline int ngx_particle_alpha_state(const ngu_record *record){
    const unsigned through_rgba_float=(1u<<23)|3u|(7u<<2)|(3u<<7);
    if(!record||record->kind!=NGU_REC_DRAW||
       (record->vtype&~(3u<<11))!=through_rgba_float||
       record->prim<3u||record->prim>6u)return 0;
    const ngu_raster *r=record->blk[NGU_BLK_RASTER];
    const ngu_texture *t=record->blk[NGU_BLK_TEX];
    const uint32_t required=(1u<<NGU_ALPHA_TEST)|(1u<<NGU_TEXTURE_2D)|(1u<<NGU_BLEND);
    if(!r||!t||(r->enable&required)!=required||
       (r->enable&((1u<<NGU_STENCIL_TEST)|(1u<<NGU_COLOR_TEST)|(1u<<NGU_COLOR_LOGIC_OP)))||
       r->alpha_func!=6||r->alpha_ref!=0||r->alpha_mask!=255||
       r->depth_write||r->blend_op!=0||r->blend_src!=10||r->blend_dst!=10||
       r->blend_fix_src!=0x00ffffffu||r->blend_fix_dst!=0x00ffffffu||
       r->pixel_mask||t->func!=0||t->alpha!=1||t->dbl)return 0;
    return 1;
}
static inline int ngx_particle_alpha_is_redundant(const ngu_record *record,
        const void *vertices,size_t bytes,unsigned stride,int colour_offset,
        unsigned vertex_count,int texture_alpha_is_one){
    if(!texture_alpha_is_one||!ngx_particle_alpha_state(record))return 0;
    if(!vertices||stride!=24u||colour_offset!=8||!vertex_count||
       vertex_count>bytes/stride)return 0;
    const uint8_t *p=vertices;
    for(unsigned i=0;i<vertex_count;i++,p+=stride){
        if(p[(unsigned)colour_offset+3u]!=255u)return 0;
        /* Undefined texture coordinates/coverage provide no constant-alpha
           proof. Validate the actual F32 UV/position values, not guest RAM. */
        for(unsigned component=0;component<6u;component++)if(component!=2u){
            uint32_t bits;memcpy(&bits,p+4u*component,4);
            if((bits&0x7f800000u)==0x7f800000u)return 0;
        }
    }
    return 1;
}
#endif
