/* frame_mc's remaining guest calls: one boundary call each, all from the game thread (CPU0).
 * Each is outside frame_close's own code (see frame_mc_guest.c for the reason per call). */
#ifndef SHO_FRAME_MC_GUEST_H
#define SHO_FRAME_MC_GUEST_H
#include <stdint.h>

/* a camera class's virtual method: fn(f12 = dt, a0 = self, a1 = arg) (update +0x2C, +0x34; activation
 * +0x44 takes self alone) */
void fmc_g_cam_method(uint32_t fn, float dt, uint32_t self, uint32_t arg);
/* RenderWare's dirty frame sync 08979DAC (inside BeginUpdate 089740D4) */
void fmc_g_frame_sync(void);
/* a render device entry, only when the Vita driver's C entry is not linked (non-VRW builds) */
uint32_t fmc_g_device(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2);
void fmc_g_2d_layer(uint32_t cam);                           /* 088B2130 */
void fmc_g_lamps(uint32_t upd);                              /* 08846984 */
void fmc_g_capture(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);   /* 088E80D8 */
void fmc_g_label(uint32_t upd);                              /* 088E79B8 */
void fmc_g_render_state_reset(void);                         /* 088DC25C */
void fmc_g_scene_draw(uint32_t scene, uint32_t data);        /* 08880834 */
/* the original listener for the messages frame_close does not make (088141A8 / 08881794 / 0889EA24) */
void fmc_g_listener(uint32_t addr, uint32_t self, uint32_t pair);
#endif
