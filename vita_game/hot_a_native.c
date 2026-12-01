/* Hot group A (fable/native-hot): the per-atomic render path and the two
 * tree links on host structures.
 *
 * Measured street shares (run-stfix1, prof.log, ms per second) and what stood
 * there before this file. None of these was still generated MIPS except
 * 08964E4C; they were C that fetched every field through a guest address:
 *   0896E108 10.8  skin_c.inc host version  + 0898A1E8 1.1 + 0898A92C 2.5 + 0898A8EC 0.6
 *   0896E3E0  4.8, 08969EE8 4.1, 0896A2C0 3.6, 0896A25C 1.0  skin_c.inc, per-field scn_r32/scn_w32
 *   0895A32C  4.9  pipeline_native.c, one translate + write mark per word
 *   089650FC  3.9  light_native.c, per-field a2_word (it is the camera's sector list)
 *   08964E4C  2.1  generated, + 08963CA4 0.9 generated
 *
 * What changed: one host pointer per object, guest layouts as structs, one
 * write mark per block, GU state straight into ngu (the libgu leaves were
 * only ngu calls already), push + multiply + pop of the LTM as one host
 * product. No GE word is built or read here.
 *
 * What stays guest memory, and why (readers):
 *  - 08D8D3E0..47C ambient, 08D856B0.. light counters, GS+196.. enable caches:
 *    the mesh code and 0897E100 read them (skin_b.inc, world_draw_native.c).
 *  - the light's stamp (+60) and the engine's stamp (+10): the game's guard
 *    against lighting an atomic twice from one light.
 *  - the matrix stack 08D8D498: 0898A534 flushes it, every renderer reads it.
 *  - M000 rows and the ambient VFPU leftovers: the original leaves them for
 *    guest code that runs next (skin_c.inc header); they are outputs here,
 *    not working storage.
 *  - tie records and the sector array: 0896E3E0, 089655D0 read them.
 * Guest calls that stay: T[0..8] of the pipeline node, the free list, the
 * object sync callbacks, 08979EB8 (the frame tree).
 *
 * Each fix below at 0 calls native_reference_X: the entry that build.py
 * renamed, i.e. exactly the code that ran before this file. */
#include "a2_host.h"
#include "a1_math.h"
#include "ngu_calls.h"
#include <psprecomp/vfpu.h>
#include <stddef.h>

#ifndef SHO_FIX_HOT_A_LIGHTS
#define SHO_FIX_HOT_A_LIGHTS 1        /* 0896E3E0 08969EE8 0896A2C0 0896A25C */
#endif
#ifndef SHO_FIX_HOT_A_CALLBACK
#define SHO_FIX_HOT_A_CALLBACK 1      /* 0896E108 */
#endif
#ifndef SHO_FIX_HOT_A_PIPELINE
#define SHO_FIX_HOT_A_PIPELINE 1      /* 0895A32C */
#endif
#ifndef SHO_FIX_HOT_A_CAMERA_LINK
#define SHO_FIX_HOT_A_CAMERA_LINK 1   /* 08963B00 089650FC */
#endif
#ifndef SHO_FIX_HOT_A_LIGHT_TIE
#define SHO_FIX_HOT_A_LIGHT_TIE 1     /* 08964E4C */
#endif
/* NRW (nrw.h, nrw_walk.c): the 0896E108 seam and the PERF NRW_OLD counters;
 * nothing runs without ux0:data/sho_native/nrw.txt. SHO_NRW=0 builds: none. */
#ifndef SHO_NRW_OFF
#include "nrw.h"
#define HOT_NRW SHO_FIX_HOT_A_CALLBACK
#else
#define HOT_NRW 0
#define NRW_OLD_HIT(id) ((void)0)
#endif

void native_reference_0896E3E0(void),native_reference_08969EE8(void),native_reference_0896A2C0(void),native_reference_0896A25C(void);
void native_reference_0896E108(void),native_reference_0895A32C(void);
void native_reference_08963B00(void),native_reference_089650FC(void),native_reference_08964E4C(void);
uint32_t sho_world_link_world_sphere(uint32_t object);   /* world_link_native.c (0895AB4C) */
extern uint64_t sho_game_pipeline_calls;

/* Sampler tag: a body publishes itself and gives the caller's tag back. A
 * guest callee publishes itself and does not, so the tag is put back after it. */
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
extern volatile uint32_t sho_prof_fn;
#define HOT_TAG(a) const uint32_t hot_owner=sho_prof_fn;sho_prof_fn=(a)
#define HOT_BACK() (sho_prof_fn=hot_owner)
#define HOT_KEEP() const uint32_t hot_keep=sho_prof_fn
#define HOT_KEPT() (sho_prof_fn=hot_keep)
#else
#define HOT_TAG(a) ((void)0)
#define HOT_BACK() ((void)0)
#define HOT_KEEP() ((void)0)
#define HOT_KEPT() ((void)0)
#endif

/* ---- guest layouts ------------------------------------------------------ */
typedef struct {uint32_t next,prev;} hot_link;
typedef struct {
 uint8_t tag[4];uint32_t head[19];
 float right[4],up[4],at[4],pos[4];
 hot_link attachments;uint32_t child,sibling,root;
} hot_frame;
_Static_assert(offsetof(hot_frame,right)==0x50&&offsetof(hot_frame,at)==0x70&&offsetof(hot_frame,pos)==0x80&&offsetof(hot_frame,root)==0xa0,"frame");
typedef struct {
 uint8_t kind,subtype,flags,priv;uint32_t frame,head[3];
 float radius,colour[4],cone;
 hot_link ties,world;uint16_t stamp,pad;
} hot_light;
_Static_assert(offsetof(hot_light,radius)==20&&offsetof(hot_light,colour)==24&&offsetof(hot_light,ties)==44&&offsetof(hot_light,world)==52&&offsetof(hot_light,stamp)==60,"light");
typedef struct {float exponent,att[3];} hot_light_plugin;
typedef struct {
 uint8_t kind,subtype,flags,priv;uint32_t frame,head[4],geometry;
 float local[4],world[4];uint32_t mid[3],render,state,tail[4];
 uint16_t stamp,light_mask;hot_link sectors;uint32_t pipeline;
} hot_atomic;
_Static_assert(offsetof(hot_atomic,geometry)==24&&offsetof(hot_atomic,render)==72&&offsetof(hot_atomic,stamp)==96&&offsetof(hot_atomic,light_mask)==98&&offsetof(hot_atomic,sectors)==100&&offsetof(hot_atomic,pipeline)==108,"atomic");
typedef struct {uint32_t head[2],flags;uint16_t locked,pad;uint32_t a;int32_t meshes;uint32_t mid[15],header,entry;} hot_geometry;
_Static_assert(offsetof(hot_geometry,meshes)==20&&offsetof(hot_geometry,header)==84&&offsetof(hot_geometry,entry)==88,"geometry");
typedef struct {uint32_t a;uint16_t meshes,serial;} hot_header;
typedef struct {uint32_t next,prev,mid[5];uint16_t serial,pad;} hot_entry;
_Static_assert(offsetof(hot_entry,serial)==28,"entry");
/* the game's tie: +0 sector's list, +8 owner, +12 owner's list, +20 sector */
typedef struct {hot_link sector_list;uint32_t owner;hot_link owner_list;uint32_t sector;} hot_tie;
/* split tree: type < 0 a leaf */
typedef struct {int32_t type;float split;uint32_t left,right;float lo,hi;} hot_node;
typedef struct {float n[3],d;uint8_t pick[3],pad;} hot_plane;
_Static_assert(sizeof(hot_plane)==20,"plane");
typedef struct {uint32_t sectors,capacity,count,world,a,b,sync;} hot_camera_ext;
typedef struct {uint32_t plugin,max,a,count,used,prev;} hot_light_state;

#define HOT_RW 0x08CF8634u          /* engine: +0 camera, +4 world, +10 u16 stamp, vtable */
#define HOT_RW_OFF 0x08D8D470u
#define HOT_FLAGS 0x08CF8298u
#define HOT_LIGHT_STATE 0x08D856B0u
#define HOT_AMBIENT 0x08D8D3E0u     /* rgba, then r g b w at +16, on at +0x9C */
#define HOT_AMBIENT_BYTES 0xA0u
#define HOT_GS 0x08D8B3F8u          /* render-state block */
#define HOT_GS_BYTES 0x300u
#define HOT_GS_LIGHTING 196u        /* state number, on flag at +4 */
#define HOT_GS_SLOT 204u            /* per GE light: state number, on flag; 8 bytes */
#define HOT_GS_ORIGIN 392u          /* 08D8B580: camera origin */
#define HOT_MS_INDEX 0x08D8D494u    /* matrix stack: index, then tops at +4, dirty at +0x14 */
#define HOT_MS_BYTES 0x18u
#define HOT_PI 3.14159274f

static const uint8_t hot_zero[256] __attribute__((aligned(16)));
/* A guest object for reading; unmapped reads as zero, as the guest loads do. */
static inline const void *hot_obj(uint32_t address,uint32_t bytes){
 const void *p=psp_mem_read_ptr(address,bytes);
 return p?p:hot_zero;
}
static inline uint32_t hot_word(uint32_t address){
 const uint32_t *p=hot_obj(address,4);
 return *p;
}
static inline uint32_t hot_trunc(float v){   /* trunc.w.s */
 if(v!=v||v>=2147483648.0f)return 0x7FFFFFFFu;
 if(v< -2147483648.0f)return 0x80000000u;
 return (uint32_t)(int32_t)v;
}
/* 08976CA0: the frame with its matrices current. The tree may be dirty; the
 * pointer stays good, and the matrices are read after the sync. */
static inline const hot_frame *hot_frame_current(uint32_t frame){
 const hot_frame *f=hot_obj(frame,sizeof *f);
 const uint32_t root=f->root;
 const uint8_t *r=hot_obj(root,4);
 if(r[3]&1u){HOT_KEEP();r_a0=root;psp_func_08979EB8();HOT_KEPT();}
 return f;
}
/* a guest function through the dispatcher, the caller's return address and tag kept */
static __attribute__((unused)) uint32_t hot_guest(uint32_t fn,uint32_t a0,uint32_t a1,uint32_t a2){
 const uint32_t ra=r_ra;HOT_KEEP();
 r_a0=a0;r_a1=a1;r_a2=a2;r_ra=0;psp_dispatch(fn);r_ra=ra;
 HOT_KEPT();
 return r_v0;
}

/* ======================================================================
 * lighting
 * ==================================================================== */
#if SHO_FIX_HOT_A_LIGHTS||SHO_FIX_HOT_A_CALLBACK
typedef struct {uint32_t rgba,pad0[3];float colour[4];uint32_t pad1[31],on;} hot_ambient;
_Static_assert(offsetof(hot_ambient,colour)==16&&offsetof(hot_ambient,on)==0x9C,"ambient");
typedef struct {uint8_t *gs;hot_light_state *state;hot_ambient *ambient;} hot_lighting;
static inline void hot_lighting_open(hot_lighting *g){
 g->gs=a2_span(HOT_GS,HOT_GS_BYTES);
 g->state=a2_span(HOT_LIGHT_STATE,sizeof *g->state);
 g->ambient=a2_span(HOT_AMBIENT,HOT_AMBIENT_BYTES);
}
/* The stores above went through raw pointers: one mark per block. */
static inline void hot_lighting_close(void){
 psp_mem_mark_write(HOT_GS+HOT_GS_LIGHTING,HOT_GS_BYTES-HOT_GS_LIGHTING);
 psp_mem_mark_write(HOT_LIGHT_STATE,sizeof(hot_light_state));
 psp_mem_mark_write(HOT_AMBIENT,HOT_AMBIENT_BYTES);
}
static inline uint32_t hot_gs_word(const hot_lighting *g,uint32_t offset){uint32_t v;memcpy(&v,g->gs+offset,4);return v;}
static inline void hot_gs_store(const hot_lighting *g,uint32_t offset,uint32_t v){memcpy(g->gs+offset,&v,4);}
/* sceGuEnable/Disable: state n is ngu_set_enable(n) except 2, 20, 21 (skin_b.inc skb_gu_native) */
static void hot_gu_enable(uint32_t state,int on){
 if(state<20u&&state!=2u){ngu_set_enable((int)state,on);return;}
 HOT_KEEP();r_a0=state;
 if(on)psp_func_0898255C();else psp_func_08982578();
 HOT_KEPT();
}
/* a cached on flag against the wanted value */
static inline void hot_gu_flag(const hot_lighting *g,uint32_t state,int want){
 const uint32_t on=hot_gs_word(g,state+4u);
 if(want?!on:on!=0u){hot_gu_enable(hot_gs_word(g,state),want);hot_gs_store(g,state+4u,want?1u:0u);}
}
/* 08969E4C: lighting on when asked and a light or the ambient is in use */
static inline void hot_lighting_enable(const hot_lighting *g,uint32_t on,uint32_t mask){
 g->ambient->on&=mask;
 hot_gu_flag(g,HOT_GS_LIGHTING,on&&(g->state->used|g->ambient->on));
}
/* 0896A1F4: GE light i in use and enabled */
static inline void hot_slot_on(const hot_lighting *g,uint32_t i){
 const uint32_t at=HOT_GS_SLOT+i*8u;
 g->state->used|=1u<<(i&31u);
 if(!hot_gs_word(g,at+4u))hot_gu_enable(hot_gs_word(g,at),1);
 hot_gs_store(g,at+4u,1u);
}
/* 0896A25C: GE light i no longer in use */
static inline void hot_slot_off(const hot_lighting *g,uint32_t i){
 const uint32_t at=HOT_GS_SLOT+i*8u;
 g->state->used&=~(1u<<(i&31u));
 if(hot_gs_word(g,at+4u))hot_gu_enable(hot_gs_word(g,at),0);
 hot_gs_store(g,at+4u,0u);
}
/* 0896A2C0: one light into GE light `slot`. ngu reads the two vectors from
 * guest memory, so they go in a frame below sp (position, then direction). */
static void hot_light_to_slot(const hot_lighting *g,uint32_t address,uint32_t slot){
 const hot_light *light=hot_obj(address,sizeof *light);
 float vectors[6]={0.0f,0.0f,0.0f,0.0f,0.0f,0.0f};
 if(light->frame){
  const hot_frame *f=hot_frame_current(light->frame);
  memcpy(vectors,f->pos,12);
  vectors[3]=f->at[0];vectors[4]=f->at[1];vectors[5]=f->at[2];
 }
 vectors[3]=-vectors[3];vectors[4]=-vectors[4];vectors[5]=-vectors[5];
 uint32_t c[4];
 for(unsigned i=0;i<4;i++)c[i]=hot_trunc(light->colour[i]*255.0f)&0xFFu;
 const uint32_t colour=(c[1]<<8|c[0])|(c[3]<<24|c[2]<<16),type=light->subtype;
 uint32_t ambient=0,diffuse=colour;
 float scale;
 if(type==2u){g->ambient->on=0;ambient=colour;diffuse=0;scale=0.0f;}
 else if(type==1u)scale=0.0f;
 else scale=1.0f/light->radius;
 float origin[3];memcpy(origin,g->gs+HOT_GS_ORIGIN,12);
 for(unsigned i=0;i<3;i++)vectors[i]=vectors[i]-origin[i];
 const hot_light_plugin *plugin=hot_obj(address+g->state->plugin,sizeof *plugin);
 const float att0=plugin->att[0],att1=plugin->att[1]*scale,att2=(plugin->att[2]*scale)*scale;
 const uint32_t sp=r_sp,frame=sp-32u;
 r_sp=frame;
 memcpy(a2_span(frame,sizeof vectors),vectors,sizeof vectors);a2_mark(frame,sizeof vectors);
 const int l=(int)slot;
 ngu_light_color(l,0,ambient);ngu_light_color(l,1,diffuse);ngu_light_att(l,att0,att1,att2);
 if(type==0x80u){
  ngu_light(l,1,2,frame);
  ngu_light_spot(l,0.0f,cosf(HOT_PI),frame);
 }else if(type==2u)ngu_light(l,0,1,frame);
 else if(type==1u)ngu_light(l,0,2,frame+12u);
 else{
  const float exponent=type==0x82u?plugin->exponent:0.0f;
  ngu_light(l,2,2,frame);
  HOT_KEEP();r_a0=address;psp_func_0895DAD0();HOT_KEPT();   /* the cone angle */
  ngu_light_spot(l,exponent,cosf(psp_cpu.f[0]),frame+12u);
 }
 r_sp=sp;
}
/* The ambient sum into bytes, with what the original's VFPU sequence leaves.
 * Numbers other than zero and normal ones take that sequence itself. */
static void hot_ambient_pack(hot_ambient *a){
 uint32_t in[4],packed=0;int plain=1;
 memcpy(in,a->colour,16);
 for(unsigned i=0;i<4;i++){const uint32_t e=in[i]&0x7F800000u;plain&=e!=0x7F800000u&&(e||!(in[i]&0x7FFFFFFFu));}
 plain&=psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS]==0xE4u&&psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT]==0xE4u&&psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD]==0u;
 if(!plain){
  psp_lv_q(0,HOT_AMBIENT+16u);psp_vunary(PSP_VU_ONE,4,0,3);psp_vimm(8,255.0f);psp_vmin(0,4,0,3);
  psp_sv_q(0,HOT_AMBIENT+16u);psp_vscl(0,0,8,4);psp_vf2i(0,0,1,23,4);psp_vi2x(4,0,0,4);
  a->rgba=psp_mfv(4);
  return;
 }
 uint32_t q[4];
 for(unsigned i=0;i<3;i++)if(!(a->colour[i]<1.0f))a->colour[i]=1.0f;
 for(unsigned i=0;i<4;i++){
  const double t=(double)(a->colour[i]*255.0f)*8388608.0;   /* vf2iz 23: to zero, saturating */
  q[i]=t>2147483647.0?0x7FFFFFFFu:t<=-2147483648.0?0x80000000u:(uint32_t)(int32_t)t;
  const int32_t v=(int32_t)q[i]<0?0:(int32_t)q[i];   /* vi2uc */
  packed|=((uint32_t)(v>>23)&0xFFu)<<(8u*i);
 }
 for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[i],&q[i],4);
 memcpy(&psp_cpu.v[4],&packed,4);
 psp_cpu.v[5]=1.0f;psp_cpu.v[6]=1.0f;psp_cpu.v[8]=255.0f;
 a->rgba=packed;
}
/* 08969EE8: directional lights of the world matching `mask` into GE slots,
 * ambient ones summed; 1 when any matched. */
static uint32_t hot_world_lights(const hot_lighting *g,uint32_t mask){
 hot_ambient *a=g->ambient;hot_light_state *s=g->state;
 const uint32_t world=hot_word(hot_word(HOT_RW)+4u),head=world+60u;
 a->colour[0]=a->colour[1]=a->colour[2]=0.0f;a->colour[3]=1.0f;
 a->rgba=0;a->on=0;s->count=0;s->used=0;
 uint32_t any=0;
 for(uint32_t link=hot_word(head);link!=head;link=hot_word(link)){
  const uint32_t address=link-offsetof(hot_light,world);
  if(!address)continue;
  const hot_light *light=hot_obj(address,sizeof *light);
  if(!(light->flags&mask))continue;
  if(light->subtype==1u){
   hot_light_to_slot(g,address,s->count);
   const uint32_t slot=s->count;
   s->count=slot+1u;
   hot_slot_on(g,slot);
  }else if(light->subtype==2u){
   for(unsigned i=0;i<3;i++)a->colour[i]+=light->colour[i];
   a->on=1;
  }
  any=1;
 }
 if(a->on)hot_ambient_pack(a);
 return any;
}
/* 0896A09C and the range test of 0896E3E0, for the local lights of the sectors
 * the atomic touches. */
static inline uint32_t hot_local_light(const hot_lighting *g,uint32_t atomic,uint32_t address){
 const hot_light *light=hot_obj(address,sizeof *light);
 const float *at=hot_frame_current(light->frame)->pos;
 const float *sphere=a2_span(sho_world_link_world_sphere(atomic),16);
 const float dx=sphere[0]-at[0],dy=sphere[1]-at[1],dz=sphere[2]-at[2];
 const float d2=(dx*dx+dy*dy)+dz*dz,reach=sphere[3]+light->radius;
 if(!(d2<reach*reach))return 0;
 hot_light_state *s=g->state;
 const uint32_t slot=s->count;
 if(slot<s->max&&!(light->radius==0.0f)){
  hot_light_to_slot(g,address,slot);
  const uint32_t c=s->count;
  s->count=c+1u;
  hot_slot_on(g,c);
 }
 return 1;
}
/* 0896E3E0: a0 = atomic */
static void hot_atomic_lights(uint32_t address){
 hot_lighting g;hot_lighting_open(&g);
 if(hot_word(HOT_FLAGS)&1u){hot_gu_flag(&g,HOT_GS_LIGHTING,0);hot_lighting_close();return;}
 const hot_atomic *atomic=hot_obj(address,sizeof *atomic);
 const hot_geometry *geometry=hot_obj(atomic->geometry,sizeof *geometry);
 const uint32_t rw=hot_word(HOT_RW);
 if(!(geometry->flags&0x20u)||!hot_word(rw+4u)){hot_lighting_enable(&g,0,1u);hot_lighting_close();return;}
 g.state->prev=0xFFFFFFFFu;   /* 08969ED8 */
 uint32_t used=hot_world_lights(&g,atomic->light_mask&0xFFu);
 uint16_t *stamp=a2_span(rw+10u,2);
 ++*stamp;a2_mark(rw+10u,2);
 const uint32_t sectors=address+offsetof(hot_atomic,sectors);
 for(uint32_t s=hot_word(sectors);s!=sectors;s=hot_word(s)){
  const uint32_t lights=hot_word(s+8u)+64u;   /* the tie's sector: its light list */
  for(uint32_t n=hot_word(lights);n!=lights;n=hot_word(n)){
   const uint32_t light_address=hot_word(n+8u);
   if(!light_address)continue;
   hot_light *light=psp_mem_ptr(light_address,sizeof *light);
   if(!light||light->stamp==*stamp||!((atomic->light_mask&0xFFu)&light->flags))continue;
   light->stamp=*stamp;a2_mark(light_address+offsetof(hot_light,stamp),2);
   used|=hot_local_light(&g,address,light_address);
  }
 }
 /* 08969D9C: lights used last time and not now go off */
 hot_light_state *s=g.state;
 const uint32_t off=~s->used&s->prev;
 if(off)for(uint32_t i=0;i<s->max;i++)if((1u<<(i&31u))&off)hot_slot_off(&g,i);
 s->prev=s->used;
 hot_lighting_enable(&g,used,1u);
 hot_lighting_close();
}
#endif

#if SHO_VRW
/* the Vita RenderWare driver (vrw17): a model's lights go to the driver
 * through the boundary (vrw_game.c reads them, writes nothing); the GE light setup is not run */
int vrw_game_atomic_lights(uint32_t atomic);
#define HOT_ATOMIC_LIGHTS(a) ((void)vrw_game_atomic_lights(a))
#else
#define HOT_ATOMIC_LIGHTS(a) hot_atomic_lights(a)
#endif
#if SHO_FIX_HOT_A_LIGHTS
void psp_func_0896E3E0(void){
 HOT_TAG(0x0896E3E0u);const uint32_t ra=r_ra;
 HOT_ATOMIC_LIGHTS(r_a0);
 r_ra=ra;HOT_BACK();
}
void psp_func_08969EE8(void){
 HOT_TAG(0x08969EE8u);const uint32_t ra=r_ra;
 hot_lighting g;hot_lighting_open(&g);
 r_v0=hot_world_lights(&g,r_a0&0xFFu);
 hot_lighting_close();
 r_ra=ra;HOT_BACK();
}
void psp_func_0896A2C0(void){
 HOT_TAG(0x0896A2C0u);const uint32_t ra=r_ra;
 hot_lighting g;hot_lighting_open(&g);
 hot_light_to_slot(&g,r_a0,r_a1);
 hot_lighting_close();
 r_ra=ra;r_v0=1;HOT_BACK();
}
void psp_func_0896A25C(void){
 HOT_TAG(0x0896A25Cu);const uint32_t ra=r_ra;
 hot_lighting g;hot_lighting_open(&g);
 hot_slot_off(&g,r_a0);
 hot_lighting_close();
 r_ra=ra;HOT_BACK();
}
#else
void psp_func_0896E3E0(void){native_reference_0896E3E0();}
void psp_func_08969EE8(void){native_reference_08969EE8();}
void psp_func_0896A2C0(void){native_reference_0896A2C0();}
void psp_func_0896A25C(void){native_reference_0896A25C();}
#endif

/* ======================================================================
 * 0896E108: the atomic render callback (a0 node, a1 params)
 * ==================================================================== */
#if SHO_FIX_HOT_A_CALLBACK
static inline void hot_call(uint32_t target,uint32_t ret){
 HOT_KEEP();r_ra=ret;psp_dispatch(target);HOT_KEPT();
}
/* Push, then top *= the LTM with the right column (0, 0, 0, 1). One product
 * from the old top into the new one: the copy 0898A1E8 makes and the multiply
 * 0898A92C does in place, in the same order of operations. The LTM rows stay
 * in M000 for the guest code that follows. */
static inline void hot_push_ltm(const float *ltm){
 uint32_t *ms=a2_span(HOT_MS_INDEX,HOT_MS_BYTES);
 const uint32_t index=ms[0],top=ms[1+index];
 const a1_matrix *from=a2_span(top&~15u,sizeof *from);
 a1_matrix *to=a2_span((top+64u)&~15u,sizeof *to);
 a1_matrix m;memcpy(&m,ltm,sizeof m);
 m.word[3]=m.word[7]=m.word[11]=0;m.word[15]=0x3F800000u;
 for(unsigned row=0;row<4;row++)for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[row*32u+i],&m.word[row*4u+i],4);
 a1_product(to,from,&m);
 ms[1+index]=top+64u;ms[5]|=1u<<(index&31u);
 a2_mark((top+64u)&~15u,sizeof *to);a2_mark(HOT_MS_INDEX,HOT_MS_BYTES);
}
/* 0898A8EC */
static inline void hot_pop(void){
 uint32_t *ms=a2_span(HOT_MS_INDEX,HOT_MS_BYTES);
 const uint32_t index=ms[0];
 ms[1+index]-=64u;ms[5]|=1u<<(index&31u);
 a2_mark(HOT_MS_INDEX,HOT_MS_BYTES);
}
/* to the front of the resource list */
static inline void hot_lru_front(hot_entry *e,uint32_t address){
 const uint32_t rw=hot_word(HOT_RW),slot=rw+hot_word(HOT_RW_OFF)+36u;
 const uint32_t head=hot_word(slot),next=e->next,prev=e->prev;
 hot_link *before=a2_span(prev,sizeof *before),*after=a2_span(next,sizeof *after);
 before->next=next;a2_mark(prev,4);
 after->prev=prev;a2_mark(next+4u,4);
 /* the head is read after the unlink: it may have been the neighbour */
 hot_link *h=a2_span(head,sizeof *h);
 const uint32_t first=h->next;
 e->next=first;e->prev=head;a2_mark(address,8);
 hot_link *old=a2_span(first,sizeof *old);
 old->prev=address;a2_mark(first+4u,4);
 h->next=address;a2_mark(head,4);
}
/* The resource entry: the serial check, the instance or reinstance (T[0], sp
 * lowered by the node's frame) and the LRU relink. *ok 0: the first instance
 * failed. Running it again changes nothing (the NRW prepare runs it first). */
static uint32_t hot_entry_ready(uint32_t node,uint32_t atomic_address,uint32_t geometry_address,hot_geometry *geo,uint32_t header,const hot_header *head,int *ok){
 const uint32_t sp=r_sp;
 uint32_t entry=geo->entry;
 if(entry&&!(geo->flags&0x1000000u)&&((const hot_entry*)hot_obj(entry,sizeof(hot_entry)))->serial!=head->serial){
  HOT_KEEP();r_ra=0x0896E1A0u;r_a0=entry;psp_func_089941AC();HOT_KEPT();   /* serial changed: free the instance */
  entry=0;
 }
 const uint32_t *table=hot_obj(hot_word(node+20u),36u),frame=sp-80u;
 r_sp=frame;*ok=1;
#define HOT_INSTANCE(ret) do{ \
  r_a0=atomic_address;r_a1=geometry_address;r_a2=geometry_address+88u;r_a3=header; \
  r_t0=table[1];r_t1=table[2];r_t2=table[3];r_t3=table[4]; \
  a2_store_word(frame,table[5]);hot_call(table[0],ret);}while(0)
 if(!entry){
  HOT_INSTANCE(0x0896E1DCu);
  entry=r_v0;
  if(!entry){r_sp=sp;*ok=0;return 0;}
  geo->locked=0;a2_mark(geometry_address+12u,2);
 }else{
  if(geo->flags&0x10000u){   /* reinstance */
   geo->flags&=0xFFFEFFFFu;a2_mark(geometry_address+8u,4);
   HOT_INSTANCE(0x0896E250u);
   entry=r_v0;
  }
  hot_entry *e=psp_mem_ptr(entry,sizeof *e);
  if(e&&e->next)hot_lru_front(e,entry);
 }
#undef HOT_INSTANCE
 r_sp=sp;
 return entry;
}
/* 0 = the geometry does not map, before any side effect */
static int hot_callback(void){
 const uint32_t node=r_a0,ra=r_ra,sp=r_sp;
 const uint32_t atomic_address=hot_word(r_a1);
 const hot_atomic *atomic=hot_obj(atomic_address,sizeof *atomic);
 const uint32_t geometry_address=atomic->geometry;
 hot_geometry *geo=psp_mem_ptr(geometry_address,sizeof *geo);
 if(!geo)return 0;
 if(geo->meshes<=0){r_v0=1;return 1;}
 const uint32_t header=geo->header;
 const hot_header *head=hot_obj(header,sizeof *head);
 if(!head->meshes){r_v0=1;return 1;}
 int ok;
 const uint32_t entry=hot_entry_ready(node,atomic_address,geometry_address,geo,header,head,&ok);
 if(!ok){r_sp=sp;r_ra=ra;r_v0=0;return 1;}
 const uint32_t *table=hot_obj(hot_word(node+20u),36u);
 r_sp=sp-80u;
 if(table[6])NRW_OLD_HIT(table[6]==0x08952724u?NRW_OLD_SPARE0:NRW_OLD_0896C14C);   /* spare0: the skin palette 08951530 */
 if(table[7])NRW_OLD_HIT(NRW_OLD_0896E3E0);
 if(table[6]){   /* T[6]: may the atomic be lit */
  r_a0=atomic_address;r_a1=entry;r_a2=header;hot_call(table[6],0x0896E2F4u);
  if(!r_v0){
   HOT_KEEP();r_ra=0x0896E318u;r_a0=entry;psp_func_089941AC();HOT_KEPT();
   r_sp=sp;r_ra=ra;r_v0=0;return 1;
  }
 }
 if(table[7]==0x0896E3E0u){   /* the usual T[7] needs no dispatch */
#if SHO_FIX_HOT_A_LIGHTS
  HOT_KEEP();
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
  sho_prof_fn=0x0896E3E0u;
#endif
  HOT_ATOMIC_LIGHTS(atomic_address);HOT_KEPT();
#else
  r_a0=atomic_address;hot_call(table[7],0x0896E32Cu);
#endif
 }else if(table[7]){r_a0=atomic_address;hot_call(table[7],0x0896E32Cu);}
 const hot_frame *f=hot_frame_current(atomic->frame);
 uint32_t ltm_flags;memcpy(&ltm_flags,&f->right[3],4);
 const uint32_t keep=ltm_flags&0x20000u;
 if(!keep)hot_push_ltm(f->right);
 if(table[8]){   /* T[8] render */
  r_a0=entry;r_a1=atomic_address;r_a2=1;r_a3=geo->flags;hot_call(table[8],0x0896E3A8u);
 }
 if(!keep)hot_pop();
 r_sp=sp;r_ra=ra;r_v0=1;
 return 1;
}
#if HOT_NRW
/* NRW (nrw_walk.c): the unit at this node. The walk gets the two guest halves
 * as hooks: the entry + LTM sync, and the whole node (compare mode). */
extern int (*nrw_walk_guest_prepare)(nrw_unit_info *info);
extern uint32_t (*nrw_walk_guest_node)(void);
static uint32_t hot_nrw_regs[4];   /* a0 a1 ra sp at the node's entry */
static int hot_nrw_prepare(nrw_unit_info *info){
 hot_geometry *geo=psp_mem_ptr(info->geometry,sizeof *geo);
 if(!geo)return 0;
 int ok;
 const uint32_t entry=hot_entry_ready(info->node,info->atomic,info->geometry,geo,info->header,hot_obj(info->header,sizeof(hot_header)),&ok);
 if(!ok||!entry)return 0;
 /* the skin pipeline's T[6] 08952724 builds the bone palette (08951530) the
  * skinned render reads: it stays guest, here (same inputs, same palette when
  * the guest node runs it again). Static T[6] 0896C14C is nothing for what
  * the walk classifies native. */
 if(info->table[6]==0x08952724u){
  const uint32_t sp=r_sp;
  NRW_OLD_HIT(NRW_OLD_SPARE5);   /* PERF NRW_OLD 08951530_prepare: by design, not a node run */
  r_sp=sp-80u;r_a0=info->atomic;r_a1=entry;r_a2=info->header;hot_call(info->table[6],0x0896E2F4u);
  r_sp=sp;
  if(!r_v0)return 0;
 }
 (void)hot_frame_current(info->frame);
 return 1;
}
static uint32_t hot_nrw_guest(void){
 r_a0=hot_nrw_regs[0];r_a1=hot_nrw_regs[1];r_ra=hot_nrw_regs[2];r_sp=hot_nrw_regs[3];
 NRW_OLD_HIT(NRW_OLD_0896E108);
 if(!hot_callback())native_reference_0896E108();
 return r_v0;
}
static __attribute__((noinline,cold)) int hot_nrw_unit(void){
 const uint32_t regs[4]={r_a0,r_a1,r_ra,r_sp},outer[4]={hot_nrw_regs[0],hot_nrw_regs[1],hot_nrw_regs[2],hot_nrw_regs[3]};
 memcpy(hot_nrw_regs,regs,sizeof regs);
 nrw_walk_guest_prepare=hot_nrw_prepare;nrw_walk_guest_node=hot_nrw_guest;
 uint32_t result=0;
 const int done=nrw_walk_atomic(regs[0],hot_word(regs[1]),&result)==NRW_DONE;
 memcpy(hot_nrw_regs,outer,sizeof outer);
 r_a0=regs[0];r_a1=regs[1];r_ra=regs[2];r_sp=regs[3];
 if(done)r_v0=result;
 return done;
}
#endif
void psp_func_0896E108(void){
 HOT_TAG(0x0896E108u);
#if HOT_NRW
 if(__builtin_expect(nrw_mode()>0,0)&&hot_nrw_unit()){HOT_BACK();return;}
#endif
 NRW_OLD_HIT(NRW_OLD_0896E108);
 if(!hot_callback())native_reference_0896E108();
 HOT_BACK();
}
#else
void psp_func_0896E108(void){native_reference_0896E108();}
#endif

/* ======================================================================
 * 0895A32C: an object through its pipeline. The eight words 08D8D438.. are
 * the running pipeline's context; the nodes read it.
 * ==================================================================== */
#if SHO_FIX_HOT_A_PIPELINE
#define HOT_PIPE_CONTEXT 0x08D8D438u
#define HOT_PIPE_RESOURCES 0x08CF8E3Cu
typedef struct {uint32_t pipeline,a,ok,b,object,resources;} hot_pipe_context;
#ifdef SHO_BENCH_REC
extern void (*sho_rec_object_hook)(uint32_t object,uint32_t pipeline,uint32_t node,uint32_t callback,uint32_t ok);
#endif
typedef struct {uint32_t a,b,nodes,c,state,entry;} hot_pipeline;
void psp_func_0895A32C(void){
 sho_game_pipeline_calls++;
 const uint32_t object=r_a0;a2_begin(0x0895a32cu);
 uint32_t pipeline=((const hot_atomic*)hot_obj(object,sizeof(hot_atomic)))->pipeline;
 if(!pipeline)pipeline=hot_word(hot_word(HOT_RW)+hot_word(0x08D8D468u)+0x3Cu);
 const uint32_t resources=hot_word(HOT_PIPE_RESOURCES);
 if(hot_word(resources+0x18u))hot_guest(0x0898FE00u,resources,0,0);
 hot_pipe_context *c=a2_span(HOT_PIPE_CONTEXT,sizeof *c);
 hot_pipeline *p=a2_span(pipeline,sizeof *p);
 c->ok=1;c->pipeline=pipeline;c->object=object;c->resources=hot_word(HOT_PIPE_RESOURCES);
 a2_mark(HOT_PIPE_CONTEXT,sizeof *c);
 const uint32_t node=p->nodes;
 p->state=0;a2_mark(pipeline+offsetof(hot_pipeline,state),4);
 const uint32_t callback=hot_word(hot_word(node)+4u);
 uint32_t result;
 if(callback==0x0896E108u){   /* the usual first node needs no dispatch */
  const uint32_t ra=r_ra;
  r_a0=node;r_a1=HOT_PIPE_CONTEXT+offsetof(hot_pipe_context,object);r_ra=0;
  psp_func_0896E108();
  r_ra=ra;result=r_v0;
 }else result=hot_guest(callback,node,HOT_PIPE_CONTEXT+offsetof(hot_pipe_context,object),r_a2);
 if(!result)c->ok=0;
 if(p->state>1u){
  const uint32_t entry=p->entry;
  p->state=2u;a2_mark(pipeline+offsetof(hot_pipeline,state),4);
  hot_guest(0x0898C170u,entry,0,0);
 }
 const int success=c->ok!=0u;
 c->pipeline=0;c->object=0;c->resources=0;
 a2_mark(HOT_PIPE_CONTEXT,sizeof *c);
#ifdef SHO_BENCH_REC
 /* bench F1 recorder (sho_bench_rec.c): set only while it records; it reads
  * the atomic it just drew, no guest call, no write */
 if(__builtin_expect(sho_rec_object_hook!=0,0))sho_rec_object_hook(object,pipeline,node,callback,(uint32_t)success);
#endif
 r_v0=success?object:0u;
}
/* core split P4 (2026-11-20, split/scene_objects.c): 0895A32C's preparation without its draw: the pipeline's
 * first node must be 0896E108; the resource flush, the instance step (hot_entry_ready) and T[6] run as there;
 * out = {entry, T[6], T[7], T[8], mesh header}. 1 ready, 0 nothing to draw, -1 not this pipeline. */
int sho_hot_atomic_prepare(uint32_t atomic,int check_only,uint32_t out[5]){
 const hot_atomic *a=hot_obj(atomic,sizeof *a);
 uint32_t pipeline=a->pipeline;if(!pipeline)pipeline=hot_word(hot_word(HOT_RW)+hot_word(0x08D8D468u)+0x3Cu);
 const hot_pipeline *p=hot_obj(pipeline,sizeof *p);const uint32_t node=p->nodes;
 if(!node||hot_word(hot_word(node)+4u)!=0x0896E108u)return -1;
 hot_geometry *geo=psp_mem_ptr(a->geometry,sizeof *geo);if(!geo)return -1;
 const uint32_t *table=hot_obj(hot_word(node+20u),36u);
 out[1]=table[6];out[2]=table[7];out[3]=table[8];
 if(check_only)return 1;
 const uint32_t ra=r_ra,sp=r_sp,resources=hot_word(HOT_PIPE_RESOURCES);
 if(hot_word(resources+0x18u))hot_guest(0x0898FE00u,resources,0,0);
 if(geo->meshes<=0)return 0;
 const uint32_t header=geo->header;const hot_header *head=hot_obj(header,sizeof *head);
 if(!head->meshes)return 0;
 int ok;const uint32_t entry=hot_entry_ready(node,atomic,a->geometry,geo,header,head,&ok);
 if(!ok){r_sp=sp;r_ra=ra;return 0;}
 if(table[6]){r_sp=sp-80u;r_a0=atomic;r_a1=entry;r_a2=header;hot_call(table[6],0x0896E2F4u);r_sp=sp;
  if(!r_v0){HOT_KEEP();r_ra=0x0896E318u;r_a0=entry;psp_func_089941AC();HOT_KEPT();r_ra=ra;return 0;}}
 (void)hot_frame_current(a->frame);r_sp=sp;r_ra=ra;out[0]=entry;out[4]=header;return 1;
}
#else
void psp_func_0895A32C(void){native_reference_0895A32C();}
#endif

/* ======================================================================
 * 089650FC / 08963B00: the world sectors a camera's frustum reaches, into the
 * camera's sector array (light_native.c calls the camera a light: same plugin
 * shape). Frustum planes and the box once, one host pointer per tree node.
 * ==================================================================== */
#define HOT_CAMERA_EXT 0x08CF8278u
#define HOT_GROW 0x089639A4u
#if SHO_FIX_HOT_A_CAMERA_LINK
static inline int32_t hot_bits(float x){int32_t b;memcpy(&b,&x,4);return b;}
static uint32_t hot_camera_link(uint32_t world,uint32_t camera){
 a2_begin(0x089650fcu);
 const uint32_t ext_address=camera+hot_word(HOT_CAMERA_EXT);
 hot_camera_ext *ext=a2_span(ext_address,sizeof *ext);
 const uint8_t *object=a2_span(camera,0x124u);
 uint32_t frame;memcpy(&frame,object+4,4);
 const hot_frame *f=hot_frame_current(frame);
 float position[3],box_min[3],box_max[3];   /* the frustum's box */
 memcpy(position,f->pos,12);
 memcpy(box_min,object+0x118u,12);memcpy(box_max,object+0x10Cu,12);
 hot_plane planes[6];memcpy(planes,object+0x94u,sizeof planes);
 const int ordered=hot_word(world+0xCu)==2u;
 uint32_t stack[64]={0},node=hot_word(ext->world+0x1Cu);
 int depth=0;uint32_t count=0;
 uint32_t *out=ext->capacity?a2_span(ext->sectors,ext->capacity*4u):NULL;
 for(;;){
  const hot_node *n=hot_obj(node,sizeof *n);
  if(n->type<0){
   const float *box=hot_obj(node+0x48u,24);   /* the leaf's two corners */
   int inside=1;
   for(unsigned p=0;p<6&&inside;p++){
    const hot_plane *q=&planes[p];
    const float d=box[q->pick[0]*3u]*q->n[0]+box[q->pick[1]*3u+1u]*q->n[1]+box[q->pick[2]*3u+2u]*q->n[2]-q->d;
    inside=hot_bits(d)<=0;   /* the original's integer sign test */
   }
   if(inside){
    if((int32_t)ext->capacity<=(int32_t)count){
     if(count)a2_mark(ext->sectors,count*4u);   /* the grow copies them */
     const uint32_t grown=hot_guest(HOT_GROW,ext_address,0x32u,0);
     if(!grown){ext->count=count;a2_mark(ext_address+8u,4);return world;}
     out=a2_span(ext->sectors,ext->capacity*4u);
    }
    out[count++]=node;
   }
   node=stack[depth&63];depth--;
  }else{
   const unsigned axis=(unsigned)n->type>>2&3u;
   const int left=hot_bits(box_min[axis]-n->lo)<0,right=hot_bits(n->hi-box_max[axis])<0;
   if(left&&right){
    depth++;
    const int near_left=position[axis]<=n->split;
    if(ordered!=near_left){stack[depth&63]=n->right;node=n->left;}
    else{stack[depth&63]=n->left;node=n->right;}
   }else if(left)node=n->left;
   else node=n->right;
  }
  if(depth<0){
   if(count)a2_mark(ext->sectors,count*4u);
   ext->count=count;a2_mark(ext_address+8u,4);
   return world;
  }
 }
}
void psp_func_089650FC(void){HOT_TAG(0x089650FCu);r_v0=hot_camera_link(r_a0,r_a1);HOT_BACK();}
/* 08963B00: a0 = camera; v0 = camera, or 0 when the original sync fails */
void psp_func_08963B00(void){
 const uint32_t camera=r_a0;a2_begin(0x08963b00u);
 const uint32_t ext_address=camera+hot_word(HOT_CAMERA_EXT);
 const hot_camera_ext *ext=hot_obj(ext_address,sizeof *ext);
 if(!hot_guest(ext->sync,camera,ext->sync,r_a2)){r_v0=0;return;}   /* a1: the original jumps through it */
 const uint32_t world=ext->world;
 if(world){
  const uint32_t after=hot_word(hot_word(HOT_RW)+0xA0u);
  {HOT_KEEP();hot_camera_link(world,camera);HOT_KEPT();}
  hot_guest(after,0,0,hot_word(world+0xCu)==1u);
 }
 r_v0=camera;
}
#else
void psp_func_089650FC(void){native_reference_089650FC();}
void psp_func_08963B00(void){native_reference_08963B00();}
#endif

/* ======================================================================
 * 08964E4C: a light's sync: the original sync callback, then a local light
 * (subtype >= 0x80) tied again to every leaf its sphere reaches. The ties stay
 * the game's records, in the game's order: 0896E3E0 reads them and that order
 * picks the lights when the GE slots run out. Only the free list is guest.
 * ==================================================================== */
#if SHO_FIX_HOT_A_LIGHT_TIE
#define HOT_LIGHT_EXT 0x08CF8284u   /* light plugin offset: world, original sync */
#define HOT_TIE_LIST 0x08D7B09Cu    /* offset of the tie free lists in the engine */
#define HOT_TIE_MAGIC 0x30507u
void psp_func_08964E4C(void){
 const uint32_t address=r_a0,ra=r_ra,sp=r_sp;a2_begin(0x08964e4cu);
 const uint32_t *ext=hot_obj(address+hot_word(HOT_LIGHT_EXT),8);
 {HOT_KEEP();const uint32_t sync=ext[1];r_a0=address;r_a1=sync;r_ra=0x08964E98u;psp_dispatch(sync);HOT_KEPT();}
 if(!r_v0){   /* the original's error record, on the stack */
  const uint32_t frame=sp-352u+280u;
  r_sp=sp-352u;
  HOT_KEEP();
  a2_store_word(frame,2u);
  r_a0=0x80000016u;psp_func_0899129C();
  a2_store_word(frame+4u,r_v0);
  r_a0=frame;psp_func_089911E4();
  HOT_KEPT();
  r_sp=sp;r_ra=ra;r_v0=address;return;
 }
 hot_light *light=a2_span(address,sizeof *light);
 const uint32_t world=ext[0],frame=light->frame;
 if(light->subtype<0x80u||!world||!frame){r_ra=ra;r_v0=address;return;}
 const float radius=light->radius;
 const uint32_t engine=hot_word(HOT_RW),list=hot_word(engine+hot_word(HOT_TIE_LIST)+4u);
 const uint32_t allocate=hot_word(engine+0x118u),release=hot_word(engine+0x11Cu);
 /* 08963F68 */
 const uint32_t own=address+offsetof(hot_light,ties);
 for(uint32_t link=light->ties.next;link!=own;){
  const uint32_t tie_address=link-offsetof(hot_tie,owner_list);
  const hot_tie *tie=hot_obj(tie_address,sizeof *tie);
  link=tie->owner_list.next;
  a2_store_word(tie->owner_list.prev,tie->owner_list.next);a2_store_word(tie->owner_list.next+4u,tie->owner_list.prev);
  a2_store_word(tie->sector_list.prev,tie->sector_list.next);a2_store_word(tie->sector_list.next+4u,tie->sector_list.prev);
  hot_guest(release,list,tie_address,0);
 }
 const float *pos=hot_frame_current(frame)->pos;
 const float box[6]={pos[0]-radius,pos[1]-radius,pos[2]-radius,pos[0]+radius,pos[1]+radius,pos[2]+radius};
 uint32_t stack[64]={0},node=hot_word(world+0x1Cu);int depth=0;
 do{
  const hot_node *n=hot_obj(node,sizeof *n);
  if(n->type<0){
   const uint32_t tie_address=hot_guest(allocate,list,HOT_TIE_MAGIC,0);
   hot_tie *tie=a2_span(tie_address,sizeof *tie);
   const uint32_t leaf=node+64u,head=hot_word(leaf),first=light->ties.next;
   tie->sector=node;tie->owner=address;
   tie->sector_list.next=head;tie->sector_list.prev=leaf;
   tie->owner_list.next=first;tie->owner_list.prev=own;
   a2_mark(tie_address,sizeof *tie);
   a2_store_word(head+4u,tie_address);a2_store_word(leaf,tie_address);
   a2_store_word(first+4u,tie_address+offsetof(hot_tie,owner_list));
   light->ties.next=tie_address+offsetof(hot_tie,owner_list);a2_mark(own,4);
   node=stack[depth&63];depth--;
  }else{
   const unsigned axis=(unsigned)n->type>>2&3u;
   const int left=box[axis]<n->lo,right=n->hi<box[3u+axis];
   if(left){
    if(right){depth++;stack[depth&63]=n->right;}
    node=n->left;
   }else if(right)node=n->right;
   else{node=stack[depth&63];depth--;}
  }
 }while(depth>=0);
 r_ra=ra;r_v0=address;
}
#else
void psp_func_08964E4C(void){native_reference_08964E4C();}
#endif
