/* Media Engine ownership: sources are borrowed in place; output/core bytes
 * remain private until a guest-token owner publishes the completed job.
 * Every SAS HLE joins before touching host state. No worker writes guest RAM
 * or accesses psp_cpu. All scheduler notifications happen outside sas_lock. */
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
#include "sas_scheduler.h"
int sho_sas_pending;
unsigned sas_async_profile_stage;
static int sas_committing,sas_thread_started,sas_worker_ready;
static psp_os_mutex sas_lock=PSP_OS_MUTEX_INIT;
static psp_os_cond sas_wake=PSP_OS_COND_INIT,sas_done=PSP_OS_COND_INIT;
static psp_os_thread sas_thread;
static uint64_t sas_submitted,sas_completed;
/* Diagnostic history only. A successor can complete before an older caller
 * resumes; generation matching prevents attributing that successor's time. */
static struct {uint64_t generation,ns;uint32_t owner;} sas_completion_times[256];
static struct {uint64_t calls,ns,max_ns,missing,bins[8];} sas_resume_stats;
static PSP_THREAD_LOCAL uint64_t sas_park_ns;
uint64_t sas_guest_parked_ns(void){return sas_park_ns;}
static struct {
 uint32_t core,out,bytes,owner;int add,mix_l,mix_r,queued;
 uint64_t mix_ns;unsigned stage;
 uint8_t core_image[SAS_S_TAIL+4u],output[SAS_MAX_GRAIN*8u];
} sas_job;
static struct {
 uint64_t calls,jobs,token_ns,wall_ns,token_max_ns,mix_ns,parks,park_ns;
 uint64_t synchronous,refused,mapping,source,alias,barriers[SAS_BARRIER_COUNT];
} sas_stats;
typedef struct {uint64_t start,park;} sas_call_time;
static sas_call_time sas_call_begin(void){return (sas_call_time){psp_os_mono_ns(),sas_park_ns};}
static void sas_caller_end(sas_call_time *t){
 uint64_t wall=psp_os_mono_ns()-t->start,park=sas_park_ns-t->park;
 uint64_t token=wall>=park?wall-park:0;
 sas_stats.calls++;sas_stats.wall_ns+=wall;sas_stats.token_ns+=token;
 if(token>sas_stats.token_max_ns)sas_stats.token_max_ns=token;
 sas_async_report(0);
}
static int sas_output_read_block(void *p,uint32_t a,uint32_t n){memcpy(p,sas_job.output+(a-sas_job.out),n);return 0;}
static int sas_output_write_block(uint32_t a,const void *p,uint32_t n){memcpy(sas_job.output+(a-sas_job.out),p,n);return 0;}
static uint16_t sas_output_read16(uint32_t a){uint16_t v;memcpy(&v,sas_job.output+(a-sas_job.out),2);return v;}
static void sas_output_write16(uint32_t a,uint16_t v){memcpy(sas_job.output+(a-sas_job.out),&v,2);}
/* ASYNC_KERNEL */
/* Generated accepted voice, reverb and output arithmetic. */
/* ASYNC_KERNEL */
static void sas_patch_core(void){
 for(uint32_t vi=0;vi<SAS_VOICES;vi++){
  uint32_t key=key_byte(&g_voice[vi])<<24|0x0707u;
  memcpy(sas_job.core_image+SAS_S_VOICES+vi*SAS_S_VOICE+SV_KEY,&key,4);
 }
 uint32_t ends=end_flags();
 memcpy(sas_job.core_image+SAS_S_COPY,sas_job.core_image+SAS_S_VOICES,SAS_VOICES*SAS_S_VOICE);
 memcpy(sas_job.core_image+SAS_S_TAIL,&ends,4);memcpy(sas_job.core_image+0x10,&ends,4);
 g_s_header_flags&=~SH_CORE_CLEARS;memcpy(sas_job.core_image+4,&g_s_header_flags,4);
}
static void sas_mix_worker(void *unused){
 (void)unused;int bound=1;
#ifdef __vita__
 bound=sho_thread183_bind("sas_mix",SCE_KERNEL_CPU_MASK_USER_2,1)>=0;
#endif
 psp_os_lock(&sas_lock);__atomic_store_n(&sas_worker_ready,bound?1:-1,__ATOMIC_RELEASE);
 psp_os_cond_broadcast(&sas_done);if(!bound){psp_os_unlock(&sas_lock);return;}
 for(;;){
  while(!sas_job.queued)psp_os_cond_wait(&sas_wake,&sas_lock);
  sas_job.queued=0;uint64_t generation=sas_submitted;psp_os_unlock(&sas_lock);
#ifdef SAS_ASYNC_TEST
  extern void sas_async_test_hold(void);sas_async_test_hold();
#endif
  uint64_t at=psp_os_mono_ns();
  sas_mix_private(sas_job.out,sas_job.add,sas_job.mix_l,sas_job.mix_r);sas_patch_core();
  sas_job.mix_ns=psp_os_mono_ns()-at;
  psp_os_lock(&sas_lock);sas_completed=generation;
  sas_completion_times[generation&255u].generation=generation;
  sas_completion_times[generation&255u].ns=psp_os_mono_ns();
  sas_completion_times[generation&255u].owner=sas_job.owner;
  psp_os_cond_broadcast(&sas_done);
  psp_os_unlock(&sas_lock);psp_sched_external_notify();psp_os_lock(&sas_lock);
 }

}
static int sas_generation_ready(void *p){
 uint64_t generation=*(const uint64_t*)p;
 psp_os_lock(&sas_lock);int done=sas_completed>=generation;psp_os_unlock(&sas_lock);return done;
}
#ifdef SAS_ASYNC_TEST
int sas_guest_job_ready(void){
 psp_os_lock(&sas_lock);int ready=sho_sas_pending&&sas_completed==sas_submitted;psp_os_unlock(&sas_lock);return ready;
}
#endif
static void sas_wait_generation(uint64_t generation,unsigned reason){
 uint64_t deadline=psp_os_mono_ns()+3000000000ull;
 while(!sas_generation_ready(&generation)){
  if(psp_sched_external_can_wait()){
   psp_sched_external_stats stats;
   int rc=psp_sched_wait_external(sas_generation_ready,&generation,"SAS Media Engine",deadline,&stats);
   if(stats.parked){sas_park_ns+=stats.off_token_ns;sas_stats.parks++;sas_stats.park_ns+=stats.off_token_ns;}
   if(rc==PSP_SCHED_EXPIRED){fprintf(stderr,"SAS FATAL native mix deadline\n");abort();}
   if(rc!=PSP_SCHED_STRANDED)continue;
   sas_stats.refused++;
  }
  /* Protected interrupt/dispatch-off consumers cannot release their token.
   * A new Core in such a context never submits a native job at all. */
  psp_os_lock(&sas_lock);
  while(sas_completed<generation){
   if(psp_os_cond_wait_until(&sas_done,&sas_lock,deadline)&&sas_completed<generation){
    fprintf(stderr,"SAS FATAL protected mix deadline\n");abort();
   }
  }
  psp_os_unlock(&sas_lock);
 }
 uint64_t resumed=psp_os_mono_ns(),completed=0;uint32_t owner=UINT32_MAX;
 psp_os_lock(&sas_lock);
 if(sas_completion_times[generation&255u].generation==generation){
  completed=sas_completion_times[generation&255u].ns;
  owner=sas_completion_times[generation&255u].owner;
 }
 psp_os_unlock(&sas_lock);
 if(owner==psp_sched_current() && completed && resumed>=completed){
  uint64_t ns=resumed-completed,us=ns/1000u;
  sas_resume_stats.calls++;sas_resume_stats.ns+=ns;
  if(ns>sas_resume_stats.max_ns)sas_resume_stats.max_ns=ns;
  unsigned bin=us<50?0:us<100?1:us<250?2:us<500?3:us<1000?4:us<2500?5:us<5300?6:7;
  sas_resume_stats.bins[bin]++;
#ifdef SAS_RESULT_TRACE
  fprintf(stderr,"SAS_RESUME stage=%u uid=%08X generation=%llu latency_ns=%llu\n",sas_async_profile_stage,psp_sched_current(),(unsigned long long)generation,(unsigned long long)ns);
#endif
 }else if(!completed)sas_resume_stats.missing++;
 /* Another guest may already have committed this generation and published
  * its successor. A waiter must never commit that successor as its own. */
 if(!sho_sas_pending||sas_submitted!=generation)return;
 if(reason<SAS_BARRIER_COUNT)sas_stats.barriers[reason]++;
 sas_stats.mix_ns+=sas_job.mix_ns;sas_committing=1;
 if(psp_mem_write_block(sas_job.out,sas_job.output,sas_job.bytes))abort();
 if(psp_mem_write_block(sas_job.core+SAS_S_VOICES,sas_job.core_image+SAS_S_VOICES,SAS_S_TAIL+4u-SAS_S_VOICES))abort();
 uint32_t ends;memcpy(&ends,sas_job.core_image+0x10,4);
 psp_write32(sas_job.core+0x10,ends);psp_write32(sas_job.core+4,g_s_header_flags);
 sho_sas_pending=0;sas_committing=0;
}
void sas_async_barrier(unsigned reason){
 while(sho_sas_pending&&!sas_committing)sas_wait_generation(sas_submitted,reason);
}
static int sas_overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m){return (uint64_t)a<(uint64_t)b+m&&(uint64_t)b<(uint64_t)a+n;}
void sas_async_memory_access(uint32_t a,uint32_t n,int kind){
 (void)kind;a&=PSP_ADDR_MASK;
 if(!sho_sas_pending||sas_committing)return;
 if(sas_overlap(a,n,sas_job.out&PSP_ADDR_MASK,sas_job.bytes))sas_async_barrier(SAS_BARRIER_OUTPUT);
 else if(sas_overlap(a,n,sas_job.core&PSP_ADDR_MASK,sizeof sas_job.core_image))sas_async_barrier(SAS_BARRIER_CORE);
}
static int sas_ram_span(uint32_t address,uint32_t bytes){uint32_t a=address&PSP_ADDR_MASK;return a>=PSP_RAM_BASE&&a-PSP_RAM_BASE<=PSP_RAM_SIZE&&bytes<=PSP_RAM_SIZE-(a-PSP_RAM_BASE);}
static int sas_async_start(void){
 if(!sas_thread_started){
  psp_os_cond_use_monotonic(&sas_wake);psp_os_cond_use_monotonic(&sas_done);
  if(psp_os_thread_start(&sas_thread,sas_mix_worker,NULL,128u*1024u))return 0;
  sas_thread_started=1;
 }
 if(!__atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE)){
  psp_os_lock(&sas_lock);uint64_t deadline=psp_os_mono_ns()+100000000ull;
  while(!__atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE))
   if(psp_os_cond_wait_until(&sas_done,&sas_lock,deadline))break;
  psp_os_unlock(&sas_lock);
 }
 return __atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE)==1;
}
void sas_async_initialize(void){(void)sas_async_start();}
static int sas_async_submit(uint32_t out,int add,int32_t left,int32_t right){
 if(!psp_sched_external_can_wait()){sas_stats.synchronous++;return 0;}
 uint32_t core=psp_arg(0),bytes=g_grain*(g_output_mode?8u:4u);
 if(!sas_ram_span(core,sizeof sas_job.core_image)||!sas_ram_span(out,bytes)){
  sas_stats.mapping++;return 0;
 }
 if(sas_overlap(core&PSP_ADDR_MASK,sizeof sas_job.core_image,out&PSP_ADDR_MASK,bytes)){
  sas_stats.alias++;return 0;
 }
 if(!psp_mem_read_ptr(out,bytes)||psp_mem_read_block(sas_job.core_image,core,sizeof sas_job.core_image)||
    (add&&psp_mem_read_block(sas_job.output,out,bytes))){sas_stats.mapping++;return 0;}
 uint32_t busy;
 if(!s118_prepare(&busy)){sas_stats.source++;return 0;}
 /* s118_h/hn keep direct guest PCM/VAG pointers. No source copy, no inline
  * RAM guards. The game must retain its sources while the caller waits. */
 if(!sas_async_start()){sas_stats.refused++;return 0;}
 sas_job.core=core;sas_job.out=out;sas_job.bytes=bytes;sas_job.owner=psp_sched_current();
 sas_job.add=add;sas_job.mix_l=left;sas_job.mix_r=right;sas_job.stage=sas_async_profile_stage;
 sas_stats.jobs++;
 psp_os_lock(&sas_lock);if(sas_submitted==UINT64_MAX)abort();uint64_t generation=++sas_submitted;
 sas_job.queued=1;sho_sas_pending=1;psp_os_cond_broadcast(&sas_wake);psp_os_unlock(&sas_lock);
 sas_wait_generation(generation,SAS_BARRIER_HLE);return 1;
}
void sas_async_report(int force){
 if(!force&&sas_stats.calls<2048)return;
 double n=sas_stats.calls?(double)sas_stats.calls:1;
 fprintf(stderr,"PERF SAS_WAIT calls=%llu jobs=%llu token_us=%.3f token_max_us=%.3f caller_wall_us=%.3f mix_us=%.3f parks=%llu parked_us=%.3f synchronous=%llu refused=%llu mapping=%llu source=%llu alias=%llu source_snapshot_bytes=0 hle_joins=%llu\n",
 (unsigned long long)sas_stats.calls,(unsigned long long)sas_stats.jobs,sas_stats.token_ns/n/1000.,sas_stats.token_max_ns/1000.,
 sas_stats.wall_ns/n/1000.,sas_stats.mix_ns/(sas_stats.jobs?(double)sas_stats.jobs:1)/1000.,
 (unsigned long long)sas_stats.parks,sas_stats.park_ns/1000.,(unsigned long long)sas_stats.synchronous,
 (unsigned long long)sas_stats.refused,(unsigned long long)sas_stats.mapping,(unsigned long long)sas_stats.source,
 (unsigned long long)sas_stats.alias,(unsigned long long)sas_stats.barriers[SAS_BARRIER_HLE]);
 fprintf(stderr,"PERF SAS_RESUME calls=%llu mean_us=%.3f max_us=%.3f missing=%llu lt50=%llu b50_100=%llu b100_250=%llu b250_500=%llu b500_1000=%llu b1000_2500=%llu b2500_5300=%llu ge5300=%llu units=us completion_to_token_owner=1\n",
  (unsigned long long)sas_resume_stats.calls,sas_resume_stats.ns/(sas_resume_stats.calls?(double)sas_resume_stats.calls:1)/1000.,sas_resume_stats.max_ns/1000.,(unsigned long long)sas_resume_stats.missing,
  (unsigned long long)sas_resume_stats.bins[0],(unsigned long long)sas_resume_stats.bins[1],(unsigned long long)sas_resume_stats.bins[2],(unsigned long long)sas_resume_stats.bins[3],
  (unsigned long long)sas_resume_stats.bins[4],(unsigned long long)sas_resume_stats.bins[5],(unsigned long long)sas_resume_stats.bins[6],(unsigned long long)sas_resume_stats.bins[7]);
 memset(&sas_resume_stats,0,sizeof sas_resume_stats);
 memset(&sas_stats,0,sizeof sas_stats);
}
