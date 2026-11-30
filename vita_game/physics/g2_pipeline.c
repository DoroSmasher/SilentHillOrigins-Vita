/* Fable PX group G2: the simulation pipeline of the game's physics engine
 * (0889DD80 RunThreeUpdatesWhenObjectEnabled and the three stages it runs)
 * as Vita C. Kept in its own file: the shadow proof of a caller runs its
 * callees plainly, so the leaves are proved with PHYS_GLOB='g2_q*.c' and
 * the whole pipeline (everything nested native) with PHYS_GLOB='g2_*.c'.
 *
 * Simulation object `sim` (offsets as used): +12 -> { primary world,
 * secondary world } handles (0899D008 maps one to its solver), +32 list of
 * contact-group nodes { object, handler, next }, +48 / +752 two 16-entry
 * arrays of 44-byte contact records, +1456 u8 enabled. */
#include "g2_phys.h"
#include "pn_dispatch.h"
/* mc round 2: 1 = the contact handlers run as C (pn_dispatch.c); 0 = through their guest functions */
#ifndef SHO_PN_DISPATCH
#define SHO_PN_DISPATCH 1
#endif
#if defined(SHO_BENCH_REC) && !defined(PHYS_SHADOW)
/* rec1: the F3 recorder (sho_rec_sim.c), NULL while no .shsim file is open */
extern void (*sho_rec_phys_hook)(int after, uint32_t sim, float dt);
extern void (*sho_rec_dispatch_hook)(uint32_t obj, uint32_t handler, uint32_t arr_a, uint32_t na, uint32_t arr_b, uint32_t nb);
#define REC_PHYS(after, sim, dt) do { if (sho_rec_phys_hook) sho_rec_phys_hook((after), (sim), (dt)); } while (0)
#define REC_DISPATCH(x, h, a, na, b, nb) do { if (sho_rec_dispatch_hook) sho_rec_dispatch_hook((x), (h), (a), (na), (b), (nb)); } while (0)
#else
#define REC_PHYS(after, sim, dt) ((void)0)
#define REC_DISPATCH(x, h, a, na, b, nb) ((void)0)
#endif

static uint32_t g2_solver_of(uint32_t handle, uint32_t ret)
{
    (void)ret;
    return g1_world_child(handle);
}

/* ---- 0889D99C AdvancePrimarySimulationPipeline -----------------------------
 * One step of the primary world's solver s: time step, broad phase, island
 * build, self pairs, optional pass, stack page clear, solver parameters
 * (8 = 0x40, 4 = 0x80), time step again, phase operation, island cache,
 * island batches, the cache's second pass, fast instances, sleeping flags. */
static uint32_t g2_primary_pipeline(uint32_t sim, float dt, int native)
{
    g2_frame_enter(16u);
    PHYS_STAGE_BEGIN();
    const uint32_t s = g2_solver_of(phys_r32(phys_r32(sim + 12u)), 0x0889D9BCu);
    phys_wf(s, dt);
    g2_rebuild_pairs(s);
    PHYS_STAGE(PHYS_ST_PAIRS);
    g2_build_islands(s);
    PHYS_STAGE(PHYS_ST_ISLANDS);
    g2_self_pairs(s);
    PHYS_STAGE(PHYS_ST_SELF);
    PHYS_COUNT(PHYS_CN_PAIRS, phys_r32(s + 132u));   /* g2_fast_instances reuses this count */
    g2_run_optional_pass(s);
    /* vrw161: the native characters' step after every stage that makes contacts: g2_rebuild_pairs, g2_self_pairs and
     * the optional pass g3_island_pass (089AF68C, the islands' overlaps: TO_TH's ground came only from it, vrw160d
     * G7 DIFF contacts=0 while the engine held the bodies up); it replaces the solver, motion and sleep below */
    if (native && g7_step(s, dt)) {
        PHYS_STAGE(PHYS_ST_SOLVE);
        g2_frame_leave(16u);
        return s;
    }
    g2_clear_stack_page_reload(PSP_);
    phys_w32(s + 8u, 0x40u);
    phys_w32(s + 4u, 0x80u);
    phys_wf(s, dt);
    g2_forward_solver_phase(s);
    g2_island_cache_pass(s);
    PHYS_STAGE(PHYS_ST_PREP);
    g2_island_batches(s);
    g2_island_cache_alt_pass(s);
    PHYS_STAGE(PHYS_ST_SOLVE);
    g2_fast_instances(s);
    PHYS_STAGE(PHYS_ST_SWEEP);
    const uint32_t r = g2_update_sleep_flags(s);
    PHYS_STAGE(PHYS_ST_SLEEP);
    PHYS_COUNT(PHYS_CN_OBJECTS, phys_r32(phys_r32(s + 112u) + 124u));
    PHYS_COUNT(PHYS_CN_AWAKE, phys_r32(s + 120u));
    PHYS_COUNT(PHYS_CN_CONTACTS, phys_r32(s + 144u));
    PHYS_COUNT(PHYS_CN_JOINTS, phys_r32(s + 184u));
    PHYS_COUNT(PHYS_CN_ISLANDS, phys_r32(s + 200u));
    if (native) g7_engine_done();
    g2_frame_leave(16u);
    return r;
}
PHYS_ENTRY(0889D99C) { PV0 = g2_primary_pipeline(PA0, PF(12), 0); }

/* ---- 0889DA5C AdvanceSecondarySimulationPipeline: time step + broad phase */
static uint32_t g2_secondary_pipeline(uint32_t sim, float dt)
{
    g2_frame_enter(16u);
    const uint32_t s = g2_solver_of(phys_r32(phys_r32(sim + 12u) + 4u), 0x0889DA7Cu);
    phys_wf(s, dt);
    const uint32_t r = g2_rebuild_pairs(s);
    g2_frame_leave(16u);
    return r;
}
PHYS_ENTRY(0889DA5C) { PV0 = g2_secondary_pipeline(PA0, PF(12)); }

/* ---- 0889DAA8 DispatchSimulationContactGroups -----------------------------
 * For each contact-group node {X, handler H, next}: the attachments of X
 * (X +44 chain when X +8 has flag 0x40; each { +4 target, +8 u16 slot,
 * +12 source P, +16 next }) are copied into the two 16-entry record arrays
 * of sim, linked by record +40: slot 0xFFFF -> array A (+48), with the
 * target resolved through the slot table; else array B (+752), with the
 * matching node's handler of the target in +28. Then the handler's two
 * virtual methods run (vtable +24/+28 with array B, +16/+20 with array A,
 * this-adjust from the halfword before each pointer). */
/* the record arrays of sim are one window; the source fields are read
 * from one mapping of the source record (it is only read) */
static void g2_copy_source(g2_win *R, uint32_t rec, uint32_t p)
{
    const g2_win P = g2_open(p, 212u);
    /* as the MIPS: three loads, three stores; one; three and three */
    uint32_t a = g2_l32(&P, p + 0u), b = g2_l32(&P, p + 4u), c = g2_l32(&P, p + 8u);
    g2_s32(R, rec + 0u, a); g2_s32(R, rec + 4u, b); g2_s32(R, rec + 8u, c);
    g2_s32(R, rec + 24u, g2_l32(&P, p + 208u));
    a = g2_l32(&P, p + 12u); b = g2_l32(&P, p + 16u); c = g2_l32(&P, p + 20u);
    g2_s32(R, rec + 12u, a); g2_s32(R, rec + 16u, b); g2_s32(R, rec + 20u, c);
}
static inline uint32_t g2_lh(uint32_t a) { return (uint32_t)(int32_t)(int16_t)phys_r16(a); }
/* SHO_DIAG_GAMECOST (cpu/game, diagnostic; also set in wall44.c and stage_diag.c):
 * the group stage is 0.8-1.2 ms a call in town and peaks at 22 ms, all of it in the
 * two virtual methods below. Every 4th step they are timed by target; every 300
 * steps, the six that took most:
 *   PERF GAMECOST_PHYS steps=<timed> fn=calls/us ...   (per timed step) */
#ifndef SHO_DIAG_GAMECOST
#define SHO_DIAG_GAMECOST 1
#endif
#if SHO_DIAG_GAMECOST && defined(__vita__) && !defined(PHYS_SHADOW)
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>
static struct { uint32_t fn, calls; uint64_t us; } g2_gc[32];
static unsigned g2_gc_step, g2_gc_timed;
static __attribute__((unused)) void g2_gc_call(uint32_t target, uint32_t ret)
{
    if (g2_gc_step & 3u) { phys_call(target, ret); return; }
    const uint64_t t = sceKernelGetProcessTimeWide();
    phys_call(target, ret);
    const uint64_t us = sceKernelGetProcessTimeWide() - t;
    for (unsigned i = 0; i < 32u; i++)
        if (!g2_gc[i].fn || g2_gc[i].fn == target) { g2_gc[i].fn = target; g2_gc[i].calls++; g2_gc[i].us += us; return; }
}
static void g2_gc_step_end(void)
{
    if (!(g2_gc_step & 3u)) g2_gc_timed++;
    if (++g2_gc_step < 300u) return;
    char line[256]; int n = snprintf(line, sizeof line, "PERF GAMECOST_PHYS steps=%u", g2_gc_timed);
    for (unsigned k = 0; k < 6u; k++) {
        unsigned best = 32u;
        for (unsigned i = 0; i < 32u; i++) if (g2_gc[i].fn && (best == 32u || g2_gc[i].us > g2_gc[best].us)) best = i;
        if (best == 32u || !g2_gc_timed) break;
        n += snprintf(line + n, sizeof line - (size_t)n, " %08X=%u/%llu", (unsigned)g2_gc[best].fn, (unsigned)(g2_gc[best].calls / g2_gc_timed), (unsigned long long)(g2_gc[best].us / g2_gc_timed));
        g2_gc[best].fn = 0;
    }
    fprintf(stderr, "%s\n", line);
    memset(g2_gc, 0, sizeof g2_gc); g2_gc_step = g2_gc_timed = 0;
}
#else
#define g2_gc_call(target, ret) phys_call((target), (ret))
#define g2_gc_step_end() ((void)0)
#endif
static void g2_dispatch_contact_groups(uint32_t sim, float dt)
{
    g2_frame_enter(48u);
    const uint32_t arr_a = sim + 48u, arr_b = sim + 752u;
    g2_win R = g2_open(sim, 1460u);
    for (uint32_t node = g2_l32(&R, sim + 32u); node;) {
        uint32_t x = phys_r32(node);
        uint32_t att = (phys_r32(x + 8u) & 0x40u) ? phys_r32(x + 44u) : 0u;
        uint32_t na = 0, nb = 0, cur_a = arr_a, cur_b = arr_b, prev_a = arr_a, prev_b = arr_b;
        while (att) {
            const uint32_t p = phys_r32(att + 12u);
            if (!p || att + 4u == 0u) break;
            if (phys_r16(att + 8u) != 0xFFFFu) {
                if (!(nb < 16u)) break;
                g2_s32(&R, prev_b + 40u, cur_b);
                g2_s32(&R, cur_b + 40u, 0);
                g2_copy_source(&R, cur_b, p);
                g2_s32(&R, cur_b + 28u, 0); g2_s32(&R, cur_b + 32u, 0);
                const uint32_t target = phys_r32(att + 4u);
                g2_s32(&R, cur_b + 36u, target);
                for (uint32_t n = g2_l32(&R, sim + 32u); n; n = phys_r32(n + 8u))
                    if (target == phys_r32(n)) { g2_s32(&R, cur_b + 28u, phys_r32(n + 4u)); break; }
                prev_b = cur_b; cur_b += 44u; nb++;
            } else {
                if (!(na < 16u)) break;
                g2_s32(&R, prev_a + 40u, cur_a);
                g2_s32(&R, cur_a + 40u, 0);
                g2_copy_source(&R, cur_a, p);
                const uint32_t slot = phys_r16(att + 8u);
                const uint32_t t = slot == 0xFFFFu ? phys_r32(att + 4u)
                                 : phys_r32(phys_r32(phys_r32(att + 4u) + 16u) + slot * 12u);
                g2_s32(&R, cur_a + 32u, t); g2_s32(&R, cur_a + 28u, 0); g2_s32(&R, cur_a + 36u, 0);
                prev_a = cur_a; cur_a += 44u; na++;
            }
            att = phys_r32(att + 16u);
        }
        g2_flush(&R);
        x = phys_r32(node);
        const uint32_t next = phys_r32(node + 8u);
        uint32_t h = phys_r32(node + 4u), vt = phys_r32(h + 4u);
        REC_DISPATCH(x, h, arr_a, na, arr_b, nb);
#if SHO_PN_DISPATCH
        /* mc round 2: the handlers as C (pn_dispatch.c): body contacts, then world contacts */
        (void)vt;
        pn_contact_handler(h, 1, x, nb ? arr_b : 0u, dt, 0x0889DD0Cu);
        pn_contact_handler(phys_r32(node + 4u), 0, phys_r32(node), na ? arr_a : 0u, dt, 0x0889DD48u);
#else
        PA0 = h + g2_lh(vt + 24u); PA1 = x; PA2 = nb ? arr_b : 0u; PF(12) = dt;
        g2_gc_call(phys_r32(vt + 28u), 0x0889DD0Cu);
        h = phys_r32(node + 4u); vt = phys_r32(h + 4u); x = phys_r32(node);
        PA0 = h + g2_lh(vt + 16u); PA1 = x; PA2 = na ? arr_a : 0u; PF(12) = dt;
        g2_gc_call(phys_r32(vt + 20u), 0x0889DD48u);
#endif
        node = next;
    }
    g2_gc_step_end();
    g2_frame_leave(48u);
}
PHYS_ENTRY(0889DAA8) { g2_dispatch_contact_groups(PA0, PF(12)); }

/* ---- 0889DD80 RunThreeUpdatesWhenObjectEnabled ---------------------------- */
extern volatile int sho_debug_fight_mode __attribute__((weak));   /* vrw153d (diagnostic): FIGHT TEST, debug.c */
static void g2_run_three_updates_body(uint32_t sim, float dt)
{
    if (&sho_debug_fight_mode && (sho_debug_fight_mode == 4 || sho_debug_fight_mode == 5)) return;   /* physics step off */
    if (!phys_r8(sim + 1456u) || !phys_r32(sim + 12u)) return;
    g2_frame_enter(16u);
    g2_primary_pipeline(sim, dt, 1);   /* vrw160: G7 on again (IntroRoad shape fix, a gross check logs its bodies). vrw151: G7 off (vrw150: it saves at most ~2 ms of a 40 ms fight frame and switched itself off in TO_TH); 1 = the native characters' step (g7_native.c) */
    PHYS_STAGE_BEGIN();
    g2_secondary_pipeline(sim, dt);
    PHYS_STAGE(PHYS_ST_SECOND);
    g2_dispatch_contact_groups(sim, dt);
    PHYS_STAGE(PHYS_ST_GROUPS);
    g2_frame_leave(16u);
}
/* fab54 physf: on the Vita the step runs through phys_fast.c (PERF PHYS,
 * physcheck); desktop and shadow builds run it directly. */
void g2_run_three_updates(uint32_t sim, float dt)
{
#ifdef PHYS_FAST_BUILD
    phys_fast_run(sim, dt, g2_run_three_updates_body);
#else
    g2_run_three_updates_body(sim, dt);
#endif
}
#include <string.h>
void sho_chars_mc_flush(void) __attribute__((weak));
/* vrw188 chars_mc: the plain enemies deferred by the 08826D94 wrapper; their queued services call guest code */
#define CHARS_MC_FLUSH() do { if (sho_chars_mc_flush) { static psp_cpu_state cm_saved; memcpy(&cm_saved, &psp_cpu, sizeof cm_saved); \
    sho_chars_mc_flush(); memcpy(&psp_cpu, &cm_saved, sizeof cm_saved); } } while (0)
#if defined(SHO_NGU_TIMERS) && !defined(PHYS_SHADOW)
unsigned ngu_subtree_swap(unsigned bucket);   /* timer builds: the physics as bucket 0x7E */
unsigned sho_phys_root_calls;   /* NGU_SLOW: physics runs per frame */
PHYS_ENTRY(0889DD80) { CHARS_MC_FLUSH(); sho_phys_root_calls++; const unsigned s = ngu_subtree_swap(0x7Eu); REC_PHYS(0, PA0, PF(12)); g2_run_three_updates(PA0, PF(12)); REC_PHYS(1, PA0, PF(12)); ngu_subtree_swap(s); }
#elif defined(__vita__) && !defined(PHYS_SHADOW)
#include <psp2/kernel/processmgr.h>
extern uint32_t sho_stage_us[24];   /* streetd5 (diagnostic) */
PHYS_ENTRY(0889DD80) { CHARS_MC_FLUSH(); const uint32_t rec_sim = PA0; const float rec_dt = PF(12); (void)rec_sim; (void)rec_dt;
    REC_PHYS(0, rec_sim, rec_dt);
    const uint64_t t = sceKernelGetProcessTimeWide(); g2_run_three_updates(rec_sim, rec_dt); sho_stage_us[22] += (uint32_t)(sceKernelGetProcessTimeWide() - t);
    REC_PHYS(1, rec_sim, rec_dt); }
#else
PHYS_ENTRY(0889DD80) { CHARS_MC_FLUSH(); g2_run_three_updates(PA0, PF(12)); }
#endif
