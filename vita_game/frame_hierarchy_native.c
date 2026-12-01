/* Semantic UpdateFrameMatrixAndNotifyAttachments. Tree membership, callback
 * order and dirty propagation belong to the game and remain unchanged. */
#include "a2_host.h"
#include <psprecomp/vfpu.h>
#include "frame_product_ordered.h"
#ifdef SHO_A2_VECTOR_TEST
#include "tests/particle_vector_test.h"
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

/* Prefixes are a live ABI state observed by subsequent generated callbacks,
 * unlike the temporary matrix banks. Publish the product's consumed-prefix
 * state once at the boundary; the arithmetic remains ordinary C/NEON. */
static void publish_frame_product_prefixes(void){
 psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS]=psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT]=0xe4u;
 psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD]=0;
}

static void compose_frame_world_ordered(uint32_t destination,uint32_t local,uint32_t parent,int ordered){
 if((destination|local|parent)&15u){
  const uint32_t arguments[]={destination,local,parent};a2_engine(0x08991d30u,arguments,3);publish_frame_product_prefixes();return;
 }
 float left[16],right[16],out[16];uint32_t left_flags,right_flags;
 memcpy(left,a2_span(local,64),64);memcpy(right,a2_span(parent,64),64);
 memcpy(&left_flags,left+3,4);memcpy(&right_flags,right+3,4);
 left[3]=left[7]=left[11]=right[3]=right[7]=right[11]=0;
 left[15]=right[15]=1;
 int ordinary=1;
 for(unsigned i=0;i<16;i++){
  uint32_t a,b;memcpy(&a,left+i,4);memcpy(&b,right+i,4);
  ordinary&=(a&0x7f800000u)!=0x7f800000u&&(b&0x7f800000u)!=0x7f800000u;
  ordinary&=((a&0x7f800000u)!=0||(a&0x7fffffffu)==0)&&((b&0x7f800000u)!=0||(b&0x7fffffffu)==0);
 }
 if(!ordinary){
  const uint32_t arguments[]={destination,local,parent};
  a2_engine(0x08991d30u,arguments,3);publish_frame_product_prefixes();return;
 }
#if defined(__ARM_NEON) || defined(SHO_A2_VECTOR_TEST)
 if(ordinary&&!ordered){
  const float32x4_t r0=vld1q_f32(right),r1=vld1q_f32(right+4),r2=vld1q_f32(right+8),r3=vld1q_f32(right+12);
  float magnitudes[16];
  for(unsigned row=0;row<4;row++){
   const float32x4_t p0=vmulq_f32(vdupq_n_f32(left[row*4]),r0),p1=vmulq_f32(vdupq_n_f32(left[row*4+1]),r1);
   const float32x4_t p2=vmulq_f32(vdupq_n_f32(left[row*4+2]),r2),p3=vmulq_f32(vdupq_n_f32(left[row*4+3]),r3);
   vst1q_f32(out+row*4,vaddq_f32(vaddq_f32(vaddq_f32(p0,p1),p2),p3));
   vst1q_f32(magnitudes+row*4,vaddq_f32(vaddq_f32(vaddq_f32(vabsq_f32(p0),vabsq_f32(p1)),vabsq_f32(p2)),vabsq_f32(p3)));
  }
  /* Recompute cancellation/overflow lanes with ordered double accumulation.
   * No quantisation or result cache changes the hierarchy. */
  for(unsigned row=0;row<4;row++)for(unsigned column=0;column<4;column++){
   const float magnitude=magnitudes[row*4+column];
   if(!isfinite(out[row*4+column])||fabsf(out[row*4+column])<magnitude*0.125f){
    double sum=0;for(unsigned index=0;index<4;index++)sum+=(double)left[row*4+index]*(double)right[index*4+column];
    out[row*4+column]=(float)sum;
   }
  }
 }else
#endif
 frame_product_ordered(left,right,out);   /* sk1: same elements, chains interleaved */
 const uint32_t flags=left_flags&right_flags;memcpy(out+3,&flags,4);
 memcpy(a2_span(destination,64),out,64);a2_mark(destination,64);
 publish_frame_product_prefixes();
}

static void compose_frame_world(uint32_t destination,uint32_t local,uint32_t parent){
 extern unsigned ngu_subtree_swap(unsigned); const unsigned s69=ngu_subtree_swap(0x51u);   /* P69: matrix products */
 compose_frame_world_ordered(destination,local,parent,0);
 ngu_subtree_swap(s69);
}

/* Matrix-only hierarchy walk (RW 08979E28). Host locals replace the saved
 * guest frame at every recursion, including empty child lists. Inherited
 * flags belong to this sibling list; each child's flags must not leak into
 * its next sibling. This path does not notify attachments. */
static void update_frame_world_matrices(uint32_t frame,unsigned inherited){
 while(frame){
  a2_begin(0x08979e28u);
  const unsigned flags=inherited|*(uint8_t*)a2_span(frame+3,1);
  if(flags&4){
   /* A deep matrix-only chain compounds lane rounding. Keep the original
    * ordered accumulation rather than the accepted N7 shallow-tree NEON path. */
   { extern unsigned ngu_subtree_swap(unsigned); const unsigned s69=ngu_subtree_swap(0x52u);   /* P69: ordered products */
   compose_frame_world_ordered(frame+0x50,frame+0x10,a2_word(frame+4)+0x50,1);
   ngu_subtree_swap(s69); }
   *(uint8_t*)a2_span(frame+3,1)&=0xfb;a2_mark(frame+3,1);
  }
  update_frame_world_matrices(a2_word(frame+0x98),flags);
  frame=a2_word(frame+0x9c);
 }
}

void sho_update_frame_subtree_matrices(void){
 const uint32_t frame=r_a0;const unsigned inherited=r_a1;
 update_frame_world_matrices(frame,inherited);
}

/* RW 08979EB8: copy a dirty root, update descendants, then clear only bits
 * 0 and 2 from the root's ORIGINAL flags. No object selection is changed. */
void sho_sync_frame_world_matrices(void){
 const uint32_t frame=r_a0;a2_begin(0x08979eb8u);
 const unsigned flags=*(uint8_t*)a2_span(frame+3,1);
 if(flags&4){
  uint8_t local[64];memcpy(local,a2_span(frame+0x10,64),64);
  memcpy(a2_span(frame+0x50,64),local,64);a2_mark(frame+0x50,64);
 }
 update_frame_world_matrices(a2_word(frame+0x98),flags);
 *(uint8_t*)a2_span(frame+3,1)=flags&0xfa;a2_mark(frame+3,1);
}

static void notify_frame_attachments(uint32_t frame){
 const uint32_t sentinel=frame+0x90;
 uint32_t link=a2_word(sentinel);
 while(link!=sentinel){
  const uint32_t attachment=link-8,callback=a2_word(link+8);
  /* This is a normal engine callback, not an interrupt with a private CPU
   * snapshot. Its live FPU/VFPU control state must reach the next callback.
   * Host locals own the traversal; no per-node guest register frame exists. */
  const uint32_t saved_return=r_ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
  { extern unsigned ngu_subtree_swap(unsigned); const unsigned s69=ngu_subtree_swap(0x50u);   /* P69: attachment callbacks */
  extern void ngu_target_dispatch(uint32_t);   /* P74: a bucket per callback */
  r_a0=attachment;r_ra=0;ngu_target_dispatch(callback);r_ra=saved_return;
  ngu_subtree_swap(s69); }
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  sho_prof_fn=owner;
#endif
  /* A callback may change the attachment list; follow its current link. */
  link=a2_word(link);
 }
}

static void update_frame_children(uint32_t frame,unsigned inherited,int matrices){
 while(frame){
  a2_begin(matrices?0x08979ab8u:0x08979b98u);
  const unsigned flags=inherited|*(uint8_t*)a2_span(frame+3,1);
  if(matrices&&(flags&4))compose_frame_world(frame+0x50,frame+0x10,a2_word(frame+4)+0x50);
  notify_frame_attachments(frame);
  uint8_t *tag=a2_span(frame+3,1);*tag&=matrices?0xf3:0xf7;a2_mark(frame+3,1);
  update_frame_children(a2_word(frame+0x98),flags,matrices);
  frame=a2_word(frame+0x9c);
 }
}

void sho_update_frame_matrix_and_notify_attachments(void){
 const uint32_t frame=r_a0;a2_begin(0x08979c3cu);
 const unsigned flags=*(uint8_t*)a2_span(frame+3,1);
 if((flags&1)&&(flags&4)){
  uint8_t local[64];memcpy(local,a2_span(frame+0x10,64),64);
  memcpy(a2_span(frame+0x50,64),local,64);a2_mark(frame+0x50,64);
 }
 notify_frame_attachments(frame);
 update_frame_children(a2_word(frame+0x98),flags&4,(flags&1)!=0);
 *(uint8_t*)a2_span(frame+3,1)=flags&0xf0;a2_mark(frame+3,1);
}
