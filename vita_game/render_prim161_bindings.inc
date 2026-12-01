/* These wrappers are renderer-only. Guest memory loads/stores keep the old
 * fast path; early consumer backend borrows resolve against its current job. */
static _Thread_local int render161_consumer;
static _Thread_local uint64_t render161_serial,render161_stamp_end;
static _Thread_local uint32_t render161_pc;
static _Thread_local int render161_presenting;
static _Thread_local sho_prim161_present render161_present;
static void game_present_body(uint32_t,uint32_t,uint32_t);
static sho_prim161_batch render161_batch;
static uint64_t render161_stamp_first;
extern int origins_movie_active(void);
static int render161_movie_active(void){return render161_consumer?0:origins_movie_active();}
#define origins_movie_active render161_movie_active
static void render161_consume(void);
static uint32_t render161_watch_pc(void){return render161_consumer?render161_pc:render155_pc();}
static void *render161_mem_ptr(uint32_t a,uint32_t n){return render161_consumer?sho_prim161_ptr(a,n):psp_mem_ptr(a,n);}
static const void *render161_read_ptr(uint32_t a,uint32_t n){return render161_consumer?sho_prim161_read_ptr(a,n):psp_mem_read_ptr(a,n);}
static uint64_t render161_mem_generation(uint32_t a,uint32_t n){return render161_consumer?sho_prim161_range_generation(a,n):psp_mem_range_generation(a,n);}
static uint64_t render161_mem_serial(void){return render161_consumer?sho_prim161_write_serial():psp_mem_write_serial();}
static void render161_mark(uint32_t a,uint32_t n){if(render161_consumer)sho_prim161_mark_write(a,n);else psp_mem_mark_write(a,n);}
static void *render161_vram_ptr(uint32_t a,uint32_t n){return psp_mem_ptr(a,n);}
static uint64_t render161_vram_generation(uint32_t a,uint32_t n){return psp_mem_range_generation(a,n);}
static uint64_t render161_serial_now(void){return render161_serial;}
static void render161_vram_mark(uint32_t a,uint32_t n){
 if(render161_serial>=render161_stamp_end)game_fatal("PRIM161 VRAM stamp range",n);
 CHECK(sho_mem161_vram_mark(a,n,++render161_serial));
}
extern size_t sho_owned161_psp_render_decode_level_padded(const psp_tex_state*,int,const psp_clut_state*,uint32_t*,size_t,int*,int*,size_t*);
static size_t render161_decode_padded(const psp_tex_state *t,int l,const psp_clut_state *c,uint32_t *out,size_t cap,int *w,int *h,size_t *padded){
 return render161_consumer?sho_owned161_psp_render_decode_level_padded(t,l,c,out,cap,w,h,padded):psp_render_decode_level_padded(t,l,c,out,cap,w,h,padded);
}
extern void sho_ge_model_fallback(uint32_t,const psp_model_vertex*,uint32_t);
extern void sho_owned161_sho_ge_model_fallback(uint32_t,const psp_model_vertex*,uint32_t);
static void render161_model_fallback(uint32_t p,const psp_model_vertex *v,uint32_t n){
 if(render161_consumer)sho_owned161_sho_ge_model_fallback(p,v,n);else sho_ge_model_fallback(p,v,n);
}
extern void sho_ge_model_light_state(float out[SHO_MODEL_LIGHT_ROWS][4]);
extern void sho_owned161_sho_ge_model_light_state(float out[SHO_MODEL_LIGHT_ROWS][4]);
static void render161_model_light_state(float out[SHO_MODEL_LIGHT_ROWS][4]){
 if(render161_consumer)sho_owned161_sho_ge_model_light_state(out);else sho_ge_model_light_state(out);
}
/* Keep the guest's sampler marker and exclusive timeline producer-owned. */
static _Thread_local volatile uint32_t render161_prof_ge;
static volatile uint32_t *render161_prof_slot(void){return render155_consumer?&render161_prof_ge:&sho_prof_ge;}
#define sho_prof_ge (*render161_prof_slot())
#undef WALL44_SCOPE
#define WALL44_SCOPE(kind,nid) wall44_scope wall44_auto __attribute__((cleanup(wall44_leave)))=render155_consumer?(wall44_scope){0}:wall44_enter(kind,nid)
#define psp_mem_ptr render161_mem_ptr
#define psp_mem_read_ptr render161_read_ptr
#define psp_mem_range_generation render161_mem_generation
#define psp_mem_write_serial render161_mem_serial
#define psp_mem_mark_write render161_mark
#define psp_render_decode_level_padded render161_decode_padded
#define sho_ge_model_fallback render161_model_fallback
#define sho_ge_model_light_state render161_model_light_state
