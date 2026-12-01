/* 00.23 on-device statistical profiler.
 *
 * Generated code publishes the current guest function in sho_prof_fn (stored
 * on entry and restored after each guest/import/dispatch call), psp_hle_call
 * publishes the active HLE NID in sho_prof_hle, and the renderer marks GE list
 * processing and GXM Finish waits in sho_prof_ge. A separate user thread reads
 * the three words about once per millisecond and aggregates (fn,hle,ge) keys.
 * Every 10 seconds the window is written to ux0:data/sho_native/prof.log.
 *
 * These are observations of published state, not hardware PC samples. A
 * blocked guest thread is attributed to the HLE call it waits in. */
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#include "profiler.h"
#include "frame_diag.h"

volatile uint32_t sho_prof_fn, sho_prof_hle, sho_prof_ge;
extern volatile int sho_prof_slot;   /* sched.c (Claude 235) */
/* Claude 205: GPU timeline stamps (renderer gpu_timeline205.inc). */
void sho_tl205_poll(uint64_t now) __attribute__((weak));
uint32_t sho_block_count[64];   /* 00.38: executions of the profiled body's blocks */

void sho_profiler_counts(FILE *out, uint64_t frame) {
    extern int sho_mem_read_ok, sho_mem_write_ok;
    extern uint64_t sho_mem_slow_reads, sho_mem_slow_writes;
    fprintf(out, "PERF BLOCKS frame=%llu mem_read_ok=%d mem_write_ok=%d slow_reads=%llu slow_writes=%llu",
            (unsigned long long)frame, sho_mem_read_ok, sho_mem_write_ok,
            (unsigned long long)sho_mem_slow_reads, (unsigned long long)sho_mem_slow_writes);
    sho_mem_slow_reads = sho_mem_slow_writes = 0;
    { extern void sho_geometry_counts(unsigned long long out[5]); unsigned long long c[5]; sho_geometry_counts(c);
      fprintf(out, " geo_fast=%llu geo_prefix=%llu geo_nonfinite=%llu geo_huge=%llu geo_margin=%llu", c[0], c[1], c[2], c[3], c[4]); }
    for (int i = 0; i < 64; i++) {
        if (sho_block_count[i]) fprintf(out, " b%d=%u", i, (unsigned)sho_block_count[i]);
        sho_block_count[i] = 0;
    }
    fputc('\n', out);
}

#define PROF_SLOTS 16384u
#define PROF_PERIOD_US 1000u
#define PROF_WINDOW_US 1000000ull   /* P19: 1 s windows (blood spikes) */
typedef struct { uint32_t fn, hle, ge, count; } prof_slot;
static prof_slot table[PROF_SLOTS];
static unsigned used, dropped;

static void add(uint32_t fn, uint32_t hle, uint32_t ge) {
    unsigned h = ((fn * 2654435761u) ^ (hle * 2246822519u) ^ (ge * 3266489917u)) >> 18;
    for (unsigned n = 0; n < PROF_SLOTS; n++) {
        prof_slot *s = &table[(h + n) & (PROF_SLOTS - 1)];
        if (s->count && (s->fn != fn || s->hle != hle || s->ge != ge)) continue;
        if (!s->count) { s->fn = fn; s->hle = hle; s->ge = ge; used++; }
        s->count++;
        return;
    }
    dropped++;
}

static int by_count(const void *a, const void *b) {
    const prof_slot *x = a, *y = b;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}

static prof_slot sorted[PROF_SLOTS];
static char line[160];
#ifdef SHO_NATIVE_OUTPUT06
/* Keep the existing statistical report, but avoid hundreds of small file
 * writes suspending the notification observer in one report period. */
static uint64_t prof_io_errors,prof_io_us;
static char prof_text[65536];static unsigned prof_text_used;
static void prof_write(SceUID fd,const void *p,unsigned n){
    (void)fd;
    if(n>sizeof prof_text-prof_text_used){prof_io_errors++;return;}
    memcpy(prof_text+prof_text_used,p,n);prof_text_used+=n;
}
static void prof_flush(SceUID fd){
    uint64_t at=sceKernelGetProcessTimeWide();unsigned done=0;
    while(done<prof_text_used){int rc=sceIoWrite(fd,prof_text+done,prof_text_used-done);if(rc<=0){prof_io_errors++;break;}done+=(unsigned)rc;}
    uint64_t elapsed=sceKernelGetProcessTimeWide()-at;prof_io_us+=elapsed;
    fprintf(stderr,"PERF PROF_IO bytes=%u wall_us=%llu total_us=%llu errors=%llu batched=1 binary_trace=0\n",done,(unsigned long long)elapsed,(unsigned long long)prof_io_us,(unsigned long long)prof_io_errors);
    prof_text_used=0;
}
#else
#define prof_write(fd,p,n) sceIoWrite(fd,p,n)
#define prof_flush(fd) ((void)0)
#endif

static void dump(SceUID fd, unsigned window, uint64_t start, uint64_t now, unsigned samples) {
    unsigned n = 0, rest = 0, rest_keys = 0;
    for (unsigned i = 0; i < PROF_SLOTS; i++) if (table[i].count) sorted[n++] = table[i];
    qsort(sorted, n, sizeof *sorted, by_count);
    int len = snprintf(line, sizeof line, "W %u start_us=%llu end_us=%llu samples=%u keys=%u dropped=%u\n",
                       window, (unsigned long long)start, (unsigned long long)now, samples, n, dropped);
    prof_write(fd, line, len);
    for (unsigned i = 0; i < n; i++) {
        if (i >= 400 || sorted[i].count < 2) { rest += sorted[i].count; rest_keys++; continue; }
        len = snprintf(line, sizeof line, "S %08X %08X %u %u\n", (unsigned)sorted[i].fn,
                       (unsigned)sorted[i].hle, (unsigned)sorted[i].ge, sorted[i].count);
        prof_write(fd, line, len);
    }
    len = snprintf(line, sizeof line, "R %u %u\n", rest, rest_keys);
    prof_write(fd, line, len);
    prof_flush(fd);
    memset(table, 0, sizeof table);
    used = dropped = 0;
}

/* fab28: what the game thread does in the spikes. The sampler keeps this
 * frame's (fn, hle) samples apart; when the frame ends (wall44 publishes its
 * seq and gap) they go to the slow (>= 60 ms) or fast (< 35 ms) totals. Every
 * window prof.log gets "F fn hle slow_ms fast_ms" for the keys that grow most
 * (samples per frame at ~1 kHz = ms per frame). */
volatile uint64_t sho_prof_frame_seq, sho_prof_frame_gap;
#define FS_SLOTS 4096u
/* Per-frame means in the dumps; a class may be empty with SHO_PROF_FIGHT. */
#define PROF_NS (fs_nslow ? fs_nslow : 1u)
#define PROF_NF (fs_nfast ? fs_nfast : 1u)
typedef struct { uint32_t fn, hle, cur, slow, fast; } fs_slot;
static fs_slot fs[FS_SLOTS];
static unsigned fs_nslow, fs_nfast; static uint64_t fs_seq;
static void fs_add(uint32_t fn, uint32_t hle) {
    unsigned h = ((fn * 2654435761u) ^ (hle * 2246822519u)) >> 20;
    for (unsigned n = 0; n < FS_SLOTS; n++) {
        fs_slot *e = &fs[(h + n) & (FS_SLOTS - 1)];
        if ((e->fn || e->hle) && (e->fn != fn || e->hle != hle)) continue;
        e->fn = fn; e->hle = hle; e->cur++; return;
    }
}
/* fab31d: inclusive time per guest function (SHO_CALL_STACK builds). Every
 * sample counts once for each distinct function on the token owner's guest
 * call stack (prepare_lean.py CS_PRELUDE), cut at the current function. Per
 * slow frame one line "SF seq gap_ms fn:excess ..." with the functions whose
 * inclusive ms in that frame exceed their fast-frame mean the most; every
 * 10 s "I fn slow_ms fast_ms" lines. */
typedef struct { volatile unsigned n; volatile uint32_t e[96]; } sho_cs_stack;
sho_cs_stack sho_cs[32];
typedef struct { uint32_t fn, cur, slow, fast; } is_slot;
static is_slot is_tab[FS_SLOTS];
static unsigned is_samples;
static SceUID fs_fd = -1;
static is_slot *is_get(uint32_t fn) {
    unsigned h = (fn * 2654435761u) >> 20;
    for (unsigned n = 0; n < FS_SLOTS; n++) {
        is_slot *e = &is_tab[(h + n) & (FS_SLOTS - 1)];
        if (e->fn && e->fn != fn) continue;
        e->fn = fn; return e;
    }
    return NULL;
}
/* fab33d: caller -> callee edges of the same stacks (child inclusive), and
 * RpAtomicRender calls per frame (prepare_lean.py counts them). */
volatile unsigned sho_cs_atomics;
#define ED_SLOTS 8192u
typedef struct { uint32_t a, b, cur, slow, fast; } ed_slot;
static ed_slot ed_tab[ED_SLOTS];
static void ed_add(uint32_t a, uint32_t b) {
    unsigned h = ((a * 2654435761u) ^ (b * 2246822519u)) >> 19;
    for (unsigned n = 0; n < 64u; n++) {
        ed_slot *e = &ed_tab[(h + n) & (ED_SLOTS - 1)];
        if (e->a && (e->a != a || e->b != b)) continue;
        e->a = a; e->b = b; e->cur++; return;
    }
}
static unsigned at_last, at_frame; static uint64_t at_slow, at_fast;
static void is_add(uint32_t fn) {
    const sho_cs_stack *s = &sho_cs[(unsigned)sho_prof_slot & 31u];
    uint32_t e[96]; unsigned n = s->n; if (n > 96u) n = 96u;
    for (unsigned i = 0; i < n; i++) e[i] = s->e[i];
    int top = -1;
    for (int i = (int)n - 1; i >= 0; i--) if (e[i] == fn) { top = i; break; }
    if (top < 0) { e[0] = fn; top = 0; }
    is_samples++;
    for (int i = 0; i <= top; i++) {
        int dup = 0;
        for (int j = 0; j < i && !dup; j++) dup = e[j] == e[i];
        if (dup || !e[i]) continue;
        is_slot *x = is_get(e[i]); if (x) x->cur++;
    }
    for (int i = 0; i < top; i++) if (e[i] && e[i + 1] && e[i] != e[i + 1]) ed_add(e[i], e[i + 1]);
}
/* fab35d: the game messages sent during this frame (prepare_msglog.py records
 * each distinct message object), printed by name after the SF/FF line; the
 * ones sent every frame are left out. */
volatile uint32_t sho_msg_frame[64]; volatile unsigned sho_msg_frame_n;
static void ms_print(SceUID fd) {
    static const char *const every_frame[] = { "iMsg", "MSG_PAD_", "MSG_STICK_", "MsgGetPadButtonMask", "CamMsgReceiveTrackingDetails",
        "TORCH_MOUNT", "player_trigger", "SetZoneCueVolume", "Characters::MsgPingAwareness" };
    unsigned n = sho_msg_frame_n; if (n > 64u) n = 64u;
    int any = 0;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t *np = psp_mem_read_ptr(sho_msg_frame[i] + 0x14u, 4);
        const char *s = np ? psp_mem_read_ptr(*np, 48) : NULL;
        char name[48]; unsigned k = 0;
        if (s) for (; k < 47u && s[k] >= 32 && s[k] < 127; k++) name[k] = s[k];
        name[k] = 0;
        if (!k) continue;
        int skip = 0;
        for (unsigned j = 0; j < sizeof every_frame / sizeof *every_frame && !skip; j++) skip = !strncmp(name, every_frame[j], strlen(every_frame[j]));
        if (skip) continue;
        prof_write(fd, any ? "," : " msgs=", any ? 1 : 6); any = 1;
        prof_write(fd, name, k);
    }
}
static void is_frame(int slow, int fast, uint64_t seq, uint64_t gap) {
    { const unsigned now = sho_cs_atomics; at_frame = now - at_last; at_last = now; if (slow) at_slow += at_frame; else if (fast) at_fast += at_frame; }
    for (unsigned i = 0; i < ED_SLOTS; i++) { ed_slot *x = &ed_tab[i]; if (!x->a) continue; if (slow) x->slow += x->cur; else if (fast) x->fast += x->cur; x->cur = 0; }
    enum { TOP = 24 };
    is_slot *best[TOP]; float bx[TOP]; unsigned nb = 0;
    for (unsigned i = 0; i < FS_SLOTS; i++) {
        is_slot *x = &is_tab[i];
        if (!x->fn) continue;
        if (slow) {
            const float ex = (float)x->cur - (fs_nfast ? (float)x->fast / (float)fs_nfast : 0.f);
            if (ex >= 2.f && (nb < TOP || ex > bx[nb - 1])) {
                unsigned k = nb < TOP ? nb++ : TOP - 1;
                while (k && bx[k - 1] < ex) { best[k] = best[k - 1]; bx[k] = bx[k - 1]; k--; }
                best[k] = x; bx[k] = ex;
            }
        }
    }
    static unsigned fast_seen;
    const int sample_fast = fast && !(++fast_seen % 10u);
    if ((slow || sample_fast) && fs_fd >= 0) {
        int len = snprintf(line, sizeof line, "%s %llu %.1f atoms=%u", slow ? "SF" : "FF", (unsigned long long)seq, (double)gap / 1000.0, at_frame);
        prof_write(fs_fd, line, len);
        for (unsigned i = 0; i < nb; i++) { len = snprintf(line, sizeof line, " %08X:%.0f", (unsigned)best[i]->fn, (double)bx[i]); prof_write(fs_fd, line, len); }
        ms_print(fs_fd);
        prof_write(fs_fd, "\n", 1);
    }
    sho_msg_frame_n = 0;
    for (unsigned i = 0; i < FS_SLOTS; i++) {
        is_slot *x = &is_tab[i];
        if (slow) x->slow += x->cur; else if (fast) x->fast += x->cur;
        x->cur = 0;
    }
}
static int is_by_growth(const void *a, const void *b) {
    const is_slot *x = a, *y = b;
    const double gx = (double)x->slow / (fs_nslow ? fs_nslow : 1) - (double)x->fast / (fs_nfast ? fs_nfast : 1);
    const double gy = (double)y->slow / (fs_nslow ? fs_nslow : 1) - (double)y->fast / (fs_nfast ? fs_nfast : 1);
    return gx < gy ? 1 : gx > gy ? -1 : 0;
}
static is_slot is_sorted[FS_SLOTS];
static int ed_by_slow(const void *a, const void *b) {
    const ed_slot *x = a, *y = b;
    return x->slow < y->slow ? 1 : x->slow > y->slow ? -1 : 0;
}
static ed_slot ed_sorted[ED_SLOTS];
static void ed_dump(SceUID fd) {
    unsigned n = 0;
    for (unsigned i = 0; i < ED_SLOTS; i++) if (ed_tab[i].slow || ed_tab[i].fast) ed_sorted[n++] = ed_tab[i];
    qsort(ed_sorted, n, sizeof *ed_sorted, ed_by_slow);
    int len = snprintf(line, sizeof line, "FA atoms_slow=%.1f atoms_fast=%.1f\n", (double)at_slow / PROF_NS, (double)at_fast / PROF_NF);
    prof_write(fd, line, len);
    for (unsigned i = 0; i < n && i < 400; i++) {
        len = snprintf(line, sizeof line, "E %08X %08X %.2f %.2f\n", (unsigned)ed_sorted[i].a, (unsigned)ed_sorted[i].b,
                       (double)ed_sorted[i].slow / PROF_NS, (double)ed_sorted[i].fast / PROF_NF);
        prof_write(fd, line, len);
    }
    for (unsigned i = 0; i < ED_SLOTS; i++) { ed_tab[i].slow = ed_tab[i].fast = 0; if (!ed_tab[i].cur) ed_tab[i].a = ed_tab[i].b = 0; }
    at_slow = at_fast = 0;
}
static void is_dump(SceUID fd) {
    unsigned n = 0;
    for (unsigned i = 0; i < FS_SLOTS; i++) if (is_tab[i].slow || is_tab[i].fast) is_sorted[n++] = is_tab[i];
    qsort(is_sorted, n, sizeof *is_sorted, is_by_growth);
    for (unsigned i = 0; i < n && i < 80; i++) {
        int len = snprintf(line, sizeof line, "I %08X %.2f %.2f\n", (unsigned)is_sorted[i].fn,
                           (double)is_sorted[i].slow / PROF_NS, (double)is_sorted[i].fast / PROF_NF);
        prof_write(fd, line, len);
    }
    for (unsigned i = 0; i < FS_SLOTS; i++) { is_tab[i].slow = is_tab[i].fast = 0; if (!is_tab[i].cur) is_tab[i].fn = 0; }
}
/* SHO_FIX_PROF_ITER (Fable street-fix): the slow/fast split, and the SF/FF lines'
 * number and milliseconds, follow the game thread's real iteration (stage_diag.c
 * publishes it at the start of 088DAD30; SF/FF seq = iter of PERF FRAME_STAGES).
 * The present gap mixed the iteration with the vblank grid: 68% of the gaps of
 * 40 ms and more held a normal iteration. Until the first iteration, and in a
 * build without stage_diag.c, the present gap as before. An iteration of a second
 * or more is a pause (movie, load), counted as neither. 0: always the present gap. */
#define SHO_FIX_PROF_ITER 1
/* SHO_PROF_FIGHT (Fable, diagnostic): fight frames run 20-30 ms and fell into the
 * fast class (< 30 ms), so the slow/fast split compared only rare spikes. With 1,
 * slow = iteration >= 22 ms, fast = iteration < 17.5 ms (a 60 FPS frame), and the
 * dump comes every 10 s even when one class is empty, so a dump does not mix a
 * fight with minutes of calm play. 0: the split and dump as before. */
#define SHO_PROF_FIGHT 1
#define PROF_FIGHT_SLOW_US 22000u
#define PROF_FIGHT_FAST_US 17500u
#if SHO_FIX_PROF_ITER
extern volatile uint64_t sho_prof_iter_seq __attribute__((weak)), sho_prof_iter_us __attribute__((weak));
#endif
static void fs_frame(void) {
#if SHO_FIX_PROF_ITER
    const int by_iter = &sho_prof_iter_seq && sho_prof_iter_seq;
    const uint64_t seq = by_iter ? sho_prof_iter_seq : sho_prof_frame_seq;
    if (seq == fs_seq) return;
    const uint64_t gap = by_iter ? sho_prof_iter_us : sho_prof_frame_gap;
    const int pause = by_iter && gap >= 1000000u;
#if SHO_PROF_FIGHT
    const int slow = fs_seq && !pause && gap >= PROF_FIGHT_SLOW_US, fast = fs_seq && gap < PROF_FIGHT_FAST_US;
#else
    const int slow = fs_seq && !pause && gap >= 40000u, fast = fs_seq && gap < 30000u;
#endif
#else
    const uint64_t seq = sho_prof_frame_seq;
    if (seq == fs_seq) return;
    const uint64_t gap = sho_prof_frame_gap;
    const int slow = fs_seq && gap >= 40000u, fast = fs_seq && gap < 30000u;   /* street-diag: the street has 13 frames of 60 ms in 2000, 139 of 44 */
#endif
    is_frame(slow, fast, seq, gap);
    fs_seq = seq; fs_nslow += slow; fs_nfast += fast;
    for (unsigned i = 0; i < FS_SLOTS; i++) {
        if (slow) fs[i].slow += fs[i].cur; else if (fast) fs[i].fast += fs[i].cur;
        fs[i].cur = 0;
    }
}
static int fs_by_growth(const void *a, const void *b) {
    const fs_slot *x = a, *y = b;
    const double gx = (double)x->slow / (fs_nslow ? fs_nslow : 1) - (double)x->fast / (fs_nfast ? fs_nfast : 1);
    const double gy = (double)y->slow / (fs_nslow ? fs_nslow : 1) - (double)y->fast / (fs_nfast ? fs_nfast : 1);
    return gx < gy ? 1 : gx > gy ? -1 : 0;
}
static fs_slot fs_sorted[FS_SLOTS];
static void fs_dump(SceUID fd) {
#if SHO_PROF_FIGHT
    if (!fs_nslow && !fs_nfast) return;
#else
    if (!fs_nslow || !fs_nfast) return;
#endif
    unsigned n = 0;
    for (unsigned i = 0; i < FS_SLOTS; i++) if (fs[i].slow || fs[i].fast) fs_sorted[n++] = fs[i];
    qsort(fs_sorted, n, sizeof *fs_sorted, fs_by_growth);
    int len = snprintf(line, sizeof line, "FS slow_frames=%u fast_frames=%u\n", fs_nslow, fs_nfast);
    prof_write(fd, line, len);
    for (unsigned i = 0; i < n && i < 40; i++) {
        len = snprintf(line, sizeof line, "F %08X %08X %.2f %.2f\n", (unsigned)fs_sorted[i].fn, (unsigned)fs_sorted[i].hle,
                       (double)fs_sorted[i].slow / PROF_NS, (double)fs_sorted[i].fast / PROF_NF);
        prof_write(fd, line, len);
    }
    is_dump(fd);   /* fab31d */
    ed_dump(fd);   /* fab33d */
    prof_flush(fd);
    for (unsigned i = 0; i < FS_SLOTS; i++) { fs[i].slow = fs[i].fast = 0; if (!fs[i].cur) fs[i].fn = fs[i].hle = 0; }
    fs_nslow = fs_nfast = 0;
}

static int sampler(SceSize args, void *argp) {
    (void)args; (void)argp;
#if SHO_FRAME_DIAG
    frame_diag_calibrate();
#endif
    SceUID fd = sceIoOpen("ux0:data/sho_native/prof.log", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return fd;
    fs_fd = fd;
    const char header[] = "SHO 00.23 profiler: W window, S fn hle ge count (published state, ~1 kHz), R rest keys\n";
    sceIoWrite(fd, header, sizeof header - 1);
    uint64_t start = sceKernelGetProcessTimeWide();
    unsigned samples = 0, window = 0;
    for (;;) {
        sceKernelDelayThread(PROF_PERIOD_US);
        /* Claude 235: the token owner's slot in bits 8.. of the ge word. */
        add(sho_prof_fn, sho_prof_hle, (sho_prof_ge & 0xFFu) | ((uint32_t)(sho_prof_slot + 1) << 8));
        fs_frame(); fs_add(sho_prof_fn, sho_prof_hle);   /* fab28 */
        is_add(sho_prof_fn);   /* fab31d */
        if (sho_tl205_poll) sho_tl205_poll(sceKernelGetProcessTimeWide());   /* Claude 205 */
#if SHO_FRAME_DIAG
        frame_diag_poll(sceKernelGetProcessTimeWide());
#endif
        samples++;
        uint64_t now = sceKernelGetProcessTimeWide();
        if (now - start >= PROF_WINDOW_US) {
            dump(fd, window++, start, now, samples);
            if (window % 10 == 0) fs_dump(fd);   /* fab28: every 10 s */
            start = now; samples = 0;
        }
    }
    return 0;
}

void sho_profiler_start(void) {
    /* Highest user priority so the sample period holds while the game thread
     * is busy; it sleeps between samples and costs a few microseconds each. */
    SceUID thread = sceKernelCreateThread("sho_profiler", sampler, 64, 0x4000, 0,
                                          SCE_KERNEL_CPU_MASK_USER_2, NULL);
    int rc = thread >= 0 ? sceKernelStartThread(thread, 0, NULL) : thread;
    fprintf(stderr, "PROFILER start rc=%08X period_us=%u window_s=%u\n", (unsigned)rc,
            PROF_PERIOD_US, (unsigned)(PROF_WINDOW_US / 1000000u));
}

/* 00.92: executed guest MIPS instructions (counting builds only, see
   prepare_lean.count_instructions); reported per second with the frame. */
uint64_t sho_insn_count;
uint32_t sho_region136_calls, sho_region136_fallback;
void sho_insn_report(unsigned long long frame){
    static uint64_t last;static unsigned long long last_frame;
    const uint64_t now=sho_insn_count;
    fprintf(stderr,"PERF INSN frame=%llu frames=%llu guest_insns=%llu\n",frame,frame-last_frame,(unsigned long long)(now-last));
    { extern void sho_leaf_report(unsigned long long); sho_leaf_report(frame); }
    { extern void sho_guest133_report(unsigned long long); sho_guest133_report(frame); }
    { extern void sho_guest134_report(unsigned long long); sho_guest134_report(frame); }
    fprintf(stderr,"PERF REGION136 frame=%llu calls=%u fallback=%u local_state=1 ordered_stamps=1\n",frame,sho_region136_calls,sho_region136_fallback);
    sho_region136_calls=sho_region136_fallback=0;
    { extern void sho_sp_refresh(void); sho_sp_refresh(); }   /* RAM read window (claude_sp.inc) */
    last=now;last_frame=frame;
}

/* R2 267: native raster check counters, every report window. */
void sho_r2_report(unsigned long long frame){
    { extern uint64_t sho_r2_raster_hits,sho_r2_raster_fallbacks,sho_r2_raster_builds,sho_r2_raster_index_sum;
      fprintf(stderr,"PERF R2_RASTER frame=%llu hits=%llu fallbacks=%llu builds=%llu mean_index=%llu exact_hit_path=1\n",frame,
              (unsigned long long)sho_r2_raster_hits,(unsigned long long)sho_r2_raster_fallbacks,(unsigned long long)sho_r2_raster_builds,(unsigned long long)(sho_r2_raster_hits?sho_r2_raster_index_sum/sho_r2_raster_hits:0));
      sho_r2_raster_hits=sho_r2_raster_fallbacks=sho_r2_raster_builds=sho_r2_raster_index_sum=0; }
}
