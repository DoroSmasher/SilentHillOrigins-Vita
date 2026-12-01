#ifndef SHO_OVERLAP64_H
#define SHO_OVERLAP64_H
#include "resident.h"
/* Exact intersection of two positive-stride sets of byte intervals. Address
 * arithmetic stays 64-bit, as in sho_rect_hits_range; no 32-bit wrap alias. */
static inline int sho_rects_overlap64(uint32_t abase,unsigned astride,unsigned abpp,sho_rect a,
                                    uint32_t bbase,unsigned bstride,unsigned bbpp,sho_rect b){
 if(a.x0>=a.x1||a.y0>=a.y1||b.x0>=b.x1||b.y0>=b.y1)return 0;
 uint64_t ap=(uint64_t)astride*abpp,bp=(uint64_t)bstride*bbpp;
 uint64_t aw=(uint64_t)(a.x1-a.x0)*abpp,bw=(uint64_t)(b.x1-b.x0)*bbpp;
 uint64_t al=(uint64_t)abase+((uint64_t)a.y0*astride+a.x0)*abpp;
 uint64_t bl=(uint64_t)bbase+((uint64_t)b.y0*bstride+b.x0)*bbpp;
 unsigned an=(unsigned)(a.y1-a.y0),bn=(unsigned)(b.y1-b.y0);
 uint64_t ae=al+(an-1)*ap+aw,be=bl+(bn-1)*bp+bw;
 if(ae<=bl||be<=al)return 0;
 /* Overlapping/touching rows form one continuous interval. */
 if(ap<=aw){aw=ae-al;an=1;ap=0;}
 if(bp<=bw){bw=be-bl;bn=1;bp=0;}
 if(ap&&ap==bp){
  /* Equal spacing: test the row containing the later first start and the
     following row. All subsequent pairs have the same relative phase. */
  if(al>bl){uint64_t t=al;al=bl;bl=t;t=aw;aw=bw;bw=t;unsigned n=an;an=bn;bn=n;}
  uint64_t row=(bl-al)/ap;
  if(row>=an)return 0;
  uint64_t lo=al+row*ap;
  return bl<lo+aw||(row+1<an&&lo+ap<bl+bw);
 }
 /* Different strides: ordered interval merge; advance the interval ending
    first. No division in the per-row loop, and no conservative false hits. */
 for(;;){
  if(al<bl+bw&&bl<al+aw)return 1;
  if(al+aw<=bl){if(!--an)return 0;al+=ap;}
  else{if(!--bn)return 0;bl+=bp;}
 }
}
#endif
