/* Full call counts and nested wall time, not sampled CPU cycles. The owner
 * alone updates its table. A release/acquire SPSC mailbox transfers snapshots
 * to the existing profiler; no renderer printf, allocation, wait or fence.
 * A full mailbox COALESCES the live totals; it never discards a function. */
#include "frame_diag.h"
#if SHO_FRAME_DIAG
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <string.h>
#define DIAG_FUNCTIONS 1024
#define DIAG_THREADS 32
#define DIAG_BANKS 2
#define DIAG_DEPTH 96
typedef struct {uint64_t calls,inclusive,self,maximum;uint32_t hist[8];} diag_stat;
typedef struct {
 diag_stat stats[DIAG_FUNCTIONS];
 uint64_t begin,end,ticket_first,ticket_last,display,overhead,coalesced,transfer_us,root_us,root_calls;
 uint64_t raw_begin,raw_end,info_us;unsigned depth_overflow,queries,query_fail;
} diag_window;
typedef struct {
 _Atomic unsigned head,tail;int tid;unsigned depth,depth_overflow;
 uint64_t children[DIAG_DEPTH];
 diag_window live,banks[DIAG_BANKS];
} diag_thread;
static diag_thread threads[DIAG_THREADS];
static _Atomic(frame_diag_site *) sites[DIAG_FUNCTIONS];
static _Atomic unsigned next_thread,next_function,thread_overflow,function_overflow;
static _Atomic unsigned calibrated_scope_ns;
static _Thread_local diag_thread *local;
static _Thread_local int untracked;
static uint64_t clock_now(void){return sceKernelGetProcessTimeWide();}
static unsigned site_id(frame_diag_site *site){
 unsigned id=atomic_load_explicit(&site->id,memory_order_acquire);
 if(id)return id;
 /* Bounded lock-free registration. A sampler can preempt a worker on the
  * same core; a shared spin lock here would allow priority inversion. Two
  * threads registering the SAME descriptor always converge to one slot. */
 unsigned start=(unsigned)(((uintptr_t)site>>3)*2654435761u)&(DIAG_FUNCTIONS-1);
 for(unsigned step=0;step<DIAG_FUNCTIONS;step++){
  unsigned n=(start+step)&(DIAG_FUNCTIONS-1);
  frame_diag_site *known=atomic_load_explicit(&sites[n],memory_order_acquire);
  if(!known){frame_diag_site *empty=NULL;
   if(atomic_compare_exchange_strong_explicit(&sites[n],&empty,site,memory_order_acq_rel,memory_order_acquire)){
    known=site;atomic_fetch_add_explicit(&next_function,1,memory_order_relaxed);
   }else known=empty;
  }
  if(known==site){id=n+1;atomic_store_explicit(&site->id,id,memory_order_release);return id;}
 }
 atomic_fetch_add(&function_overflow,1);atomic_store(&site->id,UINT32_MAX);return UINT32_MAX;
}
static diag_thread *current(void){
 if(local||untracked)return local;
 unsigned i=atomic_fetch_add(&next_thread,1);
 if(i>=DIAG_THREADS){untracked=1;atomic_fetch_add(&thread_overflow,1);return NULL;}
 local=&threads[i];local->tid=sceKernelGetThreadId();local->live.begin=clock_now();return local;
}
static uint64_t thread_raw(diag_thread *t){
 SceKernelThreadInfo info={.size=sizeof info};uint64_t at=clock_now();
 int rc=sceKernelGetThreadInfo(t->tid,&info);
 t->live.info_us+=clock_now()-at;t->live.queries++;
 if(rc<0){t->live.query_fail++;return 0;}return info.runClocks;
}
frame_diag_scope frame_diag_enter(frame_diag_site *site){
 diag_thread *t=current();unsigned id=site_id(site);
 frame_diag_scope s={.thread=t,.id=id};
 if(!t||id==UINT32_MAX)return s;
 if(t->depth>=DIAG_DEPTH){t->depth_overflow++;t->live.depth_overflow++;return s;}
 if(!t->live.queries)t->live.raw_begin=thread_raw(t);
 t->children[t->depth++]=0;s.active=1;s.at=s.entered=clock_now();return s;
}
void frame_diag_boundary(void){
 diag_thread *t=local;if(!t||t->depth||!t->live.root_calls)return;
 uint64_t now=clock_now();if(now-t->live.begin<1000000u)return;
 unsigned h=atomic_load_explicit(&t->head,memory_order_relaxed);
 if(h-atomic_load_explicit(&t->tail,memory_order_acquire)>=DIAG_BANKS){t->live.coalesced++;return;}
 t->live.raw_end=thread_raw(t);t->live.end=clock_now();
 uint64_t calls=0;for(unsigned i=0;i<DIAG_FUNCTIONS;i++)calls+=t->live.stats[i].calls;
 t->live.overhead=calls*atomic_load_explicit(&calibrated_scope_ns,memory_order_relaxed)/1000u;
 t->banks[h%DIAG_BANKS]=t->live;
 memset(&t->live,0,sizeof t->live);t->live.begin=clock_now();
 t->banks[h%DIAG_BANKS].transfer_us=clock_now()-now;
 atomic_store_explicit(&t->head,h+1,memory_order_release);
}
void frame_diag_leave(frame_diag_scope *s){
 if(!s->active)return;
 uint64_t end=clock_now();diag_thread *t=s->thread;
 uint64_t inclusive=end-s->at,child=t->children[--t->depth];
 diag_stat *q=&t->live.stats[s->id-1];q->calls++;q->inclusive+=inclusive;
 q->self+=inclusive>=child?inclusive-child:0;
 if(inclusive>q->maximum)q->maximum=inclusive;
 unsigned b=0;uint64_t limit=4;while(b<7&&inclusive>=limit){b++;limit*=4;}q->hist[b]++;
 if(t->depth)t->children[t->depth-1]+=inclusive;
 /* Snapshots only at an unwound root, never halfway through a live scope. */
 else {t->live.root_us+=inclusive;t->live.root_calls++;frame_diag_boundary();}
}
void frame_diag_job(uint64_t ticket,uint64_t display){
 diag_thread *t=current();if(!t)return;
 if(!t->live.ticket_first)t->live.ticket_first=ticket;
 t->live.ticket_last=ticket;t->live.display=display;
}
void frame_diag_calibrate(void){
 static frame_diag_site empty={"diagnostic_empty_scope",0};
 frame_diag_scope warm=frame_diag_enter(&empty);frame_diag_leave(&warm);
 uint64_t at=clock_now();
 for(unsigned i=0;i<256;i++){frame_diag_scope s=frame_diag_enter(&empty);frame_diag_leave(&s);}
 uint64_t elapsed=clock_now()-at;
 unsigned ns=(unsigned)(elapsed*1000/256);atomic_store(&calibrated_scope_ns,ns);
 fprintf(stderr,"PERF FUNCTION_CALIBRATION scopes=256 wall_us=%llu scope_mean_ns=%llu static_bytes=%u clock_reads_per_scope=2 root_boundary_clock_extra=1 allocation_per_call=0 native_statistical_sampling=0 estimate_not_full_perturbation=1\n",(unsigned long long)elapsed,(unsigned long long)ns,(unsigned)sizeof threads);
}
void frame_diag_poll(uint64_t now){
 frame_diag_boundary();
 static uint64_t last;static unsigned turn;unsigned n=atomic_load_explicit(&next_thread,memory_order_acquire);
 if(n>DIAG_THREADS)n=DIAG_THREADS;
 /* One bounded snapshot per sampler turn. GPU notifications are polled first. */
 for(unsigned k=0;k<n;k++){
  diag_thread *t=&threads[(turn+k)%n];unsigned r=atomic_load_explicit(&t->tail,memory_order_relaxed);
  if(r==atomic_load_explicit(&t->head,memory_order_acquire))continue;
  const diag_window *w=&t->banks[r%DIAG_BANKS];uint64_t at=clock_now();
  unsigned nf=DIAG_FUNCTIONS,rows=0;uint64_t calls=0,self=0;
  for(unsigned i=0;i<nf;i++)if(w->stats[i].calls){rows++;calls+=w->stats[i].calls;self+=w->stats[i].self;}
  fprintf(stderr,"PERF FUNCTION_EXPECT tid=%08X sequence=%u rows=%u calls=%llu self_us=%llu\n",(unsigned)t->tid,r,rows,(unsigned long long)calls,(unsigned long long)self);
  fprintf(stderr,"PERF FUNCTION_OVERHEAD tid=%08X sequence=%u estimated_us=%llu calibration_scope_ns=%u clock_reads_per_scope=2 root_boundary_clock_extra=1 measured_direct=0 book_keeping_nested_in_parent=1\n",(unsigned)t->tid,r,(unsigned long long)w->overhead,atomic_load(&calibrated_scope_ns));
  fprintf(stderr,"PERF FUNCTION_WINDOW tid=%08X sequence=%u begin_us=%llu end_us=%llu ticket_first=%llu ticket_last=%llu display=%llu instrumentation_estimate_us=%llu coalesced=%llu depth_overflow=%u raw_begin=%llu raw_end=%llu info_us=%llu queries=%u query_fail=%u transfer_us=%llu root_us=%llu root_calls=%llu wall_not_CPU_cycles=1 raw_units=1\n",
   (unsigned)t->tid,r,(unsigned long long)w->begin,(unsigned long long)w->end,(unsigned long long)w->ticket_first,(unsigned long long)w->ticket_last,(unsigned long long)w->display,(unsigned long long)w->overhead,(unsigned long long)w->coalesced,w->depth_overflow,(unsigned long long)w->raw_begin,(unsigned long long)w->raw_end,(unsigned long long)w->info_us,w->queries,w->query_fail,(unsigned long long)w->transfer_us,(unsigned long long)w->root_us,(unsigned long long)w->root_calls);
  for(unsigned i=0;i<nf;i++){const diag_stat *s=&w->stats[i];if(!s->calls)continue;
   frame_diag_site *site=atomic_load_explicit(&sites[i],memory_order_acquire);
   fprintf(stderr,"PERF FUNCTION tid=%08X sequence=%u name=%s calls=%llu inclusive_us=%llu self_us=%llu max_us=%llu histogram=%u,%u,%u,%u,%u,%u,%u,%u\n",(unsigned)t->tid,r,site->name,(unsigned long long)s->calls,(unsigned long long)s->inclusive,(unsigned long long)s->self,(unsigned long long)s->maximum,s->hist[0],s->hist[1],s->hist[2],s->hist[3],s->hist[4],s->hist[5],s->hist[6],s->hist[7]);
  }
  atomic_store_explicit(&t->tail,r+1,memory_order_release);turn=(turn+k+1)%n;
  fprintf(stderr,"PERF FUNCTION_EMIT tid=%08X sequence=%u wall_us=%llu\n",(unsigned)t->tid,r,(unsigned long long)(clock_now()-at));break;
 }
 if(now-last>=1000000u){
  fprintf(stderr,"PERF FUNCTION_HEALTH threads=%u functions=%u thread_overflow=%u function_overflow=%u retained_live_windows=1 histogram_upper_exclusive_us=4,16,64,256,1024,4096,16384,inf\n",n,atomic_load(&next_function),atomic_load(&thread_overflow),atomic_load(&function_overflow));last=now;
 }
}
#endif
