/* P82 (Claude, 2026-10-31): semantic light sector linking and the flashlight
 * render loop.
 *   08963B00 light sync: original sync callback, then the sector list
 *   089650FC walk the world's split tree with the light's box, keep each
 *            leaf whose box is not outside any of the light's six planes
 *   08880834 flashlight parts: per part the light setup, its pass by type,
 *            the cone, the halo, then the part's light teardown
 *   08883D38, 0887EA84, 089647A4 small pieces of the loop
 * Guest calls stay for the RenderWare allocator (089639A4), the original sync
 * callback and every render pass (each timed in timer builds). */
#include "a2_host.h"
#include <stdio.h>

/* street-fix bones: the LTM sync of 089650FC through the entry 08979EB8 (the A1
 * tree in float), not frame_hierarchy_native.c's walk in double. 0 restores the
 * direct call. */
#define SHO_FIX_LIGHT_A1_SYNC 1

#define LN_ENGINE 0x08CF8634u     /* engine vtable */
#define LN_LIGHT_EXT 0x08CF8278u  /* light plugin offset: sectors, capacity, count, world, -, -, sync */
#define LN_GROW 0x089639A4u       /* grow the sector array by n */

static uint8_t ln_byte(uint32_t a){return *(uint8_t*)a2_span(a,1);}
static int32_t ln_bits(float x){int32_t b;memcpy(&b,&x,4);return b;}

static uint32_t ln_guest(uint32_t fn,uint32_t a0,uint32_t a1,uint32_t a2){
 const uint32_t saved_return=r_ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
 r_a0=a0;r_a1=a1;r_a2=a2;r_ra=0;psp_dispatch(fn);r_ra=saved_return;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return r_v0;
}

/* 089650FC: the leaves the light reaches, into the light's sector array. */
static uint32_t ln_link(uint32_t world,uint32_t light){
 a2_begin(0x089650fcu);
 const uint32_t ext=light+a2_word(LN_LIGHT_EXT),frame=a2_word(light+4),root=a2_word(frame+0xa0);
 if(ln_byte(root+3)&1u){   /* 08976CA0: the frame's LTM up to date */
#if SHO_FIX_LIGHT_A1_SYNC
  const uint32_t saved=r_a0;r_a0=root;psp_func_08979EB8();r_a0=saved;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  { extern volatile uint32_t sho_prof_fn;sho_prof_fn=0x089650fcu; }   /* the tree walk below is this function's */
#endif
#else
  void sho_sync_frame_world_matrices(void);
  const uint32_t saved=r_a0;r_a0=root;sho_sync_frame_world_matrices();r_a0=saved;
#endif
 }
 float b[9];   /* light position, the box's two corners */
 memcpy(b,a2_span(frame+0x80,12),12);
 memcpy(b+3,a2_span(light+0x118,12),12);
 memcpy(b+6,a2_span(light+0x10c,12),12);
 const int ordered=a2_word(world+0xc)==2;
 uint32_t stack[64]={0},node=a2_word(a2_word(ext+0xc)+0x1c);
 int depth=0,count=0;
 for(;;){
  const int32_t type=(int32_t)a2_word(node);
  if(type<0){
   const float *box=a2_span(node+0x48,24);   /* the leaf's two corners */
   int inside=1;
   for(unsigned p=0;p<6&&inside;p++){
    const uint32_t plane=light+0x94+p*20u;
    const float *n=a2_span(plane,16);const uint8_t *k=a2_span(plane+16,3);
    const float d=box[k[0]*3u]*n[0]+box[k[1]*3u+1u]*n[1]+box[k[2]*3u+2u]*n[2]-n[3];
    inside=ln_bits(d)<=0;   /* the original's integer sign test */
   }
   if(inside){
    if((int)a2_word(ext+4)<=count&&!ln_guest(LN_GROW,ext,0x32u,0)){a2_store_word(ext+8,(uint32_t)count);return world;}
    a2_store_word(a2_word(ext)+(uint32_t)count*4u,node);count++;
   }
   node=stack[depth&63];depth--;
  }else{
   const unsigned axis=(unsigned)type>>2&3u;
   const int left=ln_bits(b[3+axis]-a2_float(node+16))<0,right=ln_bits(a2_float(node+20)-b[6+axis])<0;
   if(left&&right){
    depth++;
    const int near_left=b[axis]<=a2_float(node+4);
    if(ordered!=near_left){stack[depth&63]=a2_word(node+12);node=a2_word(node+8);}
    else{stack[depth&63]=a2_word(node+8);node=a2_word(node+12);}
   }else if(left)node=a2_word(node+8);
   else node=a2_word(node+12);
  }
  if(depth<0){a2_store_word(ext+8,(uint32_t)count);return world;}
 }
}

/* The first calls also run the replaced generated body and compare the
 * sector lists (log line PERF LIGHT_LINK). */
static unsigned ln_checked,ln_mismatch;
static uint32_t ln_link_checked(uint32_t world,uint32_t light){
 if(ln_checked>=2000u)return ln_link(world,light);
 void sho_p75_unused_089650FC(void);
 const uint32_t ext=light+a2_word(LN_LIGHT_EXT),ra=r_ra,sp=r_sp;
 r_a0=world;r_a1=light;sho_p75_unused_089650FC();r_ra=ra;r_sp=sp;
 const uint32_t n=a2_word(ext+8);uint32_t ref[256];const unsigned m=n<256u?n:256u;
 if(m)memcpy(ref,a2_span(a2_word(ext),m*4u),m*4u);
 const uint32_t v=ln_link(world,light);
 if(a2_word(ext+8)!=n||(m&&memcmp(ref,a2_span(a2_word(ext),m*4u),m*4u)))ln_mismatch++;
 if(++ln_checked==2000u)fprintf(stderr,"PERF LIGHT_LINK checked=%u mismatches=%u\n",ln_checked,ln_mismatch);
 return v;
}

/* 08963B00: a0 = light; v0 = light, or 0 when the original sync fails. */
void sho_light_sync(void){
 const uint32_t light=r_a0;a2_begin(0x08963b00u);
 const uint32_t ext=light+a2_word(LN_LIGHT_EXT);
 if(!ln_guest(a2_word(ext+0x18),light,r_a1,r_a2)){r_v0=0;return;}
 const uint32_t world=a2_word(ext+0xc);
 if(world){
  const uint32_t after=a2_word(a2_word(LN_ENGINE)+0xa0);
  ln_link_checked(world,light);
  ln_guest(after,0,0,a2_word(world+0xc)==1);
 }
 r_v0=light;
}
void sho_light_link(void){r_v0=ln_link_checked(r_a0,r_a1);}

/* 08880834: a0 = the flashlight, a1 = the render context. */
void sho_torch_render(void){
 const uint32_t torch=r_a0,context=r_a1;a2_begin(0x08880834u);
 a2_store_word(0x089ef2b0u,1);   /* 08883D38 */
 uint32_t part=a2_word(torch+0xc);
 while(part){
  const uint32_t next=a2_word(part+0xa4);
  if(ln_guest(0x0887ea2cu,part,context,0)){
   ln_guest(0x088dc25cu,0,0,0);
   const uint32_t kind=a2_word(part+0xb0);
   if(kind<6u&&kind!=1u){
    if(kind==2u||kind==5u)ln_guest(0x0887fc84u,part,context,0);
    else if(kind==3u)ln_guest(0x08880008u,part,context,1);
    else if(kind==4u)ln_guest(0x08880008u,part,context,0);
    else ln_guest(0x0887fc08u,part,context,0);
   }
   ln_guest(0x088dc25cu,0,0,0);
   ln_guest(0x08880230u,part,context,0);
   if(a2_word(part+0xb0)==4u)
    ln_guest(0x088ec20cu,a2_word(0x089f5680u),a2_word(context+0xc),(uint32_t)ln_byte(part+0xe0)<<16|(uint32_t)ln_byte(part+0xe1)<<8|ln_byte(part+0xe2));
   ln_guest(0x08848b18u,context,0,0);
   ln_guest(0x088e7b68u,context,0,0);
   ln_guest(0x088dc25cu,0,0,0);
   /* 0887EA84: the part's light teardown (08974250, then 089647A4) */
   const uint32_t camera=a2_word(context+0xc),light=a2_word(part+0x54);
   ln_guest(a2_word(camera+0x1c),camera,0,0);
   const uint32_t ext=camera+a2_word(LN_LIGHT_EXT);
   if(a2_word(ext+0xc)){a2_store_word(ext+0xc,0);a2_store_word(ext+8,0);}
   (void)light;
  }
  part=next;
 }
}
