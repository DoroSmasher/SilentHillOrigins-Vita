#ifndef SHO_GUEST_COST_PROFILE_H
#define SHO_GUEST_COST_PROFILE_H
#include "fn82.h"
#include <stdint.h>
enum {GUEST_COST_TICK,GUEST_COST_RENDER,GUEST_COST_HIERARCHY,GUEST_COST_MATRIX,GUEST_COST_MODEL,GUEST_COST_KINDS};
enum {GUEST_COST_CAPACITY=256};
typedef struct {
 uint64_t begin;uint32_t uid;int owner;unsigned kind,tracked,sampled,slot;
} guest_cost_scope;
extern volatile uint32_t guest_cost_token_uid;
extern uint32_t guest_cost_owner_uid;
extern unsigned guest_cost_enabled;
void guest_cost_iteration_begin(void);
guest_cost_scope guest_cost_enter(unsigned kind,uint32_t target,uint32_t message);
void guest_cost_leave(guest_cost_scope *scope);
static inline guest_cost_scope guest_cost_try(unsigned kind,uint32_t target,uint32_t message){
 if(!guest_cost_enabled||guest_cost_token_uid!=guest_cost_owner_uid)return (guest_cost_scope){0};
 return guest_cost_enter(kind,target,message);
}
static inline void guest_cost_cleanup(guest_cost_scope *scope){if(scope->tracked)guest_cost_leave(scope);}
#define GUEST_COST_SCOPE(kind,target) guest_cost_scope guest_cost_auto __attribute__((cleanup(guest_cost_cleanup)))=guest_cost_try(kind,target,0)
#define GUEST_COST_DISPATCH(target,message,body) do { \
 guest_cost_scope gc_scope={0}; \
 if(guest_cost_enabled&&guest_cost_token_uid==guest_cost_owner_uid)gc_scope=guest_cost_enter(GUEST_COST_KINDS,target,message); \
 body;guest_cost_cleanup(&gc_scope); \
} while(0)
#ifdef SHO_GUEST_COST_TEST
typedef struct {unsigned reads,max_reads,live,errors;uint64_t samples,total_us,calls;unsigned entries,overflow;} guest_cost_test_state;
guest_cost_test_state guest_cost_test_snapshot(void);
#endif
#endif
