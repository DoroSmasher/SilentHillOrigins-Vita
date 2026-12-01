/* Fixed-layout C4 matrix product. Same double accumulation and memo keys as
 * sho_vmmul_c(32,4,40,4); no VFPU register decode/gather inside the product. */
#ifndef SHO_MATRIX_NATIVE_H
#define SHO_MATRIX_NATIVE_H
#include "vfpu_c.h"
#include <string.h>
static inline int matrix_product_rows(const float left[16],const float right[16],float output[16]){
 float columns[4][4],cached[4][4];
 uint32_t odd=0;
 for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++){
  columns[c][r]=right[r*4+c];
  odd|=sho_vc_odd(left[r*4+c])|sho_vc_odd(right[r*4+c]);
 }
 if(odd)return 0; /* Original path handles NaNs, denormals and infinities. */
 if(sho_matrix104_get(4,(const float (*)[4])left,columns,cached)){
  for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)output[r*4+c]=cached[c][r];
  return 1;
 }
 for(unsigned c=0;c<4;c++)for(unsigned r=0;r<4;r++){
  const float *x=left+4*r,*y=columns[c];
  /* Keep q=0..3, positive-zero initial accumulator, no contraction. */
  double sum=0.0,mag=0.0;
  for(unsigned q=0;q<4;q++){double p=(double)x[q]*(double)y[q];sum+=p;mag+=p<0?-p:p;}
  float v=(float)sum;uint32_t exponent=psp_f32_to_bits(v)&0x7f800000u;
  if(exponent==0x7f800000u||(!exponent&&mag!=0.0))return 0;
  if(!exponent)v=0.0f;
  else if(__builtin_expect(!(++sho_vfpu_c_dot_fast&255u),0))v=sho_vfpu_c_dot_check(x,y,v);
  cached[c][r]=v;
 }
 if(!sho_vfpu_c_dot_ok)return 0;
 sho_matrix104_put(4,(const float (*)[4])left,columns,cached);
 for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)output[r*4+c]=cached[c][r];
 return 1;
}
static inline void matrix_identity_column(float m[16]){m[3]=m[7]=m[11]=0.0f;m[15]=1.0f;}
static inline void matrix_store_bank(unsigned bank,const float m[16]){
 for(unsigned r=0;r<4;r++)memcpy(psp_cpu.v+bank*4+r*32,m+r*4,16);
}
#endif
