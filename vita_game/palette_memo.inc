/* Fable sk2 (2026-11-02): BuildSkinMatrixPalette (08951530) reuses its own
 * result when it is called again with byte-identical inputs.
 *
 * Census (desktop lockstep, Town Central zone 199, 900 frames): 18 calls a
 * frame, all in the context-local branch (hierarchy flags 0x4000 without 2),
 * 43 bones; 6 of the 18 are a second call for the same atomic in the same
 * frame with every input byte unchanged (two render passes of one skinned
 * atomic). The device spends 1.36 ms a frame in this function (fab25t bucket
 * 0x49); its palette pass is ~1.3 us a bone.
 *
 * In that branch the result depends only on: the context-local matrix
 * (*(context+0x68+slot*0x20)), the bind matrices (skin+0xc), the bone
 * matrices (hierarchy+8), the bone count, the output address (*08CF808C) and
 * the VFPU path state (prefixes; on the Vita the vfpu_c gates). Its side
 * effects: the n*64-byte palette at the output, VFPU matrices 0..3, the
 * consumed prefixes and v0 = 1 (the callees 08950E10/0DF8/0F34/0CD4 are
 * getters). An atomic that showed a repeat (same local matrix as its previous
 * call) keeps a copy of those inputs and effects; a later call whose inputs
 * compare equal byte for byte gets the effects written back instead of the
 * computation. Anything else, a different branch, more than 64 bones, an
 * output overlapping an input or an unmapped span runs the original.
 * Proof: SHO_PALETTE_MEMO_SHADOW (tests/palette_memo_shadow_lockstep.py) runs
 * the original on every would-be hit and compares all effects. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#define PM_SLOTS 32u
#define PM_MAX_BONES 64u
typedef struct {
 uint32_t atomic,hier,flags,n,bones,bind,local,out,path;
 uint32_t prefixes[3];
 int want,valid;unsigned misses,cooldown;
 float last_local[16];
 uint8_t *inputs;           /* local 64 | bind n*64 | bones n*64 */
 uint8_t *output;           /* n*64 */
 float banks[64];           /* VFPU matrices 0..3 after the call */
 uint32_t ctrl_after[3];
} pm_entry;
static pm_entry pm_table[PM_SLOTS];
static unsigned long long pm_stats[7];   /* calls, eligible, hits, snapshots, shadow checks, shadow mismatches, nested/changed */
static unsigned pm_depth;static int pm_spoil;
static struct {pm_entry *e;int snapshot,check;float v_in[128];uint32_t ctrl_in[16],cc_in,f_in[32],fcr_in;} pm_now;
static inline uint32_t pm_word(uint32_t a){const uint32_t *p=(const uint32_t*)psp_mem_read_ptr(a,4);return p?*p:0u;}
static inline unsigned pm_bank(unsigned k){return (k>>4)*32u+(k&15u);}   /* k-th float of matrices 0..3 */
static inline uint32_t pm_path(void){
#ifdef SHO_VFPU_C_H
 return 1u|(sho_vfpu_c_on?2u:0u)|(sho_vfpu_c_dot_ok?4u:0u)|(sho_matrix104_on?8u:0u);
#else
 return 1u;
#endif
}
static int pm_apart(uint32_t a,uint32_t an,uint32_t b,uint32_t bn){a&=PSP_ADDR_MASK;b&=PSP_ADDR_MASK;return (uint64_t)a+an<=b||(uint64_t)b+bn<=a;}
static void pm_report(void){
 fprintf(stderr,"PERF PALETTE_MEMO calls=%llu eligible=%llu hits=%llu snapshots=%llu shadow_checks=%llu shadow_mismatches=%llu nested_or_changed=%llu\n",
  pm_stats[0],pm_stats[1],pm_stats[2],pm_stats[3],pm_stats[4],pm_stats[5],pm_stats[6]);
}
/* Returns 1 when the call's effects were written from the memo. */
static int pm_enter(void){
 static int reported;if(!reported){reported=1;atexit(pm_report);}
 /* A call during a call (a guest thread switch at a probe): neither memo. */
 if(pm_depth){pm_depth++;pm_spoil=1;pm_stats[6]++;return 0;}
 pm_depth=1;
 pm_now.e=NULL;pm_now.snapshot=pm_now.check=0;
 if(!(++pm_stats[0]&8191u))pm_report();
 const uint32_t atomic=r_a0,context=r_a1;
 const uint32_t hier=pm_word(atomic+pm_word(0x08cf8084u));
 if(!hier)return 0;
 const uint32_t flags=pm_word(hier);
 if((flags&2u)||!(flags&0x4000u))return 0;
 const uint32_t n=pm_word(hier+4);
 if(!n||n>PM_MAX_BONES)return 0;
 const uint8_t *slotp=(const uint8_t*)psp_mem_read_ptr(context+0x1e,2);if(!slotp)return 0;
 const uint32_t slot=(uint32_t)slotp[0]|(uint32_t)slotp[1]<<8;
 const uint32_t local=pm_word(context+0x68+slot*0x20u),bones=pm_word(hier+8);
 const uint32_t bind=pm_word(pm_word(pm_word(atomic+0x18)+pm_word(0x08cf8088u))+0xc),out=pm_word(0x08cf808cu);
 const uint32_t bytes=n*64u;
 const uint8_t *lp=psp_mem_read_ptr(local,64),*bp=psp_mem_read_ptr(bind,bytes),*mp=psp_mem_read_ptr(bones,bytes);
 if(!lp||!bp||!mp||!psp_mem_read_ptr(out,bytes))return 0;
 if(!pm_apart(out,bytes,local,64)||!pm_apart(out,bytes,bind,bytes)||!pm_apart(out,bytes,bones,bytes)||
    !pm_apart(out,bytes,hier,12)||!pm_apart(out,bytes,context+0x1e,2)||!pm_apart(out,bytes,context+0x68+slot*0x20u,4))return 0;
 pm_stats[1]++;
 pm_entry *e=NULL,*free_slot=NULL;
 for(unsigned i=0;i<PM_SLOTS;i++){if(pm_table[i].atomic==atomic){e=&pm_table[i];break;}if(!pm_table[i].atomic&&!free_slot)free_slot=&pm_table[i];}
 if(!e){if(!free_slot)return 0;e=free_slot;memset(e,0,sizeof *e);e->atomic=atomic;e->misses=0;}
 const uint32_t path=pm_path(),*pf=psp_cpu.vfpu_ctrl;
 const int same_keys=e->valid&&e->hier==hier&&e->flags==flags&&e->n==n&&e->bones==bones&&e->bind==bind&&
  e->local==local&&e->out==out&&e->path==path&&e->prefixes[0]==pf[0]&&e->prefixes[1]==pf[1]&&e->prefixes[2]==pf[2];
 if(same_keys&&!memcmp(e->inputs,lp,64)&&!memcmp(e->inputs+64,mp,bytes)&&!memcmp(e->inputs+64+bytes,bp,bytes)){
  pm_stats[2]++;e->misses=0;e->cooldown=0;
#ifdef SHO_PALETTE_MEMO_SHADOW
  pm_now.e=e;pm_now.check=1;memcpy(pm_now.v_in,psp_cpu.v,sizeof pm_now.v_in);memcpy(pm_now.ctrl_in,psp_cpu.vfpu_ctrl,sizeof pm_now.ctrl_in);
  pm_now.cc_in=psp_cpu.vfpu_cc;memcpy(pm_now.f_in,psp_cpu.f,sizeof pm_now.f_in);pm_now.fcr_in=psp_cpu.fcr31;
  return 0;   /* the original runs; pm_leave compares every effect */
#else
  if(psp_mem_write_block(out,e->output,bytes)){e->valid=0;return 0;}
  for(unsigned k=0;k<64;k++)psp_cpu.v[pm_bank(k)]=e->banks[k];
  psp_cpu.vfpu_ctrl[0]=e->ctrl_after[0];psp_cpu.vfpu_ctrl[1]=e->ctrl_after[1];psp_cpu.vfpu_ctrl[2]=e->ctrl_after[2];
  r_v0=1;pm_depth=0;
  return 1;
#endif
 }
 /* A miss. A repeat of the previous local matrix marks an atomic that may
  * be drawn more than once with the same pose: keep a copy from now on. Two
  * copies in a row that were never used (an atomic drawn once a frame) stop
  * the copies for 64 calls of that atomic. */
 if(e->cooldown)e->cooldown--;
 else if(!memcmp(e->last_local,lp,64))e->want=1;
 memcpy(e->last_local,lp,64);
 if(e->valid&&++e->misses>=2u){e->want=0;e->misses=0;e->cooldown=64;}
 e->valid=0;
 if(e->want){
  if(!e->inputs){e->inputs=malloc(64u+2u*PM_MAX_BONES*64u);e->output=malloc(PM_MAX_BONES*64u);}
  if(e->inputs&&e->output){
   memcpy(e->inputs,lp,64);memcpy(e->inputs+64,mp,bytes);memcpy(e->inputs+64+bytes,bp,bytes);
   e->hier=hier;e->flags=flags;e->n=n;e->bones=bones;e->bind=bind;e->local=local;e->out=out;e->path=path;
   e->prefixes[0]=pf[0];e->prefixes[1]=pf[1];e->prefixes[2]=pf[2];
   pm_now.e=e;pm_now.snapshot=1;
  }
 }
 return 0;
}
static void pm_leave(void){
 if(!pm_depth||--pm_depth)return;
 pm_entry *e=pm_now.e;
 if(pm_spoil){pm_spoil=0;if(e)e->valid=0;pm_now.e=NULL;return;}
 if(!e)return;
 const uint32_t bytes=e->n*64u;const uint8_t *op=psp_mem_read_ptr(e->out,bytes);
 if(pm_now.check){
  /* Shadow: the original just ran; every effect must equal the memo. */
  int bad=r_v0!=1u||!op||memcmp(op,e->output,bytes);
  for(unsigned k=0;k<64;k++)bad|=memcmp(&psp_cpu.v[pm_bank(k)],&e->banks[k],4)!=0;
  for(unsigned i=0;i<128;i++)if((i&31u)>=16u)bad|=memcmp(&psp_cpu.v[i],&pm_now.v_in[i],4)!=0;
  for(unsigned i=0;i<3;i++)bad|=psp_cpu.vfpu_ctrl[i]!=e->ctrl_after[i];
  for(unsigned i=3;i<16;i++)bad|=psp_cpu.vfpu_ctrl[i]!=pm_now.ctrl_in[i];
  bad|=psp_cpu.vfpu_cc!=pm_now.cc_in||memcmp(psp_cpu.f,pm_now.f_in,sizeof pm_now.f_in)||psp_cpu.fcr31!=pm_now.fcr_in;
  pm_stats[4]++;
  if(bad&&pm_stats[5]++<8)fprintf(stderr,"PALETTE_MEMO SHADOW_MISMATCH atomic=%08X n=%u\n",(unsigned)e->atomic,(unsigned)e->n);
  pm_now.e=NULL;return;
 }
 if(pm_now.snapshot&&op){
  memcpy(e->output,op,bytes);
  for(unsigned k=0;k<64;k++)e->banks[k]=psp_cpu.v[pm_bank(k)];
  e->ctrl_after[0]=psp_cpu.vfpu_ctrl[0];e->ctrl_after[1]=psp_cpu.vfpu_ctrl[1];e->ctrl_after[2]=psp_cpu.vfpu_ctrl[2];
  /* The inputs must still be the ones copied at entry. */
  const uint8_t *lp=psp_mem_read_ptr(e->local,64),*mp=psp_mem_read_ptr(e->bones,bytes),*bp=psp_mem_read_ptr(e->bind,bytes);
  e->valid=r_v0==1u&&lp&&mp&&bp&&!memcmp(e->inputs,lp,64)&&!memcmp(e->inputs+64,mp,bytes)&&!memcmp(e->inputs+64+bytes,bp,bytes)&&
   pm_word(e->hier)==e->flags&&pm_word(e->hier+4)==e->n&&pm_word(e->hier+8)==e->bones;
  if(!e->valid)pm_stats[6]++;
  pm_stats[3]++;
 }
 pm_now.e=NULL;
}
