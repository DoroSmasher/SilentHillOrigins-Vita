/* Producer-owned PRIM inputs. A bank may be read by its consumer only after
 * publication, and may be reset only after that consumer's completion ticket.
 * The resolver deliberately has no live-RAM fallback: a missing capture is an
 * ownership error, not permission to read memory the guest can now overwrite.
 * VRAM is a separate ordered lease; it must never be admitted as a RAM span. */
#ifndef SHO_PRIM_INPUTS161_H
#define SHO_PRIM_INPUTS161_H
#include <stdint.h>
#include <string.h>
#include <limits.h>
#include <stdlib.h>
#include "span186.h"

#define SHO_PRIM161_SPANS 12u
#define SHO_PRIM161_STATE_BYTES 4096u
#define SHO_PRIM161_ADDR_MASK 0x3fffffffu

typedef struct {
 uint32_t address,bytes,offset;
 uint64_t generation;
 sho_span186_entry *owned;
 /* Claude 208: bytes produced off CPU0; read after *ready, pin released with the bank. */
 const unsigned char *external;
 volatile const uint32_t *ready;
 void *pin;
} sho_prim161_span;
#if defined(__vita__)||defined(SHO_DEFER208_LINKED)
void sho_defer208_unpin(void *pin);
void sho_defer208_wait(volatile const uint32_t *ready);
#else   /* host fixtures without defer208.c: no external spans exist */
static inline void sho_defer208_unpin(void *pin){(void)pin;}
static inline void sho_defer208_wait(volatile const uint32_t *ready){(void)ready;}
#endif
typedef struct {
 uint32_t primitive,count,pc,state_bytes,rw184;
 unsigned spans,refs[SHO_PRIM161_SPANS];
 /* Exact texture/CLUT generation ranges, separate from conservative byte ownership. */
 struct {uint32_t address,bytes;uint64_t generation;} versions[2];
 unsigned char state[SHO_PRIM161_STATE_BYTES];
} sho_prim161_record;
typedef struct {
 unsigned char *bytes;
 uint32_t capacity,used;
 sho_prim161_span *spans;
 unsigned span_capacity,span_count;
 uint64_t copied_bytes,reused_bytes;
 sho_span186_store *store;
 unsigned index186[8192];
} sho_prim161_bank;
typedef struct {
 uint32_t used;
 unsigned span_count;
 uint64_t copied_bytes,reused_bytes;
} sho_prim161_checkpoint;

static inline void sho_prim161_release_spans(sho_prim161_bank *b,unsigned first){
 for(unsigned i=first;i<b->span_count;i++)if(b->spans[i].pin){sho_defer208_unpin(b->spans[i].pin);b->spans[i].pin=NULL;}
 for(unsigned i=first;i<b->span_count;i++)if(b->spans[i].owned){
  if(!b->spans[i].owned->pins)abort();
  b->spans[i].owned->pins--;
 }
}
static inline void sho_prim161_reset(sho_prim161_bank *b){
 sho_prim161_release_spans(b,0);
 b->used=b->span_count=0;b->copied_bytes=b->reused_bytes=0;
 memset(b->index186,0,sizeof b->index186);
}
static inline void sho_prim161_index(sho_prim161_bank *b,unsigned i){
 const sho_prim161_span *s=b->spans+i;
 unsigned h=sho_span186_hash(s->address,s->bytes,s->generation)&8191u;
 for(unsigned n=0;n<8192;n++,h=(h+1)&8191u)if(!b->index186[h]){b->index186[h]=i+1;return;}
}
static inline sho_prim161_checkpoint sho_prim161_checkpoint_take(const sho_prim161_bank *b){
 return (sho_prim161_checkpoint){b->used,b->span_count,b->copied_bytes,b->reused_bytes};
}
static inline void sho_prim161_rollback(sho_prim161_bank *b,sho_prim161_checkpoint s){
 sho_prim161_release_spans(b,s.span_count);
 b->used=s.used;b->span_count=s.span_count;
 memset(b->index186,0,sizeof b->index186);
 for(unsigned i=0;i<b->span_count;i++)sho_prim161_index(b,i);
 b->copied_bytes=s.copied_bytes;b->reused_bytes=s.reused_bytes;
}
static inline int sho_prim161_begin(sho_prim161_record *r,unsigned primitive,
 unsigned count,uint32_t pc,const void *state,unsigned bytes){
 if(!state||!bytes||bytes>sizeof r->state||primitive>7u||!count||count>65535u)return 0;
 r->primitive=primitive;r->count=count;r->pc=pc;r->state_bytes=bytes;r->spans=0;
 memset(r->versions,0,sizeof r->versions);memcpy(r->state,state,bytes);return 1;
}
/* source and its generation are sampled by the serialized producer before
 * allowing the guest to resume. Only a SAME version can share backing bytes.
 * Different versions at the same address stay distinct even within one bank. */
static inline int sho_prim161_capture(sho_prim161_bank *b,sho_prim161_record *r,
 uint32_t address,uint32_t bytes,uint64_t generation,const void *source){
 uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 if(!source||!bytes||r->spans>=SHO_PRIM161_SPANS||b->span_count>b->span_capacity||
    (uint64_t)a+bytes>UINT64_C(0x40000000)||
    (a<0x04200000u&&(uint64_t)a+bytes>0x04000000u))return 0;
 unsigned h=sho_span186_hash(a,bytes,generation)&8191u;
 for(unsigned n=0;n<8192;n++,h=(h+1)&8191u){
  unsigned ref=b->index186[h];if(!ref)break;
  unsigned i=ref-1;if(i>=b->span_count)abort();
  const sho_prim161_span *s=&b->spans[i];
  if(s->address==a&&s->bytes==bytes&&s->generation==generation){
   r->refs[r->spans++]=i;b->reused_bytes+=bytes;return 1;
  }
 }
 if(b->span_count==b->span_capacity)return 0;
 sho_span186_entry *owned=sho_span186_acquire(b->store,a,bytes,generation,source);
 if(owned){
  unsigned i=b->span_count++;owned->pins++;
  b->spans[i]=(sho_prim161_span){a,bytes,0,generation,owned,NULL,NULL,NULL};
  sho_prim161_index(b,i);r->refs[r->spans++]=i;
  return 1;
 }
 /* Preserve alignment for native float/texel bulk loads in the consumer. */
 uint64_t offset=((uint64_t)b->used+15u)&~UINT64_C(15);
 if(b->span_count==b->span_capacity||b->used>b->capacity||offset>b->capacity||bytes>b->capacity-offset)return 0;
 unsigned i=b->span_count++;
 b->spans[i]=(sho_prim161_span){a,bytes,(uint32_t)offset,generation,NULL,NULL,NULL,NULL};
 memcpy(b->bytes+offset,source,bytes);b->used=(uint32_t)offset+bytes;
 sho_prim161_index(b,i);r->refs[r->spans++]=i;b->copied_bytes+=bytes;return 1;
}
/* Claude 208: a deferred producer's output, captured by reference. */
static inline int sho_prim161_capture_external(sho_prim161_bank *b,sho_prim161_record *r,uint32_t address,uint32_t bytes,
 uint64_t generation,const unsigned char *external,volatile const uint32_t *ready,void *pin){
 uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 if(!external||!bytes||r->spans>=SHO_PRIM161_SPANS||b->span_count>=b->span_capacity){sho_defer208_unpin(pin);return 0;}
 unsigned i=b->span_count++;
 b->spans[i]=(sho_prim161_span){a,bytes,0,generation,NULL,external,ready,pin};
 sho_prim161_index(b,i);r->refs[r->spans++]=i;return 1;
}
static inline const sho_prim161_span *sho_prim161_find(const sho_prim161_bank *b,
 const sho_prim161_record *r,uint32_t address,uint32_t bytes){
 uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 if(!bytes||r->spans>SHO_PRIM161_SPANS||b->used>b->capacity||
    b->span_count>b->span_capacity||(uint64_t)a+bytes>UINT64_C(0x40000000))return NULL;
 for(unsigned i=0;i<r->spans;i++){
  unsigned ref=r->refs[i];if(ref>=b->span_count)return NULL;
  const sho_prim161_span *s=&b->spans[ref];
  if(a>=s->address&&(uint64_t)a+bytes<=(uint64_t)s->address+s->bytes&&
     (s->owned||s->external||(s->offset<=b->used&&s->bytes<=b->used-s->offset)))return s;
 }
 return NULL;
}
static inline const void *sho_prim161_read(const sho_prim161_bank *b,
 const sho_prim161_record *r,uint32_t address,uint32_t bytes){
 const sho_prim161_span *s=sho_prim161_find(b,r,address,bytes);
 if(s&&s->external){sho_defer208_wait(s->ready);return s->external+(address&SHO_PRIM161_ADDR_MASK)-s->address;}
 return s?(s->owned?s->owned->data:b->bytes+s->offset)+(address&SHO_PRIM161_ADDR_MASK)-s->address:NULL;
}
/* A captured span's max generation is conservative for a subrange. It may
 * invalidate extra cache entries but cannot label old bytes with a live stamp. */
static inline int sho_prim161_generation(const sho_prim161_bank *b,
 const sho_prim161_record *r,uint32_t address,uint32_t bytes,uint64_t *out){
 const sho_prim161_span *s=sho_prim161_find(b,r,address,bytes);
 if(!s)return 0;
 for(unsigned i=0;i<2;i++)if(r->versions[i].bytes==bytes&&r->versions[i].address==(address&SHO_PRIM161_ADDR_MASK)){
  *out=r->versions[i].generation;return 1;
 }
 *out=s->generation;return 1;
}
#endif
