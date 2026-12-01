#include "local86.h"
#include <psprecomp/os.h>
#include <stdio.h>

/* Both paths execute the same game; switch only the implementation selected
 * at a body entry. In-flight invocations retain their selected implementation.
 * Counters are accessed under the existing serialized guest token. */
/* 00.91: A/B finished; prepared-retry90 (mode 1) is the working path. */
uint32_t sho_local85_mode=1,sho_local85_save_calls,sho_local85_load_calls;
uint32_t sho_local88_game_mode=1;
uint32_t sho_local86_reasons[9];
static uint32_t entered[2],finished[2];
static uint64_t elapsed[2],previous_frame,active_frames;
uint64_t sho_local85_enter(unsigned mode){
 entered[mode]++;return psp_os_mono_ns();
}
void sho_local85_leave(unsigned mode,uint64_t start){
 elapsed[mode]+=psp_os_mono_ns()-start;finished[mode]++;
}
void sho_local85_report(uint64_t frame){
 uint64_t delta=frame>=previous_frame?frame-previous_frame:0;previous_frame=frame;
 unsigned activity=entered[0]+entered[1]+finished[0]+finished[1];
 fprintf(stderr,"PERF LOCAL85 frame=%llu mode=%u ref_enter=%u new_enter=%u ref_exit=%u new_exit=%u ref_inclusive_ms=%.3f new_inclusive_ms=%.3f saves=%u loads=%u mixed=%u function_wall_includes_wait=1 block_frames=32\n",
  (unsigned long long)frame,sho_local85_mode,entered[0],entered[1],finished[0],finished[1],
  elapsed[0]/1e6,elapsed[1]/1e6,sho_local85_save_calls,sho_local85_load_calls,
  (entered[0]||finished[0])&&(entered[1]||finished[1]));
 entered[0]=entered[1]=finished[0]=finished[1]=0;elapsed[0]=elapsed[1]=0;
 fprintf(stderr,"PERF LOCAL86 frame=%llu read=%u write=%u vector=%u call=%u probe=%u exit=%u blocked_flags=%u module_border=%u outside=%u total=%u\n",
  (unsigned long long)frame,sho_local86_reasons[0],sho_local86_reasons[1],sho_local86_reasons[2],sho_local86_reasons[3],sho_local86_reasons[4],sho_local86_reasons[5],sho_local86_reasons[6],sho_local86_reasons[7],sho_local86_reasons[8],sho_local85_save_calls);
 for(unsigned i=0;i<9;i++)sho_local86_reasons[i]=0;
 sho_local85_save_calls=sho_local85_load_calls=0;
 if(activity){
  active_frames+=delta;
  if(0&&active_frames>=32){active_frames=0;sho_local85_mode^=1;
   fprintf(stderr,"LOCAL85 SWITCH frame=%llu mode=%u next=%s in_flight_calls_keep_mode=1\n",
    (unsigned long long)frame,sho_local85_mode,sho_local85_mode?"prepared-retry90":"generic-retry90");
  }
 }
}

void sho_local86_reject(uint32_t address,unsigned bytes,int write,uint32_t base,uint32_t size){
 uint32_t a=address&0x3fffffffu;
 extern int sho_mem_read_ok,sho_mem_write_ok;
 unsigned reason=!(write?sho_mem_write_ok:sho_mem_read_ok)?6:
  (size&&(uint64_t)a+bytes>base&&(uint64_t)a<(uint64_t)base+size)?7:8;
 sho_local86_reasons[reason]++;
}
