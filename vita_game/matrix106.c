/* Palette branch106: preserve both products and live VFPU banks. */
#include "sho_funcs.h"
#include "vfpu_c.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
static uint64_t branches106[6],loads106[4],pairs106,fallback106;
void sho_matrix106_branch(unsigned kind){if(kind<6)branches106[kind]++;}
void sho_matrix106_batch(unsigned n){branches106[4]+=n;loads106[2]+=n;pairs106+=n;}
static int ram106(uint32_t a){a=(a&~15u)&PSP_ADDR_MASK;return a>=PSP_RAM_BASE&&a<=PSP_RAM_BASE+PSP_RAM_SIZE-64&&psp_mem_mapped_span(a)>=64;}
int sho_matrix106_load(unsigned bank,uint32_t addr){
 if(!sho_matrix104_on||bank<1||bank>3||!ram106(addr)){fallback106++;return 0;}
 uint32_t words[16];psp_mem_read_block(words,addr&~15u,64);
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[bank*4+c*32+i],&words[c*4+i],4);
 loads106[bank]++;return 1;
}
int sho_matrix106_pair(uint32_t dst,uint32_t left){
 if(!sho_matrix104_on||!ram106(dst)||!ram106(left)){fallback106++;return 0;}
 /* Bank2 and bank3 were loaded at their original places. Left load cannot
  * be hoisted over the pointer lookup or the preceding right-matrix load. */
 uint32_t words[16],out[16];psp_mem_read_block(words,left&~15u,64);
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[4+c*32+i],&words[c*4+i],4);
 psp_vidt(43,4);psp_vidt(39,4);
 sho_vmmul_c(32,12,40,4);
 sho_vmmul_c(40,0,36,4);
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(&out[c*4+i],&psp_cpu.v[8+c*32+i],4);
 psp_mem_write_block(dst&~15u,out,64);pairs106++;return 1;
}
void sho_matrix106_report(unsigned long long frame){
 fprintf(stderr,"PERF MATRIX106 frame=%llu enabled=%u entries=%llu identity_iterations=%llu external_iterations=%llu standard_branch=%llu flag4000_iterations=%llu other_iterations=%llu load_bank1=%llu load_bank2=%llu load_bank3=%llu native_pairs=%llu fallback=%llu ordered_two_products=1\n",
 frame,sho_matrix104_on,(unsigned long long)branches106[0],(unsigned long long)branches106[1],(unsigned long long)branches106[2],(unsigned long long)branches106[3],(unsigned long long)branches106[4],(unsigned long long)branches106[5],
 (unsigned long long)loads106[1],(unsigned long long)loads106[2],(unsigned long long)loads106[3],(unsigned long long)pairs106,(unsigned long long)fallback106);
 memset(branches106,0,sizeof branches106);memset(loads106,0,sizeof loads106);pairs106=fallback106=0;
}
