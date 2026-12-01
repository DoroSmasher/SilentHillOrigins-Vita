#ifndef SHO_INDEXED99_H
#define SHO_INDEXED99_H
#include "homogeneous96.h"
/* Copy decoded/skin results once. Indices preserve each PRIM's original
 * triangle order, including odd-strip winding; never connect separate PRIMs. */
static unsigned sho_indexed99_pack(const psp_model_vertex *v,unsigned n,float *out,unsigned capacity){
 if(!v||!out||n<3||n>256||n>capacity)return 0;
 for(unsigned i=0;i<n;i++){
  float *p=out+i*13;memcpy(p,v[i].pos,12);
  for(unsigned c=0;c<4;c++)p[3+c]=((v[i].rgba>>(8*c))&255)/255.f;
  p[7]=v[i].u;p[8]=v[i].v;memcpy(p+9,v[i].nrm,12);p[12]=1;
 }
 return n;
}
#endif
