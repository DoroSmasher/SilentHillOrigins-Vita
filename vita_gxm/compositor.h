/* Preserve unweighted source RGB when the destination factor reads it.
 * With framebuffer alpha masked off, a scalar FIXA can travel in fragment
 * alpha after the original alpha test. Hardware SRC_ALPHA then scales only
 * the source term; SRC_COLOR / ONE_MINUS_SRC_COLOR still see original RGB. */
#ifndef SHO_GXM_COMPOSITOR_H
#define SHO_GXM_COMPOSITOR_H
#include "capture.h"
#include <math.h>
enum { SHO_S_FIXED_ALPHA=1u<<20 };
static int sho_fixed_alpha_supported(const sg_draw *d){
 unsigned f=d->fixa&0xFFFFFF;
 return d->target!=SG_SHADOW&&!d->light&&d->blend&&d->src==10&&
        (d->dst==0||d->dst==1)&&d->eq>=0&&d->eq<=2&&!d->write_alpha&&
        (f&255)==((f>>8)&255)&&(f&255)==((f>>16)&255)&&f&&f!=0xFFFFFF;
}
/* Claude 130: PSP FIXB destination factor (a scalar other than 0 and 1)
 * with a FIXA source, in the fast fragment variants (base >= 8), whose shader
 * already multiplies source RGB by FIXA (blend source factor ONE). With alpha
 * writes masked, the fragment's alpha is free: it carries FIXB (uniform
 * u[16].zw) and the destination factor is SRC_ALPHA, so the hardware computes
 * src*FIXA (op) dst*FIXB exactly as the PSP blend does. Origins' burning-house
 * bloom (REVERSE_SUBTRACT, FIXA 0x10, FIXB 0x20) used FIXB = ONE before. */
static __attribute__((unused)) int sho_fixed_dst130(const sg_draw *d,unsigned base){
 const unsigned f=d->fixb&0xFFFFFF;
 return base>=8&&d->blend&&d->src==10&&d->dst==10&&!d->write_alpha&&d->target!=SG_SHADOW&&!d->light&&
        d->eq>=0&&d->eq<=2&&(f&255)==((f>>8)&255)&&(f&255)==((f>>16)&255)&&f&&f!=0xFFFFFF;
}
/* Trivial reject only. No clipping, interpolation changes, sorting or
 * approximate intensity threshold. One-pixel + relative margin protects
 * rasterization edges and float viewport conversion. All ambiguous geometry
 * follows the existing GPU path, including non-finite coordinates. */
static int sho_triangle_outside(const sg_draw *d,const float *v){
 double lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY},mag=1;
 for(unsigned i=0;i<3;i++)for(unsigned k=0;k<2;k++){
  double a=v[i*13+k];if(!isfinite(a))return 0;
  lo[k]=fmin(lo[k],a);hi[k]=fmax(hi[k],a);mag=fmax(mag,fabs(a));
 }
 double margin=1+mag*.0002;
 double left=fmax(0,d->scissor[0]),top=fmax(0,d->scissor[1]);
 double right=fmin(d->guest_w,(double)d->scissor[2]+1);
 double bottom=fmin(d->guest_h,(double)d->scissor[3]+1);
 return hi[0]<left-margin||lo[0]>right+margin||hi[1]<top-margin||lo[1]>bottom+margin;
}
#endif
