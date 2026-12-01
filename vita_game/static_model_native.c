/* Static model callback, semantically expressed in C. RenderWare's resource,
 * camera classification, matrix stack, lights and mesh order stay live.
 * Only matrix payload scratch crosses the guest ABI; loop state is on host. */
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <stdint.h>
#include <string.h>
/* SHO_FIX_GAMEFX (also set in hot_c_native.c and stage_diag.c): the clip matrix without
 * the generated 0896F998. 0: as 9847d3b. */
#ifndef SHO_FIX_GAMEFX
#define SHO_FIX_GAMEFX 1
#endif
#if SHO_FIX_GAMEFX
void sho_gfx_0896F998(uint32_t matrix);
#endif
#ifndef SHO_STATIC_MODEL_TEST
extern uint32_t sho_r177(uint32_t);
#define SHO_RW_READ_FALLBACK sho_r177
#include "rw_memory_reads.h"
#define MODEL_WORD read_rw_word
#else
#define MODEL_WORD psp_read32
#endif
#if !defined(SHO_NRW_OFF)&&!defined(SHO_STATIC_MODEL_TEST)
#include "nrw.h"   /* PERF NRW_OLD counters (spare1 0897E100, spare2 0898A534, spare4 world sectors) */
extern uint32_t nrw_old_sector;   /* nrw_compare.c: inside a world sector's 0896B728 (not counted) */
#define NRW_OLD_UNIT(id) do{if(__builtin_expect(nrw_mode_v>0,0)&&!nrw_old_sector)nrw_old_hits[(id)]++;}while(0)
#define STATIC_NRW 1
#else
#define NRW_OLD_HIT(id) ((void)0)
#define NRW_OLD_UNIT(id) ((void)0)
#define STATIC_NRW 0
#endif
int sho_world_draw_static(uint32_t,uint32_t,uint32_t,uint32_t) __attribute__((weak));   /* Fable s3b */
void sho_render_static_mesh_batches(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
static void static_call_site(uint32_t next){r_ra=next;psp_cpu.pc=next-4u;}
static uint32_t get_atomic_world_matrix(uint32_t frame){r_a0=frame;static_call_site(0x0896B7ACu);psp_func_08976CA0();return r_v0;}
static uint32_t classify_atomic_sphere(uint32_t camera,uint32_t sphere,uint32_t world){r_a0=camera;r_a1=sphere;r_a2=world;static_call_site(0x0896B7BCu);psp_func_0896ADC4();return r_v0;}
static uint32_t get_sector_geometry_flags(uint32_t sector){r_a0=sector;static_call_site(0x0896B7E8u);psp_func_0896C8B8();return r_v0;}
static uint32_t classify_sector_bounds(uint32_t camera,uint32_t bounds){r_a0=camera;r_a1=bounds;static_call_site(0x0896B810u);psp_func_0896AC54();return r_v0;}
static void push_model_transform(void){static_call_site(0x0896B86Cu);psp_func_0898A1E8();}
static void pop_model_transform(void){static_call_site(0x0896BC98u);psp_func_0898A8EC();}
static void load_model_transform(uint32_t matrix,uint32_t scratch){
 /* This boundary preserves the established VFPU input convention of the
  * existing native matrix writer. No matrix arithmetic is reimplemented. */
 for(unsigned column=0;column<4;column++)psp_lv_q(column,matrix+16u*column);
 psp_vidt(35,4);
 r_a0=scratch;
 for(unsigned column=0;column<4;column++)psp_sv_q(column,scratch+16u*column);
 static_call_site(0x0896B8A0u);psp_func_0898A92C();
}
static void apply_static_model_state(void){NRW_OLD_UNIT(NRW_OLD_SPARE2);static_call_site(0x0896B8A8u);psp_func_0898A534();}
static void update_static_model_clip_transform(uint32_t scratch){
 r_a0=scratch;static_call_site(0x0896B8B0u);psp_func_0898A7E4();
#if SHO_FIX_GAMEFX
 static_call_site(0x0896B8B8u);sho_gfx_0896F998(scratch);
#else
 r_a0=scratch;static_call_site(0x0896B8B8u);psp_func_0896F998();
#endif
}
static void update_static_model_lights(void){NRW_OLD_UNIT(NRW_OLD_SPARE1);static_call_site(0x0896B8C0u);psp_func_0897E100();}

static void render_static_model(uint32_t resource,uint32_t object,uint32_t object_type,uint32_t flags,uint32_t scratch,uint32_t inherited_camera){
 uint32_t clip_mode=0,camera=inherited_camera;
 uint32_t high_flags;
 if(object_type==1){
  high_flags=MODEL_WORD(MODEL_WORD(object+24u)+MODEL_WORD(0x08D8D450u))>>28;
  if(high_flags&4u){
   camera=MODEL_WORD(MODEL_WORD(0x08CF8634u));
   const uint32_t world=get_atomic_world_matrix(MODEL_WORD(object+4u));
   if(classify_atomic_sphere(camera,object+28u,world)==1)clip_mode=2;
   if(high_flags&8u)clip_mode|=4u;
  }
 }else{
  high_flags=get_sector_geometry_flags(object)>>28;
  if(high_flags&4u){
   camera=MODEL_WORD(MODEL_WORD(0x08CF8634u));
   if(classify_sector_bounds(camera,object+96u)==1)clip_mode=1;
   if(high_flags&8u)clip_mode|=4u;
  }
 }
 const uint32_t base=resource+32u;
 const uint32_t initial_count=psp_read16(resource+30u);
 const uint32_t tail=base+initial_count*32u,matrix_table=tail+16u;
 const uint32_t already_world=MODEL_WORD(MODEL_WORD(matrix_table+56u)+12u)&0x20000u;
 if(!already_world){push_model_transform();load_model_transform(MODEL_WORD(matrix_table+56u),scratch+64u);}
 apply_static_model_state();
 /* Fable s3b: in the main scene, an unlit static atomic goes to the Vita
  * renderer (world_draw_native.c) once the game has uploaded its matrix;
  * the clip/light state and the mesh loop below do not run for it. */
 if(sho_world_draw_static&&sho_world_draw_static(resource,object,object_type,flags)){
  if(!already_world)pop_model_transform();
  return;
 }
 update_static_model_clip_transform(scratch);update_static_model_lights();
 /* Classification/state callbacks are allowed to modify the resource header. */
 const uint32_t count=psp_read16(resource+30u);
 sho_render_static_mesh_batches(base,count,clip_mode,camera,flags,tail,matrix_table);
 if(!already_world)pop_model_transform();
}
/* Fable A3: publish 0896B728 to the sampler while the model renders and give
 * the caller's tag back (before, the state flush sampled as 0898A92C). */
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
extern volatile uint32_t sho_prof_fn;
#define STATIC_TAG_ENTER(a) const uint32_t tag_owner=sho_prof_fn;sho_prof_fn=(a)
#define STATIC_TAG_LEAVE() (sho_prof_fn=tag_owner)
#else
#define STATIC_TAG_ENTER(a) ((void)0)
#define STATIC_TAG_LEAVE() ((void)0)
#endif
void sho_render_static_model_native(void){
 STATIC_TAG_ENTER(0x0896B728u);
 const uint32_t resource=r_a0,object=r_a1,kind=r_a2&255u,flags=r_a3;
 const uint32_t sp=r_sp,ra=r_ra,fp=r_fp,camera=r_s4;
#if STATIC_NRW
 /* PERF NRW_OLD: an atomic's T[8] (the NRW unit's) apart from a world
  * sector's (not a unit: counted as sector_0896B728, its callees as sector_calls) */
 uint32_t nrw_outer=0;
 if(__builtin_expect(nrw_mode_v>0,0)){nrw_outer=nrw_old_sector;nrw_old_sector=kind!=1u;nrw_old_hits[kind==1u?NRW_OLD_0896B728:NRW_OLD_SPARE4]++;}
#endif
 uint32_t saved[8];memcpy(saved,psp_cpu.r+16,sizeof saved);
 /* Existing matrix/material callbacks exchange scratch addresses in guest
  * RAM. Keep that storage, without the original saved-register spills. */
 r_sp=sp-208u;
 render_static_model(resource,object,kind,flags,r_sp,camera);
 memcpy(psp_cpu.r+16,saved,sizeof saved);r_sp=sp;r_ra=ra;r_fp=fp;
#if STATIC_NRW
 if(__builtin_expect(nrw_mode_v>0,0))nrw_old_sector=nrw_outer;
#endif
 STATIC_TAG_LEAVE();
}
