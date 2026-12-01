/* ---- Claude 118: SAS voice workers (prepare_sas118.py) ----------------------
 *
 * One synchronous __sceSasCore / __sceSasCoreWithMix call renders its voices
 * on the caller and two persistent workers instead of the caller alone. The
 * guest run token never leaves the caller, which blocks until both workers
 * have finished; nothing but voice rendering happens on a worker.
 *
 * - Before any voice state changes, the caller resolves the host span of every
 *   source a voice can read in this call: the current one (re-key fade, sample
 *   loop, pause fade) and, for a pending key-on, the next one. Only spans that
 *   lie wholly in main RAM are taken (no VRAM: its reads go through the access
 *   barrier and observer); anything else renders serially with render().
 *   The worker reads those bytes inside the same synchronous window in which
 *   render() reads them today, with the guest stopped.
 * - A voice is a whole job: key-on with its re-key fade, key-off, pause fade
 *   and the sample loop (sas118_voice_w, generated from render()'s body). Each
 *   job adds into its thread's own four int64 channels; the voices of one
 *   thread are rendered in increasing order, and the channels are summed after
 *   the join. Every contribution is far below 2^40 and there are at most 32,
 *   so int64 sums are exact in any grouping and the reverb, clamps and guest
 *   output that follow see the same numbers as render() gives.
 * - Workers never call a guest memory helper (checked by the generator) and
 *   touch no counters but their own job's statistics.
 * - Waits are kernel semaphores; no spinning. Few busy voices render serially.
 */

#define SAS118_WORKERS 2

#include <stdlib.h>

int sas118_enabled = 1;       /* 0: render() always */
int sas118_min_voices = 4;    /* fewer voices to render in a call: render() */
int sas118_report = 1;        /* PERF SAS118 lines on stderr */
#ifdef SAS118_FAULTS
int sas118_fault_every;       /* test only: every Nth `go` post is taken as failed */
static unsigned s118_fault_n;
#define S118_POST_FAULT() (sas118_fault_every && ++s118_fault_n % (unsigned)sas118_fault_every == 0)
#else
#define S118_POST_FAULT() 0
#endif

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
typedef SceUID s118_sema;
static int s118_sema_init(s118_sema *s) { *s = sceKernelCreateSema("sho_sas118", 0, 0, 1, NULL); return *s < 0 ? -1 : 0; }
static int s118_post(s118_sema *s) { return sceKernelSignalSema(*s, 1) < 0 ? -1 : 0; }
static int s118_wait(s118_sema *s) { return sceKernelWaitSema(*s, 1, NULL) < 0 ? -1 : 0; }
static int s118_join(s118_sema *s) { SceUInt us = 1000000; return sceKernelWaitSema(*s, 1, &us) < 0 ? -1 : 0; }
static uint64_t s118_us(void) { return sceKernelGetProcessTimeWide(); }
#elif defined(_WIN32)
#include <windows.h>
typedef HANDLE s118_sema;
static int s118_sema_init(s118_sema *s) { *s = CreateSemaphoreA(NULL, 0, 1, NULL); return *s ? 0 : -1; }
static int s118_post(s118_sema *s) { return ReleaseSemaphore(*s, 1, NULL) ? 0 : -1; }
static int s118_wait(s118_sema *s) { return WaitForSingleObject(*s, INFINITE) == WAIT_OBJECT_0 ? 0 : -1; }
static int s118_join(s118_sema *s) { return WaitForSingleObject(*s, 1000) == WAIT_OBJECT_0 ? 0 : -1; }
static uint64_t s118_us(void) {
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}
#else
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
typedef sem_t s118_sema;
static int s118_sema_init(s118_sema *s) { return sem_init(s, 0, 0); }
#include <errno.h>
static int s118_post(s118_sema *s) { return sem_post(s); }
static int s118_wait(s118_sema *s) { int rc; while ((rc = sem_wait(s)) != 0 && errno == EINTR) {} return rc ? -1 : 0; }
static int s118_join(s118_sema *s) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 1; int rc;
    while ((rc = sem_timedwait(s, &t)) != 0 && errno == EINTR) {} return rc ? -1 : 0; }
static uint64_t s118_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
#endif

typedef struct {
    int64_t  mix[4][SAS_MAX_GRAIN];
    uint32_t voices;          /* rendered in the last call */
    uint64_t busy_us;         /* first voice taken to last voice finished */
    int      dead;            /* its `go` wait failed: it has left and takes no voice */
    int      task;            /* 0 voices; 1 the reverb's right side (Claude 119) */
    s118_sema go, done;
} sas118_job;

static sas118_job s118_job[SAS118_WORKERS];
static int s118_state;        /* 0 not started, 1 workers running, -1 serial for good */
static int s118_workers;      /* started; worker w < s118_workers exists */
static uint8_t s118_list[SAS_VOICES];
static uint32_t s118_count, s118_samples, s118_next;
static const uint8_t *s118_h[SAS_VOICES], *s118_hn[SAS_VOICES];

static struct {
    uint64_t calls, parallel, few, fallback, voices, busy;
    uint64_t prepare_us, dispatch_join_us, caller_us, reduce_us, render_us, worker_busy_us, total_us;
    uint64_t worker_voices[SAS118_WORKERS], caller_voices, keyons, pauses;
    uint64_t render_all_us, reverb_us, core_us, reverb_on, post_failures, wait_retries;
} s118_stats, s118_interval;

/* Voices of the list, taken one at a time in list order until none is left. */
static uint32_t s118_take(int64_t *const mix[4], int zero_first) {
    uint32_t taken = 0;
    for (;;) {
        const uint32_t k = __atomic_fetch_add(&s118_next, 1u, __ATOMIC_ACQ_REL);
        if (k >= s118_count) return taken;
        if (!taken && zero_first)
            for (int c = 0; c < 4; c++) memset(mix[c], 0, s118_samples * sizeof *mix[c]);
        const uint32_t vi = s118_list[k];
        sas118_voice_w(mix, vi, s118_samples, s118_h[vi], s118_hn[vi]);
        taken++;
    }
}

static void s119_rev_job(sas118_job *j);

static void s118_worker(sas118_job *j) {
    int64_t *const mix[4] = { j->mix[0], j->mix[1], j->mix[2], j->mix[3] };
    for (;;) {
        if (s118_wait(&j->go)) {
            /* Whether this call was dispatched cannot be told: take nothing,
             * say so, and leave. The caller's join still completes. */
            j->voices = 0; j->busy_us = 0;
            __atomic_store_n(&j->dead, 1, __ATOMIC_RELEASE);
            s118_post(&j->done);
            return;
        }
        const uint64_t t0 = s118_us();
        if (j->task) { s119_rev_job(j); j->voices = 0; }
        else j->voices = s118_take(mix, 1);
        j->busy_us = s118_us() - t0;
        if (s118_post(&j->done)) { __atomic_store_n(&j->dead, 1, __ATOMIC_RELEASE); return; }
    }
}

#if defined(__vita__)
#include "thread183.h"
static int s118_entry(SceSize args, void *argp) { (void)args; s118_worker(*(sas118_job **)argp); return 0; }
static int s118_spawn(sas118_job *j) {
    /* Claude 234: as the shared pool (231c): CPU1|CPU2, above the renderer (160)
     * and below audio (0x60). On CPU0|CPU2 at 160 the second worker woke after
     * the caller and the first had taken every voice (voices_w1=0). */
    /* Claude 240: CPU2 only (CPU1 is the renderer's; see claude_pool.c). */
    const SceUID t = sho_thread183_create("sho_sas118", s118_entry, 0x70, 0x8000, SCE_KERNEL_CPU_MASK_USER_2);
    return t >= 0 && sceKernelStartThread(t, sizeof j, &j) >= 0 ? 0 : -1;
}
#elif defined(_WIN32)
static DWORD WINAPI s118_entry(LPVOID p) { s118_worker((sas118_job *)p); return 0; }
static int s118_spawn(sas118_job *j) { HANDLE t = CreateThread(NULL, 0x10000, s118_entry, j, 0, NULL); if (!t) return -1; CloseHandle(t); return 0; }
#else
static void *s118_entry(void *p) { s118_worker((sas118_job *)p); return NULL; }
static int s118_spawn(sas118_job *j) { pthread_t t; if (pthread_create(&t, NULL, s118_entry, j)) return -1; pthread_detach(t); return 0; }
#endif

/* Workers that start are used; one that does not stops the startup there. */
static int s118_start(void) {
    while (s118_workers < SAS118_WORKERS) {
        sas118_job *j = &s118_job[s118_workers];
        if (s118_sema_init(&j->go) || s118_sema_init(&j->done) || s118_spawn(j)) break;
        s118_workers++;
    }
    fprintf(stderr, "SAS118 %d of %d voice workers started%s\n", s118_workers, SAS118_WORKERS,
            s118_workers ? "" : "; rendering serially");
    return s118_workers ? 1 : -1;
}

/* The host bytes of a source a worker may read, or 0 when they cannot be
 * handed out. A source that reads nothing (noise, waves, address 0) needs none. */
static int s118_span(const sas_source *s, const uint8_t **out) {
    *out = NULL;
    if ((s->kind != SRC_VAG && s->kind != SRC_PCM) || !s->addr) return 1;
    const uint64_t len = s->kind == SRC_VAG ? (uint64_t)s->size : (uint64_t)s->size * 2u;
    const uint32_t a = s->addr & PSP_ADDR_MASK;
    if (a < PSP_RAM_BASE || a - PSP_RAM_BASE >= PSP_RAM_SIZE || len > PSP_RAM_SIZE - (a - PSP_RAM_BASE)) return 0;
    if (!len) return 1;
    *out = (const uint8_t *)psp_mem_read_ptr(s->addr, (uint32_t)len);
    return *out != NULL;
}

/* The voices this call touches and their spans; 0 if any span is refused.
 * Reads voice state only. */
static int s118_prepare(uint32_t *busy) {
    s118_count = 0; *busy = 0;
    uint32_t keyons = 0, pauses = 0;
    for (uint32_t vi = 0; vi < SAS_VOICES; vi++) {
        const sas_voice *v = &g_voice[vi];
        if (!v->keyon_pending && !v->keyoff_pending && !v->playing) continue;
        /* the current source is read by a re-key fade, else by a playing voice */
        const int cur = v->keyon_pending ? !v->paused && voice_audible(v) : v->playing;
        s118_h[vi] = s118_hn[vi] = NULL;
        if (cur && !s118_span(&v->src, &s118_h[vi])) return 0;
        if (v->keyon_pending && !s118_span(&v->next, &s118_hn[vi])) return 0;
        s118_list[s118_count++] = (uint8_t)vi;
        if (v->keyon_pending || (v->playing && !v->paused)) ++*busy;
        keyons += v->keyon_pending != 0; pauses += v->paused != 0;
    }
    s118_interval.keyons += keyons; s118_interval.pauses += pauses;
    return 1;
}

static void s118_add(void) {
    s118_stats.calls += s118_interval.calls; s118_stats.parallel += s118_interval.parallel;
    s118_stats.few += s118_interval.few; s118_stats.fallback += s118_interval.fallback;
    s118_stats.post_failures += s118_interval.post_failures;
}

static void s118_maybe_report(void) {
    s118_interval.calls++;
    if (s118_interval.calls < 2048) return;
    s118_add();
    if (sas118_report) {
        const double p = s118_interval.parallel ? (double)s118_interval.parallel : 1.0, c = (double)s118_interval.calls;
        fprintf(stderr, "PERF SAS118 calls=%llu parallel=%llu few=%llu fallback=%llu voices_avg=%.2f busy_avg=%.2f"
                " keyons=%llu paused=%llu per_parallel_us prepare=%.1f dispatch_join=%.1f caller=%.1f reduce=%.1f"
                " render=%.1f worker_busy=%.1f voices_caller=%.2f voices_w0=%.2f voices_w1=%.2f"
                " per_call_us render=%.1f reverb=%.1f output=%.1f core=%.1f total=%.1f reverb_on=%llu"
                " post_failures=%llu wait_retries=%llu\n",
                (unsigned long long)s118_interval.calls, (unsigned long long)s118_interval.parallel,
                (unsigned long long)s118_interval.few, (unsigned long long)s118_interval.fallback,
                s118_interval.voices / c, s118_interval.busy / c,
                (unsigned long long)s118_interval.keyons, (unsigned long long)s118_interval.pauses,
                s118_interval.prepare_us / p, s118_interval.dispatch_join_us / p, s118_interval.caller_us / p,
                s118_interval.reduce_us / p, s118_interval.render_us / p, s118_interval.worker_busy_us / p,
                s118_interval.caller_voices / p, s118_interval.worker_voices[0] / p, s118_interval.worker_voices[1] / p,
                s118_interval.render_all_us / c, s118_interval.reverb_us / c,
                (double)(s118_interval.total_us - s118_interval.render_all_us - s118_interval.reverb_us) / c,
                s118_interval.core_us / c, (s118_interval.total_us + s118_interval.core_us) / c,
                (unsigned long long)s118_interval.reverb_on,
                (unsigned long long)s118_interval.post_failures, (unsigned long long)s118_interval.wait_retries);
    }
    memset(&s118_interval, 0, sizeof s118_interval);
}

/* Post worker w's `go`; 0 when it was not posted (the worker then runs
 * nothing this call and the caller does its share). */
static int s118_send(int w) {
    if (__atomic_load_n(&s118_job[w].dead, __ATOMIC_ACQUIRE)) return 0;
    if (!S118_POST_FAULT() && s118_post(&s118_job[w].go) == 0) return 1;
    s118_interval.post_failures++;
#ifndef SAS118_FAULTS
    s118_state = -1;   /* serial from the next call */
#endif
    return 0;
}

/* Nothing may go on while a dispatched worker can still write its channels,
 * a voice or a reverb line: a join that cannot be confirmed stops the game. */
void sho_log_drain(void) __attribute__((weak));   /* log126.c, Vita only */
static void s118_join_or_die(int w) {
    int tries = 0;
    while (s118_join(&s118_job[w].done)) {   /* 1 s each */
        s118_interval.wait_retries++;
        if (++tries == 3) {
            fprintf(stderr, "SAS118 FATAL: join of worker %d failed %d times\n", w, tries);
            fflush(stderr);
            if (sho_log_drain) sho_log_drain();
            abort();
        }
    }
}

static void sas118_render(int64_t *l, int64_t *r, int64_t *el, int64_t *er, uint32_t samples) {
    if (!sas118_enabled || s118_state < 0) { render(l, r, el, er, samples); return; }
    const uint64_t t0 = s118_us();
    uint32_t busy;
    if (!s118_prepare(&busy)) { s118_interval.fallback++; render(l, r, el, er, samples); return; }
    s118_interval.voices += s118_count; s118_interval.busy += busy;
    if (busy < (uint32_t)sas118_min_voices) { s118_interval.few++; render(l, r, el, er, samples); return; }
    if (!s118_state) s118_state = s118_start();
    if (s118_state < 0) { render(l, r, el, er, samples); return; }

    memset(l,  0, samples * sizeof *l);
    memset(r,  0, samples * sizeof *r);
    memset(el, 0, samples * sizeof *el);
    memset(er, 0, samples * sizeof *er);
    s118_samples = samples;
    __atomic_store_n(&s118_next, 0u, __ATOMIC_RELEASE);
    const uint64_t t1 = s118_us();
    /* A worker whose `go` cannot be posted never runs this call: the voices
     * are taken one by one, so the caller and the others render its share. */
    int sent[SAS118_WORKERS] = {0};
    for (int w = 0; w < s118_workers; w++) sent[w] = s118_send(w);
    int64_t *const mix[4] = { l, r, el, er };
    const uint32_t mine = s118_take(mix, 0);
    const uint64_t t2 = s118_us();
    for (int w = 0; w < s118_workers; w++) if (sent[w]) s118_join_or_die(w);
    const uint64_t t3 = s118_us();
    for (int w = 0; w < s118_workers; w++) {
        if (!sent[w]) continue;
        const sas118_job *j = &s118_job[w];
        s118_interval.worker_voices[w] += j->voices;
        s118_interval.worker_busy_us += j->busy_us;
        if (!j->voices) continue;
        for (uint32_t i = 0; i < samples; i++) {
            l[i] += j->mix[0][i]; r[i] += j->mix[1][i]; el[i] += j->mix[2][i]; er[i] += j->mix[3][i];
        }
    }
    const uint64_t t4 = s118_us();
    s118_interval.parallel++;
    s118_interval.caller_voices += mine;
    s118_interval.prepare_us += t1 - t0;
    s118_interval.caller_us += t2 - t1;
    s118_interval.dispatch_join_us += t3 - t1;
    s118_interval.reduce_us += t4 - t3;
    s118_interval.render_us += t4 - t0;
}

/* Statistics for the differential test. */
void sas118_counts(uint64_t out[5]) {
    s118_add(); memset(&s118_interval, 0, sizeof s118_interval);
    out[0] = s118_stats.calls; out[1] = s118_stats.parallel; out[2] = s118_stats.few; out[3] = s118_stats.fallback;
    out[4] = s118_stats.post_failures;
}

/* ==== SAS119 REVERB ==== */
/* Claude 119: the reverb's two sides at once. rev_side(p, s, ...) reads and
 * writes only side s's lines and APFs (g_rev.line[s], apf1[s], apf2[s]), and
 * the step counter is the same for both, so the right side runs on worker 0
 * while the caller runs the left one; the wet samples are then added to the
 * dry mix exactly as rev_render() adds them, and g_rev.t moves as far. */
static const rev_type *s119_p;
static const int64_t *s119_el, *s119_er;
static uint32_t s119_t0, s119_steps;

/* Claude 164: rev_side() for a whole core with the type's shape as constants
 * (NL lines, NT taps, D2: a second APF), the delays and gains in locals and
 * the line bases resolved once. The same expressions in the same order as
 * rev_side()/rev_apf(), so the same values; only the loop and the lookups
 * through the type change. Shapes: 2/4/APF2 (small to space, pipe), 1/2/APF2
 * (room), 1/1/no APF2 (echo, delay); anything else runs rev_side(). */
int sas164_enabled = 1;
#define S164_SIDE(NAME, NL, NT, D2)                                                       \
static void NAME(const rev_type *p, int s, const int64_t *send, int64_t *y,              \
                 uint32_t t0, uint32_t steps) {                                          \
    const uint32_t m = REV_BUF - 1;                                                      \
    int32_t *const x0 = g_rev.line[s][0], *const x1 = g_rev.line[s][NL > 1 ? 1 : 0];     \
    const uint32_t w0 = (uint32_t)p->line[s][0].wall, q0 = (uint32_t)p->line[s][0].prev;  \
    const uint32_t w1 = (uint32_t)p->line[s][NL > 1 ? 1 : 0].wall;                        \
    const uint32_t q1 = (uint32_t)p->line[s][NL > 1 ? 1 : 0].prev;                        \
    const int32_t wall = p->wall_gain, iir = p->iir;                                     \
    const int32_t *tl[4]; uint32_t td[4]; int32_t tg[4];                                 \
    for (int k = 0; k < NT; k++) {                                                       \
        tl[k] = g_rev.line[s][p->tap[s][k].line];                                        \
        td[k] = (uint32_t)p->tap[s][k].delay; tg[k] = p->tap_gain[p->tap[s][k].gain];    \
    }                                                                                    \
    int32_t *const a1 = g_rev.apf1[s], *const a2 = g_rev.apf2[s];                        \
    const uint32_t d1 = (uint32_t)p->d1[s], d2 = (uint32_t)p->d2;                        \
    const int32_t g1 = p->g1, g2 = p->g2;                                                \
    for (uint32_t k = 0; k < steps; k++) {                                               \
        const uint32_t t = t0 + k;                                                       \
        const int64_t in = shr_floor((int64_t)clamp16(send[2 * k + 1]) * 7936, 15);     \
        {   const int64_t acc = in + shr_floor((int64_t)x0[(t - w0) & m] * wall, 15);   \
            const int64_t prev = x0[(t - q0) & m];                                       \
            x0[t & m] = (int32_t)(shr_floor((acc - prev) * iir, 15) + prev); }           \
        if (NL > 1) {                                                                    \
            const int64_t acc = in + shr_floor((int64_t)x1[(t - w1) & m] * wall, 15);   \
            const int64_t prev = x1[(t - q1) & m];                                       \
            x1[t & m] = (int32_t)(shr_floor((acc - prev) * iir, 15) + prev); }           \
        int64_t sum = 0;                                                                 \
        for (int j = 0; j < NT; j++) sum += (int64_t)tl[j][(t - td[j]) & m] * tg[j];      \
        int64_t v = shr_floor(sum, 15);                                                  \
        {   const int64_t r = a1[(t - d1) & m];                                          \
            const int64_t u = v - shr_floor(g1 * r, 15);                                 \
            a1[t & m] = (int32_t)u; v = shr_floor(g1 * u, 15) + r; }                     \
        if (D2) {                                                                        \
            const int64_t r = a2[(t - d2) & m];                                          \
            const int64_t u = v - shr_floor(g2 * r, 15);                                 \
            a2[t & m] = (int32_t)u; v = shr_floor(g2 * u, 15) + r; }                     \
        y[k] = v;                                                                        \
    }                                                                                    \
}
S164_SIDE(s164_side_244, 2, 4, 1)
S164_SIDE(s164_side_122, 1, 2, 1)
S164_SIDE(s164_side_110, 1, 1, 0)
#undef S164_SIDE

static void s119_side(int s, int64_t *y) {
    const int64_t *send = s ? s119_er : s119_el;
    const rev_type *p = s119_p;
    if (sas164_enabled) {
        if (p->nlines == 2 && p->ntaps == 4 && p->d2) { s164_side_244(p, s, send, y, s119_t0, s119_steps); return; }
        if (p->nlines == 1 && p->ntaps == 2 && p->d2) { s164_side_122(p, s, send, y, s119_t0, s119_steps); return; }
        if (p->nlines == 1 && p->ntaps == 1 && !p->d2) { s164_side_110(p, s, send, y, s119_t0, s119_steps); return; }
    }
    for (uint32_t k = 0; k < s119_steps; k++)
        y[k] = rev_side(p, s, clamp16(send[2 * k + 1]), s119_t0 + k);
}

static void s119_rev_job(sas118_job *j) { s119_side(1, j->mix[0]); }

static void sas119_rev_render(int64_t *l, int64_t *r, const int64_t *el, const int64_t *er, uint32_t n) {
    if (g_rev.type < 0) return;
    if (sas118_enabled && !s118_state) s118_state = s118_start();
    if (!sas118_enabled || s118_state < 0) { rev_render(l, r, el, er, n); return; }
    const rev_type p = rev_params();
    int64_t yl[SAS_MAX_GRAIN / 2];
    int64_t *const yr = s118_job[0].mix[0];   /* idle until the next voice call */
    s119_p = &p; s119_el = el; s119_er = er; s119_t0 = g_rev.t; s119_steps = n / 2;
    s118_job[0].task = 1;
    const int sent = s118_send(0);
    s119_side(0, yl);
    if (sent) s118_join_or_die(0);
    else s119_side(1, yr);                    /* worker 0 was not posted: it is waiting */
    s118_job[0].task = 0;
    g_rev.t = s119_t0 + s119_steps;
    if (!g_rev.von_wet) return;
    for (uint32_t k = 0; k < s119_steps; k++) {
        l[2 * k] += shr_floor(yl[k] * 31 * (int64_t)g_rev.evol_l, 16);
        r[2 * k] += shr_floor(yr[k] * 31 * (int64_t)g_rev.evol_r, 16);
    }
}
