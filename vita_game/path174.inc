/* Claude 174 (diagnostic): census of draw paths of transformed PRIMs, filled
 * by the front GE and the CPU1 private executor (prepare_path174.py). Path:
 * 0 CPU vertex loop, 1 weighted109, 2 resident93, 3 GPU model, 4 model
 * (5 sprite175/180, 6 Claude 79 GPU sprites)
 * offscreen skip; +16 the model path's nested CPU retry. Lock-free: atomic
 * key insert and counters; printed and cleared with the cadence report. */
typedef struct { uint64_t key,prims,vertices,ns; } path174_slot;
static path174_slot path174[128];static uint32_t path174_overflow;
void claude174_path_note(int path,unsigned type,unsigned vtype,unsigned count,int screen,int light,uint64_t ns){
 const uint64_t key=1ull<<63|(uint64_t)(path&31)<<40|(uint64_t)(type&7)<<36|(uint64_t)(screen&1)<<35|(uint64_t)(light&1)<<34|(vtype&0xFFFFFFu);
 unsigned h=(unsigned)((key*0x9E3779B97F4A7C15ull)>>57);
 for(unsigned i=0;i<128;i++){path174_slot *s=&path174[(h+i)&127];uint64_t k=__atomic_load_n(&s->key,__ATOMIC_ACQUIRE);
  if(!k){uint64_t z=0;if(__atomic_compare_exchange_n(&s->key,&z,key,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))k=key;else k=z;}
  if(k==key){__atomic_fetch_add(&s->prims,1,__ATOMIC_RELAXED);__atomic_fetch_add(&s->vertices,count,__ATOMIC_RELAXED);__atomic_fetch_add(&s->ns,ns,__ATOMIC_RELAXED);return;}}
 __atomic_fetch_add(&path174_overflow,1,__ATOMIC_RELAXED);
}
static uint64_t r176_us[2][6],r176_prims[2];
extern void psp_io_poll_stats200(unsigned long long out[3]) __attribute__((weak));
extern void psp_io_async_stats177(unsigned long long out[6]) __attribute__((weak));
extern void sho_mix177_report(unsigned long long) __attribute__((weak));
/* Claude 178 (diagnostic): the texture re-decode census (texture172.inc,
   later in renderer.c) was printed only by the legacy FINISH_SITES report,
   never in async cadence; print and clear it here too. Same join point. */
static void tex172_report(uint64_t frame);
static void tex178_report(uint64_t frame);
static void sprite79_report(uint64_t frame);
static void resident_prep_report(uint64_t);
static void path174_report(uint64_t frame){
 resident_prep_report(frame);
 if(sho_mix177_report)sho_mix177_report((unsigned long long)frame);
 tex172_report(frame);
 tex178_report(frame);
 sprite79_report(frame);
 if(psp_io_poll_stats200){unsigned long long q[3];psp_io_poll_stats200(q);fprintf(stderr,"PERF IOPOLL200 frame=%llu polls=%llu busy=%llu ready=%llu pending_never_waits=1\n",(unsigned long long)frame,q[0],q[1],q[2]);}
 if(psp_io_async_stats177){unsigned long long q[6];psp_io_async_stats177(q);if(q[0]||q[1])fprintf(stderr,"PERF IOASYNC177 frame=%llu reads=%llu waits=%llu wait_sleeps=%llu bytes=%llu worker_read_ms=%.3f worker_max_ms=%.3f\n",(unsigned long long)frame,q[0],q[1],q[2],q[3],q[4]/1e6,q[5]/1e6);}
 for(int f=0;f<2;f++)if(r176_prims[f])fprintf(stderr,"PERF RESIDENT176 frame=%llu fan=%d prims=%llu find_ms=%.3f texture_ms=%.3f begin_ms=%.3f prepare_ms=%.3f tail_ms=%.3f\n",(unsigned long long)frame,f,(unsigned long long)r176_prims[f],r176_us[f][0]/1e3,r176_us[f][1]/1e3,r176_us[f][2]/1e3,r176_us[f][3]/1e3,r176_us[f][4]/1e3);
 memset(r176_us,0,sizeof r176_us);memset(r176_prims,0,sizeof r176_prims);
 for(unsigned i=0;i<128;i++){path174_slot *s=&path174[i];const uint64_t k=__atomic_load_n(&s->key,__ATOMIC_ACQUIRE);if(!k)continue;
  const uint64_t p=__atomic_exchange_n(&s->prims,0,__ATOMIC_RELAXED),v=__atomic_exchange_n(&s->vertices,0,__ATOMIC_RELAXED),ns=__atomic_exchange_n(&s->ns,0,__ATOMIC_RELAXED);
  if(p)fprintf(stderr,"PERF PATH174 frame=%llu path=%u type=%u vtype=%06X screen=%u light=%u prims=%llu vertices=%llu ms=%.3f\n",(unsigned long long)frame,
   (unsigned)(k>>40&31),(unsigned)(k>>36&7),(unsigned)(k&0xFFFFFF),(unsigned)(k>>35&1),(unsigned)(k>>34&1),(unsigned long long)p,(unsigned long long)v,ns/1e6);}
 const uint32_t o=__atomic_exchange_n(&path174_overflow,0,__ATOMIC_RELAXED);if(o)fprintf(stderr,"PERF PATH174 frame=%llu overflow=%u\n",(unsigned long long)frame,o);
}
