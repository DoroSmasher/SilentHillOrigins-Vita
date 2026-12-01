/* N6 block selection only. No subtree timers, waits, worker drains or switches
 * inside a root. Existing WALL44/runclock windows provide the measurements. */
#include "particles_native_control.h"
#include "claude_pool.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif

uint32_t sho_particles_native_variant=2;
uint64_t sho_particles_field_calls,sho_particles_lit_calls;
static uint64_t iteration,block_start;
static unsigned light_states;
static uint64_t previous_run_clocks;
static int previous_tid,previous_counter_valid;

static int caller_run_clocks(uint64_t *raw,int *tid){
#ifdef __vita__
 SceKernelThreadInfo info={.size=sizeof info};
 *tid=sceKernelGetThreadId();
 if(sceKernelGetThreadInfo(*tid,&info)<0)return 0;
 *raw=info.runClocks;return 1;
#else
 *raw=0;*tid=0;return 0;
#endif
}

static unsigned active_light_state(void){
 const uint32_t *head=psp_mem_read_ptr(0x089ee8f4u,4);
 if(!head)return 4;
 uint32_t light=*head;
 for(unsigned count=0;light&&count<64;count++){
  const uint8_t *object=psp_mem_read_ptr(light,0xef);
  if(!object)return 4;
  if(object[0xee])return 2;
  __builtin_memcpy(&light,object+0xe8,4);
 }
 return light?4:1;
}

void sho_particles_iteration_begin(void){
 const uint64_t block=iteration/128;
 if(iteration%128==0){
  const uint64_t now=sho_pool_us();
  uint64_t run_clocks=0;int tid=0;
  const int valid=caller_run_clocks(&run_clocks,&tid);
  const int counter_valid=valid&&previous_counter_valid&&tid==previous_tid&&run_clocks>=previous_run_clocks;
  if(iteration)fprintf(stderr,"PERF PARTICLES_NATIVE_BLOCK block=%llu variant=%u begin_us=%llu end_us=%llu iterations=128 light_states=%u field_calls=%llu lit_calls=%llu caller_tid=%08X raw_run_clocks=%llu raw_clock_valid=%d raw_units=1 subtree_timers=0 sequence=game_iteration\n",
   (unsigned long long)(block-1),sho_particles_native_variant,
   (unsigned long long)block_start,(unsigned long long)now,light_states,
   (unsigned long long)sho_particles_field_calls,(unsigned long long)sho_particles_lit_calls,(unsigned)tid,
   (unsigned long long)(counter_valid?run_clocks-previous_run_clocks:0),counter_valid);
  sho_particles_native_variant=(uint32_t)(block%3);
  block_start=now;light_states=0;sho_particles_field_calls=sho_particles_lit_calls=0;
  previous_run_clocks=run_clocks;previous_tid=tid;previous_counter_valid=valid;
 }
 light_states|=active_light_state();
 iteration++;
}
