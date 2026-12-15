/* streetd3 (diagnostic, not for merging): inclusive time of the frame's stages on the
 * game thread, per frame (wall44.c prints PERF FRAME_STAGES and clears them). build.py
 * renames the generated wrappers of these functions to native_reference_<addr>.
 * Slots 15..20 are filled by shadow_native.c. */
#include <psprecomp/cpu.h>
#include "split/sp_time.h"   /* vrw188n */
#include <stdint.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>

/* SHO_FIX_STAGE_ITER (Fable street-fix): a row of PERF FRAME_STAGES is one real
 * iteration of the game thread, cut at the start of 088DAD30 by the thread that
 * fills it. The present thread used to take and clear the table, so a row held
 * 0, 1 or 2 ticks. Rows wait in a ring; wall44.c prints them once a second:
 *   PERF FRAME_STAGES iter=<n> iter_us=<start to start> start_us=<t> gap_us=<last present's gap> seq=<last present's seq> v=...
 * `seq=<n> v=` stays adjacent for the old parsers; rows are per iteration now, so
 * a seq can repeat or be skipped: key by iter. 0: the rows are cut in wall44.c. */
#define SHO_FIX_STAGE_ITER 1
/* SHO_DIAG_GAMECOST (cpu/game, diagnostic; also set in wall44.c and
 * physics/g2_pipeline.c): one short run says who holds the game thread's frame.
 * Every 300 iterations, one line per class that occurred, in ms per iteration:
 *   PERF GAMECOST class=<fast|mid|work|wait> n= iter= tick= s2= wait= other= fx= s21= s11= s22= s23= rest=
 * fast: under 18 ms. mid: 18-25. work: 25 and over with under 4 ms of wait. wait: the rest.
 * wait: the game thread's sceDisplayWaitVblankStart, the look for a free buffer in
 * 08982FCC. other: another guest thread held the token. fx: active effect slots
 * (0886A1AC's manager +0x6490), the highest of the iteration. rest: iter - tick - s2.
 * Needs SHO_FIX_STAGE_ITER. */
#ifndef SHO_DIAG_GAMECOST
#define SHO_DIAG_GAMECOST 1
#endif
/* SHO_FIX_GAMEFX (also set in hot_c_native.c and static_model_native.c): 0886A1AC and
 * 088E1034 go to their native versions, see the end of hot_c_native.c. 0: as 9847d3b. */
#ifndef SHO_FIX_GAMEFX
#define SHO_FIX_GAMEFX 1
#endif

uint32_t sho_stage_us[24];
#ifdef SHO_BENCH_REC
/* rec1: the F2-F4 recorder (sho_rec_sim.c); NULL while no .shsim file is open */
extern void (*sho_rec_tick_hook)(int end);
extern void (*sho_rec_fx_hook)(int after, uint32_t manager, uint32_t msg);
#define REC_TICK(e) do { if (sho_rec_tick_hook) sho_rec_tick_hook(e); } while (0)
/* f1rec: the F1 recorder's view of the transparent list at the entry of 088E1034 */
extern void (*sho_rec_list_hook)(uint32_t sort_arg, uint32_t ra);
#define REC_LIST() do { if (sho_rec_list_hook) sho_rec_list_hook(psp_cpu.r[4], psp_cpu.r[31]); } while (0)
#define REC_FX(a, m, g) do { if (sho_rec_fx_hook) sho_rec_fx_hook((a), (m), (g)); } while (0)
#else
#define REC_TICK(e) ((void)0)
#define REC_FX(a, m, g) ((void)0)
#define REC_LIST() ((void)0)
#endif
#define STAGE(i, a) void native_reference_##a(void); \
    void psp_func_##a(void){ const uint64_t t = sceKernelGetProcessTimeWide(); native_reference_##a(); sho_stage_us[i] += (uint32_t)(sceKernelGetProcessTimeWide() - t); }
/* streetd6: 9 = start of this tick to the start of the last one (the real iteration),
 * 10 = start of the tick to the end of 08913178 (the busy part of it). */
static uint64_t iter_start;
#if SHO_FIX_STAGE_ITER
typedef struct { uint32_t iter, iter_us; uint64_t start, seq, gap; uint32_t v[24]; } stage_row;
enum { STAGE_ROWS = 128 };   /* a power of two; ~2 s of iterations at 60 a second */
static stage_row stage_rows[STAGE_ROWS];
static uint32_t stage_head, stage_tail, stage_iter, stage_dropped;   /* head: game thread, tail: reporter */
volatile uint64_t sho_prof_iter_seq, sho_prof_iter_us;   /* profiler.c: slow/fast by iteration */
extern volatile uint64_t sho_prof_frame_seq, sho_prof_frame_gap;
#if SHO_DIAG_GAMECOST
extern volatile int sho_gc_slot;
extern volatile uint32_t sho_gc_wait_us, sho_gc_other_us;
int game_wall_slot(void);
static uint32_t gc_fx;
enum { GC_ITER, GC_TICK, GC_S2, GC_WAIT, GC_OTHER, GC_FX, GC_S21, GC_S11, GC_S22, GC_S23, GC_N };
static uint64_t gc_sum[4][GC_N];
static uint32_t gc_n[4], gc_seen;
static void gc_iteration(uint32_t us) {
    const uint32_t wait = sho_gc_wait_us, other = sho_gc_other_us, fx = gc_fx;
    sho_gc_wait_us = 0; sho_gc_other_us = 0; gc_fx = 0;
    if (us < 200000u) {
        const unsigned c = us < 18000u ? 0u : us < 25000u ? 1u : wait < 4000u ? 2u : 3u;
        const uint32_t v[GC_N] = { us, sho_stage_us[0], sho_stage_us[2], wait, other, fx * 1000u, sho_stage_us[21], sho_stage_us[11], sho_stage_us[22], sho_stage_us[23] };
        for (unsigned k = 0; k < GC_N; k++) gc_sum[c][k] += v[k];
        gc_n[c]++;
    }
    if (++gc_seen < 300u) return;
    static const char *const names[4] = { "fast", "mid", "work", "wait" };
    for (unsigned c = 0; c < 4; c++) {
        if (!gc_n[c]) continue;
        const uint64_t *s = gc_sum[c]; const double d = 1000.0 * gc_n[c];
        fprintf(stderr, "PERF GAMECOST class=%s n=%u iter=%.2f tick=%.2f s2=%.2f wait=%.2f other=%.2f fx=%.1f s21=%.2f s11=%.2f s22=%.2f s23=%.2f rest=%.2f\n", names[c], (unsigned)gc_n[c],
                s[GC_ITER] / d, s[GC_TICK] / d, s[GC_S2] / d, s[GC_WAIT] / d, s[GC_OTHER] / d, s[GC_FX] / d, s[GC_S21] / d, s[GC_S11] / d, s[GC_S22] / d, s[GC_S23] / d,
                ((double)s[GC_ITER] - (double)s[GC_TICK] - (double)s[GC_S2]) / d);
    }
    __builtin_memset(gc_sum, 0, sizeof gc_sum); __builtin_memset(gc_n, 0, sizeof gc_n); gc_seen = 0;
}
#endif
static void stage_cut(uint64_t now){
    const uint32_t us = (uint32_t)(now - iter_start), h = stage_head;
    sho_stage_us[9] = us;
#if SHO_DIAG_GAMECOST
    gc_iteration(us);
#endif
    stage_iter++;
    if (h - __atomic_load_n(&stage_tail, __ATOMIC_ACQUIRE) < STAGE_ROWS) {
        stage_row *r = &stage_rows[h % STAGE_ROWS];
        r->iter = stage_iter; r->iter_us = us; r->start = iter_start;
        r->seq = sho_prof_frame_seq; r->gap = sho_prof_frame_gap;
        __builtin_memcpy(r->v, sho_stage_us, sizeof r->v);
        __atomic_store_n(&stage_head, h + 1u, __ATOMIC_RELEASE);
    } else stage_dropped++;
    __builtin_memset(sho_stage_us, 0, sizeof sho_stage_us);
    sho_prof_iter_us = us; sho_prof_iter_seq = stage_iter;
}
void sho_stage_rows_report(FILE *out){
    uint32_t t = stage_tail; const uint32_t h = __atomic_load_n(&stage_head, __ATOMIC_ACQUIRE), rows = h - t;
    for (; t != h; t++) {
        const stage_row *r = &stage_rows[t % STAGE_ROWS];
        char st[256]; size_t n = 0;
        for (unsigned k = 0; k < 24; k++) n += (size_t)snprintf(st + n, sizeof st - n, "%s%u", k ? "," : "", (unsigned)r->v[k]);
        fprintf(out, "PERF FRAME_STAGES iter=%u iter_us=%u start_us=%llu gap_us=%llu seq=%llu v=%s\n", (unsigned)r->iter, (unsigned)r->iter_us,
                (unsigned long long)r->start, (unsigned long long)r->gap, (unsigned long long)r->seq, st);
    }
    __atomic_store_n(&stage_tail, h, __ATOMIC_RELEASE);
    fprintf(out, "PERF FRAME_STAGES_BUFFER rows=%u dropped=%u capacity=%u\n", (unsigned)rows, (unsigned)stage_dropped, (unsigned)STAGE_ROWS);
    stage_dropped = 0;
}
#endif
#include "split/scene_packet.h"   /* core split (2026-11-20) */
#include "split/scene_world.h"
#include "split/scene_objects.h"
#include "p0_rw.inc"   /* P0 of the core split (2026-11-19) */
/* The clock the tick takes its step from (088DD6A8, microseconds; only 088DAD30 reads it).
 * The game thread's own frame times are uneven (it waits for the render thread, the screen slots, its own vblank), while
 * the pictures appear at even vblanks: a step measured on this thread makes motion jerk, and the game's 1/60 s floor never
 * gives the long frames back, so the clock ran 3-5 % fast. Here the step is whole display periods: one for every frame,
 * plus the vblanks a picture really stayed longer (counted by the display thread), kept near the real clock. */
#define DISPLAY_PERIOD_US 16683
#define STEP_MAX_DRIFT_US (4 * DISPLAY_PERIOD_US)
#define STEP_STALL_US 100000      /* the game's own longest step */
#define STEP_MAX_REPEATS 3
int32_t vrwg_repeated_vblanks(void);   /* vrw_gxm_vita.c */
void native_reference_088DD6A8(void);
void psp_func_088DD6A8(void){
    static uint32_t last_real, clock; static int32_t drift, pending, repeats_seen; static int started;
    native_reference_088DD6A8();
    const uint32_t real = psp_cpu.r[2];   /* v0, the result */
    const int32_t repeats = vrwg_repeated_vblanks();
    if (!started) { started = 1; last_real = clock = real; repeats_seen = repeats; return; }
    const uint32_t elapsed = real - last_real;
    last_real = real;
    pending += repeats - repeats_seen; repeats_seen = repeats;
    if (pending > STEP_MAX_REPEATS) pending = STEP_MAX_REPEATS;
    uint32_t step = elapsed;
    const int32_t due = elapsed > STEP_STALL_US ? 0 : drift + (int32_t)elapsed;
    if (elapsed > STEP_STALL_US || due > STEP_MAX_DRIFT_US || due < -STEP_MAX_DRIFT_US) { drift = 0; pending = 0; }
    else {
        int32_t periods = 1;
        while (pending > 0 && due > periods * DISPLAY_PERIOD_US + DISPLAY_PERIOD_US / 2) { periods++; pending--; }
        if (pending < 0 && periods == 1) pending++;   /* a late wake counted as a repeat, then taken back */
        step = (uint32_t)(periods * DISPLAY_PERIOD_US);
        drift = due - (int32_t)step;
    }
    clock += step;
    psp_cpu.r[2] = clock;
}
void native_reference_088DAD30(void);
void psp_func_088DAD30(void){   /* the tick */
    const uint64_t t = sceKernelGetProcessTimeWide();
#if SHO_FIX_STAGE_ITER
    if (iter_start) stage_cut(t);
#if SHO_DIAG_GAMECOST
    sho_gc_slot = game_wall_slot();
#endif
#else
    if (iter_start) sho_stage_us[9] += (uint32_t)(t - iter_start);
#endif
    iter_start = t;
    REC_TICK(0);
    native_reference_088DAD30();
    { extern void sho_chars_mc_flush(void) __attribute__((weak)); if (sho_chars_mc_flush) sho_chars_mc_flush(); }   /* vrw188 chars_mc */
    REC_TICK(1);
    sho_stage_us[0] += (uint32_t)(sceKernelGetProcessTimeWide() - t);
    p0_span_begin();   /* P0 (core split): the render half starts here */
}
/* vrw153d (diagnostic): FIGHT TEST (debug.c), weak so builds without debug.c read 0 */
extern volatile int sho_debug_fight_mode __attribute__((weak));
static inline int fight_mode(void){ return &sho_debug_fight_mode ? sho_debug_fight_mode : 0; }
void native_reference_088F54B8(void); void psp_func_088F54B8(void){ native_reference_088F54B8(); }   /* stfix4: slot 1 is 088E1034 */
#if SHO_FIX_GAMEFX
void sho_gfx_088E1034(void), sho_gfx_0886A1AC(void);
void psp_func_088E1034(void){ { const int fm = fight_mode(); if (fm == 1 || fm == 2 || fm == 5) return; } REC_LIST(); { const uint64_t spt_l0 = spt_now(); sp_frame *spf = sp_on() ? sp_current() : NULL; sp_pass *spp = spf ? sp_pass_open(spf) : NULL; const int t = spp && so_snapshot_transparent(spf, spp, psp_cpu.r[4]); if (spf) sp_pass_ready(spf); SPT_ADD(SPT_LIST, spt_l0); if (t) return; }   /* P4: the list into the packet */
    const uint64_t t = sceKernelGetProcessTimeWide(); sho_gfx_088E1034(); sho_stage_us[1] += (uint32_t)(sceKernelGetProcessTimeWide() - t); }
#define GFX_EFFECTS() sho_gfx_0886A1AC()
#else
void native_reference_088E1034(void);
void psp_func_088E1034(void){ { const int fm = fight_mode(); if (fm == 1 || fm == 2 || fm == 5) return; } REC_LIST(); const uint64_t t = sceKernelGetProcessTimeWide(); native_reference_088E1034(); sho_stage_us[1] += (uint32_t)(sceKernelGetProcessTimeWide() - t); }   /* stfix4: inside 08880230, the boss's fire */
#define GFX_EFFECTS() native_reference_0886A1AC()
#endif
void native_reference_088DC644(void);
#include "frame_close.inc"   /* P1 of the core split (2026-11-20) */
void psp_func_088DC644(void){ const uint64_t t = sceKernelGetProcessTimeWide(); frame_close(); sho_stage_us[2] += (uint32_t)(sceKernelGetProcessTimeWide() - t); p0_span_end(); }   /* P0: the render half ends here */
STAGE(3, 088D7C00)    /* screens: its virtual calls */
STAGE(4, 0892C280)
STAGE(5, 088DBDD8)
void native_reference_08913178(void);
void psp_func_08913178(void){
    const uint64_t t = sceKernelGetProcessTimeWide();
    native_reference_08913178();
    const uint64_t e = sceKernelGetProcessTimeWide();
    sho_stage_us[6] += (uint32_t)(e - t);
    if (iter_start) sho_stage_us[10] += (uint32_t)(e - iter_start);
}
STAGE(7, 08883D38)    /* 08880834, the scene: its first call */
STAGE(8, 0887EA2C)    /* per camera: begin */
/* F2: the room function 0887FC84 announces itself to the Vita RenderWare
 * driver's boundary (vrw_game_room.inc: its light map); no-op without it */
__attribute__((weak)) void vrw_game_room(int on){ (void)on; }
void native_reference_0887FC84(void); void psp_func_0887FC84(void){ vrw_game_room(1); so_room(1); sw_room(1); native_reference_0887FC84(); sw_room(0); so_room(0); vrw_game_room(0); }   /* streetd6: slots 9, 10 taken */
void native_reference_0887FC08(void); void psp_func_0887FC08(void){ native_reference_0887FC08(); }
/* vrw48: the inventory's item picture 088F50E0(object) announces itself to the
 * Vita RenderWare driver's boundary (vrw_game_preview.inc: the picture into a rectangle of an
 * effect target); no-op without it */
__attribute__((weak)) void vrw_game_preview(uint32_t object, int on){ (void)object; (void)on; }
void native_reference_088F50E0(void); void psp_func_088F50E0(void){ const uint32_t o = psp_cpu.r[4]; vrw_game_preview(o, 1); native_reference_088F50E0(); vrw_game_preview(o, 0); }
/* vrw50: 088B4A2C(menu) asks for the inventory's status box (the screen into its
 * raster, menu +300); the boundary is told the raster first (vrw_game_postfx.inc); no-op without it */
__attribute__((weak)) void vrw_game_status_raster(uint32_t menu){ (void)menu; }
void native_reference_088B4A2C(void); void psp_func_088B4A2C(void){ vrw_game_status_raster(psp_cpu.r[4]); native_reference_088B4A2C(); }
STAGE(11, 08880230)
STAGE(12, 08848B18)
STAGE(13, 088E7B68)
STAGE(14, 0887EA84)   /* per camera: end */
#if SHO_DIAG_GAMECOST
#include <psprecomp/mem.h>
void native_reference_0886A1AC(void);
void psp_func_0886A1AC(void){
    { const int fm = fight_mode(); if (fm == 1 || fm == 5) return; }   /* vrw153d */
    const uint64_t t = sceKernelGetProcessTimeWide();
    const uint32_t *n = psp_mem_ptr((psp_cpu.r[4] + 0x6490u) & PSP_ADDR_MASK, 4);
    if (n && *n > gc_fx) gc_fx = *n;
    const uint32_t rec_m = psp_cpu.r[4], rec_msg = psp_cpu.r[5]; (void)rec_m; (void)rec_msg;
    REC_FX(0, rec_m, rec_msg);
    GFX_EFFECTS();
    REC_FX(1, rec_m, rec_msg);
    sho_stage_us[21] += (uint32_t)(sceKernelGetProcessTimeWide() - t);
}
#else
void native_reference_0886A1AC(void);
void psp_func_0886A1AC(void){   /* streetd5: the effect manager's message handler; 22 physics (g2_pipeline.c), 23 the silhouette's camera begin */
    { const int fm = fight_mode(); if (fm == 1 || fm == 5) return; }   /* vrw153d */
    const uint64_t t = sceKernelGetProcessTimeWide();
    const uint32_t rec_m = psp_cpu.r[4], rec_msg = psp_cpu.r[5]; (void)rec_m; (void)rec_msg;
    REC_FX(0, rec_m, rec_msg);
    GFX_EFFECTS();
    REC_FX(1, rec_m, rec_msg);
    sho_stage_us[21] += (uint32_t)(sceKernelGetProcessTimeWide() - t);
}
#endif
