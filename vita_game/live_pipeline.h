/* Shared decisions for live packets. Reuse the hardware-tested 00.24 shaders;
 * classify current immutable vertices/textures, never a location name. */
#ifndef SHO_LIVE_PIPELINE_H
#define SHO_LIVE_PIPELINE_H
#include "material_specialize.h"
#include "shader_select.h"
#include "light_variant.h"
#include "light_regions.h"
#include "light_tiles.h"
#include "compositor.h"
#include "prepass23.h"
#include "experiment17.h"
typedef struct {
 sho_material_state material;
 unsigned flags,clip[4];
 int tile,prepass;
 float denominator;
} sho_live_selection;
static sho_live_selection sho_live_select(const sg_draw *d,const float *v,
                                          float alpha_lo,float alpha_hi,int shadows){
 sho_live_selection s={0};
 s.flags=sho_shader_variant(d,v,alpha_lo,alpha_hi);
 if(d->atest<0)s.flags&=~SHO_ALPHA; /* No guest alpha test. */
 unsigned original_flags=s.flags;
 /* Captures store unscaled dimensions. Live records store physical size;
    adapt only the clipping proof, retaining guest-space shader coordinates. */
 sg_draw guest=*d;guest.w=d->guest_w;guest.h=d->guest_h;
 int scale_x=d->w/d->guest_w,scale_y=d->h/d->guest_h;
 if(scale_x>0&&scale_x==scale_y&&d->w==d->guest_w*scale_x&&d->h==d->guest_h*scale_y)
  s.tile=sho_tile_clip(&guest,scale_x,s.clip);
 if(s.tile)s.flags&=~SHO_CLIP;
 unsigned normal=sho_fast_alpha_supported(d,s.flags)?8+(d->tex_enable?d->tex_func:5)*8+s.flags:original_flags;
 s.flags=normal<8?normal:(normal-8)%8;
 normal=sho_light_variant(d,normal);
 s.material=sho_material_select(d,v,normal,shadows);
 s.material.state|=SHO_S_EARLY_ALPHA|SHO_S_NO_FLIP;
 if(sho_affine_denominator(d,v,&s.denominator))s.material.state|=SHO_S_AFFINE;
 if(sho_fixed_alpha_supported(d))s.material.state|=SHO_S_FIXED_ALPHA;
 if(sho_short_additive_supported(d,v,alpha_lo))s.material.state|=SHO_S_SHORT_ADDITIVE;
 if(d->target==SG_SHADOW||d->light)s.material.state|=SHO_S_R16_SHADOW;
 s.prepass=sho23_prepass_eligible(d,s.flags,v);
 return s;
}
static sho_material_state sho_live_zero_material(sho_material_state s){
 s.state|=SHO_S_ZERO_BEAM;
 s.state&=~(SHO_S_SHADOWS|SHO_S_LIGHT_TABLE);
 return s;
}
/* Unlike a frozen replay, subsequent lists/frames may consume stored DS.
    Omit an attachment only when this live pass cannot read OR write it. */
static int sho_live_needs_ds(const sg_draw *d){
 return d->stencil||(d->z_test&&((d->z_func&7)!=1||d->z_write));
}
#endif
