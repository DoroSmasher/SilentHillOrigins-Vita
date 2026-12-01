/* Stage one of early static submission: replace the guest software clip/index
 * loop, not the ordered GE state stream. Use the game's short GU emitter so
 * pending matrices, materials, targets and stall updates retain their order.
 * Only byte-verified immutable IntroRoad float36 arrays are eligible. */
#include <psprecomp/recomp_rt.h>
#include <stdio.h>
#include "early101.h"
extern void psp_func_0896FCF4(void);
extern void psp_func_08982E6C(void);
extern void psp_func_0896FF88(void);
extern void psp_func_0896FA30(void);
static uint64_t calls,accepted,vertices,format_reject,flags_reject,planes_reject,asset_reject;
static uint64_t frame_stats[4]; /* calls, accepted, vertices, dirty-plane refusal */
static uint64_t flag_record,flag_replay,flag_suppress,recorded,immediate,record_bounds;
static uint64_t plane_refresh103;
static int ranges_overlap(uint32_t a,uint32_t as,uint32_t b,uint32_t bs){
 a&=PSP_ADDR_MASK;b&=PSP_ADDR_MASK;
 return (uint64_t)a<(uint64_t)b+bs&&(uint64_t)b<(uint64_t)a+as;
}
void sho_early101_frame_stats(uint64_t values[4]){
 for(unsigned i=0;i<4;i++){values[i]=frame_stats[i];frame_stats[i]=0;}
}

int sho_early101_try(void){
 unsigned primitive=psp_cpu.r[4],type=psp_cpu.r[5],count=psp_cpu.r[6];uint32_t address=psp_cpu.r[7];
 calls++;frame_stats[0]++;
 uint32_t flags=psp_read32(0x08cf8298u);
 flag_record+=!!(flags&0x40);flag_replay+=!!(flags&0x80);flag_suppress+=!!(flags&0x100);
 /* The original replay loop already consumes our ordinary 28-byte GU draw
  * records. Keep it: it uses current ordered GE state and does not clip again. */
 if(flags&0x80){flags_reject++;return 0;}
 if(type!=0x1ffu||(primitive!=3&&primitive!=4)||count<3||count>65532||
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS]!=0xe4u||psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT]!=0xe4u||
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD]!=0u||
    (primitive==3&&count%3)){format_reject++;return 0;}
 uint32_t record=psp_read32(0x08cf82bcu),range=0;
 if(flags&0x40)range=psp_read32(0x08cf82c8u);
 /* Validate metadata before any guest mutation. Original writer stores a
  * record whenever its cursor is nonzero, even outside flag40. */
 if((record&&((record&3)||psp_mem_mapped_span(record)<28))||
    ((flags&0x40)&&(!range||(range&3)||psp_mem_mapped_span(range)<8))||
    (range&&record&&ranges_overlap(range,8,record,28))||
    (record&&ranges_overlap(record,28,address,count*36))||
    (range&&ranges_overlap(range,8,address,count*36))||
    ((flags&0x100)&&!record)||((flags&0x40)&&!record)){
  record_bounds++;return 0;
 }
 if(!sho_early101_asset(primitive,count,address)){asset_reject++;return 0;}
 uint32_t saved_ra=psp_cpu.r[31];
 /* Preserve the original vertex-format cache used by later fallback meshes. */
 if(flags&0x40)psp_write32(range,record);
 psp_cpu.r[4]=type;psp_func_0896FCF4();
 /* Dirty flags invalidate the existing camera/model clipping coefficients,
  * not a new user clipping volume. Preserve their original refresh and its
  * guest RAM side effects for later fallback draws. FF88 also calls FA30;
  * test the second flag again afterwards, exactly as the original entry. */
 if(psp_read32(0x08cf8570u)){
  plane_refresh103++;frame_stats[3]++;psp_func_0896FF88();
 }
 if(psp_read32(0x08cf8574u)){
  plane_refresh103++;frame_stats[3]++;psp_func_0896FA30();
 }
 psp_write32(0x08cf8578u,0); /* no CPU-created clipped vertices */
 psp_cpu.r[4]=primitive;psp_cpu.r[5]=type;psp_cpu.r[6]=count;psp_cpu.r[7]=0;psp_cpu.r[8]=address;
 accepted++;vertices+=count;frame_stats[1]++;frame_stats[2]+=count;
 if(!(flags&0x100)){immediate++;psp_func_08982E6C();}
 if(record){
  /* Same owner/material words and GU ABI as 08971EB8..08971EF4. Vertex
   * address is still the guest's original immutable mesh, not host memory. */
  psp_write32(record,psp_read32(0x08cf82c0u));
  psp_write32(record+4,psp_read32(0x08cf82b8u));
  psp_write32(record+8,primitive);psp_write32(record+12,type);
  psp_write32(record+16,count);psp_write32(record+20,0);
  psp_write32(record+24,address);psp_write32(0x08cf82bcu,record+28);
  recorded++;
 }
 if(flags&0x40){psp_write32(range+4,record+28);psp_write32(0x08cf82c8u,range+8);}
 psp_cpu.r[31]=saved_ra;
 return 1;
}
void sho_early101_report(uint64_t frame){
 if(calls)fprintf(stderr,"PERF EARLY101 frame=%llu calls=%llu accepted=%llu vertices=%llu format_reject=%llu flags_reject=%llu planes_reject=%llu asset_or_mode_reject=%llu flag_record=%llu flag_replay=%llu flag_suppress=%llu recorded=%llu immediate=%llu record_bounds=%llu plane_refresh103=%llu refresh_original103=1 record_replay102=1 guest_clip_index_bypassed=1 ordered_GE_bridge=1\n",
  (unsigned long long)frame,(unsigned long long)calls,(unsigned long long)accepted,
  (unsigned long long)vertices,(unsigned long long)format_reject,
  (unsigned long long)flags_reject,(unsigned long long)planes_reject,
  (unsigned long long)asset_reject,(unsigned long long)flag_record,(unsigned long long)flag_replay,
  (unsigned long long)flag_suppress,(unsigned long long)recorded,(unsigned long long)immediate,(unsigned long long)record_bounds,(unsigned long long)plane_refresh103);
 calls=accepted=vertices=format_reject=flags_reject=planes_reject=asset_reject=0;
 flag_record=flag_replay=flag_suppress=recorded=immediate=record_bounds=0;
 plane_refresh103=0;
}
