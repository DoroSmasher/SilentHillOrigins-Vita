/* P75 (Claude, 2026-10-31): semantic world-sector linking of moved objects.
 * Replaces the route-exact c306/c307 ports (guest registers, guest stack
 * frame, COP1 helpers: emulation in C) and the generated bodies around them:
 *   08963DD8 object sync: original sync callback, then unlink + relink
 *   08963D88/08963D08 unlink every tie of the object, free it
 *   08964C24 walk the world's split tree with the object's box, tie each leaf
 *   0895AB4C world bounding sphere (local sphere through the frame's LTM)
 *   0895BA38 local sphere from the geometry's morph targets
 * Only the RenderWare free list (alloc/free) and the original sync callback
 * stay guest calls. List order, tie layout and dirty bits are the game's. */
#include "a2_host.h"
#include <stdio.h>

/* street-fix bones: the LTM sync of 0895AB4C through the entry 08979EB8 (the A1
 * tree in float, one host pointer per node), not frame_hierarchy_native.c's
 * walk in double. 0 restores the direct call. */
#define SHO_FIX_WORLD_A1_SYNC 1

#define WL_ALLOCATOR 0x08CF8634u   /* engine vtable: +0x118 alloc, +0x11C free */
#define WL_TIE_LIST 0x08D7B09Cu    /* offset of the tie free list in it */
#define WL_WORLD_EXT 0x08CF827Cu   /* object plugin offset: world, original sync */

static uint8_t wl_byte(uint32_t a){return *(uint8_t*)a2_span(a,1);}
static void wl_store_byte(uint32_t a,uint8_t x){*(uint8_t*)a2_span(a,1)=x;a2_mark(a,1);}

static uint32_t wl_guest(uint32_t fn,uint32_t a0,uint32_t a1){
 const uint32_t saved_return=r_ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
 r_a0=a0;r_a1=a1;r_ra=0;psp_dispatch(fn);r_ra=saved_return;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return r_v0;
}

/* 0895BA38: the local sphere, interpolated between two morph targets. */
static void wl_local_sphere(uint32_t object){
 const uint32_t geometry=a2_word(object+0x18);
 if(!geometry)return;
 const int a=*(int16_t*)a2_span(object+0x50,2),b=*(int16_t*)a2_span(object+0x52,2);
 const int targets=(int)a2_word(geometry+0x18);
 const uint32_t morph=a2_word(geometry+0x5c);
 float *sphere=a2_span(object+0x1c,16);
 if(a==b||a>=targets||b>=targets){
  const float *from=a2_span(morph+(a>=targets||b>=targets?0u:(uint32_t)a*0x1cu)+4,16);
  memcpy(sphere,from,16);
 }else{
  const float *from=a2_span(morph+(uint32_t)a*0x1cu+4,16),*to=a2_span(morph+(uint32_t)b*0x1cu+4,16);
  const float t=a2_float(object+0x58)*a2_float(object+0x5c);
  for(unsigned i=0;i<4;i++)sphere[i]=(to[i]-from[i])*t+from[i];
 }
 a2_mark(object+0x1c,16);
 a2_store_word(object+0x4c,a2_word(object+0x4c)&~2u);
 wl_store_byte(object+3,wl_byte(object+3)|1u);
}

/* 0895AB4C: the world sphere at object+0x2C. Fable A3: one host pointer per
 * object (the object, its frame, the hierarchy root) instead of a guest
 * translation per field, and the caller's profiler tag back on return (the
 * tree walk of 08964C24 and the light loop of 0896E3E0 that follow the call
 * were sampled as 0895AB4C). */
static uint32_t wl_world_sphere(uint32_t object){
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
 a2_begin(0x0895ab4cu);
 uint8_t *o=a2_span(object,0x50);
 uint32_t flags,frame,root;
 memcpy(&flags,o+0x4c,4);
 memcpy(&frame,o+4,4);
 if(flags&2u)wl_local_sphere(object);
 const uint8_t *f=a2_span(frame,0xa4);
 memcpy(&root,f+0xa0,4);
 const uint8_t root_flags=*(const uint8_t*)a2_span(root+3,1);
 if((root_flags&3u)||(o[3]&1u)){
  if(root_flags&1u){   /* 08976CA0: bring the hierarchy's LTMs up to date */
#if SHO_FIX_WORLD_A1_SYNC
   const uint32_t saved=r_a0;r_a0=root;psp_func_08979EB8();r_a0=saved;
#else
   void sho_sync_frame_world_matrices(void);
   const uint32_t saved=r_a0;r_a0=root;sho_sync_frame_world_matrices();r_a0=saved;
#endif
  }
  float m[16],local[4],world[4];
  memcpy(m,f+0x50,64);memcpy(local,o+0x1c,16);
  for(unsigned i=0;i<3;i++)world[i]=local[0]*m[i]+local[1]*m[4+i]+local[2]*m[8+i]+m[12+i];
  uint32_t matrix_flags;memcpy(&matrix_flags,m+3,4);
  if((matrix_flags&3u)==3u)world[3]=local[3];
  else{
   const float right=m[0]*m[0]+m[1]*m[1]+m[2]*m[2],up=m[4]*m[4]+m[5]*m[5]+m[6]*m[6],at=m[8]*m[8]+m[9]*m[9]+m[10]*m[10];
   world[3]=local[3]*sqrtf(fmaxf(right,fmaxf(up,at)));
  }
  memcpy(o+0x2c,world,16);a2_mark(object+0x2c,16);
  o[3]&=0xfeu;a2_mark(object+3,1);
 }
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return object+0x2c;
}

/* 08963D88/08963D08: unlink every tie of the object (list sentinel +0x64). */
static void wl_unlink(uint32_t object){
 const uint32_t sentinel=object+100,vt=a2_word(WL_ALLOCATOR);
 uint32_t link=a2_word(sentinel);
 while(link!=sentinel){
  const uint32_t tie=link-12;
  link=a2_word(link);
  if(a2_word(tie+8)&&a2_word(tie+20)){
   const uint32_t next=a2_word(tie+12),prev=a2_word(tie+16);
   a2_store_word(prev,next);a2_store_word(next+4,prev);
   const uint32_t snext=a2_word(tie),sprev=a2_word(tie+4);
   a2_store_word(sprev,snext);a2_store_word(snext+4,sprev);
   wl_guest(a2_word(vt+0x11c),a2_word(vt+a2_word(WL_TIE_LIST)),tie);
  }
 }
}

/* 08964C24: tie the object to every leaf its box reaches. */
static void wl_link(uint32_t world,uint32_t object){
 a2_begin(0x08964c24u);
 const float *s=a2_span(wl_world_sphere(object),16);
 const float box[6]={s[0]-s[3],s[1]-s[3],s[2]-s[3],s[0]+s[3],s[1]+s[3],s[2]+s[3]};
 uint32_t stack[64]={0};int depth=0;
 uint32_t node=a2_word(world+0x1c);
 do{
  const int32_t type=(int32_t)a2_word(node);
  if(type<0){
   const uint32_t vt=a2_word(WL_ALLOCATOR);
   const uint32_t tie=wl_guest(a2_word(vt+0x118),a2_word(vt+a2_word(WL_TIE_LIST)),0x30507u);
   const uint32_t leaf=node+56,head=a2_word(leaf);
   a2_store_word(tie+20,node);a2_store_word(tie+8,object);
   a2_store_word(tie,head);a2_store_word(tie+4,leaf);
   a2_store_word(head+4,tie);a2_store_word(leaf,tie);
   const uint32_t own=object+100,first=a2_word(own);
   a2_store_word(tie+16,own);a2_store_word(tie+12,first);
   a2_store_word(first+4,tie+12);a2_store_word(own,tie+12);
   node=stack[depth&63];depth--;
  }else{
   const unsigned axis=(unsigned)type>>2&3u;
   const float lo=box[axis],hi=box[3+axis];
   const int left=lo<a2_float(node+16),right=a2_float(node+20)<hi;
   if(left){
    if(right){depth++;stack[depth&63]=a2_word(node+12);}
    node=a2_word(node+8);
   }else if(right)node=a2_word(node+12);
   else{node=stack[depth&63];depth--;}
  }
 }while(depth>=0);
}

/* 08963DD8: a2 = object; v0 = object, or 0 when the original sync fails. */
void sho_world_link_object_sync(void){
 const uint32_t object=r_a0;a2_begin(0x08963dd8u);
 const uint32_t ext=object+a2_word(WL_WORLD_EXT);
 if(!wl_guest(a2_word(ext+4),object,r_a1)){r_v0=0;return;}
 const uint32_t world=a2_word(ext);
 if(world){wl_unlink(object);wl_link(world,object);}
 r_v0=object;
}

/* The first calls also run the replaced c307 body on a snapshot of the
 * object and compare the sphere (log line PERF WORLD_LINK). */
static unsigned wl_checked,wl_mismatch;static float wl_worst;
void sho_world_link_sphere(void){
 const uint32_t object=r_a0;
 if(wl_checked<3000u){
  void sho_p75_unused_0895AB4C(void);
  uint8_t before[0x60],reference[0x60];
  memcpy(before,a2_span(object,0x60),0x60);
  const uint32_t ra=r_ra,sp=r_sp;sho_p75_unused_0895AB4C();r_ra=ra;r_sp=sp;r_a0=object;
  memcpy(reference,a2_span(object,0x60),0x60);
  memcpy(a2_span(object,0x60),before,0x60);
  r_v0=wl_world_sphere(object);
  const float *a=(const float*)(reference+0x2c),*b=a2_span(object+0x2c,16);
  float worst=0;for(unsigned i=0;i<4;i++){const float d=fabsf(a[i]-b[i])/fmaxf(1.0f,fabsf(a[i]));if(d>worst)worst=d;}
  if(worst>1e-5f||reference[3]!=*(uint8_t*)a2_span(object+3,1))wl_mismatch++;
  if(worst>wl_worst)wl_worst=worst;
  if(++wl_checked==3000u)fprintf(stderr,"PERF WORLD_LINK sphere_checked=%u mismatches=%u worst_rel=%g\n",wl_checked,wl_mismatch,(double)wl_worst);
  return;
 }
 r_v0=wl_world_sphere(object);
}
void sho_world_link_tree(void){wl_link(r_a0,r_a1);}
/* Fable s3: the world sphere for world_scene_native.c (host scene placement). */
uint32_t sho_world_link_world_sphere(uint32_t object){return wl_world_sphere(object);}
