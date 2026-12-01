/* Claude 210: GE block transfers from a render target to guest RAM kept on
 * the GPU, as PPSSPP v1.20.4 does for this game (compat.ini
 * [BlockTransferAllowCreateFB] lists ULUS10285 "Avoids readback":
 * NotifyBlockTransferBefore creates a framebuffer at the RAM destination and
 * blits on the GPU; texturing from that address then uses it).
 *
 * SA_2_Mezzanine_D / TH_1_Auditorium, flashlight on: every frame the game
 * computes a 128x128 CLUT8 light index image on the GPU at 04170000 and
 * sceGuCopyImage (089833E4) copies it to RAM 094D5A50 (32 words x 128 rows),
 * which the light passes then sample. The CPU copy forced an export (fence
 * wait about 26 ms) and re-import drains every frame.
 *
 * Here the transfer's bytes are copied on the GPU into a "RAM image" (one
 * RGBA8 texel per 4 bytes; exact export semantics: the top-left sample of a
 * 2x pixel, 16-bit pixels packed by truncation) with its own fragment
 * notification. A CLUT8 texture read of those bytes is served from the image
 * by the palette pass (mode 3: byte x%4 of word x/4). The bytes reach guest
 * RAM without any wait once the GPU has passed the copy (polled at present),
 * or at once, waiting only for that copy, when anything reads or writes the
 * range through access_memory or the CPU texture path
 * (gpu_ram_copy_materialise: Sol integrates the remaining CPU fast paths).
 * A CPU write that lands before materialisation is detected by the RAM
 * generation and the image dropped (counted: cpu_overwritten).
 * Other layouts keep the original CPU transfer. Flag: gpu_ram_copy_enabled. */
#include "gpu_ram_copy.h"
static const char gpu_ram_copy_source[]=
"float byte8(float c){return floor(saturate(c)*255+0.5);}\n"
"float pack16(float4 c,float f){\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" if(f<0.5)return floor(r/8)+floor(g/4)*32+floor(b/8)*2048;\n"
" if(f<1.5)return floor(r/8)+floor(g/8)*32+floor(b/8)*1024+floor(a/128)*32768;\n"
" return floor(r/16)+floor(g/16)*16+floor(b/16)*256+floor(a/16)*4096;\n"
"}\n"
"/* u0: 1/source gw, 1/source gh, first source column, first source row; u1.x: source format */\n"
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform float4 u[2]) : COLOR0 {\n"
" float x=floor(screen.x),sy=(floor(screen.y)+u[0].w+0.25)*u[0].y;\n"
" if(u[1].x>2.5)return tex2D(tex,float2((x+u[0].z+0.25)*u[0].x,sy));\n"
" float q0=pack16(tex2D(tex,float2((2*x+u[0].z+0.25)*u[0].x,sy)),u[1].x),q1=pack16(tex2D(tex,float2((2*x+1+u[0].z+0.25)*u[0].x,sy)),u[1].x);\n"
" float h0=floor(q0/256),h1=floor(q1/256);\n"
" return float4(q0-h0*256,h0,q1-h1*256,h1)/255;\n"
"}\n";
int gpu_ram_copy_enabled=1;
static int gpu_ram_copy_ok;
static SceGxmFragmentProgram *gpu_ram_copy_fp;static const SceGxmProgramParameter *gpu_ram_copy_u;
#define GPU_RAM_COPIES 4u
typedef struct {
 int live,made,materialised,notified;sho_ram_image_layout layout;
 target image;unsigned image_bytes;              /* words x rows, never in targets[] */
 uint8_t *bytes;                                 /* Claude 211: what materialisation wrote, rows packed */
 const void *verified_ptr;uint64_t verified_generation;   /* RAM view last proved equal to bytes */
 SceGxmNotification done;int slot;              /* the copy's fragment notification */
 uint64_t ram_generation,serial,used;
} gpu_ram_copy_record;
static gpu_ram_copy_record gpu_ram_copies[GPU_RAM_COPIES];
static uint64_t gpu_ram_copy_verified,gpu_ram_copy_differs,gpu_ram_copy_consumer_deferred;
static uint64_t gpu_ram_copy_serial,gpu_ram_copy_count,gpu_ram_copy_bytes,gpu_ram_copy_us,gpu_ram_copy_texture_passes,gpu_ram_copy_texture_hits,
 gpu_ram_copy_polled,gpu_ram_copy_forced,gpu_ram_copy_forced_wait_us,gpu_ram_copy_cpu_overwritten;
static unsigned gpu_ram_copy_reject[6];   /* gate, destination, source, layout, texture, memory */
static uint64_t gpu_ram_copy_range_generation(const sho_ram_image_layout *l){
 return psp_mem_range_generation(l->dst,(uint32_t)(sho_ram_image_end(l)-l->dst));
}
/* The fragment notification end_writer164 reserved for the pass just ended. */
static int gpu_ram_copy_last_notification(SceGxmNotification *n){
 for(unsigned i=0;i<END125_SLOTS;i++)if(end125_slots[i].active&&end125_slots[i].fragment_value==end125_sequence&&end125_slots[i].fragment==end125_region+2*i+1){
  n->address=end125_slots[i].fragment;n->value=end125_slots[i].fragment_value;return (int)i;}
 return -1;
}
static int gpu_ram_copy_done(const gpu_ram_copy_record *r){
 if(!r->notified)return 0;
 /* a slot is reused only after its notification completed */
 return end125_slots[r->slot].fragment_value!=r->done.value||*r->done.address==r->done.value;
}
static void gpu_ram_copy_drop(gpu_ram_copy_record *r){r->live=0;r->materialised=0;r->notified=0;}
/* The image's bytes into guest RAM; waits only for this copy if needed. */
static void gpu_ram_copy_write_ram(gpu_ram_copy_record *r,int wait){
 if(!r->live||r->materialised)return;
 /* the render worker reads job snapshots, never live RAM: the guest thread
    materialises (access barriers, present poll) */
 if(render161_consumer){gpu_ram_copy_consumer_deferred++;return;}
 if(gpu_ram_copy_range_generation(&r->layout)!=r->ram_generation){gpu_ram_copy_cpu_overwritten++;gpu_ram_copy_drop(r);return;}
 if(!gpu_ram_copy_done(r)){
  if(!wait)return;
  const uint64_t at=sceKernelGetProcessTimeWide();
  end_scene();
  if(r->notified)CHECK(sceGxmNotificationWait(&r->done));else complete();
  gpu_ram_copy_forced_wait_us+=sceKernelGetProcessTimeWide()-at;
 }
 const sho_ram_image_layout *l=&r->layout;const unsigned pitch=(r->image.w+7)&~7u;
 inside_access++;
 for(unsigned y=0;y<l->rows;y++){
  uint8_t *ram=psp_mem_ptr(l->dst+y*l->pitch,l->row_bytes);
  uint8_t *kept=r->bytes+(size_t)y*l->row_bytes;memcpy(kept,(const uint32_t*)r->image.pixels+(size_t)y*pitch,l->row_bytes);
  if(ram){memcpy(ram,kept,l->row_bytes);psp_mem_mark_write(l->dst+y*l->pitch,l->row_bytes);}
 }
 inside_access--;
 r->ram_generation=gpu_ram_copy_range_generation(l);r->verified_ptr=NULL;
 __atomic_store_n(&r->materialised,1,__ATOMIC_RELEASE);   /* bytes complete before the worker sees the flag */
 if(wait)gpu_ram_copy_forced++;else gpu_ram_copy_polled++;
}
/* Interface for every CPU or GE access to guest RAM: the GPU-held bytes of
 * [addr, addr+bytes) are in RAM when this returns. */
static int gpu_ram_copy_pending(uint32_t addr,uint32_t bytes){
 for(unsigned i=0;i<GPU_RAM_COPIES;i++){const gpu_ram_copy_record *r=&gpu_ram_copies[i];
  if(r->live&&!r->materialised&&sho_ram_image_touches(&r->layout,canonical(addr),bytes))return 1;}
 return 0;
}
static void gpu_ram_copy_materialise(uint32_t addr,uint32_t bytes){
 addr=canonical(addr);
 for(unsigned i=0;i<GPU_RAM_COPIES;i++){gpu_ram_copy_record *r=&gpu_ram_copies[i];
  if(r->live&&!r->materialised&&sho_ram_image_touches(&r->layout,addr,bytes))gpu_ram_copy_write_ram(r,1);}
}
/* At present: images the GPU has finished go to RAM without waiting. */
static void gpu_ram_copy_poll(void){
 for(unsigned i=0;i<GPU_RAM_COPIES;i++)gpu_ram_copy_write_ram(&gpu_ram_copies[i],0);
}
static void gpu_ram_copy_pass(target *image,target *k,int kfmt,unsigned col,unsigned row,unsigned words,unsigned rows){
 float u[2][4]={{1.f/k->gw,1.f/k->gh,(float)col,(float)row},{(float)kfmt,0,0,0}};
 derived_pass(image,k,gpu_ram_copy_fp,gpu_ram_copy_u,(float*)u,8,-1,0,0,words,rows);
}
/* backend copy_memory: 1 when the transfer was taken on the GPU. */
static int gpu_ram_copy_try(const psp_block_transfer *c){
 if(!gpu_ram_copy_enabled||!gpu_ram_copy_ok){gpu_ram_copy_reject[0]++;return 0;}
 if(!c->width||!c->height||!c->src_stride||!c->dst_stride||(c->bpp!=2&&c->bpp!=4))return 0;
 const sho_ram_image_layout l={canonical(c->dst+(c->dst_y*c->dst_stride+c->dst_x)*c->bpp),c->dst_stride*c->bpp,c->width*c->bpp,c->height};
 if(l.dst<PSP_RAM_BASE||sho_ram_image_end(&l)>(uint64_t)PSP_RAM_BASE+PSP_RAM_SIZE||l.row_bytes%4||l.row_bytes>l.pitch){gpu_ram_copy_reject[1]++;return 0;}
 const uint32_t src=canonical(c->src+(c->src_y*c->src_stride+c->src_x)*c->bpp);
 /* Claude 211: the source is the newest target whose GPU-only pixels hold
    the rows (c110 took the first in table order: display 040D4000, whose
    extent reaches 04170000, and imported 128 stale RAM rows per copy). With
    no GPU-only owner RAM is current and the CPU copy needs no export. */
 target *k=NULL;unsigned col=0,row=0;int kfmt=0;uint64_t best=0;
 for(unsigned i=0;i<nt;i++){target *t=&targets[i];const target_info *ti=&live_info[i];
  if(t->addr==SG_SHADOW||(t->addr&VIEW_PARKED_BIT)||ti->fmt<0||ti->fmt>3||src<t->addr)continue;
  const unsigned tb=ti->fmt==3?4:2;unsigned x=0,y=0;
  if(!sho_ram_copy_source(src-t->addr,ti->stride*tb,tb,t->gw,t->gh,c->src_stride*c->bpp,l.row_bytes,l.rows,&x,&y))continue;
  const uint64_t rank=gpu_rows_owner_rank(ti,i,x,x+l.row_bytes/tb,y,y+l.rows);
  if(rank>best){best=rank;k=t;kfmt=ti->fmt;col=x;row=y;}
 }
 if(!k){gpu_ram_copy_reject[2]++;return 0;}
 /* a destination inside a render target keeps the CPU path (its rows are the target's) */
 for(unsigned i=0;i<nt;i++){const target *t=&targets[i];const target_info *ti=&live_info[i];
  if(t->addr==SG_SHADOW||(t->addr&VIEW_PARKED_BIT))continue;
  const uint64_t te=(uint64_t)t->addr+(uint64_t)ti->stride*t->gh*(ti->fmt==3?4:2);
  if(l.dst<te&&sho_ram_image_end(&l)>t->addr){gpu_ram_copy_reject[3]++;return 0;}
 }
 /* the destination record: the same layout is reused; an overlapping other
    one goes to RAM first (its bytes are older than this copy) */
 gpu_ram_copy_record *r=NULL;
 for(unsigned i=0;i<GPU_RAM_COPIES;i++){gpu_ram_copy_record *o=&gpu_ram_copies[i];
  if(!o->live)continue;
  if(!memcmp(&o->layout,&l,sizeof l)){r=o;continue;}
  if(sho_ram_image_touches(&o->layout,l.dst,(uint32_t)(sho_ram_image_end(&l)-l.dst)))gpu_ram_copy_write_ram(o,1),gpu_ram_copy_drop(o);
 }
 const unsigned words=l.row_bytes/4;
 if(!r){
  for(unsigned i=0;i<GPU_RAM_COPIES;i++)if(!gpu_ram_copies[i].live&&(!r||gpu_ram_copies[i].made&&gpu_ram_copies[i].image.gw==words&&gpu_ram_copies[i].image.gh==l.rows))r=&gpu_ram_copies[i];
  if(!r){gpu_ram_copy_record *oldest=NULL;for(unsigned i=0;i<GPU_RAM_COPIES;i++)if(!oldest||gpu_ram_copies[i].used<oldest->used)oldest=&gpu_ram_copies[i];
   gpu_ram_copy_write_ram(oldest,1);gpu_ram_copy_drop(oldest);r=oldest;}
 }
 if(r->made&&(r->image.gw!=words||r->image.gh!=l.rows)){derived_surface_release(&r->image);r->made=0;free(r->bytes);r->bytes=NULL;}
 if(!r->made){
  const unsigned bytes=((words+7)&~7u)*l.rows*4u;
  SceKernelFreeMemorySizeInfo m={.size=sizeof m};
  if(!sceKernelGetFreeMemorySize(&m)&&m.size_cdram<bytes+RETIRE200_MARGIN){gpu_ram_copy_reject[5]++;return 0;}
  uint8_t *kept=malloc((size_t)l.row_bytes*l.rows);if(!kept){gpu_ram_copy_reject[5]++;return 0;}
  render155_join();derived_surface_init(&r->image,words,l.rows,words,l.rows);r->made=1;r->image_bytes=bytes;free(r->bytes);r->bytes=kept;
  fprintf(stderr,"GPU_RAM_COPY image dst=%08X words=%u rows=%u bytes=%u\n",l.dst,words,l.rows,bytes);
 }
 const uint64_t at=sceKernelGetProcessTimeWide();
 /* every writer of k and its CPU rows reach k first, as for any GPU read */
 end_scene();import_target_rows(k,row,row+l.rows);
 gpu_ram_copy_pass(&r->image,k,kfmt,col,row,words,l.rows);
 r->slot=gpu_ram_copy_last_notification(&r->done);r->notified=r->slot>=0;
 r->live=1;r->materialised=0;r->verified_ptr=NULL;r->layout=l;r->serial=++gpu_ram_copy_serial;r->used=r->serial;
 r->ram_generation=gpu_ram_copy_range_generation(&l);
 target_last_use200[target_index(k)]=frame_count;
 gpu_ram_copy_count++;gpu_ram_copy_bytes+=(uint64_t)l.row_bytes*l.rows;gpu_ram_copy_us+=sceKernelGetProcessTimeWide()-at;
 return 1;
}
/* texture_for: a CLUT8 texture whose bytes are a pending RAM image. */
static int gpu_ram_copy_texture(SceGxmTexture *out){
 const psp_tex_state *ts=&tex_state;const psp_clut_state *cl=&clut_state;
 if(!gpu_ram_copy_ok||!derived_palette_ok||ts->fmt!=5||!ts->addr)return 0;
 const uint32_t a=canonical(ts->addr);
 gpu_ram_copy_record *r=NULL;unsigned first=0;
 for(unsigned i=0;i<GPU_RAM_COPIES;i++){gpu_ram_copy_record *o=&gpu_ram_copies[i];
  if(o->live&&sho_ram_image_touches(&o->layout,a,ts->stride*(uint32_t)ts->h)){r=o;break;}}
 if(!r)return 0;
 /* Claude 211: c110 compared range generations here; on the render worker
    they are the job snapshot's, of the whole captured texture envelope
    (64 KiB for this 16 KiB image), so they never matched and every lookup
    dropped the image (texture_passes=0). Exact rule instead: before
    materialisation the image is the newest content of these bytes (CPU
    writes reach gpu_ram_copy_materialise first, Sol's barrier); after it,
    the image still serves while the bytes this draw sees equal what was
    written, which is proved by comparison, once per RAM view. */
 /* the worker only reads records: the guest thread changes them (transfers
    run after a full drain; present polls and access barriers) */
 if(__atomic_load_n(&r->materialised,__ATOMIC_ACQUIRE)){
  const sho_ram_image_layout *l=&r->layout;
  const uint32_t span=(uint32_t)(sho_ram_image_end(l)-l->dst);
  if(render161_consumer&&sho_prim161_mapped_span(l->dst)<span){gpu_ram_copy_reject[4]++;return 0;}   /* not in this job's capture */
  const void *view=psp_mem_read_ptr(l->dst,span);
  const uint64_t g=gpu_ram_copy_range_generation(l);
  if(!view||!r->bytes){gpu_ram_copy_reject[4]++;return 0;}
  if(view!=r->verified_ptr||g!=r->verified_generation){
   for(unsigned y=0;y<l->rows;y++)if(memcmp((const uint8_t*)view+(size_t)y*l->pitch,r->bytes+(size_t)y*l->row_bytes,l->row_bytes)){
    gpu_ram_copy_differs++;if(!render161_consumer)gpu_ram_copy_drop(r);return 0;}
   r->verified_ptr=view;r->verified_generation=g;gpu_ram_copy_verified++;
  }
 }
 if(ts->swizzled||ts->max_level||ts->w<=0||ts->h<=0||!cl->addr||cl->mask<0||cl->mask>255||cl->shift<0||cl->shift>7||cl->start<0||cl->start>511||
    !sho_ram_image_holds_clut8(&r->layout,a,ts->stride,(uint32_t)ts->w,0,(unsigned)ts->h,&first)||
    !psp_mem_ptr(cl->addr,sho_palette_bytes(cl->fmt,cl->mask,cl->start))){
  gpu_ram_copy_reject[4]++;gpu_ram_copy_write_ram(r,1);return 0;}   /* the CPU decoder reads RAM (guest thread only) */
 const uint64_t cg=psp_mem_range_generation(cl->addr,sho_palette_bytes(cl->fmt,cl->mask,cl->start));
 derived_view *d=NULL;
 for(unsigned i=0;i<DERIVED_VIEW_SLOTS;i++){derived_view *v=&derived_views[i];
  if(v->made&&v->valid&&v->kind==DERIVED_PALETTE&&v->source==&r->image&&v->fence_value==(unsigned)r->serial&&v->addr==a&&v->fmt==5&&
     v->w==ts->w&&v->h==ts->h&&!memcmp(&v->clut,cl,sizeof *cl)&&v->clut_generation==cg){d=v;break;}}
 if(d)gpu_ram_copy_texture_hits++;
 else{
  const int lut=derived_palette_lut(cl);if(lut<0)return 0;
  d=derived_slot(DERIVED_PALETTE,(unsigned)ts->w,(unsigned)ts->h,1);if(!d){gpu_ram_copy_reject[5]++;return 0;}
  derived_palette_draw(&d->surface,&r->image,3,3,-(int)first,cl->shift,lut,(unsigned)ts->w,0,(unsigned)ts->h);
  d->valid=1;d->addr=a;d->stride=ts->stride;d->fmt=5;d->w=ts->w;d->h=ts->h;d->clut=*cl;d->clut_generation=cg;
  d->source=&r->image;d->source_addr=0;d->fence_address=NULL;d->fence_value=(unsigned)r->serial;d->r0=0;d->r1=(unsigned)ts->h;
  gpu_ram_copy_texture_passes++;
 }
 d->used=++derived_use_clock;r->used=++gpu_ram_copy_serial;
 const unsigned stride=(d->surface.w+7)&~7u;
 CHECK(sceGxmTextureInitLinearStrided(out,d->surface.pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,(unsigned)ts->w,(unsigned)ts->h,stride*4));
 CHECK(sho_gxm_sampler_configure(out,SCE_GXM_TEXTURE_FILTER_POINT));
 prepared_texture_w=ts->w;prepared_texture_h=ts->h;prepared_alpha_lo=0;prepared_alpha_hi=1;
 return 1;
}
static void gpu_ram_copy_report(uint64_t frame){
 fprintf(stderr,"PERF GPU_RAM_COPY frame=%llu enabled=%d ok=%d copies=%llu bytes=%llu copy_ms=%.3f texture_passes=%llu texture_hits=%llu to_ram_polled=%llu to_ram_forced=%llu forced_wait_ms=%.3f cpu_overwritten=%llu verified=%llu differs=%llu consumer_deferred=%llu reject_gate=%u destination=%u source=%u layout=%u texture=%u memory=%u\n",
  (unsigned long long)frame,gpu_ram_copy_enabled,gpu_ram_copy_ok,(unsigned long long)gpu_ram_copy_count,(unsigned long long)gpu_ram_copy_bytes,gpu_ram_copy_us/1000.,
  (unsigned long long)gpu_ram_copy_texture_passes,(unsigned long long)gpu_ram_copy_texture_hits,(unsigned long long)gpu_ram_copy_polled,(unsigned long long)gpu_ram_copy_forced,
  gpu_ram_copy_forced_wait_us/1000.,(unsigned long long)gpu_ram_copy_cpu_overwritten,
  (unsigned long long)gpu_ram_copy_verified,(unsigned long long)gpu_ram_copy_differs,(unsigned long long)gpu_ram_copy_consumer_deferred,
  gpu_ram_copy_reject[0],gpu_ram_copy_reject[1],gpu_ram_copy_reject[2],gpu_ram_copy_reject[3],gpu_ram_copy_reject[4],gpu_ram_copy_reject[5]);
 gpu_ram_copy_count=gpu_ram_copy_bytes=gpu_ram_copy_us=gpu_ram_copy_texture_passes=gpu_ram_copy_texture_hits=gpu_ram_copy_polled=gpu_ram_copy_forced=gpu_ram_copy_forced_wait_us=gpu_ram_copy_cpu_overwritten=0;
 gpu_ram_copy_verified=gpu_ram_copy_differs=gpu_ram_copy_consumer_deferred=0;
 memset(gpu_ram_copy_reject,0,sizeof gpu_ram_copy_reject);
}
/* Boot check against CPU references: the copy pass from 8888 and from each
 * 16-bit format (column/row offsets), and the CLUT8 palette read of an image. */
static void gpu_ram_copy_init(void){
 SceGxmProgram *p=derived_compile("gpu_ram_copy_f.cg",gpu_ram_copy_source,(unsigned)(sizeof gpu_ram_copy_source-1));
 if(!p){fprintf(stderr,"GPU_RAM_COPY GATE compile=0 enabled=0\n");return;}
 SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));
 gpu_ram_copy_u=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,gpu_ram_copy_u,8);
 SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&gpu_ram_copy_fp));
 if(!sho_selftests_on()){   /* boot1 known answer (console): GPU_RAM_COPY GATE errors=0 */
  gpu_ram_copy_ok=derived_palette_ok;
  fprintf(stderr,"GPU_RAM_COPY GATE compile=1 palette=%d enabled=%d known_answer=1\n",derived_palette_ok,gpu_ram_copy_ok&&gpu_ram_copy_enabled);
  return;
 }
 const unsigned saved_blocks=nb,S=(unsigned)scale,kpitch=(32*S+7)&~7u;
 target k,img,out;target_init(&k,0,32*S,16*S,32,16);derived_surface_init(&img,8,6,8,6);derived_surface_init(&out,32,6,32,6);
 unsigned errors=0,checked=0,seed=210;
 for(int kfmt=0;kfmt<4;kfmt++){
  for(unsigned i=0;i<kpitch*16*S;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;}
  for(unsigned i=0;i<8*6;i++)((uint32_t*)img.pixels)[i]=0xA5A5A5A5u^i;
  const unsigned col=kfmt==3?5:3,row=2;
  gpu_ram_copy_pass(&img,&k,kfmt,col,row,8,6);complete();
  for(unsigned y=0;y<6;y++)for(unsigned x=0;x<8;x++){
   const uint32_t *src=(uint32_t*)k.pixels+(size_t)(row+y)*S*kpitch;uint32_t want;
   if(kfmt==3)want=src[(col+x)*S];
   else want=(pack_rgba(src[(col+2*x)*S],kfmt)&0xFFFF)|(pack_rgba(src[(col+2*x+1)*S],kfmt)&0xFFFF)<<16;
   const uint32_t got=((uint32_t*)img.pixels)[y*8+x];checked++;
   if(got!=want){if(errors<6)fprintf(stderr,"GPU_RAM_COPY COPY MISMATCH fmt=%d x=%u y=%u got=%08X want=%08X\n",kfmt,x,y,got,want);errors++;}
  }
 }
 /* CLUT8 through the palette pass, texture row y = image row y+1 */
 if(derived_palette_ok){
  uint8_t palette_bytes[1024];for(unsigned i=0;i<sizeof palette_bytes;i++){seed=seed*1664525u+1013904223u;palette_bytes[i]=(uint8_t)(seed>>11);}
  for(int c=0;c<3;c++){
   const int cfmt=c==0?3:c,shift=c,mask=c==1?0x3F:255,start=c==2?32:0;
   uint32_t *lut=derived_lut_memory;sho_palette_lut_build(lut,palette_bytes,cfmt,mask,start);
   CHECK(sceGxmTextureInitLinear(&derived_lut_textures[0],lut,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,256,1,0));
   CHECK(sho_gxm_sampler_configure(&derived_lut_textures[0],SCE_GXM_TEXTURE_FILTER_POINT));
   for(unsigned i=0;i<8*6;i++){seed=seed*1664525u+1013904223u;((uint32_t*)img.pixels)[i]=seed;}
   for(unsigned i=0;i<32*6;i++)((uint32_t*)out.pixels)[i]=0x5A5A5A5Au^i;
   derived_palette_draw(&out,&img,3,3,-1,shift,0,32,0,5);complete();
   for(unsigned y=0;y<6;y++)for(unsigned x=0;x<32;x++){
    uint32_t want=0x5A5A5A5Au^(y*32+x);
    if(y<5){const uint32_t word=((uint32_t*)img.pixels)[(y+1)*8+x/4];const float bytes[4]={(float)((word>>(8*(x%4)))&255),0,0,0};
     want=lut[sho_palette_index_byte(bytes,shift)];}
    const uint32_t got=((uint32_t*)out.pixels)[y*32+x];checked++;
    if(got!=want){if(errors<12)fprintf(stderr,"GPU_RAM_COPY CLUT8 MISMATCH case=%d x=%u y=%u got=%08X want=%08X\n",c,x,y,got,want);errors++;}
   }
  }
  memset(derived_luts,0,sizeof derived_luts);
 }
 CHECK(sceGxmDestroyRenderTarget(k.rt));CHECK(sceGxmDestroyRenderTarget(img.rt));CHECK(sceGxmDestroyRenderTarget(out.rt));
 while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 stream_reset();
 gpu_ram_copy_ok=!errors&&derived_palette_ok;
 fprintf(stderr,"GPU_RAM_COPY GATE compile=1 checked=%u errors=%u palette=%d enabled=%d\n",checked,errors,derived_palette_ok,gpu_ram_copy_ok&&gpu_ram_copy_enabled);
}
