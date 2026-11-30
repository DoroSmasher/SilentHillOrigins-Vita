/* vrw70 (diagnostic): the driver's own time on the game thread. Every timed entry adds its time
 * to its slot unless it was called from another timed entry (vrw_cpu_depth); vrw_frame.c logs
 * the slots every 300 shown frames (VRW CPU) and clears them. */
#ifndef VRW_CPU_H
#define VRW_CPU_H
#include <stdint.h>
#include "vrw_driver.h"
extern uint64_t vrw_cpu_us[VRW_CPU_N];
extern uint32_t vrw_cpu_calls[VRW_CPU_N];
extern int vrw_cpu_depth;
extern uint64_t vrw_cpu_win_us[VRW_CPU_N], vrw_cpu_win_calls[VRW_CPU_N];   /* vrw134: the tour point's window (vrw_point_*) */
uint64_t vrwb_time_us(void);
void vrw_cpu_frame(void);
/* vrw72: a clock read costs ~0.7 us (sceKernelGetProcessTimeWide): every 16th call of a slot is
 * timed and counts 16 times (the calls are all counted) */
/* (split: the scene builder's calls are not the game thread's either: vrw_sp_here, vrw_internal.h) */
#define VRW_CPU_T0(k) const int rec_ = vq_on_rec() || vrw_sp_here();const int top_ = !rec_ && vrw_cpu_depth++ == 0; const int smp_ = top_ && (vrw_cpu_calls[k] & 15u) == 0u;                       const uint64_t t0_ = smp_ ? vrwb_time_us() : 0u
#define VRW_CPU_T1(k) do { if (!rec_) vrw_cpu_depth--; if (top_) { if (smp_) { const uint64_t d_ = 16u * (vrwb_time_us() - t0_); vrw_cpu_us[k] += d_; vrw_cpu_win_us[k] += d_; } vrw_cpu_calls[k]++; vrw_cpu_win_calls[k]++; } } while (0)
#endif
