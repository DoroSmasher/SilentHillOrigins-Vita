#ifndef SHO_TARGET_WAIT145_H
#define SHO_TARGET_WAIT145_H
/* A notification remains owned until the diagnostic ring observes completion.
 * Record that completion before the ring reuses the word for another scene.
 * Unknown/untracked writers invalidate the proof and keep the full drain. */
typedef struct { volatile unsigned *address; unsigned value; int completed; } sho_target_fence145;
static inline void sho_target_fence_publish145(sho_target_fence145 *f,volatile unsigned *a,unsigned v){
 *f=(sho_target_fence145){a,v,0};
}
static inline void sho_target_fence_retire145(sho_target_fence145 *f,volatile unsigned *a,unsigned v){
 if(f->address==a&&f->value==v)f->completed=1;
}
static inline void sho_target_fence_invalidate145(sho_target_fence145 *f){*f=(sho_target_fence145){0};}
/* Zero means unknown ownership; caller must use the existing full drain. */
static inline int sho_target_fence_wait145(sho_target_fence145 *f){
 if(!f->address)return 0;
 /* Word readiness is authoritative while this generation owns its slot.
    Avoid a kernel wait when the driver has already completed this writer. */
 if(!f->completed&&*f->address==f->value){__sync_synchronize();f->completed=1;}
 if(!f->completed){
  SceGxmNotification note={f->address,f->value};
  int rc=sceGxmNotificationWait(&note);if(rc<0)return rc;
  f->completed=1;
 }
 return 1;
}
#endif
