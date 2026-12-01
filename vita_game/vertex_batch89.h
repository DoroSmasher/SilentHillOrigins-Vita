#ifndef SHO_VERTEX_BATCH89_H
#define SHO_VERTEX_BATCH89_H
#include <stdint.h>
#include <string.h>
#include <psprecomp/render.h>
enum {SHO_V89_MAX=256,SHO_V89_STRIDE=64,SHO_V89_CACHE=128};
typedef struct {
 uint32_t pf,nf,tf,cf,po,no,to,co,stride,normal,colour;
 float su,sv,ou,ov,tw,th;
} sho_decode89_state;
typedef struct {
 uint32_t valid,hash,count;sho_decode89_state state;
 uint8_t bytes[SHO_V89_MAX*SHO_V89_STRIDE];
 psp_model_vertex vertices[SHO_V89_MAX];
} sho_decode89_entry;
static sho_decode89_entry sho_decode89_cache[SHO_V89_CACHE];
static uint64_t sho_decode89_calls,sho_decode89_hits,sho_decode89_vertices,sho_decode89_checked,sho_decode89_errors;
static int sho_decode89_enabled=1;
static uint16_t sho_u16_89(const uint8_t *p){uint16_t v;memcpy(&v,p,2);return v;}
static float sho_f32_89(const uint8_t *p){float v;memcpy(&v,p,4);return v;}
static uint32_t sho_colour89(uint32_t f,uint32_t c){
 uint32_t r,g,b,a;
 switch(f){
 case 4:r=c&31;g=(c>>5)&63;b=(c>>11)&31;return 0xff000000u|(b<<3|b>>2)<<16|(g<<2|g>>4)<<8|(r<<3|r>>2);
 case 5:r=c&31;g=(c>>5)&31;b=(c>>10)&31;a=(c>>15)&1;return (a?0xff000000u:0)|(b<<3|b>>2)<<16|(g<<3|g>>2)<<8|(r<<3|r>>2);
 case 6:r=c&15;g=(c>>4)&15;b=(c>>8)&15;a=(c>>12)&15;return (a*17)<<24|(b*17)<<16|(g*17)<<8|r*17;
 default:return c;
 }
}
/* One format decision per attribute batch, no guest memory calls or GE
 * side effects. Caller provides copied, fully validated ordered records. */
static void sho_decode89_kernel(const sho_decode89_state *s,const uint8_t *raw,unsigned n,psp_model_vertex *out){
 switch(s->pf){
 case 1:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->po;for(unsigned k=0;k<3;k++)out[i].pos[k]=(float)(int8_t)p[k]/128.f;}break;
 case 2:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->po;for(unsigned k=0;k<3;k++)out[i].pos[k]=(float)(int16_t)sho_u16_89(p+2*k)/32768.f;}break;
 case 3:for(unsigned i=0;i<n;i++)memcpy(out[i].pos,raw+i*s->stride+s->po,12);break;
 }
 switch(s->normal?s->nf:0){
 case 1:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->no;for(unsigned k=0;k<3;k++)out[i].nrm[k]=(float)(int8_t)p[k]/128.f;}break;
 case 2:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->no;for(unsigned k=0;k<3;k++)out[i].nrm[k]=(float)(int16_t)sho_u16_89(p+2*k)/32768.f;}break;
 case 3:for(unsigned i=0;i<n;i++)memcpy(out[i].nrm,raw+i*s->stride+s->no,12);break;
 default:for(unsigned i=0;i<n;i++){out[i].nrm[0]=out[i].nrm[1]=0;out[i].nrm[2]=1;}break;
 }
 switch(s->tf){
 case 1:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->to;out[i].u=(float)p[0]/128.f;out[i].v=(float)p[1]/128.f;}break;
 case 2:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->to;out[i].u=(float)sho_u16_89(p)/32768.f;out[i].v=(float)sho_u16_89(p+2)/32768.f;}break;
 case 3:for(unsigned i=0;i<n;i++){const uint8_t *p=raw+i*s->stride+s->to;out[i].u=sho_f32_89(p);out[i].v=sho_f32_89(p+4);}break;
 default:for(unsigned i=0;i<n;i++)out[i].u=out[i].v=0;break;
 }
 if(s->tf)for(unsigned i=0;i<n;i++){out[i].u=(out[i].u*s->su+s->ou)*s->tw;out[i].v=(out[i].v*s->sv+s->ov)*s->th;}
 switch(s->cf){
 case 7:for(unsigned i=0;i<n;i++)memcpy(&out[i].rgba,raw+i*s->stride+s->co,4);break;
 case 4:case 5:case 6:for(unsigned i=0;i<n;i++)out[i].rgba=sho_colour89(s->cf,sho_u16_89(raw+i*s->stride+s->co));break;
 default:for(unsigned i=0;i<n;i++)out[i].rgba=s->colour;break;
 }
}
static int sho_decode89_valid(const sho_decode89_state *s,unsigned n){
 if(!n||n>SHO_V89_MAX||!s->stride||s->stride>SHO_V89_STRIDE||s->pf<1||s->pf>3||s->nf>3||s->tf>3||s->cf>7||(s->cf&&s->cf<4))return 0;
 const unsigned sz[4]={0,1,2,4};
 if(s->po+3*sz[s->pf]>s->stride||s->po>s->stride)return 0;
 if(s->nf&&(s->no>s->stride||3*sz[s->nf]>s->stride-s->no))return 0;
 if(s->tf&&(s->to>s->stride||2*sz[s->tf]>s->stride-s->to))return 0;
 if(s->cf&&(s->co>s->stride||(s->cf==7?4u:2u)>s->stride-s->co))return 0;
 return 1;
}
/* Hash chooses a slot only. Full state and ALL ordered raw bytes must match.
 * Source addresses/versions are irrelevant; a changed byte is always a miss. */
static int sho_decode89_batch(const sho_decode89_state *s,const uint8_t *raw,unsigned n,psp_model_vertex *out){
 if(!sho_decode89_enabled||!sho_decode89_valid(s,n))return 0;
 uint32_t h=2166136261u;const uint8_t *key=(const uint8_t*)s;
 for(unsigned i=0;i<sizeof *s;i++)h=(h^key[i])*16777619u;
 unsigned bytes=n*s->stride;
 for(unsigned i=0;i<bytes;i+=4){uint32_t w=0;unsigned tail=bytes-i<4?bytes-i:4;memcpy(&w,raw+i,tail);h=(h^w)*16777619u;}
 sho_decode89_entry *e=sho_decode89_cache+((h^(h>>16))&(SHO_V89_CACHE-1));
 sho_decode89_calls++;sho_decode89_vertices+=n;
 if(e->valid&&e->hash==h&&e->count==n&&!memcmp(s,&e->state,sizeof *s)&&!memcmp(raw,e->bytes,bytes)){
  sho_decode89_hits++;memcpy(out,e->vertices,n*sizeof *out);return 1;
 }
 sho_decode89_kernel(s,raw,n,out);e->valid=1;e->hash=h;e->count=n;e->state=*s;
 memcpy(e->bytes,raw,bytes);memcpy(e->vertices,out,n*sizeof *out);return 1;
}
#endif
