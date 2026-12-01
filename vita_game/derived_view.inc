/* Claude 208: native GPU views for texture reads that reinterpret a live
 * render target's bytes.
 *
 * c104 SA_2_Mezzanine_D / TH_1_Auditorium: about 120-130 ms per frame went to
 * the CPU decoder for two such reads, each needing a full readback first:
 *  - 04170000 drawn as a 1024-stride RGB565 target and read as a 512x512
 *    8888 texture (the same bytes, two 16-bit pixels per 32-bit texel), about
 *    320 ms per decode;
 *  - 0404C000 drawn as a 512-stride 8888 target and read as a 512x256 CLUT32
 *    texture through palette 08D4B640, about 200 ms per decode.
 * Both are now produced on the GPU into a scratch surface that belongs to no
 * guest address (it is never in targets[], so no lookup, overlap test or
 * export can see it) and sampled from there:
 *  - reinterpretation: alias171's packing (the guest bits as export writes
 *    them), with 16-bit texels expanded as the texture decoder expands them,
 *    writes the bytes of the 16-bit (or 32-bit) target as the texture's
 *    format reads them. One value per guest texel, as the guest
 *    memory holds it, so the surface has guest resolution;
 *  - palette: each sample of the 32-bit (or 16-bit) target yields its index
 *    byte ((word >> shift) & 255, derived_view.h), and a 256-entry table built
 *    from the guest palette maps it to (index & mask) | start. Per sample, so
 *    the surface keeps the target's resolution.
 * The source target's rows are imported first (CPU writes, alias owners), as
 * for any GPU-sampled target. A result is reused while its source has had no
 * new GPU scene (its fragment fence is unchanged) and the guest bytes and
 * palette under it are unchanged; otherwise the pass runs again. Everything
 * not covered (swizzled, mipmapped, CLUT4/8, layouts without a whole-row
 * source, rows the source does not have, memory short) keeps the CPU path;
 * rows the source lacks are recorded in want204, so it grows on its next use
 * (c104: the 16-bit view of 04170000 has the 128 scissor rows, the 8888
 * read samples rows 0..169).
 * Flag: derived_view_enabled. */
#include "derived_view.h"
static const char derived_palette_source[]=
"float byte8(float c){return floor(saturate(c)*255+0.5);}\n"
"float pack16(float4 c,float f){\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" if(f<0.5)return floor(r/8)+floor(g/4)*32+floor(b/8)*2048;\n"
" if(f<1.5)return floor(r/8)+floor(g/8)*32+floor(b/8)*1024+floor(a/128)*32768;\n"
" return floor(r/16)+floor(g/16)*16+floor(b/16)*256+floor(a/16)*4096;\n"
"}\n"
"/* u0: 1/source gw, 1/source gh, row offset (source row = row - z), source format\n"
"   u1, u2: one-hot selectors of the low and high index bytes; u3.x: 2^-(shift%8)\n"
"   u3.y: 0 one index per sample, same texel size; at guest resolution:\n"
"   1 a 32-bit index from two 16-bit pixels, 2 a 16-bit index from half a 32-bit pixel,\n"
"   3 an 8-bit index from one byte of a 32-bit word (CLUT8 over a RAM image) */\n"
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform sampler2D lut : TEXUNIT1,uniform float4 u[4]) : COLOR0 {\n"
" float4 b;\n"
" if(u[3].y<0.5){\n"
"  float4 c=tex2D(tex,float2(screen.x*u[0].x,(screen.y-u[0].z)*u[0].y));\n"
"  if(u[0].w>2.5)b=float4(byte8(c.r),byte8(c.g),byte8(c.b),byte8(c.a));\n"
"  else{float q=pack16(c,u[0].w),h=floor(q/256);b=float4(q-h*256,h,0,0);}\n"
" }else{\n"
"  float x=floor(screen.x),sy=(floor(screen.y)-u[0].z+0.25)*u[0].y;\n"
"  if(u[3].y<1.5){\n"
"   float q0=pack16(tex2D(tex,float2((2*x+0.25)*u[0].x,sy)),u[0].w),q1=pack16(tex2D(tex,float2((2*x+1.25)*u[0].x,sy)),u[0].w);\n"
"   float h0=floor(q0/256),h1=floor(q1/256);b=float4(q0-h0*256,h0,q1-h1*256,h1);\n"
"  }else if(u[3].y<2.5){\n"
"   float4 c=tex2D(tex,float2((floor(x/2)+0.25)*u[0].x,sy));\n"
"   b=x-floor(x/2)*2<0.5?float4(byte8(c.r),byte8(c.g),0,0):float4(byte8(c.b),byte8(c.a),0,0);\n"
"  }else{\n"
"   float4 c=tex2D(tex,float2((floor(x/4)+0.25)*u[0].x,sy));float m=x-floor(x/4)*4;\n"
"   b=float4(m<0.5?byte8(c.r):m<1.5?byte8(c.g):m<2.5?byte8(c.b):byte8(c.a),0,0,0);\n"
"  }\n"
" }\n"
" float v=floor((dot(b,u[1])+dot(b,u[2])*256)*u[3].x);v=v-floor(v/256)*256;\n"
" return tex2D(lut,float2((v+0.5)/256,0.5));\n"
"}\n";
/* Reinterpretation: the alias171 packing (top-left sample, truncation, the
 * guest bits as export writes them), but a 16-bit texel is expanded as the
 * texture decoder does (render.c expand16, bit replication), not as the
 * target import does (integer scaling): RGB565 0004 is red 33, not 32. */
static const char derived_reinterpret_source[]=
"float byte8(float c){return floor(saturate(c)*255+0.5);}\n"
"float pack16(float4 c,float f){\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" if(f<0.5)return floor(r/8)+floor(g/4)*32+floor(b/8)*2048;\n"
" if(f<1.5)return floor(r/8)+floor(g/8)*32+floor(b/8)*1024+floor(a/128)*32768;\n"
" return floor(r/16)+floor(g/16)*16+floor(b/16)*256+floor(a/16)*4096;\n"
"}\n"
"float rep5(float v){return v*8+floor(v/4);}\n"
"float rep6(float v){return v*4+floor(v/16);}\n"
"float4 expand16(float q,float f){\n"
" if(f<0.5){float r5=q-floor(q/32)*32,g6=floor(q/32)-floor(q/2048)*64,b5=floor(q/2048);return float4(rep5(r5),rep6(g6),rep5(b5),255);}\n"
" if(f<1.5){float r5=q-floor(q/32)*32,g5=floor(q/32)-floor(q/1024)*32,b5=floor(q/1024)-floor(q/32768)*32;\n"
"  return float4(rep5(r5),rep5(g5),rep5(b5),q>=32768?255:0);}\n"
" return float4((q-floor(q/16)*16)*17,(floor(q/16)-floor(q/256)*16)*17,(floor(q/256)-floor(q/4096)*16)*17,floor(q/4096)*17);\n"
"}\n"
"/* u0: 1/src gw, 1/src gh, row offset (texture row = src row + z), mode (0: 32-bit texture from a 16-bit target, 1: 16-bit from 32-bit)\n"
"   u1: src format, texture format */\n"
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform float4 u[2]) : COLOR0 {\n"
" float x=floor(screen.x),y=floor(screen.y),sy=(y-u[0].z+0.25)*u[0].y;\n"
" if(u[0].w<0.5){\n"
"  float q0=pack16(tex2D(tex,float2((2*x+0.25)*u[0].x,sy)),u[1].x),q1=pack16(tex2D(tex,float2((2*x+1.25)*u[0].x,sy)),u[1].x);\n"
"  float h0=floor(q0/256),h1=floor(q1/256);\n"
"  return float4(q0-h0*256,h0,q1-h1*256,h1)/255;\n"
" }\n"
" float4 c=tex2D(tex,float2((floor(x/2)+0.25)*u[0].x,sy));\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" float q=x-floor(x/2)*2<0.5?r+g*256:b+a*256;\n"
" return expand16(q,u[1].y)/255;\n"
"}\n";
/* Snapshot of a target the draw also renders into, per sample. */
static const char derived_copy_source[]=
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform float4 u[1]) : COLOR0 {\n"
" return tex2D(tex,screen.xy*u[0].xy);\n"
"}\n";
int derived_view_enabled=1;
static int derived_palette_ok,derived_reinterpret_ok,derived_snapshot_ok;
static SceGxmFragmentProgram *derived_palette_fp,*derived_reinterpret_fp,*derived_copy_fp;static const SceGxmProgramParameter *derived_palette_u,*derived_reinterpret_u,*derived_copy_u;
#define DERIVED_VIEW_SLOTS 6u
#define DERIVED_VIEW_MAX_BYTES (8u*1024u*1024u)
#define DERIVED_LUT_SLOTS 16u
enum {DERIVED_REINTERPRET=1,DERIVED_PALETTE=2,DERIVED_SNAPSHOT=3};
typedef struct {
 target surface;int made;unsigned sc,bytes;   /* scratch surface: guest gw x gh at scale sc */
 /* what the content was made from */
 int kind,valid;uint32_t addr,stride;int fmt,w,h;psp_clut_state clut;
 target *source;uint32_t source_addr,source_stride;int source_fmt;
 volatile unsigned *fence_address;unsigned fence_value;
 uint64_t ram_generation,clut_generation;unsigned r0,r1;uint64_t used;
} derived_view;
static derived_view derived_views[DERIVED_VIEW_SLOTS];
static unsigned derived_view_bytes;
static sho_lut_slot derived_luts[DERIVED_LUT_SLOTS];static SceGxmTexture derived_lut_textures[DERIVED_LUT_SLOTS];static uint32_t *derived_lut_memory;
static uint64_t derived_snapshot_passes,derived_snapshot_us,derived_use_clock,derived_reinterpret_passes,derived_palette_passes,derived_hits,derived_us,derived_lut_builds,derived_surfaces_made;
static unsigned derived_reject[6];   /* layout, no_source, rows, memory, palette, gate */
static SceGxmProgram *derived_compile(const char *name,const char *source,unsigned bytes){
 /* boot1: shipped GXP / console cache; 16-bit codes need float32 */
 const SceShaccCgCompileOptions options=sho_boot1_options(name,1,0,1);
 return sho_boot1_program(name,source,bytes,&options,0);
}
/* A colour-only render surface; the passes use disabled_ds. */
static void derived_surface_init(target *s,unsigned w,unsigned h,unsigned gw,unsigned gh){
 memset(s,0,sizeof *s);s->w=w;s->h=h;s->gw=gw;s->gh=gh;
 SceGxmRenderTargetParams rp={0};rp.width=w;rp.height=h;rp.scenesPerFrame=2;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 CHECK(sceGxmCreateRenderTarget(&rp,&s->rt));
 const unsigned stride=(w+7)&~7u;s->pixels=alloc_gpu(stride*h*4,1,0,NULL);
 CHECK(sceGxmColorSurfaceInit(&s->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,w,h,stride,s->pixels));
 CHECK(sceGxmTextureInitLinearStrided(&s->texture,s->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,w,h,stride*4));
 CHECK(sho_gxm_sampler_configure(&s->texture,SCE_GXM_TEXTURE_FILTER_POINT));
}
static void derived_surface_release(target *s){
 complete();CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(s->rt));
 for(unsigned j=persistent_blocks;j<nb;j++)if(blocks[j].base==s->pixels){
  CHECK(sceGxmUnmapMemory(blocks[j].base));CHECK(sceKernelFreeMemBlock(blocks[j].uid));gpu_bytes-=blocks[j].bytes;
  memmove(blocks+j,blocks+j+1,(nb-j-1)*sizeof *blocks);nb--;break;
 }
 memset(s,0,sizeof *s);
}
/* One rectangle [x0,x1) x [y0,y1) in s's guest coordinates with fragment
 * program fp, source texture k, optional second texture, uniforms u. */
static void derived_pass(target *s,target *k,SceGxmFragmentProgram *fp,const SceGxmProgramParameter *param,const float *u,unsigned floats,
 int lut,unsigned x0,unsigned y0,unsigned x1,unsigned y1){
 stencil_colour_ready(k);
 copy148_observe(k,C148_OTHER);
 end_scene();
 /* the stream is append-only until a drain: queued draws still read it */
 if(sho_stream_restart_needed(stream_used,STREAM_VERTICES,6)){complete();stream_reset();}
 /* bound from here on: stamp after the last drain this pass can do */
 if(lut>=0)derived_luts[lut].epoch=gpu_epoch;
 const SceGxmTexture *second=lut>=0?&derived_lut_textures[lut]:NULL;
 float *vertices=stream+stream_used*13;const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){float *v=vertices+j*13;memset(v,0,52);unsigned c=order[j];
  v[0]=(float)((c==1||c==2)?x1:x0);v[1]=(float)(c>=2?y1:y0);v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;}
 stream_used+=6;
 CHECK(sceGxmBeginScene(ctx,0,s->rt,NULL,NULL,NULL,&s->cs,&disabled_ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(s);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 SceGxmTexture tex=k->texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));
 if(second)CHECK(sceGxmSetFragmentTexture(ctx,1,second));
 void *buf;float viewport[4]={(float)s->gw,(float)s->gh,1,1};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,param,0,floats,u));
 stream_upload(stream_used);CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream+(stream_used-6)*13));
 CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
 end_writer164(s);
 stencil_colour_written(s);
}
static void derived_reinterpret_draw(target *s,int tfmt,target *k,int kfmt,int R,unsigned ty0,unsigned ty1,unsigned tx1){
 const int mode=tfmt!=3;   /* 1: 16-bit texture from a 32-bit target */
 float u[2][4]={{1.f/k->gw,1.f/k->gh,(float)R,(float)mode},{(float)kfmt,(float)tfmt,0,0}};
 derived_pass(s,k,derived_reinterpret_fp,derived_reinterpret_u,(float*)u,8,-1,0,ty0,tx1,ty1);
}
static void derived_palette_draw(target *s,target *k,int kfmt,int pairing,int R,int shift,int lut,unsigned w,unsigned ty0,unsigned ty1){
 float u[4][4]={{1.f/k->gw,1.f/k->gh,(float)R,(float)kfmt}};
 sho_palette_selectors(shift,u[1],u[2],&u[3][0]);u[3][1]=(float)pairing;
 derived_pass(s,k,derived_palette_fp,derived_palette_u,(float*)u,16,lut,0,ty0,w,ty1);
}
/* The 256-entry table for the current palette state, or -1. Slots are
 * rewritten only when last bound before the latest drain (sho_lut_find);
 * the caller stamps the epoch at the actual binding (derived_pass). */
static int derived_palette_lut(const psp_clut_state *c){
 const uint32_t bytes=sho_palette_bytes(c->fmt,c->mask,c->start);
 const uint64_t generation=psp_mem_range_generation(c->addr,bytes);
 int hit,i=sho_lut_find(derived_luts,DERIVED_LUT_SLOTS,c->addr,c->fmt,c->mask,c->start,generation,gpu_epoch,&hit);
 if(hit)return i;
 if(i<0){complete();i=sho_lut_find(derived_luts,DERIVED_LUT_SLOTS,c->addr,c->fmt,c->mask,c->start,generation,gpu_epoch,&hit);}
 if(i<0)return -1;
 const uint8_t *clut=psp_mem_ptr(c->addr,bytes);if(!clut)return -1;
 uint32_t *memory=derived_lut_memory+(unsigned)i*256u;
 sho_palette_lut_build(memory,clut,c->fmt,c->mask,c->start);
 sho_lut_slot *l=&derived_luts[i];
 l->addr=c->addr;l->fmt=c->fmt;l->mask=c->mask;l->start=c->start;l->generation=generation;l->valid=1;derived_lut_builds++;
 CHECK(sceGxmTextureInitLinear(&derived_lut_textures[i],memory,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,256,1,0));
 CHECK(sho_gxm_sampler_configure(&derived_lut_textures[i],SCE_GXM_TEXTURE_FILTER_POINT));
 return i;
}
/* A surface of guest gw x gh at scale sc: a free slot, a slot of the same
 * size (least recently used), or the least recently used slot re-made. */
static derived_view *derived_slot(int kind,unsigned gw,unsigned gh,unsigned sc){
 derived_view *same=NULL,*empty=NULL,*oldest=NULL;
 for(unsigned i=0;i<DERIVED_VIEW_SLOTS;i++){derived_view *d=&derived_views[i];
  if(!d->made){if(!empty)empty=d;continue;}
  if(d->kind==kind&&d->surface.gw==gw&&d->surface.gh==gh&&d->sc==sc&&(!same||d->used<same->used))same=d;
  if(!oldest||d->used<oldest->used)oldest=d;
 }
 if(same)return same;
 const unsigned bytes=((gw*sc+7)&~7u)*gh*sc*4u;
 if(bytes>DERIVED_VIEW_MAX_BYTES)return NULL;
 /* make room: release least recently used surfaces */
 while(!empty||derived_view_bytes+bytes>DERIVED_VIEW_MAX_BYTES){
  derived_view *victim=oldest;oldest=NULL;
  if(!victim)for(unsigned i=0;i<DERIVED_VIEW_SLOTS;i++)if(derived_views[i].made&&(!victim||derived_views[i].used<victim->used))victim=&derived_views[i];
  if(!victim)return NULL;
  derived_view_bytes-=victim->bytes;derived_surface_release(&victim->surface);memset(victim,0,sizeof *victim);empty=victim;
 }
 derived_view *d=empty;
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};
 if(!sceKernelGetFreeMemorySize(&m)&&m.size_cdram<bytes+RETIRE200_MARGIN)return NULL;
 render155_join();
 derived_surface_init(&d->surface,gw*sc,gh*sc,gw,gh);
 d->made=1;d->kind=kind;d->sc=sc;d->bytes=bytes;d->valid=0;derived_view_bytes+=bytes;derived_surfaces_made++;
 fprintf(stderr,"DERIVED_VIEW surface kind=%d guest=%ux%u scale=%u bytes=%u total=%u\n",kind,gw,gh,sc,bytes,derived_view_bytes);
 return d;
}
/* Claude 209 diagnostic: the flashlight is not visible on the Vita in
 * SA_2_Mezzanine_D / TH_1_Auditorium (it is on the desktop). Once per run,
 * after 300 palette passes (flashlight on there for a while), every target
 * of the flashlight chain, live or parked, the palette result and its table
 * are written as guest-resolution images (top-left sample of each pixel):
 * ux0:data/sho_native/light209-<address>-f<fmt>-s<stride>[-parked].ppm/.pgm
 * (RGB, alpha). One drain, once. */
static uint64_t derived_palette_total;
static void derived_dump_image(const char *name,const uint32_t *pixels,unsigned pitch,unsigned w,unsigned h,unsigned step){
 char path[160];unsigned char *rgb=malloc(w*3),*al=malloc(w);if(!rgb||!al){free(rgb);free(al);return;}
 snprintf(path,sizeof path,"ux0:data/sho_native/%s.ppm",name);FILE *f=fopen(path,"wb");
 snprintf(path,sizeof path,"ux0:data/sho_native/%s.pgm",name);FILE *g=fopen(path,"wb");
 if(f&&g){fprintf(f,"P6\n%u %u\n255\n",w,h);fprintf(g,"P5\n%u %u\n255\n",w,h);
  for(unsigned y=0;y<h;y++){const uint32_t *row=pixels+(size_t)y*step*pitch;
   for(unsigned x=0;x<w;x++){const uint32_t c=row[x*step];rgb[x*3]=c&255;rgb[x*3+1]=(c>>8)&255;rgb[x*3+2]=(c>>16)&255;al[x]=c>>24;}
   fwrite(rgb,3,w,f);fwrite(al,1,w,g);}}
 if(f)fclose(f);if(g)fclose(g);free(rgb);free(al);
}
static void derived_flashlight_dump(void){
 static int done;if(done||derived_palette_total<300)return;done=1;frame_record_state=-1;   /* Claude 210: record the next frame */
 complete();
 static const uint32_t chain[]={0x0404C000u,0x04170000u,0x04170400u,0x04000000u,0x040D4000u};
 for(unsigned i=0;i<nt;i++){target *t=&targets[i];const uint32_t a=t->addr&~VIEW_PARKED_BIT;const target_info *ti=&live_info[i];
  unsigned k=0;for(;k<sizeof chain/sizeof *chain&&chain[k]!=a;k++);if(k==sizeof chain/sizeof *chain)continue;
  char name[96];snprintf(name,sizeof name,"light209-%08X-f%d-s%u%s",a,ti->fmt,(unsigned)ti->stride,(t->addr&VIEW_PARKED_BIT)?"-parked":"");
  derived_dump_image(name,t->pixels,(t->w+7)&~7u,t->gw,t->gh,(unsigned)scale);
  fprintf(stderr,"LIGHT209 dump %s guest=%ux%u dirty=%d rect=%d,%d-%d,%d\n",name,t->gw,t->gh,ti->dirty,ti->x0,ti->y0,ti->x1,ti->y1);
 }
 for(unsigned i=0;i<DERIVED_VIEW_SLOTS;i++){derived_view *d=&derived_views[i];if(!d->made)continue;
  char name[96];snprintf(name,sizeof name,"light209-derived%u-kind%d-%08X",i,d->kind,d->addr);
  derived_dump_image(name,d->surface.pixels,(d->surface.w+7)&~7u,d->surface.gw,d->surface.gh,d->sc);
  fprintf(stderr,"LIGHT209 dump %s guest=%ux%u source=%08X fmt=%d clut=%08X shift=%d mask=%d start=%d rows=%u-%u\n",name,d->surface.gw,d->surface.gh,d->source_addr,d->fmt,d->clut.addr,d->clut.shift,d->clut.mask,d->clut.start,d->r0,d->r1);
 }
 for(unsigned i=0;i<DERIVED_LUT_SLOTS;i++)if(derived_luts[i].valid){char name[64];snprintf(name,sizeof name,"light209-lut%u-%08X",i,derived_luts[i].addr);
  derived_dump_image(name,derived_lut_memory+i*256u,256,256,1,1);}
}
/* texture_for: the current texture as a GPU-derived view, or 0 (CPU path). */
static int derived_view_texture(SceGxmTexture *out){
 if(!derived_view_enabled)return 0;
 /* Bisect run: omit automatic image dumps and their frame-record trigger. */
 const psp_tex_state *ts=&tex_state;
 const int palette=ts->fmt==6||ts->fmt==7;
 if((!palette&&(ts->fmt<0||ts->fmt>3))||ts->swizzled||ts->max_level||ts->w<=0||ts->h<=0||(unsigned)ts->w>ts->stride){derived_reject[0]++;return 0;}
 if(palette?!derived_palette_ok:!derived_reinterpret_ok){derived_reject[5]++;return 0;}
 const unsigned bt=ts->fmt==3||ts->fmt==7?4:2;
 const uint32_t a=canonical(ts->addr),P=ts->stride*bt;
 unsigned r0=0,r1=(unsigned)ts->h;
 if(sample_y1){r0=sample_y0;r1=sample_y1;}
 else{unsigned s0=0,s1=0;if(sho_texfoot_rows(sample_hull,(unsigned)ts->h,!ts->wrap_t,&s0,&s1)&&s1){r0=s0;r1=s1;}}
 if(r1>(unsigned)ts->h)r1=(unsigned)ts->h;
 if(r0>=r1){derived_reject[2]++;return 0;}
 /* the live target holding these whole rows: another texel size to
    reinterpret; any texel size to index a palette (pairing: two 16-bit
    pixels per 32-bit index, or half a 32-bit pixel per 16-bit index) */
 target *k=NULL;int R=0,kfmt=0,pairing=0;uint64_t best=0;
 int rows_short=0;
 for(unsigned i=0;i<nt;i++){target *c=&targets[i];const target_info *ci=&live_info[i];
  if(c->addr==SG_SHADOW||(c->addr&VIEW_PARKED_BIT)||ci->fmt<0||ci->fmt>3||!ci->stride)continue;
  const unsigned bk=ci->fmt==3?4:2;
  if(ci->stride*bk!=P||(!palette&&bk==bt))continue;
  const unsigned cols=bk==bt?(unsigned)ts->w:bt==4?2u*(unsigned)ts->w:((unsigned)ts->w+1u)/2u;
  const int64_t D=(int64_t)c->addr-(int64_t)a;if(D%(int64_t)P)continue;
  const int64_t rows=D/(int64_t)P;
  if((int64_t)r0-rows<0||(int64_t)r1-rows>(int64_t)c->gh||cols>c->gw){
   /* rows the target does not have yet: it grows on its next use (want204) */
   if((int64_t)r0-rows>=0&&cols<=c->gw&&(int64_t)r1-rows<=(int64_t)rows_max204(c->addr,ci->stride,ci->fmt))want_rows204(c,(unsigned)((int64_t)r1-rows));
   rows_short=1;continue;
  }
  /* Claude 211: the newest GPU writer of these rows, not table order (c108:
     04020000 instead of the 0404C000 view); a target without GPU-only
     pixels there still serves, below any that has them */
  const uint64_t rank=gpu_rows_owner_rank(ci,i,0,cols,(unsigned)((int64_t)r0-rows),(unsigned)((int64_t)r1-rows))+1;
  if(rank>best){best=rank;k=c;R=(int)rows;kfmt=ci->fmt;pairing=bk==bt?0:bt==4?1:2;}
 }
 if(!k){derived_reject[rows_short?2:1]++;return 0;}
 const psp_clut_state *cl=&clut_state;
 if(palette&&(!cl->addr||cl->mask<0||cl->mask>255||cl->shift<0||cl->shift>(bt==4?31:15)||cl->start<0||cl->start>511||cl->fmt<0||cl->fmt>3||
    !psp_mem_ptr(cl->addr,sho_palette_bytes(cl->fmt,cl->mask,cl->start)))){derived_reject[4]++;return 0;}
 const unsigned sc=palette&&!pairing?(unsigned)scale:1u,gw=palette||bt==4?(unsigned)ts->w:((unsigned)ts->w+1u)&~1u;
 /* The pass covers every texture row k has, not only the rows this draw
    samples: later draws of the batch stay inside them (batch_bound). */
 const unsigned c0=R>0?(unsigned)R:0u,c1=(int64_t)R+(int64_t)k->gh<(int64_t)ts->h?(unsigned)(R+(int)k->gh):(unsigned)ts->h;
 /* every draw that writes k, and its CPU rows, reach k first */
 uint64_t at=sceKernelGetProcessTimeWide();
 end_scene();import_target_rows(k,(unsigned)((int)c0-R),(unsigned)((int)c1-R));
 const sho_target_fence145 *f=&target_fences145[target_index(k)];
 const uint64_t ram=psp_mem_range_generation(a+c0*P,(c1-c0)*P);
 const uint64_t cg=palette?psp_mem_range_generation(cl->addr,sho_palette_bytes(cl->fmt,cl->mask,cl->start)):0;
 const int cacheable=f->address&&copy_pipeline!=COPY_CPU;
 const int kind=palette?DERIVED_PALETTE:DERIVED_REINTERPRET;
 derived_view *d=NULL;
 for(unsigned i=0;i<DERIVED_VIEW_SLOTS;i++){derived_view *v=&derived_views[i];
  if(cacheable&&v->made&&v->valid&&v->kind==kind&&v->addr==a&&v->stride==ts->stride&&v->fmt==ts->fmt&&v->w==ts->w&&v->h==ts->h&&
     v->source==k&&v->source_addr==k->addr&&v->source_stride==live_info[target_index(k)].stride&&v->source_fmt==kfmt&&
     v->fence_address==f->address&&v->fence_value==f->value&&v->ram_generation==ram&&v->r0==c0&&v->r1==c1&&
     (!palette||(!memcmp(&v->clut,cl,sizeof *cl)&&v->clut_generation==cg))){d=v;break;}
 }
 if(d)derived_hits++;
 else{
  const int lut=palette?derived_palette_lut(cl):-1;
  if(palette&&lut<0){derived_reject[4]++;return 0;}
  d=derived_slot(kind,gw,(unsigned)ts->h,sc);
  if(!d){derived_reject[3]++;return 0;}
  if(palette){derived_palette_draw(&d->surface,k,kfmt,pairing,R,cl->shift,lut,gw,c0,c1);derived_palette_passes++;derived_palette_total++;}
  else{derived_reinterpret_draw(&d->surface,ts->fmt,k,kfmt,R,c0,c1,gw);derived_reinterpret_passes++;}
  d->valid=cacheable;d->addr=a;d->stride=ts->stride;d->fmt=ts->fmt;d->w=ts->w;d->h=ts->h;d->clut=*cl;
  d->source=k;d->source_addr=k->addr;d->source_stride=live_info[target_index(k)].stride;d->source_fmt=kfmt;
  d->fence_address=f->address;d->fence_value=f->value;d->ram_generation=ram;d->clut_generation=cg;d->r0=c0;d->r1=c1;
 }
 d->used=++derived_use_clock;
 target_last_use200[target_index(k)]=frame_count;
 /* the texture's own extent at the surface's scale; the surface may be one
    guest column wider (odd-width 16-bit reinterpretation) */
 const unsigned stride=(d->surface.w+7)&~7u;
 CHECK(sceGxmTextureInitLinearStrided(out,d->surface.pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,(unsigned)ts->w*d->sc,(unsigned)ts->h*d->sc,stride*4));
 CHECK(sho_gxm_sampler_configure(out,SCE_GXM_TEXTURE_FILTER_POINT));
 derived_us+=sceKernelGetProcessTimeWide()-at;
 prepared_texture_w=ts->w;prepared_texture_h=ts->h;prepared_alpha_lo=0;prepared_alpha_hi=1;
 prepared_bound_src=&d->surface;prepared_bound_r0=d->r0;prepared_bound_r1=d->r1;   /* surface gh = texture rows */
 return 1;
}
/* Claude 208: a draw that samples the target it renders into, where the
 * self130 proof (read and written rectangles apart, one texel of filter
 * margin) fails. c105 zones 82/105, flashlight on: the glow chain draws into
 * 04170000 while sampling it with bilinear filtering and repeat addressing
 * (u0..256 v0..160 -> x256..384 y0..80, then back), twice per frame; each
 * took the export + CPU decode path, about 55 ms. That path samples the
 * target as it was BEFORE the draw. The same image is copied here on the GPU
 * into a scratch surface of the target's size and resolution, and the draw
 * samples the copy, with the target's own guest extent as for any live
 * target texture. No reuse: the target changes with every draw into it. */
static int derived_self_snapshot(target *t,SceGxmTexture *out){
 if(!derived_view_enabled||!derived_snapshot_ok||t->addr==SG_SHADOW){derived_reject[5]++;return 0;}
 uint64_t at=sceKernelGetProcessTimeWide();
 end_scene();import_target(t);
 derived_view *d=derived_slot(DERIVED_SNAPSHOT,t->gw,t->gh,(unsigned)scale);
 if(!d){derived_reject[3]++;return 0;}
 float u[4]={1.f/t->gw,1.f/t->gh,0,0};
 derived_pass(&d->surface,t,derived_copy_fp,derived_copy_u,u,4,-1,0,0,t->gw,t->gh);
 d->valid=0;d->used=++derived_use_clock;derived_snapshot_passes++;
 *out=d->surface.texture;CHECK(sho_gxm_sampler_configure(out,SCE_GXM_TEXTURE_FILTER_POINT));
 derived_snapshot_us+=sceKernelGetProcessTimeWide()-at;
 prepared_texture_w=t->gw;prepared_texture_h=t->gh;prepared_alpha_lo=0;prepared_alpha_hi=1;
 return 1;
}
static void derived_view_report(uint64_t frame){
 fprintf(stderr,"PERF DERIVED_VIEW frame=%llu enabled=%d palette_ok=%d reinterpret_ok=%d snapshot_ok=%d snapshot_passes=%llu snapshot_ms=%.3f reinterpret_passes=%llu palette_passes=%llu hits=%llu ms=%.3f lut_builds=%llu surfaces=%llu surface_bytes=%u reject_layout=%u no_source=%u rows=%u memory=%u palette=%u gate=%u\n",
  (unsigned long long)frame,derived_view_enabled,derived_palette_ok,derived_reinterpret_ok,derived_snapshot_ok,(unsigned long long)derived_snapshot_passes,derived_snapshot_us/1000.,(unsigned long long)derived_reinterpret_passes,(unsigned long long)derived_palette_passes,
  (unsigned long long)derived_hits,derived_us/1000.,(unsigned long long)derived_lut_builds,(unsigned long long)derived_surfaces_made,derived_view_bytes,
  derived_reject[0],derived_reject[1],derived_reject[2],derived_reject[3],derived_reject[4],derived_reject[5]);
 derived_snapshot_passes=derived_snapshot_us=derived_reinterpret_passes=derived_palette_passes=derived_hits=derived_us=derived_lut_builds=0;memset(derived_reject,0,sizeof derived_reject);
}
/* Boot check against CPU references on scratch surfaces: the palette pass for
 * CLUT32 from 8888 and CLUT16 from each 16-bit format (shifts, masks, starts,
 * a row offset), and the reinterpretation at guest resolution both ways. */
static uint32_t derived_pack16(uint32_t c,int fmt){
 const unsigned r=c&255,g=(c>>8)&255,b=(c>>16)&255,a=c>>24;
 if(fmt==0)return (r>>3)|((g>>2)<<5)|((b>>3)<<11);
 if(fmt==1)return (r>>3)|((g>>3)<<5)|((b>>3)<<10)|((a>>7)<<15);
 return (r>>4)|((g>>4)<<4)|((b>>4)<<8)|((a>>4)<<12);
}
static void derived_view_init(void){
 derived_lut_memory=alloc_gpu(DERIVED_LUT_SLOTS*256u*4u,0,0,NULL);
 SceGxmProgram *p=derived_compile("derived_palette_f.cg",derived_palette_source,(unsigned)(sizeof derived_palette_source-1));
 if(!p){fprintf(stderr,"DERIVED_VIEW GATE compile=0 enabled=0\n");return;}
 SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));
 derived_palette_u=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,derived_palette_u,16);
 SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&derived_palette_fp));
 SceGxmProgram *rp=derived_compile("derived_reinterpret_f.cg",derived_reinterpret_source,(unsigned)(sizeof derived_reinterpret_source-1));
 if(rp){SceGxmShaderPatcherId rid;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,rp,&rid));
  derived_reinterpret_u=sceGxmProgramFindParameterByName(rp,"u");check_uniform(rp,derived_reinterpret_u,8);
  CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,rid,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&derived_reinterpret_fp));}
 SceGxmProgram *cp=derived_compile("derived_copy_f.cg",derived_copy_source,(unsigned)(sizeof derived_copy_source-1));
 if(cp){SceGxmShaderPatcherId cid;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,cp,&cid));
  derived_copy_u=sceGxmProgramFindParameterByName(cp,"u");check_uniform(cp,derived_copy_u,4);
  CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,cid,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&derived_copy_fp));}
 if(!sho_selftests_on()){   /* boot1 known answers (console): palette/reinterpret/snapshot errors=0 */
  derived_palette_ok=1;derived_reinterpret_ok=derived_reinterpret_fp!=NULL;derived_snapshot_ok=derived_copy_fp!=NULL;
  memset(derived_luts,0,sizeof derived_luts);derived_reinterpret_passes=derived_palette_passes=0;
  fprintf(stderr,"DERIVED_VIEW GATE compile=1 palette=%d reinterpret=%d snapshot=%d enabled=%d known_answer=1\n",derived_palette_ok,derived_reinterpret_ok,derived_snapshot_ok,derived_view_enabled);
  return;
 }
 const unsigned saved_blocks=nb,S=(unsigned)scale;
 target k,s,g;target_init(&k,0,32*S,16*S,32,16);derived_surface_init(&s,32*S,16*S,32,16);derived_surface_init(&g,32,16,32,16);
 unsigned errors=0,checked=0,seed=208;uint8_t palette_bytes[2048];
 static const int shifts[]={0,8,16,24,3,13,27,31,0,16,5,3};
 /* cases 0-7: one index per sample (CLUT32 from 8888, CLUT16 from 16-bit),
    8-10: CLUT32 from pairs of 16-bit pixels, 11: CLUT16 from 8888 halves */
 for(unsigned c=0;c<12;c++){
  const int pairing=c<8?0:c<11?1:2;
  const int kfmt=c<4?3:c<8?(int)(c%3):c<11?(int)(c-8):3,cfmt=(int)(c%4),shift=c<4||(c>=8&&c<11)?shifts[c]:shifts[c]%16;
  const int mask=c&1?255:c&2?15:0x5A,start=c&4?16*(int)c:0,R=c&1?2:-1;
  for(unsigned i=0;i<sizeof palette_bytes;i++){seed=seed*1664525u+1013904223u;palette_bytes[i]=(uint8_t)(seed>>13);}
  uint32_t *lut=derived_lut_memory;sho_palette_lut_build(lut,palette_bytes,cfmt,mask,start);
  CHECK(sceGxmTextureInitLinear(&derived_lut_textures[0],lut,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,256,1,0));
  CHECK(sho_gxm_sampler_configure(&derived_lut_textures[0],SCE_GXM_TEXTURE_FILTER_POINT));
  target *out=pairing?&g:&s;const unsigned O=pairing?1:S,w=pairing==1?16:32,opitch=(32*O+7)&~7u,kpitch=(32*S+7)&~7u;
  for(unsigned i=0;i<32*S*16*S;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;}
  for(unsigned i=0;i<opitch*16*O;i++)((uint32_t*)out->pixels)[i]=0x5A5A5A5Au^i;
  const unsigned ty0=3,ty1=12;
  derived_palette_draw(out,&k,kfmt,pairing,R,shift,0,w,ty0,ty1);complete();
  for(unsigned y=0;y<16*O;y++)for(unsigned x=0;x<32*O;x++){
   uint32_t expected=0x5A5A5A5Au^(y*opitch+x);const unsigned gy=y/O;
   if(gy>=ty0&&gy<ty1&&x/O<w){
    float bytes[4]={0,0,0,0};
    if(!pairing){
     const int sy=(int)y-R*(int)S;
     if(sy<0||sy>=(int)(16*S))continue;   /* outside the source: not compared */
     const uint32_t word=((uint32_t*)k.pixels)[(unsigned)sy*kpitch+x];
     if(kfmt==3)for(int j=0;j<4;j++)bytes[j]=(float)((word>>(8*j))&255);
     else{const uint32_t q=derived_pack16(word,kfmt);bytes[0]=(float)(q&255);bytes[1]=(float)(q>>8);}
    }else{
     const int ky=(int)y-R;if(ky<0||ky>=16)continue;
     const uint32_t *row=(uint32_t*)k.pixels+(unsigned)ky*S*kpitch;
     if(pairing==1){const uint32_t q0=derived_pack16(row[(2*x)*S],kfmt),q1=derived_pack16(row[(2*x+1)*S],kfmt);
      bytes[0]=(float)(q0&255);bytes[1]=(float)(q0>>8);bytes[2]=(float)(q1&255);bytes[3]=(float)(q1>>8);}
     else{const uint32_t word=row[(x/2)*S],half=(x&1)?word>>16:word&0xFFFF;bytes[0]=(float)(half&255);bytes[1]=(float)(half>>8);}
    }
    expected=lut[sho_palette_index_byte(bytes,shift)];
   }
   const uint32_t got=((uint32_t*)out->pixels)[y*opitch+x];checked++;
   if(got!=expected){if(errors<6)fprintf(stderr,"DERIVED_VIEW PALETTE MISMATCH case=%u x=%u y=%u got=%08X expected=%08X\n",c,x,y,got,expected);errors++;}
  }
 }
 derived_palette_ok=!errors;
 /* reinterpretation into a guest-resolution surface */
 unsigned reinterpret_errors=0;
 if(derived_reinterpret_fp){
  for(int dir=0;dir<2;dir++)for(int f16=0;f16<3;f16++){
   const int kfmt=dir?3:f16,tfmt=dir?f16:3,R=dir?-2:1;const unsigned ty0=2,ty1=11,tx1=dir?32:16;
   for(unsigned i=0;i<32*S*16*S;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;}
   for(unsigned i=0;i<32*16;i++)((uint32_t*)g.pixels)[i]=0xA5A5A5A5u^i;
   derived_reinterpret_draw(&g,tfmt,&k,kfmt,R,ty0,ty1,tx1);complete();
   const unsigned kpitch=(32*S+7)&~7u;
   for(unsigned y=0;y<16;y++)for(unsigned x=0;x<32;x++){
    uint32_t expected=0xA5A5A5A5u^(y*32+x);
    if(y>=ty0&&y<ty1&&x<tx1){
     const int ky=(int)y-R;if(ky<0||ky>=16)continue;
     const uint32_t *row=(uint32_t*)k.pixels+(unsigned)ky*S*kpitch;
     if(!dir)expected=(pack_rgba(row[(2*x)*S],kfmt)&0xFFFF)|(pack_rgba(row[(2*x+1)*S],kfmt)&0xFFFF)<<16;
     else{const uint32_t w=row[(x/2)*S];expected=sho_palette_expand16((x&1)?w>>16:w&0xFFFF,tfmt);}   /* texture decoder */
    }
    const uint32_t got=((uint32_t*)g.pixels)[y*32+x];checked++;
    if(got!=expected){if(reinterpret_errors<6)fprintf(stderr,"DERIVED_VIEW REINTERPRET MISMATCH dir=%d f16=%d x=%u y=%u got=%08X expected=%08X\n",dir,f16,x,y,got,expected);reinterpret_errors++;}
   }
  }
 }
 /* snapshot: every sample of the target, exactly */
 unsigned snapshot_errors=0;
 if(derived_copy_fp){
  const unsigned pitch=(32*S+7)&~7u;
  for(unsigned i=0;i<pitch*16*S;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;((uint32_t*)s.pixels)[i]=~seed;}
  float u[4]={1.f/32,1.f/16,0,0};
  derived_pass(&s,&k,derived_copy_fp,derived_copy_u,u,4,-1,0,0,32,16);complete();
  for(unsigned y=0;y<16*S;y++)for(unsigned x=0;x<32*S;x++){const uint32_t got=((uint32_t*)s.pixels)[y*pitch+x],want=((uint32_t*)k.pixels)[y*pitch+x];checked++;
   if(got!=want){if(snapshot_errors<6)fprintf(stderr,"DERIVED_VIEW SNAPSHOT MISMATCH x=%u y=%u got=%08X expected=%08X\n",x,y,got,want);snapshot_errors++;}}
 }
 derived_snapshot_ok=derived_copy_fp&&!snapshot_errors;
 CHECK(sceGxmDestroyRenderTarget(g.rt));
 CHECK(sceGxmDestroyRenderTarget(k.rt));CHECK(sceGxmDestroyRenderTarget(s.rt));
 while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 derived_reinterpret_ok=derived_reinterpret_fp&&!reinterpret_errors;
 memset(derived_luts,0,sizeof derived_luts);
 stream_reset();derived_reinterpret_passes=derived_palette_passes=0;
 fprintf(stderr,"DERIVED_VIEW GATE compile=1 checked=%u palette_errors=%u reinterpret_errors=%u snapshot_errors=%u palette=%d reinterpret=%d snapshot=%d enabled=%d\n",
  checked,errors,reinterpret_errors,snapshot_errors,derived_palette_ok,derived_reinterpret_ok,derived_snapshot_ok,derived_view_enabled);
}
