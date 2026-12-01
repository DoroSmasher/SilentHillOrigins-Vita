/* Draw-only wall-time partition. Single recording thread, no TLS, malloc,
 * per-vertex clocks or hot-path output. Clock budget: <=128 reads/iteration. */
#include "model_cost_profile.h"
#include <stdio.h>
#include <string.h>
#ifndef SHO_MODEL_COST_TEST
#include <psp2/kernel/processmgr.h>
static uint64_t cost_clock(void){return sceKernelGetProcessTimeWide();}
#else
static uint64_t cost_clock(void){return model_cost_test_clock();}
#endif
enum { COST_BUCKETS=4,COST_RESERVATION=32,COST_READ_LIMIT=128,COST_TOP=8 };
static const char *bucket_names[COST_BUCKETS]={"through","weighted","indexed_world","plain_world"};
static const char *phase_names[MODEL_COST_PHASES]={"record_freeze","index_scan","vertex_access","vertex_cache","list_compare","payload_copy","texture_capture","draw_tail"};
static const char *detail_names[MODEL_COST_DETAILS]={"vertex_generation","vertex_verify","vertex_promote","list_verify","texture_generation","palette_generation","texture_decode"};
typedef struct {uint64_t calls,count,samples,total_us,max_us,phase_us[MODEL_COST_PHASES],detail_us[MODEL_COST_DETAILS],vertex_bytes,index_bytes;} cost_bucket;
static cost_bucket buckets[COST_BUCKETS];
static model_draw_cost *current;
static model_draw_cost top[COST_TOP];static uint64_t top_us[COST_TOP];
static uint64_t iteration,block_begin_us,block_clock_reads,block_calls,block_samples;
static unsigned started,enabled,reserved,iteration_reads,errors,skipped_budget,reentrant;
static uint32_t random_state=0x4D4F444Cu;
static unsigned cost_bucket_for(uint32_t vt){return vt&0x800000u?0:vt>>9&3u?1:vt>>11&3u?2:3;}
static uint64_t read_clock(model_draw_cost *q){
 if(q->reads>=COST_RESERVATION){errors++;return q->last;}
 q->reads++;iteration_reads++;block_clock_reads++;
 return cost_clock();
}
static void report(uint64_t now){
 fprintf(stderr,"PERF MODEL_COST_BLOCK block=%llu enabled=%u begin_us=%llu end_us=%llu iterations=64 calls=%llu samples=%llu clock_reads=%llu sample_read_limit_per_iteration=128 boundary_clock_every=64 errors=%u budget_skips=%u reentrant=%u sample_target=1/128 wall_time=1\n",
 (unsigned long long)(iteration/64-1),enabled,(unsigned long long)block_begin_us,(unsigned long long)now,
 (unsigned long long)block_calls,(unsigned long long)block_samples,(unsigned long long)block_clock_reads,errors,skipped_budget,reentrant);
 for(unsigned b=0;b<COST_BUCKETS;b++){
  cost_bucket *v=buckets+b;if(!v->calls)continue;
  fprintf(stderr,"PERF MODEL_COST_BUCKET block=%llu bucket=%s calls=%llu requested_count=%llu samples=%llu sample_total_us=%llu max_sample_us=%llu sampled_vertex_bytes=%llu sampled_index_bytes=%llu",
   (unsigned long long)(iteration/64-1),bucket_names[b],(unsigned long long)v->calls,(unsigned long long)v->count,
   (unsigned long long)v->samples,(unsigned long long)v->total_us,(unsigned long long)v->max_us,
   (unsigned long long)v->vertex_bytes,(unsigned long long)v->index_bytes);
  for(unsigned i=0;i<MODEL_COST_PHASES;i++)fprintf(stderr," %s_us=%llu",phase_names[i],(unsigned long long)v->phase_us[i]);
  fprintf(stderr," partition_exact=1 samples_only=1\n");
  fprintf(stderr,"PERF MODEL_COST_DETAIL block=%llu bucket=%s",(unsigned long long)(iteration/64-1),bucket_names[b]);
  for(unsigned i=0;i<MODEL_COST_DETAILS;i++)fprintf(stderr," %s_us=%llu",detail_names[i],(unsigned long long)v->detail_us[i]);
  fprintf(stderr," nested_in_partition=1 do_not_add_to_total=1\n");
 }
 for(unsigned n=0;n<COST_TOP;n++)if(top_us[n]){
  model_draw_cost *q=top+n;
  fprintf(stderr,"PERF MODEL_COST_SLOW block=%llu bucket=%s total_us=%llu vtype=%08X address=%08X count=%u",
   (unsigned long long)(iteration/64-1),bucket_names[q->bucket],(unsigned long long)top_us[n],q->vtype,q->address,q->count);
  for(unsigned i=0;i<MODEL_COST_PHASES;i++)fprintf(stderr," %s_us=%llu",phase_names[i],(unsigned long long)q->phase_us[i]);
  fprintf(stderr," sampled=1\n");
 }
}
void model_cost_iteration_begin(void){
 if(current){errors++;return;}
 if(iteration%64u==0){
  const uint64_t now=cost_clock(); /* One boundary clock/64 iterations, separate from sample budget. */
  if(started)report(now);
  enabled=(unsigned)(iteration/64u)&1u;started=1;block_begin_us=now;
  memset(buckets,0,sizeof buckets);memset(top,0,sizeof top);memset(top_us,0,sizeof top_us);
  block_clock_reads=block_calls=block_samples=0;errors=skipped_budget=reentrant=0;
 }
 reserved=iteration_reads=0;iteration++;
}
void model_cost_draw_begin(model_draw_cost *q,uint32_t vt,uint32_t count,uint32_t address){
 memset(q,0,sizeof *q);q->bucket=cost_bucket_for(vt);q->vtype=vt;q->count=count;q->address=address;
 if(!started)return;
 buckets[q->bucket].calls++;buckets[q->bucket].count+=count;block_calls++;
 if(!enabled)return;
 random_state^=random_state<<13;random_state^=random_state>>17;random_state^=random_state<<5;
 if(random_state&127u)return;
 if(current){reentrant++;return;}
 if(reserved+COST_RESERVATION>COST_READ_LIMIT){skipped_budget++;return;}
 reserved+=COST_RESERVATION;q->active=1;current=q;
 q->first=q->last=read_clock(q);
}
void model_cost_draw_stage(model_draw_cost *q,unsigned next){
 if(!q->active)return;
 if(next>=MODEL_COST_PHASES||next<=q->phase){errors++;return;}
 const uint64_t now=read_clock(q);if(now<q->last){errors++;return;}
 q->phase_us[q->phase]+=now-q->last;q->last=now;q->phase=next;
}
void model_cost_payload_size(uint32_t vb,uint32_t ib){if(current){current->vertex_bytes=vb;current->index_bytes=ib;}}
model_cost_span model_cost_detail_begin(unsigned id){
 model_cost_span s={0};model_draw_cost *q=current;
 /* At most20 child clock reads, leaving12 for partition boundaries/cleanup. */
 if(!q||id>=MODEL_COST_DETAILS||q->reads>=20)return s;
 s.owner=q;s.id=id;s.start=read_clock(q);return s;
}
void model_cost_detail_end(model_cost_span *s){
 if(!s->owner)return;
 model_draw_cost *q=s->owner;const uint64_t now=read_clock(q);
 if(now<s->start)errors++;else q->detail_us[s->id]+=now-s->start;
 s->owner=NULL;
}
void model_cost_draw_end(model_draw_cost *q){
 if(!q->active)return;
 if(current!=q){errors++;return;}
 const uint64_t now=read_clock(q);
 if(now<q->last||now<q->first){errors++;current=NULL;q->active=0;return;}
 q->phase_us[q->phase]+=now-q->last;
 const uint64_t total=now-q->first;uint64_t sum=0;
 for(unsigned i=0;i<MODEL_COST_PHASES;i++)sum+=q->phase_us[i];
 if(sum!=total||iteration_reads>COST_READ_LIMIT)errors++;
 cost_bucket *b=buckets+q->bucket;b->samples++;b->total_us+=total;
 if(total>b->max_us)b->max_us=total;
 for(unsigned i=0;i<MODEL_COST_PHASES;i++)b->phase_us[i]+=q->phase_us[i];
 for(unsigned i=0;i<MODEL_COST_DETAILS;i++)b->detail_us[i]+=q->detail_us[i];
 b->vertex_bytes+=q->vertex_bytes;b->index_bytes+=q->index_bytes;block_samples++;
 unsigned smallest=0;for(unsigned i=1;i<COST_TOP;i++)if(top_us[i]<top_us[smallest])smallest=i;
 if(total>top_us[smallest]){top_us[smallest]=total;top[smallest]=*q;}
 current=NULL;q->active=0;
}
#ifdef SHO_MODEL_COST_TEST
model_cost_test_state model_cost_test_snapshot(void){
 model_cost_test_state r={.reads=iteration_reads,.errors=errors,.samples=(unsigned)block_samples,.calls=(unsigned)block_calls};
 for(unsigned b=0;b<COST_BUCKETS;b++){
  r.total+=buckets[b].total_us;
  for(unsigned i=0;i<MODEL_COST_PHASES;i++)r.parts+=buckets[b].phase_us[i];
  for(unsigned i=0;i<MODEL_COST_DETAILS;i++)r.details+=buckets[b].detail_us[i];
 }
 return r;
}
#endif
