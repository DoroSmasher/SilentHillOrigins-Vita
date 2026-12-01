/* One admitted native wait. Producer state stays owned until the outer exit. */
#include "token_host_wait.h"
#ifdef SHO_TOKEN_HOST_WAIT
#include "sas_scheduler.h"
#include <psprecomp/hle.h>
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uintptr_t producer_owner;
static PSP_THREAD_LOCAL unsigned producer_depth,joining,exiting,callback_depth;
static unsigned domain_waiters;
typedef struct {token_host_completion *completion;unsigned generation;} completion_wait;
static PSP_THREAD_LOCAL uint32_t current_nid;
static uint64_t deferred_since;
static struct {uint64_t parks,off_ns,join_ns,admitted_ns,domain_parks,deferred,serviced,latency_ns,max_latency_ns,fallback;} stats;
int token_host_enabled(void){
#ifdef __vita__
 return 1;
#else
 static unsigned mode;unsigned value=__atomic_load_n(&mode,__ATOMIC_ACQUIRE);
 if(!value){const char *v=getenv("SHO_TOKEN_HOST_WAIT");value=v&&strcmp(v,"1")==0?2:1;
  __atomic_store_n(&mode,value,__ATOMIC_RELEASE);}
 return value==2;
#endif
}
static uintptr_t self(void){return (uintptr_t)&producer_depth;}
static void fatal(const char *why,const char *site){
 fprintf(stderr,"P233 FATAL %s site=%s pc=%08X nid=%08X uid=%08X context=%u\n",
  why,site,psp_cpu.pc,current_nid,psp_sched_host_uid(),psp_sched_host_context());abort();
}
static int domain_free(void *unused){(void)unused;return __atomic_load_n(&producer_owner,__ATOMIC_ACQUIRE)==0;}
token_host_scope token_host_enter(const char *site){
 token_host_scope scope={0};if(!token_host_enabled()||!psp_sched_host_owned())return scope;
 uintptr_t me=self();
 if(__atomic_load_n(&producer_owner,__ATOMIC_ACQUIRE)!=me){
  for(;;){
   uintptr_t empty=0;
   if(__atomic_compare_exchange_n(&producer_owner,&empty,me,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))break;
   if(psp_sched_host_context()||!psp_sched_external_can_wait())fatal("protected entry while parked",site);
   psp_sched_external_stats wait;__atomic_add_fetch(&domain_waiters,1,__ATOMIC_RELAXED);
   int rc=psp_sched_wait_external(domain_free,NULL,"GE producer owner",psp_os_mono_ns()+3000000000ull,&wait);
   __atomic_sub_fetch(&domain_waiters,1,__ATOMIC_RELAXED);
   if(wait.parked)stats.domain_parks++;
   if(rc==PSP_SCHED_EXPIRED||rc==PSP_SCHED_STRANDED)fatal("domain admission failed",site);
  }
 }
 scope.active=1;producer_depth++;return scope;
}
int token_host_tick_defer(void){
 if(!token_host_enabled())return 0;
 uintptr_t owner=__atomic_load_n(&producer_owner,__ATOMIC_ACQUIRE);
 if(owner&&(owner!=self()||!psp_sched_host_owned()||(psp_sched_host_context()&4u))){
  if(!deferred_since)deferred_since=psp_os_mono_ns();stats.deferred++;return 1;
 }
 if(deferred_since){uint64_t latency=psp_os_mono_ns()-deferred_since;
  deferred_since=0;stats.serviced++;stats.latency_ns+=latency;
  if(latency>stats.max_latency_ns)stats.max_latency_ns=latency;
 }
 return 0;
}
void token_host_leave(token_host_scope *scope){
 if(!scope->active)return;
 if(!producer_depth||__atomic_load_n(&producer_owner,__ATOMIC_RELAXED)!=self())fatal("domain exit ownership",__func__);
 if(producer_depth>1){producer_depth--;return;}
 if(deferred_since&&!exiting){
  exiting=1;
  psp_ge_tick();exiting=0;
 }
 producer_depth=0;__atomic_store_n(&producer_owner,0,__ATOMIC_RELEASE);
 if(__atomic_load_n(&domain_waiters,__ATOMIC_RELAXED))psp_sched_external_notify();
}
token_host_scope token_host_hle(uint32_t nid){token_host_scope s={.previous_nid=current_nid};current_nid=nid;return s;}
void token_host_hle_leave(token_host_scope *s){current_nid=s->previous_nid;}
static int generation_ready(void *p){
 completion_wait *w=p;
 return __atomic_load_n(&w->completion->completed,__ATOMIC_ACQUIRE)==w->generation;
}
unsigned token_host_submit(token_host_completion *c){
 unsigned n=__atomic_load_n(&c->submitted,__ATOMIC_RELAXED)+1;if(!n)fatal("generation overflow",__func__);
 __atomic_store_n(&c->submitted,n,__ATOMIC_RELEASE);return n;
}
void token_host_complete(token_host_completion *c,unsigned generation){
 __atomic_store_n(&c->completed,generation,__ATOMIC_RELEASE);
 /* No worker mutex is held when entering the scheduler. */
 psp_sched_external_notify();
}
int token_host_join(token_host_completion *c,unsigned generation){
 if(!token_host_enabled())return 0;
 int ge=current_nid==0xAB49E76Au||current_nid==0x1C0D95A6u||current_nid==0xE0D68148u||
        current_nid==0x03444EB4u||current_nid==0xB287BD61u;
 if(!ge||joining||!producer_depth||!psp_sched_host_owned()||psp_sched_host_context()||
    !psp_sched_external_can_wait()){stats.fallback++;return 0;}
 completion_wait wait={c,generation};
 joining=1;uint64_t begin=psp_os_mono_ns(),deadline=begin+3000000000ull;
 while(!generation_ready(&wait)){
  psp_sched_external_stats s;int rc=psp_sched_wait_external(generation_ready,&wait,"GE render completion",deadline,&s);
  if(s.parked){stats.parks++;stats.off_ns+=s.off_token_ns;}
  if(rc==PSP_SCHED_EXPIRED||rc==PSP_SCHED_STRANDED)fatal("render completion wait failed",__func__);
 }
 stats.admitted_ns+=psp_os_mono_ns()-begin;joining=0;return 1;
}
void token_host_join_reaped(unsigned long long elapsed_ns){
 if(token_host_enabled()&&psp_sched_host_owned())stats.join_ns+=elapsed_ns;
}
unsigned token_host_callback_active(void){return callback_depth;}
uint32_t token_host_call_callback(uint32_t function,const uint32_t *arguments,int count){
 callback_depth++;uint32_t result=psp_call_guest(function,arguments,count);callback_depth--;return result;
}
void token_host_report(unsigned long long frame){
 if(!token_host_enabled())return;
 static unsigned long long last_frame;unsigned long long window=frame-last_frame;last_frame=frame;
 fprintf(stderr,"PERF TOKEN_HOST_WAIT frame=%llu window_frames=%llu parks=%llu park_ms=%.3f join_ms=%.3f park_ms_per_frame=%.3f join_ms_per_frame=%.3f domain_parks=%llu deferred_ticks=%llu serviced=%llu deferral_us=%.3f deferral_max_us=%.3f fallback=%llu admitted_join_ms=%.3f enabled=1\n",
  frame,window,(unsigned long long)stats.parks,stats.off_ns/1e6,stats.join_ns/1e6,
  window?stats.off_ns/1e6/window:0.,window?stats.join_ns/1e6/window:0.,(unsigned long long)stats.domain_parks,
  (unsigned long long)stats.deferred,(unsigned long long)stats.serviced,stats.latency_ns/1e3,stats.max_latency_ns/1e3,(unsigned long long)stats.fallback,stats.admitted_ns/1e6);
 memset(&stats,0,sizeof stats);
}
#endif
