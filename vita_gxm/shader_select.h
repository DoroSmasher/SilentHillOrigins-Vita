/* Conservative removal of tests that cannot reject any captured fragment. */
#ifndef SHO_SHADER_SELECT_H
#define SHO_SHADER_SELECT_H
#include <math.h>
#include "capture.h"
enum { SHO_CLIP=1, SHO_ALPHA=2, SHO_LIGHT=4 };
/* GXM clips whole 32x32 tiles. Only replace exact discard when boundaries
 * align with tiles or the existing viewport edge. Bounds are inclusive pixels. */
static int sho_tile_clip(const sg_draw *d,int scale,unsigned bounds[4]){
 if(d->w!=d->guest_w||d->h!=d->guest_h)return 0;
 int v[4]={d->scissor[0],d->scissor[1],d->scissor[2]+1,d->scissor[3]+1};
 int limit[4]={(int)d->w,(int)d->h,(int)d->w,(int)d->h};
 for(int k=0;k<4;k++){if(v[k]<0)v[k]=0;if(v[k]>limit[k])v[k]=limit[k];v[k]*=scale;
  if(v[k]%32&&v[k]!=limit[k]*scale)return 0;}
 if(v[0]>=v[2]||v[1]>=v[3])return 0; /* Retain fragment discard for empty regions. */
 bounds[0]=v[0];bounds[1]=v[1];bounds[2]=v[2]-1;bounds[3]=v[3]-1;return 1;
}
static int sho_fixed_source(const sg_draw *d){
 /* Scaling shader RGB would change a destination factor based on SRC_COLOR. */
 return d->blend&&d->src==10&&d->dst!=0&&d->dst!=1;
}
static int sho_fast_alpha_supported(const sg_draw *d,unsigned flags){
 return !(flags&SHO_ALPHA)||(d->atest==6&&d->aref==0&&d->amask==255);
}
static int sho_alpha_pass(int f,int a,int ref,int mask){
 a&=mask;ref&=mask;
 switch(f){case 1:return 1;case 2:return a==ref;case 3:return a!=ref;
 case 4:return a<ref;case 5:return a<=ref;case 6:return a>ref;case 7:return a>=ref;default:return 0;}
}
static unsigned sho_shader_variant(const sg_draw *d,const float *v,float ta_min,float ta_max){
 unsigned flags=d->light?SHO_LIGHT:0;
 float amin=1,amax=0;
 for(unsigned k=0;k<d->n;k++,v+=13){
  if(!isfinite(v[0])||!isfinite(v[1])||v[0]<d->scissor[0]||v[1]<d->scissor[1]||v[0]>=d->scissor[2]+1.f||v[1]>=d->scissor[3]+1.f)flags|=SHO_CLIP;
  if(!isfinite(v[6])||v[6]<0||v[6]>1){amin=0;amax=1;}else{if(v[6]<amin)amin=v[6];if(v[6]>amax)amax=v[6];}
 }
 if(d->target==SG_SHADOW)return flags; /* Shadow shader returns before alpha test. */
 if(d->tex_enable){
  if(d->tex_func==3&&d->tcc){amin=ta_min;amax=ta_max;}
  else if(d->tex_func!=1&&d->tex_func!=3&&d->tcc){amin*=ta_min;amax*=ta_max;}
 }
 /* Include one code value of rounding uncertainty, not only vertex endpoints. */
 int lo=(int)floorf(amin*255)-1,hi=(int)ceilf(amax*255)+1;
 if(lo<0)lo=0;
 if(hi>255)hi=255;
 for(int a=lo;a<=hi;a++)if(!sho_alpha_pass(d->atest,a,d->aref,d->amask)){flags|=SHO_ALPHA;break;}
 return flags;
}
#endif
