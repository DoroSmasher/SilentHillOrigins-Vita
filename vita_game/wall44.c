/* Exclusive wall timeline of the serialized guest run token. All mutations
 * occur on its owner, or at scheduler handoff/resume under the existing lock.
 * No sampler touches this state. A phase may include native preemption/waits;
 * this is not thread CPU time, nor a claim that NO_TOKEN means an idle CPU. */
#include "wall44.h"
/* SHO_FIX_PRESENT_DIAG (Fable street-fix): sceDisplaySetFrameBuf holds the guest
 * token, so what wall44_present199 does per present comes off the game thread's
 * frame. 1: no street-diag frame_probe (~180 us a present: 91 ALU + 86 memory in
 * run-streetd6; no PERF FRAME_PROBE lines) and the owner scan stops at the highest
 * slot seen instead of walking all 1026. 0: as before. */
#define SHO_FIX_PRESENT_DIAG 1
/* cpu/game. SHO_FIX_CPUGAME: all switches of this branch, 0 = fd3ad87. It is set
 * per source file, in log126.c, wall44.c, renderer.c and anim_vita.c.
 * SHO_FIX_CPUGAME_REPORT: the once-a-second rows (GUEST_FRAME, FRAME_STAGES,
 * GUEST_THREAD) are written by the report thread of log126.c from a copy. Here on
 * the token they took 6.9 ms of the display thread once a second (run-chain4, town:
 * the frame of the report 25.8 ms against 21), and the game waits for that thread
 * in 08982FCC. Only the text moves; nothing of the game reads it.
 * SHO_DIAG_GAMECOST: who holds the frame, see stage_diag.c. */
#ifndef SHO_FIX_CPUGAME
#define SHO_FIX_CPUGAME 1
#endif
#ifndef SHO_FIX_CPUGAME_REPORT
#define SHO_FIX_CPUGAME_REPORT SHO_FIX_CPUGAME
#endif
#ifndef SHO_DIAG_GAMECOST
#define SHO_DIAG_GAMECOST 1
#endif
#if !defined(PSPRECOMP_VITA_NATIVE_SYNC)
#undef SHO_FIX_CPUGAME_REPORT
#define SHO_FIX_CPUGAME_REPORT 0
#endif
#if defined(SHO_FN82_BUILD) || defined(SHO_CALLBACK_PROFILE)
#include "fn82.h"
#endif
#include <psprecomp/os.h>
#include <string.h>
#include <inttypes.h>
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
static SceKernelThreadInfo guest199_thread;
static SceUID guest199_tid=-1;static uint64_t guest199_thread_at;
#endif
#define W44_SLOTS 1026
static struct {unsigned kind;uint32_t nid,uid;} state[W44_SLOTS];
static int enabled,owner;
static unsigned kind;static uint32_t nid;
static uint64_t last,start,phase[W44_COUNT],transitions,errors;
static wall44_hle hle[256];static unsigned hle_count;static uint64_t overflow_us;
/* Entries live only until snapshot. 512 slots hold at most 256 NIDs; zero
 * means empty and the stored value is the HLE index plus one. */
static uint16_t hle_index[512];
#if defined(SHO_FN82_BUILD) || defined(SHO_CALLBACK_PROFILE)
static uint64_t fn82_thread_guest[W44_SLOTS],fn82_all_guest;
#endif
static struct {
 uint64_t seq,last,calls,async_calls,movie_calls,samples,max_gap,max_seq,max_end;
 uint64_t previous[W44_COUNT],retired[W44_COUNT],worst[W44_COUNT];int worst_async,worst_movie;
} guest199;
static uint64_t clock_us(void);
#if SHO_DIAG_GAMECOST
volatile int sho_gc_slot=-1;   /* the game thread's slot (stage_diag.c), -1 until its first tick */
volatile uint32_t sho_gc_wait_us,sho_gc_other_us;   /* per iteration: it waits for a buffer; another guest holds the token */
#endif
#ifdef SHO_CALLBACK_PROFILE
volatile uint32_t callback_profile_token_uid;
#endif
/* bug7g: a slow frame keeps its ten largest (NID, thread) HLE entries (bug7f kept three). */
enum {SLOW_KEEP=10};
typedef struct {uint64_t seq,end,gap,phase[W44_COUNT],other_us,top_us;uint32_t top_uid;int async,movie;uint32_t slow_nid[SLOW_KEEP],slow_uid[SLOW_KEEP];uint64_t slow_us[SLOW_KEEP];uint32_t probe_alu,probe_mem,stage[24];} guest_frame_row;
/* bug7e: HLE time per (NID, guest thread) inside the current guest frame, so a
 * slow frame names the firmware calls that filled it (GUEST_SLOW lines). */
static struct {uint32_t nid,uid;uint64_t us;} frame_hle[96];static unsigned frame_hle_n;
static void frame_hle_add(uint32_t id,uint32_t uid,uint64_t us){
 for(unsigned i=0;i<frame_hle_n;i++)if(frame_hle[i].nid==id&&frame_hle[i].uid==uid){frame_hle[i].us+=us;return;}
 if(frame_hle_n<96){frame_hle[frame_hle_n].nid=id;frame_hle[frame_hle_n].uid=uid;frame_hle[frame_hle_n].us=us;frame_hle_n++;}
}
/* fab26: who holds the guest CPU while the game thread does not (all phases, per token owner) */
static uint64_t owner_us[W44_SLOTS],owner_prev[W44_SLOTS];
#if SHO_FIX_PRESENT_DIAG
static unsigned owner_hi;   /* highest slot owner_us has been charged to */
#endif
static guest_frame_row guest_frame_rows[64];static unsigned guest_frame_count;
static uint64_t guest_frame_dropped;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
static struct {SceUID tid;uint32_t uid;SceKernelThreadInfo previous;uint64_t at;} guest_thread_rows[W44_SLOTS];
static void guest_thread_report(FILE *out,uint64_t seq){
 for(unsigned i=0;i<W44_SLOTS;i++){
  if(guest_thread_rows[i].tid<=0)continue;
  SceKernelThreadInfo info={.size=sizeof info};uint64_t at=clock_us();
  int rc=sceKernelGetThreadInfo(guest_thread_rows[i].tid,&info);uint64_t cost=clock_us()-at;
  SceKernelThreadInfo *old=&guest_thread_rows[i].previous;
  int base=rc<0||!guest_thread_rows[i].at||info.runClocks<old->runClocks;
  fprintf(out,"PERF GUEST_THREAD seq=%llu slot=%u uid=%08X tid=%08X end_us=%llu interval_us=%llu raw_clocks=%llu preemptions=%u releases=%u affinity=%X priority=%d core=%d error=%d baseline=%d info_us=%llu raw_units=1 all_seen_owners=1\n",
   (unsigned long long)seq,i,guest_thread_rows[i].uid,(unsigned)guest_thread_rows[i].tid,
   (unsigned long long)at,(unsigned long long)(base?0:at-guest_thread_rows[i].at),
   (unsigned long long)(base?0:info.runClocks-old->runClocks),base?0:info.threadPreemptCount-old->threadPreemptCount,
   base?0:info.threadReleaseCount-old->threadReleaseCount,(unsigned)info.currentCpuAffinityMask,
   info.currentPriority,info.currentCpuId,rc,base,(unsigned long long)cost);
  if(rc>=0){*old=info;guest_thread_rows[i].at=at;}
  else guest_thread_rows[i].at=0;
 }
}
#endif
static unsigned hle_lookup(uint32_t id){
 unsigned bucket=(id*2654435761u)>>23;
 while(hle_index[bucket]){
  unsigned i=hle_index[bucket]-1;
  if(hle[i].nid==id)return i;
  bucket=(bucket+1)&511;
 }
 if(hle_count==256)return 256;
 unsigned i=hle_count++;hle[i]=(wall44_hle){id,0,0};
 hle_index[bucket]=(uint16_t)(i+1);return i;
}
static uint64_t clock_us(void){
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 return sceKernelGetProcessTimeWide();
#else
 return psp_os_mono_ns()/1000u;
#endif
}
#if defined(SHO_FN82_BUILD) || defined(SHO_CALLBACK_PROFILE)
sho82_guest_clock wall44_fn82_clock(void){
 uint64_t now=clock_us();int slot=game_wall_slot();
 uint64_t all=fn82_all_guest+(enabled&&kind==W44_GUEST?now-last:0);
 if(!enabled||slot<0||slot>=W44_SLOTS||slot!=owner||kind==W44_HANDOFF)return (sho82_guest_clock){.wall=now,.all_guest=all};
 return (sho82_guest_clock){.wall=now,.guest=fn82_thread_guest[slot]+(kind==W44_GUEST?now-last:0),
  .all_guest=all,.slot=slot,.uid=state[slot].uid,.valid=1};
}
#endif
static void charge(uint64_t now){
 if(now<last){errors++;return;}
 uint64_t us=now-last;phase[kind]+=us;
#if SHO_DIAG_GAMECOST
 if(owner>=0&&sho_gc_slot>=0){
  if(owner!=sho_gc_slot)sho_gc_other_us+=(uint32_t)us;
  else if(kind==W44_HLE_HANDLER&&nid==0x984C27E7u)sho_gc_wait_us+=(uint32_t)us;   /* sceDisplayWaitVblankStart: 08982FCC's look for a free buffer */
 }
#endif
 if(owner>=0&&owner<W44_SLOTS){owner_us[owner]+=us;
#if SHO_FIX_PRESENT_DIAG
  if((unsigned)owner>owner_hi)owner_hi=(unsigned)owner;
#endif
 }
#if defined(SHO_FN82_BUILD) || defined(SHO_CALLBACK_PROFILE)
 if(kind==W44_GUEST&&owner>=0&&owner<W44_SLOTS){fn82_thread_guest[owner]+=us;fn82_all_guest+=us;}
#endif
 if(kind==W44_HLE_HANDLER){
  unsigned i=hle_lookup(nid);
  if(i<hle_count)hle[i].us+=us;
  else overflow_us+=us;
  frame_hle_add(nid,owner>=0&&owner<W44_SLOTS?state[owner].uid:0,us);
 }
 last=now;
}
static void change(unsigned next,uint32_t id){charge(clock_us());kind=next;nid=id;transitions++;}
void wall44_start(int on){
 enabled=!!on;owner=0;kind=W44_GUEST;nid=0;
#if defined(SHO_FN82_BUILD) || defined(SHO_CALLBACK_PROFILE)
 memset(fn82_thread_guest,0,sizeof fn82_thread_guest);fn82_all_guest=0;
#endif
 memset(&guest199,0,sizeof guest199);guest_frame_count=0;guest_frame_dropped=0;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 memset(guest_thread_rows,0,sizeof guest_thread_rows);
 guest199_tid=-1;guest199_thread_at=0;memset(&guest199_thread,0,sizeof guest199_thread);
#endif
 memset(state,0,sizeof state);for(unsigned i=0;i<W44_SLOTS;i++)state[i].kind=W44_GUEST;
 memset(phase,0,sizeof phase);memset(hle,0,sizeof hle);memset(hle_index,0,sizeof hle_index);hle_count=0;
 errors=transitions=overflow_us=0;last=start=clock_us();
}
void wall44_token(int slot,uint32_t uid){
 if(!enabled)return;
#ifdef SHO_CALLBACK_PROFILE
 callback_profile_token_uid=slot>=0&&slot<W44_SLOTS?uid:0;
#endif
 if(slot<0){change(W44_NO_TOKEN,0);owner=-1;return;}
 if(slot>=W44_SLOTS){errors++;return;}
 if(owner==slot&&state[slot].uid==uid)return;
 if(state[slot].uid!=uid){state[slot].uid=uid;state[slot].kind=W44_GUEST;state[slot].nid=0;}
 change(W44_HANDOFF,0);owner=slot;
}
void wall44_resume(int slot){
 if(!enabled)return;
 if(slot!=owner||slot<0||slot>=W44_SLOTS){errors++;return;}
 #ifdef PSPRECOMP_VITA_NATIVE_SYNC
 if(guest_thread_rows[slot].uid!=state[slot].uid||guest_thread_rows[slot].tid<=0){
  memset(&guest_thread_rows[slot],0,sizeof guest_thread_rows[slot]);
  guest_thread_rows[slot].uid=state[slot].uid;guest_thread_rows[slot].tid=sceKernelGetThreadId();
 }
#endif
 if(kind==W44_HANDOFF)change(state[slot].kind,state[slot].nid);
}
wall44_scope wall44_enter(unsigned next,uint32_t id){
 wall44_scope saved={0};if(!enabled)return saved;
 int slot=game_wall_slot();
 /* Before guest entry, and native work with no token, remain unattributed to
    a guest scope. In particular do not mutate another owner's context. */
 if(slot!=owner||slot<0||slot>=W44_SLOTS||kind==W44_HANDOFF)return saved;
 if(next>=W44_COUNT){errors++;return saved;}
 /* Identical nested scopes do not create a phase boundary. Keep the owner
    check above: an unrelated native worker must never enter this timeline. */
 if(next==kind&&id==nid){
  if(next==W44_HLE_HANDLER){unsigned i=hle_lookup(id);if(i<256)hle[i].entries++;}
  return saved;
 }
 saved=(wall44_scope){(unsigned)slot,state[slot].kind,state[slot].nid,1};
 change(next,id);state[slot].kind=next;state[slot].nid=id;
 if(next==W44_HLE_HANDLER){
  unsigned i=hle_lookup(id);
  if(i<256)hle[i].entries++;
 }
 return saved;
}
void wall44_leave(wall44_scope *s){
 if(!s->valid||!enabled)return;
 /* A blocked scope can outlive another guest's turn. It returns only after
    await_turn restored its own token and psp_cpu. Catch an ownership error. */
 if((int)s->slot!=owner||kind==W44_HANDOFF){errors++;s->valid=0;return;}
 change(s->kind,s->nid);state[s->slot].kind=s->kind;state[s->slot].nid=s->nid;s->valid=0;
}
wall44_scope wall44_hle_enter(uint32_t id){
 wall44_scope saved={0};if(!enabled)return saved;
 int slot=game_wall_slot();
 if(slot!=owner||slot<0||slot>=W44_SLOTS||kind==W44_HANDOFF)return saved;
 saved=(wall44_scope){(unsigned)slot,state[slot].kind,state[slot].nid,1};
 if(kind!=W44_HLE_PRE||nid!=id){change(W44_HLE_PRE,id);state[slot].kind=W44_HLE_PRE;state[slot].nid=id;}
 return saved;
}
uint64_t wall44_hle_phase(wall44_scope *s,unsigned next,uint32_t id){
 if(!s->valid||!enabled)return 0;
 if((int)s->slot!=owner||kind==W44_HANDOFF||next>=W44_COUNT){errors++;return 0;}
 uint64_t now=clock_us();charge(now);kind=next;nid=id;transitions++;
 state[s->slot].kind=next;state[s->slot].nid=id;
 if(next==W44_HLE_HANDLER){unsigned i=hle_lookup(id);if(i<256)hle[i].entries++;}
 return now*1000u;
}
void wall44_snapshot(wall44_result *r){
 memset(r,0,sizeof *r);if(!enabled)return;
 uint64_t now=clock_us();charge(now);
 r->start=start;r->end=now;r->transitions=transitions;r->errors=errors;
 memcpy(r->phase,phase,sizeof phase);memcpy(r->hle,hle,sizeof hle);
 r->hle_count=hle_count;r->hle_overflow_us=overflow_us;
 /* Keep per-presentation deltas continuous across a report snapshot. */
 for(unsigned i=0;i<W44_COUNT;i++)guest199.retired[i]+=phase[i];
 memset(phase,0,sizeof phase);memset(hle,0,sizeof hle);memset(hle_index,0,sizeof hle_index);hle_count=0;overflow_us=transitions=0;start=now;
}
void wall44_report(FILE *out,uint64_t frame,int movie_active,uint64_t movie_frames,int movie_asset,unsigned movie_local_frame){
 if(!enabled)return;
 wall44_result r;wall44_snapshot(&r);
 static const char *const names[]={"no_token","handoff","guest","HLE_pre","HLE_handler","HLE_post","scheduler","GE","backend","present","finish","movie_read","movie_decode","movie_write","import","export","texture","display_output","diagnostics","submission"};
 uint64_t total=0;for(unsigned k=0;k<W44_COUNT;k++)total+=r.phase[k];
 /* CPU1 now reports concurrently. Emit each complete line in one stdio call
  * so another thread cannot splice its record between our phase fields. */
 char line[4096];size_t used=(size_t)snprintf(line,sizeof line,"PERF WALL44 frame=%"PRIu64" start_us=%"PRIu64" end_us=%"PRIu64" elapsed_us=%"PRIu64" accounted_us=%"PRIu64" movie_active=%d movie_decoded_total=%"PRIu64" movie_asset=%d movie_local_frame=%u transitions=%"PRIu64" errors=%"PRIu64" exclusive_wall=1",frame,r.start,r.end,r.end-r.start,total,movie_active,movie_frames,movie_asset,movie_local_frame,r.transitions,r.errors);
 for(unsigned k=0;k<W44_COUNT;k++)used+=(size_t)snprintf(line+used,sizeof line-used," %s_us=%"PRIu64,names[k],r.phase[k]);
 snprintf(line+used,sizeof line-used,"\n");fputs(line,out);
 for(unsigned i=0;i<12&&i<r.hle_count;i++){
  unsigned best=i;for(unsigned j=i+1;j<r.hle_count;j++)if(r.hle[j].us>r.hle[best].us)best=j;
  wall44_hle swap=r.hle[i];r.hle[i]=r.hle[best];r.hle[best]=swap;
  fprintf(out,"WALL44 HLE frame=%"PRIu64" nid=%08X exclusive_us=%"PRIu64" entries=%"PRIu64"\n",frame,r.hle[i].nid,r.hle[i].us,r.hle[i].entries);
 }
 uint64_t other=r.hle_overflow_us;for(unsigned i=12;i<r.hle_count;i++)other+=r.hle[i].us;
 fprintf(out,"WALL44 HLE_REST frame=%"PRIu64" exclusive_us=%"PRIu64" overflow_us=%"PRIu64" top_limit=12\n",frame,other,r.hle_overflow_us);
}

extern void sho_hle_slow_calls(FILE *out,uint64_t seq,uint64_t from_us,uint64_t to_us) __attribute__((weak));
/* SHO_FIX_STAGE_ITER (stage_diag.c): present when the game thread cuts its own
 * FRAME_STAGES rows at the iteration boundary. Absent: the rows are cut here. */
extern void sho_stage_rows_report(FILE *out) __attribute__((weak));
/* street-diag (diagnostic, not for merging): the same small work at every frame's
 * end on the game thread. If it takes longer in slow frames, the same work runs
 * slower there (memory contention); if not, slow frames hold more work. ALU: a
 * dependent chain, no memory. MEM: 480 reads 4160 bytes apart in 2 MiB, the start
 * moving a cache line a frame so the lines are cold. */
#if !SHO_FIX_PRESENT_DIAG
static volatile uint32_t probe_buf[(2u<<20)/4];static uint32_t probe_at,probe_sink;
static void frame_probe(uint32_t *alu,uint32_t *mem){
 uint64_t t0=clock_us();uint32_t x=probe_sink|1u;
 for(unsigned i=0;i<10000;i++)x=x*1664525u+1013904223u;
 uint64_t t1=clock_us();
 uint32_t a=probe_at,s=0;probe_at=(probe_at+16u)%1040u;
 for(unsigned i=0;i<480;i++){s+=probe_buf[a];a+=1040u;if(a>=(2u<<20)/4)a-=(2u<<20)/4;}
 uint64_t t2=clock_us();probe_sink=x^s;*alu=(uint32_t)(t1-t0);*mem=(uint32_t)(t2-t1);
}
#endif
static void guest199_row(FILE *out,const char *label,uint64_t seq,uint64_t end,
 uint64_t gap,const uint64_t *p,int async,int movie){
 uint64_t total=0,other=0;for(unsigned i=0;i<W44_COUNT;i++)total+=p[i];
 for(unsigned i=W44_GE;i<W44_COUNT;i++)if(i!=W44_REPORT)other+=p[i];
 fprintf(out,"PERF %s seq=%"PRIu64" end_us=%"PRIu64" gap_us=%"PRIu64
  " accounted_us=%"PRIu64" async=%d movie=%d guest_us=%"PRIu64
  " HLE_pre_us=%"PRIu64" HLE_handler_us=%"PRIu64" HLE_post_us=%"PRIu64
  " scheduler_us=%"PRIu64" no_token_us=%"PRIu64" handoff_us=%"PRIu64
  " diagnostics_us=%"PRIu64" render_output_other_us=%"PRIu64" exclusive_wall=1\n",
  label,seq,end,gap,total,async,movie,p[W44_GUEST],p[W44_HLE_PRE],
  p[W44_HLE_HANDLER],p[W44_HLE_POST],p[W44_SCHED],p[W44_NO_TOKEN],
  p[W44_HANDOFF],p[W44_REPORT],other);
}
/* The report's rows of one second. */
static void guest_rows_print(FILE *out,const guest_frame_row *rows,unsigned count){
 for(unsigned i=0;i<count;i++){const guest_frame_row *r=&rows[i];
  guest199_row(out,"GUEST_FRAME",r->seq,r->end,r->gap,r->phase,r->async,r->movie);
#if !SHO_FIX_PRESENT_DIAG
  fprintf(out,"PERF FRAME_PROBE seq=%llu alu_us=%u mem_us=%u\n",(unsigned long long)r->seq,(unsigned)r->probe_alu,(unsigned)r->probe_mem);
#endif
  if(!sho_stage_rows_report){char st[256];size_t n=0;for(unsigned k=0;k<24;k++)n+=(size_t)snprintf(st+n,sizeof st-n,"%s%u",k?",":"",(unsigned)r->stage[k]);fprintf(out,"PERF FRAME_STAGES seq=%llu v=%s\n",(unsigned long long)r->seq,st);}
  if(r->other_us>=2000)fprintf(out,"PERF GUEST_OTHER seq=%llu other_us=%llu top_uid=%08X top_us=%llu\n",(unsigned long long)r->seq,(unsigned long long)r->other_us,(unsigned)r->top_uid,(unsigned long long)r->top_us);
  if(r->gap>=80000){
   fprintf(out,"PERF GUEST_SLOW seq=%llu gap_us=%llu hle1=%08X/%08X/%llu hle2=%08X/%08X/%llu hle3=%08X/%08X/%llu fields=nid/guest_uid/us\n",(unsigned long long)r->seq,(unsigned long long)r->gap,
   (unsigned)r->slow_nid[0],(unsigned)r->slow_uid[0],(unsigned long long)r->slow_us[0],(unsigned)r->slow_nid[1],(unsigned)r->slow_uid[1],(unsigned long long)r->slow_us[1],(unsigned)r->slow_nid[2],(unsigned)r->slow_uid[2],(unsigned long long)r->slow_us[2]);
   /* bug7g: the rest of the frame's HLE entries and render_output_other by phase */
   char more[1024];size_t m=0;
   for(unsigned k=3;k<SLOW_KEEP&&r->slow_us[k];k++)m+=(size_t)snprintf(more+m,sizeof more-m," %08X/%08X/%llu",(unsigned)r->slow_nid[k],(unsigned)r->slow_uid[k],(unsigned long long)r->slow_us[k]);
   more[m<sizeof more?m:sizeof more-1]=0;
   fprintf(out,"PERF GUEST_SLOW_MORE seq=%llu hle4_10=%s fields=nid/guest_uid/us\n",(unsigned long long)r->seq,m?more:" none");
   fprintf(out,"PERF GUEST_SLOW_PHASES seq=%llu GE_us=%llu backend_us=%llu present_us=%llu finish_us=%llu movie_read_us=%llu movie_decode_us=%llu movie_write_us=%llu import_us=%llu export_us=%llu texture_us=%llu display_output_us=%llu submission_us=%llu\n",
    (unsigned long long)r->seq,(unsigned long long)r->phase[W44_GE],(unsigned long long)r->phase[W44_BACKEND],(unsigned long long)r->phase[W44_PRESENT],(unsigned long long)r->phase[W44_FINISH],
    (unsigned long long)r->phase[W44_MOVIE_READ],(unsigned long long)r->phase[W44_MOVIE_DECODE],(unsigned long long)r->phase[W44_MOVIE_WRITE],(unsigned long long)r->phase[W44_IMPORT],
    (unsigned long long)r->phase[W44_EXPORT],(unsigned long long)r->phase[W44_TEXTURE],(unsigned long long)r->phase[W44_OUTPUT],(unsigned long long)r->phase[W44_SUBMIT]);
  }
 }
}
#if SHO_FIX_CPUGAME_REPORT
/* log126.c: 1 the slot is ours, 0 its last job still runs, <0 no report thread */
int sho_report_claim(unsigned slot);
void sho_report_post(unsigned slot,void (*job)(void));
static guest_frame_row report_rows[64];static unsigned report_count;
static uint64_t report_seq,report_dropped;
/* On the report thread. The stage ring has one reader at a time: this job while a
 * report thread exists. */
static void guest_rows_job(void){
 guest_rows_print(stderr,report_rows,report_count);
 if(sho_stage_rows_report)sho_stage_rows_report(stderr);
 fprintf(stderr,"PERF GUEST_FRAME_BUFFER seq=%llu rows=%u dropped=%llu capacity=64 no_render_drain=1\n",(unsigned long long)report_seq,report_count,(unsigned long long)report_dropped);
 guest_thread_report(stderr,report_seq);
}
#endif
void wall44_present199(FILE *out,int async,int movie_active){
 if(!enabled||game_wall_slot()!=owner||owner<0||kind==W44_HANDOFF)return;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 if(guest_thread_rows[owner].tid<=0){guest_thread_rows[owner].uid=state[owner].uid;guest_thread_rows[owner].tid=sceKernelGetThreadId();}
#endif
 uint64_t now=clock_us();charge(now);uint64_t delta[W44_COUNT];
 for(unsigned i=0;i<W44_COUNT;i++)delta[i]=guest199.retired[i]+phase[i]-guest199.previous[i];
 guest199.seq++;guest199.calls++;guest199.async_calls+=!!async;guest199.movie_calls+=!!movie_active;
 uint64_t gap=guest199.last?now-guest199.last:0;
 if(gap>guest199.max_gap){guest199.max_gap=gap;guest199.max_seq=guest199.seq;
  guest199.max_end=now;guest199.worst_async=async;guest199.worst_movie=movie_active;
  memcpy(guest199.worst,delta,sizeof delta);}
 for(unsigned i=0;i<W44_COUNT;i++)guest199.previous[i]=guest199.retired[i]+phase[i];
 guest199.last=now;
 { extern volatile uint64_t sho_prof_frame_seq, sho_prof_frame_gap; sho_prof_frame_gap = gap; sho_prof_frame_seq = guest199.seq; }   /* fab28 */
 uint64_t other_us=0,top_us=0;uint32_t top_uid=0;
 #if SHO_FIX_PRESENT_DIAG
 const unsigned owner_n=owner_hi+1u;
 #else
 const unsigned owner_n=W44_SLOTS;
 #endif
 for(unsigned i=0;i<owner_n;i++){const uint64_t d=owner_us[i]-owner_prev[i];owner_prev[i]=owner_us[i];
  if(!d||(int)i==owner)continue;other_us+=d;if(d>top_us){top_us=d;top_uid=state[i].uid;}}
 if(gap){
  if(guest_frame_count<64){guest_frame_row *r=&guest_frame_rows[guest_frame_count++];
   *r=(guest_frame_row){.seq=guest199.seq,.end=now,.gap=gap,.other_us=other_us,.top_us=top_us,.top_uid=top_uid,.async=async,.movie=movie_active};memcpy(r->phase,delta,sizeof delta);
#if !SHO_FIX_PRESENT_DIAG
   frame_probe(&r->probe_alu,&r->probe_mem);
#endif
   if(!sho_stage_rows_report){extern uint32_t sho_stage_us[24];memcpy(r->stage,sho_stage_us,sizeof r->stage);memset(sho_stage_us,0,sizeof sho_stage_us);}   /* streetd3 */
   for(unsigned k=0;k<SLOW_KEEP;k++){unsigned best=96;for(unsigned j=0;j<frame_hle_n;j++)if(frame_hle[j].us&&(best==96||frame_hle[j].us>frame_hle[best].us))best=j;
    if(best<96){r->slow_nid[k]=frame_hle[best].nid;r->slow_uid[k]=frame_hle[best].uid;r->slow_us[k]=frame_hle[best].us;frame_hle[best].us=0;}}
  }else guest_frame_dropped++;
 }
 frame_hle_n=0;
 /* bug7g: the long firmware calls (host.c) that overlap a stall of 150 ms or more */
 if(gap>=150000&&sho_hle_slow_calls){WALL44_SCOPE(W44_REPORT,0);sho_hle_slow_calls(out,guest199.seq,now-gap,now);}
 int report=now-start>=1000000;
 int sample=async&&gap&&guest199.samples<128;
 if(!report&&!sample)return;
 WALL44_SCOPE(W44_REPORT,0);
 if(sample){guest199.samples++;guest199_row(out,"GUEST199_SAMPLE",guest199.seq,now,gap,delta,async,movie_active);}
 if(report){
#if SHO_FIX_CPUGAME_REPORT
  const int report_slot=sho_report_claim(0);
  if(report_slot>0){
   memcpy(report_rows,guest_frame_rows,guest_frame_count*sizeof *guest_frame_rows);
   report_count=guest_frame_count;report_seq=guest199.seq;report_dropped=guest_frame_dropped;
   sho_report_post(0,guest_rows_job);
  }else{
   /* Busy: this second's rows here; the stage ring and the thread rows wait for the job. */
   guest_rows_print(out,guest_frame_rows,guest_frame_count);
   if(report_slot<0&&sho_stage_rows_report)sho_stage_rows_report(out);
   fprintf(out,"PERF GUEST_FRAME_BUFFER seq=%llu rows=%u dropped=%llu capacity=64 no_render_drain=1\n",(unsigned long long)guest199.seq,guest_frame_count,(unsigned long long)guest_frame_dropped);
   if(report_slot<0)guest_thread_report(out,guest199.seq);
  }
  guest_frame_count=0;guest_frame_dropped=0;
#else
  guest_rows_print(out,guest_frame_rows,guest_frame_count);
  if(sho_stage_rows_report)sho_stage_rows_report(out);
  fprintf(out,"PERF GUEST_FRAME_BUFFER seq=%llu rows=%u dropped=%llu capacity=64 no_render_drain=1\n",(unsigned long long)guest199.seq,guest_frame_count,(unsigned long long)guest_frame_dropped);
  guest_frame_count=0;guest_frame_dropped=0;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  guest_thread_report(out,guest199.seq);
#endif
#endif
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  SceUID tid=sceKernelGetThreadId();SceKernelThreadInfo info={.size=sizeof info};
  uint64_t at=clock_us();int rc=sceKernelGetThreadInfo(tid,&info);uint64_t cost=clock_us()-at;
  int base=rc<0||tid!=guest199_tid||!guest199_thread_at||info.runClocks<guest199_thread.runClocks;
  fprintf(out,"PERF GUEST199_THREAD seq=%"PRIu64" tid=%08X baseline=%d error=%d interval_us=%"PRIu64
   " raw_clocks=%"PRIu64" preemptions=%u interrupts=%u releases=%u migrations=%u affinity=%X core=%d info_us=%"PRIu64
   " raw_units=1 calling_thread_only=1 no_yield=1\n",guest199.seq,(unsigned)tid,base,rc,
   base?UINT64_C(0):at-guest199_thread_at,base?UINT64_C(0):info.runClocks-guest199_thread.runClocks,
   base?0:info.threadPreemptCount-guest199_thread.threadPreemptCount,
   base?0:info.intrPreemptCount-guest199_thread.intrPreemptCount,
   base?0:info.threadReleaseCount-guest199_thread.threadReleaseCount,
   base?0:(unsigned)info.changeCpuCount-(unsigned)guest199_thread.changeCpuCount,
   (unsigned)info.currentCpuAffinityMask,info.currentCpuId,cost);
  if(rc>=0){guest199_thread=info;guest199_thread_at=at;guest199_tid=tid;}
  else{guest199_thread_at=0;guest199_tid=-1;}
#endif
  fprintf(out,"PERF GUEST199 seq=%"PRIu64" calls=%"PRIu64" async_calls=%"PRIu64
   " movie_calls=%"PRIu64" startup_samples_total=%"PRIu64
   " wall44_frame_is_guest_sequence=1 presentation_calls_not_GPU_frames=1 no_render_drain=1\n",
   guest199.seq,guest199.calls,guest199.async_calls,guest199.movie_calls,guest199.samples);
  if(guest199.max_gap)guest199_row(out,"GUEST199_WORST",guest199.max_seq,guest199.max_end,
   guest199.max_gap,guest199.worst,guest199.worst_async,guest199.worst_movie);
  wall44_report(out,guest199.seq,movie_active,0,-1,0);
  guest199.calls=guest199.async_calls=guest199.movie_calls=guest199.max_gap=0;
  fflush(out);
 }
}
