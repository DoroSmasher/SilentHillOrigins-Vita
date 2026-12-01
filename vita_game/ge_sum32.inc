/* ARM fast path for the same 16-bit GE significands. A product magnitude is
 * below 2^17; at most four products sum below 2^19. No 64-bit shifts or
 * int64 -> double conversion are needed for a normal result. Exceptional
 * inputs keep the original implementation, including NaN/Inf/subnormals. */
static inline double ge_sum(const ge_term *t,int n){
 if(n<1||n>4)return sho_ge_sum_reference(t,n);
 int e=INT_MIN;
 for(int i=0;i<n;i++){
  if(t[i].bad||t[i].q < -131072||t[i].q > 131072)
   return sho_ge_sum_reference(t,n);
  if(t[i].q&&t[i].e>e)e=t[i].e;
 }
 if(e==INT_MIN)return 0.0;
 int32_t sum=0;
 for(int i=0;i<n;i++){
  if(!t[i].q)continue;
  int32_t q=(int32_t)t[i].q;uint32_t m=q<0?(uint32_t)-q:(uint32_t)q;
  int d=e-t[i].e;uint32_t aligned=d<32?m>>d:0;
  sum+=q<0?-(int32_t)aligned:(int32_t)aligned;
 }
 if(!sum)return 0.0;
 uint32_t m=sum<0?(uint32_t)-sum:(uint32_t)sum;
 int length=32-__builtin_clz(m),shift=length>16?length-16:0;
 m>>=shift;int kept=length-shift;
 int exponent=e-15+shift+kept-1;
 if(exponent < -1022||exponent > 1023)return sho_ge_sum_reference(t,n);
 uint32_t fraction=(m-(1u<<(kept-1)))<<(21-kept);
 uint32_t words[2]={0,(sum<0?0x80000000u:0)|((uint32_t)(exponent+1023)<<20)|fraction};
 double result;memcpy(&result,words,sizeof result);return result;
}
