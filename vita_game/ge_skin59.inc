/* 00.59: float skinning for the model path, with weights read from the
 * vertex span. Included in the generated GE source just before skin_mvert.
 *
 * The GE skins on a 16-bit-mantissa accumulator (see skin_mvert); the model
 * path draws in float on the GPU anyway. Float skinning differs from the GE
 * result by about 2^-16 of the value (~0.01 pixel). One call in
 * SHO_SKIN59_CHECK_EVERY also runs the exact skin_mvert on a copy and
 * records the largest difference, so the claim is measured on device. */
#define SHO_SKIN59_CHECK_EVERY 64u
/* 00.67: a sampled difference beyond 1e-3*(1+|exact|), or any non-finite
   disagreement, returns the exact result and disables float skinning for the
   session. A non-finite float result on any vertex (sampled or not) takes the
   exact result for that vertex. */
static int sho_skin_float59,sho_skin_disabled59;
static struct {uint64_t fast,checked,exact,mismatches,nonfinite;double max_abs,max_rel,max_nrm;} sho_skin59;
void sho_ge_skin59_report(unsigned long long out[6],double diff[3]){
 out[0]=sho_skin59.fast;out[1]=sho_skin59.checked;out[2]=sho_skin59.exact;
 out[3]=sho_skin59.mismatches;out[4]=sho_skin59.nonfinite;out[5]=!sho_skin_disabled59;
 diff[0]=sho_skin59.max_abs;diff[1]=sho_skin59.max_rel;diff[2]=sho_skin59.max_nrm;
 memset(&sho_skin59,0,sizeof sho_skin59);
}
/* read_weights over the record's host span: the same bytes and conversions. */
static void sho_read_weights59(const uint8_t *vp,uint32_t a,float *w){
 if(!vp){read_weights(a,w);return;}
 for(int i=0;i<g_vl.w_n;i++){
  switch(g_vl.w_fmt){
  case 1: w[i]=(float)vp[i]/128.0f;break;
  case 2: {uint16_t h;memcpy(&h,vp+2*i,2);w[i]=(float)h/32768.0f;break;}
  default: memcpy(&w[i],vp+4*i,4);break;
  }
 }
}
static void skin_mvert(ge_mvert *o,const float *w,int want_normal);
static void sho_skin_fast59(ge_mvert *o,const float *w,int want_normal){
 const float x=o->pos[0],y=o->pos[1],z=o->pos[2];
 const float nx=o->nrm[0],ny=o->nrm[1],nz=o->nrm[2];
 float p[3]={0,0,0},n[3]={0,0,0};
 for(int i=0;i<g_vl.w_n;i++){
  const float wi=w[i];if(wi==0.0f)continue;
  const float *b=&g_tl.bone[12*i];
  for(int c=0;c<3;c++){
   p[c]+=wi*(b[9+c]+b[c]*x+b[3+c]*y+b[6+c]*z);
   n[c]+=wi*(b[c]*nx+b[3+c]*ny+b[6+c]*nz);
  }
 }
 sho_skin59.fast++;
 int finite=1;
 for(int c=0;c<3;c++)if(!isfinite(p[c])||(want_normal&&!isfinite(n[c])))finite=0;
 const int sampled=sho_skin59.fast%SHO_SKIN59_CHECK_EVERY==0;
 if(!finite||sampled){
  ge_mvert e=*o;skin_mvert(&e,w,want_normal);
  if(!finite){
   int both=1;for(int c=0;c<3;c++)if(isfinite(e.pos[c])||(want_normal&&isfinite(e.nrm[c])))both=0;
   sho_skin59.nonfinite++;if(!both){sho_skin59.mismatches++;sho_skin_disabled59=1;}
   *o=e;return;
  }
  sho_skin59.checked++;int bad=0;
  for(int c=0;c<3;c++){
   if(!isfinite(e.pos[c])||(want_normal&&!isfinite(e.nrm[c]))){bad=1;continue;}
   const double d=fabs((double)p[c]-(double)e.pos[c]),m=fabs((double)e.pos[c]);
   if(d>sho_skin59.max_abs)sho_skin59.max_abs=d;
   if(m>1e-3&&d/m>sho_skin59.max_rel)sho_skin59.max_rel=d/m;
   if(d>1e-3*(1+m))bad=1;
   if(want_normal){const double dn=fabs((double)n[c]-(double)e.nrm[c]);
    if(dn>sho_skin59.max_nrm)sho_skin59.max_nrm=dn;if(dn>1e-3*(1+fabs((double)e.nrm[c])))bad=1;}
  }
  if(bad){sho_skin59.mismatches++;sho_skin_disabled59=1;*o=e;return;}
 }
 memcpy(o->pos,p,sizeof p);
 if(want_normal)memcpy(o->nrm,n,sizeof n);
}
