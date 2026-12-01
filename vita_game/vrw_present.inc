/* The game side of the Vita RenderWare driver's frame (SHO_VRW builds). Included by renderer.c.
 *
 * Step 2 of the memory plan (2026-11-14): the Vita backend (vita_game/vrw_gxm/,
 * vrw_gxm_vita.c) owns GXM, the shader compiler, the screen slots, the render and display
 * threads. The old renderer is not started in these builds (game_renderer_init calls
 * vrw_platform_boot instead): its 87 MB of memory and 33 MB of CDRAM stay free.
 *
 * This file is glue only, no GPU code: the game's input once a frame, the HUD bar and the
 * debug menu drawn by the CPU into the backend's overlay (game_panel / game_text, which write
 * where display_mem points), and the old path's switch-off (vrw_oldpath.c). V-Sync is the
 * backend's own (vrw_gxm_vita.h); nothing here tells the game's clock about it. The driver (vita_game/vrw/) decides what is drawn. */
#if SHO_VRW
#include "vrw/vrw_driver.h"
#include "vrw_gxm/vrw_gxm_vita.h"
void vrw_oldpath_frame(void);   /* vrw_oldpath.c */
static uint64_t vrwp_presents, vrwp_present_us, vrwp_wait_us;
static int vrwp_pending;   /* a frame given to the render thread, not yet queued for the screen */
static int vrwp_prev_y0 = 544, vrwp_prev_y1;   /* overlay rows drawn for the last frame (cleared before the next) */

/* instead of the old renderer's init: the backend; the loading / error screen (loading_status,
 * game_fatal: display_mem + display_cpu) draws into the backend's status buffer until frames run */
static void vrw_platform_boot(void){
    if (!vrwg_boot()) { fprintf(stderr, "VRW PLATFORM boot failed\n"); fflush(stderr); sceKernelExitProcess(0); }
    display_mem = vrwg_status_pixels();
    hud230_on = hud230_flag("ux0:data/sho_native/hud.txt");
    fprintf(stderr, "VRW PLATFORM ready old_renderer=0 hud=%d\n", hud230_on);
}

/* the frame pipeline (vrw16d): vrwp_present hands frame N to the render thread and returns; the
 * game computes frame N+1 meanwhile; vrwp_present_wait (called by the driver before it hands
 * over N+1) waits for N, draws its HUD into the overlay and queues it for the screen. */
void vrwp_present_wait(void){
    const uint64_t at = sceKernelGetProcessTimeWide();
    vrwg_join();
    vrwp_wait_us += sceKernelGetProcessTimeWide() - at;
    if (!vrwp_pending) return;
    vrwp_pending = 0;
    /* the top bar (FPS, frame time, location): frames per second over the last second, the
     * frame time smoothed over a few frames */
    static uint64_t bar_last, bar_at, bar_frames; static double bar_fps, bar_ms;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (bar_last) { const double ms = (now - bar_last) / 1000.0; bar_ms = bar_ms > 0.0 ? bar_ms * 0.8 + ms * 0.2 : ms; }
    bar_last = now; bar_frames++;
    /* how even the frames are (vrw17): the gaps between frames shown, in 0.5 ms steps; every 300
     * frames the median, the 95th percentile, the longest gap and the gaps over 20 ms */
    {
        static uint64_t gap_last; static uint16_t gaps[300]; static unsigned ngap;
        if (gap_last) { const uint64_t g = (now - gap_last) / 500u; gaps[ngap++] = (uint16_t)(g > 65535u ? 65535u : g); }
        gap_last = now;
        if (ngap == 300u) {
            unsigned hist[201]; memset(hist, 0, sizeof hist); unsigned over20 = 0, top = 0;
            for (unsigned i = 0; i < 300u; i++) { const unsigned g = gaps[i]; hist[g > 200u ? 200u : g]++; if (g > 40u) over20++; if (g > top) top = g; }
            unsigned acc = 0, p50 = 0, p95 = 0;
            for (unsigned i = 0; i <= 200u; i++) { acc += hist[i]; if (!p50 && acc >= 150u) p50 = i; if (!p95 && acc >= 285u) { p95 = i; break; } }
            fprintf(stderr, "VRW PACING frames=300 gap_ms_p50=%.1f p95=%.1f max=%.1f over20ms=%u\n", p50 / 2.0, p95 / 2.0, top / 2.0, over20);
            ngap = 0;
        }
    }
    if (!bar_at) bar_at = now;
    if (now - bar_at >= 1000000u) { bar_fps = bar_frames * 1000000.0 / (double)(now - bar_at); bar_frames = 0; bar_at = now; }
    /* the overlay is one buffer: the display thread must be done merging the last frame's rows
     * before they are cleared and drawn again */
    vrwg_overlay_wait();
    uint32_t *overlay = vrwg_overlay();
    /* vrw140: the rows the last frame touched, not their bounding range (the bench line at the bottom with the FPS bar
     * at the top made it the whole screen: ~30 ms of CPU merge a frame, the game thread waiting 16-20 ms for it) */
    static sho_overlay_rows prev_rows;
    (void)vrwp_prev_y0; (void)vrwp_prev_y1;
    sho_overlay_clear(overlay, &prev_rows);
    overlay142_y0 = 544; overlay142_y1 = 0; sho_overlay_reset(&overlay142_bits);   /* game_panel / game_text record the rows they touch */
    uint32_t *saved = display_mem;
    display_mem = overlay;
    if (hud230_on) {
        const char *game_debug_location(char *, size_t);
        char room[96], line[160];
        game_debug_location(room, sizeof room);
        snprintf(line, sizeof line, "FPS %02u FRAME MS %03u  %s  VRW", (unsigned)(bar_fps + 0.5), (unsigned)(bar_ms + 0.5), room[0] ? room : "L R SELECT DEBUG");
        game_panel(0, 0, 960, 25); game_text(12, 7, line);
    }
    game_debug_draw();
    display_mem = saved;
    const int y0 = overlay142_y1 > overlay142_y0 ? overlay142_y0 : 0, y1 = overlay142_y1 > overlay142_y0 ? overlay142_y1 : 0;
    vrwp_prev_y0 = y1 > y0 ? y0 : 544; vrwp_prev_y1 = y1 > y0 ? y1 : 0;
    prev_rows = overlay142_bits;
    vrwg_show_rows((unsigned)y0, (unsigned)y1, overlay142_bits.bits);   /* vrw140 */
    vrw_oldpath_frame();
}
void vrwp_present(void (*render)(void)){
    const uint64_t at = sceKernelGetProcessTimeWide();
    game_input_tick();
    vrwp_present_wait();   /* a frame still pending (the driver normally waited already) */
    vrwg_publish(render);
    vrwp_pending = 1;
    vrwp_presents++; vrwp_present_us += sceKernelGetProcessTimeWide() - at;
    if (vrwp_presents % 300u == 0u) {
        fprintf(stderr, "VRW PLATFORM presents=%llu present_ms_avg=%.3f wait_ms_avg=%.3f\n", (unsigned long long)vrwp_presents,
                vrwp_present_us / 1000.0 / 300.0, vrwp_wait_us / 1000.0 / 300.0);
        vrwp_present_us = vrwp_wait_us = 0;
        vrwg_report();
    }
}
/* vrw185 (split: the scene builder hands frames over): vrwp_present in two halves.
 * vrwp_show_side: the game thread at each show: the frame published last joined, its HUD drawn and queued for the screen
 *   (vrwp_present_wait), then the game's input (as vrwp_present: the wait first, then game_input_tick).
 * vrwp_publish: any thread (no guest memory): the frame to the render thread. Only once vrwp_shown: the frame published
 *   before was queued for the screen, so the render thread's next frame takes the next screen slot.
 * The driver makes the two exclusive (vrw_frame.c hand_claim). */
void vrwp_show_side(void){ vrwp_present_wait(); game_input_tick(); }
int vrwp_shown(void){ return !__atomic_load_n(&vrwp_pending, __ATOMIC_ACQUIRE); }
void vrwp_publish(void (*render)(void)){
    const uint64_t at = sceKernelGetProcessTimeWide();
    vrwg_publish(render);
    __atomic_store_n(&vrwp_pending, 1, __ATOMIC_RELEASE);
    vrwp_presents++; vrwp_present_us += sceKernelGetProcessTimeWide() - at;
    if (vrwp_presents % 300u == 0u) {
        fprintf(stderr, "VRW PLATFORM presents=%llu present_ms_avg=%.3f wait_ms_avg=%.3f (publish)\n", (unsigned long long)vrwp_presents,
                vrwp_present_us / 1000.0 / 300.0, vrwp_wait_us / 1000.0 / 300.0);
        vrwp_present_us = vrwp_wait_us = 0;
        vrwg_report();
    }
}
#endif
