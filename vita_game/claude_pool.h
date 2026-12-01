/* Claude 120: a three-lane pool for host-only work inside one guest call.
 *
 * sho_pool_run(fn, ctx) runs fn(ctx, lane) for lanes 0..SHO_POOL_LANES-1 and
 * returns once all of them have finished: lane 0 on the caller, the others on
 * two persistent worker threads. The caller keeps the guest run token and
 * blocks until the join; nothing else runs on a worker. fn must not call guest
 * memory helpers, touch psp_cpu or any counter shared with the caller.
 *
 * A lane whose worker cannot be started or signalled runs on the caller
 * instead, after lane 0, so every lane always runs exactly once. A join that
 * cannot be confirmed (1 s per try, 3 tries) logs and aborts: nothing may go on
 * while a worker can still write its lane's outputs. Waits are kernel
 * semaphores; nothing spins. */
#ifndef SHO_CLAUDE_POOL_H
#define SHO_CLAUDE_POOL_H
#include <stdint.h>

#define SHO_POOL_LANES 3u
typedef void (*sho_pool_fn)(void *ctx, unsigned lane);

/* Call sites, for the timing report (Claude 129). */
enum { SHO_POOL_FIELD, SHO_POOL_SPRITE1, SHO_POOL_SPRITE2, SHO_POOL_MATRIX, SHO_POOL_COPY147, SHO_POOL_PALETTE, SHO_POOL_SKIN, SHO_POOL_SITES };

/* Returns the number of lanes that ran on worker threads (0..2). */
unsigned sho_pool_run(unsigned site, sho_pool_fn fn, void *ctx);
/* Two lanes: caller and one worker. Palette has its own persistent CPU2
 * worker, bound once at creation; shared pool workers never change affinity.
 * CPU1 remains available to the asynchronous renderer. Same fallback/join. */
unsigned sho_pool_run_pair(unsigned site, sho_pool_fn fn, void *ctx);

/* Claude 129: one PERF POOL line per site with calls since the last report:
 * wake = post to a worker's lane start, lane0/lane1/lane2 = each lane's own
 * run time, join = caller's wait after its lane, total = whole call (all
 * averages per call in us; *_max the largest single value). */
void sho_pool_report(unsigned long long frame);
uint64_t sho_pool_us(void);

/* Cores each lane was seen on at its entry and exit (bit n: CPU n), ORed
 * since start; a lane run by the caller counts for lane 0. Never reset here. */
extern uint32_t sho_pool_core_masks[SHO_POOL_LANES];

/* Test only: when nonzero, every Nth worker post is taken as failed. */
extern unsigned sho_pool_fault_every;
#endif
