/* ---- P1 of the core split ----
 * frame_close: the frame's end (088DC644 -> 088DC508) as Vita C, with the game logic that ran inside the render pulled
 * out in front of it. Still one thread, in the old order otherwise; the next steps (P2..) take the render part (marked R)
 * to CPU1 from a frame packet, while everything marked L stays on CPU0 with the tick.
 *
 * 088DC508 (REA 0x88dc508.c): sUpdateData 08D8BF40 (088DB798); while the render is on (089F0910): render counter 089F0914,
 * the camera 08D8BF88 into sUpdateData+0xC (088DC1D0), the lamps' shadow maps 08846984, iMsgDoRender (08D8AF98) to its
 * one listener (registration game.pseudocode.c:11093), the screen captures queued at 08D327C0 (089F091C of them) through
 * 088E80D8, iMsgPreShowRaster (08D8BF90), 088E79B8, the show 088DC4DC. 088DC644 runs it while 089F0918 is set.
 *
 * L pulled out: the camera director's (088141A8, the DoRender listener) update before its render: fade zones 08866160 ->
 * 088E7740, 08813DB0, the active camera 08813978 (with dt, its virtual update), shake 08813E30 (draws the shared random
 * generator), 08813BD0, zoom 08813C5C, and every extra camera of its list +0x198 (MIPS 088145A8..08814630). It runs here,
 * before the lamps, then the director's DoRender does only its render part 08813534 (the wrapper below). The director's
 * other branch (not ready: +0xC < 1, +8 < 0 or 089F0994 clear: the clear / "Loading" path) has no logic and stays as is.
 * dt: sUpdateData+8 when +0x10 is set, else 0 (088145A8..088145B8), passed in f12 as the original does. */
#define FC_UPD        0x08D8BF40u   /* sUpdateData (088DB798) */
#define FC_RENDER_ON  0x089F0918u   /* byte: 088DC644 runs 088DC508 */
#define FC_DRAW_ON    0x089F0910u   /* word: 088DC508 draws */
#define FC_COUNT      0x089F0914u
#define FC_CAMERA     0x08D8BF88u   /* 088DC1D0 */
#define FC_MSG_RENDER 0x08D8AF98u   /* iMsgDoRender */
#define FC_MSG_SHOW   0x08D8BF90u   /* iMsgPreShowRaster */
#define FC_CAPTURES   0x08D327C0u
#define FC_NCAPTURES  0x089F091Cu
#define FC_MSG_SCENE  0x08D8AFA8u   /* iMsgRenderScene */
#define FC_MSG_TICK   0x08D8AC88u   /* iMsgRunningTick (0889EA24 tests it first) */
#define FC_MSG_ADD8   0x08D8ADD8u
#define FC_SCENE      0x089EF088u
/* mc2 (frame_mc, 2026-11-20): every step below is plain C (frame_mc/frame_mc.c, semantic ports from REA);
 * the guest calls left are frame_mc_guest.c's, one boundary each into another subsystem. The steps:
 *  - L the director's update (088141A8's DoRender branch up to 08813534): fmc_director_update;
 *  - L 08813534's first half (the camera frame, the projection, the matrix made orthonormal): fmc_director_pose;
 *  - R 08813534's second half inside the director's DoRender: fmc_director_render (clear, iMsgRenderScene,
 *    the 2D layer between BeginUpdate / EndUpdate, iMsgRenderPrepared);
 *  - R the scene's part of iMsgRenderScene (08881794) drawn in place, its latch and the sound listener
 *    (0889E9BC) after the show (P1 (2) of the lead's split, unchanged);
 *  - the show 088DC4DC: fmc_show (the driver's show_raster).
 * The listeners are plain C on the native bus (registered on the first frame); their guest-ABI entries
 * psp_func_088141A8 / 08881794 / 0889EA24 (frame_mc_guest.c) land in the same functions. */
#include "frame_mc/frame_mc.h"
#include "frame_mc/frame_mc_guest.h"
#include "msgbus/msgbus.h"
#include "frame_mc/frame_mc.c"
#include "frame_mc/frame_mc_guest.c"
static int fc_pose_done;          /* this frame's camera pose (08813534's first half) ran in frame_close */
static uint32_t fc_director;      /* the DoRender listener's object (088141A8's a0), seen on its first DoRender */
static int fc_logic_done;         /* this frame's camera update ran in frame_close: its DoRender draws only */
static struct { uint64_t frames, pulled, inline_, early, split, latch, sound; } FCS;
static void fc_send(uint32_t var, uint32_t data){ (void)sho_msg_send(var, data); }   /* mc2: msgbus */
/* L: the director's camera update (088141A8's DoRender branch up to 08813534) */
static void fc_camera_update(void){
    fc_logic_done = 0;
    const uint32_t d = fc_director;
    if (!d) return;
    if (!fmc_director_ready(d)) { FCS.early++; return; }
    fmc_director_update(d, FC_UPD);
    fc_logic_done = 1; FCS.pulled++;
}
/* L: 08813534's first half (the clear that sat between the projection and +0x1C belongs to the render half) */
static void fc_camera_pose(void){
    fc_pose_done = 0;
    if (!fc_director || !fc_logic_done) return;
    fc_pose_done = fmc_director_pose(fc_director, FC_UPD);
}
/* the DoRender listener: with the update done in frame_close, its DoRender is the render part alone; when the
 * pose found nothing to draw with, 08813534 would return the same way: nothing. Other messages, and DoRender
 * while the director is not ready (the clear / "Loading" branch), are the original's (fmc_g_listener). */
void fc_on_director(uint32_t d, uint32_t pair){
    const int render = psp_read32(pair) == psp_read32(FC_MSG_RENDER);
    if (render && !fc_director) fc_director = d;
    if (render && fc_logic_done && d == fc_director) {
        fc_logic_done = 0;
        if (fc_pose_done) { fc_pose_done = 0; FCS.split++; fmc_director_render(d, psp_read32(pair + 4u)); }
        return;
    }
    if (render) FCS.inline_++;
    fmc_g_listener(0x088141A8u, d, pair);
}

/* ---- P1 (2): the two writes into the game's state that iMsgRenderScene's listeners made, now frame_close's (L, after the show;
 * in the pipeline CPU0 makes them right after the frame packet, which carries the values the render needs):
 *  - the scene's latch (08881794, the scene object *089EF088, REA 0x8881794.c): after drawing (by +0x21) or clearing, +0x24
 *    counts down, at 0 +0x21 := +0x22. Its readers (088F54B8, 0886C8A0, 08846984) run in the next frame, after it either way;
 *  - the sound listener (0889EA24 -> 0889E9BC, REA 0x889e9bc.c): the camera frame's LTM (08976CA0) to the sound system
 *    (0893CB84 with LTM+0x30, 0893CB00 with the LTM; the handle 088DDE94). After the render the camera's frame holds the
 *    same matrix as during iMsgRenderScene (08813534 puts the matrix it kept after the scene back). */
static int fc_in_render;          /* inside frame_close's iMsgDoRender */
static uint32_t fc_latch, fc_sound;   /* the objects whose part frame_close makes after the show */
void fc_on_scene(uint32_t o, uint32_t pair){
    if (!fc_in_render || psp_read32(pair) != psp_read32(FC_MSG_SCENE) || o != psp_read32(FC_SCENE)) { fmc_g_listener(0x08881794u, o, pair); return; }
    fmc_scene_render(o, psp_read32(pair + 4u));
    fc_latch = o;   /* the other messages of 08881794 (ac88, b008, b970) are other messages: nothing else for this one */
}
void fc_on_sound(uint32_t o, uint32_t pair){
    const uint32_t m = psp_read32(pair);
    if (fc_in_render && m == psp_read32(FC_MSG_SCENE) && m != psp_read32(FC_MSG_TICK) && m != psp_read32(FC_MSG_ADD8)) { fc_sound = o; return; }
    fmc_g_listener(0x0889EA24u, o, pair);
}
static void fc_after_show(void){
    if (fc_latch) { const uint32_t o = fc_latch; fc_latch = 0; fmc_scene_latch(o); FCS.latch++; }
    if (fc_sound) { fc_sound = 0; fmc_sound_listener(FC_UPD); FCS.sound++; }   /* 0889E9BC does not read its listener object */
}
static void fc_register(void){
    static int done;
    if (done) return;
    done = 1;
    sho_msgbus_register_native(0x088141A8u, fc_on_director);
    sho_msgbus_register_native(0x08881794u, fc_on_scene);
    sho_msgbus_register_native(0x0889EA24u, fc_on_sound);
}
#include "split/sp_time.h"   /* vrw188n */
static void frame_close_body(void);
static void frame_close(void){
    static uint32_t spt_frames;
    sp_t_fine = (spt_frames & 7u) == 0u;   /* vrw191: the per-atomic timers on this frame (sp_time.h) */
    const uint64_t t0 = spt_now();
    frame_close_body();
    SPT_ADD(SPT_FC, t0);
    if (++spt_frames % 600u == 0u) {
        const double k = 1.0 / 600.0 / 1000.0;
        fprintf(stderr, "SPLIT CPU0 ms/frame frame_end=%.2f open=%.2f (verify=%.2f) lamps=%.2f camera=%.2f render=%.2f captures=%.2f show=%.2f after=%.2f | world=%.2f objwalk=%.2f snap=%.2f prepare=%.2f record=%.2f cpu0_draw=%.2f list=%.2f\n",
                sp_t_us[SPT_FC] * k, sp_t_us[SPT_OPEN] * k, sp_t_us[SPT_VERIFY] * k, sp_t_us[SPT_LAMPS] * k, sp_t_us[SPT_CAM] * k, sp_t_us[SPT_RENDER] * k, sp_t_us[SPT_CAPT] * k, sp_t_us[SPT_SHOW] * k,
                sp_t_us[SPT_AFTER] * k, sp_t_us[SPT_WORLD] * k, sp_t_us[SPT_OBJWALK] * k, sp_t_us[SPT_SNAP] * k, sp_t_us[SPT_PREP] * k, sp_t_us[SPT_REC] * k,
                sp_t_us[SPT_CPU0DRAW] * k, sp_t_us[SPT_LIST] * k);
        memset(sp_t_us, 0, sizeof sp_t_us);
    }
}
static void frame_close_body(void){
    if (!psp_read8(FC_RENDER_ON) || !psp_read32(FC_DRAW_ON)) return;
    FCS.frames++;
    psp_write32(FC_COUNT, psp_read32(FC_COUNT) + 1u);
    psp_write32(FC_UPD + 0xCu, psp_read32(FC_CAMERA));
    fc_register();
    /* core split: the frame's packet (scene passes go into it, CPU1 draws them) */
    extern volatile int sho_split_on;
    { void sho_jobs_start(void); sho_jobs_start(); }   /* vrw188: the fork-join workers on CPU1 / CPU2 (idempotent) */
    if (sho_split_on) sp_start();
    const uint64_t spt_o0 = spt_now();
    sp_frame *spf = sp_on() ? sp_open(psp_read32(FC_COUNT)) : NULL;
    if (spf) sw_frame_open(spf);
    SPT_ADD(SPT_OPEN, spt_o0);
    /* R: the lamps' shadow maps, first as in 088DC508 (they see the camera as the previous frame left it) */
    { const uint64_t t = spt_now(); fmc_g_lamps(FC_UPD); SPT_ADD(SPT_LAMPS, t); }
    /* ---- L: game logic and the camera's pose, CPU0 ---- */
    { const uint64_t t = spt_now(); fc_camera_update(); fc_camera_pose(); SPT_ADD(SPT_CAM, t); }
    /* ---- R: the render ---- */
    { const uint64_t t = spt_now();
    fc_in_render = 1;
    fc_send(FC_MSG_RENDER, FC_UPD);
    fc_in_render = 0;
    SPT_ADD(SPT_RENDER, t); }
    fc_logic_done = 0; fc_pose_done = 0;   /* a DoRender that did not reach the director must not leave it set for the next frame */
    const uint64_t spt_c0 = spt_now();
    const int n = (int)psp_read32(FC_NCAPTURES);
    if (n) {
        for (int i = 0; i < n; i++) {
            const uint32_t q = FC_CAPTURES + (uint32_t)i * 16u;
            fmc_g_capture(psp_read32(q), psp_read32(q + 4u), psp_read32(q + 8u), psp_read32(q + 12u));
        }
        psp_write32(FC_NCAPTURES, 0u);
    }
    /* vrw185: the packet closes before the show (was after 088DC4DC): every pass of the frame was opened in iMsgDoRender,
     * so CPU1 starts drawing them while CPU0 shows; later scene draws of this frame (none known) go CPU0's own way */
    SPT_ADD(SPT_CAPT, spt_c0);
    const uint64_t spt_s0 = spt_now();
    if (spf) sp_close(spf);   /* CPU1 draws its passes, CPU0 goes on */
    fc_send(FC_MSG_SHOW, FC_UPD);
    fmc_g_label(FC_UPD);
    fmc_show();
    SPT_ADD(SPT_SHOW, spt_s0);
    /* ---- L: the scene latch and the sound listener (after the show) ---- */
    { const uint64_t t = spt_now(); fc_after_show(); SPT_ADD(SPT_AFTER, t); }
    if (FCS.frames % 600u == 0u)
        fprintf(stderr, "FRAME CLOSE frames=%llu camera_pulled=%llu pose_split=%llu latch=%llu sound=%llu camera_inline=%llu director_not_ready=%llu director=%08X\n",
                (unsigned long long)FCS.frames, (unsigned long long)FCS.pulled, (unsigned long long)FCS.split, (unsigned long long)FCS.latch, (unsigned long long)FCS.sound, (unsigned long long)FCS.inline_, (unsigned long long)FCS.early, (unsigned)fc_director);
    if (FCS.frames % 600u == 0u)
        fprintf(stderr, "FRAME MC cam_calls=%llu begin_fail=%llu scene_draws=%llu scene_clears=%llu shows=%llu show_fail=%llu vt_unexpected=%llu\n",
                (unsigned long long)fmc_stats.cam_calls, (unsigned long long)fmc_stats.begin_fail, (unsigned long long)fmc_stats.scene_draws,
                (unsigned long long)fmc_stats.scene_clears, (unsigned long long)fmc_stats.shows, (unsigned long long)fmc_stats.show_fail,
                (unsigned long long)fmc_stats.vt_unexpected);
}
