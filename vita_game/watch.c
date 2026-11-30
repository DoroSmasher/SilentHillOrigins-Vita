/* Application-local boot sampler (six minutes every 2 s, then every 30 s and on a stall). It never acquires a guest
 * scheduler/render/audio lock, reads guest memory or submits any GXM command.
 * Its file descriptor is independent of stderr/newlib FILE locks. */
#include <vitasdk.h>
#include <stdio.h>
#include "watch.h"
#include "game.h"
#include "thread183.h"
#define SLOTS 16
static unsigned active;
static struct {uint32_t tid,sequence,phase,detail,pc,nid;} samples[SLOTS];
static _Thread_local int own_slot=-1;
static struct { unsigned seq; int slot; uint32_t uid; unsigned ready,running,blocked,sleeping; } token;
/* Slow report-time kernel queries, never one syscall per guest block. These
   deltas show actual thread execution separately from overlapping HLE waits. */
void game_watch_cpu_report(uint64_t frame){
 static uint64_t clocks[SLOTS+1],times[SLOTS+1];static uint32_t old_tid[SLOTS+1];
 for(unsigned i=0;i<=SLOTS;i++){
  uint32_t tid=i==SLOTS?(uint32_t)game_audio_thread_id():__atomic_load_n(&samples[i].tid,__ATOMIC_ACQUIRE);
  if(!tid)continue;
  SceKernelThreadInfo info={.size=sizeof info};if(sceKernelGetThreadInfo(tid,&info)<0)continue;
  uint64_t now=sceKernelGetProcessTimeWide();int baseline=old_tid[i]!=tid||info.runClocks<clocks[i];
  fprintf(stderr,"PERF THREAD21 frame=%llu tid=%08X name=%.32s run_clock_delta=%llu interval_us=%llu baseline=%d raw_units=1 native_audio=%u\n",(unsigned long long)frame,tid,info.name,(unsigned long long)(baseline?0:info.runClocks-clocks[i]),(unsigned long long)(baseline?0:now-times[i]),baseline,i==SLOTS);
  old_tid[i]=tid;clocks[i]=info.runClocks;times[i]=now;
 }
}
/* Published while the scheduler already holds its own lock. The sampler never
   acquires that lock and never reads the runtime's mutable slot array. */
void game_watch_token(int slot,uint32_t uid,unsigned ready,unsigned running,unsigned blocked,unsigned sleeping){
 if(!__atomic_load_n(&active,__ATOMIC_RELAXED))return;
 __atomic_add_fetch(&token.seq,1,__ATOMIC_ACQ_REL);
 __atomic_store_n(&token.slot,slot,__ATOMIC_RELAXED);
 __atomic_store_n(&token.uid,uid,__ATOMIC_RELAXED);
 __atomic_store_n(&token.ready,ready,__ATOMIC_RELAXED);
 __atomic_store_n(&token.running,running,__ATOMIC_RELAXED);
 __atomic_store_n(&token.blocked,blocked,__ATOMIC_RELAXED);
 __atomic_store_n(&token.sleeping,sleeping,__ATOMIC_RELAXED);
 __atomic_add_fetch(&token.seq,1,__ATOMIC_RELEASE);
}
static const char *const phases[]={"none","guest","hle_enter","hle_handler","hle_return",
 "hle_sched","hle_exit","mutex_wait","mutex_acquired","cond_wait","cond_return",
 "cond_timed_wait","cond_timed_return","ge_begin","ge_end","target","texture",
 "submit","shader","draw","draw_return","finish","finish_return","present","present_return",
 "native_enter","native_return"};
void game_watch_note(unsigned phase,uint32_t detail,uint32_t pc){
 if(!__atomic_load_n(&active,__ATOMIC_RELAXED))return;
 if(own_slot<0){
  uint32_t tid=sceKernelGetThreadId();
  for(int i=0;i<SLOTS;i++){
   uint32_t empty=0;
   if(__atomic_compare_exchange_n(&samples[i].tid,&empty,tid,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED)){own_slot=i;break;}
  }
  if(own_slot<0)return;
 }
 unsigned i=own_slot;
 __atomic_add_fetch(&samples[i].sequence,1,__ATOMIC_ACQ_REL);
 __atomic_store_n(&samples[i].phase,phase,__ATOMIC_RELAXED);
 __atomic_store_n(&samples[i].detail,detail,__ATOMIC_RELAXED);
 if(pc)__atomic_store_n(&samples[i].pc,pc,__ATOMIC_RELAXED);
 if(phase==SHO_W_HLE_ENTER)__atomic_store_n(&samples[i].nid,detail,__ATOMIC_RELAXED);
 __atomic_add_fetch(&samples[i].sequence,1,__ATOMIC_RELEASE);
}
static int writer(unsigned args,void *arg){
 (void)args;(void)arg;
 SceUID fd=sceIoOpen("ux0:data/sho_native/boot-watch.log",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0777);
 if(fd<0){__atomic_store_n(&active,0,__ATOMIC_RELAXED);return fd;}
 const char header[]="SHO 00.19 independent boot sampler; samples are observations, not a stopped CPU register dump\n";
 sceIoWrite(fd,header,sizeof header-1);
#ifdef SHO_STARTUP_NATIVE_TRACE
 {extern uintptr_t startup_native_trace_reference(void);char reference[128];
  int n=snprintf(reference,sizeof reference,"NATIVE_REFERENCE function=game_present address=%08X first_present_limit=3\n",(unsigned)startup_native_trace_reference());
  if(n>0&&(unsigned)n<sizeof reference)sceIoWrite(fd,reference,(unsigned)n);}
#endif
 /* f1d2: after the first 360 s (every 2 s) the sampler stays on for the whole run at a low
    rate: every 30 s, and at once when the guest scheduler's token has not moved for 4 s (a
    stopped game: f1d1 froze at 613 s, after the six minutes, with nothing in the log) */
 unsigned last_tseq=0,still=0;
 for(unsigned round=0;;round++){
  sceKernelDelayThread(2000000);
  if(round>=180){
   unsigned t=__atomic_load_n(&token.seq,__ATOMIC_ACQUIRE);
   still=t==last_tseq?still+1:0;last_tseq=t;
   if(round%15&&still!=2&&!(still>2&&still%15==0))continue;
   if(still==2){const char m[]="WATCH STALL guest token unchanged for 4 s\n";sceIoWrite(fd,m,sizeof m-1);}
  }
  unsigned ms=(unsigned)(sceKernelGetProcessTimeWide()/1000);
  unsigned tseq=__atomic_load_n(&token.seq,__ATOMIC_ACQUIRE);
  int owner=__atomic_load_n(&token.slot,__ATOMIC_RELAXED);
  uint32_t uid=__atomic_load_n(&token.uid,__ATOMIC_RELAXED);
  unsigned ready=__atomic_load_n(&token.ready,__ATOMIC_RELAXED),running=__atomic_load_n(&token.running,__ATOMIC_RELAXED);
  unsigned blocked=__atomic_load_n(&token.blocked,__ATOMIC_RELAXED),sleeping=__atomic_load_n(&token.sleeping,__ATOMIC_RELAXED);
  if(!(tseq&1)&&tseq==__atomic_load_n(&token.seq,__ATOMIC_ACQUIRE)) {
   char line[224];int n=snprintf(line,sizeof line,"TOKEN time_ms=%u seq=%u owner_slot=%d owner_uid=%08X ready=%u running=%u blocked=%u sleeping=%u\n",ms,tseq,owner,uid,ready,running,blocked,sleeping);
   if(n>0&&n<(int)sizeof line)sceIoWrite(fd,line,n);
  }
  for(unsigned i=0;i<SLOTS;i++){
   uint32_t tid=__atomic_load_n(&samples[i].tid,__ATOMIC_ACQUIRE);if(!tid)continue;
   uint32_t seq=__atomic_load_n(&samples[i].sequence,__ATOMIC_ACQUIRE);if(seq&1)continue;
   unsigned phase=__atomic_load_n(&samples[i].phase,__ATOMIC_RELAXED);
   uint32_t detail=__atomic_load_n(&samples[i].detail,__ATOMIC_RELAXED);
   uint32_t pc=__atomic_load_n(&samples[i].pc,__ATOMIC_RELAXED);
   uint32_t nid=__atomic_load_n(&samples[i].nid,__ATOMIC_RELAXED);
   if(seq!=__atomic_load_n(&samples[i].sequence,__ATOMIC_ACQUIRE))continue;
   SceKernelThreadInfo info={.size=sizeof info};int rc=sceKernelGetThreadInfo((SceUID)tid,&info);
   char line[384];int n=snprintf(line,sizeof line,
    "time_ms=%u slot=%u tid=%08X seq=%u phase=%s detail=%08X last_guest_pc=%08X last_hle_nid=%08X info_rc=%08X status=%08X wait_type=%u wait_id=%08X run_clocks=%llu stack=%u name=%.32s\n",
    ms,i,tid,seq,phase<sizeof phases/sizeof *phases?phases[phase]:"invalid",detail,pc,nid,rc,
    info.status,info.waitType,(unsigned)info.waitId,(unsigned long long)info.runClocks,(unsigned)info.stackSize,info.name);
   if(n>0&&n<(int)sizeof line)sceIoWrite(fd,line,n);
  }
 }
 return 0;
}
void game_watch_start(void){
 SceUID tid=sho_thread183_create("sho_boot_watch",writer,0x10000110,64*1024,SHO_AUX183_MASK);
 if(tid<0){fprintf(stderr,"WATCH unavailable create=%08X\n",(unsigned)tid);return;}
 __atomic_store_n(&active,1,__ATOMIC_RELAXED);
 int rc=sceKernelStartThread(tid,0,NULL);
 if(rc<0){__atomic_store_n(&active,0,__ATOMIC_RELAXED);sceKernelDeleteThread(tid);}
 fprintf(stderr,"WATCH start rc=%08X tid=%08X file=ux0:data/sho_native/boot-watch.log bounded_seconds=360\n",rc,(unsigned)tid);
}
