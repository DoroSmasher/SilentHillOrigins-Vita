#include "native_assets.h"
#include <string.h>
#define ASSET_LIVE UINT32_C(0x80000000)
#define ASSET_WRITE UINT32_C(0x40000000)
#define ASSET_REFS UINT32_C(0x3fffffff)
_Static_assert((NATIVE_ASSET_SLOTS&(NATIVE_ASSET_SLOTS-1))==0,"Asset probe requires power-of-two capacity");
/* Key-directed placement makes successful hot lookups short. Always probe
   the full bounded cycle on a miss: removed slots and in-progress writes
   must not hide a later collision. Revision is deliberately not hashed. */
static native_asset_slot *probe(native_asset_store *s,unsigned kind,uint64_t id,unsigned step){
 uint32_t key=(uint32_t)id^(uint32_t)(id>>32)^((uint32_t)kind*UINT32_C(0x9e3779b9));
 unsigned first=(key*UINT32_C(0x85ebca6b))&(NATIVE_ASSET_SLOTS-1);
 return s->slots+((first+step)&(NATIVE_ASSET_SLOTS-1));
}
void native_assets_init(native_asset_store *s){
 memset(s,0,sizeof *s);for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++)atomic_init(&s->slots[i].ownership,0);
}
/* Acquire a temporary metadata pin before reading non-atomic fields. */
static int pin(native_asset_slot *s){
 uint32_t state=atomic_load_explicit(&s->ownership,memory_order_acquire);
 for(;;){
  if(!(state&ASSET_LIVE)||(state&ASSET_REFS)==ASSET_REFS)return 0;
  if(atomic_compare_exchange_weak_explicit(&s->ownership,&state,state+1,memory_order_acquire,memory_order_relaxed))return 1;
 }
}
static void unpin(native_asset_slot *s){atomic_fetch_sub_explicit(&s->ownership,1,memory_order_release);}
int native_assets_retain(void *ctx,unsigned kind,uint64_t id,uint64_t rev){
 native_asset_store *s=ctx;if(!s)return NATIVE_ASSET_NOT_FOUND;
 for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);if(!pin(slot))continue;
  if(slot->kind==kind&&slot->id==id&&slot->revision==rev)return 0;
  unpin(slot);
 }
 return NATIVE_ASSET_NOT_FOUND;
}
void native_assets_release(void *ctx,unsigned kind,uint64_t id,uint64_t rev){
 native_asset_store *s=ctx;if(!s)return;
 for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);if(!pin(slot))continue;
  if(slot->kind==kind&&slot->id==id&&slot->revision==rev){
   uint32_t state=atomic_load_explicit(&slot->ownership,memory_order_relaxed);
   if((state&ASSET_REFS)>=2)atomic_fetch_sub_explicit(&slot->ownership,2,memory_order_release);
   else unpin(slot);
   return;
  }
  unpin(slot);
 }
}
const void *native_assets_get(native_asset_store *s,unsigned kind,uint64_t id,uint64_t rev,size_t *bytes){
 if(bytes)*bytes=0;if(!s||!bytes)return NULL;
 for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);if(!pin(slot))continue;
  const void *data=NULL;
  if(slot->kind==kind&&slot->id==id&&slot->revision==rev&&
     (atomic_load_explicit(&slot->ownership,memory_order_relaxed)&ASSET_REFS)>=2){data=slot->data;*bytes=slot->bytes;}
  unpin(slot);if(data)return data;
 }
 return NULL;
}
static int take(native_asset_slot *s){
 uint32_t expected=ASSET_LIVE;
 return atomic_compare_exchange_strong_explicit(&s->ownership,&expected,ASSET_WRITE,memory_order_acquire,memory_order_relaxed);
}
int native_assets_publish(native_asset_store *s,unsigned kind,uint64_t id,uint64_t rev,const void *data,size_t bytes,native_asset_dispose dispose,void *ctx){
 if(!s||!kind||!id||!rev||!data||!bytes||!dispose)return NATIVE_FOG_BAD_INPUT;
 native_asset_slot *dest=NULL;
 /* Single-loader rule keeps lookup/replacement order deterministic. */
 for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);if(!pin(slot))continue;
  int same=slot->kind==kind&&slot->id==id;uint64_t prior=slot->revision;
  unpin(slot);
  if(!same)continue;
  if(rev<=prior)return NATIVE_FOG_BAD_INPUT;
  if(!take(slot))return NATIVE_ASSET_STORE_BUSY;
  dest=slot;break;
 }
 if(!dest)for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);
  uint32_t expected=0;
  if(atomic_compare_exchange_strong_explicit(&slot->ownership,&expected,ASSET_WRITE,memory_order_acquire,memory_order_relaxed)){dest=slot;break;}
 }
 if(!dest)return NATIVE_ASSET_STORE_BUSY;
 if(dest->dispose)dest->dispose(dest->dispose_context,dest->data,dest->bytes);
 dest->kind=kind;dest->id=id;dest->revision=rev;dest->data=data;dest->bytes=bytes;dest->dispose=dispose;dest->dispose_context=ctx;
 atomic_store_explicit(&dest->ownership,ASSET_LIVE,memory_order_release);return 0;
}
int native_assets_remove(native_asset_store *s,unsigned kind,uint64_t id,uint64_t rev){
 if(!s)return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<NATIVE_ASSET_SLOTS;i++){
  native_asset_slot *slot=probe(s,kind,id,i);if(!pin(slot))continue;
  int same=slot->kind==kind&&slot->id==id&&slot->revision==rev;unpin(slot);if(!same)continue;
  if(!take(slot))return NATIVE_ASSET_STORE_BUSY;
  slot->dispose(slot->dispose_context,slot->data,slot->bytes);slot->dispose=NULL;slot->data=NULL;slot->bytes=0;
  atomic_store_explicit(&slot->ownership,0,memory_order_release);return 0;
 }
 return NATIVE_ASSET_NOT_FOUND;
}
