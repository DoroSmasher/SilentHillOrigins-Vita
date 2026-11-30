/* vrw188n DIAGNOSTIC: where the game thread's (CPU0) frame end goes, by part (µs summed, printed by frame_close.inc
 * every 600 frames as ms per frame: SPLIT CPU0). Timer: sceKernelGetProcessTimeWide. */
#ifndef SP_TIME_H
#define SP_TIME_H
#include <stdint.h>
#include <psp2/kernel/processmgr.h>
enum { SPT_FC, SPT_LAMPS, SPT_CAM, SPT_RENDER, SPT_CAPT, SPT_SHOW, SPT_AFTER,
       SPT_WORLD, SPT_OBJWALK, SPT_SNAP, SPT_PREP, SPT_REC, SPT_CPU0DRAW, SPT_LIST,
       SPT_OPEN, SPT_VERIFY,   /* vrw210: sp_open + sw_frame_open (the packet's opening), of it the world copy check */
       SPT_N };
extern uint64_t sp_t_us[SPT_N];
static inline uint64_t spt_now(void){ return sceKernelGetProcessTimeWide(); }
#define SPT_ADD(i, t0) (sp_t_us[i] += spt_now() - (t0))
/* vrw191: the per-atomic timers (~240 clock reads a frame, ~0.1-0.2 ms of CPU0) only on one frame in 8, counted x8 */
extern unsigned sp_t_fine;
#define SPT_FNOW() (sp_t_fine ? spt_now() : 0u)
#define SPT_FADD(i, t0) do { if (sp_t_fine) sp_t_us[i] += (spt_now() - (t0)) * 8u; } while (0)
#endif
