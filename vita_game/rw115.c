/* Native replay of the game's ordered 28-byte render records. This replaces
 * the guest traversal, NOT material callbacks, GU state or GE raster semantics.
 * Keep live rereads: a callback may change the owner, flags or list length. */
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <stdio.h>
extern unsigned sho_matrix104_on,sho_probe_budget;
extern volatile uint32_t sho_prof_fn;
void sho_probe_slow(uint32_t);
static uint64_t calls115,records115,callbacks115,draws115;
static void probe115(uint32_t pc){if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(pc);}
static void matrix115(uint32_t ret,uint32_t pc){
 r_ra=ret;psp_cpu.pc=pc;psp_func_0898A3F4();sho_prof_fn=0x08965D24u;
}
int sho_rw115_try(void){
 if(!sho_matrix104_on)return 0;
 uint32_t sp=(r_sp-112)&PSP_ADDR_MASK;
 if(sp<PSP_RAM_BASE||sp>PSP_RAM_BASE+PSP_RAM_SIZE-112||psp_mem_mapped_span(sp)<112)return 0;
 calls115++;sho_prof_fn=0x08965D24u;probe115(0x08965D24u);
 r_sp-=112;psp_write32(r_sp+92,r_s5);r_s5=0x08d00000;
 r_a1=psp_read32(r_s5-32100);psp_write32(r_sp+76,r_s1);
 psp_write32(r_sp+88,r_s4);r_s4=0;r_s1=0x08d80000;
 psp_write32(r_sp+80,r_s2);psp_write32(r_sp+84,r_s3);r_s2=0;r_s3=1;r_s1-=20208;
 r_a1=r_s4<r_a1;psp_write_f32(r_sp+64,psp_cpu.f[20]);psp_write_f32(r_sp+68,psp_cpu.f[22]);
 psp_write32(r_sp+72,r_s0);psp_write32(r_sp+96,r_s6);psp_write32(r_sp+100,r_ra);r_s0=r_a0;
 if(!r_a1)goto done;
 r_a0=0x3f800000;psp_cpu.f[22]=psp_bits_to_f32(0);psp_cpu.f[20]=psp_bits_to_f32(r_a0);r_s6=0x40000000;
 for(;;){
  records115++;r_a0=psp_read32(r_s1);
  if(r_a0!=r_s2){
 owner_again:
   if(!r_s2){
    r_s2=r_a0;r_a0=psp_read32(r_s2)&15;
    if(!r_a0){
     for(unsigned i=0;i<16;i++)psp_write_f32(r_sp+4*i,psp_cpu.f[(i%5)==0?20:22]);
     r_a0=2;r_a1=r_sp;matrix115(0x08965dfc,0x08965df8);
    }
   }else r_s2+=80;
   r_a0=r_s2;r_a1=r_s1;
   {uint32_t target=r_s0;r_ra=0x08965e14;psp_cpu.pc=0x08965e10;
    callbacks115++;psp_dispatch(target);sho_prof_fn=0x08965D24u;}
   r_a0=psp_read32(r_s2)&15;r_a1=(int32_t)r_a0<2;r_s3=r_v0;
   if(r_a1){
    if((int32_t)r_a0>0){r_a1=r_s2+16;r_a0=2;matrix115(0x08965e3c,0x08965e38);}
   }else{
    r_a1=(int32_t)r_a0<3;r_a0=(int32_t)r_a0<4;
   }
   r_a0=psp_read32(r_s1);
   if(r_a0!=r_s2){probe115(0x08965d94);goto owner_again;}
  }
  r_a0=psp_read32(r_s1+8);r_a1=r_a0&r_s6;
  if(!r_a1&&r_s3){
   r_a1=psp_read32(r_s1+12);r_a2=psp_read32(r_s1+16);r_a3=psp_read32(r_s1+20);
   r_ra=0x08965ea0;psp_cpu.pc=0x08965e9c;r_t0=psp_read32(r_s1+24);
   draws115++;psp_func_08982E6C();sho_prof_fn=0x08965D24u;
  }
  r_a0=psp_read32(r_s5-32100);r_s4++;r_a0=r_s4<r_a0;r_s1+=28;
  if(!r_a0)break;
  probe115(0x08965d88);
 }
 done:
 psp_cpu.f[20]=psp_read_f32(r_sp+64);psp_cpu.f[22]=psp_read_f32(r_sp+68);
 r_s0=psp_read32(r_sp+72);r_s1=psp_read32(r_sp+76);r_s2=psp_read32(r_sp+80);
 r_s3=psp_read32(r_sp+84);r_s4=psp_read32(r_sp+88);r_s5=psp_read32(r_sp+92);
 r_s6=psp_read32(r_sp+96);r_ra=psp_read32(r_sp+100);r_sp+=112;return 1;
}
void sho_rw115_report(unsigned long long frame){
 fprintf(stderr,"PERF RW115 frame=%llu enabled=%u calls=%llu records=%llu callbacks=%llu draws=%llu native_record_walk=1 direct_GXM=0\n",frame,sho_matrix104_on,
  (unsigned long long)calls115,(unsigned long long)records115,(unsigned long long)callbacks115,(unsigned long long)draws115);
 calls115=records115=callbacks115=draws115=0;
}
