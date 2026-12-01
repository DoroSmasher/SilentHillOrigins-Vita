/* PC diagnostic only: token-owned probe counts and uninterrupted wall gaps.
 * Not a Vita latency measurement; software GE blackouts remain in the gaps. */
#include "guest_preemption.h"
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
enum { PROFILE_THREADS=160 };
static uint32_t uids[PROFILE_THREADS];static unsigned uid_count,stage,epoch;
static int current=-1,initialized;
static uint64_t token_at,stage_at;
static uint64_t stage_ns[5];
static struct {
 uint64_t probes,guarded,token_ns,first,last,max_gap,switches;
 uint32_t last_pc,gap_from,gap_to,last_hle,gap_hle;
 unsigned epoch;
} rows[5][PROFILE_THREADS];
static unsigned slot(uint32_t uid){
 unsigned i=0;for(;i<uid_count;i++)if(uids[i]==uid)return i;
 assert(i<PROFILE_THREADS);uids[i]=uid;uid_count++;return i;
}
static void account(uint64_t now){
 if(current>=0&&token_at)rows[stage][current].token_ns+=now-token_at;
 token_at=now;
}
void guest_probe_report(void){
 if(!initialized)return;
 uint64_t now=psp_os_mono_ns();account(now);stage_ns[stage]+=now-stage_at;
 for(unsigned s=0;s<5;s++)for(unsigned i=0;i<uid_count;i++)if(rows[s][i].probes){
  fprintf(stderr,"GUEST_PROBES stage=%u uid=%08X probes=%llu guarded=%llu token_ns=%llu window_ns=%llu max_gap_ns=%llu from=%08X to=%08X last_hle=%08X switches=%llu\n",
   s,uids[i],(unsigned long long)rows[s][i].probes,(unsigned long long)rows[s][i].guarded,
   (unsigned long long)rows[s][i].token_ns,(unsigned long long)stage_ns[s],
   (unsigned long long)rows[s][i].max_gap,rows[s][i].gap_from,rows[s][i].gap_to,rows[s][i].gap_hle,(unsigned long long)rows[s][i].switches);
 }
}
static void initialize(void){
 if(initialized)return;initialized=1;token_at=stage_at=psp_os_mono_ns();
 current=(int)slot(psp_sched_current());atexit(guest_probe_report);
}
void guest_probe_token(int token_slot,uint32_t uid){
 initialize();uint64_t now=psp_os_mono_ns();account(now);
 int next=token_slot>=0?(int)slot(uid):-1;
 if(next!=current)epoch++;
 current=next;
}
void guest_probe_stage(unsigned next){
 initialize();uint64_t now=psp_os_mono_ns();account(now);
 stage_ns[stage]+=now-stage_at;stage=next<5?next:4;stage_at=now;epoch++;
}
void guest_probe_hle(uint32_t nid){
 initialize();rows[stage][slot(psp_sched_current())].last_hle=nid;
}
void guest_probe_switch(uint32_t pc,unsigned reason){
 (void)pc;(void)reason;initialize();rows[stage][slot(psp_sched_current())].switches++;
}
void guest_probe_profile(uint32_t pc){
 initialize();unsigned i=slot(psp_sched_current());
 rows[stage][i].probes++;
 if(guest_preempt_held()){rows[stage][i].guarded++;return;}
 uint64_t now=psp_os_mono_ns();
 if(rows[stage][i].last&&rows[stage][i].epoch==epoch){
  uint64_t gap=now-rows[stage][i].last;
  if(gap>rows[stage][i].max_gap){rows[stage][i].max_gap=gap;
   rows[stage][i].gap_from=rows[stage][i].last_pc;rows[stage][i].gap_to=pc;
   rows[stage][i].gap_hle=rows[stage][i].last_hle;}
 }
 if(!rows[stage][i].first)rows[stage][i].first=now;
 rows[stage][i].last=now;rows[stage][i].last_pc=pc;rows[stage][i].epoch=epoch;
}
