/* A1 host animation controllers. Guest addresses are translated at object
 * boundaries. Arithmetic and traversal state live in native C, never in
 * emulated temporary registers or a mirrored MIPS stack frame.
 * Not deployed until output-differential tests pass.
 */
#include "sho_funcs.h"
#include "a1_math.h"
#include "guest_preemption.h"
#include <psprecomp/mem.h>
#include <stddef.h>
#include <stdlib.h>
/* street-fix bones.
 * SHO_FIX_A1_SYNC_ONCE: an attachment callback that reads an LTM (08963DD8 ->
 * 0895AB4C, 08963B00 -> 089650FC) syncs the whole tree in the middle of the
 * 08979C3C walk. That sync clears the root's flag 1 (dirty matrices) and leaves
 * every matrix current, so the walk stops recomputing what it inherited (it
 * still notifies and still honours a node's own flag 4). If a later callback
 * dirties the tree again the root's flag is back and the walk computes.
 * SHO_FIX_A1_WALK_NEON: the walk's product on NEON (same order, VMLA is not
 * fused on the A9), the parent passed down, one write mark per node. */
#define SHO_FIX_A1_SYNC_ONCE 1
#define SHO_FIX_A1_WALK_NEON 1
#if SHO_FIX_A1_WALK_NEON && defined(__ARM_NEON)
#include <arm_neon.h>
#define A1_NEON 1
#endif
#ifdef SHO_A1_METRICS
#include "a1_metrics.h"
#define A1_SCOPE_NATIVE(slot,object) a1_scope a1_scope_ __attribute__((cleanup(sho_a1_leave)))=sho_a1_enter((slot),(object))
#define A1_WORK(kind) sho_a1_work(kind)
#else
#define A1_SCOPE_NATIVE(slot,object) ((void)0)
#define A1_WORK(kind) ((void)0)
#endif
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
extern volatile uint32_t sho_prof_fn;
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t address);
static void a1_entry(uint32_t address){
 sho_prof_fn=address;
 if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(address);
 GUEST_PREEMPT_CHECK(address);
}
/* Fable A3: the matrix-stack leaves give the caller's profiler tag back on
 * return. Their native callers (static model 0896B728, skin C 0896E108)
 * publish nothing of their own, so the whole state flush after
 * 0898A92C sampled as 0898A92C (fab41 prof.log 1.2%). */
#define A1_LEAF_TAG_SAVE() const uint32_t a1_leaf_owner=sho_prof_fn
#define A1_LEAF_TAG_BACK() (sho_prof_fn=a1_leaf_owner)
#else
static void a1_entry(uint32_t address){GUEST_PREEMPT_CHECK(address);}
#define A1_LEAF_TAG_SAVE() ((void)0)
#define A1_LEAF_TAG_BACK() ((void)0)
#endif

typedef struct {uint32_t next,prev;} a1_link;
typedef struct {
 uint8_t tag[4];uint32_t parent,reserved[2];
 a1_matrix local,world;a1_link attachments;uint32_t child,sibling,root;
} a1_frame;
_Static_assert(offsetof(a1_frame,local)==0x10,"frame local");
_Static_assert(offsetof(a1_frame,world)==0x50,"frame world");
_Static_assert(offsetof(a1_frame,attachments)==0x90,"frame attachments");
_Static_assert(offsetof(a1_frame,root)==0xa0,"frame root");

typedef struct {
 uint32_t animation;float time;uint32_t next_key,timed_callback,timed_data;float callback_time;
 uint32_t loop_callback,loop_data,unused,track_stride,key_stride;int32_t tracks;
 uint32_t rest[7]; /* apply at +3c, interpolate at +44; records at +4c */
} a1_interpolator;
_Static_assert(sizeof(a1_interpolator)==0x4c,"interpolator header");
typedef struct {uint32_t flags;int32_t count;uint32_t matrices,unused,nodes,frame,parent_hierarchy;int32_t parent_index;uint32_t interpolator;} a1_hierarchy;
typedef struct {uint32_t id,index,flags,frame;} a1_bone;

static void *a1_map(uint32_t address,unsigned bytes) {
 void *p=psp_mem_ptr(address&PSP_ADDR_MASK,bytes);
 if(!p)psp_unimplemented(address,"A1 invalid object span");
 return p;
}
static uint32_t a1_word(uint32_t address){return *(uint32_t*)a1_map(address,4);}
static a1_frame *a1_f(uint32_t address){return a1_map(address,sizeof(a1_frame));}
static a1_matrix *a1_m(uint32_t address){return a1_map(address&~15u,sizeof(a1_matrix));}
static void a1_written(uint32_t address,unsigned bytes){psp_mem_mark_write(address&PSP_ADDR_MASK,bytes);}

/* Calls out through the guest ABI only. Callee-saved guest registers belong
 * to the callback. A callback can yield; native locals stay on its host stack.
 */
static uint32_t a1_callback(uint32_t target,uint32_t a0,uint32_t a1,uint32_t a2,uint32_t a3,float time,uint32_t return_pc) {
 const uint32_t old_ra=r_ra,old_pc=psp_cpu.pc;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 const uint32_t owner=sho_prof_fn;
#endif
 r_a0=a0;r_a1=a1;r_a2=a2;r_a3=a3;psp_cpu.f[12]=time;
 r_ra=return_pc;psp_cpu.pc=return_pc-4;psp_dispatch(target);
 const uint32_t result=r_v0;r_ra=old_ra;psp_cpu.pc=old_pc;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return result;
}
static void a1_notify(uint32_t node,a1_frame *f,uint32_t return_pc) {
 const uint32_t sentinel=node+0x90;
 for(uint32_t link=f->attachments.next;link!=sentinel;) {
  uint32_t *record=a1_map(link,12);const uint32_t fn=record[2];
  A1_WORK(4);
  a1_callback(fn,link-8,fn,0,0,0.0f,return_pc);
  /* Read next after the callback: it owns the list's mutation rules. */
  link=record[0];
 }
}
#if SHO_FIX_A1_SYNC_ONCE || SHO_FIX_A1_WALK_NEON
#ifdef A1_NEON
/* a1_affine in registers: rows ((l0 r0 + l1 r1) + l2 r2), the position row
 * + r3. Every load comes before the first store, so out may alias. */
static inline void a1_walk_product(a1_matrix *out,const a1_matrix *left,const a1_matrix *right) {
 const uint32_t flags=left->word[3]&right->word[3];
 const float32x4_t r0=vld1q_f32(right->f),r1=vld1q_f32(right->f+4),r2=vld1q_f32(right->f+8),r3=vld1q_f32(right->f+12);
 const float32x4_t l0=vld1q_f32(left->f),l1=vld1q_f32(left->f+4),l2=vld1q_f32(left->f+8),l3=vld1q_f32(left->f+12);
#define A1_ROW(l) vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(r0,vget_low_f32(l),0),r1,vget_low_f32(l),1),r2,vget_high_f32(l),0)
 const float32x4_t o0=A1_ROW(l0),o1=A1_ROW(l1),o2=A1_ROW(l2),o3=vaddq_f32(A1_ROW(l3),r3);
#undef A1_ROW
 vst1q_f32(out->f,o0);vst1q_f32(out->f+4,o1);vst1q_f32(out->f+8,o2);vst1q_f32(out->f+12,o3);
 out->word[3]=flags;out->f[7]=out->f[11]=0.0f;out->f[15]=1.0f;
}
#else
#define a1_walk_product a1_affine
#endif
/* parent/parent_frame: the frame this sibling list hangs from (0 and NULL from
 * a guest entry). root: the frame being synced with attachments, else NULL. */
static void a1_walk_tree(uint32_t node,uint32_t inherited,unsigned kind,uint32_t parent,const a1_frame *parent_frame,const a1_frame *root) {
 A1_SCOPE_NATIVE(kind==0?6:kind==1?7:8,node);
 while(node) {
  A1_WORK(0);
  a1_frame *f=a1_f(node);
#if SHO_FIX_A1_SYNC_ONCE
  if(root&&!(root->tag[3]&1))inherited&=~4u;
#endif
  const uint32_t flags=inherited|f->tag[3];
  const int computed=kind!=1&&(flags&4);
  if(computed) {
   const a1_frame *p=parent_frame&&f->parent==parent?parent_frame:a1_f(f->parent);
   a1_walk_product(&f->world,&f->local,&p->world);
  }
  if(kind==2) {
   if(computed){f->tag[3]&=(uint8_t)~4u;a1_written(node+3,0x8d);}
  } else {
   /* A callback must find the matrix already marked; a frame without
    * attachments takes one mark for the matrix and the tag. */
   const int attached=f->attachments.next!=node+0x90;
   if(computed&&attached)a1_written(node+0x50,64);
   a1_notify(node,f,kind==1?0x08979BECu:0x08979B3Cu);
   f->tag[3]&=kind==1?(uint8_t)~8u:(uint8_t)~12u;
   if(computed&&!attached)a1_written(node+3,0x8d);else a1_written(node+3,1);
  }
  a1_walk_tree(f->child,flags,kind,node,f,root);
  node=f->sibling;
 }
}
static void a1_walk(uint32_t node,uint32_t inherited,unsigned kind){a1_walk_tree(node,inherited,kind,0,NULL,NULL);}
#else
static void a1_walk(uint32_t node,uint32_t inherited,unsigned kind) {
 A1_SCOPE_NATIVE(kind==0?6:kind==1?7:8,node);
 while(node) {
  A1_WORK(0);
  a1_frame *f=a1_f(node);const uint32_t flags=inherited|f->tag[3];
  if(kind!=1 && (flags&4)) {
   a1_frame *parent=a1_f(f->parent);a1_affine(&f->world,&f->local,&parent->world);
   a1_written(node+0x50,64);
   if(kind==2){f->tag[3]&=(uint8_t)~4u;a1_written(node+3,1);}
  }
  if(kind!=2) {
   a1_notify(node,f,kind==1?0x08979BECu:0x08979B3Cu);
   f->tag[3]&=kind==1?(uint8_t)~8u:(uint8_t)~12u;a1_written(node+3,1);
  }
  a1_walk(f->child,flags,kind);
  node=f->sibling;
 }
}
#define a1_walk_tree(node,inherited,kind,parent,parent_frame,root) a1_walk(node,inherited,kind)
#endif
static void a1_sync(uint32_t node,int attachments) {
 A1_WORK(0);
 a1_frame *f=a1_f(node);const uint8_t flags=f->tag[3];
 if(attachments) {
  if((flags&1)&&(flags&4)){f->world=f->local;a1_written(node+0x50,64);}
  a1_notify(node,f,flags&1?0x08979D24u:0x08979D68u);
  a1_walk_tree(f->child,flags&1?flags&4:0,flags&1?0:1,node,f,flags&1?f:NULL);
  f->tag[3]=flags&0xf0;
 } else {
  if(flags&4){f->world=f->local;a1_written(node+0x50,64);}
  a1_walk_tree(f->child,flags,2,node,f,NULL);f->tag[3]=flags&0xfa;
 }
 a1_written(node+3,1);
}
static void a1_queue_root(uint32_t frame,uint8_t bits) {
 a1_frame *f=a1_f(frame),*root=a1_f(f->root);const uint8_t prior=root->tag[3];
 if(!(prior&3)) {
  const uint32_t head=a1_word(0x08cf8634u)+0xbc;
  a1_link *sentinel=a1_map(head,sizeof(a1_link));
  a1_link *link=a1_map(f->root+8,sizeof(a1_link));
  link->next=sentinel->next;link->prev=head;
  ((a1_link*)a1_map(sentinel->next,sizeof(a1_link)))->prev=f->root+8;
  a1_written(sentinel->next,sizeof(a1_link));sentinel->next=f->root+8;
  a1_written(head,sizeof(a1_link));a1_written(f->root+8,sizeof(a1_link));
 }
 root->tag[3]=prior|bits;a1_written(f->root+3,1);
}
static void a1_mark_frame(uint32_t node) {
 a1_queue_root(node,3);a1_frame *f=a1_f(node);f->tag[3]|=12;a1_written(node+3,1);
}
static a1_matrix *a1_world(uint32_t node) {
 a1_frame *f=a1_f(node);if(a1_f(f->root)->tag[3]&1)a1_sync(f->root,0);return &f->world;
}
static void a1_parent_matrix(a1_matrix *out,uint32_t frame) {
 uint32_t p=frame?a1_f(frame)->parent:0;
 if(!p){a1_identity(out);out->word[3]=0x20003;return;}
 if(!(a1_f(a1_f(p)->root)->tag[3]&3)){*out=*a1_world(p);return;}
 *out=a1_f(p)->local;
 for(p=a1_f(p)->parent;p;p=a1_f(p)->parent)a1_affine(out,out,&a1_f(p)->local);
}

static void a1_apply_key(a1_matrix *out,uint32_t function,uint32_t key,uint32_t return_pc) {
 if(function==0x0894B1A8u){a1_quat_matrix(out,a1_map(key,36));return;}
 if(function==0x088E5E60u){a1_scaled_key_matrix(out,a1_map(key,48));return;}
 /* Unknown animation formats keep their real callback, using guest RAM only
  * for the callback's output buffer and outgoing argument area. */
 const uint32_t old_sp=r_sp,scratch=(old_sp-96u)&~15u;r_sp=scratch;
 a1_matrix *m=a1_map(scratch+16,64);*m=*out;a1_written(scratch+16,64);
 a1_callback(function,scratch+16,key,0,0,0.0f,return_pc);*out=*m;r_sp=old_sp;
}
static uint32_t a1_pose(uint32_t address,int alternate) {
 a1_hierarchy *h=a1_map(address,sizeof *h);const uint32_t flags=h->flags;
 const unsigned count=h->count>0?(unsigned)h->count:0;
 /* Sized by actual bones. No heap or global matrix arena. The original uses
  * a fixed 31-entry stack without a check; validate size before writes. */
 if(count>4096)psp_unimplemented(address,"A1 unreasonable bone count");
 a1_matrix base,identity,local;const a1_matrix *parent=&base;
 a1_identity(&base);base.word[3]=0x20003;
 identity=base;
 if(alternate)a1_parent_matrix(&base,h->frame);
 else {
  uint32_t parent_frame=0;int resolve=0;
  if((flags&1)&&h->parent_index!=-1) {
   a1_hierarchy *outer=a1_map(h->parent_hierarchy,sizeof *outer);
   parent=a1_m(outer->matrices+(uint32_t)h->parent_index*64u);
   if((flags&0x2000)&&(flags&0x4000)){parent_frame=outer->frame;resolve=1;}
  } else if(!(flags&0x4000)){parent_frame=h->frame;resolve=1;}
  else {parent=&identity;if(flags&0x2000){parent_frame=h->frame;resolve=1;}}
  if(resolve)a1_parent_matrix(&base,parent_frame);
 }
 if(flags&0x2000)a1_queue_root(h->frame,2);
 a1_interpolator *ip=a1_map(h->interpolator,sizeof *ip);
 const uint32_t apply=ip->rest[3],stride=ip->track_stride;
 const a1_matrix *pointer_stack[count+1];
 a1_matrix value_stack[alternate?count+1:1];unsigned depth=0;
 a1_identity(&local);local.word[3]=3;
 uint32_t key=h->interpolator+0x4c,node=h->nodes,out=h->matrices;
 for(unsigned i=0;i<count;i++,key+=stride,node+=16,out+=64) {
  A1_WORK(1);
  a1_apply_key(&local,apply,key,alternate?0x0894A1A0u:0x0894AB8Cu);
  a1_matrix product;a1_affine(&product,&local,parent);
  if(!alternate){*a1_m(out)=product;a1_written(out,64);}
  a1_bone *bone=a1_map(node,sizeof *bone);
  if(bone->frame) {
   a1_frame *f=a1_f(bone->frame);
   if(flags&0x1000){f->local=local;a1_written(bone->frame+16,64);if(!(flags&0x2000))a1_mark_frame(bone->frame);}
   if(flags&0x2000) {
    if(!alternate&&(flags&0x4000))a1_affine(&f->world,&product,&base);else f->world=product;
    f->tag[3]=(f->tag[3]&~4u)|8u;a1_written(bone->frame,0x90);
   }
  }
  const unsigned op=bone->flags&3u;
  if(op==2){if(alternate)value_stack[depth]=*parent;else pointer_stack[depth]=parent;depth++;}
  if(op==0||op==2) {
   if(alternate){base=product;parent=&base;}else parent=a1_m(out);
  } else if(op==1) {
   if(depth){depth--;if(alternate){base=value_stack[depth];parent=&base;}else parent=pointer_stack[depth];}
   else if(i+1<count)psp_unimplemented(address,"A1 unbalanced bone hierarchy");
  }
 }
 return 1;
}

static void a1_anim_notify(uint32_t animation,unsigned acquire) {
 const uint32_t type=a1_word(animation),fn=a1_word(type+0x30);
 if(fn)a1_callback(fn,animation,acquire,0,0,0.0f,acquire?0x08945494u:0x089454C0u);
}
static void a1_interpolate(uint32_t function,uint32_t output,uint32_t left,uint32_t right,uint32_t data,float time,uint32_t return_pc);
static void a1_cached_interpolate(uint32_t output,uint32_t left,uint32_t right,uint32_t data,float time);
static uint32_t a1_reset_keys(uint32_t address,uint32_t animation) {
 A1_SCOPE_NATIVE(9,address);
 a1_interpolator *ip=a1_map(address,sizeof *ip);
 if(ip->animation)a1_anim_notify(ip->animation,0);a1_anim_notify(animation,1);
 const uint32_t *a=a1_map(animation,24),*type=a1_map(a[0],0x1c);
 ip->animation=animation;ip->time=0.0f;ip->track_stride=type[1];ip->key_stride=type[2];
 ip->rest[3]=type[3];ip->rest[4]=type[4];ip->rest[5]=type[5];ip->rest[6]=type[6];
 a1_written(address,sizeof *ip);
 const uint32_t keys=a[4],tracks=ip->tracks>0?(uint32_t)ip->tracks:0;
 for(uint32_t k=0;ip->tracks>0&&k<(uint32_t)ip->tracks;k++)
  a1_interpolate(ip->rest[5],address+0x4c+k*ip->track_stride,keys+k*ip->key_stride,
              keys+(k+tracks)*ip->key_stride,a[5],0.0f,0x08945974u);
 for(uint32_t k=0;k<tracks;k++) {
  uint32_t *pair=a1_map(address+0x4c+k*ip->track_stride,8);
  pair[0]=keys+k*ip->key_stride;pair[1]=keys+(k+tracks)*ip->key_stride;
  a1_written(address+0x4c+k*ip->track_stride,8);
 }
 ip->next_key=keys+(uint32_t)ip->tracks*ip->key_stride*2;a1_written(address,sizeof *ip);return 1;
}
int amc_callback(uint32_t fn,uint32_t interp,uint32_t data,int *keep) __attribute__((weak));
static uint32_t a1_clip_callback(uint32_t fn,uint32_t ip,uint32_t data,uint32_t return_pc){
 int keep;
 if(amc_callback&&amc_callback(fn,ip,data,&keep))return (uint32_t)keep;   /* every callback the game sets: anim_mc.h */
 return a1_callback(fn,ip,data,fn,0,0.0f,return_pc);                       /* not reached (PERF ANIM_MC cb_unknown) */
}
static uint32_t a1_advance(uint32_t address,float dt) {
 if(!(dt>0.0f))return 1;
 a1_interpolator *ip=a1_map(address,sizeof *ip);
 const uint32_t animation=ip->animation;const uint32_t *a=a1_map(animation,24);
 const float duration=((const float*)a)[3],when=ip->callback_time;
 float time=ip->time+dt;int hit=ip->time<when && when<=time,looped=0;
 ip->time=time;a1_written(address,sizeof *ip);
 if(time>duration) {
  if(!(duration>0.0f))psp_unimplemented(animation,"A1 invalid animation duration");
  do{time-=duration;hit|=when<=time;looped=1;}while(time>duration);
  a1_reset_keys(address,animation);ip->time=time;
 }
 if(!ip->next_key){time=ip->time;a1_reset_keys(address,animation);ip->time=time;}
 const uint32_t tracks=ip->tracks>0?(uint32_t)ip->tracks:0,end=a[4]+a[1]*ip->key_stride;
 uint8_t *records=tracks?a1_map(address+0x4c,tracks*ip->track_stride):0;
 uint32_t cursor=ip->next_key,which=0;
 while(cursor<end) {
  const uint32_t previous=a1_word(cursor);
  if(!(*(float*)a1_map(previous+4,4)<=ip->time))break;
  uint32_t *pair,pair_address;
  if(!tracks)psp_unimplemented(address,"A1 animation without tracks");
  do{pair_address=address+0x4c+which*ip->track_stride;pair=(uint32_t*)(records+which*ip->track_stride);if(++which==tracks)which=0;}while(pair[1]!=previous);
  pair[0]=pair[1];pair[1]=cursor;
  A1_WORK(2);
  a1_written(pair_address,8);
  cursor=ip->next_key+ip->key_stride;ip->next_key=cursor;
 }
 for(uint32_t k=0;k<tracks;k++) {
  A1_WORK(3);
  const uint32_t track=address+0x4c+k*ip->track_stride,*pair=a1_map(track,8);
  a1_interpolate(ip->rest[5],track,pair[0],pair[1],a1_word(ip->animation+20),ip->time,0x08945FA0u);
 }
 if(hit&&ip->timed_callback && !a1_clip_callback(ip->timed_callback,address,ip->timed_data,0x08945FD4u))ip->timed_callback=0;
 if(looped&&ip->loop_callback && !a1_clip_callback(ip->loop_callback,address,ip->loop_data,0x08946008u))ip->loop_callback=0;
 a1_written(address,sizeof *ip);return 1;
}

static void a1_key_blend(uint32_t output,uint32_t left,uint32_t right,float t) {
 float *d=a1_map(output,48),*a=a1_map(left,48),*b=a1_map(right,48);
 float dot=((a[2]*b[2]+a[3]*b[3])+a[4]*b[4])+a[5]*b[5];
 if(dot<0.0f){for(unsigned i=2;i<6;i++)b[i]=-b[i];dot=-dot;a1_written(right+8,16);}
 float wa=1.0f-t,wb=t;
 if(dot<0.999f){const float angle=acosf(dot),den=sinf(angle);wa=sinf(wa*angle)/den;wb=sinf(t*angle)/den;}
 for(unsigned i=2;i<6;i++)d[i]=wa*a[i]+wb*b[i];
 /* The original uses the slerp B weight, not the original fraction, for
  * these six scalar fields. Sequential stores also preserve source aliases. */
 for(unsigned i=6;i<12;i++)d[i]=a[i]+wb*(b[i]-a[i]);
 a1_written(output+8,40);
}
static void a1_key_pose(uint32_t output,uint32_t left,uint32_t right,float t) {
 float *d=a1_map(output,36),*a=a1_map(left,36),*b=a1_map(right,36);
 for(unsigned i=6;i<9;i++)d[i]=a[i]+t*(b[i]-a[i]);
 float qa[4],qb[4];memcpy(qa,a+2,16);memcpy(qb,b+2,16);
 a1_slerp(d+2,qa,qb,t);a1_written(output+8,28);
}
static void a1_key_at_time(uint32_t output,uint32_t left,uint32_t right,float time,int rich) {
 const float *a=a1_map(left,8),*b=a1_map(right,8);
 const float t=(time-a[1])/(b[1]-a[1]);
 if(rich)a1_key_blend(output,left,right,t);else a1_key_pose(output,left,right,t);
}
static void a1_interpolate(uint32_t function,uint32_t output,uint32_t left,uint32_t right,uint32_t data,float time,uint32_t return_pc) {
 switch(function){
 case 0x088E68A0u:a1_cached_interpolate(output,left,right,data,time);return;
 case 0x088E61D8u:a1_key_at_time(output,left,right,time,1);return;
 case 0x088E5FCCu:a1_key_blend(output,left,right,time);return;
 case 0x0894AE10u:a1_key_at_time(output,left,right,time,0);return;
 case 0x0894AEFCu:a1_key_pose(output,left,right,time);return;
 default:a1_callback(function,output,left,right,data,time,return_pc);return;
 }
}
static void a1_cached_interpolate(uint32_t output,uint32_t left,uint32_t right,uint32_t data,float time) {
 const uint32_t cache=a1_word(0x089ef590u);
 if(cache && !*(uint8_t*)a1_map(cache,1)) {
  const uint32_t index=a1_word(left),record=a1_word(cache+0xd0)+index*16u;
  const uint32_t *cached=a1_map(record,12);const uint32_t first=cached[1],second=cached[2];
  if(first && *(float*)a1_map(first+4,4)<time && time<*(float*)a1_map(second+4,4)){left=first;right=second;}
  else {
   const uint32_t old_sp=r_sp,scratch=(old_sp-32u)&~15u;
   uint32_t *pair=a1_map(scratch+16,8);pair[0]=left;pair[1]=right;a1_written(scratch+16,8);
   r_sp=scratch;r_t0=scratch+20;
   a1_callback(0x0888C704u,cache,index,a1_word(a1_word(data+0x24)+8),scratch+16,time,0x088E6974u);
   left=pair[0];right=pair[1];r_sp=old_sp;
  }
 }
 a1_interpolate(a1_word(a1_word(data+0x24)+0x14),output,left,right,data,time,0x088E6994u);
}

/* Fable ABA1 (diagnostic): 10-second phases, 0 the A1 tree, 1 the build's
 * previous code for the same entries (renamed a1_reference_X by
 * prepare_a1_native.py), so one run compares both. */
#ifdef SHO_ABA1
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
void a1_reference_08979C3C(void);
void a1_reference_08979AB8(void);
void a1_reference_08979B98(void);
void a1_reference_08979E28(void);
void a1_reference_08979EB8(void);
void a1_reference_089769D8(void);
void a1_reference_08976CA0(void);
void a1_reference_08976C2C(void);
void a1_reference_08976F64(void);
void a1_reference_0894A5E4(void);
void a1_reference_08949D10(void);
void a1_reference_0894588C(void);
void a1_reference_08945DDC(void);
void a1_reference_0894B1A8(void);
void a1_reference_089CE784(void);
void a1_reference_0898A92C(void);
void a1_reference_0898A7E4(void);
void a1_reference_0898A290(void);
void a1_reference_088E5FCC(void);
void a1_reference_088E61D8(void);
void a1_reference_088E68A0(void);
void a1_reference_0894AE10(void);
void a1_reference_0894AEFC(void);
void a1_reference_08945474(void);
void a1_reference_089454A0(void);
void a1_reference_088E5E60(void);
static int a1_ab_off(void){
 static int last=-1;const unsigned long long now=sceKernelGetProcessTimeWide();const int phase=(int)(now/10000000ull%2ull);
 if(phase!=last){last=phase;fprintf(stderr,"ABA1 phase=%d frame=0 us=%llu\n",phase,now);}
 return phase;
}
#define A1_REF(address) do{if(a1_ab_off()){a1_reference_##address();return;}}while(0)
#else
#define A1_REF(address) ((void)0)
#endif

/* Fable s2: the Vita animation subsystem (anim_vita.c) takes advance, pose
 * and the no-matrix pose first; this tree runs only for formats it does not
 * import. The counters report how often the old entries still ran. */
#ifdef SHO_ANIM_VITA
#include "anim_vita.h"
#define VA_COUNT(k) (va_guest_entries[k]++)
#define VA_FIRST(call) do{if(call){r_v0=1;return;}}while(0)
#else
#define VA_COUNT(k) ((void)0)
#define VA_FIRST(call) ((void)0)
#endif

/* Entry adapters are deliberately small: only arguments and consumed return
 * values cross the guest ABI. Internal calls use host objects directly. */
void psp_func_08979C3C(void){A1_REF(08979C3C);a1_entry(0x08979C3Cu);A1_SCOPE_NATIVE(0,r_a0);a1_sync(r_a0,1);}
void psp_func_08979AB8(void){A1_REF(08979AB8);a1_entry(0x08979AB8u);a1_walk(r_a0,r_a1,0);}
void psp_func_08979B98(void){A1_REF(08979B98);a1_entry(0x08979B98u);a1_walk(r_a0,0,1);}
void psp_func_08979E28(void){A1_REF(08979E28);a1_entry(0x08979E28u);a1_walk(r_a0,r_a1,2);}
void psp_func_08979EB8(void){A1_REF(08979EB8);a1_entry(0x08979EB8u);a1_sync(r_a0,0);}
void psp_func_089769D8(void){A1_REF(089769D8);a1_entry(0x089769D8u);r_v0=a1_f(a1_f(r_a0)->root)->tag[3]&3u;}
void psp_func_08976CA0(void){A1_REF(08976CA0);VA_COUNT(VA_G_08976CA0);a1_entry(0x08976CA0u);const uint32_t p=r_a0;(void)a1_world(p);r_v0=p+0x50;}
void psp_func_08976C2C(void){A1_REF(08976C2C);a1_entry(0x08976C2Cu);const uint32_t p=r_a0;a1_mark_frame(p);r_v0=p;}
void psp_func_08976F64(void){A1_REF(08976F64);a1_entry(0x08976F64u);const uint32_t p=r_a0;a1_rw_identity(&a1_f(p)->local);a1_written(p+16,64);a1_mark_frame(p);r_v0=p;}
void psp_func_0894A5E4(void){A1_REF(0894A5E4);VA_FIRST(va_pose(r_a0,(((a1_hierarchy*)a1_map(r_a0,sizeof(a1_hierarchy)))->flags&2)!=0));VA_COUNT(VA_G_0894A5E4);a1_entry(0x0894A5E4u);A1_SCOPE_NATIVE(1,r_a0);const uint32_t p=r_a0;r_v0=a1_pose(p,((a1_hierarchy*)a1_map(p,sizeof(a1_hierarchy)))->flags&2);}
void psp_func_08949D10(void){A1_REF(08949D10);VA_FIRST(va_pose(r_a0,1));VA_COUNT(VA_G_08949D10);a1_entry(0x08949D10u);r_v0=a1_pose(r_a0,1);}
void psp_func_0894588C(void){A1_REF(0894588C);VA_COUNT(VA_G_0894588C);a1_entry(0x0894588Cu);r_v0=a1_reset_keys(r_a0,r_a1);}
void psp_func_08945DDC(void){A1_REF(08945DDC);VA_FIRST(va_advance(r_a0,psp_cpu.f[12]));VA_COUNT(VA_G_08945DDC);a1_entry(0x08945DDCu);A1_SCOPE_NATIVE(2,r_a0);r_v0=a1_advance(r_a0,psp_cpu.f[12]);}
void psp_func_0894B1A8(void){A1_REF(0894B1A8);a1_entry(0x0894B1A8u);A1_SCOPE_NATIVE(10,r_a0);const uint32_t p=r_a0;a1_quat_matrix(a1_map(p,64),a1_map(r_a1,36));a1_written(p,64);}
void psp_func_089CE784(void){A1_REF(089CE784);a1_entry(0x089CE784u);A1_SCOPE_NATIVE(3,r_a0);const uint32_t p=r_a0;a1_slerp(a1_map(p&~15u,16),a1_map(r_a1&~15u,16),a1_map(r_a2&~15u,16),psp_cpu.f[12]);a1_written(p&~15u,16);r_v0=p;}
void psp_func_0898A92C(void){A1_REF(0898A92C);A1_LEAF_TAG_SAVE();a1_entry(0x0898A92Cu);A1_SCOPE_NATIVE(4,r_a0);
 const uint32_t p=r_a0,idx=a1_word(0x08d8d494),dst=a1_word(0x08d8d498+idx*4);
 uint32_t *dirty=a1_map(0x08d8d4a8,4);*dirty|=1u<<(idx&31u);a1_written(0x08d8d4a8,4);
 a1_product(a1_m(dst),a1_m(dst),a1_m(p));a1_written(dst&~15u,64);A1_LEAF_TAG_BACK();
}
void psp_func_0898A7E4(void){A1_REF(0898A7E4);A1_LEAF_TAG_SAVE();a1_entry(0x0898A7E4u);A1_SCOPE_NATIVE(5,r_a0);
 const uint32_t p=r_a0;a1_matrix shifted=*a1_m(a1_word(0x08d8d4a0));
 const float *origin=a1_map(0x08d8b580,12);for(unsigned k=0;k<3;k++)shifted.f[12+k]-=origin[k];
 a1_product(a1_m(p),&shifted,a1_m(a1_word(0x08d8d49c)));a1_written(p&~15u,64);A1_LEAF_TAG_BACK();
}
void psp_func_0898A290(void){A1_REF(0898A290);A1_LEAF_TAG_SAVE();a1_entry(0x0898A290u);
 const uint32_t idx=a1_word(0x08d8d494),dst=a1_word(0x08d8d498+idx*4);
 uint32_t *dirty=a1_map(0x08d8d4a8,4);*dirty|=1u<<(idx&31u);a1_written(0x08d8d4a8,4);
 a1_identity(a1_m(dst));a1_written(dst&~15u,64);A1_LEAF_TAG_BACK();
}
void psp_func_088E5FCC(void){A1_REF(088E5FCC);a1_entry(0x088E5FCCu);a1_key_blend(r_a0,r_a1,r_a2,psp_cpu.f[12]);}
void psp_func_088E61D8(void){A1_REF(088E61D8);a1_entry(0x088E61D8u);a1_key_at_time(r_a0,r_a1,r_a2,psp_cpu.f[12],1);}
void psp_func_088E68A0(void){A1_REF(088E68A0);a1_entry(0x088E68A0u);a1_cached_interpolate(r_a0,r_a1,r_a2,r_a3,psp_cpu.f[12]);}
void psp_func_0894AE10(void){A1_REF(0894AE10);a1_entry(0x0894AE10u);a1_key_at_time(r_a0,r_a1,r_a2,psp_cpu.f[12],0);}
void psp_func_0894AEFC(void){A1_REF(0894AEFC);a1_entry(0x0894AEFCu);a1_key_pose(r_a0,r_a1,r_a2,psp_cpu.f[12]);}
void psp_func_08945474(void){A1_REF(08945474);a1_entry(0x08945474u);a1_anim_notify(r_a0,1);}
void psp_func_089454A0(void){A1_REF(089454A0);a1_entry(0x089454A0u);a1_anim_notify(r_a0,0);}
void psp_func_088E5E60(void){A1_REF(088E5E60);a1_entry(0x088E5E60u);const uint32_t p=r_a0;a1_scaled_key_matrix(a1_map(p,64),a1_map(r_a1,48));a1_written(p,64);}
/* anim_mc (round 2): the engine's entries as plain C for native callers (vita_game/anim_mc). */
int sho_anim_clock(uint32_t ip,float dt){
#ifdef SHO_ANIM_VITA
 if(va_advance(ip,dt))return 1;
 VA_COUNT(VA_G_08945DDC);
#endif
 a1_entry(0x08945DDCu);return (int)a1_advance(ip,dt);
}
void sho_anim_clip_start(uint32_t ip,uint32_t anim){a1_entry(0x0894588Cu);(void)a1_reset_keys(ip,anim);}
void sho_anim_pose(uint32_t h){
 const int alt=(((a1_hierarchy*)a1_map(h,sizeof(a1_hierarchy)))->flags&2)!=0;
#ifdef SHO_ANIM_VITA
 if(va_pose(h,alt))return;
 VA_COUNT(VA_G_0894A5E4);
#endif
 a1_entry(0x0894A5E4u);(void)a1_pose(h,alt);
}
void sho_anim_interpolate(uint32_t fn,uint32_t out,uint32_t left,uint32_t right,uint32_t data,float time){a1_interpolate(fn,out,left,right,data,time,0x08945B2Cu);}
uint32_t sho_frame_ltm(uint32_t frame){(void)a1_world(frame);return frame+0x50u;}
