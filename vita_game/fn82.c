/* FN82/84 inclusive timing. Default: sample 1/8 outer calls; N3 FULL: 1/1.
 * Native replacements stay active, recursion counts once per subtree, and
 * reporting waits for a game-frame boundary with no open scopes. Historical
 * inclusive-minus-own-HLE is retained; P229 can preempt outside HLE, so N3
 * also records the actual owning thread's exclusive guest-phase clock. */
#ifndef SHO_FN82_HOST_TEST
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
int sceKernelGetThreadId(void);
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fn82.h"
#include "wall44.h"
#if defined(SHO_FN82_COARSE) && !defined(SHO_FN82_HOST_TEST)
#include <psprecomp/mem.h>
#endif

sho82_slot sho82[SHO82_SLOTS];
static struct { int tid; unsigned depth; uint64_t hle_us; uint64_t calls; } threads84[16];
static unsigned scopes82,report82_pending,native82_depth[16];
static unsigned depth82[16][SHO82_SLOTS];
static uint64_t outer82_calls[SHO82_SLOTS];
static uint64_t frames82,game_frames82,clock82_errors,thread82_overflow;
static uint64_t report82_begin;static int report82_initialized;
static uint64_t report82_guest_begin;
static uint64_t guest82_us[SHO82_SLOTS],guest82_samples[SHO82_SLOTS];
static const char *const native82_names[]={"ngu_draw_array","ngu_capture_texture","ngu_expand","ngu_frame_publish_root","ngu_recording_union"};
static const char *native_name(unsigned slot){
 return slot>=64&&slot<69?native82_names[slot-64]:slot==86?"ngu_vcache_get":NULL;
}
#ifndef SHO_FN82_AB
#define SHO_FN82_AB 0
#endif
static int timers82_enabled=1,force82_report;
/* REA 0886490C: lit particle rendering searches this list for active +EE.
 * Read-only provenance, never a new rendering/visibility/skip condition. */
static int active_light_state(void){
#if defined(SHO_FN82_COARSE) && !defined(SHO_FN82_HOST_TEST)
 if(!psp_mem_ptr(0x089EE8F4u,4))return -1;
 uint32_t node=psp_read32(0x089EE8F4u);
 for(unsigned n=0;node&&n<16;n++){
  if(!psp_mem_ptr(node,0xef))return -1;
  if(psp_read8(node+0xee))return 1;
  node=psp_read32(node+0xe8);
 }
 return node?-1:0;
#else
 return -1;
#endif
}
static int iteration_light_begin=-1;
/* Bounded per-iteration storage; no allocation, payload inspection or I/O in
 * a timed subtree. Export only at the existing closed-frame report. */
enum {ITERATION_CAPACITY=64};
typedef struct {
 uint64_t seq,begin,end,guest,report_us;unsigned valid,step_calls,timers_enabled;
 float substeps,raw_dt,scaled_dt,simulation_dt;
 int light_begin,light_end;
 uint64_t tree[SHO82_SLOTS][4]; /* calls, inclusive, own HLE, own guest */
} iteration_profile;
static iteration_profile iterations[ITERATION_CAPACITY];
static unsigned iteration_count;static uint64_t iteration_dropped,iteration_seq;
static uint64_t iteration_begin,iteration_guest_begin,iteration_report_us;
static uint64_t iteration_previous[SHO82_SLOTS][4];
static unsigned iteration_open,iteration_step_calls;
static float iteration_substeps,iteration_raw_dt,iteration_scaled_dt,iteration_simulation_dt;
enum {VBLANK_TRACE_CAPACITY=128};
typedef struct {sho82_vblank_scope begin;uint64_t end,guest_after,end_iteration;unsigned valid;} vblank_row;
static vblank_row vblank_rows[VBLANK_TRACE_CAPACITY];
static unsigned vblank_count;static uint64_t vblank_started,vblank_completed,vblank_dropped;

sho82_vblank_scope sho82_vblank_enter(uint32_t pc,uint64_t target,uint64_t guest_before){
 if(SHO_FN82_AB&&!timers82_enabled)return (sho82_vblank_scope){.valid=-1};
 sho82_guest_clock clock=wall44_fn82_clock();
 return (sho82_vblank_scope){.begin=clock.wall,.target=target,.guest_before=guest_before,.id=++vblank_started,
  .iteration=iteration_seq,.pc=pc,.uid=clock.uid,.slot=clock.slot,.valid=clock.valid};
}
void sho82_vblank_leave(const sho82_vblank_scope *q,uint64_t guest_after){
 if(q->valid<0)return;
 sho82_guest_clock clock=wall44_fn82_clock();vblank_completed++;
 if(vblank_count==VBLANK_TRACE_CAPACITY){vblank_dropped++;return;}
 vblank_rows[vblank_count++]=(vblank_row){.begin=*q,.end=clock.wall,.guest_after=guest_after,.end_iteration=iteration_seq,
  .valid=q->valid&&clock.valid&&q->uid==clock.uid&&q->slot==clock.slot&&clock.wall>=q->begin};
}
static void vblank_report(void){
 for(unsigned i=0;i<vblank_count;i++){
  const vblank_row *r=&vblank_rows[i];const sho82_vblank_scope *q=&r->begin;
  fprintf(stderr,"PERF FN82_VBLANK id=%llu pc=%08X uid=%08X slot=%d begin_us=%llu end_us=%llu elapsed_us=%llu target_guest_us=%llu before_guest_us=%llu after_guest_us=%llu begin_iteration=%llu end_iteration=%llu valid=%u\n",
   (unsigned long long)q->id,q->pc,q->uid,q->slot,(unsigned long long)q->begin,(unsigned long long)r->end,
   (unsigned long long)(r->end-q->begin),(unsigned long long)q->target,(unsigned long long)q->guest_before,
   (unsigned long long)r->guest_after,(unsigned long long)q->iteration,(unsigned long long)r->end_iteration,r->valid);
 }
 fprintf(stderr,"PERF FN82_VBLANK_BUFFER rows=%u started=%llu completed=%llu dropped=%llu capacity=%u clock_mutation=0 extra_waits=0\n",
  vblank_count,(unsigned long long)vblank_started,(unsigned long long)vblank_completed,(unsigned long long)vblank_dropped,VBLANK_TRACE_CAPACITY);
 vblank_count=0;
}
#ifndef SHO_FN82_FULL
#define SHO_FN82_FULL 0
#endif

static int thread84(int tid){
    for(unsigned i=0;i<16;i++){
        if(threads84[i].tid==tid)return (int)i;
        if(!threads84[i].tid){threads84[i].tid=tid;return (int)i;}
    }
    thread82_overflow++;return -1;
}
uint64_t sho84_thread_hle(int *slot){
    *slot=thread84(sceKernelGetThreadId());
    return *slot<0?0:threads84[*slot].hle_us;
}
uint64_t sho84_thread_hle_at(int slot){return slot<0?0:threads84[slot].hle_us;}
/* Returns 0 (untracked), 1 (nested) or the entry time, plus 1<<63 never. */
uint64_t sho83_hle_enter(void){
    if(SHO_FN82_AB&&!timers82_enabled)return 0;
    const int i=thread84(sceKernelGetThreadId());if(i<0)return 0;
    threads84[i].calls++;
    return threads84[i].depth++?((uint64_t)i<<56|1):((uint64_t)i<<56|(sceKernelGetProcessTimeWide()+2));
}
void sho83_hle_leave(uint64_t *t){
    if(!*t)return;
    const unsigned i=(unsigned)(*t>>56);const uint64_t at=*t&((UINT64_C(1)<<56)-1);
    if(i>=16||!threads84[i].depth){clock82_errors++;return;}threads84[i].depth--;
    if(at>1)threads84[i].hle_us+=sceKernelGetProcessTimeWide()-(at-2);
}

static sho86_slot jalr86[48];static uint64_t jalr86_overflow;
sho86_slot *sho86_find(uint32_t target){
    for(unsigned i=0;i<48;i++){
        if(jalr86[i].target==target)return &jalr86[i];
        if(!jalr86[i].target){jalr86[i].target=target;return &jalr86[i];}
    }
    jalr86_overflow++;return 0;
}
static void report86(double wall_ms){
    fprintf(stderr,"PERF JALR86 wall_ms=%.3f",wall_ms);
    for(unsigned i=0;i<48&&jalr86[i].target;i++){
        sho86_slot *q=&jalr86[i];if(!q->calls)continue;
        fprintf(stderr," %08X=%llu/%.3f",(unsigned)q->target,(unsigned long long)q->calls,q->sampled?(double)q->us*q->calls/q->sampled/1e3:0);
        q->calls=q->sampled=q->us=0;
    }
    fprintf(stderr," overflow=%llu fields=target=calls/est_inclusive_ms sites=frame_sync\n",(unsigned long long)jalr86_overflow);
}
sho82_scope sho82_enter(unsigned slot,uint32_t address){
 sho82_scope q={.slot=slot,.thread=-1};
 if(SHO_FN82_AB&&!timers82_enabled){q.slot=SHO82_SLOTS;return q;}
 if(slot>=SHO82_SLOTS){clock82_errors++;return q;}
 if(!report82_initialized){
  report82_begin=sceKernelGetProcessTimeWide();report82_initialized=1;
#ifdef SHO_FN82_BUILD
  report82_guest_begin=wall44_fn82_clock().all_guest;
#endif
 }
 sho82_slot *s=&sho82[slot];s->address=address;
 s->calls++;scopes82++;
 q.hle=sho84_thread_hle(&q.thread);
 if(q.thread>=0){
  if(!depth82[q.thread][slot]++){
   q.sampled=SHO_FN82_FULL||!(outer82_calls[slot]&7u);outer82_calls[slot]++;
  }
 }
 if(q.sampled){
  q.at=sceKernelGetProcessTimeWide();
#ifdef SHO_FN82_BUILD
  q.clock=wall44_fn82_clock();
#endif
 }
 if((slot>=64&&slot<68)||slot==86){
  if(q.thread<0)q.thread=thread84(sceKernelGetThreadId());
  if(q.thread>=0&&native82_depth[q.thread]++==0){
   q.native_outer=1;sho82[68].calls++;
   /* N3 uses full sampling for union and its constituents alike. */
  }
 }
 return q;
}
void sho82_leave(sho82_scope *q){
 if(q->slot>=SHO82_SLOTS)return;
 uint64_t end=sceKernelGetProcessTimeWide();sho82_slot *s=&sho82[q->slot];
 if(q->sampled){
  uint64_t hle=sho84_thread_hle_at(q->thread);
  if(end<q->at||hle<q->hle)clock82_errors++;
  else{
   s->us+=end-q->at;s->hle_us+=hle-q->hle;s->sampled++;
   if(q->native_outer){sho82[68].us+=end-q->at;sho82[68].hle_us+=hle-q->hle;sho82[68].sampled++;}
#ifdef SHO_FN82_BUILD
   sho82_guest_clock e=wall44_fn82_clock();
   if(q->clock.valid&&e.valid&&q->clock.slot==e.slot&&q->clock.uid==e.uid&&e.guest>=q->clock.guest){
    guest82_us[q->slot]+=e.guest-q->clock.guest;guest82_samples[q->slot]++;
    if(q->native_outer){guest82_us[68]+=e.guest-q->clock.guest;guest82_samples[68]++;}
   }else if(q->clock.valid)clock82_errors++;
#endif
  }
 }
 if(((q->slot>=64&&q->slot<68)||q->slot==86)&&q->thread>=0){if(native82_depth[q->thread])native82_depth[q->thread]--;else clock82_errors++;}
 if(q->thread>=0){if(depth82[q->thread][q->slot])depth82[q->thread][q->slot]--;else clock82_errors++;}
 if(scopes82)scopes82--;else clock82_errors++;
 if(s->address==0x08881794u)frames82++;
}
void sho82_game_frame(void){
 /* 08881794 is dispatched three times per game iteration in the historic
  * census. Use the SAME 088DBFCC boundary as that census, never divide by
  * presentation calls or by event-dispatch calls. Report before the next
  * iteration, and only after every timed scope returned. */
 uint64_t now=sceKernelGetProcessTimeWide();
#ifdef SHO_FN82_BUILD
 sho82_guest_clock clock=wall44_fn82_clock();
 if(iteration_open&&SHO_FN82_FULL){
  iteration_profile *row=iteration_count<ITERATION_CAPACITY?&iterations[iteration_count++]:0;
  if(!row)iteration_dropped++;
  else{
   *row=(iteration_profile){.seq=iteration_seq,.begin=iteration_begin,.end=now,
    .guest=clock.all_guest-iteration_guest_begin,.report_us=iteration_report_us,
    .valid=scopes82==0,.step_calls=iteration_step_calls,.timers_enabled=timers82_enabled,
    .substeps=iteration_substeps,.raw_dt=iteration_raw_dt,.scaled_dt=iteration_scaled_dt,.simulation_dt=iteration_simulation_dt,
    .light_begin=iteration_light_begin,.light_end=active_light_state()};
  }
  for(unsigned i=0;i<SHO82_SLOTS;i++){
   uint64_t current[]={sho82[i].calls,sho82[i].us,sho82[i].hle_us,guest82_us[i]};
   for(unsigned j=0;j<4;j++){
    if(row)row->tree[i][j]=current[j]-iteration_previous[i][j];
    iteration_previous[i][j]=current[j];
   }
  }
 }
#endif
 iteration_report_us=0;
 int next_timers=SHO_FN82_AB?((iteration_seq/64u)&1u)==0:1;
 if(next_timers!=timers82_enabled)force82_report=1;
 if(game_frames82){report82_pending=1;sho82_tick(now);}
 timers82_enabled=next_timers;
 game_frames82++;
 iteration_seq++;iteration_begin=now;iteration_open=1;
 iteration_light_begin=active_light_state();
 iteration_step_calls=0;iteration_substeps=iteration_raw_dt=iteration_scaled_dt=iteration_simulation_dt=0;
#ifdef SHO_FN82_BUILD
 iteration_guest_begin=clock.all_guest;
#endif
}
void sho82_frame_step(float substeps,float raw_dt,float scaled_dt,float simulation_dt){
 iteration_step_calls++;iteration_substeps=substeps;iteration_raw_dt=raw_dt;
 iteration_scaled_dt=scaled_dt;iteration_simulation_dt=simulation_dt;
}
static void iteration_report(void){
 for(unsigned n=0;n<iteration_count;n++){
  const iteration_profile *r=&iterations[n];
  fprintf(stderr,"PERF FN82_ITER seq=%llu begin_us=%llu end_us=%llu interval_us=%llu guest_phase_us=%llu report_us=%llu valid=%u step_calls=%u substeps=%.0f raw_dt=%.6f scaled_dt=%.6f simulation_dt=%.6f timers_enabled=%u block=%llu light_begin=%d light_end=%d fields=boundary_to_boundary_not_body_time\n",
   (unsigned long long)r->seq,(unsigned long long)r->begin,(unsigned long long)r->end,
   (unsigned long long)(r->end-r->begin),(unsigned long long)r->guest,(unsigned long long)r->report_us,
   r->valid,r->step_calls,r->substeps,r->raw_dt,r->scaled_dt,r->simulation_dt,r->timers_enabled,(unsigned long long)((r->seq-1)/64),r->light_begin,r->light_end);
  /* One write per tree row. Integer microseconds preserve small subtrees. */
  char line[8192];size_t used=(size_t)snprintf(line,sizeof line,"PERF FN82_ITER_TREE seq=%llu",(unsigned long long)r->seq);
  for(unsigned i=0;i<SHO82_SLOTS;i++)if(r->tree[i][0]){
   char name[16];snprintf(name,sizeof name,"%08X",(unsigned)sho82[i].address);
   const char *label=native_name(i)?native_name(i):name;
   int written=snprintf(line+used,sizeof line-used," %s=%llu/%llu/%llu/%llu",label,
    (unsigned long long)r->tree[i][0],(unsigned long long)r->tree[i][1],
    (unsigned long long)r->tree[i][2],(unsigned long long)r->tree[i][3]);
   if(written<0||(size_t)written>=sizeof line-used){clock82_errors++;break;}used+=(size_t)written;
  }
  fprintf(stderr,"%s fields=calls/inclusive_us/own_HLE_us/own_guest_phase_us\n",line);
 }
 fprintf(stderr,"PERF FN82_ITER_BUFFER rows=%u dropped=%llu capacity=%u\n",iteration_count,(unsigned long long)iteration_dropped,ITERATION_CAPACITY);
 iteration_count=0;
}
void sho82_tick(uint64_t now){
    static uint64_t last_hle[16],last_calls[16];
    const uint64_t last=report82_begin;
    if(!report82_initialized||(now-last<1000000u&&!force82_report)||scopes82||!report82_pending)return;
    WALL44_SCOPE(W44_REPORT,0);
    fprintf(stderr,"PERF FN84 wall_ms=%.3f frames=%llu driver_calls=%llu start_us=%llu end_us=%llu",(now-last)/1e3,
      (unsigned long long)game_frames82,(unsigned long long)frames82,(unsigned long long)last,(unsigned long long)now);
    for(unsigned i=0;i<SHO82_SLOTS;i++){
        if(native_name(i))continue;
        sho82_slot *s=&sho82[i];
        if(!s->calls)continue;
        const double k=s->sampled?(double)outer82_calls[i]/s->sampled/1e3:0;
        fprintf(stderr," %08X=%llu/%.3f/%.3f",(unsigned)s->address,(unsigned long long)s->calls,s->us*k,s->hle_us*k);
    }
    fprintf(stderr," fields=calls/est_inclusive_ms/est_own_thread_HLE_ms sample=1/%u closed_scopes=1 recursion_counted_once=1 timers_enabled=%d diagnostic_AB=%d\n",SHO_FN82_FULL?1u:8u,timers82_enabled,SHO_FN82_AB);
    fprintf(stderr,"PERF FN82_COUNTS frames=%llu",(unsigned long long)game_frames82);
    for(unsigned i=0;i<SHO82_SLOTS;i++)if(!native_name(i)&&sho82[i].calls)fprintf(stderr," %08X=%llu/%llu/%llu",(unsigned)sho82[i].address,
      (unsigned long long)sho82[i].calls,(unsigned long long)outer82_calls[i],(unsigned long long)sho82[i].sampled);
    fprintf(stderr," fields=all_calls/outer_calls/timed_outer_calls\n");
#ifdef SHO_FN82_BUILD
    {sho82_guest_clock all=wall44_fn82_clock();
     fprintf(stderr,"PERF FN82_WHOLE frames=%llu guest_phase_ms=%.6f phase_clock_valid=%u whole_frame_boundary=088DBFCC CPU_cycles=0\n",
       (unsigned long long)game_frames82,(all.all_guest>=report82_guest_begin?all.all_guest-report82_guest_begin:0)/1000.0,
       all.all_guest>=report82_guest_begin);
     report82_guest_begin=all.all_guest;}
#endif
    fprintf(stderr,"PERF FN82_TOKEN frames=%llu",(unsigned long long)game_frames82);
    for(unsigned i=0;i<SHO82_SLOTS;i++)if(!native_name(i)&&guest82_samples[i])fprintf(stderr," %08X=%llu/%.3f",(unsigned)sho82[i].address,
      (unsigned long long)guest82_samples[i],guest82_us[i]/1000.0);
    fprintf(stderr," fields=samples/sum_own_guest_phase_ms other_threads_excluded=1 CPU_cycles=0\n");
    for(unsigned i=0;i<SHO82_SLOTS;i++)if(native_name(i)&&sho82[i].calls){
      sho82_slot *s=&sho82[i];double k=s->sampled?(double)(i==68?s->calls:outer82_calls[i])/s->sampled/1000.0:0;
      fprintf(stderr,"PERF FN82_NATIVE name=%s frames=%llu calls=%llu samples=%llu inclusive_ms=%.6f own_thread_HLE_ms=%.6f own_guest_phase_ms=%.6f guest_samples=%llu union=%u\n",
       native_name(i),(unsigned long long)game_frames82,(unsigned long long)s->calls,(unsigned long long)s->sampled,
       s->us*k,s->hle_us*k,guest82_us[i]/1000.0,(unsigned long long)guest82_samples[i],i==68);
    }
    iteration_report();
    vblank_report();
    fprintf(stderr,"PERF FN82_INTEGRITY frames=%llu active=%u clock_errors=%llu thread_overflow=%llu sample=1/%u reset_only_after_frame_and_closed_scopes=1\n",
      (unsigned long long)game_frames82,scopes82,(unsigned long long)clock82_errors,(unsigned long long)thread82_overflow,SHO_FN82_FULL?1u:8u);
    memset(guest82_us,0,sizeof guest82_us);memset(guest82_samples,0,sizeof guest82_samples);
    for(unsigned i=0;i<SHO82_SLOTS;i++)sho82[i].calls=sho82[i].sampled=sho82[i].us=sho82[i].hle_us=0;
    memset(outer82_calls,0,sizeof outer82_calls);
    memset(iteration_previous,0,sizeof iteration_previous);
    fprintf(stderr,"PERF HLE84 wall_ms=%.3f",(now-last)/1e3);
    for(unsigned i=0;i<16&&threads84[i].tid;i++){
        fprintf(stderr," %08X=%llu/%.3f",(unsigned)threads84[i].tid,(unsigned long long)(threads84[i].calls-last_calls[i]),(threads84[i].hle_us-last_hle[i])/1e3);
        last_hle[i]=threads84[i].hle_us;last_calls[i]=threads84[i].calls;
    }
    fprintf(stderr," fields=host_thread=HLE_calls/HLE_wall_ms\n");
    report86((now-last)/1e3);
    report82_begin=now;frames82=game_frames82=0;report82_pending=0;
    force82_report=0;
    iteration_report_us=sceKernelGetProcessTimeWide()-now;
    fprintf(stderr,"PERF FN82_REPORT emit_us=%llu own_guest_phase=0\n",(unsigned long long)iteration_report_us);
}
