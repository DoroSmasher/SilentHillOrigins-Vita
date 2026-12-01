/* One writer, one observer. The observer never touches a GXM context. */
#ifndef SHO_GXM_PROGRESS_H
#define SHO_GXM_PROGRESS_H
#include <stdatomic.h>
typedef struct {
 atomic_uint sequence,draw,scene,scale,mode;
 _Atomic(const char *) operation;
} sho_progress;
typedef struct {unsigned sequence,draw,scene,scale,mode;const char *operation;} sho_progress_snapshot;
static void sho_progress_mark(sho_progress *p,const char *op,unsigned draw,unsigned scene,unsigned scale,unsigned mode){
 atomic_fetch_add_explicit(&p->sequence,1,memory_order_acq_rel);
 atomic_store_explicit(&p->operation,op,memory_order_relaxed);
 atomic_store_explicit(&p->draw,draw,memory_order_relaxed);
 atomic_store_explicit(&p->scene,scene,memory_order_relaxed);
 atomic_store_explicit(&p->scale,scale,memory_order_relaxed);
 atomic_store_explicit(&p->mode,mode,memory_order_relaxed);
 atomic_fetch_add_explicit(&p->sequence,1,memory_order_release);
}
static int sho_progress_read(const sho_progress *p,sho_progress_snapshot *s){
 unsigned seq=atomic_load_explicit(&p->sequence,memory_order_acquire);if(seq&1)return 0;
 s->sequence=seq;s->operation=atomic_load_explicit(&p->operation,memory_order_relaxed);
 s->draw=atomic_load_explicit(&p->draw,memory_order_relaxed);
 s->scene=atomic_load_explicit(&p->scene,memory_order_relaxed);
 s->scale=atomic_load_explicit(&p->scale,memory_order_relaxed);
 s->mode=atomic_load_explicit(&p->mode,memory_order_relaxed);
 atomic_thread_fence(memory_order_acquire);
 return atomic_load_explicit(&p->sequence,memory_order_relaxed)==seq;
}
#endif
