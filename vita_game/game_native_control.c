/* N7: one boundary record per 128 game iterations, no subtree clocks.
 * AB: 0=P9+lit, 1=semantic hierarchy/pipeline, 2=+CPU2 field, 3=+GE uploads.
 * Ordinary build: variant 3 is permanent; the same block counter remains. */
#include "game_native_control.h"
#include "claude_pool.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
static SceKernelSystemInfo previous_core_info;
static int previous_core_valid;
#endif
unsigned sho_game_native_variant=3,sho_game_ge_matrix_uploads_on=1;
#ifdef SHO_RW_RAM_READS_AB
unsigned sho_rw_memory_window_enabled;
#endif
uint64_t sho_game_field_calls,sho_game_lit_calls;
uint64_t sho_game_frame_calls,sho_game_pipeline_calls;
static uint64_t iteration,block_start,previous_clocks;
static unsigned lights;
static int previous_tid,previous_valid;
static unsigned active_lights(void){
 const uint32_t *head=psp_mem_read_ptr(0x089ee8f4u,4);if(!head)return 4;
 uint32_t light=*head;
 for(unsigned n=0;light&&n<64;n++){
  const uint8_t *p=psp_mem_read_ptr(light,0xef);if(!p)return 4;
  if(p[0xee])return 2;__builtin_memcpy(&light,p+0xe8,4);
 }
 return light?4:1;
}
void sho_game_native_iteration_begin(void){
 if(iteration%128==0){
  uint64_t clocks=0;int tid=0,valid=0;
  const uint64_t now=sho_pool_us();
#ifdef __vita__
  SceKernelThreadInfo info={.size=sizeof info};tid=sceKernelGetThreadId();
  valid=sceKernelGetThreadInfo(tid,&info)>=0;if(valid)clocks=info.runClocks;
  SceKernelSystemInfo core_info={.size=sizeof core_info};
  const int core_valid=sceKernelGetSystemInfo(&core_info)>=0;
  if(iteration&&core_valid&&previous_core_valid&&now>block_start){
   const int64_t idle0=(int64_t)(core_info.cpuInfo[0].idleClock-previous_core_info.cpuInfo[0].idleClock);
   const int64_t idle2=(int64_t)(core_info.cpuInfo[2].idleClock-previous_core_info.cpuInfo[2].idleClock);
   fprintf(stderr,"PERF GAME_NATIVE_CORE block=%llu variant=%u begin_us=%llu end_us=%llu cpu0_idle_raw=%lld cpu0_busy_estimate=%.3f cpu2_idle_raw=%lld cpu2_busy_estimate=%.3f calibrated=0\n",
    (unsigned long long)(iteration/128-1),sho_game_native_variant,(unsigned long long)block_start,(unsigned long long)now,
    (long long)idle0,100.*(1.-(double)idle0/(double)(now-block_start)),
    (long long)idle2,100.*(1.-(double)idle2/(double)(now-block_start)));
  }
  if(core_valid)previous_core_info=core_info;previous_core_valid=core_valid;
#endif
  const int delta_valid=valid&&previous_valid&&tid==previous_tid&&clocks>=previous_clocks;
  if(iteration)fprintf(stderr,"PERF GAME_NATIVE_BLOCK block=%llu variant=%u begin_us=%llu end_us=%llu iterations=128 light_states=%u field_calls=%llu lit_calls=%llu frame_sync_calls=%llu pipeline_calls=%llu caller_tid=%08X raw_run_clocks=%llu raw_clock_valid=%d raw_units=1 subtree_timers=0\n",
   (unsigned long long)(iteration/128-1),sho_game_native_variant,(unsigned long long)block_start,(unsigned long long)now,lights,
   (unsigned long long)sho_game_field_calls,(unsigned long long)sho_game_lit_calls,
   (unsigned long long)sho_game_frame_calls,(unsigned long long)sho_game_pipeline_calls,(unsigned)tid,
   (unsigned long long)(delta_valid?clocks-previous_clocks:0),delta_valid);
#ifdef SHO_GAME_NATIVE_AB
  sho_game_native_variant=(unsigned)(iteration/128%4);
#endif
#ifdef SHO_RW_RAM_READS_AB
  if(iteration)fprintf(stderr,"PERF RW_MEMORY_BLOCK block=%llu enabled=%u begin_us=%llu end_us=%llu iterations=128 light_states=%u field_calls=%llu lit_calls=%llu frame_sync_calls=%llu pipeline_calls=%llu raw_run_clocks=%llu raw_clock_valid=%d per_call_timers=0\n",
   (unsigned long long)(iteration/128-1),sho_rw_memory_window_enabled,
   (unsigned long long)block_start,(unsigned long long)now,lights,
   (unsigned long long)sho_game_field_calls,(unsigned long long)sho_game_lit_calls,
   (unsigned long long)sho_game_frame_calls,(unsigned long long)sho_game_pipeline_calls,
   (unsigned long long)(delta_valid?clocks-previous_clocks:0),delta_valid);
  sho_rw_memory_window_enabled=(unsigned)(iteration/128%2);
#endif
  sho_game_ge_matrix_uploads_on=sho_game_native_variant==3;
  block_start=now;lights=0;sho_game_field_calls=sho_game_lit_calls=0;
  sho_game_frame_calls=sho_game_pipeline_calls=0;
  previous_clocks=clocks;previous_tid=tid;previous_valid=valid;
 }
 lights|=active_lights();iteration++;
}
