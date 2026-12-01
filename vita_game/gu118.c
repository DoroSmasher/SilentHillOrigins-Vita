/* Native GU producer blocks. No early draw, deferred RAM, or new GE state. */
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include "rw184.h"
extern int sho_mem_write_ok;
extern unsigned sho_matrix104_on;
static uint64_t bones118,draws118,fallback118;
#define GU118 0x08d8ba38u
static int ram118(uint32_t a,unsigned n){
 uint32_t p=a&PSP_ADDR_MASK;
 return !(a&3u)&&p>=PSP_RAM_BASE&&p<=PSP_RAM_BASE+PSP_RAM_SIZE-n&&psp_mem_mapped_span(a)>=n;
}
static int overlap118(uint32_t a,unsigned n,uint32_t b,unsigned m){
 a&=PSP_ADDR_MASK;b&=PSP_ADDR_MASK;
 return (uint64_t)a+n>b&&(uint64_t)b+m>a;
}
int sho_gu118_bone(void){
 if(!sho_matrix104_on||!sho_mem_write_ok||!ram118(r_a1,60)){fallback118++;return 0;}
 uint32_t dst=psp_read32(GU118+68),src=r_a1;
 if(!ram118(dst,56)||overlap118(dst,56,src,60)||overlap118(dst,56,GU118,160)){
  fallback118++;return 0;
 }
 uint32_t matrix[15],packet[14];
 psp_mem_read_block(matrix,src,60);
 packet[0]=0xff000000u;packet[1]=0x2a000000u|(r_a0*12u);
 for(unsigned c=0;c<4;c++)for(unsigned row=0;row<3;row++)
  packet[2+c*3+row]=0x2b000000u|(matrix[c*4+row]>>8);
 /* Publish bytes before the producer cursor, just as the original does.
  * The write gate excludes observers, barriers and armed write watches.
  * One tracked block invalidates every touched granule conservatively. */
 psp_mem_write_block(dst,packet,sizeof packet);
 r_a0=packet[13];r_a1=dst+56;r_a2=GU118;r_a3=dst;r_t0=0x2b000000u;
 psp_write32(GU118+68,r_a1);bones118++;return 1;
}
int sho_gu118_draw(void){
 if(!sho_matrix104_on||!sho_mem_write_ok){fallback118++;return 0;}
 uint32_t dst=psp_read32(GU118+68);
 if(!ram118(dst,24)||overlap118(dst,24,GU118,160)){
  fallback118++;return 0;
 }
 uint32_t primitive=r_a0,index=r_a3,vertex=r_t0;
 uint32_t packet[6]={0x12000000u|(r_a1&0xffffffu),
  0x10000000u|(((vertex>>24)&31u)<<16),0x01000000u|(vertex&0xffffffu),
  0x10000000u|(((index>>24)&31u)<<16),0x02000000u|(index&0xffffffu),
  0x04000000u|((primitive&7u)<<16)|(r_a2&0xffffu)};
 psp_mem_write_block(dst,packet,sizeof packet);
 sho_rw184_note(dst,packet);
 r_sp-=16;r_t1=primitive;r_a0=GU118;r_a1=dst+24;r_a3=packet[5];
 r_v0=packet[1];r_t0=(index>>24)&31u;r_t2=dst;r_t3=packet[3];
 psp_write32(GU118+68,r_a1);draws118++;return 1;
}
void sho_gu118_report(unsigned long long frame){
 fprintf(stderr,"PERF GU118 frame=%llu bones=%llu draws=%llu fallback=%llu bulk_producer=1 direct_GXM=0\n",
 frame,(unsigned long long)bones118,(unsigned long long)draws118,(unsigned long long)fallback118);
 bones118=draws118=fallback118=0;
}
