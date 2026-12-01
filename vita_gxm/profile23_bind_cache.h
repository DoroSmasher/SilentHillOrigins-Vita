/* Application adapter for the pinned MIT lifetime cache. No kernel changes.
 * Rebuild only at resource lifecycle boundaries, never on normal bind/draw. */
#ifndef SHO_PROFILE23_BIND_CACHE_H
#define SHO_PROFILE23_BIND_CACHE_H
#include "psp2_gpuprof_gxm_state.h"
#include <stdlib.h>
typedef struct {uintptr_t handle;unsigned kind;uint64_t generation;} sho23_binding;
typedef struct {sho23_binding entries[2048];size_t count;int dirty;} sho23_bind_cache;
static int sho23_binding_order(const void *a,const void *b){
 const sho23_binding *x=a,*y=b;
 if(x->kind!=y->kind)return x->kind<y->kind?-1:1;
 return x->handle<y->handle?-1:x->handle>y->handle;
}
static void sho23_binding_rebuild(sho23_bind_cache *b,const Psp2GpuProfGxmState *s){
 b->count=0;
 for(size_t i=0;i<s->capacity;i++)if(s->objects[i].kind==2||s->objects[i].kind==3){
  if(b->count==2048){b->dirty=1;return;}
  const Psp2GpuProfGxmObject *o=&s->objects[i];
  b->entries[b->count++]=(sho23_binding){o->handle,o->kind,o->generation};
 }
 qsort(b->entries,b->count,sizeof *b->entries,sho23_binding_order);b->dirty=0;
}
static uint64_t sho23_binding_find(sho23_bind_cache *b,Psp2GpuProfGxmState *s,unsigned kind,uintptr_t handle){
 if(b->dirty)sho23_binding_rebuild(b,s);
 if(b->dirty){s->incomplete=1;return 0;}
 sho23_binding key={handle,kind,0};size_t lo=0,hi=b->count;
 while(lo<hi){size_t mid=lo+(hi-lo)/2;if(sho23_binding_order(&b->entries[mid],&key)<0)lo=mid+1;else hi=mid;}
 if(lo==b->count||sho23_binding_order(&b->entries[lo],&key)||
    (lo+1<b->count&&!sho23_binding_order(&b->entries[lo+1],&key))){s->incomplete=1;return 0;}
 return b->entries[lo].generation;
}
/* Single graphics producer, matching the host's lifetime-cache contract.
 * Capture recorder itself is protected against the diagnostic sampler. */
static void sho23_state_observe(Psp2GpuProfGxmState *s,sho23_bind_cache *b,const Psp2GpuProfGxmCall *c){
 if(c->kind!=PSP2_GPUPROF_GXM_VERTEX_BIND&&c->kind!=PSP2_GPUPROF_GXM_FRAGMENT_BIND){
  psp2GpuProfGxmStateObserve(s,c);
  if(!c->result&&((c->kind>=PSP2_GPUPROF_GXM_CONTEXT_CREATE&&c->kind<=PSP2_GPUPROF_GXM_PATCHER_DESTROY)||c->kind==PSP2_GPUPROF_GXM_MASK_FRAGMENT_CREATE))b->dirty=1;
  return;
 }
 unsigned was=s->incomplete;
 if(!c->result){
  Psp2GpuProfGxmObject *ctx=NULL;
  for(size_t i=0;i<s->capacity;i++)if(s->objects[i].kind==1&&s->objects[i].handle==c->context){ctx=&s->objects[i];break;}
  if(!ctx)s->incomplete=1;
  else {
   if(c->before_us<ctx->after_us)s->incomplete=1;
   ctx->after_us=c->after_us;
   uint64_t gen=sho23_binding_find(b,s,c->kind==PSP2_GPUPROF_GXM_VERTEX_BIND?2:3,c->args[0]);
   if(c->kind==PSP2_GPUPROF_GXM_VERTEX_BIND)ctx->vertex=gen;else ctx->fragment=gen;
  }
 }
 if(s->capture){
  if(!was&&s->incomplete){
   Psp2GpuProfCaptureEvent gap={.kind=PSP2_GPUPROF_EVENT_COVERAGE_GAP,.before_us=c->before_us,.after_us=c->after_us,.thread=c->thread};
   psp2GpuProfCaptureRecord(s->capture,&gap,"GXM binding generation unavailable");
  }
  psp2GpuProfCaptureGxmCall(s->capture,c);
 }
}
#endif
