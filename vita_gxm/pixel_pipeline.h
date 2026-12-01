/* Lower per-fragment work only when the draw's interpolation contract permits it. */
#ifndef SHO_GXM_PIXEL_PIPELINE_H
#define SHO_GXM_PIXEL_PIPELINE_H
#include <math.h>
#include <float.h>
#include "capture.h"
enum { SHO_S_AFFINE=1u<<14,SHO_S_EARLY_ALPHA=1u<<15,
       SHO_S_HALF_RGB=1u<<16,SHO_S_LIGHT_TABLE=1u<<17,SHO_S_NO_FLIP=1u<<18 };
enum { SHO_LIGHT_TABLE_SIZE=512 };
/* Clip W is one in this replay. Only a finite, exactly constant original
 * q*inv_w denominator can be divided before interpolation. Wrapping remains
 * in the fragment: frac must not be interpolated across a texture seam. */
static int sho_affine_denominator(const sg_draw *d,const float *v,float *denominator){
 if(!d->tex_enable||d->target==SG_SHADOW||!v||!d->n)return 0;
 float q=v[10]*v[11];
 if(!isfinite(q)||fabsf(q)<0.000001f)return 0;
 for(unsigned i=0;i<d->n;i++){
  const float *p=v+i*13;
  if(!isfinite(p[7])||!isfinite(p[8])||!isfinite(p[10])||!isfinite(p[11])||p[10]*p[11]!=q)return 0;
  for(unsigned k=0;k<2;k++)if(!isfinite((p[7+k]*p[10]/fabsf(q))*d->texscale[k]))return 0;
 }
 if(!isfinite(d->texscale[0])||!isfinite(d->texscale[1]))return 0;
 *denominator=fabsf(q);return 1;
}
static int sho_half_rgb_supported(const sg_draw *d,const float *v){
 if(!isfinite(d->strength)||fabsf(d->strength)>16)return 0;
 for(unsigned k=0;k<3;k++)if(!isfinite(d->env[k])||fabsf(d->env[k])>16||!isfinite(d->fogcolour[k])||fabsf(d->fogcolour[k])>16)return 0;
 for(unsigned i=0;i<d->n;i++)for(unsigned k=3;k<6;k++)
  if(!isfinite(v[i*13+k])||fabsf(v[i*13+k])>16)return 0;
 return 1;
}
static double sho_light_coefficient(double radius_squared,double w){
 double t=(sqrt(fmax(0,radius_squared))-.40)/.60;
 t=fmin(1,fmax(0,t));
 return (1-t*t*(3-2*t))/(1+.025*w*w);
}
/* Linear interpolation of two UNORM8 channels preserves a 16-bit scalar:
 * decoding is linear, including at low-byte carry boundaries. */
static uint32_t sho_light_texel(unsigned x,unsigned y,double maximum_w){
 double r=(double)x/(SHO_LIGHT_TABLE_SIZE-1);
 double w=(double)y*maximum_w/(SHO_LIGHT_TABLE_SIZE-1);
 unsigned q=(unsigned)floor(sho_light_coefficient(r,w)*65535+.5);
 return (q>>8)|((q&255)<<8)|0xFF000000u;
}
static float sho_light_max_w(const sg_draw *d,const float *v){
 double hi=0;
 for(unsigned i=0;i<d->n;i++){
  const float *p=v+i*13;
  double w=(double)d->light_matrix[3]*p[0]+(double)d->light_matrix[7]*p[1]+(double)d->light_matrix[11]*p[2]+d->light_matrix[15];
  if(!isfinite(w))return INFINITY;
  hi=fmax(hi,w);
 }
 /* Float transform and interpolation uncertainty. No clipping to a smaller
 * table range is allowed: out-of-domain draws must use the analytic shader. */
 return (float)(hi*1.001+.001);
}
#endif
