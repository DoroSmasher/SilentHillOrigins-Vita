/* ---- P0 of the core split (diagnostic) ----
 * Question: which guest memory does the render half of the frame write (the span from the end of the tick 088DAD30 to the
 * end of 088DC644: 088F54B8 item pictures, 0886C8A0 foot shadows, 088DC508 the scene, 2D, present), and does the next
 * tick need any of it. Included by stage_diag.c, which wraps both ends. Off unless the bench arms it ("p0rw on").
 *
 * Write set, by memory comparison (catches the guest code's psp_write* and the native code's raw stores alike):
 *  - a learn frame (every P0_LEARN-th armed frame): a hash per 4 KB page of all guest memory at both ends; a page whose
 *    hash moved joins the copy set (a union, never shrinks);
 *  - the other frames: the copy set is copied at the start and compared word by word at the end; every changed word goes
 *    into a table (address, frames it changed in, last old/new value).
 * A frame in which another guest thread held the run token inside the span (sho_gc_other_us moved, wall44.c) is "mixed":
 * its writes may be that thread's; counted apart.
 *
 * Rollback ("p0roll on"): in clean copy frames every changed word outside the keep list is put back to its value from the
 * start of the span, i.e. the render half leaves guest memory as if it ran on another core. Same behaviour of the game
 * under rollback = the next tick needs nothing from the render half but the kept ranges. The keep list:
 * ux0:data/sho_native/bench/p0_keep.txt, lines "<lo hex> <hi hex> [note]" (hi exclusive).
 * The game thread's stack below its sp at the start of the span is scratch: reported as one line, never rolled back.
 *
 * Report (every P0_REPORT copy frames, and on "p0rw off"): "P0RW SUMMARY ..." then "P0RW RUN lo hi words clean mixed
 * old new" per run of changed words (gap <= 16 bytes), sorted by address. */
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
volatile int sho_bench_p0, sho_bench_p0roll;
extern volatile uint32_t sho_gc_other_us;
#define P0_LO 0x08800000u
#define P0_HI 0x0A000000u
#define P0_PAGE 4096u
#define P0_LEARN 16u
#define P0_REPORT 600u
#define P0_COPY_MAX 2048u      /* pages: 8 MB at most */
#define P0_TAB (1u << 17)
#define P0_KEEP 64u
typedef struct { uint32_t addr, clean, mixed, old, now; } p0_word;
static struct {
    int ready, failed, armed;
    unsigned npages; uint32_t *guest; uint32_t **host; uint32_t *hash; uint8_t *in_copy;
    unsigned ncopy, cap; uint32_t *copy_page; uint32_t *copy;
    unsigned frame, learn_frames, copy_frames, escaped_pages, mixed_frames, rolled_frames, learn_added, copy_full;
    uint64_t rolled_words, kept_words, stack_words, changed_words;
    uint32_t sp0, other0, stack_lo, stack_hi; int learning;
    unsigned nkeep; uint32_t keep_lo[P0_KEEP], keep_hi[P0_KEEP];
    p0_word *tab; unsigned ntab, tab_full;
    uint64_t us_start, us_end;
} P0;
/* ---- P0d (2026-11-19): the stall finder. The rollback can stop the game thread in a wait (vrw175d-177d: 08982FCC's look for
 * a free display buffer, and more). A watchdog thread sees the frame count stand still for 1.5 s and puts back, in the guest
 * memory the stuck thread polls, the values the render half wrote in the last rolled-back frame: first the lower half of
 * them by address, then the upper. The half that frees the game becomes the rollback's whole scope (p0_lo..p0_hi); the
 * next stall halves it again, down to a few words: "P0RW CULPRIT". Then the rollback stops (p0_done) and the run goes on. */
#include <psp2/kernel/threadmgr.h>
#define P0_RL 65536u
static uint32_t *p0_rl_addr, *p0_rl_old, *p0_rl_new; static uint32_t **p0_rl_host; static volatile unsigned p0_rl_n;
static volatile uint32_t p0_lo, p0_hi = 0xFFFFFFFFu;
static volatile int p0_done, p0_wd_started;
static volatile unsigned p0_total;   /* render halves ended, never reset */
static unsigned p0_apply(uint32_t lo, uint32_t hi){
    unsigned k = 0;
    for (unsigned i = 0; i < p0_rl_n; i++) if (p0_rl_addr[i] >= lo && p0_rl_addr[i] < hi) { *p0_rl_host[i] = p0_rl_new[i]; k++; }
    return k;
}
static int p0_moves(unsigned before, unsigned ms){
    for (unsigned t = 0; t < ms; t += 50u) { sceKernelDelayThread(50000); if (p0_total != before) return 1; }
    return 0;
}
static int p0_cmp_u32(const void *a, const void *b){ const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void p0_stall(void){
    const unsigned n = p0_rl_n, before = p0_total;
    uint32_t *v = malloc((n ? n : 1u) * sizeof *v);
    if (!v) { fprintf(stderr, "P0RW STALL no memory\n"); p0_done = 1; p0_apply(0u, 0xFFFFFFFFu); return; }
    memcpy(v, p0_rl_addr, n * sizeof *v); qsort(v, n, sizeof *v, p0_cmp_u32);
    unsigned u = 0; for (unsigned i = 0; i < n; i++) if (!u || v[i] != v[u - 1u]) v[u++] = v[i];
    fprintf(stderr, "P0RW STALL frames=%u scope=%08X-%08X rolled_words=%u\n", before, (unsigned)p0_lo, (unsigned)p0_hi, u);
    if (u <= 8u) {
        for (unsigned i = 0; i < p0_rl_n; i++)
            fprintf(stderr, "P0RW CULPRIT %08X render_wrote=%08X rolled_back_to=%08X\n", (unsigned)p0_rl_addr[i], (unsigned)p0_rl_new[i], (unsigned)p0_rl_old[i]);
        p0_done = 1; p0_apply(0u, 0xFFFFFFFFu);
        fprintf(stderr, "P0RW CULPRIT done: the game %s\n", p0_moves(before, 1500u) ? "runs again" : "is still stuck");
        free(v); return;
    }
    const uint32_t m = v[u / 2u];
    free(v);
    unsigned k = p0_apply(0u, m);
    if (p0_moves(before, 800u)) { p0_hi = m; fprintf(stderr, "P0RW STALL freed by the lower half (%u words): scope %08X-%08X\n", k, (unsigned)p0_lo, (unsigned)p0_hi); return; }
    k = p0_apply(m, 0xFFFFFFFFu);
    if (p0_moves(before, 800u)) { p0_lo = m; fprintf(stderr, "P0RW STALL freed by the upper half (%u words, lower already put back): scope %08X-%08X\n", k, (unsigned)p0_lo, (unsigned)p0_hi); return; }
    p0_done = 1;
    fprintf(stderr, "P0RW STALL not freed by the render half's values: the wait is on something else; rollback off\n");
}
static int p0_watchdog(SceSize a, void *argp){
    (void)a; (void)argp;
    unsigned last = p0_total; uint64_t since = sceKernelGetProcessTimeWide();
    for (;;) {
        sceKernelDelayThread(100000);
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (!sho_bench_p0 || !sho_bench_p0roll || p0_done || p0_total != last) { last = p0_total; since = now; continue; }
        if (now - since < 1500000u) continue;
        p0_stall();
        last = p0_total; since = sceKernelGetProcessTimeWide();
    }
    return 0;
}
static void p0_watchdog_start(void){
    if (p0_wd_started) return;
    p0_wd_started = 1;
    p0_rl_addr = malloc(P0_RL * sizeof *p0_rl_addr); p0_rl_old = malloc(P0_RL * sizeof *p0_rl_old); p0_rl_new = malloc(P0_RL * sizeof *p0_rl_new);
    p0_rl_host = malloc(P0_RL * sizeof *p0_rl_host);
    if (!p0_rl_addr || !p0_rl_old || !p0_rl_new || !p0_rl_host) { fprintf(stderr, "P0RW WATCHDOG no memory\n"); return; }
    const SceUID t = sceKernelCreateThread("p0_watchdog", p0_watchdog, 0x10000100, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) { fprintf(stderr, "P0RW WATCHDOG refused %08X\n", (unsigned)t); return; }
    fprintf(stderr, "P0RW WATCHDOG tid=%08X\n", (unsigned)t);
}
/* ---- P0e (2026-11-20): two views, as the pipeline will have them. vrw175d-178d rolled back the render half's own state too
 * (the next render saw it undone: the picture stopped while the game ran on). Now the tick sees guest memory without the
 * render half's writes (rolled back at the end of the span, as before), and the render half sees its own: at the start of
 * the next span (the copy for the comparison already taken = the tick's view) every rolled-back word the tick left alone is
 * put back to the render's value. A word the tick wrote in between is a CONFLICT: both halves write it (shared state the
 * frame packet must carry); the tick's value stays. */
#define P0_CF 4096u
typedef struct { uint32_t addr, n, tick, render; } p0_cf;
static p0_cf P0CF[P0_CF]; static unsigned p0_cf_n, p0_cf_full; static uint64_t p0_restored, p0_conflicts;
static void p0_views(void){
    if (!sho_bench_p0roll || p0_done || !p0_rl_host) return;
    for (unsigned i = 0; i < p0_rl_n; i++) {
        uint32_t *h = p0_rl_host[i];
        if (*h == p0_rl_old[i]) { *h = p0_rl_new[i]; p0_restored++; continue; }
        p0_conflicts++;
        uint32_t k = (p0_rl_addr[i] >> 2) * 0x9E3779B1u >> 20;
        for (unsigned t = 0; t < 32u; t++, k = (k + 1u) & (P0_CF - 1u)) {
            p0_cf *e = &P0CF[k];
            if (!e->addr) { if (p0_cf_n >= P0_CF * 3u / 4u) { p0_cf_full++; break; } e->addr = p0_rl_addr[i]; p0_cf_n++; }
            if (e->addr != p0_rl_addr[i]) continue;
            e->n++; e->tick = *h; e->render = p0_rl_new[i];
            break;
        }
    }
    p0_rl_n = 0;
}
static int p0_cmp_cf(const void *a, const void *b){ const uint32_t x = ((const p0_cf *)a)->addr, y = ((const p0_cf *)b)->addr; return x < y ? -1 : x > y; }
static void p0_cf_report(void){
    static p0_cf v[P0_CF]; unsigned n = 0;
    for (unsigned i = 0; i < P0_CF; i++) if (P0CF[i].addr) v[n++] = P0CF[i];
    qsort(v, n, sizeof v[0], p0_cmp_cf);
    for (unsigned i = 0; i < n; i++) fprintf(stderr, "P0RW CONFLICT %08X n=%u tick=%08X render=%08X\n", (unsigned)v[i].addr, (unsigned)v[i].n, (unsigned)v[i].tick, (unsigned)v[i].render);
    fprintf(stderr, "P0RW VIEWS restored=%llu conflicts=%llu conflict_words=%u full=%u\n", (unsigned long long)p0_restored, (unsigned long long)p0_conflicts, n, p0_cf_full);
    memset(P0CF, 0, sizeof P0CF); p0_cf_n = 0; p0_cf_full = 0; p0_restored = p0_conflicts = 0;
}
static uint32_t p0_hpage(const uint32_t *w){
    uint32_t a = 0x9E3779B9u, b = 0x85EBCA6Bu;
    for (unsigned i = 0; i < P0_PAGE / 4u; i += 2) { a = (a << 5 | a >> 27) + w[i]; b = (b << 7 | b >> 25) + w[i + 1]; }
    return a ^ (b * 0x27D4EB2Du);
}
static void p0_keep_load(void){
    P0.nkeep = 0;
    FILE *f = fopen("ux0:data/sho_native/bench/p0_keep.txt", "r");
    if (!f) { fprintf(stderr, "P0RW KEEP none\n"); return; }
    char line[256];
    while (P0.nkeep < P0_KEEP && fgets(line, sizeof line, f)) {
        unsigned lo, hi, pa;
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        if (line[0] == '#') continue;
        if (sscanf(line, "ptr %x %x", &pa, &hi) == 2) {   /* P0c: "ptr <guest address of a pointer> <size hex>": keep [*pointer, +size) */
            lo = 0;
            for (unsigned i = 0; i < P0.npages; i++) if (P0.guest[i] == (pa & ~(P0_PAGE - 1u))) { lo = P0.host[i][(pa & (P0_PAGE - 1u)) / 4u]; break; }
            fprintf(stderr, "P0RW KEEP pointer %08X -> %08X\n", pa, lo);
            if (!lo) continue;
            hi += lo;
        } else if (sscanf(line, "%x %x", &lo, &hi) != 2) continue;
        if (hi <= lo) continue;
        P0.keep_lo[P0.nkeep] = lo; P0.keep_hi[P0.nkeep] = hi; P0.nkeep++;
        fprintf(stderr, "P0RW KEEP %08X %08X %s\n", lo, hi, line);
    }
    fclose(f);
    fprintf(stderr, "P0RW KEEP ranges=%u\n", P0.nkeep);
}
static int p0_kept(uint32_t a){
    for (unsigned i = 0; i < P0.nkeep; i++) if (a >= P0.keep_lo[i] && a < P0.keep_hi[i]) return 1;
    return 0;
}
static int p0_setup(void){
    if (P0.ready) return 1;
    if (P0.failed) return 0;
    P0.failed = 1;
    const unsigned max = (P0_HI - P0_LO) / P0_PAGE + 4096u;
    P0.guest = malloc(max * sizeof *P0.guest); P0.host = malloc(max * sizeof *P0.host); P0.hash = malloc(max * sizeof *P0.hash);
    P0.in_copy = calloc(max, 1); P0.tab = calloc(P0_TAB, sizeof *P0.tab);
    if (!P0.guest || !P0.host || !P0.hash || !P0.in_copy || !P0.tab) { fprintf(stderr, "P0RW no memory for the tables\n"); return 0; }
    for (uint32_t a = P0_LO; a < P0_HI; a += P0_PAGE) {
        uint32_t *p = psp_mem_ptr(a, P0_PAGE);
        if (p) { P0.guest[P0.npages] = a; P0.host[P0.npages] = p; P0.npages++; }
    }
    uint32_t mb = 0, ms = 0; psp_mem_module_region(&mb, &ms);
    if (ms && (mb + ms <= P0_LO || mb >= P0_HI))   /* a module image outside the RAM window: its pages too */
        for (uint32_t a = mb & ~(P0_PAGE - 1u); a + P0_PAGE <= mb + ms && P0.npages < max; a += P0_PAGE) {
            uint32_t *p = psp_mem_ptr(a, P0_PAGE);
            if (p) { P0.guest[P0.npages] = a; P0.host[P0.npages] = p; P0.npages++; }
        }
    for (P0.cap = P0_COPY_MAX; P0.cap >= 64u; P0.cap /= 2u) if ((P0.copy = malloc((size_t)P0.cap * P0_PAGE)) != NULL) break;
    P0.copy_page = malloc(P0_COPY_MAX * sizeof *P0.copy_page);
    if (!P0.copy || !P0.copy_page) { fprintf(stderr, "P0RW no memory for the copies\n"); return 0; }
    fprintf(stderr, "P0RW SETUP pages=%u (%.1f MB) module=%08X+%X copy_cap=%u pages\n", P0.npages, P0.npages * (P0_PAGE / 1048576.0), (unsigned)mb, (unsigned)ms, P0.cap);
    P0.failed = 0; P0.ready = 1;
    return 1;
}
static void p0_note(uint32_t addr, uint32_t old, uint32_t now, int mixed){
    uint32_t h = (addr >> 2) * 0x9E3779B1u >> 15;
    for (unsigned n = 0; n < 64u; n++, h = (h + 1u) & (P0_TAB - 1u)) {
        p0_word *e = &P0.tab[h];
        if (!e->addr) { if (P0.ntab >= P0_TAB * 3u / 4u) { P0.tab_full++; return; } e->addr = addr; P0.ntab++; }
        if (e->addr != addr) continue;
        if (mixed) e->mixed++; else e->clean++;
        e->old = old; e->now = now;
        return;
    }
    P0.tab_full++;
}
static int p0_cmp(const void *a, const void *b){
    const uint32_t x = ((const p0_word *)a)->addr, y = ((const p0_word *)b)->addr;
    return x < y ? -1 : x > y;
}
static void p0_report(const char *why){
    if (!P0.ready) return;
    p0_word *v = malloc((size_t)(P0.ntab ? P0.ntab : 1u) * sizeof *v);
    if (!v) { fprintf(stderr, "P0RW REPORT no memory\n"); return; }
    unsigned n = 0;
    for (unsigned i = 0; i < P0_TAB; i++) if (P0.tab[i].addr) v[n++] = P0.tab[i];
    qsort(v, n, sizeof *v, p0_cmp);
    unsigned runs = 0;
    for (unsigned i = 0; i < n; ) {
        unsigned j = i; uint32_t clean = v[i].clean, mixed = v[i].mixed;
        while (j + 1u < n && v[j + 1u].addr - v[j].addr <= 16u) { j++; if (v[j].clean > clean) clean = v[j].clean; if (v[j].mixed > mixed) mixed = v[j].mixed; }
        runs++;
        fprintf(stderr, "P0RW RUN %08X %08X words=%u clean=%u mixed=%u old=%08X new=%08X%s\n", (unsigned)v[i].addr, (unsigned)(v[j].addr + 4u), j - i + 1u,
                (unsigned)clean, (unsigned)mixed, (unsigned)v[i].old, (unsigned)v[i].now, p0_kept(v[i].addr) ? " keep" : "");
        i = j + 1u;
    }
    free(v);
    fprintf(stderr, "P0RW SUMMARY why=%s frames=%u learn=%u learn_added=%u escaped_pages=%u copy=%u mixed=%u rolled=%u pages=%u copy_pages=%u copy_full=%u words=%u runs=%u tab_full=%u "
            "changed=%llu rolled_words=%llu kept_words=%llu stack=%08X-%08X stack_words=%llu span_us=%.1f\n",
            why, P0.frame, P0.learn_frames, P0.learn_added, P0.escaped_pages, P0.copy_frames, P0.mixed_frames, P0.rolled_frames, P0.npages, P0.ncopy, P0.copy_full, P0.ntab, runs, P0.tab_full,
            (unsigned long long)P0.changed_words, (unsigned long long)P0.rolled_words, (unsigned long long)P0.kept_words,
            (unsigned)P0.stack_lo, (unsigned)P0.stack_hi, (unsigned long long)P0.stack_words, P0.frame ? (double)P0.us_end / P0.frame : 0.0);
    p0_cf_report();
    memset(P0.tab, 0, P0_TAB * sizeof *P0.tab); P0.ntab = 0; P0.tab_full = 0;
    P0.frame = P0.learn_frames = P0.escaped_pages = P0.copy_frames = P0.mixed_frames = P0.rolled_frames = 0;
    P0.changed_words = P0.rolled_words = P0.kept_words = P0.stack_words = 0; P0.us_end = 0;
}
/* the start of the render half: the end of the tick */
static void p0_span_begin(void){
    if (!sho_bench_p0) {
        if (P0.armed) { p0_report("off"); P0.armed = 0; }
        return;
    }
    if (!P0.armed) { if (!p0_setup()) return; p0_keep_load(); p0_watchdog_start(); P0.armed = 1; fprintf(stderr, "P0RW ARMED roll=%d\n", (int)sho_bench_p0roll); }
    P0.us_start = sceKernelGetProcessTimeWide();
    P0.sp0 = psp_cpu.r[29]; P0.other0 = sho_gc_other_us;
    P0.learning = P0.frame % P0_LEARN == 0u || !P0.ncopy;
    /* P0b: the copy set is copied in every frame (learn frames too), so every frame is compared and rolled back */
    if (P0.learning) for (unsigned i = 0; i < P0.npages; i++) if (!P0.in_copy[i]) P0.hash[i] = p0_hpage(P0.host[i]);
    for (unsigned c = 0; c < P0.ncopy; c++) memcpy(P0.copy + (size_t)c * (P0_PAGE / 4u), P0.host[P0.copy_page[c]], P0_PAGE);
    p0_views();
}
/* the end of the render half: the end of 088DC644 */
static void p0_span_end(void){
    if (!P0.armed || !sho_bench_p0) return;
    const int mixed = sho_gc_other_us != P0.other0;
    const uint32_t slo = P0.sp0 > 0x80000u ? P0.sp0 - 0x80000u : 0u, shi = P0.sp0;   /* 512 KB below sp: the frames the span pushed */
    if (!P0.stack_lo || slo < P0.stack_lo) P0.stack_lo = slo;
    if (shi > P0.stack_hi) P0.stack_hi = shi;
    const unsigned ncopy = P0.ncopy;   /* the pages copied at the start of this span */
    if (P0.learning) {
        P0.learn_frames++;
        for (unsigned i = 0; i < P0.npages; i++) {
            if (P0.in_copy[i] || p0_hpage(P0.host[i]) == P0.hash[i]) continue;
            if (ncopy) P0.escaped_pages++;   /* written outside the copy set: not rolled back in this frame */
            if (P0.ncopy >= P0.cap) { P0.copy_full++; continue; }
            P0.in_copy[i] = 1; P0.copy_page[P0.ncopy++] = i; P0.learn_added++;
        }
    }
    if (ncopy) {
        P0.copy_frames++;
        if (mixed) P0.mixed_frames++;
        const int roll = sho_bench_p0roll && !mixed && !p0_done;
        if (roll) { P0.rolled_frames++; p0_rl_n = 0; }
        for (unsigned c = 0; c < ncopy; c++) {
            const unsigned pi = P0.copy_page[c];
            uint32_t *now = P0.host[pi]; const uint32_t *old = P0.copy + (size_t)c * (P0_PAGE / 4u);
            if (!memcmp(now, old, P0_PAGE)) continue;
            const uint32_t base = P0.guest[pi]; const uint64_t rolled0 = P0.rolled_words;
            for (unsigned w = 0; w < P0_PAGE / 4u; w++) {
                if (now[w] == old[w]) continue;
                const uint32_t a = base + w * 4u;
                P0.changed_words++;
                if (a >= slo && a < shi) { P0.stack_words++; continue; }
                p0_note(a, old[w], now[w], mixed);
                if (!roll) continue;
                if (p0_kept(a) || a < p0_lo || a >= p0_hi) { P0.kept_words++; continue; }
                if (p0_rl_host && p0_rl_n < P0_RL) { const unsigned r = p0_rl_n; p0_rl_addr[r] = a; p0_rl_old[r] = old[w]; p0_rl_new[r] = now[w]; p0_rl_host[r] = &now[w]; p0_rl_n = r + 1u; }
                now[w] = old[w]; P0.rolled_words++;
            }
            if (P0.rolled_words != rolled0) psp_mem_mark_write(base, P0_PAGE);   /* caches keyed by guest bytes see the rollback */
        }
    }
    P0.frame++; p0_total++;
    P0.us_end += (uint32_t)(sceKernelGetProcessTimeWide() - P0.us_start);
    if (P0.copy_frames && P0.copy_frames % P0_REPORT == 0u) p0_report("periodic");
}
