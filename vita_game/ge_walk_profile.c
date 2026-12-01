/* Desktop-only histogram; the serialized guest token owns every update. */
#include "ge_walk_profile.h"
#include "ge_walk_types.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static unsigned stage;
static uint64_t counts[5][256],frames[5],bursts[5],burst_words[5],longest[5];
void ge_walk_profile_stage(unsigned s){stage=s<5?s:4;}
void ge_walk_profile_frame(void){frames[stage]++;}
void ge_walk_profile_word(unsigned cmd){counts[stage][cmd]++;}
void ge_walk_profile_burst(unsigned n){bursts[stage]++;burst_words[stage]+=n;if(n>longest[stage])longest[stage]=n;}
static void report(void){
 for(unsigned s=0;s<5;s++){
  fprintf(stderr,"GE_WALK_STAGE stage=%u frames=%llu bursts=%llu burst_words=%llu longest=%llu\n",s,
   (unsigned long long)frames[s],(unsigned long long)bursts[s],(unsigned long long)burst_words[s],(unsigned long long)longest[s]);
  for(unsigned op=0;op<256;op++)if(counts[s][op])fprintf(stderr,"GE_WALK_OPCODE stage=%u opcode=%02X name=%s kind=%s fast=%u count=%llu\n",
   s,op,walk_names[op]?walk_names[op]:"unknown",walk_kinds[op]?walk_kinds[op]:"unknown",walk_fast[op],(unsigned long long)counts[s][op]);
 }
}
void ge_walk_profile_init(void){atexit(report);}
