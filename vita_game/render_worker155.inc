/* Single-flight GXM ownership, two independently owned CPU groups. Producer
 * may decode/build the next group while the consumer submits its immutable
 * packets. Context/resource barriers join; append-only GPU ranges remain
 * alive until the original complete(). No consumer reads guest RAM. */
static SceUID render155_go=-1,render155_done=-1,render155_thread=-1;
static int render155_started,render155_pending;
#include "token_host_wait.h"
#ifdef SHO_TOKEN_HOST_WAIT
static token_host_completion render_completion;
static unsigned render_generation;
#endif
/* Producer-owned compact total; read only at a natural completed-job boundary. */
static uint64_t render163_join_us;
static _Thread_local int render155_consumer;
static struct {int site;uint32_t pc,target159;unsigned submitted_packets;int probe;void (*task)(void);uint64_t published,started,finished;} render155_job;
#if SHO_NATIVE_PRESENT_WAIT
#include <stdatomic.h>
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
#include "sas_scheduler.h"
#include "guest_preemption.h"
/* The native worker publishes completion without borrowing guest state.
 * Observers never consume render155_done or mutate the front queue. */
static unsigned present_wait_generation;
static _Atomic unsigned present_wait_completed,present_wait_parks,present_wait_off_ms,present_wait_fallbacks;
static int render155_present_completed(void *p){
 return atomic_load_explicit(&present_wait_completed,memory_order_acquire)>=*(const unsigned *)p;
}
static void render155_wait_before_present(void){
 /* Called only before any queue/overlay transaction starts. Another guest
    may append records or publish a successor while we are parked, so every
    return rechecks the live pending generation under the guest token. */
 while(!render155_consumer&&render155_pending&&render155_job.probe==3){
  unsigned generation=present_wait_generation;
  if(render155_present_completed(&generation))return;
  /* Only the outer HLE display call owns this safe boundary. A nested
     native/callback scope may still hold mutable frontend state below us. */
  unsigned depth=guest_preempt_hold();guest_preempt_release(&depth);
  if(depth!=1||!psp_sched_external_can_wait()){
   atomic_fetch_add_explicit(&present_wait_fallbacks,1,memory_order_relaxed);return;
  }
  psp_sched_external_stats stats;
  int rc=psp_sched_wait_external(render155_present_completed,&generation,
   "native presentation completion",psp_os_mono_ns()+3000000000ull,&stats);
  if(stats.parked){
   atomic_fetch_add_explicit(&present_wait_parks,1,memory_order_relaxed);
   atomic_fetch_add_explicit(&present_wait_off_ms,(unsigned)(stats.off_token_ns/1000000ull),memory_order_relaxed);
  }
  if(rc==PSP_SCHED_EXPIRED||rc==PSP_SCHED_STRANDED)game_fatal("native presentation completion wait",(unsigned)rc);
 }
}
#endif
static struct {uint64_t jobs,submitted_packets,worker_us,join_us,joins,empty,fallback,coalesced,transitions,producer_gap_us,overlap_us;
 unsigned cores,probe_seen,probe_errors;} render155_stats;
static void render157_detach(void);
static uint32_t render157_job_target(void);
static unsigned render157_index_limit(void);
static void end_scene_site(int site);
static unsigned renderer_packet_selftest(void);
/* Producer-only table. Use the already measured job/join timestamps: no
   per-draw timers, consumer writes, busy polling or extra device suite. */
typedef struct {
 const char *caller;int line,site;uint32_t target;
 uint64_t calls,submitted_packets,wait_us,worker_us,gap_us,dispatch_us,overlap_us;
 uint64_t before_start,active,completed;
} render159_entry;
static render159_entry render159_sites[64];
static unsigned render159_count;static uint64_t render159_overflow;
static void render155_join_at(const char *caller,int line){
 if(render155_consumer||!render155_pending)return;
 uint64_t at=sceKernelGetProcessTimeWide();
#ifdef SHO_TOKEN_HOST_WAIT
 token_host_join(&render_completion,render_generation);
#endif
 CHECK(sceKernelWaitSema(render155_done,1,NULL));
 __sync_synchronize();render155_pending=0;
 uint64_t waited=sceKernelGetProcessTimeWide()-at;
 token_host_join_reaped(waited*1000ull);
 if(!render155_job.probe||render155_job.probe==3){
  render155_stats.producer_gap_us+=at-render155_job.published;
  uint64_t end=at<render155_job.finished?at:render155_job.finished;
  if(end>render155_job.started)render155_stats.overlap_us+=end-render155_job.started;
  unsigned i;
  for(i=0;i<render159_count;i++)if(render159_sites[i].line==line&&
    render159_sites[i].site==render155_job.site&&render159_sites[i].target==render155_job.target159&&
    !strcmp(render159_sites[i].caller,caller))break;
  if(i==render159_count&&i<64){render159_count++;render159_sites[i]=(render159_entry){.caller=caller,.line=line,.site=render155_job.site,.target=render155_job.target159};}
  if(i<64){render159_entry *s=&render159_sites[i];s->calls++;s->submitted_packets+=render155_job.submitted_packets;
   s->wait_us+=waited;s->worker_us+=render155_job.finished-render155_job.started;
   s->gap_us+=at-render155_job.published;s->dispatch_us+=render155_job.started-render155_job.published;
   if(end>render155_job.started)s->overlap_us+=end-render155_job.started;
   if(at<render155_job.started)s->before_start++;
   else if(at<render155_job.finished)s->active++;else s->completed++;
  }else render159_overflow++;
 }
 if(render155_job.probe==3)frame_path_reap(at,sceKernelGetProcessTimeWide());
 render155_stats.join_us+=waited;render155_stats.joins++;render163_join_us+=waited;
}
#define render155_join() render155_join_at(__func__,__LINE__)
static uint32_t render155_pc(void){return render155_consumer?render155_job.pc:psp_cpu.pc;}
static int render155_entry(SceSize bytes,void *arg){
 (void)bytes;(void)arg;render155_consumer=1;
 for(;;){
  CHECK(sceKernelWaitSema(render155_go,1,NULL));__sync_synchronize();
#if SHO_NATIVE_PRESENT_WAIT
  const unsigned present_generation=present_wait_generation;
#endif
#ifdef SHO_TOKEN_HOST_WAIT
  const unsigned generation=render_generation;
#endif
  uint64_t at=sceKernelGetProcessTimeWide();int cpu=sceKernelGetCpuId();
  render155_job.started=at;
  if(cpu>=0&&cpu<3)render155_stats.cores|=1u<<cpu;
  if(render155_job.probe==3){if(!render155_job.task)game_fatal("render155 early task missing",0);render155_job.task();}
  else if(render155_job.probe){render155_stats.probe_seen++;if(render155_job.probe==2)render155_stats.probe_errors=renderer_packet_selftest();}
  else{end_scene_site(render155_job.site);render155_stats.jobs++;render155_stats.submitted_packets+=render155_job.submitted_packets;}
  render155_job.finished=sceKernelGetProcessTimeWide();render155_stats.worker_us+=render155_job.finished-at;
  __sync_synchronize();CHECK(sceKernelSignalSema(render155_done,1));
#if SHO_NATIVE_PRESENT_WAIT
  atomic_store_explicit(&present_wait_completed,present_generation,memory_order_release);
  psp_sched_external_notify();
#endif
#ifdef SHO_TOKEN_HOST_WAIT
  token_host_complete(&render_completion,generation);
#endif
 }
 return 0;
}
static void render155_publish(int site,unsigned count,int probe){
 render155_join();if(!probe)render157_detach();render155_job.site=site;render155_job.pc=psp_cpu.pc;
 render155_job.target159=probe?0:render157_job_target();
 render155_job.submitted_packets=count;render155_job.probe=probe;
 if(probe!=3)render155_job.task=NULL;
 render155_job.published=sceKernelGetProcessTimeWide();render155_job.started=render155_job.finished=0;
#if SHO_NATIVE_PRESENT_WAIT
 if(!++present_wait_generation)game_fatal("native presentation generation overflow",0);
#endif
#ifdef SHO_TOKEN_HOST_WAIT
 render_generation=token_host_submit(&render_completion);
#endif
 render155_pending=1;__sync_synchronize();CHECK(sceKernelSignalSema(render155_go,1));
}
static void render155_init(void){
 /* Share CPU1/2 with bounded geometry/audio workers. No fourth user core,
    no busy polling, no guest-token changes. GXM context is exclusively
    handed back on join; it is never accessed concurrently. */
 render155_go=sceKernelCreateSema("sho_render155_go",0,0,1,NULL);
 render155_done=sceKernelCreateSema("sho_render155_done",0,0,1,NULL);
 if(render155_go<0||render155_done<0)goto refused;
 render155_thread=sceKernelCreateThread("sho_render155",render155_entry,0x10000100,512*1024,0,
  SCE_KERNEL_CPU_MASK_USER_1|SCE_KERNEL_CPU_MASK_USER_2,NULL);
 if(render155_thread<0)goto refused;
 if(sceKernelStartThread(render155_thread,0,NULL)<0){sceKernelDeleteThread(render155_thread);render155_thread=-1;goto refused;}
 if(sho_selftests_on()){   /* boot1: the handoff probe is debug only; the worker's mask is CPU1|CPU2 by construction */
 render155_publish(0,0,1);render155_join();
 render155_publish(0,0,1);render155_join();
 if(render155_stats.probe_seen!=2||(!(render155_stats.cores&6)&&!sho_vita3k_mode()))game_fatal("render155 handoff selftest",render155_stats.probe_seen);
 }
 render155_started=1;
 fprintf(stderr,"RENDER155 READY enabled=1 lease_slots=1 cpu_banks157=2 cores=%u resolved_packets=1 immutable_arenas_until_join=1 guest_RAM_reads=0 context_exclusive=1 probe_jobs=2\n",render155_stats.cores);
 memset(&render155_stats,0,sizeof render155_stats);return;
refused:
 if(render155_go>=0)sceKernelDeleteSema(render155_go);
 if(render155_done>=0)sceKernelDeleteSema(render155_done);
 render155_go=render155_done=-1;
 fprintf(stderr,"RENDER155 READY enabled=0 reason=worker_start_refused serial_fallback=1\n");
}
static void render155_report(uint64_t frame){
 render155_join();
 token_host_report((unsigned long long)frame);
 fprintf(stderr,"PERF RENDER155 frame=%llu jobs=%llu packets=%llu worker_ms=%.3f join_ms=%.3f joins=%llu empty=%llu fallback=%llu coalesced=%llu cores=%u enabled=%d lease_slots=1 worker_wall_not_guest_phase=1 transitions=%llu cpu_banks157=2 append_only_GPU157=1 frontend_overlap156=1 producer_gap_ms=%.3f overlap_ms=%.3f\n",
  (unsigned long long)frame,(unsigned long long)render155_stats.jobs,(unsigned long long)render155_stats.submitted_packets,
  render155_stats.worker_us/1000.,render155_stats.join_us/1000.,(unsigned long long)render155_stats.joins,
  (unsigned long long)render155_stats.empty,(unsigned long long)render155_stats.fallback,(unsigned long long)render155_stats.coalesced,render155_stats.cores,render155_started,(unsigned long long)render155_stats.transitions,render155_stats.producer_gap_us/1000.,render155_stats.overlap_us/1000.);
 for(unsigned i=0;i<render159_count;i++){const render159_entry *s=&render159_sites[i];
  fprintf(stderr,"PERF JOIN159 frame=%llu caller=%s line=%d publish_site=%d target=%08X calls=%llu packets=%llu wait_ms=%.3f worker_ms=%.3f producer_gap_ms=%.3f dispatch_ms=%.3f overlap_ms=%.3f before_start=%llu active=%llu completed=%llu\n",
   (unsigned long long)frame,s->caller,s->line,s->site,s->target,(unsigned long long)s->calls,(unsigned long long)s->submitted_packets,
   s->wait_us/1000.,s->worker_us/1000.,s->gap_us/1000.,s->dispatch_us/1000.,s->overlap_us/1000.,
   (unsigned long long)s->before_start,(unsigned long long)s->active,(unsigned long long)s->completed);
 }
 if(render159_overflow)fprintf(stderr,"PERF JOIN159_OVERFLOW frame=%llu calls=%llu\n",(unsigned long long)frame,(unsigned long long)render159_overflow);
 memset(render159_sites,0,sizeof render159_sites);render159_count=0;render159_overflow=0;
 memset(&render155_stats,0,sizeof render155_stats);
}
