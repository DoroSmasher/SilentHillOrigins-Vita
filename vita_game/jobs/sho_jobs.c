/* sho_jobs: see sho_jobs.h.
 * One batch at a time (the game thread is the only caller). A batch is published by a generation number; each worker
 * waits on its own semaphore, takes items with an atomic counter, and counts itself out. After its last item a worker
 * keeps polling for a new batch for a short while (SPIN_US) before sleeping again, so the many small batches of one
 * frame phase do not each pay a wake-up. The caller takes items too and then waits until the workers are out
 * (polling: batches are short). Workers: CPU1 and CPU2 (CPU3 is the system's), priority above the render threads (A0)
 * and below audio (60): a batch is on the game thread's critical path and short. */
#include <stdint.h>
#include <stdio.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include "sho_jobs.h"

#define WORKERS 2u
#define SPIN_US 150u
#define PRIORITY 0x90

volatile int sho_jobs_on = 1;
static struct {
    sho_job_fn fn; void *ctx; uint32_t n;
    uint32_t next __attribute__((aligned(64)));   /* the next item to take */
    uint32_t gen __attribute__((aligned(64)));    /* the batch number (0 = none yet) */
    uint32_t slot[WORKERS] __attribute__((aligned(64)));   /* per worker: the last batch it was counted for (it, or the caller on its behalf) */
    uint32_t done[WORKERS] __attribute__((aligned(64)));   /* per worker: the last batch it finished taking items from */
} J;
static SceUID sem[WORKERS] = { -1, -1 };
static int started;
/* vrw206: how many workers take items. CPU2 also runs the audio engine (priority 0x60, above the workers) and the present
 * thread: its worker took ~15% of the items and the caller waited for it (fight bench: 0.33 ms a tick). Default 1 (CPU1
 * only: the caller and CPU1 share every batch); ux0:data/sho_native/jobs_cpu2.txt "1" = both (the old way). */
static unsigned active = 1u;
/* vrw209: CPU2's worker runs above the audio engine (0x60): audio no longer preempts it inside a batch (the caller waited
 * for it, vrw206). Audio mixes the next 21.3 ms block while the port plays the current one (audio.c, ~5.6 ms a block), so
 * a batch of at most ~1 ms in front of it leaves it ~15 ms of room; PERF AUDIO223 late_over_21ms shows any miss.
 * jobs_cpu2.txt: absent = CPU1 + CPU2 (CPU2 at PRIORITY_CPU2), "0" = CPU1 only (vrw206), "1" = both at PRIORITY (old). */
#define PRIORITY_CPU2 0x50
static int prio_cpu2 = PRIORITY_CPU2;
static struct { uint64_t batches, items, by[WORKERS + 1u], wait_us, run_us, inline_; } JS;
/* vrw202 (diagnostic): never reset, read by callers around their own batches (fx_mc.c PERF FXMODE): the caller's join wait
 * and the items each thread took (0 the caller, 1 CPU1, 2 CPU2) */
volatile uint64_t sho_jobs_wait_total_us, sho_jobs_taken_total[WORKERS + 1u];

static void take_items(unsigned who){
    const sho_job_fn fn = J.fn; void *const ctx = J.ctx; const uint32_t n = J.n;
    for (;;) {
        const uint32_t i = __atomic_fetch_add(&J.next, 1u, __ATOMIC_ACQ_REL);
        if (i >= n) break;
        fn(ctx, i);
        JS.by[who]++;   /* per-slot counter: only this thread writes it */
        sho_jobs_taken_total[who]++;   /* vrw202: same, never reset */
    }
}
/* a batch g: whoever moves slot[w] from g-1 to g first decides: the worker (it takes items and then marks done[w] = g)
 * or the caller after its own items (the worker had not started: nothing to wait for) */
static int worker(SceSize args, void *argp){
    (void)args;
    const unsigned w = (unsigned)(uintptr_t)*(void **)argp;
    for (;;) {
        uint32_t g = __atomic_load_n(&J.gen, __ATOMIC_ACQUIRE);
        if (__atomic_load_n(&J.slot[w], __ATOMIC_ACQUIRE) == g) {   /* nothing new for this worker: spin a little, then sleep */
            const uint64_t t0 = sceKernelGetProcessTimeWide();
            while ((g = __atomic_load_n(&J.gen, __ATOMIC_ACQUIRE)) == __atomic_load_n(&J.slot[w], __ATOMIC_ACQUIRE) && sceKernelGetProcessTimeWide() - t0 < SPIN_US) {}
            if (g == __atomic_load_n(&J.slot[w], __ATOMIC_ACQUIRE)) { if (sceKernelWaitSema(sem[w], 1, NULL) < 0) return 0; continue; }
        }
        uint32_t expect = g - 1u;
        if (!__atomic_compare_exchange_n(&J.slot[w], &expect, g, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;   /* the caller took it */
        take_items(w + 1u);
        __atomic_store_n(&J.done[w], g, __ATOMIC_RELEASE);
    }
}
void sho_jobs_start(void){
    if (started) return;
    started = 1;
    {   /* vrw206 */
        FILE *f = fopen("ux0:data/sho_native/jobs_cpu2.txt", "rb");
        int c = -1;
        if (f) { c = fgetc(f); fclose(f); }
        /* vrw210: CPU1 only again by default; the vrw209 fight bench with CPU2 above audio was ~1 ms slower in fights and
         * +0.5 ms in every phase. "2" = CPU2 above audio (vrw209), "1" = CPU2 at PRIORITY (old) */
        active = c == '1' || c == '2' ? WORKERS : 1u;
        prio_cpu2 = c == '1' ? PRIORITY : PRIORITY_CPU2;
        fprintf(stderr, "SHO JOBS active_workers=%u cpu2_priority=%X (ux0:data/sho_native/jobs_cpu2.txt absent = CPU1 only, 2 = CPU1+CPU2 above audio, 1 = CPU1+CPU2 at %X)\n",
                active, (unsigned)prio_cpu2, (unsigned)PRIORITY);
    }
    for (unsigned w = 0; w < active; w++) {   /* vrw206: an inactive worker is never made (it would take items of a batch nobody waits for) */
        char name[16]; snprintf(name, sizeof name, "sho_job%u", w + 1u);
        sem[w] = sceKernelCreateSema(name, 0, 0, 1, NULL);
        const int mask = w == 0 ? SCE_KERNEL_CPU_MASK_USER_1 : SCE_KERNEL_CPU_MASK_USER_2;
        const int prio = w == 0 ? PRIORITY : prio_cpu2;
        const SceUID t = sceKernelCreateThread(name, worker, prio, 32u * 1024u, 0, mask, NULL);
        void *arg = (void *)(uintptr_t)w;
        if (sem[w] < 0 || t < 0 || sceKernelStartThread(t, sizeof arg, &arg) < 0) {
            fprintf(stderr, "SHO JOBS worker %u refused sem=%08X thread=%08X: jobs run inline\n", w + 1u, (unsigned)sem[w], (unsigned)t);
            sho_jobs_on = 0; return;
        }
        fprintf(stderr, "SHO JOBS worker %s tid=%08X priority=%X mask=%X\n", name, (unsigned)t, (unsigned)prio, (unsigned)mask);
    }
}
void sho_jobs_run(sho_job_fn fn, void *ctx, unsigned n){
    if (!n) return;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    if (!sho_jobs_on || !started || n < 2u) {
        for (unsigned i = 0; i < n; i++) fn(ctx, i);
        JS.inline_++; JS.items += n; JS.run_us += sceKernelGetProcessTimeWide() - t0;
        return;
    }
    J.fn = fn; J.ctx = ctx; J.n = n;
    __atomic_store_n(&J.next, 0u, __ATOMIC_RELAXED);
    const uint32_t g = __atomic_add_fetch(&J.gen, 1u, __ATOMIC_ACQ_REL);   /* publishes fn, ctx, n, next */
    for (unsigned w = 0; w < active; w++) sceKernelSignalSema(sem[w], 1);   /* a spinning worker leaves the count at 1: harmless */
    take_items(0u);
    const uint64_t tw = sceKernelGetProcessTimeWide();
    for (unsigned w = 0; w < active; w++) {
        uint32_t expect = g - 1u;
        if (__atomic_compare_exchange_n(&J.slot[w], &expect, g, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;   /* it never started: done */
        while (__atomic_load_n(&J.done[w], __ATOMIC_ACQUIRE) != g) {}   /* it is taking items: wait for its last one */
    }
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    JS.batches++; JS.items += n; JS.wait_us += t1 - tw; JS.run_us += t1 - t0;
    sho_jobs_wait_total_us += t1 - tw;   /* vrw202 */
    if (JS.batches % 3000u == 0u) {
        fprintf(stderr, "SHO JOBS batches=%llu inline=%llu items=%llu cpu0=%llu cpu1=%llu cpu2=%llu run_ms=%.3f join_wait_ms=%.3f\n",
                (unsigned long long)JS.batches, (unsigned long long)JS.inline_, (unsigned long long)JS.items, (unsigned long long)JS.by[0],
                (unsigned long long)JS.by[1], (unsigned long long)JS.by[2], JS.run_us / 1000.0, JS.wait_us / 1000.0);
        JS.inline_ = JS.items = JS.by[0] = JS.by[1] = JS.by[2] = JS.wait_us = JS.run_us = 0;
    }
}
