/* P219: single staged mix. Host SAS state is exclusively owned by the job
 * until the barrier; every SAS HLE/getter/reset joins first. All guest input
 * bytes are copied before publishing. Workers never access guest RAM/CPU. */
#include <psprecomp/os.h>
#define SAS_SOURCE_CAPACITY (4u*1024u*1024u)
enum { SAS_FALLBACK_MAPPING,SAS_FALLBACK_SOURCE,SAS_FALLBACK_SIZE,SAS_FALLBACK_THREAD,SAS_FALLBACK_ALIAS,SAS_FALLBACK_COUNT };
int sho_sas_pending;
unsigned sas_async_profile_stage;
#ifdef SHO_SAS_PAGE_FENCES
uint8_t sho_sas_pending_pages[PSP_RAM_SIZE >> 12];
#endif
static int sas_committing,sas_thread_started,sas_worker_ready,sas_stopping;
static psp_os_mutex sas_lock=PSP_OS_MUTEX_INIT;
static psp_os_cond sas_wake=PSP_OS_COND_INIT,sas_done=PSP_OS_COND_INIT;
static psp_os_thread sas_thread;
static struct {
 uint32_t core,out,bytes,source_bytes,busy;int add,mix_l,mix_r,queued,done;
 uint64_t mix_us,accesses,eligible_slow,eligible_fast;unsigned stage;
 uint8_t core_image[SAS_S_TAIL+4u],output[SAS_MAX_GRAIN*8u];
 uint8_t sources[SAS_SOURCE_CAPACITY];
} sas_job;
static void sas_pending_pages_set(unsigned value){
#ifdef SHO_SAS_PAGE_FENCES
 uint32_t addresses[]={sas_job.core,sas_job.out},sizes[]={sizeof sas_job.core_image,sas_job.bytes};
 for(unsigned i=0;i<2;i++){
  uint32_t off=(addresses[i]&PSP_ADDR_MASK)-PSP_RAM_BASE;
  for(uint32_t page=off>>12,last=(off+sizes[i]-1u)>>12;page<=last;page++)sho_sas_pending_pages[page]=(uint8_t)value;
 }
#else
 (void)value;
#endif
}
static struct {
 uint64_t calls,async_calls,caller_us,caller_max_us,waits,wait_us,wait_max_us;
 uint64_t barriers[SAS_BARRIER_COUNT],fallback[SAS_FALLBACK_COUNT],snapshot_bytes;
} sas_stats;
static struct {uint64_t mixes,mix_us,wait_us,saved_us,accesses,eligible_slow,eligible_fast,barriers[SAS_BARRIER_COUNT];} sas_pending_stats[4];
void sas_async_note_access(uint32_t address,uint32_t bytes,int kind,int eligible,int slow){
 (void)address;(void)bytes;(void)kind;
#ifdef SAS_PENDING_PROFILE
 if(sho_sas_pending&&!sas_committing){sas_job.accesses++;if(eligible){if(slow)sas_job.eligible_slow++;else sas_job.eligible_fast++;}}
#else
 (void)eligible;(void)slow;
#endif
}

static int sas_output_read_block(void *p,uint32_t address,uint32_t bytes){memcpy(p,sas_job.output+(address-sas_job.out),bytes);return 0;}
static int sas_output_write_block(uint32_t address,const void *p,uint32_t bytes){memcpy(sas_job.output+(address-sas_job.out),p,bytes);return 0;}
static uint16_t sas_output_read16(uint32_t address){uint16_t v;memcpy(&v,sas_job.output+(address-sas_job.out),2);return v;}
static void sas_output_write16(uint32_t address,uint16_t v){memcpy(sas_job.output+(address-sas_job.out),&v,2);}
/* ASYNC_KERNEL */
/* Generated accepted SAS118 render/output arithmetic is inserted here. */
/* ASYNC_KERNEL */
static void sas_patch_core(void){
 for(uint32_t vi=0;vi<SAS_VOICES;vi++){
  uint32_t key=key_byte(&g_voice[vi])<<24|0x0707u;
  memcpy(sas_job.core_image+SAS_S_VOICES+vi*SAS_S_VOICE+SV_KEY,&key,4);
 }
 uint32_t ends=end_flags();
 memcpy(sas_job.core_image+SAS_S_COPY,sas_job.core_image+SAS_S_VOICES,SAS_VOICES*SAS_S_VOICE);
 memcpy(sas_job.core_image+SAS_S_TAIL,&ends,4);memcpy(sas_job.core_image+0x10,&ends,4);
 g_s_header_flags&=~SH_CORE_CLEARS;
 memcpy(sas_job.core_image+4,&g_s_header_flags,4);
}
static void sas_mix_worker(void *unused){
 (void)unused;int bound=1;
#ifdef __vita__
 bound=sho_thread183_bind("sas_mix",SCE_KERNEL_CPU_MASK_USER_2,1)>=0;
#endif
 psp_os_lock(&sas_lock);__atomic_store_n(&sas_worker_ready,bound?1:-1,__ATOMIC_RELEASE);psp_os_cond_broadcast(&sas_done);
 if(!bound){psp_os_unlock(&sas_lock);return;}
 for(;;){
  while(!sas_job.queued&&!sas_stopping)psp_os_cond_wait(&sas_wake,&sas_lock);
  if(sas_stopping)break;
  sas_job.queued=0;psp_os_unlock(&sas_lock);
#ifdef SAS_ASYNC_TEST
  extern void sas_async_test_hold(void);sas_async_test_hold();
#endif
  uint64_t mix_start=s118_us();
  sas_mix_private(sas_job.out,sas_job.add,sas_job.mix_l,sas_job.mix_r);sas_patch_core();
  sas_job.mix_us=s118_us()-mix_start;
  psp_os_lock(&sas_lock);sas_job.done=1;psp_os_cond_broadcast(&sas_done);
 }
 psp_os_unlock(&sas_lock);
}
void sas_async_barrier(unsigned reason){
 if(!sho_sas_pending||sas_committing)return;
 uint64_t start=s118_us(),wait_us=0;psp_os_lock(&sas_lock);
 if(!sas_job.done){
  sas_stats.waits++;
  uint64_t deadline=psp_os_mono_ns()+3000000000ull;
  while(!sas_job.done){
   if(psp_os_cond_wait_until(&sas_done,&sas_lock,deadline)&&!sas_job.done){fprintf(stderr,"SAS ASYNC FATAL worker deadline\n");abort();}
  }
  uint64_t us=s118_us()-start;wait_us=us;sas_stats.wait_us+=us;if(us>sas_stats.wait_max_us)sas_stats.wait_max_us=us;
 }
 psp_os_unlock(&sas_lock);
 if(reason<SAS_BARRIER_COUNT)sas_stats.barriers[reason]++;
#ifdef SAS_PENDING_PROFILE
 unsigned stage=sas_job.stage<4?sas_job.stage:0;
 sas_pending_stats[stage].mixes++;sas_pending_stats[stage].mix_us+=sas_job.mix_us;sas_pending_stats[stage].wait_us+=wait_us;
 sas_pending_stats[stage].saved_us+=sas_job.mix_us>wait_us?sas_job.mix_us-wait_us:0;
 sas_pending_stats[stage].accesses+=sas_job.accesses;sas_pending_stats[stage].eligible_slow+=sas_job.eligible_slow;sas_pending_stats[stage].eligible_fast+=sas_job.eligible_fast;
 if(reason<SAS_BARRIER_COUNT)sas_pending_stats[stage].barriers[reason]++;
 fprintf(stderr,"PERF SAS_PENDING stage=%u mix_us=%llu wait_us=%llu accesses=%llu eligible_slow=%llu eligible_fast=%llu reason=%u\n",stage,(unsigned long long)sas_job.mix_us,(unsigned long long)wait_us,(unsigned long long)sas_job.accesses,(unsigned long long)sas_job.eligible_slow,(unsigned long long)sas_job.eligible_fast,reason);
#endif
 sas_committing=1;
 if(psp_mem_write_block(sas_job.out,sas_job.output,sas_job.bytes)!=0)abort();
 if(psp_mem_write_block(sas_job.core+SAS_S_VOICES,sas_job.core_image+SAS_S_VOICES,SAS_S_TAIL+4u-SAS_S_VOICES)!=0)abort();
 uint32_t ends;memcpy(&ends,sas_job.core_image+0x10,4);
 psp_write32(sas_job.core+0x10,ends);psp_write32(sas_job.core+4,g_s_header_flags);
 sas_pending_pages_set(0);sho_sas_pending=0;sho_sas_memory_refresh();sas_committing=0;
}
static int sas_overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m){return (uint64_t)a<(uint64_t)b+m&&(uint64_t)b<(uint64_t)a+n;}
void sas_async_memory_access(uint32_t a,uint32_t n,int kind){
 (void)kind;if(!sho_sas_pending||sas_committing)return;a&=PSP_ADDR_MASK;
 if(sas_overlap(a,n,sas_job.out&PSP_ADDR_MASK,sas_job.bytes))sas_async_barrier(SAS_BARRIER_OUTPUT);
 else if(sas_overlap(a,n,sas_job.core&PSP_ADDR_MASK,sizeof sas_job.core_image))sas_async_barrier(SAS_BARRIER_CORE);
}
static int sas_ram_span(uint32_t address,uint32_t bytes){uint32_t a=address&PSP_ADDR_MASK;return a>=PSP_RAM_BASE&&a-PSP_RAM_BASE<=PSP_RAM_SIZE&&bytes<=PSP_RAM_SIZE-(a-PSP_RAM_BASE);}
static int sas_async_start(void){
 if(!sas_thread_started){
  psp_os_cond_use_monotonic(&sas_wake);psp_os_cond_use_monotonic(&sas_done);
  if(psp_os_thread_start(&sas_thread,sas_mix_worker,NULL,128u*1024u))return 0;
  sas_thread_started=1;
 }
 if(!__atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE)){
  psp_os_lock(&sas_lock);uint64_t deadline=psp_os_mono_ns()+100000000ull;
  while(!__atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE)){
   if(psp_os_cond_wait_until(&sas_done,&sas_lock,deadline))break;
  }
  psp_os_unlock(&sas_lock);
 }
 if(__atomic_load_n(&sas_worker_ready,__ATOMIC_ACQUIRE)!=1)return 0;
 if(!s118_state)s118_state=s118_start();
 return 1;
}
void sas_async_initialize(void){(void)sas_async_start();}
static int sas_async_submit(uint32_t out,int add,int32_t left,int32_t right){
 uint32_t core=psp_arg(0),bytes=g_grain*(g_output_mode?8u:4u);
 if(!sas_ram_span(core,sizeof sas_job.core_image)||!sas_ram_span(out,bytes)){
  sas_stats.fallback[SAS_FALLBACK_MAPPING]++;return 0;
 }
 if(sas_overlap(core&PSP_ADDR_MASK,sizeof sas_job.core_image,out&PSP_ADDR_MASK,bytes)){
  sas_stats.fallback[SAS_FALLBACK_ALIAS]++;return 0;
 }
 if(!psp_mem_read_ptr(out,bytes)||psp_mem_read_block(sas_job.core_image,core,sizeof sas_job.core_image)||
    (add&&psp_mem_read_block(sas_job.output,out,bytes))){sas_stats.fallback[SAS_FALLBACK_MAPPING]++;return 0;}
 uint32_t busy;
 if(!s118_prepare(&busy)){sas_stats.fallback[SAS_FALLBACK_SOURCE]++;return 0;}
 uint32_t used=0;
 for(unsigned ix=0;ix<s118_count;ix++){
  unsigned i=s118_list[ix];
  const sas_source *source[2]={&g_voice[i].src,&g_voice[i].next};
  const uint8_t **host[2]={&s118_h[i],&s118_hn[i]};
  for(int k=0;k<2;k++)if(*host[k]){
   uint32_t n=source[k]->size*(source[k]->kind==SRC_PCM?2u:1u);
   if(n>SAS_SOURCE_CAPACITY-used){sas_stats.fallback[SAS_FALLBACK_SIZE]++;return 0;}
   memcpy(sas_job.sources+used,*host[k],n);*host[k]=sas_job.sources+used;used+=n;
  }
 }
 if(!sas_async_start()){sas_stats.fallback[SAS_FALLBACK_THREAD]++;return 0;}
 sas_job.core=core;sas_job.out=out;sas_job.bytes=bytes;sas_job.source_bytes=used;sas_job.busy=busy;
 sas_job.add=add;sas_job.mix_l=left;sas_job.mix_r=right;
 sas_job.stage=sas_async_profile_stage;sas_job.accesses=sas_job.eligible_slow=sas_job.eligible_fast=0;
 sas_stats.async_calls++;sas_stats.snapshot_bytes+=used;
 psp_os_lock(&sas_lock);sas_job.done=0;sas_job.queued=1;sas_pending_pages_set(1);sho_sas_pending=1;sho_sas_memory_refresh();
 psp_os_cond_broadcast(&sas_wake);psp_os_unlock(&sas_lock);return 1;
}
void sas_async_report(int force){
#ifdef SAS_PENDING_PROFILE
 if(force)for(unsigned stage=0;stage<4;stage++)fprintf(stderr,"PERF SAS_PENDING_TOTAL stage=%u mixes=%llu mix_us=%llu wait_us=%llu saved_estimate_us=%llu accesses=%llu eligible_slow=%llu eligible_fast=%llu hle=%llu output=%llu core=%llu borrow=%llu reset=%llu observer=%llu\n",stage,
 (unsigned long long)sas_pending_stats[stage].mixes,(unsigned long long)sas_pending_stats[stage].mix_us,(unsigned long long)sas_pending_stats[stage].wait_us,(unsigned long long)sas_pending_stats[stage].saved_us,(unsigned long long)sas_pending_stats[stage].accesses,(unsigned long long)sas_pending_stats[stage].eligible_slow,(unsigned long long)sas_pending_stats[stage].eligible_fast,
 (unsigned long long)sas_pending_stats[stage].barriers[0],(unsigned long long)sas_pending_stats[stage].barriers[1],(unsigned long long)sas_pending_stats[stage].barriers[2],(unsigned long long)sas_pending_stats[stage].barriers[3],(unsigned long long)sas_pending_stats[stage].barriers[4],(unsigned long long)sas_pending_stats[stage].barriers[5]);
#endif
 if(!force&&sas_stats.calls<2048)return;
 double n=sas_stats.calls?(double)sas_stats.calls:1;
 fprintf(stderr,"PERF SAS219 calls=%llu async_calls=%llu caller_avg_us=%.3f caller_max_us=%llu barrier_waits=%llu wait_us=%llu wait_max_us=%llu barriers_hle=%llu barriers_output=%llu barriers_core=%llu barriers_borrow=%llu barriers_reset=%llu fallback_mapping=%llu fallback_source=%llu fallback_size=%llu fallback_thread=%llu fallback_alias=%llu snapshot_bytes=%llu\n",
 (unsigned long long)sas_stats.calls,(unsigned long long)sas_stats.async_calls,sas_stats.caller_us/n,(unsigned long long)sas_stats.caller_max_us,
 (unsigned long long)sas_stats.waits,(unsigned long long)sas_stats.wait_us,(unsigned long long)sas_stats.wait_max_us,
 (unsigned long long)sas_stats.barriers[0],(unsigned long long)sas_stats.barriers[1],(unsigned long long)sas_stats.barriers[2],(unsigned long long)sas_stats.barriers[3],(unsigned long long)sas_stats.barriers[4],
 (unsigned long long)sas_stats.fallback[0],(unsigned long long)sas_stats.fallback[1],(unsigned long long)sas_stats.fallback[2],(unsigned long long)sas_stats.fallback[3],(unsigned long long)sas_stats.fallback[4],(unsigned long long)sas_stats.snapshot_bytes);
 memset(&sas_stats,0,sizeof sas_stats);
}
static void sas_caller_end(uint64_t *start){uint64_t us=s118_us()-*start;sas_stats.calls++;sas_stats.caller_us+=us;if(us>sas_stats.caller_max_us)sas_stats.caller_max_us=us;sas_async_report(0);}
