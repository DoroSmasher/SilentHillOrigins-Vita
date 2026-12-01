#include "local85.h"
#include <psprecomp/os.h>
#include <stdio.h>

/* Both paths execute the same game; switch only the implementation selected
 * at a body entry. In-flight invocations retain their selected implementation.
 * Counters are accessed under the existing serialized guest token. */
uint32_t sho_local85_mode,sho_local85_save_calls,sho_local85_load_calls;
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
 sho_local85_save_calls=sho_local85_load_calls=0;
 if(activity){
  active_frames+=delta;
  if(active_frames>=32){active_frames=0;sho_local85_mode^=1;
   fprintf(stderr,"LOCAL85 SWITCH frame=%llu mode=%u next=%s in_flight_calls_keep_mode=1\n",
    (unsigned long long)frame,sho_local85_mode,sho_local85_mode?"explicit-helper-ABI":"original-GPR");
  }
 }
}
