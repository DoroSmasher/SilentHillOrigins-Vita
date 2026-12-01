/* Exact finite GE dot4 without ge_term arrays or unused double products.
 * ge_sp_of produces signed 16-bit significands; their unsigned product fits
 * 32 bits. Four truncated products sum to less than 2^19. Exceptional
 * inputs/results use the original function. No float reassociation. */
static int sho_clip66_enabled=1;
static uint64_t sho_clip66_fast,sho_clip66_fallback,sho_clip66_checks,sho_clip66_errors;
static int sho_clip_row66(const ge_sp a[4],const ge_sp b[4],float *out){
 int32_t q[4];int exponent[4],top=INT_MIN;
 for(int i=0;i<4;i++){
  if(a[i].bad||b[i].bad)return 0;
  const int32_t x=(int32_t)a[i].s,y=(int32_t)b[i].s;
  const uint32_t ax=x<0?(uint32_t)-x:(uint32_t)x;
  const uint32_t ay=y<0?(uint32_t)-y:(uint32_t)y;
  const uint32_t magnitude=(ax*ay)>>15;
  q[i]=(x<0)!=(y<0)?-(int32_t)magnitude:(int32_t)magnitude;
  exponent[i]=a[i].e+b[i].e;
  if(q[i]&&exponent[i]>top)top=exponent[i];
 }
 if(top==INT_MIN){*out=0.0f;return 1;}
 int32_t sum=0;
 for(int i=0;i<4;i++)if(q[i]){
  const uint32_t magnitude=q[i]<0?(uint32_t)-q[i]:(uint32_t)q[i];
  const int d=top-exponent[i];const uint32_t aligned=d<32?magnitude>>d:0;
  sum+=q[i]<0?-(int32_t)aligned:(int32_t)aligned;
 }
 if(!sum){*out=0.0f;return 1;}
 uint32_t magnitude=sum<0?(uint32_t)-sum:(uint32_t)sum;
 const int length=32-__builtin_clz(magnitude),shift=length>16?length-16:0;
 magnitude>>=shift;const int kept=length-shift;
 const int e=top-15+shift+kept-1;
 if(e < -1022||e > 1023)return 0;
 const uint32_t fraction=(magnitude-(1u<<(kept-1)))<<(21-kept);
 const uint32_t words[2]={0,(sum<0?0x80000000u:0)|((uint32_t)(e+1023)<<20)|fraction};
 double value;memcpy(&value,words,sizeof value);*out=(float)value;return 1;
}
static int sho_clip_fast66(const ge_sp m[4][4],const float model[3],float clip[4]){
 const ge_sp in[4]={ge_sp_of(model[0]),ge_sp_of(model[1]),ge_sp_of(model[2]),GE_SP_ONE};
 for(int i=0;i<4;i++)if(!sho_clip_row66(m[i],in,clip+i))return 0;
 return 1;
}
static void ge_clip_sp(const ge_sp m[4][4],const float model[3],float clip[4]){
 if(sho_clip66_enabled&&sho_clip_fast66(m,model,clip)){
  sho_clip66_fast++;
  if((sho_clip66_fast&1023u)==0){
   float reference[4];sho_ge_clip_reference66(m,model,reference);sho_clip66_checks++;
   if(memcmp(reference,clip,sizeof reference)){
    sho_clip66_errors++;sho_clip66_enabled=0;memcpy(clip,reference,sizeof reference);
   }
  }
 }else{sho_clip66_fallback++;sho_ge_clip_reference66(m,model,clip);}
}
void sho_ge_clip66_report(unsigned long long out[5]){
 out[0]=sho_clip66_fast;out[1]=sho_clip66_fallback;out[2]=sho_clip66_checks;
 out[3]=sho_clip66_errors;out[4]=(unsigned)sho_clip66_enabled;
 sho_clip66_fast=sho_clip66_fallback=sho_clip66_checks=sho_clip66_errors=0;
}
