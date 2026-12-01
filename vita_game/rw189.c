/* Native RW mesh control, after the original matrix/light setup. The original
 * entry prologue, VFPU setup and epilogue remain in generated code. No material
 * or object state is cached: callbacks may change it between consecutive draws.
 * One existing GE/GXM queue remains the rendering owner. */
/* native-hot: the last GE words of this loop go too: a raster with a level of
 * zero size (n1_raster_regular false) took the word round trip; ngu_tex_raster
 * now reads those levels as ngu_tex_words did. 0: the round trip for them. */
#define SHO_FIX_N1_FIELDS_ONLY 1
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#ifdef SHO_RW189_TEST
#define SHO_RW_READ_FALLBACK psp_read32
#define W psp_write32
#define RB(d,a,n) psp_mem_read_block(d,a,n)
#define WB(a,s,n) psp_mem_write_block(a,s,n)
#else
extern uint32_t sho_r177(uint32_t);
extern void sho_w177(uint32_t,uint32_t);
extern int sho_fast_read_block(void *dst, uint32_t addr, uint32_t n);    /* claude_sp.inc */
extern int sho_fast_write_block(uint32_t addr, const void *src, uint32_t n);
#define SHO_RW_READ_FALLBACK sho_r177
#define W sho_w177
#define RB(d,a,n) sho_fast_read_block(d,a,n)
#define WB(a,s,n) sho_fast_write_block(a,s,n)
#endif
#ifdef SHO_RW_RAM_READS
#include "rw_memory_reads.h"
#define R read_rw_word
#else
#define R SHO_RW_READ_FALLBACK
#endif
#define FLAGS 0x08cf8298u
#define CURSOR 0x08cf82bcu
#define OWNER 0x08cf82c0u
#define TEXTURE 0x08cf82c4u
#define STATE 0x08d8b3f8u
static uint64_t callbacks189,meshes189,material189,draws189,clips189,records189;
/* Keep return address/diagnostic PC at the original guest call boundary. */
extern volatile uint32_t sho_prof_fn;
/* P63: a guest callee publishes itself; the native caller takes its tag back. */
void ngu_phase(uint32_t tag);   /* P67: timed tags (ngu.c) */
#define CALL(fn,ret) do {const uint32_t call_tag=sho_prof_fn;r_ra=(ret);psp_cpu.pc=(ret)-4u;ngu_phase(0x00000000u);psp_func_##fn();ngu_phase(call_tag);} while(0)
static void args(uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e){
 r_a0=a;r_a1=b;r_a2=c;r_a3=d;r_t0=e;
}
/* Claude N1 (D14): the material/sampler/raster GE words of this loop are
 * computed natively (n1_words.h, shadow-proved word for word on the whole
 * lockstep route) and stored as one block at the GU cursor, like gu118's
 * draw words. The guest list keeps exactly the same bytes; only the MIPS
 * emitters and their per-word stores go. 088DE724 (raster LRU) still runs. */
#include "n1_words.h"
#if !defined(SHO_NRW_OFF)&&!defined(SHO_RW189_TEST)
#include "nrw.h"   /* PERF NRW_OLD counters (spare3 08982E6C; not inside a world sector) */
extern uint32_t nrw_old_sector;   /* nrw_compare.c, set by static_model_native.c */
#define NRW_OLD_UNIT(id) do{if(__builtin_expect(nrw_mode_v>0,0)&&!nrw_old_sector)nrw_old_hits[(id)]++;}while(0)
#else
#define NRW_OLD_UNIT(id) ((void)0)
#endif
#ifndef SHO_RW189_TEST
#include "ngu_calls.h"   /* the native recorder still sees what N1 sets */
#else
void sho_rw_test_native_material(uint32_t material,uint32_t flags);
void sho_rw_test_native_texture(const uint32_t *words,unsigned count);
void ngu_rw_mesh_header(uint32_t flags);
#define ngu_rw_material(m,f) sho_rw_test_native_material(m,f)
#define ngu_tex_words(w,n) sho_rw_test_native_texture(w,n)
#endif
extern int sho_mem_write_ok;
int sho_n1_on=1;
static uint64_t n1_blocks,n1_words,n1_slow;
static uint32_t n1_r(uint32_t a){return R(a);}
static void n1_put(const uint32_t *w,unsigned n){
#ifdef SHO_NGU_NO_SHADOW
 /* P76: nothing executes these words any more (ngu records the material and
  * texture itself); the guest list no longer gets them. */
 (void)w;n1_words+=n;return;
#endif
 const uint32_t d=R(N1_CURSOR),p=d&PSP_ADDR_MASK,bytes=n*4u;
 if(sho_mem_write_ok&&!(d&3u)&&p>=PSP_RAM_BASE&&p<=PSP_RAM_BASE+PSP_RAM_SIZE-bytes&&psp_mem_mapped_span(d)>=bytes&&
    !((uint64_t)p+bytes>0x08d8ba38u&&p<0x08d8ba38u+160u)){psp_mem_write_block(d,w,bytes);n1_blocks++;}
 else{for(unsigned i=0;i<n;i++)W(d+i*4u,w[i]);n1_slow++;}
 W(N1_CURSOR,d+bytes);n1_words+=n;
}
/* Fable N4: 08969D50's nine stores (two clusters of globals) already hold
 * their values after the first prelit mesh; then storing them again changes
 * nothing but the write stamps of those two granules, so two block reads
 * replace nine stores (F000000C). */
#ifdef SHO_RW189_TEST
int sho_n1_reset_skip=1;   /* the test compares against the nine stores */
#endif
static int n1_reset_done(void){
 uint32_t a[5],b[9];
#ifdef SHO_RW189_TEST
 if(!sho_n1_reset_skip)return 0;
#endif
 if(RB(a,0x08D856B4u,sizeof a)||RB(b,0x08D8B4C0u,sizeof b))return 0;
 return a[0]==4u&&!a[1]&&!a[3]&&!a[4]&&!b[0]&&!b[2]&&!b[4]&&!b[6]&&!b[8];
}
static void n1_material(uint32_t mat,uint32_t flags){   /* 089675A4 -> 089671D0 */
 uint32_t w[10];NRW_OLD_UNIT(NRW_OLD_RW_MATERIAL);ngu_rw_material(mat,flags);
#ifdef SHO_NGU_NO_SHADOW
 if(!R(N1_LIGHTING)&&!n1_reset_done())for(unsigned i=0;i<9;i++)W(n1_reset_addr[i],n1_reset_value[i]);
 return;
#endif
 if(R(N1_LIGHTING)){n1_put(w,n1_material_lit(n1_r,mat,flags,w));return;}
 n1_put(w,n1_material_prelit(n1_r,mat,w));
 for(unsigned i=0;i<9;i++)W(n1_reset_addr[i],n1_reset_value[i]);   /* 08969D50 */
}
/* fix mask, N1_DIRECT (SHO_NGU_NO_SHADOW builds, where no GE word is kept): the
 * sampler and raster go to ngu as fields (ngu_tex_sampler, ngu_tex_raster):
 * encoding them as words only for ngu_tex_words to take them apart was most of
 * F000000D. Live reads each call, as the note at the top of this file asks;
 * nothing is kept between meshes (a raster memo would have to read all these
 * words to know it is still right: the alternate raster, 088DE724 and the
 * callbacks all write them). */
#define SHO_FIX_N1_DIRECT 1
#if SHO_FIX_N1_DIRECT&&defined(SHO_NGU_NO_SHADOW)&&!defined(SHO_RW189_TEST)
void ngu_tex_sampler(const n1_sampler_state *s);
void ngu_tex_raster(const n1_raster_state *s);
static uint32_t n1_sampler_bits(uint32_t mat){n1_sampler_state s;n1_sampler_fields(n1_r,mat,&s);n1_words+=2;ngu_tex_sampler(&s);return s.bits;}
static void n1_texture(uint32_t raster,uint32_t ret){   /* 08967684 -> 08967398 */
 r_a0=raster;CALL(088DE724,ret);
 n1_raster_state s;n1_raster_fields(n1_r,raster,&s);
#if SHO_FIX_N1_FIELDS_ONLY
 n1_words+=s.levels*3u;ngu_tex_raster(&s);
#else
 if(n1_raster_regular(&s)){n1_words+=s.levels*3u;ngu_tex_raster(&s);return;}
 uint32_t w[24];const unsigned n=n1_raster(n1_r,raster,w);n1_put(w,n);ngu_tex_words(w,n);
#endif
}
#else
static uint32_t n1_sampler_bits(uint32_t mat){uint32_t w[2];const uint32_t b=n1_sampler(n1_r,mat,w);n1_put(w,2);ngu_tex_words(w,2);return b;}
static void n1_texture(uint32_t raster,uint32_t ret){   /* 08967684 -> 08967398 */
 r_a0=raster;CALL(088DE724,ret);
 uint32_t w[24];const unsigned n=n1_raster(n1_r,raster,w);n1_put(w,n);ngu_tex_words(w,n);
}
#endif
static void draw(uint32_t m,uint32_t ret){
 args(R(m+12),R(m+16),R(m+20),R(m+24),R(m+28));draws189++;NRW_OLD_UNIT(NRW_OLD_SPARE3);CALL(08982E6C,ret);
}
static void record(uint32_t m){
 /* Re-read cursor at each write, as the original does. This preserves alias
  * behaviour; taking a whole mesh/cursor snapshot here would change it. */
 uint32_t a=R(m+8),b=R(m+12),c=R(m+16),d=R(m+20),e=R(m+24),v=R(m+28);
 const uint32_t at=R(CURSOR);
 if(!at)return;
 /* Fable N4: seven words that cannot reach CURSOR or OWNER leave both as
  * read, so the re-reads return these values: one block store, then the
  * cursor (same bytes; one store epoch stamps them either way). */
 const uint32_t pa=at&PSP_ADDR_MASK;
 if(pa+28u<=CURSOR||pa>=OWNER+4u){
  const uint32_t w[7]={R(OWNER),a,b,c,d,e,v};
  if(!WB(at,w,sizeof w)){W(CURSOR,at+28);records189++;return;}
 }
 W(R(CURSOR),R(OWNER));W(R(CURSOR)+4,a);W(R(CURSOR)+8,b);
 W(R(CURSOR)+12,c);W(R(CURSOR)+16,d);W(R(CURSOR)+20,e);
 W(R(CURSOR)+24,v);W(CURSOR,R(CURSOR)+28);records189++;
}
static int sho_n2_gate(void);static void gpu_clip(uint32_t m,uint32_t ret);
static void clip(uint32_t m,int normal,uint32_t ret){
 W(0x08cf82b8u,R(m+8));clips189++;
 if(normal){args(R(m+12),R(m+16),R(m+20),R(m+24),R(m+28));r_t1=1;CALL(0897037C,ret);}
 else if(sho_n2_gate()&&R(m+16)==0x1ffu&&(R(m+12)==3||R(m+12)==4))gpu_clip(m,ret);
 else {r_a0=R(m+12);r_a1=R(m+16);r_a2=R(m+20);r_a3=R(m+28);CALL(08971324,ret);}
}
/* N2 submits the complete static mesh; GXM clips it in both passes. No
 * CPU-generated fragments exist here, so this path must not manufacture or
 * consume positional ranges in the legacy software-clip table. Other formats
 * retain their original producer/consumer and advance that table themselves.
 * Draw parameters are live, just like material/matrix state at this boundary. */
int sho_n2_on=1;
static int sho_n2_gate(void){return sho_n2_on;}
static uint64_t n2_whole,n2_replay,n2_boxes;
static void gpu_clip(uint32_t m,uint32_t ret){
 const uint32_t f=R(FLAGS);
 if(f&0x80){n2_replay++;draw(m,ret);return;}
 if(!(f&0x100))draw(m,ret);
 record(m);n2_whole++;
}
static void render_static_mesh_batches(uint32_t sp,uint32_t base,uint32_t count,uint32_t fp,uint32_t camera,uint32_t flags,uint32_t tail,uint32_t matrix){
 callbacks189++;meshes189+=count;
 if(!R(base)){
  args(base,count,fp,camera,flags);CALL(0896BCC8,0x0896bc84u);return;
 }
 uint32_t mode;
 if(!(fp&4)){
  W(sp+132,camera);
  if(flags&0x40)mode=(flags&8)?0x0896a984u:0x0896a758u;
  else if(flags&8)mode=0x0896a5e0u;
  else mode=0;
 }else{
  fp&=3;
  if(flags&0x40)mode=(flags&8)?0x0896b44cu:0x0896b174u;
  else if(flags&8)mode=0x0896af54u;
  else mode=1;
 }
 psp_write16(sp+128,count);
 if(mode>1){
  args(base,count,fp,camera,flags);
  switch(mode){
   case 0x0896a5e0u:CALL(0896A5E0,0x0896b9c0u);break;
   case 0x0896a758u:CALL(0896A758,0x0896b9ecu);break;
   case 0x0896a984u:CALL(0896A984,0x0896ba10u);break;
   case 0x0896af54u:CALL(0896AF54,0x0896bb94u);break;
   case 0x0896b174u:CALL(0896B174,0x0896bbbcu);break;
   case 0x0896b44cu:CALL(0896B44C,0x0896bbdcu);break;
  }
 }else{
  if(mode){W(sp+136,base);W(sp+132,camera);}
  r_a0=R(0x08d8d3e0u);CALL(08982C20,mode?0x0896ba40u:0x0896b90cu);
  r_a0=255;CALL(08982C48,mode?0x0896ba48u:0x0896b914u);
  for(uint32_t i=0;i<count;i++){
   uint32_t m=base+i*32;r_a0=R(m);material189++;
   CALL(08982C74,mode?0x0896ba84u:0x0896b944u);
   int visible=1;
   if(fp&1){r_a0=camera;r_a1=R(m+8);CALL(0896AC54,mode?0x0896baa0u:0x0896b960u);visible=r_v0==1;}
   if(!mode){
    if(fp&&visible){args(R(m+12),R(m+16),R(m+20),R(m+24),R(m+28));r_t1=0;clips189++;CALL(0897037C,0x0896b98cu);}
   }else if(fp&&(!(fp&1)||visible))clip(m,1,0x0896bb60u);
   else {if(!(R(FLAGS)&0x100))draw(m,0x0896bad4u);record(m);}
  }
 }
 r_a0=R(tail);if(r_a0){material189++;CALL(08982C74,0x0896bbf8u);}
 uint32_t p=R(matrix+count*64-56);
 if(R(p)){
  W(STATE+8,0);W(STATE+4,R(p));W(STATE+12,R(p+4));W(STATE+16,R(p+8));
  W(STATE+36,R(p+12));W(STATE+304,R(p+16));W(STATE+308,R(p+20));
  W(STATE+312,R(p+24));W(STATE+316,R(p+28));
 }
 W(STATE+192,0);W(STATE+200,0);
}
void sho_rw189_callback(void){
 render_static_mesh_batches(r_sp,r_s7,psp_read16(r_s0+6),r_fp,r_s4,r_s1,R(r_sp+148),R(r_sp+144));
}
/* Semantic model entry supplies its own host-local state. The old wrapper
 * above remains for existing ordinary/interior routes and differential tests. */
/* P63: profiler tags, see ngu.c NGU_PROF */
void sho_render_static_mesh_batches(uint32_t base,uint32_t count,uint32_t clip_mode,uint32_t camera,uint32_t flags,uint32_t tail,uint32_t matrix){
 const uint32_t saved=sho_prof_fn;ngu_phase(0xF0000011u);NRW_OLD_UNIT(NRW_OLD_RW189_BATCHES);
 render_static_mesh_batches(r_sp,base,count,clip_mode,camera,flags,tail,matrix);
 ngu_phase(saved);
}
/* Material binding, texture override and draw/record loop of 0896BCC8. */
/* P83: the loop takes its inputs as values; sp is the generated frame of the
 * interior route (its slots are written as before), 0 for the C entry. */
static void materials_loop(uint32_t sp,uint32_t base,uint32_t count,uint32_t fp,uint32_t camera,uint32_t flags,uint32_t *last_out,uint32_t *bits_out);
static void sho_rw189_materials_body(void);
void sho_rw189_materials(void){ const uint32_t saved=sho_prof_fn;ngu_phase(0xF0000012u);NRW_OLD_UNIT(NRW_OLD_0896BCC8);sho_rw189_materials_body();ngu_phase(saved); }
static void sho_rw189_materials_body(void){
 const uint32_t sp=r_sp,count=r_t2&65535;uint32_t last,bits;
 W(sp+8,count);W(sp,0);r_fp=0;
 if(count){W(sp+16,r_t1);W(sp+24,r_t1&0x84);W(sp+20,R(sp+4)&1);W(sp+28,0x08d8d3f0u);}
 materials_loop(sp,r_a0,count,R(sp+4),R(sp+12),r_t1,&last,&bits);
 /* Original postlude performs material restore and then the saved-GPR epilogue. */
 r_s4=last;r_fp=count;
}
/* P83 (Claude, 2026-10-31): 0896BCC8 as one C function (SHO_NGU_NO_SHADOW
 * builds): the mesh header, the vertex-colour VFPU state its callees read,
 * the loop, the mesh end and the texture state from the last sampler bits.
 * No guest frame; the four GE words of the prologue are not written. */
void sho_rw189_static_batches(void){
 const uint32_t base=r_a0,count=r_a1&65535,fp=r_a2&255,camera=r_a3,flags=r_t0;
 NRW_OLD_UNIT(NRW_OLD_0896BCC8);NRW_OLD_UNIT(NRW_OLD_RW_MESH_HEADER);ngu_rw_mesh_header(flags);
 if(!(R(FLAGS)&4)){psp_lv_q(0,0x08d8d3f0u);psp_vimm(67,255.0f);r_at=0x3b808081u;psp_mtv(99,r_at);}
 uint32_t last,bits;
 {const uint32_t saved=sho_prof_fn;ngu_phase(0xF0000012u);materials_loop(0,base,count,fp,camera,flags,&last,&bits);ngu_phase(saved);}
 if(!(R(FLAGS)&4))CALL(089676A0,0x0896c0ccu);
 if(last){
  W(STATE+4,last);W(STATE+8,0);W(STATE+12,bits&7);W(STATE+16,bits>>3&7);W(STATE+36,bits>>6&7);
  W(STATE+304,bits>>9&7);W(STATE+308,bits>>12&7);W(STATE+312,bits>>15&7);W(STATE+316,bits>>18&1);
 }
}
static void materials_loop(uint32_t sp,uint32_t base,uint32_t count,uint32_t fp,uint32_t camera,uint32_t flags,uint32_t *last_out,uint32_t *bits_out){
 uint32_t last=0,bits=0;
 for(uint32_t i=0;i<count;i++){
  const uint32_t m=base+i*32;
  ngu_phase(0xF000000Cu);   /* Fable R1 (diagnostic): the material words */
  uint32_t mat=(R(FLAGS)&4)?0:R(m+4);
  if(mat){
   material189++;if(sho_n1_on)n1_material(mat,flags);else{r_a0=mat;r_a1=flags;CALL(089675A4,0x0896be00u);}
   ngu_phase(0xF000000Du);   /* Fable R1 (diagnostic): sampler, raster, texture state */
   mat=R(mat);
   if(mat&&(flags&0x84)){
    if(R(mat)){
     if(R(FLAGS)&2){
      last=R(mat);uint32_t ext=last+R(0x08d8cbc0u),alternate=R(ext+100);
      if(alternate){
       uint32_t old=R(last+8);W(last+8,alternate);
       if(sho_n1_on){bits=n1_sampler_bits(mat);if(sp)W(sp,bits);n1_texture(last,0x089673b8u);}
       else{r_a0=mat;CALL(089675C0,0x0896be68u);bits=r_v0;if(sp)W(sp,bits);
       r_a0=last;CALL(08967684,0x0896be74u);}
       if((R(FLAGS)&0x200)&&R(TEXTURE)!=last){W(TEXTURE,last);W(OWNER,R(OWNER)+80);W(R(OWNER),0x20);W(R(OWNER)+4,R(TEXTURE));}
       if(!R(STATE+192)){r_a0=R(STATE+188);CALL(0898255C,0x0896bec8u);W(STATE+192,1);}
       W(last+8,old);
      }else{
       if((R(FLAGS)&0x200)&&R(TEXTURE)){W(TEXTURE,0);W(OWNER,R(OWNER)+80);W(R(OWNER),0x20);W(R(OWNER)+4,R(TEXTURE));}
       if(R(STATE+192)){r_a0=R(STATE+188);CALL(08982578,0x0896bf2cu);W(STATE+192,0);}
      }
     }else{
      if(sho_n1_on){bits=n1_sampler_bits(mat);if(sp)W(sp,bits);last=R(mat);n1_texture(last,0x089673b8u);}
      else{r_a0=mat;CALL(089675C0,0x0896bf40u);bits=r_v0;if(sp)W(sp,bits);last=R(mat);
      r_a0=last;CALL(08967684,0x0896bf50u);}
      if(!R(STATE+192)){r_a0=R(STATE+188);CALL(0898255C,0x0896bf64u);W(STATE+192,1);}
     }
    }else if(R(STATE+192)){r_a0=R(STATE+188);CALL(08982578,0x0896bf84u);W(STATE+192,0);}
   }else if(R(STATE+192)){r_a0=R(STATE+188);CALL(08982578,0x0896bfa0u);W(STATE+192,0);}
  }
  ngu_phase(0xF000000Eu);   /* Fable R1 (diagnostic): visibility, draw, record, clip */
  int visible=1;
  /* N2: a 0x1FF strip/list is drawn whole either way, so the box test that
   * chooses between direct and split drawing is not needed. Both passes skip
   * it for the same meshes. Whole meshes consume no software-clip ranges in
   * either pass; other formats retain their own matched range slots. */
  if(fp&1&&!(sho_n2_gate()&&R(m+16)==0x1ffu&&(R(m+12)==3||R(m+12)==4))){r_a0=camera;r_a1=R(m+8);CALL(0896AC54,0x0896bfc8u);visible=r_v0==1;}
  else if(fp&1)n2_boxes++;
  if(!fp||((fp&1)&&!visible)){
   if(!(R(FLAGS)&0x100))draw(m,0x0896bffcu);
   record(m);
  }else{
   clip(m,0,0x0896c088u);
   psp_lv_q(0,0x08d8d3f0u);psp_vimm(67,255.0f);r_at=0x3b808081u;psp_mtv(99,r_at);
  }
 }
 ngu_phase(0xF0000012u);
 *last_out=last;*bits_out=bits;
}
void sho_rw189_report(unsigned long long frame){
 fprintf(stderr,"PERF N2 frame=%llu on=%d whole=%llu replay=%llu boxes_skipped=%llu\n",frame,sho_n2_on,(unsigned long long)n2_whole,(unsigned long long)n2_replay,(unsigned long long)n2_boxes);n2_whole=n2_replay=n2_boxes=0;
 fprintf(stderr,"PERF N1 frame=%llu on=%d blocks=%llu words=%llu slow=%llu\n",frame,sho_n1_on,(unsigned long long)n1_blocks,(unsigned long long)n1_words,(unsigned long long)n1_slow);
 n1_blocks=n1_words=n1_slow=0;
 fprintf(stderr,"PERF RW189 frame=%llu callbacks=%llu meshes=%llu materials=%llu draws=%llu clips=%llu records=%llu native_mesh_control=1 original_state_helpers=1\n",frame,
 (unsigned long long)callbacks189,(unsigned long long)meshes189,(unsigned long long)material189,
 (unsigned long long)draws189,(unsigned long long)clips189,(unsigned long long)records189);
 callbacks189=meshes189=material189=draws189=clips189=records189=0;
}
