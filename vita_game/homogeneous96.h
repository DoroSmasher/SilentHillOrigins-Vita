#ifndef SHO_HOMOGENEOUS96_H
#define SHO_HOMOGENEOUS96_H
#include "model_math.h"
#include <string.h>
/* Decoded model records own their CPU skin/morph results. No guest pointers
 * survive packing. Hardware clips homogeneous coordinates, including eye W. */
static int sho_homogeneous96_valid(unsigned prim,const psp_model_vertex *v,unsigned n,const psp_xform_state *s){
 if(!v||!s||n<3||n>256||
    (prim!=PSP_PRIM_TRIANGLES&&prim!=PSP_PRIM_TRIANGLE_STRIP&&prim!=PSP_PRIM_TRIANGLE_FAN)||
    (prim==PSP_PRIM_TRIANGLES&&n%3))return 0;
 for(unsigned k=0;k<12;k++)if(!isfinite(s->world[k])||!isfinite(s->view[k]))return 0;
 for(unsigned k=0;k<16;k++)if(!isfinite(s->proj[k]))return 0;
 if(!isfinite(s->vp_xs)||!isfinite(s->vp_ys)||!isfinite(s->vp_zs)||
    !isfinite(s->vp_xc)||!isfinite(s->vp_yc)||!isfinite(s->vp_zc)||!isfinite(s->off_x)||!isfinite(s->off_y))return 0;
 for(unsigned k=0;k<n;k++){
  for(unsigned j=0;j<3;j++)if(!isfinite(v[k].pos[j])||!isfinite(v[k].nrm[j]))return 0;
  if(!isfinite(v[k].u)||!isfinite(v[k].v))return 0;
 }
 return 1;
}
static unsigned sho_homogeneous96_pack(unsigned prim,const psp_model_vertex *v,unsigned n,float *out,unsigned capacity){
 if(!v||!out||n<3||n>256||(prim==PSP_PRIM_TRIANGLES&&n%3)||
    (prim!=PSP_PRIM_TRIANGLES&&prim!=PSP_PRIM_TRIANGLE_STRIP&&prim!=PSP_PRIM_TRIANGLE_FAN))return 0;
 unsigned count=sho_model_triangle_count(prim,n)*3;
 if(!count||count>capacity)return 0;
 unsigned at=0;
 for(unsigned tri=0;tri<count/3;tri++){
  unsigned ix[3];sho_model_indices(prim,tri,ix);
  for(unsigned k=0;k<3;k++){
   const psp_model_vertex *a=v+ix[k];float *p=out+at++*13;
   memcpy(p,a->pos,12);for(unsigned c=0;c<4;c++)p[3+c]=((a->rgba>>(8*c))&255)/255.f;
   p[7]=a->u;p[8]=a->v;memcpy(p+9,a->nrm,12);p[12]=1;
  }
 }
 return at;
}
#endif
