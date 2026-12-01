/* fab44: the game's display buffers without the vblank grid.
 *
 * 089817CC (frame end) takes a display buffer with 08982FCC: the oldest one
 * whose stamp (+0) is below the shown stamp 08D8BB5C, the finished frame is
 * copied into it and stamped 08D8BB60. The display thread 089830B8 shows the
 * newest stamp above 08D8BB5C once per vblank (sceDisplaySetFrameBuf
 * 089DA690 with +12/+16/+20). With two buffers the game, done with frame N,
 * finds both taken (N-1 still waiting for the display thread's vblank) and
 * waits for that vblank: frames last 33, 50 or 67 ms and a 35 ms frame is
 * shown as 50 (fab43e: sceDisplayWaitVblankStart inside 08982FCC 11 ms in
 * slow frames, 0.08 in fast ones; the 20/60 ms alternation in fights).
 * Here, when no buffer is free and a newer frame is waiting, it is shown at
 * once, as the display thread would at the next vblank; the display thread
 * then finds nothing newer. At most one early show per 16.7 ms, so the game
 * never runs past 60 frames a second. fab44b: and only while the renderer
 * keeps up (no published frame waiting for it, ngu_render_behind): at the
 * truck (GPU ~30 ms a frame) fab44 let the game run ahead, a newer frame
 * replaced the waiting one and every sixth frame stalled ~47 ms. Buffer table 08D8BB64, 0x24 bytes per
 * buffer, count 08D8BB58 (REA 0x8982fcc.c, 0x89830b8.c, 0x89817cc.c). */
/* SHO_FIX_PACE_WAKE (Fable street-fix; built in only with SHO_FRAME_PACE=1, which
 * the profiles keep at 0): no flip on the game thread (fab44's fault). When 08982FCC has stamped a
 * frame, the game thread only ends the display thread's vblank wait
 * (psp_display_pace_wake, repo/src/hle/display.c). The display thread shows the
 * frame at the game's next firmware call instead of the next guest vblank, and
 * it, not the game, absorbs the wait for the render slot. Meant for: render
 * starts ~8 ms sooner, the game waits less in 08982FCC. It does NOT even out the
 * flips (a 34 FPS mean on a 60 Hz panel is a mix of 1 and 2 vblanks whatever the
 * start). 0: fab44b's flip from the game thread, not to be used. */
#define SHO_FIX_PACE_WAKE 1
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
uint64_t sho_pace_stats[4];   /* calls, early shows, too soon, renderer behind */
int ngu_render_behind(void);
#if SHO_FIX_PACE_WAKE
int psp_display_pace_wake(void);
static void sho_pace_before_08982FCC(void){}
static void sho_pace_after_08982FCC(void){
    static uint64_t last_us, next_report;
    sho_pace_stats[0]++;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now >= next_report) {
        next_report = now + 10000000u;
        fprintf(stderr, "PERF PACE calls=%llu early_shows=%llu too_soon=%llu renderer_behind=%llu mode=wake\n", (unsigned long long)sho_pace_stats[0],
                (unsigned long long)sho_pace_stats[1], (unsigned long long)sho_pace_stats[2], (unsigned long long)sho_pace_stats[3]);
    }
    const int32_t n = (int32_t)psp_read32(0x08D8BB58u), shown = (int32_t)psp_read32(0x08D8BB5Cu);
    const uint32_t tab = psp_read32(0x08D8BB64u);
    if (n <= 0 || n > 8 || tab < 0x08800000u || tab >= 0x0A000000u) return;
    int waiting = 0;
    for (int32_t i = 0; i < n; i++) waiting |= (int32_t)psp_read32(tab + 0x24u * (uint32_t)i) > shown;
    if (!waiting) return;
    if (now - last_us < 16000u) { sho_pace_stats[2]++; return; }   /* the game stays under 60 a second */
    if (ngu_render_behind()) { sho_pace_stats[3]++; return; }      /* the vblank wait also holds the game to the renderer */
    if (psp_display_pace_wake()) { last_us = now; sho_pace_stats[1]++; }
}
#else
void psp_import_089DA690(void);   /* the sceDisplaySetFrameBuf stub, as the display thread calls it */
static void sho_pace_after_08982FCC(void){}
static void sho_pace_before_08982FCC(void){
    static uint64_t last_us, next_report;
    sho_pace_stats[0]++;
    {   const uint64_t t = sceKernelGetProcessTimeWide();
        if (t >= next_report) {
            next_report = t + 10000000u;
            fprintf(stderr, "PERF PACE calls=%llu early_shows=%llu too_soon=%llu renderer_behind=%llu\n", (unsigned long long)sho_pace_stats[0],
                    (unsigned long long)sho_pace_stats[1], (unsigned long long)sho_pace_stats[2], (unsigned long long)sho_pace_stats[3]);
        } }
    const int32_t n = (int32_t)psp_read32(0x08D8BB58u), shown = (int32_t)psp_read32(0x08D8BB5Cu);
    const uint32_t tab = psp_read32(0x08D8BB64u);
    if (n <= 0 || n > 8 || tab < 0x08800000u || tab >= 0x0A000000u) return;
    uint32_t pend = 0; int32_t best = shown;
    for (int32_t i = 0; i < n; i++) {
        const uint32_t e = tab + 0x24u * (uint32_t)i; const int32_t st = (int32_t)psp_read32(e);
        if (st < shown) return;   /* a free buffer: the game takes it without waiting */
        if (st > best) { best = st; pend = e; }
    }
    if (!pend) return;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now - last_us < 16667u) { sho_pace_stats[2]++; return; }   /* the original vblank wait */
    if (ngu_render_behind()) { sho_pace_stats[3]++; return; }   /* the vblank wait also holds the game to the renderer */
    last_us = now;
    const uint32_t a0 = r_a0, a1 = r_a1, a2 = r_a2, a3 = r_a3, ra = r_ra;
    r_a0 = psp_read32(pend + 12u); r_a1 = psp_read32(pend + 16u); r_a2 = psp_read32(pend + 20u); r_a3 = 0; r_ra = 0x08982FD0u;
    psp_import_089DA690();
    r_a0 = a0; r_a1 = a1; r_a2 = a2; r_a3 = a3; r_ra = ra;
    psp_write32(0x08D8BB5Cu, (uint32_t)best);
    sho_pace_stats[1]++;
}
#endif
