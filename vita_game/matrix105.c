#include "sho_funcs.h"
/* Native matrix chains, preserving guest VFPU/register and RAM results. */
#include "vfpu_c.h"
#ifdef __ARM_NEON
#define SHO_MATRIX_ARITHMETIC static inline __attribute__((always_inline))
#include "mmul148.h"
#undef SHO_MATRIX_ARITHMETIC
#endif
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include "matrix_native.h"
extern unsigned sho_probe_budget;
extern volatile uint32_t sho_prof_fn;
void sho_probe_slow(uint32_t);
void sho_matrix105_reference(void);
static uint64_t products105, functions105, fallback105;
static int ram105(uint32_t a){
 a=(a&~15u)&PSP_ADDR_MASK;
 return a>=PSP_RAM_BASE && a<=PSP_RAM_BASE+PSP_RAM_SIZE-64u && psp_mem_mapped_span(a)>=64u;
}
static int matrix_ram_address(uint32_t address){
 address=(address&~15u)&PSP_ADDR_MASK;
 return address>=PSP_RAM_BASE&&address<=PSP_RAM_BASE+PSP_RAM_SIZE-64u;
}
int sho_matrix105_product(uint32_t dst,uint32_t left,uint32_t right,int flags){
 if(!sho_matrix104_on || !ram105(dst)||!ram105(left)||!ram105(right)){fallback105++;return 0;}
 if(!flags&&sho_vfpu_c_on&&sho_vfpu_c_dot_ok&&sho_vc_plain()){
  /* Snapshot both source spans before the single output commit: aliases keep
   * the same load-before-store contract as the original quad sequence. */
  const float *lp=psp_mem_read_ptr(left&~15u,64),*rp=psp_mem_read_ptr(right&~15u,64);
  float l[16],r[16],out[16];
  if(lp&&rp){
   memcpy(l,lp,64);memcpy(r,rp,64);matrix_identity_column(l);matrix_identity_column(r);
   if(matrix_product_rows(l,r,out)){
    matrix_store_bank(1,l);matrix_store_bank(2,r);matrix_store_bank(0,out);
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS]=psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT]=0xe4u;
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD]=0;
    psp_mem_write_block(dst&~15u,out,64);sho_vfpu_c_fast++;products105++;return 1;
   }
  }
 }
 /* Quad instructions align each 16-byte access down. Snapshot both sources
  * before modifying registers or writing output, including overlapping RAM. */
 uint32_t l[16],r[16],o[16];
 psp_mem_read_block(l,left&~15u,64);psp_mem_read_block(r,right&~15u,64);
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++){
  memcpy(&psp_cpu.v[4+c*32+i],&l[c*4+i],4);
  memcpy(&psp_cpu.v[8+c*32+i],&r[c*4+i],4);
 }
 if(flags){r_a1=psp_mfv(100);r_a2=psp_mfv(104);}
 psp_vidt(39,4);psp_vidt(43,4);
 sho_vmmul_c(32,4,40,4);
 if(flags){r_a1=r_a2&r_a1;psp_mtv(96,r_a1);}
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(&o[c*4+i],&psp_cpu.v[c*32+i],4);
 /* The block API retains access barriers and range write generations. */
 psp_mem_write_block(dst&~15u,o,64);
 products105++;return 1;
}
/* Claude 148: 08991D30 on NEON (mmul148.h). Left (a1) is bank 1, right (a2)
 * bank 2; a1/a2 take word 3 of each before vidt (mfv v100/v104: single
 * registers, row 3 of column 0 = v[bank*4+3], the RwMatrix flags); D = L' x R'
 * goes to bank 0 with its word 3 replaced by a1&a2 (mtv v96 = v[3]), and to a0.
 * (c48 took word 12, pos.x: arms and lights broke on the device.)
 * Returns 0 with nothing written; the caller then runs the original path. */
uint64_t sho_mm148_stats[4];
static uint64_t native148;
#ifdef __ARM_NEON
static int native148_1D30(uint32_t dst,uint32_t left,uint32_t right){
 if(!sho_vfpu_c_on||!sho_vfpu_c_dot_ok||!sho_vc_plain())return 0;
 const float *lp=psp_mem_read_ptr(left&~15u,64),*rp=psp_mem_read_ptr(right&~15u,64);
 float *dp=psp_mem_ptr(dst&~15u,64);
 if(!lp||!rp||!dp)return 0;
 uint32_t a1,a2;memcpy(&a1,lp+3,4);memcpy(&a2,rp+3,4);
 const m148 L=m148_idt(m148_load(lp)),R=m148_idt(m148_load(rp));
 uint32x4_t bad=vorrq_u32(m148_odd(&L),m148_odd(&R));
 m148 D=m148_mul(&L,&R,&bad);
 if(m148_any(bad)){sho_mm148_stats[1]++;return 0;}
 if(__builtin_expect(m148_sample(),0)&&!m148_check(&L,&R,&D))return 0;
 a1&=a2;
 D.r[0]=vreinterpretq_f32_u32(vsetq_lane_u32(a1,vreinterpretq_u32_f32(D.r[0]),3));
 m148_store_bank(psp_cpu.v,1,&L);m148_store_bank(psp_cpu.v,2,&R);m148_store_bank(psp_cpu.v,0,&D);
 m148_store(dp,&D);psp_mem_mark_write(dst&~15u,64);
 r_a1=a1;r_a2=a2;m148_prefixes();sho_vfpu_c_fast++;native148++;
 return 1;
}
#else
static int native148_1D30(uint32_t dst,uint32_t left,uint32_t right){(void)dst;(void)left;(void)right;return 0;}
#endif
#if defined(SHO_FN82_BUILD) && !defined(SHO_FN82_COARSE)
/* Claude 86 (diagnostic): time the whole native entry in slot 63. */
#include "fn82.h"
static void body86_08991D30(void);
void psp_func_08991D30(void){SHO82_CALL(63,0x08991D30u,body86_08991D30());}
static void body86_08991D30(void){
#else
void psp_func_08991D30(void){
#endif
 uint32_t dst=r_a0;
#ifdef SHO_MATRIX_SEMANTIC
 /* P83: RwMatrixMultiply as C: dst = left x right (row vectors, the fourth
  * column taken as 0,0,0,1), flags word = left & right; returns dst. No VFPU
  * bank, prefix or temporary register is an output of this function. */
 {
  const float *lp=psp_mem_read_ptr(r_a1&~15u,64),*rp=psp_mem_read_ptr(r_a2&~15u,64);
  float *dp=psp_mem_ptr(dst&~15u,64);
  if(lp&&rp&&dp){
   float l[16],r[16],o[16];memcpy(l,lp,64);memcpy(r,rp,64);
   uint32_t lf,rf;memcpy(&lf,l+3,4);memcpy(&rf,r+3,4);
   for(unsigned i=0;i<4;i++){
    const float a=l[i*4],b=l[i*4+1],c=l[i*4+2],w=i==3?1.0f:0.0f;
    for(unsigned j=0;j<3;j++)o[i*4+j]=a*r[j]+b*r[4+j]+c*r[8+j]+w*r[12+j];
    o[i*4+3]=w;
   }
   const uint32_t f=lf&rf;memcpy(o+3,&f,4);
   memcpy(dp,o,64);psp_mem_mark_write(dst&~15u,64);
   r_v0=dst;functions105++;return;
  }
 }
#endif
 /* Only metadata is checked before the entry probe; a failing guard executes
  * the unmodified reference and its own entry exactly once. */
 /* The native span acquisition below validates mapping once. Avoid three
  * separate mapped-span walks before those same acquisitions. The generic
  * fallback retains its complete mapping checks. */
 if(!sho_matrix104_on||!matrix_ram_address(dst)||!matrix_ram_address(r_a1)||!matrix_ram_address(r_a2)){
  fallback105++;sho_matrix105_reference();return;
 }
 sho_prof_fn=0x08991D30u;
 if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(0x08991D30u);
 dst=r_a0;
 if(!native148_1D30(dst,r_a1,r_a2)&&!sho_matrix105_product(dst,r_a1,r_a2,1)){sho_matrix105_reference();return;}
 r_v0=dst;functions105++;
}
void sho_matrix105_report(unsigned long long frame){
 fprintf(stderr,"PERF MATRIX105 frame=%llu enabled=%u products=%llu functions=%llu fallback=%llu bulk_RAM_only=1 original_C4_math=1 register_state_retained=1 neon148_1D30=%llu neon148=%llu/%llu/%llu/%llu\n",
 frame,sho_matrix104_on,(unsigned long long)products105,(unsigned long long)functions105,(unsigned long long)fallback105,
 (unsigned long long)native148,(unsigned long long)sho_mm148_stats[0],(unsigned long long)sho_mm148_stats[1],(unsigned long long)sho_mm148_stats[2],(unsigned long long)sho_mm148_stats[3]);
 native148=0;memset(sho_mm148_stats,0,sizeof sho_mm148_stats);
 products105=functions105=fallback105=0;
}
