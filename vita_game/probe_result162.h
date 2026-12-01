/* Single producer/consumer result channel, independent of the job completion
 * semaphore. The next job starts only after the previous job has joined. */
#ifndef SHO_PROBE_RESULT162_H
#define SHO_PROBE_RESULT162_H
#include <stdint.h>
#include <stdatomic.h>
#define SHO_PROBE162_ADDRESS 0x04000780u
typedef struct {
 _Atomic unsigned ready; /* 0 pending, 1 exact byte, 2 no eligible writer */
 unsigned value;
 unsigned value_alt;
 uint64_t ticket; /* producer-owned; fixed throughout consumer lifetime */
} sho_probe162;
static inline void sho_probe162_begin(sho_probe162 *p,uint64_t ticket){
 p->ticket=ticket;atomic_store_explicit(&p->ready,0,memory_order_relaxed);
}
static inline void sho_probe162_complete(sho_probe162 *p,int valid,unsigned value){
 p->value=value;p->value_alt=0;atomic_store_explicit(&p->ready,valid?1u:2u,memory_order_release);
}
static inline void sho_probe165_complete_pair(sho_probe162 *p,int valid,unsigned value,unsigned alt){
 p->value=value;p->value_alt=alt;atomic_store_explicit(&p->ready,valid?1u:2u,memory_order_release);
}
/* CPU0 owns this snapshot. Capture only AFTER the predecessor job joined,
 * before clearing its ready flag or launching the new CPU1 job. */
typedef struct {uint64_t ticket;unsigned valid;uint8_t bytes[2];} sho_probe165_history;
static inline void sho_probe165_snapshot(sho_probe165_history *h,const sho_probe162 *p,
                                         uint64_t next,int eligible){
 h->ticket=next;h->valid=eligible&&p->ticket&&next==p->ticket+1&&
  atomic_load_explicit(&p->ready,memory_order_acquire)==1;
 if(h->valid){h->bytes[0]=(uint8_t)p->value;h->bytes[1]=(uint8_t)p->value_alt;}
}
static inline int sho_probe165_read(const sho_probe165_history *h,uint64_t ticket,
                                    uint32_t address,uint32_t fn,uint8_t *value){
 if(!h->valid||!ticket||h->ticket!=ticket||fn!=0x088EBF08u)return 0;
 if(address!=SHO_PROBE162_ADDRESS&&address!=SHO_PROBE162_ADDRESS+4)return 0;
 *value=h->bytes[(address-SHO_PROBE162_ADDRESS)/4];return 1;
}
static inline int sho_probe162_read(sho_probe162 *p,uint64_t ticket,uint8_t *value,
                                   void (*wait)(void)){
 if(!ticket||ticket!=p->ticket)return 0;
 unsigned ready=atomic_load_explicit(&p->ready,memory_order_acquire);
 if(!ready){wait();ready=atomic_load_explicit(&p->ready,memory_order_acquire);}
 if(ready!=1)return 0;
 *value=(uint8_t)p->value;return 1;
}
#endif
