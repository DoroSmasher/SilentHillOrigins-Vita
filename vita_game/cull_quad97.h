#ifndef SHO_CULL_QUAD97_H
#define SHO_CULL_QUAD97_H
#include <stdint.h>
#include <string.h>
/* Explicit positive screen-area calibration geometry. Never inherit a prior
 * test's near/eye-plane crossing or its last vertex buffer contents. */
static void sho_cull_quad97(unsigned char *packed,float *decoded,unsigned reverse){
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){
  unsigned k=order[reverse&&j%3?j%3==1?j+1:j-1:j];
  float p[3]={(k==1||k==2)?.7f:-.7f,k>=2?-.65f:.65f,-1.f};
  float uv[2]={(k==1||k==2)?15.f:0,k>=2?15.f:0},n[3]={0,0,1};uint32_t rgba=0xFFFFFFFFu;
  unsigned char *v=packed+j*36;
  memcpy(v,uv,8);memcpy(v+8,&rgba,4);memcpy(v+12,n,12);memcpy(v+24,p,12);
  float *o=decoded+j*13;memset(o,0,52);memcpy(o,p,12);
  o[3]=o[4]=o[5]=o[6]=1;o[7]=uv[0];o[8]=uv[1];o[11]=o[12]=1;
 }
}
#endif
