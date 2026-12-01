#ifndef SHO_FRAME_PATH_H
#define SHO_FRAME_PATH_H
/* One CPU1 writer, CPU0 reads only after the existing completion semaphore.
 * No allocation, logging, extra yield or new fence in the consumer. Thread
 * accounting is retained in raw kernel units (including possible update lag).
 * Wall stages partition this job; existing GE/backend counters remain nested. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum { FRAME_SETUP, FRAME_GEOMETRY, FRAME_FINISH, FRAME_FEEDBACK, FRAME_PRESENT, FRAME_TAIL, FRAME_STAGE_COUNT };
typedef struct {
 uint64_t wall,raw,preempt,releases,interrupts,info_us,queries,failures;
} frame_stage;
typedef struct {
 uint64_t ticket,published,started,finished,join_begin,join_end,display_frame;
 uint64_t prim_ns,vertex_ns,backend_us,texture_us,prims,vertices;
 frame_stage stages[FRAME_STAGE_COUNT];
 uint64_t helper[6];
 uint64_t primitive_us[11],primitive_calls[11];
 struct {uint64_t us;uint32_t pc,rw;unsigned primitive,count;} slow[4];
} frame_path;
static frame_path frame_path_current;
#if SHO_FRAME_DIAG
enum {FRAME_PATH_CAPACITY=256}; /* Captured startup burst: 137 jobs/report. */
#else
enum {FRAME_PATH_CAPACITY=64};
#endif
static frame_path frame_path_rows[FRAME_PATH_CAPACITY];
static unsigned frame_path_count;static uint64_t frame_path_dropped;
static unsigned frame_path_stage;static uint64_t frame_path_at;
#if defined(__vita__)
static SceKernelThreadInfo frame_path_thread;
static int frame_path_thread_valid;
#endif
static void frame_path_switch(unsigned next,uint64_t now){
 frame_stage *s=&frame_path_current.stages[frame_path_stage];
 s->wall+=now-frame_path_at;frame_path_at=now;
#if defined(__vita__)
 SceKernelThreadInfo info={.size=sizeof info};
 uint64_t at=sceKernelGetProcessTimeWide();
 int rc=sceKernelGetThreadInfo(sceKernelGetThreadId(),&info);
 s->info_us+=sceKernelGetProcessTimeWide()-at;s->queries++;
 if(rc<0){s->failures++;frame_path_thread_valid=0;}
 else{
  if(frame_path_thread_valid&&info.runClocks>=frame_path_thread.runClocks){
   s->raw+=info.runClocks-frame_path_thread.runClocks;
   s->preempt+=(uint32_t)(info.threadPreemptCount-frame_path_thread.threadPreemptCount);
   s->interrupts+=(uint32_t)(info.intrPreemptCount-frame_path_thread.intrPreemptCount);
   s->releases+=(uint32_t)(info.threadReleaseCount-frame_path_thread.threadReleaseCount);
  }
  frame_path_thread=info;frame_path_thread_valid=1;
 }
#endif
 frame_path_stage=next;
}
static void frame_path_begin(uint64_t ticket,uint64_t published,uint64_t now){
 memset(&frame_path_current,0,sizeof frame_path_current);
 frame_path_current.ticket=ticket;frame_path_current.published=published;
 frame_path_current.started=now;frame_path_stage=FRAME_SETUP;frame_path_at=now;
#if defined(__vita__)
 frame_path_thread_valid=0;
#endif
 frame_path_switch(FRAME_SETUP,now);
}
static void frame_path_enter(unsigned next){
 if(next!=frame_path_stage)frame_path_switch(next,sceKernelGetProcessTimeWide());
}
static void frame_path_end(uint64_t now){
 frame_path_switch(FRAME_TAIL,now);frame_path_current.finished=now;
}
static void frame_path_record(unsigned primitive,unsigned count,uint32_t pc,uint32_t rw,uint64_t us){
 unsigned bucket=primitive<11?primitive:10;
 frame_path_current.primitive_us[bucket]+=us;frame_path_current.primitive_calls[bucket]++;
 for(unsigned i=0;i<4;i++)if(us>frame_path_current.slow[i].us){
  for(unsigned j=3;j>i;j--)frame_path_current.slow[j]=frame_path_current.slow[j-1];
  frame_path_current.slow[i].us=us;frame_path_current.slow[i].pc=pc;frame_path_current.slow[i].rw=rw;
  frame_path_current.slow[i].primitive=primitive;frame_path_current.slow[i].count=count;break;
 }
}
/* Called once by producer after completion, before publishing another job. */
static void frame_path_reap(uint64_t begin,uint64_t end){
 if(!frame_path_current.finished)return;
 frame_path_current.join_begin=begin;frame_path_current.join_end=end;
 if(frame_path_count<FRAME_PATH_CAPACITY)frame_path_rows[frame_path_count++]=frame_path_current;
 else frame_path_dropped++;
 frame_path_current.finished=0;
}
static void frame_path_report(FILE *out,uint64_t frame){
 uint64_t report_at=sceKernelGetProcessTimeWide();
 static const char *const names[]={"setup","geometry","finish","feedback","present","tail"};
 for(unsigned i=0;i<frame_path_count;i++){
  const frame_path *r=&frame_path_rows[i];
  char text[8192];size_t used=0;
  used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_PATH report_frame=%llu ticket=%llu display_frame=%llu published_us=%llu started_us=%llu finished_us=%llu join_begin_us=%llu join_end_us=%llu prims=%llu vertices=%llu prim_ns=%llu vertex_ns=%llu backend_us=%llu texture_us=%llu helper_jobs=%llu helper_items=%llu helper_dispatch_ns=%llu helper_compute_ns=%llu helper_join_ns=%llu helper_ready_dispatch_ns=%llu\n",
   (unsigned long long)frame,(unsigned long long)r->ticket,(unsigned long long)r->display_frame,
   (unsigned long long)r->published,(unsigned long long)r->started,(unsigned long long)r->finished,
   (unsigned long long)r->join_begin,(unsigned long long)r->join_end,
   (unsigned long long)r->prims,(unsigned long long)r->vertices,(unsigned long long)r->prim_ns,
   (unsigned long long)r->vertex_ns,(unsigned long long)r->backend_us,(unsigned long long)r->texture_us,
   (unsigned long long)r->helper[0],(unsigned long long)r->helper[1],(unsigned long long)r->helper[2],
   (unsigned long long)r->helper[3],(unsigned long long)r->helper[4],(unsigned long long)r->helper[5]);
  for(unsigned k=0;k<FRAME_STAGE_COUNT;k++){
   const frame_stage *s=r->stages+k;
   used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_STAGE ticket=%llu stage=%s wall_us=%llu raw_clocks=%llu preemptions=%llu interrupts=%llu releases=%llu info_us=%llu queries=%llu failures=%llu raw_units=1 accounting_may_lag=1 wall_partition=1\n",
    (unsigned long long)r->ticket,names[k],(unsigned long long)s->wall,(unsigned long long)s->raw,
    (unsigned long long)s->preempt,(unsigned long long)s->interrupts,(unsigned long long)s->releases,
    (unsigned long long)s->info_us,(unsigned long long)s->queries,(unsigned long long)s->failures);
  }
  for(unsigned k=0;k<11;k++)if(r->primitive_calls[k])used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_PRIMITIVE ticket=%llu primitive=%u calls=%llu wall_us=%llu nested_geometry=1\n",
   (unsigned long long)r->ticket,k,(unsigned long long)r->primitive_calls[k],(unsigned long long)r->primitive_us[k]);
  for(unsigned k=0;k<4;k++)if(r->slow[k].us)used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_SLOW_RECORD ticket=%llu rank=%u pc=%08X rw=%08X primitive=%u vertices=%u wall_us=%llu nested_geometry=1\n",
   (unsigned long long)r->ticket,k,r->slow[k].pc,r->slow[k].rw,r->slow[k].primitive,r->slow[k].count,(unsigned long long)r->slow[k].us);
  fputs(text,out);
 }
 fprintf(out,"PERF FRAME_PATH_BUFFER frame=%llu jobs=%u dropped=%llu capacity=%u no_extra_join=1 emit_us=%llu\n",(unsigned long long)frame,frame_path_count,(unsigned long long)frame_path_dropped,(unsigned)FRAME_PATH_CAPACITY,(unsigned long long)(sceKernelGetProcessTimeWide()-report_at));
 frame_path_count=0;frame_path_dropped=0;
}
#endif
