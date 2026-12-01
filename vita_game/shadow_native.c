/* shadow1 (2026-11-05): the characters' foot shadows, the part around the
 * silhouette, as Vita C (SHO_SHADOW_NATIVE, default on; build.py renames the
 * generated wrappers to native_reference_0886C8A0 / native_reference_088EB674).
 *
 * What the area is (REA): every character owns a shadow object (0886C480): a
 * camera (+0x24), a simplified model (+0x20, the second clump of its file), a
 * slot (+0x18) and a world quad that lands on the floor every frame (0886D074).
 *   0886C8A0, once a frame: redraws the silhouette of ONE object, the one with
 *     the highest score (+0x10, above 0.5). A quad drawn adds 1 to its object's
 *     score, moving adds the distance, a redraw zeroes it: with N characters on
 *     screen each silhouette is N frames old (street, 3-4 characters, 30 FPS:
 *     Travis's shadow changed pose in visible jumps, run-shadow3).
 *   0886C814: the camera's update around the model's render, then 088EB674.
 *   088EB674: the PSP way of softening: 6 sprites of the 128x128 corner of
 *     0404C000 shifted around a ring of radius 3, weight 0x2A each (or, a2 == 0,
 *     4 sprites shifted by 1 pixel), into the 64x64 at x=960 of the 16-bit strip
 *     (slot + 1) << 17, read back by the quad (0886CB40, still generated).
 * The Vita way:
 *   - slot 0, created first and so the player's, is redrawn every frame it
 *     qualifies while it is alone; with others waiting it takes turns with the one of
 *     highest score (vrw190: one redraw a frame, as the original);
 *   - the softening is one GXM pass (ngx_shadow.inc): 13 taps into a 256x256
 *     surface of the slot's own. No strip, no sprites, no vertex tables.
 *   - under the Vita RenderWare driver (vrw_game_shadow.inc): the silhouette into the
 *     slot's cell of an effect target, the softening's sprites drawn by the quad itself;
 *     088EB674 then runs neither the GE path nor the guest's.
 *
 * Boundary: reads a0/a1/a2 (088EB674), the object list 089EECE0 and object words
 * +0x10/+0x18/+0x20/+0x24/+0x54, 089EF088 (+0x21), 089F5680, 089EECDC. Writes +0x10,
 * the GU state 088EB674 leaves, the libgu context words its setters keep
 * (draw buffer 08D8BA88..90, scissor 08D8BA98..A4, texture function 08D8BAC4/C8)
 * and RenderWare's state-dirty bits at 08D8B3F8. Calls the RenderWare functions
 * 0886C814 called, in its order. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include "ngu_calls.h"

void native_reference_088EB674(void);
int sho_shadow_gpu_ready(void);                            /* ngx_shadow.inc */
int ngu_shadow_record(unsigned slot, int ring);            /* ngu.c */
void psp_func_088EB674(void);
void psp_func_08974270(void), psp_func_088DC25C(void), psp_func_0898B390(void), psp_func_089839D0(void);
void psp_func_0897ECBC(void), psp_func_0895AF58(void), psp_func_08974250(void), psp_func_088DC670(void), psp_func_0897E100(void);

#define G_GU        0x08D8BA38u   /* libgu context */
#define G_RW_DIRTY  0x08D8B3F8u
#define G_SCENE     0x089EF088u   /* +0x21: shadows on */
#define G_OBJECTS   0x089EECE0u   /* the shadow objects, linked by +0x54 */
#define G_SETS      0x089F5680u   /* 088EB674's a0 */
#define G_RING      0x089EECDCu   /* 088EB674's a2 */
#define O_SCORE     0x10u
#define O_SLOT      0x18u
#define O_MODEL     0x20u
#define O_CAMERA    0x24u
#define O_MATRIX    0x34u   /* the quad's matrix (0886CB40 hands it to RwIm3DTransform) */
#define O_NEXT      0x54u
#define SH_SLOTS    8u

static uint32_t sh_r32(uint32_t a){ const uint32_t *p = psp_mem_ptr(a, 4); return p ? *p : 0; }
static uint32_t sh_r8(uint32_t a){ const uint8_t *p = psp_mem_ptr(a, 1); return p ? *p : 0; }
static float sh_rf(uint32_t a){ const uint32_t v = sh_r32(a); float f; memcpy(&f, &v, 4); return f; }
static void sh_w32(uint32_t a, uint32_t v){ uint32_t *p = psp_mem_ptr(a, 4); if (p && *p != v) { *p = v; psp_mem_mark_write(a, 4); } }

static uint64_t sh_frames, sh_player, sh_others, sh_passes, sh_reference, sh_unrecorded, sh_vrw, sh_vrw_refused;
/* vrw258 (what the shadow costs the CPU and the GPU): VRW SHADOWCOST every 600 calls of 0886C8A0: the
 * game thread's ms a frame on the silhouettes (all of 0886C8A0's redraws, the player's and the others'), per redraw,
 * redraws and skipped frames. The GPU's part: VRW GPUT target:128x128 (the silhouette pass); the floor quads are inside
 * the picture's time (not separable without drained timing) */
static uint64_t sh_skipped, sh_calls, sh_cost_us, sh_cost_redraws, sh_cost_skips, sh_cost_last_skips;
static void sh_cost_report(void){
    if (++sh_calls % 600u) return;
    const uint64_t skips = sh_skipped - sh_cost_last_skips; sh_cost_last_skips = sh_skipped;
    fprintf(stderr, "VRW SHADOWCOST frames=600 cpu_ms_per_frame=%.3f redraws=%llu cpu_ms_per_redraw=%.3f skipped=%llu (GPU: VRW GPUT target:128x128)\n",
            (double)sh_cost_us / 1000.0 / 600.0, (unsigned long long)sh_cost_redraws,
            sh_cost_redraws ? (double)sh_cost_us / 1000.0 / (double)sh_cost_redraws : 0.0, (unsigned long long)skips);
    sh_cost_us = 0; sh_cost_redraws = 0;
}
/* Under the Vita RenderWare driver (its boundary vrw_game_shadow.inc defines these): the silhouette
 * goes into the slot's cell of the driver's effect target, the softening is done where the quad
 * samples it, so 088EB674 runs nothing of the GE. Without the driver: no-ops, -1 = not there. */
__attribute__((weak)) void vrw_game_shadow_begin(uint32_t slot, uint32_t matrix){ (void)slot; (void)matrix; }
__attribute__((weak)) int vrw_game_shadow_soften(uint32_t slot, int ring){ (void)slot; (void)ring; return -1; }
__attribute__((weak)) void vrw_game_shadows_done(void){}
/* streetd2 (diagnostic, not for merging): the CPU price of the silhouettes, and every
 * character created (08823844) with its time: are the spikes from nothing spawns? */
#include <psp2/kernel/processmgr.h>
static uint64_t sh_us, sh_second_us;
void native_reference_08823844(void);
void psp_func_08823844(void){
    const uint64_t t = sceKernelGetProcessTimeWide();
    native_reference_08823844();
    fprintf(stderr, "SPAWN t=%llu us=%llu\n", (unsigned long long)(t / 1000u), (unsigned long long)(sceKernelGetProcessTimeWide() - t));
}

/* 0886C814 */
extern uint32_t sho_stage_us[24];   /* streetd3: 15 begin, 16 model, 17 softening, 18 end, 19 state (player), 20 the others whole */
static uint64_t sh_st[6];   /* a4 (diagnostic): the player's silhouette by stage, us: camera begin (with RW's dirty-frame sync), state, model, soften, end, flush */
static uint32_t sh_lap(uint64_t *t){ const uint64_t n = sceKernelGetProcessTimeWide(); const uint32_t d = (uint32_t)(n - *t); *t = n; return d; }
static void sh_silhouette(uint32_t o, int p){
    if (!sh_r32(o + O_MODEL)) return;
    vrw_game_shadow_begin(sh_r32(o + O_SLOT), sh_r32(o + O_MATRIX));
    uint64_t t = sceKernelGetProcessTimeWide(); uint32_t d;
    psp_cpu.r[4] = sh_r32(o + O_CAMERA); psp_func_08974270();
    d = sh_lap(&t); if (p) { sho_stage_us[23] += d; sh_st[0] += d; }
    psp_func_088DC25C();
    psp_cpu.r[4] = 0x3Du; psp_func_0898B390();
    psp_cpu.r[4] = 0u; psp_func_089839D0();
    psp_cpu.r[4] = 7u; psp_func_0897ECBC();
    d = sh_lap(&t); if (p) { sho_stage_us[15] += d; sh_st[1] += d; }
    psp_cpu.r[4] = sh_r32(o + O_MODEL); psp_func_0895AF58();
    d = sh_lap(&t); if (p) { sho_stage_us[16] += d; sh_st[2] += d; }
    psp_cpu.r[4] = sh_r32(G_SETS); psp_cpu.r[5] = sh_r32(o + O_SLOT) + 1u; psp_cpu.r[6] = sh_r8(G_RING); psp_func_088EB674();
    d = sh_lap(&t); if (p) { sho_stage_us[17] += d; sh_st[3] += d; }
    psp_cpu.r[4] = 0u; psp_func_0898B390();
    psp_cpu.r[4] = sh_r32(o + O_CAMERA); psp_func_08974250();
    d = sh_lap(&t); if (p) { sho_stage_us[18] += d; sh_st[4] += d; }
}
static void sh_redraw(uint32_t o, int p){
    sh_silhouette(o, p);
    uint64_t t = sceKernelGetProcessTimeWide();
    sh_w32(o + O_SCORE, 0u);
    sh_w32(G_RW_DIRTY, sh_r32(G_RW_DIRTY) | 0x60Fu);
    psp_func_0897E100();
    const uint32_t d = sh_lap(&t); if (p) { sho_stage_us[19] += d; sh_st[5] += d; }
}
void psp_func_0886C8A0(void){
    const uint32_t scene = sh_r32(G_SCENE);
    if (!sh_r8(scene + 0x21u)) return;
    psp_func_088DC670();
    if (!psp_cpu.r[2]) return;
    uint32_t player = 0, best = 0; float top = 0.5f;
    for (uint32_t o = sh_r32(G_OBJECTS); o; o = sh_r32(o + O_NEXT)) {
        const float s = sh_rf(o + O_SCORE);
        if (!(s > 0.5f)) continue;   /* its quad was not drawn and it did not move */
        if (sh_r32(o + O_SLOT) == 0u) player = o;
        else if (s > top) { top = s; best = o; }
    }
    /* vrw190: at most one silhouette a frame, as the game (0886C8A0 redraws one). vrw189b fights: the player's and a
     * monster's every frame = +0.8 ms of game thread (0886C8A0 incl 1.25 -> 2.07 ms/frame). With both waiting they now
     * take turns (each 30 times a second at 60 FPS; the PSP at 30 FPS gave each 15); the player alone still every frame. */
    /* vrw258 (B23): 30 silhouettes a second, as the PSP's 0886C8A0 at its 30 FPS (one a frame):
     * at our 60 FPS every second frame redraws, the other keeps the cells as they are (the quads still drawn) */
    static unsigned sh_half;
    if (sh_half++ & 1u) { sh_skipped++; sh_cost_report(); return; }
    static unsigned sh_turn;
    if (player && best) { if (sh_turn++ & 1u) player = 0; else best = 0; }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    if (player) { sh_redraw(player, 1); sh_player++; }
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    if (best) { sh_redraw(best, 0); sh_others++; }
    vrw_game_shadows_done();
    const uint64_t t2 = sceKernelGetProcessTimeWide();
    sh_us += t1 - t0; sh_second_us += t2 - t1; sho_stage_us[20] += (uint32_t)(t2 - t1);
    sh_cost_us += t2 - t0; sh_cost_redraws += (player ? 1u : 0u) + (best ? 1u : 0u); sh_cost_report();   /* vrw258 */
    if (!(++sh_frames & 1023u))
        fprintf(stderr, "PERF SHADOW frames=%llu player=%llu others=%llu passes=%llu guest_entries=%llu unrecorded=%llu player_us=%llu others_us=%llu vrw=%llu vrw_refused=%llu\n", (unsigned long long)sh_frames,
                (unsigned long long)sh_player, (unsigned long long)sh_others, (unsigned long long)sh_passes, (unsigned long long)sh_reference, (unsigned long long)sh_unrecorded,
                (unsigned long long)sh_us, (unsigned long long)sh_second_us, (unsigned long long)sh_vrw, (unsigned long long)sh_vrw_refused);
    if (!(sh_frames & 1023u) && sh_player) {
        const double k = 1.0 / 1000.0 / (double)sh_player;
        fprintf(stderr, "PERF SHADOWST player_ms begin_sync=%.3f state=%.3f model=%.3f soften=%.3f end=%.3f flush=%.3f\n",
                (double)sh_st[0] * k, (double)sh_st[1] * k, (double)sh_st[2] * k, (double)sh_st[3] * k, (double)sh_st[4] * k, (double)sh_st[5] * k);
    }
}
void psp_func_088EB674(void){
    const uint32_t strip = psp_cpu.r[5];   /* slot + 1 */
    const int ring = (psp_cpu.r[6] & 0xFFu) != 0;
    const int vrw = vrw_game_shadow_soften(strip - 1u, ring);   /* the boundary checks the slot */
    if (vrw > 0) sh_vrw++;
    else if (vrw == 0) sh_vrw_refused++;   /* the driver is there: the old path's draws would go nowhere */
    else if (strip < 1u || strip > SH_SLOTS || !sho_shadow_gpu_ready()) { sh_reference++; native_reference_088EB674(); return; }
    else if (!ngu_shadow_record(strip - 1u, ring)) sh_unrecorded++;
    /* what the original leaves */
    ngu_draw_buffer(0, strip << 17, 0x400u);
    ngu_offset(0, 0); ngu_viewport(0x800, 0x800, 0x400, 0x400); ngu_scissor(0, 0, 0x400, 0x40);
    ngu_tex_wrap(1, 1); ngu_tex_mode(3, 0, 0, 0); ngu_tex_image(0, 0x80, 0x80, 0x200u, 0x0404C000u);
    ngu_tex_filter(1, 1); ngu_tex_func(0, 1);
    ngu_blend_fix(0, 0xFFFFFFFFu); ngu_blend_func(0, 10, 2);
    ngu_set_enable(NGU_TEXTURE_2D, 1);
    ngu_set_enable(NGU_ALPHA_TEST, 1); ngu_set_enable(NGU_DEPTH_TEST, 1); ngu_set_enable(NGU_BLEND, 1);
    sh_w32(G_GU + 0x50u, 0u); sh_w32(G_GU + 0x54u, sh_r32(G_GU + 0x38u)); sh_w32(G_GU + 0x58u, sh_r32(G_GU + 0x3Cu));   /* draw buffer */
    sh_w32(G_GU + 0x60u, 0u); sh_w32(G_GU + 0x64u, 0u); sh_w32(G_GU + 0x68u, 0x3FFu); sh_w32(G_GU + 0x6Cu, 0x3Fu);     /* scissor */
    sh_w32(G_GU + 0x8Cu, 0u); sh_w32(G_GU + 0x90u, 1u);                                                                 /* texture function */
    sh_w32(G_RW_DIRTY, sh_r32(G_RW_DIRTY) | 0x601u);
    sh_passes++;
}
