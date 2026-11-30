/* FNPROF sampler and report (fnprof.h). Diagnostic, SHO_FNPROF=1 builds only. */
#include "fnprof.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#ifndef SCE_SEEK_SET
#define SCE_SEEK_SET 0
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

sho_fp_stack sho_fp[32];
uint32_t *sho_fp_calls;
extern volatile uint32_t sho_prof_hle;
extern volatile uint64_t sho_prof_iter_seq __attribute__((weak)), sho_prof_iter_us __attribute__((weak));

#define FP_PERIOD_US 250u
#define FP_REPORT_US 2000000ull   /* a window every 2 s, appended to fnprof.log; the session every 10 windows to fnprof_total.log */
#define FP_SLOW_US 22000u
#define FP_FAST_US 17500u
enum { C_SLOW, C_MID, C_FAST, C_ALL, C_N };   /* frame classes; C_ALL = every frame of the game thread */

/* one game function (or pseudo: 0xEE0000xx = the guest thread of slot xx, 0xEEFFFFFF = no guest thread running) */
typedef struct {
    uint32_t fn, stamp, touched;
    uint64_t cur_in, cur_self;                     /* this frame, us */
    uint64_t in[C_N], self[C_N];                   /* this report window */
    uint64_t tin[C_N], tself[C_N];                 /* the whole session */
    uint32_t calls_seen;                           /* calls counter at the window start */
    uint64_t wcalls, tcalls;                       /* calls in the window / session */
} fp_fn;
#define FP_SLOTS 8192u
static fp_fn T[FP_SLOTS];
static unsigned t_used, t_full;
/* HLE (firmware calls the runtime implements): time with the guest thread inside one, by NID */
typedef struct { uint32_t nid; uint64_t cur, in[C_N], tin[C_N]; uint32_t touched; } fp_hle;
#define FP_HLE 512u
static fp_hle H[FP_HLE];
static uint32_t touched_fn[FP_SLOTS], touched_hle[FP_HLE];
static unsigned n_touched, n_touched_hle;
static uint64_t frames[C_N], tframes[C_N], frame_us[C_N], tframe_us[C_N];
static uint64_t cur_samples, samples, tsamples, deep, tdeep, lost_us, tlost_us;

static fp_fn *fn_get(uint32_t fn) {
    unsigned h = (fn * 2654435761u) >> 19;
    for (unsigned k = 0; k < 64u; k++) {
        fp_fn *e = &T[(h + k) & (FP_SLOTS - 1u)];
        if (e->fn == fn) return e;
        if (!e->fn) { e->fn = fn; t_used++; return e; }
    }
    t_full++;
    return NULL;
}
static fp_hle *hle_get(uint32_t nid) {
    unsigned h = (nid * 2654435761u) >> 23;
    for (unsigned k = 0; k < 32u; k++) {
        fp_hle *e = &H[(h + k) & (FP_HLE - 1u)];
        if (e->nid == nid) return e;
        if (!e->nid) { e->nid = nid; return e; }
    }
    return NULL;
}
static void touch(fp_fn *e) { if (!e->touched) { e->touched = 1; touched_fn[n_touched++] = (uint32_t)(e - T); } }

static uint32_t sample_id;
static void sample(uint64_t dt) {
    const int slot = sho_prof_slot;
    sample_id++;
    cur_samples++;
    if (slot < 0 || slot >= 32) { fp_fn *e = fn_get(0xEEFFFFFFu); if (e) { touch(e); e->cur_in += dt; e->cur_self += dt; } return; }
    const sho_fp_stack *s = &sho_fp[slot];
    uint32_t n = s->n;
    __asm__ volatile("" ::: "memory");
    if (n > SHO_FP_DEPTH) { n = SHO_FP_DEPTH; deep++; }
    uint32_t st[SHO_FP_DEPTH];
    for (uint32_t i = 0; i < n; i++) st[i] = s->e[i];
    fp_fn *th = fn_get(0xEE000000u | (uint32_t)slot);
    if (th) { touch(th); th->cur_in += dt; if (!n) th->cur_self += dt; }
    for (uint32_t i = 0; i < n; i++) {
        fp_fn *e = fn_get(st[i]);
        if (!e) continue;
        touch(e);
        if (e->stamp != sample_id) { e->stamp = sample_id; e->cur_in += dt; }   /* recursion: once a sample */
        if (i + 1u == n) e->cur_self += dt;
    }
    const uint32_t nid = sho_prof_hle;
    if (nid) { fp_hle *h = hle_get(nid); if (h) { if (!h->touched) { h->touched = 1; touched_hle[n_touched_hle++] = (uint32_t)(h - H); } h->cur += dt; } }
}
/* the game thread finished an iteration of gap us: this frame's samples go to its class */
/* vrw199: one line per frame longer than FP_HITCH_US (a freeze): the frame's top functions by
 * inclusive and by self time, so a hitch is named without a tour. At most FP_HITCH_MAX a session. */
#define FP_HITCH_US 80000u
#define FP_HITCH_MAX 400u
static unsigned hitches;
static void hitch_top(uint64_t gap, int self) {
    enum { K = 14 };
    unsigned best[K]; uint64_t bv[K]; unsigned nb = 0;
    for (unsigned i = 0; i < n_touched; i++) {
        const fp_fn *e = &T[touched_fn[i]];
        if ((e->fn & 0xFF000000u) == 0xEE000000u) continue;   /* the thread pseudo-entries */
        const uint64_t v = self ? e->cur_self : e->cur_in;
        if (v < 500u) continue;
        unsigned k = nb < K ? nb++ : K;
        if (k == K) { if (v <= bv[K - 1]) continue; k = K - 1; }
        while (k > 0 && bv[k - 1] < v) { bv[k] = bv[k - 1]; best[k] = best[k - 1]; k--; }
        bv[k] = v; best[k] = touched_fn[i];
    }
    char line[640]; int o = snprintf(line, sizeof line, "FNPROF HITCH%s frame_ms=%.1f n=%u", self ? "S" : "I", (double)gap / 1000.0, hitches);
    for (unsigned k = 0; k < nb && o > 0 && o < (int)sizeof line - 24; k++)
        o += snprintf(line + o, sizeof line - (size_t)o, " %08X=%.1f", (unsigned)T[best[k]].fn, (double)bv[k] / 1000.0);
    fprintf(stderr, "%s\n", line);
}
static void frame_end(uint64_t gap) {
    const int pause = gap >= 1000000u;
    const int cls = pause ? -1 : gap >= FP_SLOW_US ? C_SLOW : gap < FP_FAST_US ? C_FAST : C_MID;
    if (!pause && gap >= FP_HITCH_US && hitches < FP_HITCH_MAX) { hitch_top(gap, 0); hitch_top(gap, 1); hitches++; }
    if (cls >= 0) { frames[cls]++; frames[C_ALL]++; frame_us[cls] += gap; frame_us[C_ALL] += gap; }
    for (unsigned i = 0; i < n_touched; i++) {
        fp_fn *e = &T[touched_fn[i]];
        if (cls >= 0) { e->in[cls] += e->cur_in; e->self[cls] += e->cur_self; e->in[C_ALL] += e->cur_in; e->self[C_ALL] += e->cur_self; }
        e->cur_in = e->cur_self = 0; e->touched = 0;
    }
    for (unsigned i = 0; i < n_touched_hle; i++) {
        fp_hle *h = &H[touched_hle[i]];
        if (cls >= 0) { h->in[cls] += h->cur; h->in[C_ALL] += h->cur; }
        h->cur = 0; h->touched = 0;
    }
    n_touched = n_touched_hle = 0;
    samples += cur_samples; cur_samples = 0;
}

static char buf[1u << 20];
static unsigned used;
static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void put(const char *fmt, ...) {
    if (used + 256u > sizeof buf) return;
    va_list ap; va_start(ap, fmt);
    const int k = vsnprintf(buf + used, sizeof buf - used, fmt, ap);
    va_end(ap);
    if (k > 0) used += (unsigned)k < sizeof buf - used ? (unsigned)k : 0u;
}
static int by_key(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? 1 : x > y ? -1 : 0;
}
typedef struct { double key; unsigned i; } fp_order;
static fp_order ord[FP_SLOTS];
static double per(uint64_t us, uint64_t n) { return n ? (double)us / 1000.0 / (double)n : 0.0; }
/* one list: the functions of the window (w = 1) or the session, by inclusive time per frame of all
 * frames, the first 400; then those that grow most from fast to slow frames not already listed */
static void report_list(int w, const char *tag) {
    const uint64_t *fr = w ? frames : tframes;
    unsigned n = 0;
    for (unsigned i = 0; i < FP_SLOTS; i++) {
        const fp_fn *e = &T[i];
        if (!e->fn) continue;
        const uint64_t *in = w ? e->in : e->tin;
        if (!in[C_ALL]) continue;
        ord[n].key = (double)in[C_ALL]; ord[n].i = i; n++;
    }
    qsort(ord, n, sizeof *ord, by_key);
    static uint8_t listed[FP_SLOTS];
    memset(listed, 0, sizeof listed);
    unsigned first = n < 400u ? n : 400u;
    if (w) {   /* a window: by inclusive time, down to 0.01 ms a frame, at most 350 */
        first = 0;
        while (first < n && first < 350u && per(T[ord[first].i].in[C_ALL], fr[C_ALL]) >= 0.01) first++;
        n = first;
    }
    for (unsigned k = 0; k < n; k++) {
        if (k >= first) {   /* growth slow - fast */
            const fp_fn *e = &T[ord[k].i];
            const uint64_t *in = w ? e->in : e->tin;
            ord[k].key = per(in[C_SLOW], fr[C_SLOW]) - per(in[C_FAST], fr[C_FAST]);
        }
    }
    if (n > first) qsort(ord + first, n - first, sizeof *ord, by_key);
    for (unsigned k = 0; k < n && k < first + 150u; k++) {
        const fp_fn *e = &T[ord[k].i];
        if (k >= first && ord[k].key < 0.005) break;
        const uint64_t *in = w ? e->in : e->tin, *se = w ? e->self : e->tself;
        const uint64_t calls = w ? e->wcalls : e->tcalls;
        put("%s %08X in %.3f %.3f %.3f self %.3f %.3f %.3f calls %.1f us_call %.2f\n", tag, (unsigned)e->fn,
            per(in[C_SLOW], fr[C_SLOW]), per(in[C_FAST], fr[C_FAST]), per(in[C_ALL], fr[C_ALL]),
            per(se[C_SLOW], fr[C_SLOW]), per(se[C_FAST], fr[C_FAST]), per(se[C_ALL], fr[C_ALL]),
            fr[C_ALL] ? (double)calls / (double)fr[C_ALL] : 0.0, calls ? (double)in[C_ALL] / (double)calls : 0.0);
    }
    for (unsigned i = 0; i < FP_HLE; i++) {
        const fp_hle *h = &H[i];
        const uint64_t *in = w ? h->in : h->tin;
        if (!h->nid || per(in[C_ALL], fr[C_ALL]) < 0.005) continue;
        put("%sH %08X in %.3f %.3f %.3f\n", tag, (unsigned)h->nid, per(in[C_SLOW], fr[C_SLOW]), per(in[C_FAST], fr[C_FAST]), per(in[C_ALL], fr[C_ALL]));
    }
}
static unsigned windows;
static void write_all(SceUID fd){ unsigned done = 0; while (done < used) { const int rc = sceIoWrite(fd, buf + done, used - done); if (rc <= 0) break; done += (unsigned)rc; } }
static void report(SceUID fd, uint64_t now, uint64_t t0) {
    /* calls since the last report, exact */
    for (unsigned i = 0; i < FP_SLOTS; i++) {
        fp_fn *e = &T[i];
        if (!e->fn || !sho_fp_calls || e->fn - SHO_FP_LO >= SHO_FP_SPAN) continue;
        const uint32_t c = sho_fp_calls[(e->fn - SHO_FP_LO) >> 2];
        e->wcalls = (uint32_t)(c - e->calls_seen); e->tcalls += e->wcalls; e->calls_seen = c;
    }
    for (int c = 0; c < C_N; c++) { tframes[c] += frames[c]; tframe_us[c] += frame_us[c]; }
    tsamples += samples; tdeep += deep; tlost_us += lost_us;
    used = 0;
    put("FP t_ms=%llu window_ms=%llu period_us=%u frames slow=%llu mid=%llu fast=%llu all=%llu frame_ms slow=%.2f mid=%.2f fast=%.2f all=%.2f samples=%llu fns=%u full=%u deep=%llu lost_ms=%.1f\n",
        (unsigned long long)(now / 1000u), (unsigned long long)((now - t0) / 1000u), FP_PERIOD_US,
        (unsigned long long)frames[C_SLOW], (unsigned long long)frames[C_MID], (unsigned long long)frames[C_FAST], (unsigned long long)frames[C_ALL],
        per(frame_us[C_SLOW], frames[C_SLOW]), per(frame_us[C_MID], frames[C_MID]), per(frame_us[C_FAST], frames[C_FAST]), per(frame_us[C_ALL], frames[C_ALL]),
        (unsigned long long)samples, t_used, t_full, (unsigned long long)deep, (double)lost_us / 1000.0);
    put("# W fn in slow fast all self slow fast all (ms per frame) calls per frame, us_call = inclusive us / call\n");
    if (frames[C_ALL]) report_list(1, "W");
    put("WEND\n");
    if (fd >= 0) write_all(fd);   /* appended: every window stays */
    const unsigned wbytes = used;
    used = 0;
    /* the window into the session totals, then the session list */
    for (unsigned i = 0; i < FP_SLOTS; i++) {
        fp_fn *e = &T[i];
        if (!e->fn) continue;
        for (int c = 0; c < C_N; c++) { e->tin[c] += e->in[c]; e->tself[c] += e->self[c]; e->in[c] = e->self[c] = 0; }
    }
    for (unsigned i = 0; i < FP_HLE; i++) { fp_hle *h = &H[i]; if (!h->nid) continue; for (int c = 0; c < C_N; c++) { h->tin[c] += h->in[c]; h->in[c] = 0; } }
    put("FPT frames slow=%llu fast=%llu all=%llu frame_ms slow=%.2f fast=%.2f all=%.2f samples=%llu deep=%llu\n",
        (unsigned long long)tframes[C_SLOW], (unsigned long long)tframes[C_FAST], (unsigned long long)tframes[C_ALL],
        per(tframe_us[C_SLOW], tframes[C_SLOW]), per(tframe_us[C_FAST], tframes[C_FAST]), per(tframe_us[C_ALL], tframes[C_ALL]),
        (unsigned long long)tsamples, (unsigned long long)tdeep);
    if (++windows % 10u == 0u) {   /* the session: its own file, rewritten (a crash keeps the previous one) */
        report_list(0, "T");
        put("END\n");
        const SceUID tf = sceIoOpen("ux0:data/sho_native/fnprof_total.log", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (tf >= 0) { write_all(tf); sceIoClose(tf); }
    }
    fprintf(stderr, "PERF FNPROF t_ms=%llu frames=%llu slow=%llu fast=%llu fns=%u full=%u window_bytes=%u lost_ms=%.1f\n", (unsigned long long)(now / 1000u),
            (unsigned long long)frames[C_ALL], (unsigned long long)frames[C_SLOW], (unsigned long long)frames[C_FAST], t_used, t_full, wbytes, (double)lost_us / 1000.0);
    memset(frames, 0, sizeof frames); memset(frame_us, 0, sizeof frame_us); samples = deep = lost_us = 0;
}
static int sampler(SceSize args, void *argp) {
    (void)args; (void)argp;
    SceUID fd = sceIoOpen("ux0:data/sho_native/fnprof.log", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    uint64_t last = sceKernelGetProcessTimeWide(), t0 = last, seq = 0;
    for (;;) {
        sceKernelDelayThread(FP_PERIOD_US);
        const uint64_t now = sceKernelGetProcessTimeWide();
        uint64_t dt = now - last; last = now;
        if (dt > 1000u) { lost_us += dt - 1000u; dt = 1000u; }   /* the sampler was held (its own file write): at most 1 ms to one stack, the rest counted as lost */
        if (&sho_prof_iter_seq && sho_prof_iter_seq != seq) {   /* a frame ended since the last sample: close it first */
            const uint64_t s = sho_prof_iter_seq;
            if (seq) frame_end(sho_prof_iter_us);
            seq = s;
        }
        sample(dt);
        if (now - t0 >= FP_REPORT_US && fd < 0)   /* the folder made later by the game (a fresh card) */
            fd = sceIoOpen("ux0:data/sho_native/fnprof.log", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (now - t0 >= FP_REPORT_US && fd >= 0) { report(fd, now, t0); t0 = now; }
    }
    return 0;
}
extern void (*vrw_section_hook)(unsigned id, int on) __attribute__((weak));
static void fp_section(unsigned id, int on){ if (on) SHO_FP_IN(0xEF000000u | id); else SHO_FP_OUT(); }
__attribute__((constructor)) static void fnprof_boot(void) {
    if (&vrw_section_hook) vrw_section_hook = fp_section;
    sho_fp_calls = calloc(SHO_FP_SPAN / 4u, sizeof *sho_fp_calls);
    SceUID th = sceKernelCreateThread("sho_fnprof", sampler, 64, 0x8000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
    const int rc = th >= 0 ? sceKernelStartThread(th, 0, NULL) : th;
    fprintf(stderr, "FNPROF start rc=%08X calls_table=%s period_us=%u\n", (unsigned)rc, sho_fp_calls ? "yes" : "no", FP_PERIOD_US);
}
/* psp_dispatch's push / pop (prepare_fnprof.dispatch_source: the runtime unit has no fnprof.h) */
void sho_fp_in_call(uint32_t a) { SHO_FP_IN(a); }
void sho_fp_out_call(void) { SHO_FP_OUT(); }
