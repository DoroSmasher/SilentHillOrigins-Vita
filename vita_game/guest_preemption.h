#ifndef SHO_GUEST_PREEMPTION_H
#define SHO_GUEST_PREEMPTION_H
#include <stdint.h>
#if defined(SHO_GUEST_PREEMPT) || defined(SHO_GUEST_PREEMPT_PROFILE)
extern unsigned psp_sched_probe_pending;
void psp_sched_probe_preempt(uint32_t pc);
unsigned guest_preempt_hold(void);
void guest_preempt_release(unsigned *previous);
int guest_preempt_held(void);
#define GUEST_PREEMPT_GUARD unsigned guest_preempt_scope __attribute__((cleanup(guest_preempt_release)))=guest_preempt_hold()
#else
#define GUEST_PREEMPT_GUARD ((void)0)
#endif
#ifdef SHO_GUEST_PREEMPT
#define GUEST_PREEMPT_CHECK(pc) do { \
 if(__builtin_expect(__atomic_load_n(&psp_sched_probe_pending,__ATOMIC_RELAXED)!=0,0)) \
  psp_sched_probe_preempt(pc); \
} while(0)
#else
#define GUEST_PREEMPT_CHECK(pc) ((void)0)
#endif
#ifdef SHO_GUEST_PREEMPT_PROFILE
void guest_probe_profile(uint32_t pc);
void guest_probe_stage(unsigned stage);
void guest_probe_token(int slot,uint32_t uid);
void guest_probe_report(void);
void guest_probe_hle(uint32_t nid);
void guest_probe_switch(uint32_t pc,unsigned reason);
#define GUEST_PROBE(pc) do { guest_probe_profile(pc); GUEST_PREEMPT_CHECK(pc); } while(0)
#else
#define GUEST_PROBE(pc) GUEST_PREEMPT_CHECK(pc)
#endif
#endif
