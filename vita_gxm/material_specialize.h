/* Draw-state specialization, with no scene-name or visual-quality switches. */
#ifndef SHO_GXM_MATERIAL_SPECIALIZE_H
#define SHO_GXM_MATERIAL_SPECIALIZE_H
#include <math.h>
#include <limits.h>
#include "experiment.h"
#include "pixel_pipeline.h"
enum {
 SHO_S_PASS=1u<<0,SHO_S_TCC=1u<<1,SHO_S_DOUBLE=1u<<2,
 SHO_S_WRAP_S=1u<<3,SHO_S_WRAP_T=1u<<4,SHO_S_LIGHT=1u<<5,
 SHO_S_BASE=1u<<6,SHO_S_SHADOWS=1u<<7,
 SHO_S_FOG_LEGACY=1u<<8,SHO_S_FOG_EYE=1u<<9,
 SHO_S_TEXTURE=1u<<10,SHO_S_FUNCTION_SHIFT=11
};
#ifndef SHO_MATERIAL_CAPACITY
#define SHO_MATERIAL_CAPACITY 256
#endif
enum { SHO_MAX_MATERIAL_PROGRAMS=SHO_MATERIAL_CAPACITY,
       SHO_TOTAL_SHADER_COUNT=SHO_EXPERIMENT_SHADER_COUNT+SHO_MAX_MATERIAL_PROGRAMS };
/* Claude 250: extra holds program modes outside the 32 state bits
 * (bit 0: flashlight beam-only additive pass). Zero for every other use. */
enum { SHO_X_BEAM_ONLY=1u<<0 };
typedef struct {unsigned normal,state,extra;} sho_material_state;
static sho_material_state sho_material_select(const sg_draw *d,const float *vertices,unsigned normal,int shadows){
 unsigned s=0;
 if(d->target==SG_SHADOW)s|=SHO_S_PASS;
 if(d->tcc>0)s|=SHO_S_TCC;
 if(d->dbl>0)s|=SHO_S_DOUBLE;
 if(!d->wrap_s)s|=SHO_S_WRAP_S;
 if(!d->wrap_t)s|=SHO_S_WRAP_T;
 if(d->tex_enable>0)s|=SHO_S_TEXTURE;
 s|=((unsigned)d->tex_func&7u)<<SHO_S_FUNCTION_SHIFT;
 if(d->light>0){
  s|=SHO_S_LIGHT;
  if(d->forward>0&&d->tex_enable>0&&d->tex_func==3)s|=SHO_S_BASE;
  if(d->shadows>0&&shadows)s|=SHO_S_SHADOWS;
 }
 if(d->light>0&&d->forward>0&&d->fog_range>0)s|=SHO_S_FOG_EYE;
 else if(d->fog>0){
  /* W=1 in the replay VP: a constant attribute 1 stays 1 under interpolation.
   * Require exact, finite values; never infer neutrality from endpoints <1. */
  int neutral=vertices&&d->n;
  for(unsigned i=0;neutral&&i<d->n;i++)neutral=isfinite(vertices[i*13+9])&&vertices[i*13+9]==1.f;
  if(!neutral)s|=SHO_S_FOG_LEGACY;
 }
 return (sho_material_state){normal,s,0};
}
static unsigned sho_material_intern(sho_material_state *cache,unsigned *count,sho_material_state state){
 if(state.normal>=SHO_NORMAL_SHADER_COUNT)return UINT_MAX;
 for(unsigned i=0;i<*count;i++)if(cache[i].normal==state.normal&&cache[i].state==state.state&&cache[i].extra==state.extra)return SHO_EXPERIMENT_SHADER_COUNT+i;
 if(*count>=SHO_MAX_MATERIAL_PROGRAMS)return UINT_MAX;
 cache[*count]=state;return SHO_EXPERIMENT_SHADER_COUNT+(*count)++;
}
#endif
