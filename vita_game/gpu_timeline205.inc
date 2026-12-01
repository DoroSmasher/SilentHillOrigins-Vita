/* Claude 205: GPU timeline from the scene notification words.
 *
 * PASS201 bounds come from CPU observations made at the next submit; while the
 * worker is blocked in sceGxmEndScene nothing observes, so a completion seen
 * after a 25 ms block is only known to lie inside those 25 ms. Here the
 * existing 1 kHz profiler thread (profiler.c, CPU2, priority 64, already
 * waking every millisecond) also stamps the first time it sees each published
 * vertex/fragment word reach its value. No new thread, wakeup, wait or GXM
 * call; the worker only appends to a ring.
 *
 * GXM executes the fragment work of one context in submission order, so with
 * kick = end of the EndScene call:
 *   fragment start(N) = max(fragment done(N-1), vertex done(N), kick(N))
 *   fragment busy(N)  = fragment done(N) - start(N)
 *   fragment idle     = start(N) - fragment done(N-1) when positive.
 * Stamps are quantised by the poll period (about 1.2 ms); busy and idle
 * telescope in the model; they are NOT hardware timing. Poll gaps, recycled
 * notifications and observation delay can invalidate per-pass attribution.
 * Scenes without a notification are counted as unknown and their time falls
 * into the next timed scene. */
#define TL205_RING 1024u
#if SHO_FRAME_DIAG
#include "frame_diag_gpu.h"
static frame_diag_gpu_meta tl205_native_meta;
#endif
typedef struct {
 volatile unsigned *word[2];unsigned value[2];
 uint32_t target;int site;unsigned ds;
 uint64_t kick;volatile uint64_t done[2];
#if SHO_FRAME_DIAG
 frame_diag_gpu_meta meta;uint64_t lower[2];unsigned recycled[2];
#endif
} tl205_pass;
static tl205_pass tl205_ring[TL205_RING];
static volatile uint32_t tl205_head,tl205_polled;   /* worker appends; poller retires in order */
static uint32_t tl205_reported;                     /* reporter (publisher, after its join) */
static uint32_t tl205_overflow,tl205_polls;
#if SHO_FRAME_DIAG
static uint64_t tl205_diag_last_poll;
static unsigned tl205_diag_max_gap;
#endif
static void tl205_publish(uint32_t address,int site,const SceGxmNotification *v,const SceGxmNotification *f,uint64_t kick){
 const uint32_t h=__atomic_load_n(&tl205_head,__ATOMIC_RELAXED);
 if(h-__atomic_load_n(&tl205_reported,__ATOMIC_ACQUIRE)>=TL205_RING){__atomic_fetch_add(&tl205_overflow,1,__ATOMIC_RELAXED);return;}
 tl205_pass *p=&tl205_ring[h%TL205_RING];
 p->word[0]=v&&v->address?v->address:NULL;p->value[0]=v?v->value:0;
 p->word[1]=f&&f->address?f->address:NULL;p->value[1]=f?f->value:0;
 p->target=address;p->site=site;p->ds=site>0?(unsigned)live_scene_ds:0;p->kick=kick;
 p->done[0]=p->done[1]=0;
#if SHO_FRAME_DIAG
 memset(&p->meta,0,sizeof p->meta);
 if(site<=-310000&&site>-311000)p->meta=tl205_native_meta;
 p->lower[0]=p->lower[1]=p->meta.end_begin_us?p->meta.end_begin_us:kick;
 p->recycled[0]=p->recycled[1]=0;
#endif
 __atomic_store_n(&tl205_head,h+1,__ATOMIC_RELEASE);
}
/* Profiler thread, every period. Words without a notification get done=1
   (unknown). Words are monotonic generations (end125 slots, fog banks). */
void sho_tl205_poll(uint64_t now){
#if SHO_FRAME_DIAG
 if(tl205_diag_last_poll){uint64_t gap=now-tl205_diag_last_poll;unsigned value=gap>UINT32_MAX?UINT32_MAX:(unsigned)gap;
  if(value>__atomic_load_n(&tl205_diag_max_gap,__ATOMIC_RELAXED))__atomic_store_n(&tl205_diag_max_gap,value,__ATOMIC_RELAXED);}
 tl205_diag_last_poll=now;
#endif
 const uint32_t h=__atomic_load_n(&tl205_head,__ATOMIC_ACQUIRE);
 uint32_t r=__atomic_load_n(&tl205_polled,__ATOMIC_RELAXED);__atomic_fetch_add(&tl205_polls,1,__ATOMIC_RELAXED);
 for(uint32_t k=r;k!=h;k++){tl205_pass *p=&tl205_ring[k%TL205_RING];
  for(unsigned j=0;j<2;j++)if(!p->done[j]){
#if SHO_FRAME_DIAG
   unsigned value=p->word[j]?*p->word[j]:0;
   if(p->word[j]&&value<p->value[j])p->lower[j]=now;
   if(p->word[j]&&value>p->value[j])p->recycled[j]=1;
   p->done[j]=!p->word[j]?1:value>=p->value[j]?now:0;
#else
   p->done[j]=!p->word[j]?1:*p->word[j]>=p->value[j]?now:0;
#endif
  }
 }
 while(r!=h&&tl205_ring[r%TL205_RING].done[0]&&tl205_ring[r%TL205_RING].done[1])r++;
 __atomic_store_n(&tl205_polled,r,__ATOMIC_RELEASE);
}
typedef struct {uint32_t target;int site;unsigned ds,count;uint64_t frag_us,vertex_us;} tl205_key;
static void tl205_report(uint64_t frame){
#if SHO_FRAME_DIAG
 const uint64_t diag_emit_at=sceKernelGetProcessTimeWide();
#endif
 static uint64_t last_fdone,last_vdone,last_report;
 const uint32_t r=__atomic_load_n(&tl205_polled,__ATOMIC_ACQUIRE);
 tl205_key keys[64];unsigned nk=0,key_missed=0;
 uint64_t busy=0,idle=0,vbusy=0,unknown=0,passes=0;
 for(uint32_t k=tl205_reported;k!=r;k++){const tl205_pass *p=&tl205_ring[k%TL205_RING];passes++;
  const uint64_t vd=p->done[0],fd=p->done[1];
#if SHO_FRAME_DIAG
  if(p->meta.native_frame){
   const frame_diag_gpu_meta *m=&p->meta;
   fprintf(stderr,"PERF GPU_PASS_DETAIL report_frame=%llu ticket=%llu native_frame=%llu display=%llu ordinal=%d target=%08X width=%u height=%u zbp=%08X first_record=%u boundary_record=%u submit_begin_us=%llu kick_us=%llu vertex_lower_us=%llu vertex_observed_us=%llu fragment_lower_us=%llu fragment_observed_us=%llu vertex_recycled=%u fragment_recycled=%u draws=%llu clears=%llu split_draws=%llu indices=%llu geometry_hash=%016llX groups=%u group_overflow=%u GPU_timestamp=0 bounds_are_observations=1 area_is_upper_bound=1\n",
    (unsigned long long)frame,(unsigned long long)m->ticket,(unsigned long long)m->native_frame,(unsigned long long)m->display,-p->site-310000,p->target,m->width,m->height,m->zbp,m->first_record,m->last_record,(unsigned long long)m->end_begin_us,(unsigned long long)p->kick,(unsigned long long)p->lower[0],(unsigned long long)vd,(unsigned long long)p->lower[1],(unsigned long long)fd,p->recycled[0],p->recycled[1],(unsigned long long)m->draws,(unsigned long long)m->clears,(unsigned long long)m->split_draws,(unsigned long long)m->indices,(unsigned long long)m->geometry_hash,m->groups,m->group_overflow);
   for(unsigned i=0;i<m->groups;i++){const frame_diag_gpu_group *g=&m->group[i];
    fprintf(stderr,"PERF GPU_DRAW_GROUP ticket=%llu native_frame=%llu ordinal=%d shader_requested=%u pass_type=%08X pixel_mask=%08X enable=%04X depth_func=%u depth_write=%u blend=%u/%u/%u force=%u primitive=%u calls=%llu indices=%llu scissor_area_upper=%llu\n",(unsigned long long)m->ticket,(unsigned long long)m->native_frame,-p->site-310000,g->shader,g->pass_type,g->mask,g->enable,g->depth_func,g->depth_write,g->blend_op,g->blend_src,g->blend_dst,g->blend_force,g->primitive,(unsigned long long)g->calls,(unsigned long long)g->indices,(unsigned long long)g->scissor_area_upper);
   }
   fprintf(stderr,"PERF GPU_PASS_DIAG_COST ticket=%llu native_frame=%llu ordinal=%d metadata_us=%llu hash_available=0 payload_read_bytes=0\n",(unsigned long long)m->ticket,(unsigned long long)m->native_frame,-p->site-310000,(unsigned long long)m->metadata_us);
  }
#endif
  if(fd<=1){unknown++;continue;}
  uint64_t fv=0;
  if(vd>1){const uint64_t vs=p->kick>last_vdone?p->kick:last_vdone;fv=vd>vs?vd-vs:0;vbusy+=fv;if(vd>last_vdone)last_vdone=vd;}
  uint64_t start=p->kick;if(vd>1&&vd>start)start=vd;if(last_fdone>start)start=last_fdone;
  if(last_fdone&&start>last_fdone)idle+=start-last_fdone;
  const uint64_t fb=fd>start?fd-start:0;busy+=fb;if(fd>last_fdone)last_fdone=fd;
  unsigned i=0;for(;i<nk;i++)if(keys[i].target==p->target&&keys[i].site==p->site&&keys[i].ds==p->ds)break;
  if(i==nk){if(nk<64)keys[nk++]=(tl205_key){p->target,p->site,p->ds,0,0,0};else key_missed++;}
  if(i<nk){keys[i].count++;keys[i].frag_us+=fb;keys[i].vertex_us+=fv;}
 }
 __atomic_store_n(&tl205_reported,r,__ATOMIC_RELEASE);
 const uint64_t now=sceKernelGetProcessTimeWide(),span=last_report?now-last_report:0;last_report=now;
 fprintf(stderr,"PERF GPU205 frame=%llu passes=%llu unknown=%llu overflow=%llu polls=%llu span_ms=%.3f frag_busy_ms=%.3f frag_idle_ms=%.3f vertex_ms=%.3f in_flight=%u poll_quantised=1 submission_order=1\n",
  (unsigned long long)frame,(unsigned long long)passes,(unsigned long long)unknown,(unsigned long long)__atomic_exchange_n(&tl205_overflow,0,__ATOMIC_RELAXED),(unsigned long long)__atomic_exchange_n(&tl205_polls,0,__ATOMIC_RELAXED),
  span/1000.,busy/1000.,idle/1000.,vbusy/1000.,(unsigned)(tl205_head-r));
 for(unsigned a=0;a<nk;a++)for(unsigned b=a+1;b<nk;b++)if(keys[b].frag_us>keys[a].frag_us){tl205_key t=keys[a];keys[a]=keys[b];keys[b]=t;}
 for(unsigned i=0;i<nk&&i<10;i++)
  fprintf(stderr,"PERF GPU205_PASS frame=%llu target=%08X site=%d ds=%u count=%u frag_ms=%.3f vertex_ms=%.3f\n",
   (unsigned long long)frame,keys[i].target,keys[i].site,keys[i].ds,keys[i].count,keys[i].frag_us/1000.,keys[i].vertex_us/1000.);
 for(unsigned i=0;i<nk;i++)if(keys[i].site<=-310000&&keys[i].site>-311000)
  fprintf(stderr,"PERF NGX_GPU_PASS frame=%llu target=%08X ordinal=%d count=%u fragment_est_ms=%.3f vertex_est_ms=%.3f key_missed=%u poll_quantised=1 GPU_timestamp=0\n",
   (unsigned long long)frame,keys[i].target,-keys[i].site-310000,keys[i].count,keys[i].frag_us/1000.,keys[i].vertex_us/1000.,key_missed);
#if SHO_FRAME_DIAG
 fprintf(stderr,"PERF GPU_DETAIL_HEALTH frame=%llu emit_us=%llu poll_gap_max_us=%u ring_in_flight=%u capacity=%u\n",(unsigned long long)frame,(unsigned long long)(sceKernelGetProcessTimeWide()-diag_emit_at),__atomic_exchange_n(&tl205_diag_max_gap,0,__ATOMIC_RELAXED),(unsigned)(tl205_head-r),TL205_RING);
#endif
}
