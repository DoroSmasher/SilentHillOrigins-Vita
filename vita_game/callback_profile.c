/* Bounded N8 body sampler: one selected occurrence, <=128 clock reads/iteration.
 * No TLS, dynamic allocation or registry. Exclusions belong to the lexical
 * sampled function; descendants and other guest-token owners cannot capture it. */
#include "callback_profile.h"
#include "callback_profile_sites.h"
#include "fn82.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
_Static_assert(CALLBACK_PROFILE_SITES<=CALLBACK_PROFILE_MAX_SITES,"site capacity");
typedef struct {uint64_t calls,sampled,inclusive,self,discarded;} callback_stat;
static callback_stat stats[CALLBACK_PROFILE_SITES];
uint32_t callback_profile_owner_uid,callback_profile_child_slot;
unsigned callback_profile_enabled,callback_profile_selected;
uint32_t callback_profile_seen[CALLBACK_PROFILE_MAX_SITES],callback_profile_target_ordinal;
static uint32_t previous_seen[CALLBACK_PROFILE_MAX_SITES];
static callback_profile_scope root_scope,child_scope;
static uint64_t iteration,block_begin,errors,block_reads,discarded;
static unsigned light_mask,reads_this_iteration,max_reads,iteration_open,root_live,timers;
static uint64_t target_counts[CALLBACK_PROFILE_SITES];
static sho82_guest_clock clock_now(void){return wall44_fn82_clock();}
static sho82_guest_clock sample_clock(void){
 reads_this_iteration++;block_reads++;return clock_now();
}
static int clock_ok(callback_profile_scope *s,sho82_guest_clock c){
 return c.valid&&c.slot==s->clock_slot&&c.uid==s->uid&&c.guest>=s->segment;
}
callback_profile_scope *callback_profile_enter(unsigned slot){
 callback_profile_selected=0; /* Never start a second root this iteration. */
 if(root_live||reads_this_iteration+2>CALLBACK_PROFILE_CLOCK_LIMIT){errors++;return NULL;}
 sho82_guest_clock c=sample_clock();
 if(!c.valid||c.uid!=callback_profile_owner_uid){errors++;return NULL;}
 root_scope=(callback_profile_scope){.slot=slot,.begin=c.guest,.segment=c.guest,.valid=1,.clock_slot=c.slot,.uid=c.uid};
 callback_profile_child_slot=slot+1;root_live=1;return &root_scope;
}
callback_profile_scope *callback_profile_child(void){
 /* Reserve child entry+exit AND root exit. An incomplete sample is discarded,
  * never presented as a cheap body after silently ignoring remaining children. */
 if(reads_this_iteration+3>CALLBACK_PROFILE_CLOCK_LIMIT){
  root_scope.valid=0;callback_profile_child_slot=0;return NULL;
 }
 sho82_guest_clock c=sample_clock();
 if(!clock_ok(&root_scope,c)){errors++;root_scope.valid=0;callback_profile_child_slot=0;return NULL;}
 root_scope.self+=c.guest-root_scope.segment;callback_profile_child_slot=0;
 child_scope=root_scope;child_scope.child=1;return &child_scope;
}
void callback_profile_leave(callback_profile_scope *s){
 sho82_guest_clock c=sample_clock();
 if(s->child){
  if(!clock_ok(&root_scope,c)){errors++;root_scope.valid=0;}
  root_scope.segment=c.guest;
  if(root_scope.valid)callback_profile_child_slot=root_scope.slot+1;
  return;
 }
 callback_profile_child_slot=0;root_live=0;
 if(s->valid&&clock_ok(s,c)){
  callback_stat *q=&stats[s->slot];q->sampled++;
  q->inclusive+=c.guest-s->begin;q->self+=s->self+c.guest-s->segment;
 }else{stats[s->slot].discarded++;discarded++;}
}
static unsigned light_state(void){
#ifdef SHO_CALLBACK_PROFILE_HOST_TEST
 return 1;
#else
 const uint32_t *h=psp_mem_read_ptr(0x089ee8f4u,4);if(!h)return 4;uint32_t node=*h;
 for(unsigned i=0;node&&i<64;i++){
  const unsigned char *p=psp_mem_read_ptr(node,0xef);if(!p)return 4;
  if(p[0xee])return 2;__builtin_memcpy(&node,p+0xe8,4);
 }
 return node?4:1;
#endif
}
void callback_profile_iteration_begin(void){
 callback_profile_enabled=0;callback_profile_selected=0;callback_profile_child_slot=0;
 sho82_guest_clock boundary=clock_now();callback_profile_owner_uid=boundary.uid;
 if(iteration_open){
  if(root_live){errors++;root_live=0;}
  if(reads_this_iteration>max_reads)max_reads=reads_this_iteration;
  for(unsigned i=0;i<CALLBACK_PROFILE_SITES;i++){
   stats[i].calls+=callback_profile_seen[i];
   if(callback_profile_seen[i])previous_seen[i]=callback_profile_seen[i];
  }
 }
 if(iteration%64==0){
  if(iteration){
   fprintf(stderr,"PERF CALLBACK_LIGHT_BLOCK block=%llu timers=%u iterations=64 light_states=%u begin_us=%llu end_us=%llu errors=%llu clock_reads=%llu max_reads_per_iteration=%u clock_limit=%u discarded=%llu clock=exclusive_guest_phase not_CPU_time=1\n",
    (unsigned long long)(iteration/64-1),timers,light_mask,(unsigned long long)block_begin,(unsigned long long)boundary.wall,(unsigned long long)errors,(unsigned long long)block_reads,max_reads,CALLBACK_PROFILE_CLOCK_LIMIT,(unsigned long long)discarded);
   for(unsigned i=0;i<CALLBACK_PROFILE_SITES;i++)if(stats[i].calls||stats[i].sampled||stats[i].discarded)
    fprintf(stderr,"PERF CALLBACK_LIGHT_FUNCTION block=%llu timers=%u name=%s calls=%llu sampled=%llu sample_inclusive_us=%llu sample_exclusive_us=%llu discarded=%llu\n",
     (unsigned long long)(iteration/64-1),timers,callback_profile_names[i],(unsigned long long)stats[i].calls,(unsigned long long)stats[i].sampled,(unsigned long long)stats[i].inclusive,(unsigned long long)stats[i].self,(unsigned long long)stats[i].discarded);
  }
  memset(stats,0,sizeof stats);errors=block_reads=discarded=0;max_reads=0;light_mask=0;
  block_begin=clock_now().wall;timers=(iteration/64)&1;
 }
 memset(callback_profile_seen,0,sizeof callback_profile_seen);reads_this_iteration=0;iteration_open=1;
 if(timers&&boundary.valid){
  /* Coprime stride over consecutive timed-frame indices avoids 64/64 aliasing. */
  unsigned slot=(unsigned)((iteration/128*64+iteration%64)*37u%CALLBACK_PROFILE_SITES);
  callback_profile_selected=slot+1;
  callback_profile_target_ordinal=previous_seen[slot]?(uint32_t)(target_counts[slot]++%previous_seen[slot]):0;
  callback_profile_enabled=1;
 }
 light_mask|=light_state();iteration++;
}
