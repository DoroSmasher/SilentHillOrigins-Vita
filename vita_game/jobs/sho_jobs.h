/* sho_jobs: fork-join inside a frame phase across CPU0 (the game thread), CPU1 and CPU2 (2026-11-20).
 *
 * sho_jobs_run(fn, ctx, n): fn(ctx, i) for every i in [0, n), the items taken one at a time by the game thread and two
 * workers ("sho_job1" on CPU1, "sho_job2" on CPU2); returns when all n are done (their writes visible to the caller).
 * Rules for fn: native C only — no psp_cpu, no psp_func_* / psp_dispatch (guest code has one register file), no game
 * message sends, no allocation in the game's heap; item i writes only item i's own data. What must stay serial goes into
 * the caller's own queue and is applied after sho_jobs_run returns.
 * The game thread only; not re-entrant (a fn may not call sho_jobs_run). With the jobs off (sho_jobs_on = 0, debug A/B)
 * or n < 2 everything runs inline on the caller, in order. */
#ifndef SHO_JOBS_H
#define SHO_JOBS_H
typedef void (*sho_job_fn)(void *ctx, unsigned i);
void sho_jobs_start(void);                                 /* the two workers, once (idempotent) */
void sho_jobs_run(sho_job_fn fn, void *ctx, unsigned n);   /* fork-join; the caller works too */
extern volatile int sho_jobs_on;                           /* 1 = spread over the 3 cores, 0 = inline (A/B) */
#endif
