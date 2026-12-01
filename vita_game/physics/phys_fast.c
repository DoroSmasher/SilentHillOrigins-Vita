/* fab54 physf: the switch between the two arithmetic paths of the physics,
 * the page table of its memory accesses, the PERF PHYS timer and the
 * physcheck diagnostic (phys_common.h, "the Vita path").
 *
 * ux0:data/sho_native/physfast.txt  "1" or no file: the Vita path (plain VFP
 *     float arithmetic, direct memory); "0": the PSP-exact path (sho_fadd68,
 *     VFPU lane rules, the runtime's checked accessors), as fab21..fab53.
 * ux0:data/sho_native/physcheck.txt  "1": every 120th physics step runs
 *     twice from the same state, first exact, then Vita; the exact run's
 *     memory is compared with the Vita run's and the state is left as the
 *     Vita run made it. "N" > 1: every Nth step. No file / "0": off.
 * Both files are read once at boot (s1c: no file opens on the game thread).
 *
 * The comparison: the guest user RAM (08800000..0A000000) and the module
 * image are copied before the step (one ~30 MB block, allocated on the first
 * check); after the exact run every changed word is recorded and the changed
 * 256-byte blocks are copied back (and marked written); the CPU registers are
 * restored; the Vita run follows. Logged: per integrated body (089C2644 /
 * 089C296C / 089C23EC) the largest difference of position, rotation, linear
 * and angular velocity, and over all changed words the number that differ,
 * the largest float difference and the words that look like integers
 * (pointers, counts, flags: a difference there means a different contact
 * or branch, not rounding). The guest stack below sp is skipped (dead
 * frames). Host-side effects of guest callbacks the physics makes (contact
 * handlers: sounds, events) run twice on a check step.
 *
 * street-fix: both files and the whole comparison exist only in a build with
 * SHO_PHYS_DIAG 1 (phys_common.h); an ordinary build has the Vita path alone
 * and ignores the files. */
#include "phys_common.h"

#ifdef PHYS_FAST_BUILD
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#if !PHYS_FAST_FIXED
uint8_t phys_fast_on = 1;
uint8_t phys_check_rec;
static unsigned phys_check_period;
#define PHYS_FAST_SHOWN ((unsigned)phys_fast_on)
#else
#define PHYS_FAST_SHOWN 1u
#endif
extern volatile uint64_t sho_prof_frame_seq;

/* ---- page table ---------------------------------------------------------- */
static uint32_t pg_mod_base, pg_mod_size;
#if SHO_FIX_PHYS_PAGE_DELTA
uintptr_t phys_page_delta[0x2000];
static int pg_ready;
/* Two passes: what each page is on its own, then a page keeps its entry only
 * when the next one continues the same block (phys_common.h). In place and
 * upwards, so each page is compared with its neighbour's own value. */
static void phys_pages_fill(void)
{
    uint32_t mb = 0, ms = 0;
    psp_mem_module_region(&mb, &ms);
    for (uint32_t i = 0; i < 0x2000u; i++) {
        const uint32_t a = 0x08000000u + (i << 12);
        /* psp_mem_ptr maps a RAM span that only partly overlaps the module
         * image to RAM: such a page is not one backing for us */
        const int touches = ms && a < mb + ms && a + 0x1000u > mb;
        const int inside = ms && a >= mb && a + 0x1000u <= mb + ms;
        const void *p = !touches || inside ? psp_mem_ptr(a, 0x1000u) : NULL;
        phys_page_delta[i] = p ? (uintptr_t)p - (i << 12) : 0;
    }
    for (uint32_t i = 0; i < 0x2000u; i++)
        if (i == 0x1FFFu || phys_page_delta[i] != phys_page_delta[i + 1u]) phys_page_delta[i] = 0;
    pg_mod_base = mb; pg_mod_size = ms; pg_ready = 1;
}
static inline void phys_pages_ready(void) { if (__builtin_expect(!pg_ready, 0)) phys_pages_fill(); }
static void phys_pages_check(void)
{
    uint32_t mb = 0, ms = 0;
    psp_mem_module_region(&mb, &ms);
    if (!pg_ready || mb != pg_mod_base || ms != pg_mod_size) phys_pages_fill();
}
/* Misses of the short path. Game code reaches the physics helpers before the
 * first step, so the first miss builds the table. */
void *phys_fast_span(uint32_t addr, uint32_t n)
{
    phys_pages_ready();
    const uint32_t off = (addr & PSP_ADDR_MASK) - 0x08000000u;
    if (off >= 0x02000000u || !n || n > 0x02000000u - off) return NULL;
    const uint32_t i0 = off >> 12, i1 = (off + n - 1u) >> 12;
    const uintptr_t d = phys_page_delta[i0];
    if (!d) return NULL;
    /* entry i equal to d says that page i + 1 continues the block */
    for (uint32_t i = i0 + 1u; i < i1; i++) if (phys_page_delta[i] != d) return NULL;
    return (void *)(d + off);
}
uint32_t phys_r32_cold(uint32_t a) { phys_pages_ready(); return psp_read32(a); }
float phys_rf_cold(uint32_t a) { phys_pages_ready(); return psp_read_f32(a); }
uint16_t phys_r16_cold(uint32_t a) { phys_pages_ready(); return psp_read16(a); }
uint8_t phys_r8_cold(uint32_t a) { phys_pages_ready(); return psp_read8(a); }
#else
uint8_t *phys_page[0x2000];
uint8_t *phys_page_fill(uint32_t idx)
{
    const uint32_t a = 0x08000000u + (idx << 12);
    uint32_t mb = 0, ms = 0;
    psp_mem_module_region(&mb, &ms);
    /* psp_mem_ptr maps a RAM span that only partly overlaps the module
     * image to RAM: such a page is not one backing for us */
    const int touches = ms && a < mb + ms && a + 0x1000u > mb;
    const int inside = ms && a >= mb && a + 0x1000u <= mb + ms;
    uint8_t *b = (uint8_t *)1;
    if (!touches || inside) { void *p = psp_mem_ptr(a, 0x1000u); if (p) b = (uint8_t *)p; }
    phys_page[idx] = b;
    return b;
}
static void phys_pages_check(void)
{
    uint32_t mb = 0, ms = 0;
    psp_mem_module_region(&mb, &ms);
    if (mb != pg_mod_base || ms != pg_mod_size) {
        memset(phys_page, 0, sizeof phys_page);
        pg_mod_base = mb; pg_mod_size = ms;
    }
}
#endif

#if !PHYS_FAST_FIXED
/* ---- config ---------------------------------------------------------------- */
static int phys_read_int(const char *path, int *v)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    const int ok = fscanf(f, "%d", v) == 1;
    fclose(f);
    return ok ? 1 : -1;
}
__attribute__((constructor)) static void phys_fast_boot(void)
{
    int v = 1;
    const int hf = phys_read_int("ux0:data/sho_native/physfast.txt", &v);
    if (hf > 0) phys_fast_on = v != 0;
    int c = 0;
    const int hc = phys_read_int("ux0:data/sho_native/physcheck.txt", &c);
    phys_check_period = hc > 0 && c > 0 ? (c == 1 ? 120u : (unsigned)c) : 0u;
    fprintf(stderr, "PHYS FAST CONFIG fast=%u (physfast.txt %s) check=%u period=%u (physcheck.txt %s)\n",
            (unsigned)phys_fast_on, hf > 0 ? "read" : hf < 0 ? "unreadable" : "absent",
            phys_check_period ? 1u : 0u, phys_check_period, hc > 0 ? "read" : hc < 0 ? "unreadable" : "absent");
}

/* ---- physcheck ------------------------------------------------------------- */
#define PC_BODIES 256
#define PC_WORDS 65536u
#define PC_BLOCK 256u
typedef struct { uint8_t *host; uint8_t *snap; uint32_t guest, bytes; } pc_region;
static pc_region pc_reg[2];
static unsigned pc_nreg;
static uint8_t *pc_buf;
static int pc_failed;
static uint32_t pc_body_m[PC_BODIES], pc_body_v[PC_BODIES];
static float pc_body_e[PC_BODIES][18];
static unsigned pc_nbody, pc_nbody_seen;
static uint32_t pc_key[PC_WORDS], pc_val[PC_WORDS];   /* the exact run's changed words */
static unsigned pc_nword;
static uint64_t pc_nword_all;
static struct { unsigned checks; float pos, rot, vel, ang, fmax_abs, fmax_rel; uint64_t other, diff; } pc_sum;

void phys_check_note(uint32_t m, uint32_t v)
{
    pc_nbody_seen++;
    for (unsigned i = 0; i < pc_nbody; i++) if (pc_body_m[i] == m) return;
    if (pc_nbody < PC_BODIES) { pc_body_m[pc_nbody] = m; pc_body_v[pc_nbody] = v; pc_nbody++; }
}
static void pc_body_read(unsigned i, float out[18])
{
    const uint8_t *m = (const uint8_t *)psp_mem_ptr(pc_body_m[i], 64), *v = (const uint8_t *)psp_mem_ptr(pc_body_v[i], 32);
    static const uint8_t rot[9] = { 0, 4, 8, 16, 20, 24, 32, 36, 40 };
    for (int k = 0; k < 18; k++) out[k] = 0.0f;
    if (m) { for (int k = 0; k < 3; k++) out[k] = phys_ldf(m, 48u + 4u * (uint32_t)k); for (int k = 0; k < 9; k++) out[3 + k] = phys_ldf(m, rot[k]); }
    if (v) { for (int k = 0; k < 3; k++) out[12 + k] = phys_ldf(v, 4u * (uint32_t)k); for (int k = 0; k < 3; k++) out[15 + k] = phys_ldf(v, 16u + 4u * (uint32_t)k); }
}
static int pc_setup(void)
{
    if (pc_buf) return 1;
    if (pc_failed) return 0;
    uint32_t mb = 0, ms = 0;
    psp_mem_module_region(&mb, &ms);
    pc_nreg = 0;
    uint8_t *ram = (uint8_t *)psp_mem_ptr(0x08800000u, 0x01800000u);
    if (ram) pc_reg[pc_nreg++] = (pc_region){ ram, NULL, 0x08800000u, 0x01800000u };
    uint8_t *mod = ms ? (uint8_t *)psp_mem_ptr(mb, ms) : NULL;
    if (mod && mod != ram + (mb - 0x08800000u)) pc_reg[pc_nreg++] = (pc_region){ mod, NULL, mb, ms & ~3u };
    uint32_t total = 0;
    for (unsigned r = 0; r < pc_nreg; r++) total += pc_reg[r].bytes;
    const uint32_t size = (total + 0xFFFFFu) & ~0xFFFFFu;
    const SceUID uid = sceKernelAllocMemBlock("phys_check", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, NULL);
    void *base = NULL;
    if (uid < 0 || sceKernelGetMemBlockBase(uid, &base) < 0 || !base) {
        fprintf(stderr, "PHYS CHECK snapshot of %u KB not allocated (0x%08X): check off\n", (unsigned)(size >> 10), (unsigned)uid);
        pc_failed = 1; phys_check_period = 0;
        return 0;
    }
    pc_buf = (uint8_t *)base;
    uint32_t at = 0;
    for (unsigned r = 0; r < pc_nreg; r++) { pc_reg[r].snap = pc_buf + at; at += pc_reg[r].bytes; }
    fprintf(stderr, "PHYS CHECK snapshot %u KB, regions=%u (ram %08X+%X, module %08X+%X)\n", (unsigned)(size >> 10), pc_nreg,
            pc_reg[0].guest, pc_reg[0].bytes, pc_nreg > 1 ? pc_reg[1].guest : 0u, pc_nreg > 1 ? pc_reg[1].bytes : 0u);
    return 1;
}
static inline int pc_dead_stack(uint32_t a, uint32_t sp) { return a < sp && a >= sp - 0x10000u; }
static inline int pc_floatish(uint32_t b) { const uint32_t e = (b >> 23) & 0xFFu; return !(b & 0x7FFFFFFFu) || (e >= 0x30u && e < 0xC0u); }
/* After the exact run: record the changed words, copy the changed blocks back. */
static void pc_record_and_restore(uint32_t sp)
{
    pc_nword = 0; pc_nword_all = 0;
    for (unsigned r = 0; r < pc_nreg; r++) {
        pc_region *R = &pc_reg[r];
        for (uint32_t o = 0; o < R->bytes; o += PC_BLOCK) {
            const uint32_t n = R->bytes - o < PC_BLOCK ? R->bytes - o : PC_BLOCK;
            if (!memcmp(R->host + o, R->snap + o, n)) continue;
            for (uint32_t w = 0; w + 4u <= n; w += 4u) {
                uint32_t x, y; memcpy(&x, R->host + o + w, 4); memcpy(&y, R->snap + o + w, 4);
                if (x == y || pc_dead_stack(R->guest + o + w, sp)) continue;
                pc_nword_all++;
                if (pc_nword < PC_WORDS) { pc_key[pc_nword] = (r << 28) | (o + w); pc_val[pc_nword] = x; pc_nword++; }
            }
            memcpy(R->host + o, R->snap + o, n);
            psp_mem_mark_write(R->guest + o, n);
        }
    }
}
typedef struct { uint64_t fwords, diff, other; float max_abs, max_rel; uint32_t worst; } pc_cmp;
static void pc_compare_word(pc_cmp *c, uint32_t key, uint32_t e, uint32_t f)
{
    if (e == f) return;
    c->diff++;
    if (!pc_floatish(e) || !pc_floatish(f)) { c->other++; return; }
    float fe, ff; memcpy(&fe, &e, 4); memcpy(&ff, &f, 4);
    const float d = __builtin_fabsf(fe - ff), m = __builtin_fabsf(fe) > __builtin_fabsf(ff) ? __builtin_fabsf(fe) : __builtin_fabsf(ff);
    if (d > c->max_abs) { c->max_abs = d; c->worst = pc_reg[key >> 28].guest + (key & 0x0FFFFFFFu); }
    if (m > 1e-3f && d / m > c->max_rel) c->max_rel = d / m;
}
/* After the Vita run: its changed words against the exact run's. */
static void pc_compare(uint32_t sp, pc_cmp *c)
{
    memset(c, 0, sizeof *c);
    unsigned ei = 0;
    for (unsigned r = 0; r < pc_nreg; r++) {
        const pc_region *R = &pc_reg[r];
        for (uint32_t o = 0; o < R->bytes; o += PC_BLOCK) {
            const uint32_t n = R->bytes - o < PC_BLOCK ? R->bytes - o : PC_BLOCK;
            const uint32_t kb = (r << 28) | o;
            const int same = !memcmp(R->host + o, R->snap + o, n);
            if (same && !(ei < pc_nword && pc_key[ei] < kb + n)) continue;
            for (uint32_t w = 0; w + 4u <= n; w += 4u) {
                const uint32_t key = kb + w;
                uint32_t f, s; memcpy(&f, R->host + o + w, 4); memcpy(&s, R->snap + o + w, 4);
                while (ei < pc_nword && pc_key[ei] < key) ei++;   /* (only when the list overflowed) */
                const int in_e = ei < pc_nword && pc_key[ei] == key;
                const uint32_t e = in_e ? pc_val[ei] : s;
                if (in_e) ei++;
                if (pc_dead_stack(R->guest + o + w, sp)) continue;
                if (f != s) c->fwords++;
                pc_compare_word(c, key, e, f);
            }
        }
    }
}
static void phys_check_step(uint32_t sim, float dt, void (*body)(uint32_t, float))
{
    static psp_cpu_state cpu;
    const uint32_t sp = PSP_;
    for (unsigned r = 0; r < pc_nreg; r++) memcpy(pc_reg[r].snap, pc_reg[r].host, pc_reg[r].bytes);
    cpu = psp_cpu;
    const uint8_t keep = phys_fast_on;
    /* exact */
    pc_nbody = 0; pc_nbody_seen = 0; phys_check_rec = 1; phys_fast_on = 0;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    body(sim, dt);
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    phys_check_rec = 0;
    for (unsigned i = 0; i < pc_nbody; i++) pc_body_read(i, pc_body_e[i]);
    pc_record_and_restore(sp);
    psp_cpu = cpu;
    /* Vita (the run the game keeps) */
    phys_fast_on = 1;
    const uint64_t t2 = sceKernelGetProcessTimeWide();
    body(sim, dt);
    const uint64_t t3 = sceKernelGetProcessTimeWide();
    phys_fast_on = keep;
    float dmax[4] = { 0, 0, 0, 0 }, mag[4] = { 0, 0, 0, 0 };   /* position, rotation, linear, angular */
    for (unsigned i = 0; i < pc_nbody; i++) {
        float f[18]; pc_body_read(i, f);
        for (int k = 0; k < 18; k++) {
            const int g = k < 3 ? 0 : k < 12 ? 1 : k < 15 ? 2 : 3;
            const float d = __builtin_fabsf(f[k] - pc_body_e[i][k]);
            if (d > dmax[g] || d != d) dmax[g] = d != d ? 1e30f : d;
            if (__builtin_fabsf(pc_body_e[i][k]) > mag[g]) mag[g] = __builtin_fabsf(pc_body_e[i][k]);
        }
    }
    pc_cmp c; pc_compare(sp, &c);
    pc_sum.checks++;
    if (dmax[0] > pc_sum.pos) pc_sum.pos = dmax[0];
    if (dmax[1] > pc_sum.rot) pc_sum.rot = dmax[1];
    if (dmax[2] > pc_sum.vel) pc_sum.vel = dmax[2];
    if (dmax[3] > pc_sum.ang) pc_sum.ang = dmax[3];
    if (c.max_abs > pc_sum.fmax_abs) pc_sum.fmax_abs = c.max_abs;
    if (c.max_rel > pc_sum.fmax_rel) pc_sum.fmax_rel = c.max_rel;
    pc_sum.other += c.other; pc_sum.diff += c.diff;
    fprintf(stderr, "PHYS CHECK n=%u bodies=%u/%u pos_max=%.3g rot_max=%.3g vel_max=%.3g ang_max=%.3g (|pos|<=%.4g |vel|<=%.4g)"
                    " words_exact=%llu words_fast=%llu diff_words=%llu int_diff=%llu float_max_abs=%.3g at %08X float_max_rel=%.3g"
                    " us_exact=%llu us_fast=%llu\n",
            pc_sum.checks, pc_nbody, pc_nbody_seen, (double)dmax[0], (double)dmax[1], (double)dmax[2], (double)dmax[3],
            (double)mag[0], (double)mag[2],
            (unsigned long long)pc_nword_all, (unsigned long long)c.fwords, (unsigned long long)c.diff, (unsigned long long)c.other,
            (double)c.max_abs, (unsigned)c.worst, (double)c.max_rel,
            (unsigned long long)(t1 - t0), (unsigned long long)(t3 - t2));
    if (!(pc_sum.checks % 10u))
        fprintf(stderr, "PHYS CHECK SUMMARY checks=%u pos_max=%.3g rot_max=%.3g vel_max=%.3g ang_max=%.3g float_max_abs=%.3g float_max_rel=%.3g diff_words=%llu int_diff=%llu\n",
                pc_sum.checks, (double)pc_sum.pos, (double)pc_sum.rot, (double)pc_sum.vel, (double)pc_sum.ang,
                (double)pc_sum.fmax_abs, (double)pc_sum.fmax_rel, (unsigned long long)pc_sum.diff, (unsigned long long)pc_sum.other);
}
#endif   /* !PHYS_FAST_FIXED */

/* ---- stage timers: sums and worst single step, read out with PERF PHYS ------ */
#if SHO_FIX_PHYS_STAGES
uint32_t phys_stage_count[PHYS_CN_COUNT];
static uint32_t ps_step[PHYS_ST_COUNT], ps_max[PHYS_ST_COUNT], pc_max[PHYS_CN_COUNT];
static uint64_t ps_sum[PHYS_ST_COUNT], pc_tot[PHYS_CN_COUNT];
uint64_t phys_stage_now(void) { return sceKernelGetProcessTimeWide(); }
uint64_t phys_stage_mark(unsigned stage, uint64_t since)
{
    const uint64_t now = sceKernelGetProcessTimeWide();
    ps_step[stage] += (uint32_t)(now - since);
    return now;
}
/* one step is over: into the sums (once per step, so a step's peak is seen whole) */
static void phys_stage_close(void)
{
    for (unsigned i = 0; i < PHYS_ST_COUNT; i++) {
        ps_sum[i] += ps_step[i];
        if (ps_step[i] > ps_max[i]) ps_max[i] = ps_step[i];
        ps_step[i] = 0;
    }
    for (unsigned i = 0; i < PHYS_CN_COUNT; i++) {
        pc_tot[i] += phys_stage_count[i];
        if (phys_stage_count[i] > pc_max[i]) pc_max[i] = phys_stage_count[i];
        phys_stage_count[i] = 0;
    }
}
static void phys_stage_reset(void)
{
    memset(ps_sum, 0, sizeof ps_sum); memset(ps_max, 0, sizeof ps_max);
    memset(pc_tot, 0, sizeof pc_tot); memset(pc_max, 0, sizeof pc_max);
}
/* " name=average/worst": microseconds per step, then counts per step */
static void phys_stage_format(char *o, size_t room, uint64_t calls)
{
    static const char *const st[PHYS_ST_COUNT] = { "pairs", "islands", "self", "prep", "solve", "sweep", "sleep", "second", "groups" };
    static const char *const cn[PHYS_CN_COUNT] = { "objects", "awake", "npairs", "contacts", "joints", "records", "swept" };
    const uint64_t c = calls ? calls : 1u;
    size_t at = 0;
    for (unsigned i = 0; i < PHYS_ST_COUNT && at < room; i++)
        at += (size_t)snprintf(o + at, room - at, " %s=%llu/%u", st[i], (unsigned long long)(ps_sum[i] / c), (unsigned)ps_max[i]);
    for (unsigned i = 0; i < PHYS_CN_COUNT && at < room; i++)
        at += (size_t)snprintf(o + at, room - at, " %s=%llu/%u", cn[i], (unsigned long long)(pc_tot[i] / c), (unsigned)pc_max[i]);
}
#endif

/* ---- the physics step, timed ----------------------------------------------- */
static uint64_t pt_us, pt_calls, pt_next, pt_start, pt_frame0, pt_steps;
void phys_fast_run(uint32_t sim, float dt, void (*body)(uint32_t, float))
{
    phys_pages_check();
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    pt_steps++;
    /* g1 (round G): the step is sampled as 0889DD80. Without this tag its
     * time fell to the caller, the main loop's frame step 088DAD30 (tour1c:
     * 4.6% of all samples, 0.61 of PERF PHYS time, corr 0.81 per 10 s). */
    const uint32_t prof_owner = sho_prof_fn;
    sho_prof_fn = 0x0889DD80u;
#if PHYS_FAST_FIXED
    body(sim, dt);
    static const char check_note[] = "";
#else
    if (phys_check_period && !(pt_steps % phys_check_period) && pc_setup()) phys_check_step(sim, dt, body);
    else body(sim, dt);
    const char *const check_note = phys_check_period ? " (check steps included)" : "";
#endif
    sho_prof_fn = prof_owner;
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    pt_us += t1 - t0; pt_calls++;
#if SHO_FIX_PHYS_STAGES
    phys_stage_close();
#endif
    if (!pt_next) {
        pt_next = t1 + 10000000u; pt_start = t1; pt_frame0 = sho_prof_frame_seq; pt_us = 0; pt_calls = 0;
#if SHO_FIX_PHYS_STAGES
        phys_stage_reset();
#endif
        return;
    }
    if (t1 < pt_next) return;
    const uint64_t frames = sho_prof_frame_seq - pt_frame0;
    const double secs = (double)(t1 - pt_start) / 1e6;
    char stages[448] = "";
#if SHO_FIX_PHYS_STAGES
    phys_stage_format(stages, sizeof stages, pt_calls);
    phys_stage_reset();
#endif
    fprintf(stderr, "PERF PHYS fast=%u calls=%llu us=%llu ms_per_call=%.3f ms_per_s=%.2f frames=%llu ms_per_frame=%.3f%s%s\n",
            PHYS_FAST_SHOWN, (unsigned long long)pt_calls, (unsigned long long)pt_us,
            pt_calls ? (double)pt_us / 1000.0 / (double)pt_calls : 0.0, secs > 0 ? (double)pt_us / 1000.0 / secs : 0.0,
            (unsigned long long)frames, frames ? (double)pt_us / 1000.0 / (double)frames : 0.0,
            check_note, stages);
    pt_next = t1 + 10000000u; pt_start = t1; pt_frame0 = sho_prof_frame_seq; pt_us = 0; pt_calls = 0;
}
#else
typedef int phys_fast_unused;   /* desktop and shadow builds: the exact path only */
#endif
