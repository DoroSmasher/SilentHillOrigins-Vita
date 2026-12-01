#ifndef SHO_MODEL_PROOF65_H
#define SHO_MODEL_PROOF65_H
#include "model_math.h"
#include <string.h>
typedef unsigned (*sho_outcode65_fn)(const sho_model_uniforms*,const psp_model_vertex*);
typedef struct {sho_model_projection p;unsigned safe,outcode;} sho_proof65_result;
static struct {uint32_t epoch,key[9];sho_proof65_result result;} sho_proof65_cache[1024];
static sho_model_uniforms sho_proof65_uniforms;
static uint32_t sho_proof65_epoch;
static int sho_proof65_normal,sho_proof65_enabled=1;
static uint64_t sho_proof65_lookups,sho_proof65_hits,sho_proof65_contexts;
static uint64_t sho_proof65_checks,sho_proof65_errors,sho_proof65_hit_serial;
static void sho_proof65_begin(const sho_model_uniforms *u,int normal){
 if(!sho_proof65_epoch||sho_proof65_normal!=normal||memcmp(u,&sho_proof65_uniforms,sizeof *u)){
  if(!++sho_proof65_epoch){memset(sho_proof65_cache,0,sizeof sho_proof65_cache);sho_proof65_epoch=1;}
  sho_proof65_uniforms=*u;sho_proof65_normal=normal;sho_proof65_contexts++;
 }
}
static sho_proof65_result sho_proof65_reference(const psp_model_vertex *v,sho_outcode65_fn outcode){
 sho_proof65_result r={0};float uvq[3];
 sho_model_uv(&sho_proof65_uniforms,v,uvq);
 r.safe=sho_model_project(&sho_proof65_uniforms,v,&r.p)&&isfinite(uvq[0])&&isfinite(uvq[1])&&isfinite(uvq[2]);
 r.outcode=r.safe?0:outcode(&sho_proof65_uniforms,v);
 if(sho_proof65_normal)for(int k=0;k<3;k++)r.safe&=isfinite(v->nrm[k]);
 return r;
}
static sho_proof65_result sho_proof65_classify(const psp_model_vertex *v,sho_outcode65_fn outcode){
 uint32_t key[9];
 memcpy(key,v->pos,12);memcpy(key+3,v->nrm,12);key[6]=v->rgba;
 memcpy(key+7,&v->u,4);memcpy(key+8,&v->v,4);
 uint32_t h=2166136261u;for(unsigned k=0;k<9;k++)h=(h^key[k])*16777619u;
 unsigned slot=(h^(h>>16))&1023;sho_proof65_lookups++;
 if(sho_proof65_enabled&&sho_proof65_cache[slot].epoch==sho_proof65_epoch&&
    !memcmp(key,sho_proof65_cache[slot].key,sizeof key)){
  sho_proof65_hits++;sho_proof65_result r=sho_proof65_cache[slot].result;
  if((++sho_proof65_hit_serial&1023)==0){
   sho_proof65_result reference=sho_proof65_reference(v,outcode);sho_proof65_checks++;
   if(r.safe!=reference.safe||r.outcode!=reference.outcode||
      (r.safe&&memcmp(&r.p,&reference.p,sizeof r.p))){
    sho_proof65_errors++;sho_proof65_enabled=0;return reference;
   }
  }
  return r;
 }
 sho_proof65_result r=sho_proof65_reference(v,outcode);
 if(sho_proof65_enabled){sho_proof65_cache[slot].epoch=sho_proof65_epoch;
  memcpy(sho_proof65_cache[slot].key,key,sizeof key);sho_proof65_cache[slot].result=r;}
 return r;
}
#endif
