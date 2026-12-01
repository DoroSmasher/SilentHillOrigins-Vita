#ifndef SHO_MODEL_PROOF88_H
#define SHO_MODEL_PROOF88_H
#include "model_proof65.h"
/* Value memo, not a guest resource cache: projection depends on position,
 * u[0..7] and the conservative bound67. UV/material/normal checks stay live.
 * No guest pointers, RAM-version shortcuts or clipping-policy changes. */
enum { SHO_PROOF88_CONTEXTS=128, SHO_PROOF88_VERTICES=16384 };
typedef struct {uint32_t token,key[48];sho_outcode65_fn outcode;} sho_context88;
typedef struct {uint32_t token,key[3];sho_model_projection p;unsigned project,outcode;} sho_vertex88;
static sho_context88 sho_contexts88[SHO_PROOF88_CONTEXTS];
static sho_vertex88 sho_vertices88[SHO_PROOF88_VERTICES];
static sho_model_uniforms sho_uniforms88;
static uint32_t sho_serial88,sho_token88;
static int sho_normal88,sho_enabled88=1;
static uint64_t sho_lookups88,sho_hits88,sho_context_hits88,sho_context_misses88;
static uint64_t sho_checks88,sho_errors88,sho_hit_serial88;
static uint32_t sho_hash88(const uint32_t *key,unsigned n,uint32_t h){
 for(unsigned i=0;i<n;i++)h=(h^key[i])*16777619u;
 return h^(h>>16);
}
static void sho_proof88_begin(const sho_model_uniforms *u,int normal,
 const float bound[4][4],sho_outcode65_fn outcode){
 uint32_t key[48];memcpy(key,u->u,32*4);memcpy(key+32,bound,16*4);
 unsigned slot=sho_hash88(key,48,2166136261u)&(SHO_PROOF88_CONTEXTS-1);
 sho_context88 *c=sho_contexts88+slot;
 if(c->token&&c->outcode==outcode&&!memcmp(key,c->key,sizeof key))sho_context_hits88++;
 else {
  if(!++sho_serial88){memset(sho_contexts88,0,sizeof sho_contexts88);
   memset(sho_vertices88,0,sizeof sho_vertices88);sho_serial88=1;}
  c->token=sho_serial88;c->outcode=outcode;memcpy(c->key,key,sizeof key);
  sho_context_misses88++;
 }
 sho_token88=c->token;sho_uniforms88=*u;sho_normal88=normal;
}
static sho_proof65_result sho_proof88_reference(const psp_model_vertex *v,sho_outcode65_fn outcode){
 sho_proof65_result r={0};float uvq[3];sho_model_uv(&sho_uniforms88,v,uvq);
 r.safe=sho_model_project(&sho_uniforms88,v,&r.p)&&isfinite(uvq[0])&&isfinite(uvq[1])&&isfinite(uvq[2]);
 r.outcode=r.safe?0:outcode(&sho_uniforms88,v);
 if(sho_normal88)for(int k=0;k<3;k++)r.safe&=isfinite(v->nrm[k]);
 return r;
}
static sho_proof65_result sho_proof88_classify(const psp_model_vertex *v,sho_outcode65_fn outcode){
 sho_lookups88++;
 if(!sho_enabled88)return sho_proof88_reference(v,outcode);
 uint32_t key[3];memcpy(key,v->pos,sizeof key);
 unsigned slot=sho_hash88(key,3,sho_token88^2166136261u)&(SHO_PROOF88_VERTICES-1);
 sho_vertex88 *entry=sho_vertices88+slot;int hit=entry->token==sho_token88&&!memcmp(key,entry->key,sizeof key);
 if(hit)sho_hits88++;
 else {
  *entry=(sho_vertex88){.token=sho_token88};memcpy(entry->key,key,sizeof key);
  entry->project=sho_model_project(&sho_uniforms88,v,&entry->p);
  entry->outcode=entry->project?0:outcode(&sho_uniforms88,v);
 }
 sho_proof65_result r={.p=entry->p,.safe=entry->project,.outcode=entry->outcode};
 float uvq[3];sho_model_uv(&sho_uniforms88,v,uvq);
 r.safe&=isfinite(uvq[0])&&isfinite(uvq[1])&&isfinite(uvq[2]);
 /* Projection may be safe but UV is not: preserve the old outcode BEFORE
    applying normal validity. Invalid normals alone keep outcode zero. */
 if(entry->project&&!r.safe)r.outcode=outcode(&sho_uniforms88,v);
 if(sho_normal88)for(int k=0;k<3;k++)r.safe&=isfinite(v->nrm[k]);
 if(hit&&!(++sho_hit_serial88&1023u)){
  sho_proof65_result reference=sho_proof88_reference(v,outcode);sho_checks88++;
  if(r.safe!=reference.safe||r.outcode!=reference.outcode||
     (r.safe&&memcmp(&r.p,&reference.p,sizeof r.p))){
   sho_errors88++;sho_enabled88=0;return reference;
  }
 }
 return r;
}
#endif
