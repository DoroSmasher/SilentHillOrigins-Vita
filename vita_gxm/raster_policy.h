/* Capture-only raster policy. No quality switches or scene-name heuristics. */
#ifndef SHO_RASTER_POLICY_H
#define SHO_RASTER_POLICY_H
#include "shader_select.h"
enum {SHO_RASTER_OPAQUE=1,SHO_RASTER_COVERAGE=2,
      SHO_COVERAGE_NONE=0,SHO_COVERAGE_DISABLED=1,SHO_COVERAGE_SHADER=2,
      SHO_S_COVERAGE=1u<<23};
static unsigned sho_colour_mask(const sg_draw *d){
 unsigned m=(d->write_colour?7u:0u)|(d->write_alpha?8u:0u);
 for(unsigned k=0;k<4;k++)if(((d->pixel_mask>>(k*8))&255)==255)m&=~(1u<<k);
 return m;
}
static unsigned sho_coverage_kind(const sg_draw *d,unsigned flags){
 /* Shadow color stores encoded depth, and partial channel masks are not
  * represented exactly by this replay. Never infer coverage from an alias. */
 if(d->target==SG_SHADOW||sho_colour_mask(d))return SHO_COVERAGE_NONE;
 for(unsigned k=0;k<4;k++){
  unsigned b=(d->pixel_mask>>(k*8))&255;
  if(b&&b!=255)return SHO_COVERAGE_NONE;
 }
 return flags&(SHO_CLIP|SHO_ALPHA)?SHO_COVERAGE_SHADER:SHO_COVERAGE_DISABLED;
}
static int sho_native_opaque(const sg_draw *d,unsigned policy){
 return (policy&SHO_RASTER_OPAQUE)&&!d->blend;
}
static const unsigned sho_raster_rounds[8]={0,1,2,3,3,2,1,0};
#endif
