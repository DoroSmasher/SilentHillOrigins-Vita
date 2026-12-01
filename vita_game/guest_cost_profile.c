/* Guest-only root attribution. One selected outer callback per iteration:
 * exactly two sample clock reads, no child clocks, no renderer instrumentation.
 * Values include children and exclude other token owners / HLE phases. */
#include "guest_cost_profile.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
typedef struct {uint32_t target;unsigned kind;uint64_t calls,samples,us;} guest_cost_stat;
static guest_cost_stat stats[GUEST_COST_CAPACITY];
static const char *const names[]={"running_tick_handler","render_message_handler","frame_hierarchy","matrix_product","model_driver"};
uint32_t guest_cost_owner_uid;
unsigned guest_cost_enabled;
static uint32_t tick_message,render_message;
static uint64_t iteration,begin_us,begin_guest,serial[GUEST_COST_KINDS];
static unsigned depth[GUEST_COST_KINDS],seen[GUEST_COST_KINDS],previous[GUEST_COST_KINDS];
static unsigned selected_kind,selected_ordinal,selected_done,live,reads,max_reads,errors,overflow,timers;
static uint64_t block_samples,block_us;
static struct {uint64_t iteration,end,us;uint32_t target;unsigned kind;} samples[64];
static unsigned sample_count;
static unsigned slot_for(unsigned kind,uint32_t target){
 unsigned slot=((target>>2)*2654435761u+kind*2246822519u)&(GUEST_COST_CAPACITY-1);
 for(unsigned n=0;n<GUEST_COST_CAPACITY;n++,slot=(slot+1)&(GUEST_COST_CAPACITY-1)){
  if(!stats[slot].target){stats[slot].target=target;stats[slot].kind=kind;return slot;}
  if(stats[slot].target==target&&stats[slot].kind==kind)return slot;
 }
 overflow++;return GUEST_COST_CAPACITY;
}
guest_cost_scope guest_cost_enter(unsigned kind,uint32_t target,uint32_t message){
 if(kind==GUEST_COST_KINDS){
  if(message&&message==tick_message)kind=GUEST_COST_TICK;
  else if(message&&message==render_message)kind=GUEST_COST_RENDER;
  else return (guest_cost_scope){0};
 }
 if(kind>=GUEST_COST_KINDS||!target)return (guest_cost_scope){0};
 guest_cost_scope scope={.kind=kind,.tracked=1};
 if(depth[kind]++)return scope;
 const unsigned ordinal=seen[kind]++,slot=slot_for(kind,target);
 if(slot==GUEST_COST_CAPACITY)return scope;
 stats[slot].calls++;
 if(live||selected_done||kind!=selected_kind||ordinal!=selected_ordinal)return scope;
 selected_done=1;
 sho82_guest_clock clock=wall44_fn82_clock();reads++;
 if(!clock.valid||clock.uid!=guest_cost_owner_uid){errors++;return scope;}
 scope.begin=clock.guest;scope.owner=clock.slot;scope.uid=clock.uid;scope.slot=slot;scope.sampled=1;live=1;
 return scope;
}
void guest_cost_leave(guest_cost_scope *scope){
 if(!scope->tracked)return;
 if(!depth[scope->kind]){errors++;return;}
 depth[scope->kind]--;
 if(!scope->sampled)return;
 sho82_guest_clock clock=wall44_fn82_clock();reads++;live=0;
 if(!clock.valid||clock.uid!=scope->uid||clock.slot!=scope->owner||clock.guest<scope->begin){errors++;return;}
 guest_cost_stat *q=&stats[scope->slot];q->samples++;q->us+=clock.guest-scope->begin;
 block_samples++;block_us+=clock.guest-scope->begin;
 if(sample_count<64){
  samples[sample_count].iteration=iteration-1;samples[sample_count].end=clock.wall;
  samples[sample_count].us=clock.guest-scope->begin;samples[sample_count].target=q->target;
  samples[sample_count++].kind=q->kind;
 }else errors++;
}
void guest_cost_iteration_begin(void){
 guest_cost_enabled=0;
 if(reads>max_reads)max_reads=reads;
 if(live){errors++;live=0;}
 for(unsigned k=0;k<GUEST_COST_KINDS;k++){
  if(depth[k]){errors++;depth[k]=0;}
  if(seen[k])previous[k]=seen[k];
 }
 if(iteration%64==0){
  const sho82_guest_clock clock=wall44_fn82_clock();
  if(iteration){
   fprintf(stderr,"PERF GUEST_COST_BLOCK block=%llu timers=%u iterations=64 begin_us=%llu end_us=%llu guest_us=%llu max_sample_reads=%u sample_read_limit=2 boundary_reads=1 errors=%u overflow=%u samples=%llu inclusive=1 clock=owner_guest_phase not_CPU_time=1\n",
    (unsigned long long)(iteration/64-1),timers,(unsigned long long)begin_us,(unsigned long long)clock.wall,
    (unsigned long long)(clock.valid&&clock.uid==guest_cost_owner_uid&&clock.guest>=begin_guest?clock.guest-begin_guest:0),
    max_reads,errors,overflow,(unsigned long long)block_samples);
   for(unsigned i=0;i<GUEST_COST_CAPACITY;i++)if(stats[i].target){guest_cost_stat *q=&stats[i];
    fprintf(stderr,"PERF GUEST_COST_FUNCTION block=%llu kind=%s target=%08X calls=%llu samples=%llu sample_inclusive_us=%llu\n",
     (unsigned long long)(iteration/64-1),names[q->kind],q->target,(unsigned long long)q->calls,(unsigned long long)q->samples,(unsigned long long)q->us);
   }
   for(unsigned i=0;i<sample_count;i++)fprintf(stderr,"PERF GUEST_COST_SAMPLE block=%llu iteration=%llu end_us=%llu kind=%s target=%08X inclusive_guest_us=%llu\n",
    (unsigned long long)(iteration/64-1),(unsigned long long)samples[i].iteration,(unsigned long long)samples[i].end,
    names[samples[i].kind],samples[i].target,(unsigned long long)samples[i].us);
  }
  memset(stats,0,sizeof stats);max_reads=errors=overflow=sample_count=0;block_samples=block_us=0;
  begin_us=clock.wall;begin_guest=clock.guest;guest_cost_owner_uid=clock.valid?clock.uid:0;
  timers=(unsigned)(iteration/64)&1;
 }
 tick_message=psp_read32(0x08D8AC88u);render_message=psp_read32(0x08D8AF98u);
 memset(seen,0,sizeof seen);reads=0;selected_done=0;
 /* Advance only on timed iterations: alternating 64-frame blocks cannot
  * lock category selection to the game's even/odd animation cadence. */
 if(timers){
  const uint64_t timed=(iteration/128)*64+iteration%64;
  selected_kind=(unsigned)(timed%GUEST_COST_KINDS);
  selected_ordinal=previous[selected_kind]?(unsigned)(serial[selected_kind]++%previous[selected_kind]):0;
  guest_cost_enabled=guest_cost_owner_uid!=0;
 }
 iteration++;
}
#ifdef SHO_GUEST_COST_TEST
guest_cost_test_state guest_cost_test_snapshot(void){
 guest_cost_test_state s={reads,max_reads,live,errors,block_samples,block_us,0,0,overflow};
 for(unsigned i=0;i<GUEST_COST_CAPACITY;i++)if(stats[i].target){s.calls+=stats[i].calls;s.entries++;}
 return s;
}
#endif
