/* Reorder only a contiguous opaque GEQUAL batch. Equality ties retain draw
 * order: the original GEQUAL path and the color EQUAL pass both let last win. */
#ifndef SHO_PREPASS23_H
#define SHO_PREPASS23_H
#include "shader_select.h"
static int sho23_prepass_eligible(const sg_draw *d,unsigned flags,const float *vertices){
 if(!d||!d->light||d->target==SG_SHADOW||d->blend||d->stencil||!d->z_test||
    d->z_func!=7||!d->z_write||!d->write_colour||d->pixel_mask||
    (flags&(SHO_ALPHA|SHO_CLIP))||!vertices||!d->n)return 0;
 for(unsigned i=0;i<d->n;i++)if(!isfinite(vertices[i*13+2])||vertices[i*13+2]<0||vertices[i*13+2]>1)return 0;
 return 1;
}
#endif
