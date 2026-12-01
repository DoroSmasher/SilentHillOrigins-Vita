/* Three lanes over OWNED raw bytes and copied bone/UV state. No guest memory,
 * GE globals, notes, counters or backend calls inside geo120_kernel.
 * Caller keeps guest token; two persistent workers join before ordered decode
 * consumption. Only unmorphed, nonindexed CPU fallback weighted model PRIMs
 * 513..1024 are admitted; small draws/GPU skinning stay unchanged. */
#define GEO120_MAX 1024u
#define GEO120_STRIDE 128u
typedef struct {
 uint32_t vt,colour,count,stride;int co,po,to,no,normal,wfmt,wn;
 float bones[96];ge_sp su,ou,sv,ov;unsigned tw,th;
} geo120_state;
typedef struct {ge_mvert base,skin;float weights[8];} geo120_result;
static geo120_state geo120_state_owned;
static unsigned char geo120_raw[GEO120_MAX*GEO120_STRIDE];
static geo120_result geo120_results[GEO120_MAX];
static uint64_t geo120_consumed;
static struct {uint64_t calls,vertices,refused,prepare_ns,join_ns,caller_ns,total_ns;
 uint64_t lane_ns[3],lane_vertices[3],core_masks[3];} geo120_stats;
static int sho_geo120_enabled=1;

static void geo120_kernel(const geo120_state *s,unsigned first,unsigned end){
 for(unsigned i=first;i<end;i++){
  const uint8_t *vp=geo120_raw+i*s->stride;
  geo120_result *r=geo120_results+i;ge_mvert *m=&r->base;
  geo120_read_pos_model_at(vp,0,s->vt,s->po,m->pos);
  if(s->normal)geo120_read_normal_model_at(vp,0,s->vt,s->no,m->nrm);
  else{m->nrm[0]=m->nrm[1]=0;m->nrm[2]=1;}
  m->rgba=s->colour;
  if(s->co>=0 && VT_COLOR(s->vt)>=4)m->rgba=geo120_read_colour_at(vp,0,s->vt,s->co);
  float u,v;geo120_read_uv_raw_at(vp,0,s->vt,s->to,&u,&v);
  m->u=m->v=0;
  if(s->to>=0 && VT_TEX(s->vt)){
   ge_sp us=ge_sp_of(u),vs=ge_sp_of(v);
   const ge_term tu[2]={ge_mul_sp(&us,&s->su),ge_mul_sp(&s->ou,&GE_SP_ONE)};
   const ge_term tv[2]={ge_mul_sp(&vs,&s->sv),ge_mul_sp(&s->ov,&GE_SP_ONE)};
   m->u=(float)(ge_sum(tu,2)*(double)s->tw);
   m->v=(float)(ge_sum(tv,2)*(double)s->th);
  }
  memset(r->weights,0,sizeof r->weights);
  for(int j=0;j<s->wn;j++){
   if(s->wfmt==1)r->weights[j]=(float)vp[j]/128.f;
   else if(s->wfmt==2)r->weights[j]=(float)(uint16_t)rd_s16(vp+2*j)/32768.f;
   else r->weights[j]=rd_f32(vp+4*j);
  }
  r->skin=*m;
  const float x=m->pos[0],y=m->pos[1],z=m->pos[2];
  const float nx=m->nrm[0],ny=m->nrm[1],nz=m->nrm[2];
  float p[3]={0},n[3]={0};
  for(int j=0;j<s->wn;j++){
   const float wi=r->weights[j];if(wi==0.f)continue;
   const float *b=s->bones+12*j;
   for(int c=0;c<3;c++){
    p[c]+=wi*(b[9+c]+b[c]*x+b[3+c]*y+b[6+c]*z);
    n[c]+=wi*(b[c]*nx+b[3+c]*ny+b[6+c]*nz);
   }
  }
  memcpy(r->skin.pos,p,sizeof p);
  if(s->normal)memcpy(r->skin.nrm,n,sizeof n);
 }
}

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
typedef SceUID geo120_sema;
static int geo120_sem_init(geo120_sema *s){*s=sceKernelCreateSema("sho_geo120",0,0,1,NULL);return *s<0?-1:0;}
static void geo120_check(int rc,const char *op){if(rc<0){fprintf(stderr,"FATAL GEO120 %s rc=%08x\n",op,(unsigned)rc);fflush(stderr);abort();}}
static void geo120_post(geo120_sema *s){geo120_check(sceKernelSignalSema(*s,1),"signal");}
static void geo120_wait(geo120_sema *s){geo120_check(sceKernelWaitSema(*s,1,NULL),"wait");}
static unsigned geo120_core(void){int c=sceKernelGetCpuId();return c>=0&&c<3?1u<<c:0;}
#elif defined(_WIN32)
#include <windows.h>
typedef HANDLE geo120_sema;
static int geo120_sem_init(geo120_sema *s){*s=CreateSemaphoreA(NULL,0,1,NULL);return *s?0:-1;}
static void geo120_post(geo120_sema *s){if(!ReleaseSemaphore(*s,1,NULL))abort();}
static void geo120_wait(geo120_sema *s){if(WaitForSingleObject(*s,INFINITE)!=WAIT_OBJECT_0)abort();}
static unsigned geo120_core(void){return 0;}
#else
#include <pthread.h>
#include <semaphore.h>
#include <errno.h>
typedef sem_t geo120_sema;
static int geo120_sem_init(geo120_sema *s){return sem_init(s,0,0);}
static void geo120_post(geo120_sema *s){if(sem_post(s))abort();}
static void geo120_wait(geo120_sema *s){int rc;do{rc=sem_wait(s);}while(rc&&errno==EINTR);if(rc)abort();}
static unsigned geo120_core(void){return 0;}
#endif
#include "cpu185.h"
typedef struct {geo120_sema go,done;unsigned first,end,lane,cores;uint64_t ns;void (*owned_task)(unsigned,unsigned);sho_cpu185_job timing185;int tid185;} geo120_job;
static unsigned geo122_task;
static void geo122_kernel(unsigned first,unsigned end);
static geo120_job geo120_jobs[2];
static int geo120_started;
static void geo120_worker(geo120_job *j){
#if defined(__vita__)
 j->tid185=sceKernelGetThreadId();
#endif
 for(;;){geo120_wait(&j->go);unsigned core=geo120_core();uint64_t at=psp_os_mono_ns();
  if(j->owned_task)j->timing185.started=at;
  if(j->owned_task)j->owned_task(j->first,j->end);
  else if(geo122_task)geo122_kernel(j->first,j->end);
  else geo120_kernel(&geo120_state_owned,j->first,j->end);
  uint64_t finished=psp_os_mono_ns();j->ns=finished-at;
  if(j->owned_task)j->timing185.finished=finished;
  j->cores=core|geo120_core();geo120_post(&j->done);}
}
#if defined(__vita__)
static int geo120_entry(SceSize n,void *p){(void)n;geo120_worker(*(geo120_job**)p);return 0;}
static int geo120_spawn(geo120_job *j){
 int mask=j->lane==1?SCE_KERNEL_CPU_MASK_USER_1:SCE_KERNEL_CPU_MASK_USER_2;
 SceUID t=sceKernelCreateThread("sho_geo120",geo120_entry,0x10000100,0x8000,0,mask,NULL);
 if(t<0)return -1;
 if(sceKernelStartThread(t,sizeof j,&j)<0){sceKernelDeleteThread(t);return -1;}
 return 0;
}
#elif defined(_WIN32)
static DWORD WINAPI geo120_entry(LPVOID p){geo120_worker(p);return 0;}
static int geo120_spawn(geo120_job *j){HANDLE t=CreateThread(NULL,0x10000,geo120_entry,j,0,NULL);if(!t)return -1;CloseHandle(t);return 0;}
#else
static void *geo120_entry(void *p){geo120_worker(p);return NULL;}
static int geo120_spawn(geo120_job *j){pthread_t t;if(pthread_create(&t,NULL,geo120_entry,j))return -1;pthread_detach(t);return 0;}
#endif
static int geo120_start(void){
 for(unsigned i=0;i<2;i++){
  geo120_job *j=&geo120_jobs[i];j->lane=i+1;
  if(geo120_sem_init(&j->go)||geo120_sem_init(&j->done)||geo120_spawn(j)){
   fprintf(stderr,"GEO120 worker startup refused lane=%u serial_fallback=1\n",i+1);return -1;
  }
 }
#if defined(__vita__)
 fprintf(stderr,"GEO120 three lanes ready caller=CPU0 worker0=CPU1 worker1=CPU2 owned_inputs=1\n");
#else
 fprintf(stderr,"GEO120 three host lanes ready affinity_unverified=1 owned_inputs=1\n");
#endif
 return 1;
}
int sho_ge_cpu2_ready161(void){
 if(!geo120_started)geo120_started=geo120_start();
 return geo120_started>0;
}
void sho_ge_cpu2_begin161(void (*task)(unsigned,unsigned),unsigned first,unsigned end){
 if(!sho_ge_cpu2_ready161()||!task)abort();
 geo120_job *j=&geo120_jobs[1];j->owned_task=task;j->first=first;j->end=end;
 j->timing185=(sho_cpu185_job){.published=psp_os_mono_ns(),.active=1};
 geo120_post(&j->go);
 j->timing185.post_return=psp_os_mono_ns();
}
void sho_ge_cpu2_end161(uint64_t *ns,unsigned *cores){
 geo120_job *j=&geo120_jobs[1];uint64_t wait=psp_os_mono_ns();geo120_wait(&j->done);
 sho_cpu185_collect(&j->timing185,j->end-j->first,wait,psp_os_mono_ns());j->timing185.active=0;
 *ns=j->ns;*cores=j->cores;j->owned_task=NULL;
}
/* Read by the same service caller at a completed-job boundary. These totals
 * are caller-owned; the helper thread only writes its private job timings. */
void sho_ge_cpu2_snapshot(uint64_t out[6]){
 out[0]=cpu185.calls;out[1]=cpu185.items;out[2]=cpu185.dispatch;
 out[3]=cpu185.compute;out[4]=cpu185.join;out[5]=cpu185.ready_dispatch;
}
void sho_ge_cpu2_report185(unsigned long long frame){
 uint64_t raw=0,preempt=0,intr=0,release=0,interval=0;int error=0,priority=0,affinity=0;
#if defined(__vita__)
 static SceKernelThreadInfo prior;static uint64_t previous;static int valid;
 SceKernelThreadInfo now={.size=sizeof now};uint64_t at=psp_os_mono_ns();
 error=geo120_jobs[1].tid185?sceKernelGetThreadInfo(geo120_jobs[1].tid185,&now):-1;
 if(!error){priority=now.currentPriority;affinity=now.currentCpuAffinityMask;
  if(valid&&now.runClocks>=prior.runClocks){raw=now.runClocks-prior.runClocks;interval=at-previous;
   preempt=now.threadPreemptCount-prior.threadPreemptCount;intr=now.intrPreemptCount-prior.intrPreemptCount;release=now.threadReleaseCount-prior.threadReleaseCount;}
  prior=now;previous=at;valid=1;
 }
#endif
 fprintf(stderr,"PERF CPU185 frame=%llu jobs=%llu items=%llu dispatch_ms=%.3f dispatch_max_ms=%.3f signal_cpu1_wall_ms=%.3f signal_max_ms=%.3f after_post_to_start_ms=%.3f after_post_to_start_max_ms=%.3f compute_wall_ms=%.3f compute_max_ms=%.3f join_ms=%.3f join_max_ms=%.3f blocked_finish_to_reap_ms=%.3f blocked_finish_to_reap_max_ms=%.3f already_done=%llu raw_thread_clocks=%llu thread_interval_ms=%.3f preemptions=%llu interrupts=%llu releases=%llu info_error=%d priority=%d affinity=%x no_added_join=1 raw_units=1\n",
 frame,(unsigned long long)cpu185.calls,(unsigned long long)cpu185.items,cpu185.dispatch/1e6,cpu185.dispatch_max/1e6,cpu185.signal/1e6,cpu185.signal_max/1e6,cpu185.ready_dispatch/1e6,cpu185.ready_dispatch_max/1e6,cpu185.compute/1e6,cpu185.compute_max/1e6,cpu185.join/1e6,cpu185.join_max/1e6,cpu185.blocked_reap/1e6,cpu185.blocked_reap_max/1e6,(unsigned long long)cpu185.already_done,(unsigned long long)raw,interval/1e6,(unsigned long long)preempt,(unsigned long long)intr,(unsigned long long)release,error,priority,affinity);
 memset(&cpu185,0,sizeof cpu185);
}
static int sho_geo120_prepare(unsigned count,int stride,int co,int po,int to,int no,int normal){
 if(!sho_geo120_enabled || count<=512 || count>GEO120_MAX || stride<=0 || stride>GEO120_STRIDE ||
    !g_vl.w_fmt || g_vl.w_n<1 || g_vl.w_n>8 || g_vl.morph_n!=1 || VT_INDEX(g_ge.vtype) || sho_skin_disabled59)return 0;
 const uint64_t at=psp_os_mono_ns();
 const uint32_t a=g_ge.vaddr&PSP_ADDR_MASK;const unsigned bytes=count*(unsigned)stride;
 if(a<PSP_RAM_BASE || a-PSP_RAM_BASE>=PSP_RAM_SIZE || bytes>PSP_RAM_SIZE-(a-PSP_RAM_BASE)){geo120_stats.refused++;return 0;}
 const void *src=psp_mem_read_ptr(g_ge.vaddr,bytes);
 if(!src){geo120_stats.refused++;return 0;}
 if(!geo120_started)geo120_started=geo120_start();
 if(geo120_started<0){geo120_stats.refused++;return 0;}
#if defined(__vita__)
 const SceUID self=sceKernelGetThreadId();const int old_mask=sceKernelGetThreadCpuAffinityMask(self);
 const int bind_rc=old_mask<0?old_mask:sceKernelChangeThreadCpuAffinityMask(self,SCE_KERNEL_CPU_MASK_USER_0);
 if(bind_rc<0){
  static int noted;if(!noted){fprintf(stderr,"GEO120 caller affinity refused rc=%08x serial_fallback=1\n",(unsigned)bind_rc);noted=1;}
  geo120_stats.refused++;return 0;
 }
#endif
 geo120_state_owned=(geo120_state){.vt=g_ge.vtype,.colour=current_colour(),.count=count,.stride=(unsigned)stride,
  .co=co,.po=po,.to=to,.no=no,.normal=normal,.wfmt=g_vl.w_fmt,.wn=g_vl.w_n,
  .su=ge_sp_of(g_ge.tex_scale_u),.ou=ge_sp_of(g_ge.tex_offset_u),
  .sv=ge_sp_of(g_ge.tex_scale_v),.ov=ge_sp_of(g_ge.tex_offset_v),.tw=g_ge.tex_w,.th=g_ge.tex_h};
 memcpy(geo120_state_owned.bones,g_tl.bone,sizeof geo120_state_owned.bones);
 memcpy(geo120_raw,src,bytes);
 unsigned cuts[4]={0,count/3,2*count/3,count};
 for(unsigned i=0;i<2;i++){geo120_jobs[i].first=cuts[i+1];geo120_jobs[i].end=cuts[i+2];}
 geo122_task=0;
 const uint64_t dispatch=psp_os_mono_ns();
 for(unsigned i=0;i<2;i++)geo120_post(&geo120_jobs[i].go);
 unsigned caller_core=geo120_core();uint64_t c0=psp_os_mono_ns();
 geo120_kernel(&geo120_state_owned,0,cuts[1]);
 uint64_t cns=psp_os_mono_ns()-c0;caller_core|=geo120_core();
 const uint64_t wait=psp_os_mono_ns();
 for(unsigned i=0;i<2;i++)geo120_wait(&geo120_jobs[i].done);
 const uint64_t end=psp_os_mono_ns();
#if defined(__vita__)
 geo120_check(sceKernelChangeThreadCpuAffinityMask(self,old_mask),"restore_affinity");
#endif
 geo120_stats.calls++;geo120_stats.vertices+=count;geo120_stats.prepare_ns+=dispatch-at;
 geo120_stats.caller_ns+=cns;geo120_stats.join_ns+=end-wait;geo120_stats.total_ns+=psp_os_mono_ns()-at;
 geo120_stats.lane_ns[0]+=cns;geo120_stats.lane_vertices[0]+=cuts[1];geo120_stats.core_masks[0]|=caller_core;
 for(unsigned i=0;i<2;i++){
  geo120_stats.lane_ns[i+1]+=geo120_jobs[i].ns;geo120_stats.lane_vertices[i+1]+=cuts[i+2]-cuts[i+1];
  geo120_stats.core_masks[i+1]|=geo120_jobs[i].cores;
 }
 return 1;
}
void sho_ge_geo120_report(unsigned long long frame){
 fprintf(stderr,"PERF GEO120 frame=%llu calls=%llu vertices=%llu consumed=%llu refused=%llu prepare_ms=%.3f caller_ms=%.3f join_residual_ms=%.3f total_ms=%.3f lane_vertices=%llu/%llu/%llu lane_ms=%.3f/%.3f/%.3f core_masks=%llx/%llx/%llx owned_inputs=1 synchronous=1\n",
 frame,(unsigned long long)geo120_stats.calls,(unsigned long long)geo120_stats.vertices,(unsigned long long)geo120_consumed,(unsigned long long)geo120_stats.refused,
 geo120_stats.prepare_ns/1e6,geo120_stats.caller_ns/1e6,geo120_stats.join_ns/1e6,geo120_stats.total_ns/1e6,
 (unsigned long long)geo120_stats.lane_vertices[0],(unsigned long long)geo120_stats.lane_vertices[1],(unsigned long long)geo120_stats.lane_vertices[2],
 geo120_stats.lane_ns[0]/1e6,geo120_stats.lane_ns[1]/1e6,geo120_stats.lane_ns[2]/1e6,
 (unsigned long long)geo120_stats.core_masks[0],(unsigned long long)geo120_stats.core_masks[1],(unsigned long long)geo120_stats.core_masks[2]);
 memset(&geo120_stats,0,sizeof geo120_stats);geo120_consumed=0;
}
