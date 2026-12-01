/* Claude 120: three-lane pool, see claude_pool.h. The same discipline as the
 * SAS voice workers (sas_mt118.inc): checked kernel semaphores, bounded join. */
#include "claude_pool.h"
#include <stdio.h>
#include <stdlib.h>

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include "thread183.h"
typedef SceUID pool_sema;
static int sema_init(pool_sema *s) { *s = sceKernelCreateSema("sho_pool", 0, 0, 1, NULL); return *s < 0 ? -1 : 0; }
static int sema_post(pool_sema *s) { return sceKernelSignalSema(*s, 1) < 0 ? -1 : 0; }
static int sema_wait(pool_sema *s) { return sceKernelWaitSema(*s, 1, NULL) < 0 ? -1 : 0; }
static int sema_join(pool_sema *s) { SceUInt us = 1000000; return sceKernelWaitSema(*s, 1, &us) < 0 ? -1 : 0; }
uint64_t sho_pool_us(void) { return sceKernelGetProcessTimeWide(); }
static unsigned core_bit(void) { const int c = sceKernelGetCpuId(); return c >= 0 && c < 4 ? 1u << c : 0u; }
#elif defined(_WIN32)
#include <windows.h>
typedef HANDLE pool_sema;
static int sema_init(pool_sema *s) { *s = CreateSemaphoreA(NULL, 0, 1, NULL); return *s ? 0 : -1; }
static int sema_post(pool_sema *s) { return ReleaseSemaphore(*s, 1, NULL) ? 0 : -1; }
static int sema_wait(pool_sema *s) { return WaitForSingleObject(*s, INFINITE) == WAIT_OBJECT_0 ? 0 : -1; }
static int sema_join(pool_sema *s) { return WaitForSingleObject(*s, 1000) == WAIT_OBJECT_0 ? 0 : -1; }
static unsigned core_bit(void) { return 0u; }
uint64_t sho_pool_us(void) {
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}
#else
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
typedef sem_t pool_sema;
static int sema_init(pool_sema *s) { return sem_init(s, 0, 0); }
static int sema_post(pool_sema *s) { return sem_post(s); }
static int sema_wait(pool_sema *s) { int rc; while ((rc = sem_wait(s)) != 0 && errno == EINTR) {} return rc ? -1 : 0; }
static int sema_join(pool_sema *s) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 1; int rc;
    while ((rc = sem_timedwait(s, &t)) != 0 && errno == EINTR) {} return rc ? -1 : 0;
}
static unsigned core_bit(void) { return 0u; }
uint64_t sho_pool_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
#endif

typedef struct {
    pool_sema go, done;
    unsigned lane;
    int dead;                 /* its `go` wait failed: it has left */
    int ran;                  /* ran its lane in the current call */
    uint64_t t_start, t_end;  /* its lane's start and end in the current call */
    sho_pool_fn fn;
    void *ctx;
    unsigned dedicated,cores;
    int thread;               /* P71: its kernel thread (Vita) */
} pool_worker;

static pool_worker workers[SHO_POOL_LANES - 1];
static unsigned started;      /* workers[0..started) exist */
static int state;             /* 0 not started, 1 running, -1 none */
static pool_worker palette_worker;
static int palette_state;
unsigned sho_pool_fault_every;
uint32_t sho_pool_core_masks[SHO_POOL_LANES];
static unsigned fault_n;

static void worker_loop(pool_worker *w) {
    for (;;) {
        if (sema_wait(&w->go)) {
            /* Whether a job was posted cannot be told: run nothing, let the
             * caller's join complete, and leave. */
            __atomic_store_n(&w->dead, 1, __ATOMIC_RELEASE);
            sema_post(&w->done);
            return;
        }
        unsigned c = core_bit();
        w->t_start = sho_pool_us();
        w->fn(w->ctx, w->lane);
        w->t_end = sho_pool_us();
        w->cores |= c | core_bit();
        sho_pool_core_masks[w->lane] |= w->cores;
        __atomic_store_n(&w->ran, 1, __ATOMIC_RELEASE);
        if (sema_post(&w->done)) { __atomic_store_n(&w->dead, 1, __ATOMIC_RELEASE); return; }
    }
}

#if defined(__vita__)
static int entry(SceSize args, void *argp) { (void)args; worker_loop(*(pool_worker **)argp); return 0; }
static int spawn(pool_worker *w) {
    /* Claude 231b: shared lanes may also run on CPU1 (the renderer's core, ~40%
     * idle at the truck): on CPU0|CPU2 they queued behind the guest and the
     * other aux threads, 384 us from post to lane start on average. */
    /* Claude 240: CPU2 only. On CPU1 above the renderer (231c) the lanes took
     * its time: p239 worker 57 -> 69 ms/frame, the main thread waiting 4 ms. */
    /* P72 (Claude 2026-10-31): lane 1 on CPU1. P71 A/B at the truck: the
     * renderer now leaves CPU1 ~75% idle (ngx ~10 ms of 43); on CPU1 the
     * particle lanes woke in 134 us instead of 738 (CPU2 also runs audio at
     * 0x60, SAS, present), frame 42.45 vs 42.77 ms. Lane 2 stays on CPU2. */
    const int mask=!w->dedicated&&w->lane==1?SCE_KERNEL_CPU_MASK_USER_1:SCE_KERNEL_CPU_MASK_USER_2;
    /* Claude 231c: shared lanes above the renderer (160) and below audio (0x60):
     * at equal priority a lane on CPU1 waited for the renderer to block. */
    const SceUID t = sho_thread183_create(w->dedicated?"sho_palette":"sho_pool", entry, w->dedicated?0x10000100:0x70, 0x8000, mask);
    w->thread = t;
    return t >= 0 && sceKernelStartThread(t, sizeof w, &w) >= 0 ? 0 : -1;
}
#elif defined(_WIN32)
static DWORD WINAPI entry(LPVOID p) { worker_loop((pool_worker *)p); return 0; }
static int spawn(pool_worker *w) { HANDLE t = CreateThread(NULL, 0x10000, entry, w, 0, NULL); if (!t) return -1; CloseHandle(t); return 0; }
#else
static void *entry(void *p) { worker_loop((pool_worker *)p); return NULL; }
static int spawn(pool_worker *w) { pthread_t t; if (pthread_create(&t, NULL, entry, w)) return -1; pthread_detach(t); return 0; }
#endif

static void start(void) {
    while (started < SHO_POOL_LANES - 1) {
        pool_worker *w = &workers[started];
        w->lane = started + 1;
        if (sema_init(&w->go) || sema_init(&w->done) || spawn(w)) break;
        started++;
    }
    state = started ? 1 : -1;
    fprintf(stderr, "CLAUDE POOL %u of %u workers started\n", started, SHO_POOL_LANES - 1);
}

void sho_log_drain(void) __attribute__((weak));   /* log126.c */
static void palette_start(void){
    pool_worker *w=&palette_worker;w->lane=1;w->dedicated=1;
    palette_state=(sema_init(&w->go)||sema_init(&w->done)||spawn(w))?-1:1;
    fprintf(stderr,"PALETTE WORKER started=%d fixed_CPU2=1 shared_pool_unchanged=1\n",palette_state==1);
}
static void join_or_die(pool_worker *w) {
    for (int tries = 1; sema_join(&w->done); tries++)
        if (tries == 3) {
            fprintf(stderr, "CLAUDE POOL FATAL: join of lane %u failed %d times\n", w->lane, tries);
            fflush(stderr);
            if (sho_log_drain) sho_log_drain();
            abort();
        }
}

/* Per site: calls, then sums and maxima of wake (two workers), lane0..2, join, total. */
typedef struct { uint64_t calls, wake, wake_max, lane[SHO_POOL_LANES], lane_max[SHO_POOL_LANES], join, total, total_max, wakes;unsigned worker_cores; } pool_site;
static pool_site sites[SHO_POOL_SITES];
static void upd(uint64_t *sum, uint64_t *mx, uint64_t v) { *sum += v; if (v > *mx) *mx = v; }

static unsigned pool_run(unsigned site, sho_pool_fn fn, void *ctx,unsigned lanes) {
    const int dedicated=site==SHO_POOL_PALETTE && lanes==2;
    if(dedicated){if(!palette_state)palette_start();}
    else if (!state) start();
    pool_worker *active=dedicated?&palette_worker:workers;
    const unsigned active_count=dedicated?(palette_state==1):started;
    int sent[SHO_POOL_LANES - 1] = {0};
    const uint64_t t0 = sho_pool_us();
    for (unsigned i = 0; i < active_count && i < lanes-1; i++) {
        pool_worker *w = &active[i];
        if (__atomic_load_n(&w->dead, __ATOMIC_ACQUIRE)) continue;
        if (sho_pool_fault_every && ++fault_n % sho_pool_fault_every == 0) continue;
        w->ran = 0;w->fn=fn;w->ctx=ctx;
        sent[i] = sema_post(&w->go) == 0;
    }
    unsigned c = core_bit();
    const uint64_t t1 = sho_pool_us();
    fn(ctx, 0);
    const uint64_t t2 = sho_pool_us();
    sho_pool_core_masks[0] |= c | core_bit();
    pool_site *st = &sites[site < SHO_POOL_SITES ? site : 0];
    upd(&st->lane[0], &st->lane_max[0], t2 - t1);
    unsigned ran = 0;
    for (unsigned i = 0; i < lanes - 1; i++) {
        if (sent[i]) join_or_die(&active[i]);
        /* never posted, or it left without running: its lane runs here */
        if (sent[i] && __atomic_load_n(&active[i].ran, __ATOMIC_ACQUIRE)) {
            ran++;
            const pool_worker *w = &active[i];
            st->worker_cores|=w->cores;
            upd(&st->wake, &st->wake_max, w->t_start > t0 ? w->t_start - t0 : 0); st->wakes++;
            upd(&st->lane[i + 1], &st->lane_max[i + 1], w->t_end - w->t_start);
        } else {
            c = core_bit();
            const uint64_t a = sho_pool_us();
            fn(ctx, i + 1);
            upd(&st->lane[i + 1], &st->lane_max[i + 1], sho_pool_us() - a);
            sho_pool_core_masks[0] |= c | core_bit();   /* caller's cores */
        }
    }
    const uint64_t t3 = sho_pool_us();
    st->calls++; st->join += t3 - t2; upd(&st->total, &st->total_max, t3 - t0);
    return ran;
}
unsigned sho_pool_run(unsigned site,sho_pool_fn fn,void *ctx){return pool_run(site,fn,ctx,SHO_POOL_LANES);}
unsigned sho_pool_run_pair(unsigned site,sho_pool_fn fn,void *ctx){return pool_run(site,fn,ctx,2);}

void sho_pool_report(unsigned long long frame) {
    static const char *const names[SHO_POOL_SITES] = { "field120", "sprite121", "sprite122", "matrix123", "copy147", "palette", "skin239" };
    for (unsigned s = 0; s < SHO_POOL_SITES; s++) {
        pool_site *p = &sites[s];
        if (!p->calls) continue;
        const double n = (double)p->calls, nw = p->wakes ? (double)p->wakes : 1.0;
        fprintf(stderr, "PERF POOL frame=%llu site=%s calls=%llu per_call_us wake=%.1f lane0=%.1f lane1=%.1f lane2=%.1f join=%.1f total=%.1f"
                " max_us wake=%llu lane0=%llu lane1=%llu lane2=%llu total=%llu worker_cores=%u dedicated=%d\n", frame, names[s], (unsigned long long)p->calls,
                p->wake / nw, p->lane[0] / n, p->lane[1] / n, p->lane[2] / n, p->join / n, p->total / n,
                (unsigned long long)p->wake_max, (unsigned long long)p->lane_max[0], (unsigned long long)p->lane_max[1],
                (unsigned long long)p->lane_max[2], (unsigned long long)p->total_max,p->worker_cores,s==SHO_POOL_PALETTE);
        *p = (pool_site){0};
    }
}
