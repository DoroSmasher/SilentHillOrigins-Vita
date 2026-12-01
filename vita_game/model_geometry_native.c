/* Semantic model submission. The kernel uses host locals, not guest GPR/stack
 * variables or instruction labels. Guest ABI adaptation exists only at engine
 * call boundaries; the renderer and its command recorder remain the owners. */
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <stdint.h>
#include <string.h>
#ifndef SHO_MODEL_GEOMETRY_TEST
extern uint32_t sho_r177(uint32_t);
#define SHO_RW_READ_FALLBACK sho_r177
#include "rw_memory_reads.h"
#define MODEL_WORD read_rw_word
#else
#define MODEL_WORD psp_read32
#endif

/* Fable street-fix, group atomic. 0 = the path before it.
 *  SHO_FIX_MODEL_DEAD_GE no mesh header words: nothing reads them (reader census
 *    in skin_b.inc, SHO_FIX_SKB_DEAD_GE; ngu_rw_mesh_header has the state). The
 *    semantic test compares guest memory with the original, so it keeps them.
 *  SHO_FIX_MODEL_HOST    the render-state block and the control word through
 *    one pointer: they live in the module image, where MODEL_WORD's RAM window
 *    misses on every read. Live pointer, read after each engine call. */
#ifndef SHO_FIX_MODEL_DEAD_GE   /* NRW host tests pass 1: the device's list cursor */
#ifndef SHO_MODEL_GEOMETRY_TEST
#define SHO_FIX_MODEL_DEAD_GE 1
#else
#define SHO_FIX_MODEL_DEAD_GE 0
#endif
#endif
#define SHO_FIX_MODEL_HOST 1

#ifdef PSPRECOMP_VITA_NATIVE_SYNC
extern volatile uint32_t sho_prof_fn;
#define MODEL_TAG_BACK() (sho_prof_fn=0x089534A8u)   /* guest callees publish themselves and leave it */
#else
#define MODEL_TAG_BACK() ((void)0)
#endif

#if !defined(SHO_NRW_OFF)&&!defined(SHO_MODEL_GEOMETRY_TEST)
#include "nrw.h"   /* PERF NRW_OLD counters (spare1 0897E100, spare2 0898A534, spare3 08982E6C) */
#else
#define NRW_OLD_HIT(id) ((void)0)
#endif
static void model_call_site(uint32_t continuation){r_ra=continuation;psp_cpu.pc=continuation-4u;}
static void apply_model_render_state(void){NRW_OLD_HIT(NRW_OLD_SPARE2);model_call_site(0x089534E4u);psp_func_0898A534();}
static void update_model_lighting(void){NRW_OLD_HIT(NRW_OLD_SPARE1);model_call_site(0x089534ECu);psp_func_0897E100();}
static uint32_t find_model_skin(uint32_t geometry){r_a0=geometry;model_call_site(0x089535C0u);psp_func_08950E10();return r_v0;}
static uint32_t get_model_bone_matrices(void){model_call_site(0x089535C8u);psp_func_08950CD4();return r_v0;}
static void upload_model_bone(uint32_t slot,uint32_t matrix){r_a0=slot;r_a1=matrix;model_call_site(0x08953674u);psp_func_089827B0();}
static void bind_model_material(uint32_t material,uint32_t flags){r_a0=material;r_a1=flags;model_call_site(0x089536D0u);psp_func_089675A4();}
static uint32_t bind_model_sampler(uint32_t texture,uint32_t continuation){r_a0=texture;model_call_site(continuation);psp_func_089675C0();return r_v0;}
static void bind_model_raster(uint32_t raster,uint32_t continuation){r_a0=raster;model_call_site(continuation);psp_func_08967684();}
static void enable_model_texture(uint32_t value,uint32_t continuation){r_a0=value;model_call_site(continuation);psp_func_0898255C();MODEL_TAG_BACK();}
static void disable_model_texture(uint32_t value,uint32_t continuation){r_a0=value;model_call_site(continuation);psp_func_08982578();MODEL_TAG_BACK();}
static void submit_model_mesh(uint32_t primitive,uint32_t format,uint32_t count,uint32_t indices,uint32_t vertices){
 NRW_OLD_HIT(NRW_OLD_SPARE3);r_a0=primitive;r_a1=format;r_a2=count;r_a3=indices;r_t0=vertices;model_call_site(0x08953808u);psp_func_08982E6C();
}
static void finish_model_materials(void){model_call_site(0x0895388Cu);psp_func_089676A0();MODEL_TAG_BACK();}
/* Preserve the shared vector state expected by existing material children.
 * This is one compatibility boundary per model, not vertex arithmetic. */
static void initialize_model_vertex_colour(void){psp_lv_q(0,0x08D8D3F0u);psp_vimm(67,255.0f);psp_mtv(99,0x3B808081u);}

#if SHO_FIX_MODEL_HOST
#define MODEL_STATE_BYTES 320u
#define STATE_WORD(offset) model_view_word(view,state+(offset),(offset))
#define STATE_SET(offset,value) model_view_set(view,state+(offset),(offset),(value))
#define CONTROL_WORD() model_view_word(control_view,control,0u)
static inline uint32_t model_view_word(const uint8_t *view,uint32_t address,uint32_t offset){
 if(!view)return MODEL_WORD(address);
 uint32_t value;memcpy(&value,view+offset,4);return value;
}
static inline void model_view_set(uint8_t *view,uint32_t address,uint32_t offset,uint32_t value){
 if(view)memcpy(view+offset,&value,4);else psp_write32(address,value);
}
#else
#define STATE_WORD(offset) MODEL_WORD(state+(offset))
#define STATE_SET(offset,value) psp_write32(state+(offset),(value))
#define CONTROL_WORD() MODEL_WORD(control)
#endif
static void render_skinned_model_meshes(uint32_t resource,uint32_t atomic,uint32_t flags){
 const uint32_t state=0x08D8B3F8u, control=0x08CF8298u;
#if SHO_FIX_MODEL_HOST
 uint8_t *const view=(uint8_t *)psp_mem_ptr(state,MODEL_STATE_BYTES);
 const uint8_t *const control_view=(const uint8_t *)psp_mem_read_ptr(control,4u);
#endif
 apply_model_render_state();update_model_lighting();
 uint32_t sampler=(STATE_WORD(12)&7u)|((STATE_WORD(16)&7u)<<3)|
  ((STATE_WORD(36)&7u)<<6)|((STATE_WORD(304)&7u)<<9)|
  ((STATE_WORD(308)&7u)<<12)|((STATE_WORD(312)&7u)<<15)|
  ((STATE_WORD(316)&1u)<<18);
 if(!(CONTROL_WORD()&4u)){
#if !SHO_FIX_MODEL_DEAD_GE
  const uint32_t cursor=MODEL_WORD(0x08D8BA7Cu);
  psp_write32(0x08D8BA7Cu,cursor+16u);
  psp_write32(cursor,0x55000000u);psp_write32(cursor+4,0x5CFFFFFFu);
  psp_write32(cursor+8,0x57000000u);psp_write32(cursor+12,0x53000000u|((flags>>3)&1u));
#endif
  initialize_model_vertex_colour();
 }
 const uint32_t count=psp_read16(resource+30u);
 const uint32_t skin=find_model_skin(MODEL_WORD(atomic+24u));
 const uint32_t matrices=get_model_bone_matrices();
 uint32_t last_raster=0;
 for(uint32_t mesh_index=0,mesh=resource+32u;mesh_index<count;mesh_index++,mesh+=32u){
  /* No borrowed memory view spans an engine call. Palette maps are live. */
  const uint32_t map=MODEL_WORD(skin+64u),runs=MODEL_WORD(skin+68u);
  const uint32_t first=(psp_read8(map+mesh_index*2u)&0x7Fu)*2u;
  const uint32_t run_count=psp_read8(map+mesh_index*2u+1u);
  uint32_t slot=0;
  for(uint32_t run=0;run<run_count;run++){
   const uint32_t entry=runs+first+run*2u;
   const uint32_t bones=psp_read8(entry+1u);
   uint32_t matrix=matrices+(uint32_t)psp_read8(entry)*64u;
   for(uint32_t bone=0;bone<bones;bone++,matrix+=64u)upload_model_bone(slot++,matrix);
  }
  uint32_t material=(CONTROL_WORD()&4u)?0:MODEL_WORD(mesh+4u);
  if(material){
   bind_model_material(material,flags);
   const uint32_t texture=MODEL_WORD(material);
   if(!texture||!(flags&0x84u)){
    last_raster=0;
    if(STATE_WORD(192u)){disable_model_texture(STATE_WORD(188u),0x089537E8u);STATE_SET(192u,0);}
   }else if(!MODEL_WORD(texture)){
    last_raster=0;
    if(STATE_WORD(192u)){disable_model_texture(STATE_WORD(188u),0x089537CCu);STATE_SET(192u,0);}
   }else if(CONTROL_WORD()&2u){
    last_raster=MODEL_WORD(texture);
    const uint32_t alternate=MODEL_WORD(last_raster+MODEL_WORD(0x08D8CBC0u)+100u);
    if(alternate){
     const uint32_t previous=MODEL_WORD(last_raster+8u);
     psp_write32(last_raster+8u,alternate);
     sampler=bind_model_sampler(texture,0x08953738u);
     bind_model_raster(last_raster,0x08953744u);
     if(!STATE_WORD(192u)){enable_model_texture(STATE_WORD(188u),0x08953758u);STATE_SET(192u,1);}
     psp_write32(last_raster+8u,previous);
    }else if(STATE_WORD(192u)){
     disable_model_texture(STATE_WORD(188u),0x08953778u);STATE_SET(192u,0);
    }
   }else{
    sampler=bind_model_sampler(texture,0x0895378Cu);
    last_raster=MODEL_WORD(texture); /* sampler callback may change the binding */
    bind_model_raster(last_raster,0x0895379Cu);
    if(!STATE_WORD(192u)){enable_model_texture(STATE_WORD(188u),0x089537B0u);STATE_SET(192u,1);}
   }
  }
  const uint32_t primitive=MODEL_WORD(mesh+12u),format=MODEL_WORD(mesh+16u),vertices_count=MODEL_WORD(mesh+20u);
  const uint32_t indices=MODEL_WORD(mesh+24u),vertices=MODEL_WORD(mesh+28u);
  submit_model_mesh(primitive,format,vertices_count,indices,vertices);
 }
 STATE_SET(4u,last_raster);STATE_SET(8u,0);
 STATE_SET(12u,sampler&7u);STATE_SET(16u,(sampler>>3)&7u);STATE_SET(36u,(sampler>>6)&7u);
 STATE_SET(304u,(sampler>>9)&7u);STATE_SET(308u,(sampler>>12)&7u);
 STATE_SET(312u,(sampler>>15)&7u);STATE_SET(316u,(sampler>>18)&1u);
 if(!(CONTROL_WORD()&4u))finish_model_materials();
#if SHO_FIX_MODEL_HOST
 if(view)psp_mem_mark_write(state,MODEL_STATE_BYTES);
#endif
}

/* Fable A3: 089534A8 published to the sampler while the meshes render, the
 * caller's tag back on return. */
void sho_render_skinned_model_native(void){
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 const uint32_t tag_owner=sho_prof_fn;sho_prof_fn=0x089534A8u;
#endif
 const uint32_t resource=r_a0,atomic=r_a1,flags=r_a3,sp=r_sp,ra=r_ra,fp=r_fp;
 NRW_OLD_HIT(NRW_OLD_089534A8);
 uint32_t saved[8];memcpy(saved,psp_cpu.r+16,sizeof saved);
 render_skinned_model_meshes(resource,atomic,flags);
 memcpy(psp_cpu.r+16,saved,sizeof saved);r_sp=sp;r_ra=ra;r_fp=fp;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=tag_owner;
#endif
}
/* The shared atomic dispatcher chooses a static or weighted resource; calling
 * a "skinned" dispatcher is not evidence that this instance uses bone data. */
void sho_render_model_geometry_native(void){
 const uint32_t resource=r_a0,object=r_a1,kind=r_a2&255u,flags=r_a3,ra=r_ra,sp=r_sp;
 NRW_OLD_HIT(NRW_OLD_08952790);
 const uint32_t geometry=MODEL_WORD(object+24u),extension=MODEL_WORD(0x08D8D450u);
 const int weighted=(MODEL_WORD(geometry+extension)&0x20000000u)!=0;
 r_a0=resource;r_a1=object;r_a2=kind;r_a3=flags;
 model_call_site(weighted?0x089527E0u:0x089527FCu);
 /* Keep the already-installed NGU mesh header and RW184 callback scopes. */
 if(weighted)psp_func_089534A8();else psp_func_0896B728();
 r_ra=ra;r_sp=sp;
}
