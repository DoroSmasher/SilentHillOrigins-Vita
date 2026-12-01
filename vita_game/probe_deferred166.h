#ifndef SHO_PROBE_DEFERRED166_H
#define SHO_PROBE_DEFERRED166_H
#include <stdint.h>
#include <stdatomic.h>
/* Owned by CPU1. GPU storage may be sampled only while the captured writer
 * remains the latest writer; a recycled notification word alone is no proof. */
typedef struct {
 const uint32_t *pixels;volatile unsigned *word;unsigned value,scale,width;
} sho_probe166_sample;
static inline int sho_probe166_try(const sho_probe166_sample *p,
 const uint32_t *live_pixels,volatile unsigned *live_word,unsigned live_value,
 int live_completed,uint8_t pair[2]){
 if(!p->pixels||!p->word||p->pixels!=live_pixels||p->word!=live_word||p->value!=live_value)return 0;
 if((p->scale!=1&&p->scale!=2)||p->width<482*p->scale)return 0;
 if(!live_completed&&*p->word!=p->value)return 0;
 atomic_thread_fence(memory_order_acquire);
 pair[0]=(uint8_t)p->pixels[480*p->scale];pair[1]=(uint8_t)p->pixels[481*p->scale];
 return 1;
}
#endif
