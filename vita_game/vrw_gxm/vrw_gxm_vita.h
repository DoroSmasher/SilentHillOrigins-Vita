/* The Vita GXM backend's own platform (step 2, STEP2_BACKEND_SPEC_RU.md): GXM, the shader
 * patcher, the run-time shader compiler with its GXP cache on ux0:, the three screen slots and
 * their display thread, the render thread, the status screen and the overlay. Vita only: the
 * SDK, libc and the driver's neutral interface (vrw_job.h, vrw_backend.h). Nothing here
 * touches the game, its memory or its state. V-Sync is this backend's own: a frame is set with
 * SCE_DISPLAY_SETBUF_NEXTFRAME, the display thread waits for the vblank, and only then frees the
 * previous front; the frame rate follows from that back-pressure, no clock is told about it. */
#ifndef VRW_GXM_VITA_H
#define VRW_GXM_VITA_H
#include <stdint.h>
#include <psp2/gxm.h>
/* vrwp_context, vrwp_patcher, vrwp_compile, vrwp_target, vrwp_target_done: defined in vrw_gxm_vita.c */
#include "vrw_gxm_platform.h"

/* GXM, patcher, compiler, slots, threads: 1 = ready; 0 = refused (the reason in the log).
 * Once only; a second call returns the first result. */
int vrwg_boot(void);

/* the status screen (loading, errors) before and outside frames: the CPU pixels of slot 0
 * (1024x544 RGBA, pitch 1024; NULL when the slots could not be made) and their display.
 * vrwg_status_show: SetFrameBuf on them and a wait for vblank; only until the first
 * vrwg_publish, after that it does nothing but count. */
uint32_t *vrwg_status_pixels(void);
void vrwg_status_show(void);

/* the overlay (HUD, debug menu): one CPU buffer 1024x544 RGBA, pitch 1024; a pixel that is not
 * 0 replaces the frame's pixel. The integration clears the rows it drew. vrwg_overlay_wait:
 * wait until the display thread has merged the last overlay handed to it (call it before
 * writing into the buffer). */
uint32_t *vrwg_overlay(void);
void vrwg_overlay_wait(void);

/* frames: vrwg_publish hands render() to the render thread and returns (a frame still pending
 * is joined first, counted); vrwg_join waits until render() has returned (not for the GPU);
 * vrwg_show queues the slot render() drew into for the display thread, which merges overlay
 * rows y0..y1 (y1 exclusive, up to 544) after the GPU is done with the slot and flips on the
 * next vblank. A frame whose render() took no slot (vrwp_target not called or refused) shows
 * nothing (counted). */
void vrwg_publish(void (*render)(void));
void vrwg_join(void);
void vrwg_show(unsigned y0, unsigned y1);
/* vrw140: the same with the rows to merge as a map (544 bits, row y in rows[y / 32] bit y % 32); NULL = all of y0..y1 */
void vrwg_show_rows(unsigned y0, unsigned y1, const uint32_t rows[17]);
/* the backend's counters into the log (call once every N frames) */
void vrwg_report(void);
void vrwg_pace_reset(void);
void vrwg_pace_report(const char *label);   /* vrw214 diagnostic: the way to the screen per bench row */
/* the shaders compiled so far (cache misses compiled by libshacccg) */
uint64_t vrwg_shader_compiles(void);
#endif
