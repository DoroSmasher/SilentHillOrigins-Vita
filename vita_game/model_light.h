#ifndef SHO_MODEL_LIGHT_H
#define SHO_MODEL_LIGHT_H
#include <math.h>
#include <stdint.h>
#include <psprecomp/render.h>
/* Native GE exports WORLD-space, already quantized light constants. The
 * public xform state exposes eye-space lights, unsuitable for this kernel.
 * Rows 0..2: W3; 3 emissive/alpha; 4 global ambient/enabled;
 * 5 ambient/vertex flag; 6 diffuse/vertex flag; 7 reserved.
 * Four rows/light: directional L or point/spot (translation-position), type;
 * ambient/enabled; diffuse, kind; attenuation, spot exponent.
 * Claude 167: 7 material specular/vertex flag; 24+2i spot direction times
 * 1/sqrt(D.D), cutoff; 25+2i light specular, D.D>0; 32 eye direction,
 * specular coefficient; 33.w separate specular. */
#define SHO_MODEL_LIGHT_ROWS 40
typedef struct { float u[SHO_MODEL_LIGHT_ROWS][4]; } sho_model_light;
static float sho_ml_mul(float a,float b){return floorf((2*a+1)*(2*b+1)/1024);}
static float sho_ml_byte(float a){return fminf(255,fmaxf(0,floorf(a*256)));}
/* Claude 167: the shaders' gePow (the GE's piecewise-linear x^k). */
static float sho_ml_pow(float x,float k){
 if(!(x>0))return 0;
 float e=floorf(log2f(x)),m=x/exp2f(e),y=k*(e+(m-1));
 if(!(y>-126))return 0;
 float n=floorf(y);return (1+(y-n))*exp2f(n);
}
static uint32_t sho_model_light_cpu(const sho_model_light *s,const psp_model_vertex *v){
 if(!s->u[4][3])return v->rgba;
 float n[3],nn=0,vc[3],ma[3],md[3],ms[3],out[3];
 for(int k=0;k<3;k++){
  n[k]=s->u[k][0]*v->nrm[0]+s->u[k][1]*v->nrm[1]+s->u[k][2]*v->nrm[2];nn+=n[k]*n[k];
  vc[k]=(float)((v->rgba>>(8*k))&255);ma[k]=s->u[5][3]?vc[k]:s->u[5][k];md[k]=s->u[6][3]?vc[k]:s->u[6][k];
  ms[k]=s->u[7][3]?vc[k]:s->u[7][k];
  out[k]=s->u[3][k]+sho_ml_mul(s->u[4][k],ma[k]);
 }
 float nr=nn>0?1/sqrtf(nn):0;for(int k=0;k<3;k++)n[k]*=nr;
 for(int i=0;i<4;i++){
  const float (*l)[4]=s->u+8+i*4;if(!l[1][3])continue;
  float L[3],ll=0,att=255,spot=255;
  for(int k=0;k<3;k++){L[k]=l[0][k];if(l[0][3])L[k]=-(s->u[k][0]*v->pos[0]+s->u[k][1]*v->pos[1]+s->u[k][2]*v->pos[2]+L[k]);ll+=L[k]*L[k];}
  if(l[0][3]){
   float distance=sqrtf(ll),a=(l[3][0]+l[3][1]*distance)+l[3][2]*ll;
   att=sho_ml_byte(a!=0?1/a:1);float r=ll>0?1/distance:0;for(int k=0;k<3;k++)L[k]*=r;
  }
  const float *sd=s->u[24+2*i],*ls=s->u[25+2*i],*eye=s->u[32];
  if(l[0][3]>1.5f){
   float sdot=ls[3]>.5f?sd[0]*L[0]+sd[1]*L[1]+sd[2]*L[2]:0;
   if(!(sdot>=sd[3]))continue;
   float sp=sho_ml_pow(sdot,l[3][3]);spot=sp>=1?255:sho_ml_byte(sp);
  }
  float ndl=n[0]*L[0]+n[1]*L[1]+n[2]*L[2],dfac=ndl>0?ndl:0,sfac=0;
  if(l[2][3]>1.5f&&dfac>0)dfac=sho_ml_pow(dfac,eye[3]);
  if(l[2][3]>.5f&&l[2][3]<1.5f&&ndl>=0){
   float h[3],hh=0;for(int k=0;k<3;k++){h[k]=L[k]+eye[k];hh+=h[k]*h[k];}
   float hr=hh>0?1/sqrtf(hh):0,nh=(n[0]*h[0]+n[1]*h[1]+n[2]*h[2])*hr;sfac=sho_ml_pow(nh,eye[3]);
  }
  float vd=sho_ml_byte(dfac),vs=sho_ml_byte(sfac);
  for(int k=0;k<3;k++){
   out[k]+=sho_ml_mul(spot,sho_ml_mul(att,sho_ml_mul(l[1][k],ma[k])+sho_ml_mul(vd,sho_ml_mul(l[2][k],md[k]))));
   if(!(s->u[33][3]>.5f))out[k]+=sho_ml_mul(spot,sho_ml_mul(att,sho_ml_mul(vs,sho_ml_mul(ls[k],ms[k]))));
  }
 }
 uint32_t c=s->u[5][3]?v->rgba&0xFF000000u:(uint32_t)s->u[3][3]<<24;
 for(int k=0;k<3;k++)c|=(uint32_t)fminf(255,fmaxf(0,out[k]))<<(8*k);
 return c;
}
#endif
