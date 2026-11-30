/* Fable sk1 (2026-11-02): the ordered frame product of
 * compose_frame_world_ordered (frame_hierarchy_native.c), with the same
 * arithmetic per element and independent elements interleaved.
 *
 * Before: for each of the 16 elements, sum = 0.0; sum += (double)l*(double)r
 * four times in q order, then (float)sum. Every element was one chain of four
 * dependent double multiply-accumulates (about 9 cycles each on the A9 VFP)
 * plus two conversions per term: 08979E28's products were 1.2 ms a frame on
 * the device (fab25t bucket 0x52).
 * Now: the operands are converted once, the three columns of a row run as
 * three independent chains (same terms, same q order, same +0.0 start, one
 * rounding to float), so the pipeline overlaps them.
 *
 * Column 3 is not computed. The caller passes left[3]=left[7]=left[11]=0,
 * right[3]=right[7]=right[11]=0, left[15]=right[15]=1 and only finite,
 * non-denormal values (its "ordinary" test). Then row r, column 3 is
 * l0*0 + l1*0 + l2*0 + l3*1 summed from +0.0 (round to nearest): +0.0 for
 * rows 0..2 (l3 = 0; +0 plus any zero is +0) and 1.0 for row 3. Element 3 is
 * replaced by the flags word by the caller anyway.
 * Identity with the old loop: tests/frame_product_ordered_test.c. */
#ifndef SHO_FRAME_PRODUCT_ORDERED_H
#define SHO_FRAME_PRODUCT_ORDERED_H
static inline void frame_product_ordered(const float left[16],const float right[16],float out[16]){
 double r[12];
 for(unsigned i=0;i<4;i++){r[i*3]=(double)right[i*4];r[i*3+1]=(double)right[i*4+1];r[i*3+2]=(double)right[i*4+2];}
 for(unsigned row=0;row<4;row++){
  const double a0=(double)left[row*4],a1=(double)left[row*4+1],a2=(double)left[row*4+2],a3=(double)left[row*4+3];
  double s0=0.0,s1=0.0,s2=0.0;
  s0+=a0*r[0];s1+=a0*r[1];s2+=a0*r[2];
  s0+=a1*r[3];s1+=a1*r[4];s2+=a1*r[5];
  s0+=a2*r[6];s1+=a2*r[7];s2+=a2*r[8];
  s0+=a3*r[9];s1+=a3*r[10];s2+=a3*r[11];
  out[row*4]=(float)s0;out[row*4+1]=(float)s1;out[row*4+2]=(float)s2;
 }
 out[3]=0.0f;out[7]=0.0f;out[11]=0.0f;out[15]=1.0f;
}
#endif
