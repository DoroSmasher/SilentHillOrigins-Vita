/* CPU owner-local observations only. Context spans one selected owned record.
   Scope totals overlap by design; same-stage recursion counts outer wall once. */
#ifndef SHO_BACKEND_DIAG15_INC
#define SHO_BACKEND_DIAG15_INC
#include "backend_diag15.h"
#ifdef SHO_BACKEND_DIAG15
static _Thread_local struct {
 unsigned active,depth[B15_STAGES];sho_backend15_sample sample;
} backend15;
typedef struct {unsigned kind,enabled,outer;uint64_t at;} backend15_scope;
static backend15_scope backend15_enter(unsigned kind){
 backend15_scope s={.kind=kind,.enabled=backend15.active};
 if(s.enabled){s.outer=backend15.depth[kind]++==0;if(s.outer)s.at=psp_os_mono_ns();}
 return s;
}
static void backend15_leave(backend15_scope *s){
 if(!s->enabled)return;
 if(!backend15.active||!backend15.depth[s->kind]){backend15.sample.errors++;return;}
 backend15.depth[s->kind]--;
 if(s->outer){backend15.sample.ns[s->kind]+=psp_os_mono_ns()-s->at;backend15.sample.calls[s->kind]++;}
 s->enabled=0;
}
static void backend15_next(backend15_scope *s,unsigned kind){backend15_leave(s);*s=backend15_enter(kind);}
void sho_backend15_begin(void){
 unsigned invalid=backend15.active;memset(&backend15,0,sizeof backend15);
 backend15.active=1;backend15.sample.errors=invalid;
}
void sho_backend15_end(sho_backend15_sample *out){
 if(!backend15.active)backend15.sample.errors++;
 for(unsigned k=0;k<B15_STAGES;k++)if(backend15.depth[k])backend15.sample.errors++;
 backend15.active=0;*out=backend15.sample;
}
#define B15_SCOPE(k) backend15_scope backend15_scope_##k __attribute__((cleanup(backend15_leave)))=backend15_enter(k)
#define B15_PHASE_BEGIN(k) backend15_scope backend15_phase __attribute__((cleanup(backend15_leave)))=backend15_enter(k)
#define B15_PHASE(k) backend15_next(&backend15_phase,k)
#define B15_CALL(k,statement) do {B15_SCOPE(k);statement;} while(0)
#define B15_BYTES(n) do {if(backend15.active)backend15.sample.upload_bytes+=(n);} while(0)
#define B15_PACKET(t,m,n) do {if(backend15.active)sho_backend15_group_add(&backend15.sample,(t),(m),1,(n));} while(0)
#else
#define B15_SCOPE(k) ((void)0)
#define B15_PHASE_BEGIN(k) ((void)0)
#define B15_PHASE(k) ((void)0)
#define B15_CALL(k,statement) do {statement;} while(0)
#define B15_BYTES(n) ((void)0)
#define B15_PACKET(t,m,n) ((void)0)
#endif
#endif
