/* CPU0 alone owns metadata. Pinned payloads never change: consumers read data
 * until their input bank is reset after its completion ticket. */
#ifndef SHO_SPAN186_H
#define SHO_SPAN186_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
 uint32_t address,bytes,pins;uint64_t generation;
 unsigned char *data,*allocation;
 uint64_t last;   /* Claude 194: store frame of the last hit or copy (CPU0) */
} sho_span186_entry;
typedef struct {
 sho_span186_entry entries[4096];
 uint64_t frame;  /* Claude 194: advanced once per presented frame by the front */
 uint32_t used,peak,limit;
 uint64_t hits,hit_bytes,misses,copies,copied_bytes,pinned_conflicts,capacity_fallbacks;
 uint64_t reclaim_scans,reclaim_examined,reclaim_entries,reclaim_bytes;
 uint64_t evicted[4];   /* Claude 195: bytes reclaimed by age pass (>=300, >=30, >=2, any) */
} sho_span186_store;
static inline unsigned sho_span186_hash(uint32_t a,uint32_t n,uint64_t g){
 uint32_t h=a*2654435761u^n*2246822519u^(uint32_t)g*3266489917u^(uint32_t)(g>>32);
 h^=h>>16;return h;
}
/* Pressure-only helper: keep its 8KiB candidate links off the hit/miss
 * stack. One metadata pass preserves age buckets and ascending slot order.
 * Reclaim a small reserve so subsequent inserts do not each scan again. */
static void __attribute__((noinline)) sho_span203_reclaim(sho_span186_store *s,
 sho_span186_entry *replacement,uint32_t n){
 uint16_t next[4096],head[4]={4096,4096,4096,4096},tail[4]={4096,4096,4096,4096};
 uint32_t available=s->limit-n;
 uint32_t reserve=s->limit>=1048576u?s->limit/64u:0;
 if(reserve>262144u)reserve=262144u;
 uint32_t goal=available>reserve?available-reserve:0;
 s->reclaim_scans++;s->reclaim_examined+=4096;
 for(unsigned i=0;i<4096;i++){
  sho_span186_entry *v=s->entries+i;
  if(v==replacement||!v->data||v->pins)continue;
  uint64_t age=s->frame-v->last;
  unsigned bucket=age>=300?0:age>=30?1:age>=2?2:3;
  next[i]=4096;
  if(head[bucket]==4096)head[bucket]=(uint16_t)i;
  else next[tail[bucket]]=(uint16_t)i;
  tail[bucket]=(uint16_t)i;
 }
 for(unsigned pass=0;pass<4&&s->used-replacement->bytes>goal;pass++){
  for(unsigned i=head[pass];i!=4096&&s->used-replacement->bytes>goal;i=next[i]){
   sho_span186_entry *v=s->entries+i;
   s->evicted[pass]+=v->bytes;s->reclaim_bytes+=v->bytes;s->reclaim_entries++;
   s->used-=v->bytes;free(v->allocation);memset(v,0,sizeof *v);
  }
 }
 /* An unattainable reserve is not a reason to reject an insertion which
  * actually fits. Caller checks the true budget, not the headroom goal. */
}
static inline sho_span186_entry *sho_span186_acquire(sho_span186_store *s,
 uint32_t a,uint32_t n,uint64_t g,const void *source){
 if(!s||!s->limit)return NULL;
 /* Key selects an immutable version, not an address alias. */
 sho_span186_entry *e=s->entries+(sho_span186_hash(a,n,g)&4095u);
 if(e->data&&e->address==a&&e->bytes==n&&e->generation==g){
  s->hits++;s->hit_bytes+=n;e->last=s->frame;return e;
 }
 s->misses++;
 if(e->pins){s->pinned_conflicts++;return NULL;}
 if(n>s->limit){s->capacity_fallbacks++;return NULL;}
 /* Budget unchanged; pinned consumers retain ownership. */
 if(s->used-e->bytes>s->limit-n)sho_span203_reclaim(s,e,n);
 if(s->used-e->bytes>s->limit-n){s->capacity_fallbacks++;return NULL;}
 unsigned char *allocation=malloc((size_t)n+15u);if(!allocation){s->capacity_fallbacks++;return NULL;}
 unsigned char *data=(unsigned char*)(((uintptr_t)allocation+15u)&~(uintptr_t)15u);
 memcpy(data,source,n);
 s->used-=e->bytes;free(e->allocation);
 *e=(sho_span186_entry){a,n,0,g,data,allocation,s->frame};s->used+=n;
 if(s->used>s->peak)s->peak=s->used;
 s->copies++;s->copied_bytes+=n;return e;
}
#endif
