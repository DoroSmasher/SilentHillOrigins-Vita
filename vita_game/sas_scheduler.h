#ifndef SHO_SAS_SCHEDULER_H
#define SHO_SAS_SCHEDULER_H
#include <stdint.h>
/* Native-job wait, distinct from a PSP timed/kernel-object wait. The predicate
 * must read synchronized host state, without guest/scheduler calls or lock
 * cycles: it runs under the scheduler lock. A native
 * worker publishes completion then calls external_notify; it never changes
 * guest state. Readiness is collected at scheduling points. With no runnable
 * guest, wait in host time before advancing virtual guest deadlines. */
typedef int (*psp_sched_external_ready)(void *context);
enum {
    PSP_EXTERNAL_NONE, PSP_EXTERNAL_THREADING, PSP_EXTERNAL_DISPATCH,
    PSP_EXTERNAL_CONTEXT, PSP_EXTERNAL_OWNER, PSP_EXTERNAL_REASON_COUNT
};
typedef struct {
    uint64_t other_guest_cpu_ns, off_token_ns;
    int cpu_time_supported, parked, fallback_reason;
} psp_sched_external_stats;
int psp_sched_wait_external(psp_sched_external_ready ready, void *context,
                            const char *what, uint64_t host_deadline_ns,
                            psp_sched_external_stats *stats);
void psp_sched_external_notify(void);
int psp_sched_external_can_wait(void);
#endif
