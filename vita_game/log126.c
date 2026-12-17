/* Claude 126: boot.log written by its own thread.
 *
 * stderr is fully buffered (64 KB) and every report flushes it; a buffer that
 * fills in the middle of any phase flushes it too. Those writes went to the
 * memory card on the guest thread, holding the guest token, and the card now
 * and then holds a write for ~200 ms (c22..c24: windows of 25-30 s where such
 * waits land in present, HLE post and diagnostics while the guest thread's own
 * run clock drops to a third of the interval). Here the FILE's write function
 * only copies into a 1 MB ring, and a writer thread empties the ring into the
 * same file. Order is kept (one producer path under one mutex, one writer).
 * A full ring makes the producer wait, as the old write did. Fatal paths call
 * sho_log_drain() so their last lines reach the card before the process
 * stops. The writer itself never touches stdio. */
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reent.h>
#include "thread183.h"

#define LOG126_CAP (1u << 20)
#define LOG143_CAP (1u << 17)
#define LOG143_CHANNELS 4
/* Claude 143: one ring per FILE, all emptied by the one writer thread in
 * production order per file. Channel 0 is boot.log; the others are per-frame
 * CSVs (frame.csv, resident93.csv) whose fflush used to write the card on
 * the guest thread every frame (present: 10-19 ms mean, 40-57 ms peaks). */
typedef struct { char *ring; size_t cap; uint64_t head, tail; SceUID fd; void *cookie; } log_channel;
static char ring0[LOG126_CAP];
static log_channel ch[LOG143_CHANNELS] = {{ring0, LOG126_CAP, 0, 0, -1, NULL}};
static unsigned channels;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER, room = PTHREAD_COND_INITIALIZER;
static int writing, active, writer_started;
static volatile SceUID writer_tid;   /* sho_crash_dump: the writer itself must not wait for the drain */
static uint64_t write_us, write_max_us, writes, full_waits, written;
#if SHO_FRAME_DIAG
static uint64_t failed_writes,short_writes,lost_bytes,full_wait_us;
#endif

/* vrw151 (diagnostic): PERF THREADS, every thread's CPU time each 2 s. The threads are
 * learned from the lines that already name them as they pass through here
 * ("THREAD183 create|bind name=N tid=T", "VRWG THREAD N tid=T"): no creator changes.
 * vrw150 IntroRoad fight: the fog worker on CPU2 got no CPU for 12-17 ms a frame,
 * the question is who had it. Written under mu (one writer), read by the reporter. */
enum { THR_MAX = 64 };
static struct { SceUID tid; char name[20]; uint64_t clocks; uint32_t preempt; } thr[THR_MAX];
static unsigned thr_n;
static void thr_add(SceUID tid, const char *name, size_t nl) {
    unsigned n = __atomic_load_n(&thr_n, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < n; i++) if (thr[i].tid == tid) return;
    if (n >= THR_MAX) return;
    if (nl > sizeof thr[n].name - 1) nl = sizeof thr[n].name - 1;
    memcpy(thr[n].name, name, nl); thr[n].name[nl] = 0;
    thr[n].tid = tid; thr[n].clocks = 0; thr[n].preempt = 0;
    __atomic_store_n(&thr_n, n + 1, __ATOMIC_RELEASE);
}
static void thr_scan(const char *b, size_t n) {
    for (size_t i = 0; i + 16 < n; i++) {
        if (i && b[i - 1] != '\n') continue;
        const char *s = b + i, *end = memchr(s, '\n', n - i);
        if (!end) return;
        const char *name = NULL; size_t nl = 0;
        if (!memcmp(s, "THREAD183 ", 10)) {
            const char *p = memchr(s, '=', (size_t)(end - s));   /* name= */
            if (!p) continue;
            name = p + 1; const char *q = memchr(name, ' ', (size_t)(end - name)); if (!q) continue; nl = (size_t)(q - name);
        } else if (!memcmp(s, "VRWG THREAD ", 12)) {
            name = s + 12; const char *q = memchr(name, ' ', (size_t)(end - name)); if (!q) continue; nl = (size_t)(q - name);
        } else continue;
        for (const char *t = name + nl; t + 12 <= end; t++) if (!memcmp(t, " tid=", 5)) {
            char hex[9]; memcpy(hex, t + 5, 8); hex[8] = 0;
            const unsigned long v = strtoul(hex, NULL, 16);
            if (v && v != 0xFFFFFFFFul && !(v & 0x80000000ul)) thr_add((SceUID)v, name, nl);
            break;
        }
        i = (size_t)(end - b);
    }
}
/* from hook_write (under mu, boot.log's writes): one line each 2 s or more, put into the ring
 * directly (no stdio here); threads under 5 ms/s left out. Returns the line's length, 0 if not due. */
static int thr_line(char *line, size_t room) {
    static uint64_t last;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (!last) { last = now; return 0; }
    if (now - last < 2000000u) return 0;
    const double secs = (double)(now - last) / 1e6;
    last = now;
    int o = snprintf(line, room, "PERF THREADS t=%u (name:tid ms_per_s/prio/mask/cpu/preempts)", (unsigned)(now / 1000u));
    const unsigned n = __atomic_load_n(&thr_n, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < n; i++) {
        SceKernelThreadInfo info; memset(&info, 0, sizeof info); info.size = sizeof info;
        if (sceKernelGetThreadInfo(thr[i].tid, &info) < 0) continue;
        const uint64_t c = (uint64_t)info.runClocks, d = thr[i].clocks && c >= thr[i].clocks ? c - thr[i].clocks : 0;
        const uint32_t pd = info.threadPreemptCount - thr[i].preempt;
        const int first = !thr[i].clocks;
        thr[i].clocks = c ? c : 1; thr[i].preempt = info.threadPreemptCount;
        const double ms = (double)d / 1000.0 / secs;
        if (first || ms < 5.0 || o >= (int)room - 80) continue;
        o += snprintf(line + o, room - (size_t)o, " %s:%04X=%.0f/%X/%X/%d/%u", thr[i].name, (unsigned)(thr[i].tid & 0xFFFF), ms,
                      (unsigned)info.currentPriority, (unsigned)info.currentCpuAffinityMask, (int)info.lastExecutedCpuId, (unsigned)pd);
    }
    if (o > (int)room - 2) o = (int)room - 2;
    line[o++] = '\n';
    return o;
}

#ifdef SHO_RELEASE
/* Release (the players' build: logs for the players' bug reports, a few lines a minute).
 * Whole lines are judged (a line is collected until its newline; a longer one is cut to the buffer).
 * boot.log gets: the start lines (build, clock, memory, image, firmware), what the player did (zone changes,
 * movies, cutscenes, saves, the debug menu's teleports, cheats and items), image read failures, one line a
 * minute (REL MINUTE: frame rate, memory) and every error. Every other line only goes round a 64 KB ring in
 * memory (never to the card); the first error line writes that ring out first (RECENT BEGIN .. RECENT END):
 * the last moments before it, in full. After an error everything is kept (the stop's own detail). Under mu. */
static char rel_line[512]; static size_t rel_n;
static char rel_recent[64 * 1024]; static uint64_t rel_recent_head; static int rel_failed;
static int rel_has(const char *s, size_t n, const char *w) {
    const size_t m = strlen(w);
    for (size_t i = 0; i + m <= n; i++) if (!memcmp(s + i, w, m)) return 1;
    return 0;
}
static int rel_error(const char *s, size_t n) {
    static const char *const bad[] = {"FATAL", "ERROR", "PANIC", "ABORT", "CRASH", "STOP "};
    for (unsigned k = 0; k < sizeof bad / sizeof *bad; k++) if (rel_has(s, n, bad[k])) return 1;
    return 0;
}
static int rel_keep(const char *s, size_t n) {
    /* rc3 log: the game probes files that are not there at every start (80010002, not found,
     * 70 lines): that is by design, only the other read failures go to the card */
    if (n >= 10 && !memcmp(s, "IO FAILURE", 10) && rel_has(s, n, "result=80010002")) return 0;
    /* any memory the game was refused (VRWB MEM ... result=failed) */
    if (rel_has(s, n, "result=failed")) return 1;
    /* the start: GXM, shader compiler, threads, audio; a start that stops is explained in the log */
    static const char *const start[] = {"Silent Hill Origins Vita", "SHO NATIVE", "LOG126 ", "REL ", "CLOCK requested", "CLOCK guest", "MEMORY ", "BOOT", "SAVE_SYSTEM",
        "VRWG BOOT", "VRWG PB", "VRWG COMPILER", "VRWG THREAD", "VRWG RINGS", "VRW PLATFORM", "VRW TEXPOOL", "THREAD183", "AUDIO native", "DEBUG ready", "SAVE_TIME serialize", "SAVE_TIME checksum",
        "MOVIE guest_open", "MOVIE SKIP", "MOVIE AT3P", "IO FAILURE", "MODULE SELF STOP", "DEBUG zone_request", "DEBUG cheat", "DEBUG give", "DEBUG menu",
        "GAMELOG 5 IGCTrigger[]: Starting"};
    for (unsigned k = 0; k < sizeof start / sizeof *start; k++) {
        const size_t m = strlen(start[k]);
        if (n >= m && !memcmp(s, start[k], m)) return 1;
    }
    return 0;
}
static void rel_remember(const char *s, size_t n) {
    for (size_t i = 0; i <= n; i++) rel_recent[rel_recent_head++ % sizeof rel_recent] = i < n ? s[i] : '\n';
}
static void ring_put(log_channel *c, const char *src, size_t m);
static void rel_line_done(log_channel *c) {
    const int error = rel_error(rel_line, rel_n);
    if (error && !rel_failed) {   /* the first error: the last moments first */
        static const char b[] = "RECENT BEGIN (the full log's last lines before the error)\n", e[] = "RECENT END\n";
        ring_put(c, b, sizeof b - 1);
        uint64_t from = rel_recent_head > sizeof rel_recent ? rel_recent_head - sizeof rel_recent : 0;
        if (from) while (from < rel_recent_head && rel_recent[from % sizeof rel_recent] != '\n') from++;   /* a whole first line */
        if (from < rel_recent_head && from) from++;
        for (; from < rel_recent_head;) {
            const size_t at = (size_t)(from % sizeof rel_recent), k0 = (size_t)(rel_recent_head - from), k = k0 < sizeof rel_recent - at ? k0 : sizeof rel_recent - at;
            ring_put(c, rel_recent + at, k); from += k;
        }
        ring_put(c, e, sizeof e - 1);
        rel_failed = 1;
    }
    if (rel_failed || error || rel_keep(rel_line, rel_n)) { ring_put(c, rel_line, rel_n); ring_put(c, "\n", 1); }
    else rel_remember(rel_line, rel_n);
    rel_n = 0;
}
#endif
static void ring_put(log_channel *c, const char *src, size_t m);
static int hook_write(struct _reent *r, void *cookie, const char *buf, int len) {
    const size_t n = len > 0 ? (size_t)len : 0;
    (void)r;
    pthread_mutex_lock(&mu);
    log_channel *c = &ch[0];
    for (unsigned i = 1; i < channels; i++) if (ch[i].cookie == cookie) { c = &ch[i]; break; }
#ifdef SHO_RELEASE
    if (c == &ch[0]) {
        for (size_t i = 0; i < n; i++) {
            if (buf[i] != '\n') { if (rel_n < sizeof rel_line) rel_line[rel_n++] = buf[i]; continue; }
            rel_line_done(c);
        }
        pthread_mutex_unlock(&mu);
        return len;
    }
#endif
    if (c == &ch[0]) thr_scan(buf, n);   /* vrw151 */
    size_t done = 0;
    static char tl[1536]; int tn = 0;   /* vrw151: PERF THREADS after a chunk that ends a line */
    if (c == &ch[0] && n && buf[n - 1] == '\n') tn = thr_line(tl, sizeof tl);
    for (int part = 0; part < 2; part++) {
    const char *src = part ? tl : buf; const size_t m = part ? (size_t)tn : n;
    (void)done; ring_put(c, src, m);
    }
    pthread_mutex_unlock(&mu);
    return len;
}

/* Copies into the channel's ring, waiting while it is full. Under mu. */
static void ring_put(log_channel *c, const char *src, size_t m) {
    size_t done = 0;
    {
    while (done < m) {
        if (c->head - c->tail == c->cap) {
#if SHO_FRAME_DIAG
            uint64_t at=sceKernelGetProcessTimeWide();
#endif
            full_waits++; while (c->head - c->tail == c->cap) pthread_cond_wait(&room, &mu);
#if SHO_FRAME_DIAG
            full_wait_us+=sceKernelGetProcessTimeWide()-at;
#endif
        }
        size_t k = m - done;
        const size_t space = c->cap - (size_t)(c->head - c->tail), to_end = c->cap - (size_t)(c->head % c->cap);
        if (k > space) k = space;
        if (k > to_end) k = to_end;
        memcpy(c->ring + c->head % c->cap, src + done, k);
        c->head += k; done += k;
        pthread_cond_signal(&more);
    }
    }
}

static log_channel *pending(void) {
    for (unsigned i = 0; i < channels; i++) if (ch[i].head != ch[i].tail) return &ch[i];
    return NULL;
}

static void *writer(void *arg) {
    (void)arg;
    /* Never log through the queue this thread itself must drain. */
    writer_tid = sceKernelGetThreadId();
    if (sho_thread183_bind("log_writer",SHO_AUX183_MASK,0)<0) abort();
    pthread_mutex_lock(&mu);
    for (;;) {
        log_channel *c;
        while (!(c = pending())) pthread_cond_wait(&more, &mu);
        size_t k = (size_t)(c->head - c->tail);
        const size_t to_end = c->cap - (size_t)(c->tail % c->cap);
        if (k > to_end) k = to_end;
        const char *p = c->ring + c->tail % c->cap;
        const SceUID fd = c->fd;
        writing = 1;
        pthread_mutex_unlock(&mu);
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        int rc = sceIoWrite(fd, p, k);
        const uint64_t us = sceKernelGetProcessTimeWide() - t0;
        pthread_mutex_lock(&mu);
#if SHO_FRAME_DIAG
        if(rc<0){failed_writes++;lost_bytes+=k;}
        else if((size_t)rc<k){short_writes++;lost_bytes+=k-(size_t)rc;}
#else
        (void)rc;
#endif
        c->tail += k; writing = 0; writes++; written += k; write_us += us; if (us > write_max_us) write_max_us = us;
        pthread_cond_broadcast(&room);
    }
    return NULL;
}

/* Wait until every byte handed over so far is on the card. */
void sho_log_drain(void) {
    if (!active) return;
    fflush(stderr);
    pthread_mutex_lock(&mu);
    while (pending() || writing) pthread_cond_wait(&room, &mu);
    pthread_mutex_unlock(&mu);
}

/* a stop must be the console's own error, so that the system writes its crash dump
 * (a .psp2dmp file in ux0:data, the place of the stop and every thread). newlib's abort() ends the process quietly.
 * Here: the log reaches the card first, then an undefined instruction; the system closes the game with its
 * error screen and writes the dump. Every abort() of the program comes here (game_fatal too, host.c). */
__attribute__((noreturn)) void sho_crash_dump(const char *why) {
    static int once;
    if (!__atomic_exchange_n(&once, 1, __ATOMIC_ACQ_REL) && sceKernelGetThreadId() != writer_tid) {
        fprintf(stderr, "CRASH DUMP requested: %s (the system writes ux0:data/*.psp2dmp)\n", why ? why : "");
        sho_log_drain();
    }
    for (;;) __builtin_trap();
}
void abort(void) { sho_crash_dump("abort"); }

static int start_writer(void) {
    if (writer_started) return 0;
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setstacksize(&a, 16384);
    const int rc = pthread_create(&t, &a, writer, NULL);
    pthread_attr_destroy(&a);
    if (!rc) writer_started = 1;
    return rc;
}

/* After freopen/setvbuf of `f` on `path`, before anything is written to it. */
int sho_log_async(FILE *f, const char *path) {
    ch[0].fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_APPEND, 0777);
    if (ch[0].fd < 0) return ch[0].fd;
    pthread_mutex_lock(&mu); if (!channels) channels = 1; pthread_mutex_unlock(&mu);
    if (start_writer()) { sceIoClose(ch[0].fd); ch[0].fd = -1; return -1; }
    f->_write = hook_write;
    active = 1;
    return 0;
}

/* Claude 143: the same for another FILE already opened on `path` (its header
 * flushed). Later writes append through the writer thread. Returns 0, or <0
 * and leaves `f` synchronous. */
int sho_log_async_file(FILE *f, const char *path) {
    if (!f || !active || channels >= LOG143_CHANNELS) return -1;
    fflush(f);
    char *r = malloc(LOG143_CAP);
    if (!r) return -1;
    const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_APPEND, 0777);
    if (fd < 0) { free(r); return fd; }
    pthread_mutex_lock(&mu);
    ch[channels] = (log_channel){r, LOG143_CAP, 0, 0, fd, f->_cookie};
    channels++;
    f->_write = hook_write;
    pthread_mutex_unlock(&mu);
    return 0;
}

/* SHO_FIX_CPUGAME_REPORT (cpu/game; SHO_FIX_CPUGAME is set per file, see wall44.c):
 * the report thread. The display thread holds the guest token through
 * sceDisplaySetFrameBuf, and the game waits for that thread in 08982FCC, so every
 * millisecond of snprintf there is a millisecond of the game (run-chain4, town: 185
 * frames of 30-36 ms, one a second, in 186 s). The ring above saved the card write,
 * not the formatting. A caller claims a slot, copies its rows and posts a job; the
 * job runs here, on CPU2 alone, below the workers' priority. It formats the same
 * lines from the copy. A claim that fails leaves the caller to print as before, so
 * a starved report thread loses no line. Nothing here touches guest state. */
#ifndef SHO_FIX_CPUGAME
#define SHO_FIX_CPUGAME 1
#endif
#ifndef SHO_FIX_CPUGAME_REPORT
#define SHO_FIX_CPUGAME_REPORT SHO_FIX_CPUGAME
#endif
#if SHO_FIX_CPUGAME_REPORT
enum { REPORT_SLOTS = 2 };
static void (*volatile report_job[REPORT_SLOTS])(void);
static unsigned report_busy[REPORT_SLOTS];
static SceUID report_go = -1;
static int report_started;   /* 0 not tried, 1 running, -1 refused; the token owner's only */
static int report_entry(SceSize args, void *argp) {
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(report_go, 1, NULL) < 0) return 0;
        sceKernelDelayThread(4000);   /* what the caller still prints inline goes first: no fight for stderr's lock */
        for (unsigned i = 0; i < REPORT_SLOTS; i++) {
            void (*const job)(void) = report_job[i];
            if (!job) continue;
            report_job[i] = NULL;
            job();
            __atomic_store_n(&report_busy[i], 0u, __ATOMIC_RELEASE);
        }
        fflush(stderr);
    }
    return 0;
}
static void report_start(void) {
    report_started = -1;
    if (!active) return;
    report_go = sceKernelCreateSema("sho_report_go", 0, 0, REPORT_SLOTS * 2, NULL);
    if (report_go < 0) return;
    const SceUID t = sho_thread183_create("sho_report", report_entry, 0x10000110, 64 * 1024, SCE_KERNEL_CPU_MASK_USER_2);
    if (t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0) report_started = 1;
}
/* 1: the slot is the caller's until the job ran. 0: its last job has not finished.
 * <0: no report thread, there will never be one. */
int sho_report_claim(unsigned slot) {
    if (!report_started) report_start();
    if (report_started < 0) return -1;
    return __atomic_exchange_n(&report_busy[slot], 1u, __ATOMIC_ACQ_REL) ? 0 : 1;
}
void sho_report_post(unsigned slot, void (*job)(void)) {
    report_job[slot] = job;
    __sync_synchronize();
    sceKernelSignalSema(report_go, 1);
}
#endif

/* One line per report: what the writer thread took off the guest thread. */
void sho_log_report(unsigned long long frame) {
    if (!active) return;
    pthread_mutex_lock(&mu);
    uint64_t backlog = 0; for (unsigned i = 0; i < channels; i++) backlog += ch[i].head - ch[i].tail;
    const uint64_t w = writes, b = written, us = write_us, mx = write_max_us, fw = full_waits;
#if SHO_FRAME_DIAG
    const uint64_t errors=failed_writes,shorts=short_writes,lost=lost_bytes,blocked=full_wait_us;
#endif
    writes = written = write_us = write_max_us = full_waits = 0;
    pthread_mutex_unlock(&mu);
#if SHO_FRAME_DIAG
    fprintf(stderr,"PERF LOG_INTEGRITY frame=%llu failed_writes_total=%llu short_writes_total=%llu lost_bytes_total=%llu ring_full_wait_us_total=%llu\n",frame,(unsigned long long)errors,(unsigned long long)shorts,(unsigned long long)lost,(unsigned long long)blocked);
#endif
    fprintf(stderr, "PERF LOG126 frame=%llu writes=%llu kb=%llu card_ms=%.3f card_max_ms=%.3f ring_full_waits=%llu backlog_kb=%llu channels=%u\n",
            frame, (unsigned long long)w, (unsigned long long)(b >> 10), us / 1000.0, mx / 1000.0,
            (unsigned long long)fw, (unsigned long long)(backlog >> 10), channels);
}
