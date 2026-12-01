/* Native adapter around the pure kernel, after the actual GE decoders. */
#include "vertex_batch89.h"
extern uint32_t sho_local85_mode;
static uint64_t sho_decode89_gather_ns,sho_decode89_kernel_ns,sho_decode89_notes_ns,sho_decode89_reference_ns,sho_decode89_skin_ns,sho_decode89_span_ns;
static uint64_t sho_decode89_plain_ref_vertices,sho_decode89_skin_vertices;
static void sho_decode89_reference(const sho_decode89_state *s,const uint8_t *raw,unsigned n,psp_model_vertex *out){
 uint32_t vt=s->tf|(s->cf<<2)|(s->nf<<5)|(s->pf<<7);
 for(unsigned i=0;i<n;i++){
  const uint8_t *p=raw+i*s->stride;psp_model_vertex *m=out+i;
  read_pos_model_at(p,0,vt,(int)s->po,m->pos);m->rgba=s->colour;
  if(s->cf)m->rgba=read_colour_at(p,0,vt,(int)s->co);
  if(s->normal)read_normal_model_at(p,0,vt,s->nf?(int)s->no:-1,m->nrm);
  else{m->nrm[0]=m->nrm[1]=0;m->nrm[2]=1;}
  m->u=m->v=0;
  if(s->tf){float u,v;read_uv_raw_at(p,0,vt,(int)s->to,&u,&v);
   m->u=(u*s->su+s->ou)*s->tw;m->v=(v*s->sv+s->ov)*s->th;}
 }
}
static int sho_decode89_checked_batch(const sho_decode89_state *s,const uint8_t *raw,unsigned n,psp_model_vertex *out){
 if(!sho_decode89_batch(s,raw,n,out))return 0;
 if(!(sho_decode89_calls&63u)){
  psp_model_vertex ref[SHO_V89_MAX];sho_decode89_reference(s,raw,n,ref);sho_decode89_checked++;
  if(memcmp(ref,out,n*sizeof *out)){sho_decode89_errors++;sho_decode89_enabled=0;memcpy(out,ref,n*sizeof *out);}
 }
 return 1;
}
void sho_ge_decode89_report(unsigned long long q[12],double ms[6]){
 q[0]=sho_decode89_calls;q[1]=sho_decode89_hits;q[2]=sho_decode89_vertices;
 q[3]=sho_decode89_checked;q[4]=sho_decode89_errors;q[5]=sho_decode89_enabled;
 q[6]=sho_decode89_native_available?sizeof sho_decode89_cache:0;q[7]=SHO_V89_CACHE;q[8]=SHO_V89_MAX;q[9]=sho_local85_mode;q[10]=sho_decode89_plain_ref_vertices;q[11]=sho_decode89_skin_vertices;
 ms[0]=sho_decode89_gather_ns/1e6;ms[1]=sho_decode89_kernel_ns/1e6;
 ms[2]=sho_decode89_notes_ns/1e6;ms[3]=sho_decode89_reference_ns/1e6;ms[4]=sho_decode89_skin_ns/1e6;ms[5]=sho_decode89_span_ns/1e6;
 sho_decode89_calls=sho_decode89_hits=sho_decode89_vertices=sho_decode89_checked=sho_decode89_errors=0;
 sho_decode89_gather_ns=sho_decode89_kernel_ns=sho_decode89_notes_ns=sho_decode89_reference_ns=sho_decode89_skin_ns=sho_decode89_span_ns=0;
 sho_decode89_plain_ref_vertices=sho_decode89_skin_vertices=0;
}
unsigned sho_ge_decode89_selftest(void){
 if(!sho_decode89_native_available){fprintf(stderr,"GE DECODE89 retired=1 cache_bytes=0 reference_decode=1\n");return 0;}
 uint8_t raw[64*8];psp_model_vertex a[8],b[8];unsigned errors=0,cases=0;uint32_t seed=0x89aaccee;
 for(unsigned i=0;i<sizeof raw;i++){seed=seed*1664525u+1013904223u;raw[i]=(uint8_t)(seed>>24);}
 for(unsigned pf=1;pf<=3;pf++)for(unsigned nf=0;nf<=3;nf++)for(unsigned tf=0;tf<=3;tf++)for(unsigned cf=0;cf<5;cf++)for(unsigned normal=0;normal<2;normal++){
  sho_decode89_state s={.pf=pf,.nf=nf,.tf=tf,.cf=cf?cf+3:0,.po=0,.no=12,.to=24,.co=32,.stride=64,.normal=normal,.colour=0xffaabbcc,.su=.5f,.sv=.25f,.ou=.125f,.ov=-.25f,.tw=256,.th=128};
  sho_decode89_reference(&s,raw,8,a);sho_decode89_kernel(&s,raw,8,b);
  errors+=!!memcmp(a,b,sizeof a);cases+=8;
 }
 memset(sho_decode89_cache,0,sizeof sho_decode89_cache);sho_decode89_enabled=!errors;
 fprintf(stderr,"GE DECODE SELFTEST89 errors=%u vertices=%u layouts=480 cache_bytes=%u exact_model_decoders=1\n",errors,cases,(unsigned)sizeof sho_decode89_cache);
 return errors;
}
