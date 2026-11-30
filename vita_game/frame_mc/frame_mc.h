/* frame_mc (mc round 2, 2026-11-20): the end of the frame (frame_close.inc) as plain Vita C.
 *
 * Semantic ports from REA (addresses in the comments) of the camera director's DoRender (088141A8:
 * its update, the pose and the render half of 08813534), the RenderWare camera calls it makes
 * (begin / end update, clear, the frame's dirty flag, its world matrix), the scene latch and the
 * sound listener's part of iMsgRenderScene, and the show (088DC4DC). Arguments are guest addresses
 * of the game's objects, which stay in guest memory (psp_read* / psp_write*). No psp_cpu here: the
 * remaining guest calls (other subsystems: the camera classes' virtual methods, RenderWare's frame
 * sync, the lamps, the scene draw, the 2D layer, the captures, the label) are the functions of
 * frame_mc_guest.c, one boundary call each (listed in frame_mc_guest.c's header).
 *
 * Game thread only (CPU0), in frame_close's order: everything here writes the game's shared state
 * (the director, the camera, RenderWare's dirty frame list, the shared random generator).
 *
 * The render driver: the device's camera entries (begin 08980444, end 0897EAB4, clear 0897EB74,
 * show 0897ECEC; table 08CF88E0, installed at RW globals +0x48 + 4 * index) are the Vita RenderWare
 * driver's vrw_game_* in SHO_VRW builds (prepare_vrw.py); frame_mc calls those C functions
 * directly when they are linked (weak), the device entry otherwise (frame_mc_guest.c). */
#ifndef SHO_FRAME_MC_H
#define SHO_FRAME_MC_H
#include <stdint.h>

#define FMC_UPD        0x08D8BF40u   /* sUpdateData (088DB798): +8 dt, +0xC camera, +0x10 dt valid, +0x14 player */
#define FMC_CAMERA     0x08D8BF88u   /* the main camera (088DC1D0) */
#define FMC_DIRECTOR   0x089EE3A8u   /* the camera director (08812160 registers cameras into it) */

/* ---- the camera director (088141A8, DoRender) ---------------------------------------------------- */
/* 088141A8's ready test: cameras registered (+0xC >= 1), a slot chosen (+8 >= 0), 088DCE7C (089F0994) */
int fmc_director_ready(uint32_t d);
/* the update, MIPS 088145A8..08814630: fade zones 08866160 -> 088E7740, 08813DB0, the active camera
 * 08813978, shake 08813E30, blend 08813BD0, zoom 08813C5C, every extra camera (list +0x198) */
void fmc_director_update(uint32_t d, uint32_t upd);
/* 08813534's first half (MIPS 08813534..08813800 without the clear): the slot's activation, the camera
 * frame := the director's matrix (088132D4 / extra camera head), the projection (088134B0, 088DEBF8),
 * frame matrix flags := 3, orthonormal (089A3D58, 08991D84), RwMatrixOptimize (08991BDC).
 * 1 when 08813534 would go on to draw, 0 when it returns early. */
int fmc_director_pose(uint32_t d, uint32_t upd);
/* 08813534's second half: the clear (08974480), iMsgRenderScene, the 2D layer between BeginUpdate and
 * EndUpdate with the frame at identity (08976F64), iMsgRenderPrepared, 088B2130, the matrix put back. */
void fmc_director_render(uint32_t d, uint32_t upd);

/* ---- RenderWare (the camera and its frame) --------------------------------------------------------- */
uint32_t fmc_camera_begin(uint32_t cam);                          /* 08974270 -> 089740D4: cam or 0 */
uint32_t fmc_camera_end(uint32_t cam);                            /* 08974250 -> 08974074 */
uint32_t fmc_camera_clear(uint32_t cam, uint32_t rgba, uint32_t mode);   /* 08974480 (rgba: guest address of 4 bytes) */
void fmc_frame_dirty(uint32_t frame);                             /* 08976C2C RwFrameUpdateObjects */
uint32_t fmc_frame_ltm(uint32_t frame);                           /* 08976CA0 RwFrameGetLTM: frame + 0x50, synced */
void fmc_frame_identity(uint32_t frame);                          /* 08976F64 */

/* ---- the scene and the sound listener (iMsgRenderScene) --------------------------------------------- */
/* 08881794's RenderScene branch, the draw part: clear-only (begin, 088DC25C, end) or the scene 08880834 */
void fmc_scene_render(uint32_t scene, uint32_t data);
/* 08881794's RenderScene branch, the latch: +0x24 counts down, at 0 +0x21 := +0x22 */
void fmc_scene_latch(uint32_t scene);
/* 0889E9BC: the camera frame's LTM to the sound listener (088DDE94: 0893CB84 position, 0893CB00 axes) */
void fmc_sound_listener(uint32_t data);

/* ---- the show (088DC4DC) ----------------------------------------------------------------------- */
void fmc_show(void);

/* ---- the shared random generator (0894F9EC, MT19937 in guest memory) ---------------------------- */
uint32_t fmc_rand(void);

typedef struct {
    uint64_t updates, poses, renders, cam_calls, begin_fail, scene_draws, scene_clears, sound, shows, show_fail;
    uint64_t vt_unexpected;   /* a camera whose vtable +0x5C is not 08812638, or a camera without +0x18 = 089740D4 */
} fmc_stats_t;
extern fmc_stats_t fmc_stats;
#endif
