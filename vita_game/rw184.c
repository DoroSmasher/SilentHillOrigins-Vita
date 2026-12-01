/* Guest-token producer annotations. Original GU bytes/order remain intact.
 * The worker receives a value in its frozen record, never this mutable table.
 * Collisions, rewritten commands and unsupported inputs simply lose the hint. */
#include "rw184.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
static _Thread_local uint32_t source184;
static struct {uint32_t command,source,words[6];} hints184[4096];
static uint64_t noted184,claimed184,collision184,changed184;
uint32_t sho_rw184_enter(uint32_t source){uint32_t old=source184;source184=source;return old;}
void sho_rw184_leave(sho_rw184_scope *scope){source184=scope->previous;}
void sho_rw184_note(uint32_t address,const uint32_t words[6]){
 uint32_t command=(address+20)&PSP_ADDR_MASK;
 unsigned h=((command>>2)^(command>>14))&4095;
 /* Reusing an old command slot outside RW must not inherit its provenance. */
 if(hints184[h].command==command)hints184[h].source=0;
 if(!source184||words[0]!=0x120001ffu||words[3]!=0x10000000u||words[4]!=0x02000000u)return;
 unsigned prim=(words[5]>>16)&7,count=words[5]&65535;
 if((prim!=3&&prim!=4)||count<3||count>65532||(prim==3&&count%3))return;
 collision184+=hints184[h].source&&hints184[h].command!=command;
 hints184[h].command=command;hints184[h].source=source184;
 memcpy(hints184[h].words,words,24);noted184++;
}
uint32_t sho_rw184_claim(uint32_t command,unsigned primitive,unsigned count,uint32_t vtype,uint32_t vertex){
 command&=PSP_ADDR_MASK;unsigned h=((command>>2)^(command>>14))&4095;
 if(!hints184[h].source||hints184[h].command!=command||command<20||vtype!=0x1ffu)return 0;
 const uint32_t *w=hints184[h].words;
 uint32_t expected_vertex=((w[1]&0x1f0000u)<<8)|(w[2]&0xffffffu);
 if(w[5]!=(0x04000000u|((primitive&7u)<<16)|(count&65535))||
    (expected_vertex&PSP_ADDR_MASK)!=(vertex&PSP_ADDR_MASK))return 0;
 const void *p=psp_mem_read_ptr(command-20,24);
 if(!p||memcmp(p,w,24)){changed184++;return 0;}
 claimed184++;return hints184[h].source;
}
void sho_rw184_report(unsigned long long frame){
 fprintf(stderr,"PERF RW184_PRODUCER frame=%llu noted=%llu claimed=%llu collisions=%llu changed_commands=%llu original_GU_bytes=1 worker_table_reads=0\n",frame,
 (unsigned long long)noted184,(unsigned long long)claimed184,(unsigned long long)collision184,(unsigned long long)changed184);
 noted184=claimed184=collision184=changed184=0;
}
