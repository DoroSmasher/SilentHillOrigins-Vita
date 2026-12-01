/* Single consumer, two INPUT banks. publish must transfer the descriptor with
 * release ordering; wait must acquire its completion. The consumer reads only
 * its descriptor, never this producer's counters or the other bank. No queue
 * lock, no per-vertex synchronization and no guest-memory borrow after publish.
 * Backend/VRAM ownership is supplied by the host adapter, not assumed here. */
#ifndef SHO_PRIM_QUEUE161_H
#define SHO_PRIM_QUEUE161_H
#include "prim_inputs161.h"
typedef struct {
 const sho_prim161_bank *bank;
 const sho_prim161_record *records;
 unsigned count;
 uint64_t ticket;
} sho_prim161_batch;
typedef struct {
 sho_prim161_bank banks[2];
 sho_prim161_record *records[2];
 unsigned record_capacity,producer,count;
 int pending;
 uint64_t next_ticket;
 void *host;
 void (*publish)(void*,sho_prim161_batch);
 void (*wait)(void*);
} sho_prim161_queue;
static inline sho_prim161_record *sho_prim161_queue_record(sho_prim161_queue *q){
 if(q->count>=q->record_capacity)return NULL;
 return q->records[q->producer]+q->count;
}
static inline void sho_prim161_queue_commit(sho_prim161_queue *q){q->count++;}
static inline void sho_prim161_queue_wait(sho_prim161_queue *q){
 if(!q->pending)return;
 q->wait(q->host);q->pending=0;
}
static inline int sho_prim161_queue_publish(sho_prim161_queue *q){
 if(!q->count)return 0;
 if(!q->publish||!q->wait||q->count>q->record_capacity)return -1;
 /* The other bank becomes the next producer bank only after the old ticket
    completes. Publishing A does not wait for A, so B can be prepared now. */
 sho_prim161_queue_wait(q);
 unsigned submitted=q->producer;
 sho_prim161_batch batch={q->banks+submitted,q->records[submitted],q->count,++q->next_ticket};
 q->producer^=1u;q->count=0;
 sho_prim161_bank *next=q->banks+q->producer;
 sho_prim161_reset(next);
 q->pending=1;q->publish(q->host,batch);return 1;
}
#endif
