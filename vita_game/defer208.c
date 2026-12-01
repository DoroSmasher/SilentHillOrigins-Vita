/* Claude 208: deferred vertex producers, see defer208.h. */
#include "defer208.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include "thread183.h"
#include "write_granule.h"
#endif

enum { D208_FREE, D208_FILLING, D208_COMMITTED, D208_WRITTEN };
struct sho_defer208_record {
    uint32_t state, address, count, pins, call;
    uint64_t generation, interior;     /* interior: granules wholly inside the range */
    volatile uint32_t done;
    sho_defer208_fn fn;
    uint8_t params[SHO_DEFER208_PARAMS];
    uint8_t in[SHO_DEFER208_ITEMS * SHO_DEFER208_IN];
    uint8_t out[SHO_DEFER208_ITEMS * SHO_DEFER208_OUT];
};
static sho_defer208_record records[SHO_DEFER208_RECORDS];
static unsigned next_free;
uint32_t sho_defer208_on = 1;
volatile uint32_t sho_defer208_pending;
uint32_t sho_defer208_synchronous;
/* The producer call in progress (0: none). Its records are written only by
   their producer; the GE commands the draw writes next to a vertex buffer
   share its edge granules (256 B write tracking), which is why a whole-range
   generation cannot tell "someone wrote our bytes" from "a command was
   written beside them". Older records compare their interior granules. */
static uint32_t call_seq, call_active;
static unsigned committed;                 /* records in D208_COMMITTED */
static uint32_t committed_lo = UINT32_MAX, committed_hi;   /* bounds of their ranges (reset when none) */
void sho_defer208_call_begin(void) { call_active = ++call_seq ? call_seq : ++call_seq; }
void sho_defer208_call_end(void) { call_active = 0; }
enum { GRANULE = 1u << SHO_WRITE_GRANULE_SHIFT };
static int interior_range(const sho_defer208_record *r, uint32_t *a, uint32_t *n) {
    const uint32_t lo = (r->address + GRANULE - 1u) & ~(GRANULE - 1u), hi = (r->address + r->count * SHO_DEFER208_OUT) & ~(GRANULE - 1u);
    if (hi <= lo) return 0;
    *a = lo; *n = hi - lo; return 1;
}
static uint64_t interior_generation(const sho_defer208_record *r) {
    uint32_t a, n; return interior_range(r, &a, &n) ? psp_mem_range_generation(a, n) : 0;
}
/* Nobody but the producer wrote these bytes since commit. A record too small
   to have an interior granule is trusted only during its own call. */
static int untouched(const sho_defer208_record *r) {
    if (r->call && r->call == call_active) return 1;
    uint32_t a, n; if (!interior_range(r, &a, &n)) return 0;
    return psp_mem_range_generation(a, n) == r->interior;
}
static struct {
    uint64_t records, items, no_slot, lookups, hits, overlaps, written, skipped, cpu0_waits, cpu0_wait_us, consumer_waits, consumer_wait_us;
} st;

static uint64_t now_us(void) {
#if defined(__vita__)
    return sceKernelGetProcessTimeWide();
#else
    return 0;
#endif
}
static void compute(sho_defer208_record *r) {
    for (uint32_t k = 0; k < r->count; k++) r->fn(r->params, r->in + k * SHO_DEFER208_IN, r->out + k * SHO_DEFER208_OUT);
    __atomic_store_n(&r->done, 1u, __ATOMIC_RELEASE);
}

/* ---- worker: a FIFO of committed records, CPU0 producer, one consumer ---- */
static sho_defer208_record *queue[SHO_DEFER208_RECORDS];
static volatile uint32_t q_head, q_tail;      /* head: CPU0 writes; tail: worker writes */
#if defined(__vita__)
static SceUID q_sema = -1;
static int worker_state;                      /* 0 not started, 1 running, -1 none */
static int worker_entry(SceSize args, void *argp) {
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(q_sema, 1, NULL) < 0) { worker_state = -1; return 0; }
        while (q_tail != __atomic_load_n(&q_head, __ATOMIC_ACQUIRE)) {
            sho_defer208_record *r = queue[q_tail % SHO_DEFER208_RECORDS];
            compute(r);
            __atomic_store_n(&q_tail, q_tail + 1u, __ATOMIC_RELEASE);
        }
    }
}
static int worker_start(void) {
    if (worker_state) return worker_state > 0;
    q_sema = sceKernelCreateSema("sho_defer208", 0, 0, 1 << 20, NULL);
    const SceUID t = q_sema < 0 ? -1 : sho_thread183_create("sho_defer208", worker_entry, 0x10000100, 0x4000, SHO_AUX183_MASK);
    worker_state = t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0 ? 1 : -1;
    fprintf(stderr, "DEFER208 worker started=%d\n", worker_state > 0);
    return worker_state > 0;
}
static void worker_post(sho_defer208_record *r) {
    queue[q_head % SHO_DEFER208_RECORDS] = r;
    __atomic_store_n(&q_head, q_head + 1u, __ATOMIC_RELEASE);
    if (sceKernelSignalSema(q_sema, 1) < 0) { while (!__atomic_load_n(&r->done, __ATOMIC_ACQUIRE)) compute(r); }
}
#else
static int worker_start(void) { return 0; }
static void worker_post(sho_defer208_record *r) { compute(r); }
#endif

void sho_defer208_wait(volatile const uint32_t *ready) {
    if (__atomic_load_n(ready, __ATOMIC_ACQUIRE)) return;
    const uint64_t at = now_us();
    while (!__atomic_load_n(ready, __ATOMIC_ACQUIRE)) {
#if defined(__vita__)
        sceKernelDelayThread(20);
#endif
    }
    __atomic_fetch_add(&st.consumer_waits, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st.consumer_wait_us, now_us() - at, __ATOMIC_RELAXED);
}
static void cpu0_wait(sho_defer208_record *r) {
    if (__atomic_load_n(&r->done, __ATOMIC_ACQUIRE)) return;
    const uint64_t at = now_us();
    while (!__atomic_load_n(&r->done, __ATOMIC_ACQUIRE)) {
#if defined(__vita__)
        sceKernelDelayThread(20);
#endif
    }
    st.cpu0_waits++; st.cpu0_wait_us += now_us() - at;
}

static void release_if_idle(sho_defer208_record *r) {
    if (r->state == D208_WRITTEN && !r->pins && __atomic_load_n(&r->done, __ATOMIC_ACQUIRE)) r->state = D208_FREE;
}
sho_defer208_record *sho_defer208_begin(uint32_t address, sho_defer208_fn fn, const void *params, unsigned param_bytes) {
    if (!sho_defer208_on || param_bytes > SHO_DEFER208_PARAMS) return NULL;
    if (!sho_defer208_synchronous && !worker_start()) return NULL;
    for (unsigned n = 0; n < SHO_DEFER208_RECORDS; n++) {
        sho_defer208_record *r = &records[(next_free + n) % SHO_DEFER208_RECORDS];
        release_if_idle(r);
        if (r->state != D208_FREE) continue;
        next_free = (next_free + n + 1) % SHO_DEFER208_RECORDS;
        r->state = D208_FILLING; r->address = address; r->count = 0; r->pins = 0; r->done = 0; r->fn = fn;
        memcpy(r->params, params, param_bytes);
        return r;
    }
    st.no_slot++;
    return NULL;
}
void sho_defer208_add(sho_defer208_record *r, const uint8_t in[SHO_DEFER208_IN]) {
    memcpy(r->in + r->count * SHO_DEFER208_IN, in, SHO_DEFER208_IN); r->count++;
}
unsigned sho_defer208_count(const sho_defer208_record *r) { return r->count; }
const uint8_t *sho_defer208_input(const sho_defer208_record *r, unsigned k) { return r->in + k * SHO_DEFER208_IN; }
void sho_defer208_cancel(sho_defer208_record *r) { r->state = D208_FREE; }
void sho_defer208_commit(sho_defer208_record *r) {
    if (!r->count) { r->state = D208_FREE; return; }
    const uint32_t bytes = r->count * SHO_DEFER208_OUT;
    psp_mem_mark_write(r->address, bytes);
    r->generation = psp_mem_range_generation(r->address, bytes);
    r->interior = interior_generation(r); r->call = call_active;
    r->state = D208_COMMITTED; sho_defer208_pending++; committed++;
    { const uint32_t a = r->address & 0x3FFFFFFFu; if (a < committed_lo) committed_lo = a; if (a + bytes > committed_hi) committed_hi = a + bytes; }
    st.records++; st.items += r->count;
    if (sho_defer208_synchronous) compute(r); else worker_post(r);
}

/* Every 64th record: CPU0 recomputes its first item; a mismatch turns the
   deferred path off for the session (the record itself is still written). */
static uint64_t verified, verify_mismatch;
static void verify(const sho_defer208_record *r) {
    static unsigned n;
    if (++n % 64u || !r->count) return;
    uint8_t out[SHO_DEFER208_OUT];
    r->fn(r->params, r->in, out);
    verified++;
    if (memcmp(out, r->out, SHO_DEFER208_OUT)) {
        verify_mismatch++; sho_defer208_on = 0;
        fprintf(stderr, "DEFER208 VERIFY MISMATCH address=%08X: deferred path off\n", r->address);
    }
}
static void materialize(sho_defer208_record *r) {
    cpu0_wait(r);
    verify(r);
    const uint32_t bytes = r->count * SHO_DEFER208_OUT;
    if (untouched(r) && !psp_mem_write_block(r->address, r->out, bytes)) st.written++;
    else st.skipped++;                         /* newer bytes there: keep them */
    r->state = D208_WRITTEN; sho_defer208_pending--; committed--;
    if (!committed) { committed_lo = UINT32_MAX; committed_hi = 0; }
    release_if_idle(r);
}
int sho_defer208_lookup(uint32_t address, uint32_t bytes, const uint8_t **out, volatile const uint32_t **ready, void **pin,
                        uint64_t *generation) {
    if (!committed) return 0;
    { const uint32_t a = address & 0x3FFFFFFFu; if (a >= committed_hi || a + bytes <= committed_lo) return 0; }
    st.lookups++;
    const uint32_t a = address & 0x3FFFFFFFu, end = a + bytes;
    int hit = 0;
    for (unsigned i = 0; i < SHO_DEFER208_RECORDS; i++) {
        sho_defer208_record *r = &records[i];
        if (r->state != D208_COMMITTED) continue;
        const uint32_t ra = r->address & 0x3FFFFFFFu, re = ra + r->count * SHO_DEFER208_OUT;
        if (re <= a || ra >= end) continue;
        if (ra == a && re == end && !hit && untouched(r)) {
            *out = r->out; *ready = &r->done; *pin = r; *generation = r->generation; r->pins++; hit = 1; continue;
        }
        st.overlaps++; materialize(r);
    }
    if (hit) st.hits++;
    return hit;
}
void sho_defer208_unpin(void *pin) {
    sho_defer208_record *r = pin;
    if (r && r->pins) r->pins--;
    if (r) release_if_idle(r);
}
void sho_defer208_materialize_all(void) {
    if (!sho_defer208_pending) return;
    for (unsigned i = 0; i < SHO_DEFER208_RECORDS; i++) if (records[i].state == D208_COMMITTED) materialize(&records[i]);
}
void sho_defer208_materialize_older(void) {
    if (!sho_defer208_pending) return;
    for (unsigned i = 0; i < SHO_DEFER208_RECORDS; i++)
        if (records[i].state == D208_COMMITTED && __atomic_load_n(&records[i].done, __ATOMIC_ACQUIRE)) materialize(&records[i]);
}
void sho_defer208_report(unsigned long long frame) {
    unsigned used = 0;
    for (unsigned i = 0; i < SHO_DEFER208_RECORDS; i++) used += records[i].state != D208_FREE;
    fprintf(stderr, "PERF DEFER208 frame=%llu on=%u records=%llu items=%llu no_slot=%llu lookups=%llu hits=%llu overlaps=%llu written=%llu skipped=%llu pending=%u used=%u cpu0_waits=%llu cpu0_wait_ms=%.3f consumer_waits=%llu consumer_wait_ms=%.3f verified=%llu verify_mismatch=%llu\n",
            frame, sho_defer208_on, (unsigned long long)st.records, (unsigned long long)st.items, (unsigned long long)st.no_slot,
            (unsigned long long)st.lookups, (unsigned long long)st.hits, (unsigned long long)st.overlaps, (unsigned long long)st.written,
            (unsigned long long)st.skipped, sho_defer208_pending, used, (unsigned long long)st.cpu0_waits, st.cpu0_wait_us / 1000.,
            (unsigned long long)__atomic_load_n(&st.consumer_waits, __ATOMIC_RELAXED),
            __atomic_load_n(&st.consumer_wait_us, __ATOMIC_RELAXED) / 1000., (unsigned long long)verified,
            (unsigned long long)verify_mismatch);
    memset(&st, 0, sizeof st);
}
