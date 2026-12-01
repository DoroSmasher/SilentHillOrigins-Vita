/* Standalone saved-frame GXM diagnostic. No game CPU, HLE or audio. */
#include <vitasdk.h>
#include <psp2/shacccg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>
#include "capture.h"
#include "sampler.h"
#include "shader_select.h"
#include "bindings.h"
#include "progress.h"
#include "trace_buffer.h"
#include "light_variant.h"
#include "experiment.h"
#include "material_specialize.h"
#include "pass_plan.h"
#include "clock_profiles.h"
#include "light_regions.h"
#include "compositor.h"
#include "texture_storage.h"
#include "light_tiles.h"
#include "raster_policy.h"
#include "experiment17.h"
#include "light_alpha22.h"
#include "lighting23.h"
#include "prepass23.h"
#include "gpu_profile17.h"
_Static_assert(sizeof(sg_header)==20,"capture header ABI");
_Static_assert(sizeof(sg_draw)==368,"capture draw ABI");
#define ROOT "ux0:data/sho_gxm"
#define MAX_TEX 256
#define MAX_DRAW 2048
#define MAX_TARGET 16
enum { SHO_PARKING_SHADER = 7 };
unsigned int _newlib_heap_size_user=64*1024*1024;
static FILE *log_file,*csv,*trace_file,*draw_csv,*pass_csv,*validation_csv,*state_csv;
static SceGxmContext *ctx;
static SceGxmShaderPatcher *patcher;
static SceGxmProgram *vs,*light_vs,*fs[SHO_TOTAL_SHADER_COUNT];
static SceGxmShaderPatcherId vsid,light_vsid,fsid[SHO_TOTAL_SHADER_COUNT];
static SceGxmVertexProgram *vp,*light_vp;
static SceGxmProgram *affine_vs[2];
static SceGxmShaderPatcherId affine_vsid[2];
static SceGxmVertexProgram *affine_vp[2];
static const SceGxmProgramParameter *affine_viewport[2],*affine_texprep[2],*affine_transforms[2];
static SceGxmFragmentProgram *parking_fp;
static float *parking_vertices;
static const SceGxmProgramParameter *vuniform,*light_viewport,*light_transforms,*funiform[SHO_TOTAL_SHADER_COUNT];
static sho_material_state material_cache[SHO_MAX_MATERIAL_PROGRAMS];
static unsigned material_count;
static int suite_round=-1;
static clocks initial_clocks,expected_clocks;
static const char *preset_names[]={"standard","high"};
static int preset,clock_step,suite_id;
static const char *ui_status="STATIC GEOMETRY REPLAY APPROXIMATE PSP MATERIALS";
static unsigned disabled_passes;
static unsigned mode17;
static unsigned light_probe22;
static const char *light_probe_names22[]={"full","unused","unused","unused","R16-ONLY","unused","DEPTH-PREPASS","R16-PREPASS"};
static int r16_available=0;
static unsigned prepass_first23,prepass_end23,prepass_count23;
static int depth_only23;
static FILE *graph_csv,*cpu_csv;
static double stage_program,stage_resources,stage_state,stage_draw;
static int live_frame;
static int validate_pass17;
static unsigned char *ds_ref17[SHO_PLAN_MAX];
static int current_discard_ds;
static int specialized=11;
static unsigned texture_storage=1;
static unsigned pixel_path=0,split_spans,tile_draws;
static unsigned opaque_draws,coverage_draws,fragment_disabled_draws;
static SceGxmTexture light_table_texture;
static float light_table_max_w;
static int light_table_ready;
static unsigned issued_draws,zero_beam_vertices,submitted_vertices,rejected_vertices;
static unsigned experiment=SHO_PROBE_NORMAL,experiment_group=SHO_GROUP_PRIMARY;
static const char *experiment_names[]={"baseline","no-sample","material-only","flat","skip"};
static const char *group_names[]={"primary","noise"};
static uint16_t *indices;
static SceGxmTexture white_texture;
static unsigned gpu_bytes,scene_bytes,scene_baseline;
static const char *names[]={"truck","room-off","room-on"};
static int scale=2,shadow_on=1,scene=2;
static int trace_active;static unsigned trace_sequence,trace_draw,probe_mask=63;
static char trace_storage[512*1024];
static sho_trace_buffer ram_trace={trace_storage,sizeof trace_storage,0,0};
static sho_progress progress;
static atomic_int observer_stop;
static SceUID observer_id;
static void mark_progress(const char *op){sho_progress_mark(&progress,op,trace_draw,scene,scale,specialized);}
static int observe_progress(SceSize args,void *argp){
 (void)args;(void)argp;FILE *f=fopen(ROOT"/stall.log","w");if(!f)return -1;
 fprintf(f,"WATCHDOG v1.24: observation only; no GPU recovery or context calls\n");fflush(f);
 unsigned previous=0,reported=0;uint64_t changed=sceKernelGetProcessTimeWide();
 while(!atomic_load_explicit(&observer_stop,memory_order_acquire)){
  sceKernelDelayThread(500000);sho_progress_snapshot s;if(!sho_progress_read(&progress,&s))continue;
  uint64_t now=sceKernelGetProcessTimeWide();
  if(s.sequence!=previous){
   if(reported==previous&&reported)fprintf(f,"RESUMED after_ms=%.3f sequence=%u next=%s\n",(now-changed)/1000.,previous,s.operation?s.operation:"NONE");
   previous=s.sequence;changed=now;
  }else if(s.sequence&&reported!=s.sequence&&now-changed>=10000000){
   fprintf(f,"NO PROGRESS age_ms=%.3f sequence=%u scene=%u scale=%u mode=%u draw=%u operation=%s\n",(now-changed)/1000.,s.sequence,s.scene,s.scale,s.mode,s.draw,s.operation?s.operation:"NONE");fflush(f);reported=s.sequence;
  }
 }
 fprintf(f,"WATCHDOG EXIT\n");fclose(f);return 0;
}
static void tracef(const char *fmt,...){
 if(!trace_active)return;
 char line[512];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof line,fmt,ap);va_end(ap);
 sho_trace_printf(&ram_trace,"%u time_us=%llu draw=%u %s\n",++trace_sequence,(unsigned long long)sceKernelGetProcessTimeWide(),trace_draw,line);
}
static void drain_trace(void){
 if(!ram_trace.length&&!ram_trace.dropped)return;
 mark_progress("BEFORE trace checkpoint write");
 if(ram_trace.length)fwrite(ram_trace.data,1,ram_trace.length,trace_file);
 if(ram_trace.dropped)fprintf(trace_file,"TRACE DROPPED %u records\n",ram_trace.dropped);
 fflush(trace_file);ram_trace.length=0;ram_trace.dropped=0;
 mark_progress("AFTER trace checkpoint write");
}
static void fatal(const char *what,int code);
#define CHECK(call) do {int rc=(call);if(rc<0)fatal(#call,rc);} while(0)
#define TRACE_CHECK(call) do {if(trace_active)mark_progress("BEFORE " #call);tracef("BEFORE %s",#call);CHECK(call);if(trace_active)mark_progress("AFTER " #call);tracef("AFTER %s",#call);} while(0)
#define TRACE_VOID(call) do {if(trace_active)mark_progress("BEFORE " #call);tracef("BEFORE %s",#call);call;if(trace_active)mark_progress("AFTER " #call);tracef("AFTER %s",#call);} while(0)
typedef struct {SceUID uid;void *base;unsigned bytes;int kind;} block;
static block blocks[1024];static unsigned nb,persistent_blocks;
static void *alloc_gpu(unsigned bytes,int cdram,int usse,unsigned *offset){
 if(nb>=1024)fatal("allocation table full",-1);
 unsigned align=cdram?256*1024:4096;bytes=(bytes+align-1)&~(align-1);
 SceUID uid=sceKernelAllocMemBlock("sho_gxm",cdram?SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW:SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,bytes,NULL);
 if(uid<0)fatal("sceKernelAllocMemBlock",uid);
 void *p=NULL;CHECK(sceKernelGetMemBlockBase(uid,&p));
 if(usse==1)CHECK(sceGxmMapVertexUsseMemory(p,bytes,offset));
 else if(usse==2)CHECK(sceGxmMapFragmentUsseMemory(p,bytes,offset));
 else CHECK(sceGxmMapMemory(p,bytes,SCE_GXM_MEMORY_ATTRIB_RW));
 blocks[nb++]=(block){uid,p,bytes,usse};gpu_bytes+=bytes;memset(p,0,bytes);return p;
}
static void free_scene_blocks(void){
 sceGxmFinish(ctx);
 while(nb>persistent_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
}
static uint32_t *display_mem;
/* Small original diagnostic font. Written after GPU completion, outside timing. */
static const char *font[] = {
 "111101101101111","010110010010111","111001111100111","111001111001111","101101111001001",
 "111100111001111","111100111101111","111001010010010","111101111101111","111101111001111",
 "010101111101101","110101110101110","111100100100111","110101101101110","111100110100111",
 "111100110100100","111100101101111","101101111101101","111010010010111","001001001101111",
 "101101110101101","100100100100111","101111111101101","101111111111101","111101101101111",
 "110101110100100","111101101111001","110101110101101","111100111001111","111010010010010",
 "101101101101111","101101101101010","101101111111101","101101010101101","101101010010010","111001010100111"};
static void text(int x,int y,const char *s){
 for(;*s;s++,x+=8){int k=*s>='0'&&*s<='9'?*s-'0':*s>='A'&&*s<='Z'?10+*s-'A':-1;
  if(k>=0)for(int j=0;j<15;j++)if(font[k][j]=='1')for(int yy=0;yy<2;yy++)for(int xx=0;xx<2;xx++){
   int px=x+(j%3)*2+xx,py=y+(j/3)*2+yy;if(px>=0&&px<960&&py>=0&&py<544)display_mem[py*1024+px]=0xFFFFFFFF;
  }
 }
}
static void display_cpu(void){SceDisplayFrameBuf fb={0};fb.size=sizeof fb;fb.base=display_mem;fb.pitch=1024;fb.pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;fb.width=960;fb.height=544;sceDisplaySetFrameBuf(&fb,SCE_DISPLAY_SETBUF_NEXTFRAME);sceDisplayWaitVblankStart();}
static void loading_status(const char *message){
 if(!display_mem)return;
 memset(display_mem,0,1024*544*4);text(12,12,"SHO GXM TEST");text(12,32,message);display_cpu();
}
static void fatal(const char *what,int code){
 drain_trace();mark_progress("FATAL waiting for Circle");
 if(log_file){fprintf(log_file,"FATAL %s 0x%08X\n",what,(unsigned)code);fflush(log_file);}
 if(trace_file){fprintf(trace_file,"FATAL %s 0x%08X\n",what,(unsigned)code);fflush(trace_file);}
 if(display_mem){memset(display_mem,0,1024*544*4);text(12,12,"GXM TEST ERROR");text(12,32,"SEE UX0 DATA SHO GXM BOOT LOG");char s[64];snprintf(s,sizeof s,"CODE %08X",(unsigned)code);text(12,52,s);display_cpu();}
 SceCtrlData pad;do{sceCtrlPeekBufferPositive(0,&pad,1);sceKernelDelayThread(100000);}while(!(pad.buttons&SCE_CTRL_CIRCLE));sceKernelExitProcess(1);exit(1);
}
static void *host_alloc(void *u,unsigned n){(void)u;return malloc(n);}
static void host_free(void *u,void *p){(void)u;free(p);}
static SceShaccCgSourceFile compiler_input;
static unsigned normal_key(unsigned key){
 if(key<SHO_EXPERIMENT_SHADER_COUNT)return key;
 unsigned index=key-SHO_EXPERIMENT_SHADER_COUNT;
 if(index>=material_count)fatal("material key not prepared",key);
 return material_cache[index].normal;
}
static SceShaccCgSourceFile *open_shader(const char *n,const SceShaccCgSourceLocation *l,const SceShaccCgCompileOptions *o,const char **e){(void)n;(void)l;(void)o;(void)e;return &compiler_input;}
static SceGxmProgram *compile_shader(const char *file,int fragment,int variant){
 char message[80];snprintf(message,sizeof message,"COMPILING %s SHADER %d",fragment?"FRAGMENT":"VERTEX",variant);loading_status(message);
 uint64_t compile_start=sceKernelGetProcessTimeWide();mark_progress("BEFORE compile_shader");
 char path[192];snprintf(path,sizeof path,"app0:/%s",file);FILE *f=fopen(path,"rb");if(!f)fatal("shader source missing",-1);
 fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);if(n<1||n>65536)fatal("shader source size",-1);
 unsigned normal=fragment?normal_key((unsigned)variant):0;
 int base=fragment?(int)sho_program_base(normal):0,flags=base<8?base:(base-8)%8;
 unsigned pixel_state=fragment&&(unsigned)variant>=SHO_EXPERIMENT_SHADER_COUNT?material_cache[(unsigned)variant-SHO_EXPERIMENT_SHADER_COUNT].state:0;
 char prefix[2048];snprintf(prefix,sizeof prefix,"#define SHO_VERTEX_LIGHT %d\n#define SHO_PROBE %u\n#define SHO_AFFINE_UV %u\n#define SHO_EARLY_ALPHA %u\n#define SHO_HALF_RGB %u\n#define SHO_LIGHT_TABLE %u\n",fragment?sho_program_vertex_light(normal):variant==1||variant==3,fragment?sho_program_probe(normal):0,fragment?!!(pixel_state&SHO_S_AFFINE):variant>=2,!!(pixel_state&SHO_S_EARLY_ALPHA),!!(pixel_state&SHO_S_HALF_RGB),!!(pixel_state&SHO_S_LIGHT_TABLE));
 size_t extra=strlen(prefix);if(fragment)snprintf(prefix+extra,sizeof prefix-extra,"#define SHO_CLIP %d\n#define SHO_ALPHA %d\n#define SHO_LIGHT %d\n#define SHO_FAST %d\n#define SHO_TEX %d\n#define SHO_NO_FLIP %u\n",!!(flags&SHO_CLIP),!!(flags&SHO_ALPHA),!!(flags&SHO_LIGHT),base>=8,base>=8?(base-8)/8:0,!!(pixel_state&SHO_S_NO_FLIP));
 extra=strlen(prefix);snprintf(prefix+extra,sizeof prefix-extra,"#define SHO_ZERO_BEAM %u\n",!!(pixel_state&SHO_S_ZERO_BEAM));
 if(fragment&&(unsigned)variant>=SHO_EXPERIMENT_SHADER_COUNT){
  unsigned state=material_cache[(unsigned)variant-SHO_EXPERIMENT_SHADER_COUNT].state;
  const char *sn[]={"PASS","TCC","DOUBLE","WRAP_S","WRAP_T","LIGHT","BASE","SHADOWS","FOG_LEGACY","FOG_EYE","TEXTURE"};
  size_t used=strlen(prefix);used+=(size_t)snprintf(prefix+used,sizeof prefix-used,"#define SHO_SPECIALIZED 1\n");
  for(unsigned k=0;k<11;k++)used+=(size_t)snprintf(prefix+used,sizeof prefix-used,"#define SHO_STATE_%s %u\n",sn[k],!!(state&(1u<<k)));
  snprintf(prefix+used,sizeof prefix-used,"#define SHO_STATE_FUNCTION %u\n",(state>>SHO_S_FUNCTION_SHIFT)&7u);
  fprintf(log_file,"SPECIALIZATION key=%d normal=%u state=%04X\n",variant,normal,state);fflush(log_file);
 }
 size_t blend_prefix=strlen(prefix);snprintf(prefix+blend_prefix,sizeof prefix-blend_prefix,"#define SHO_FIXED_ALPHA %u\n",!!(pixel_state&SHO_S_FIXED_ALPHA));
 size_t path_prefix=strlen(prefix);snprintf(prefix+path_prefix,sizeof prefix-path_prefix,"#define SHO_SHORT_ADDITIVE %u\n#define SHO_BEAM_REJECT %u\n",!!(pixel_state&SHO_S_SHORT_ADDITIVE),!!(pixel_state&SHO_S_BEAM_REJECT));
 size_t coverage_prefix=strlen(prefix);snprintf(prefix+coverage_prefix,sizeof prefix-coverage_prefix,"#define SHO_COVERAGE %u\n",!!(pixel_state&SHO_S_COVERAGE));
 size_t p17=strlen(prefix);snprintf(prefix+p17,sizeof prefix-p17,"#define SHO_R16_SHADOW %u\n",!!(pixel_state&SHO_S_R16_SHADOW));
 size_t pa=strlen(prefix);snprintf(prefix+pa,sizeof prefix-pa,"#define SHO_STATIC_GREATER %u\n",!!(pixel_state&SHO_S_STATIC_GREATER));
 size_t p23=strlen(prefix);snprintf(prefix+p23,sizeof prefix-p23,"#define SHO_PCF_UNITS %u\n#define SHO_LIGHT_SCALED %u\n#define SHO_R16_CHECK %u\n",!!(pixel_state&SHO_S_PCF_UNITS),!!(pixel_state&SHO_S_LIGHT_SCALED),!!(pixel_state&SHO_S_R16_CHECK));
 size_t pn=strlen(prefix);char *src=malloc(n+pn+1);if(!src)fatal("shader allocation",-1);memcpy(src,prefix,pn);if(fread(src+pn,1,n,f)!=(size_t)n)fatal("shader read",-1);fclose(f);src[n+pn]=0;
 compiler_input=(SceShaccCgSourceFile){file,src,(unsigned)(n+pn)};
 SceShaccCgCompileOptions options;CHECK(sceShaccCgInitializeCompileOptions(&options));
  options.mainSourceFile=file;options.entryFunctionName="main";options.targetProfile=fragment?SCE_SHACCCG_PROFILE_FP:SCE_SHACCCG_PROFILE_VP;options.optimizationLevel=2;options.useFx=1;
  if(fragment&&(pixel_state&SHO_S_R16_CHECK||((pixel_state&SHO_S_R16_SHADOW)&&(pixel_state&SHO_S_PASS))))options.useFastprecision=0;
  fprintf(log_file,"COMPILE OPTIONS key=%d fastprecision=%u fastmath=%u\n",variant,options.useFastprecision,options.useFastmath);fflush(log_file);
 SceShaccCgCallbackList callbacks;sceShaccCgInitializeCallbackList(&callbacks,SCE_SHACCCG_TRIVIAL);callbacks.openFile=open_shader;
 const SceShaccCgCompileOutput *out=sceShaccCgCompileProgram(&options,&callbacks,0);
 if(!out)fatal("shader compiler returned NULL",-1);
 for(int i=0;i<out->diagnosticCount;i++)fprintf(log_file,"SHADER %s variant=%d level=%d %s\n",file,variant,out->diagnostics[i].level,out->diagnostics[i].message);
 fflush(log_file);if(!out->programData||!out->programSize)fatal("shader compile failed",-1);
 SceGxmProgram *p=malloc(out->programSize);if(!p)fatal("GXP allocation",-1);memcpy(p,out->programData,out->programSize);
 snprintf(path,sizeof path,ROOT"/%s-%d.gxp",file,variant);f=fopen(path,"wb");if(f){fwrite(out->programData,1,out->programSize,f);fclose(f);}
 sceShaccCgDestroyCompileOutput(out);free(src);CHECK(sceGxmProgramCheck(p));
 fprintf(log_file,"PROGRAM %s variant=%d bytes=%u discard=%d uniform_size_api=%u\n",file,variant,sceGxmProgramGetSize(p),sceGxmProgramIsDiscardUsed(p),sceGxmProgramGetDefaultUniformBufferSize(p));fflush(log_file);
 if(fragment&&!(flags&(SHO_CLIP|SHO_ALPHA))&&sceGxmProgramIsDiscardUsed(p))fatal("opaque variant unexpectedly uses discard",variant);
 fprintf(log_file,"COMPILE TIME file=%s variant=%d elapsed_ms=%.3f\n",file,variant,(sceKernelGetProcessTimeWide()-compile_start)/1000.);fflush(log_file);mark_progress("AFTER compile_shader");return p;
}
typedef struct {uint32_t addr,w,h,gw,gh;void *pixels;SceGxmRenderTarget *rt;SceGxmColorSurface cs;SceGxmDepthStencilSurface ds;SceGxmTexture texture;void *depth,*stencil;unsigned ds_bytes;int begun;void *r16;SceGxmColorSurface cs16;SceGxmTexture tex16;} target;
static target targets[MAX_TARGET];static unsigned nt;
typedef struct {sg_draw d;float *vertices;SceGxmFragmentProgram *fp[4],*experiment_fp[3],*material_fp[2],*pixel_fp[3][2],*zero_fp[2];unsigned material_variant[2],pixel_variant[3][2],zero_variant[2],variant,fast_variant,light_variant,bounds[4];sho_light_regions regions,compact_regions;float *compact_vertices;unsigned compact_n;SceGxmFragmentProgram *blend_fp[2],*short_fp[2];unsigned blend_variant[2],short_variant[2];float affine_denominator;SceGxmFragmentProgram *opaque_fp[2],*opaque_zero_fp[2],*coverage_fp[2][2];unsigned coverage_variant[2],coverage_kind;int tile_clip,clear;SceGxmFragmentProgram *light17_fp;unsigned light17_variant;SceGxmFragmentProgram *depth_fp23,*probe22_fp[7];unsigned probe22_variant[7];} draw;
static int r16_selftest24(draw *producer);
static draw draws[MAX_DRAW];static unsigned nd,triangles,approximate_blends,approximate_masks,frozen_views;
static sho_pass_plan pass_plans[2];
static SceGxmDepthStencilSurface disabled_ds;
static clocks read_clocks(void){return (clocks){scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuXbarClockFrequency()};}
static SceGxmTexture textures[SHO_TEXTURE_VARIANTS][MAX_TEX];static unsigned tw[MAX_TEX],th[MAX_TEX];
static sho_texture_plan texture_plan;
static unsigned char *texture_linear_pool,*texture_swizzled_pool;
static float alpha_min[MAX_TEX],alpha_max[MAX_TEX];
static void target_init(target *t,uint32_t addr,int w,int h,int gw,int gh){
 memset(t,0,sizeof *t);t->addr=addr;t->w=w;t->h=h;t->gw=gw;t->gh=gh;
 SceGxmRenderTargetParams rp={0};rp.width=w;rp.height=h;rp.scenesPerFrame=1;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;CHECK(sceGxmCreateRenderTarget(&rp,&t->rt));
 int stride=(w+7)&~7;t->pixels=alloc_gpu(stride*h*4,1,0,NULL);
 CHECK(sceGxmColorSurfaceInit(&t->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,w,h,stride,t->pixels));
 unsigned dw=(w+31)&~31,dh=(h+31)&~31;
 void *depth=alloc_gpu(dw*dh*4,0,0,NULL),*stencil=alloc_gpu(dw*dh,0,0,NULL);t->depth=depth;t->stencil=stencil;t->ds_bytes=dw*dh;
 CHECK(sceGxmDepthStencilSurfaceInit(&t->ds,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,dw,depth,stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(&t->ds,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(&t->ds,0);
 sceGxmDepthStencilSurfaceSetForceStoreMode(&t->ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 CHECK(sceGxmTextureInitLinearStrided(&t->texture,t->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,w,h,stride*4));
 CHECK(sho_gxm_sampler_configure(&t->texture,SCE_GXM_TEXTURE_FILTER_POINT));
 if(addr==SG_SHADOW){
  t->r16=alloc_gpu(stride*h*2,1,0,NULL);
   /* Little endian GR88 stores R in the low byte, G in the high byte.
    * A U16_R sampling view shares this allocation, stride and lifetime. */
   CHECK(sceGxmColorSurfaceInit(&t->cs16,SCE_GXM_COLOR_FORMAT_U8U8_GR,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,w,h,stride,t->r16));
  CHECK(sceGxmTextureInitLinearStrided(&t->tex16,t->r16,SCE_GXM_TEXTURE_FORMAT_U16_R,w,h,stride*2));
  CHECK(sho_gxm_sampler_configure(&t->tex16,SCE_GXM_TEXTURE_FILTER_POINT));
 }
}
static target *get_target(unsigned addr){for(unsigned i=0;i<nt;i++)if(targets[i].addr==addr)return &targets[i];return NULL;}
static const SceGxmDepthFunc depth_funcs[]={SCE_GXM_DEPTH_FUNC_NEVER,SCE_GXM_DEPTH_FUNC_ALWAYS,SCE_GXM_DEPTH_FUNC_EQUAL,SCE_GXM_DEPTH_FUNC_NOT_EQUAL,SCE_GXM_DEPTH_FUNC_LESS,SCE_GXM_DEPTH_FUNC_LESS_EQUAL,SCE_GXM_DEPTH_FUNC_GREATER,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL};
static const SceGxmStencilFunc stencil_funcs[]={SCE_GXM_STENCIL_FUNC_NEVER,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_FUNC_NOT_EQUAL,SCE_GXM_STENCIL_FUNC_LESS,SCE_GXM_STENCIL_FUNC_LESS_EQUAL,SCE_GXM_STENCIL_FUNC_GREATER,SCE_GXM_STENCIL_FUNC_GREATER_EQUAL};
static const SceGxmStencilOp stencil_ops[]={SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_ZERO,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_INVERT,SCE_GXM_STENCIL_OP_INCR,SCE_GXM_STENCIL_OP_DECR};
static SceGxmBlendFactor factor(int k,int dst,uint32_t fix){
 switch(k){case 0:return dst?SCE_GXM_BLEND_FACTOR_SRC_COLOR:SCE_GXM_BLEND_FACTOR_DST_COLOR;case 1:return dst?SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;case 2:return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;case 3:return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;case 4:return SCE_GXM_BLEND_FACTOR_DST_ALPHA;case 5:return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;case 10:if((fix&0xFFFFFF)==0)return SCE_GXM_BLEND_FACTOR_ZERO;if((fix&0xFFFFFF)==0xFFFFFF)return SCE_GXM_BLEND_FACTOR_ONE;break;}
 approximate_blends++;return SCE_GXM_BLEND_FACTOR_ONE;
}
static SceGxmFragmentProgram *make_fragment_policy(sg_draw *d,unsigned variant,unsigned policy){
 if(variant>=SHO_TOTAL_SHADER_COUNT)fatal("shader key out of range",variant);
 unsigned base=sho_program_base(normal_key(variant));
 if(!fs[variant]){fs[variant]=compile_shader("replay_f.cg",1,variant);CHECK(sceGxmShaderPatcherRegisterProgram(patcher,fs[variant],&fsid[variant]));funiform[variant]=sceGxmProgramFindParameterByName(fs[variant],"u");if(!funiform[variant])fatal("material uniform missing",variant);}
 unsigned state=variant>=SHO_EXPERIMENT_SHADER_COUNT?material_cache[variant-SHO_EXPERIMENT_SHADER_COUNT].state:0;
 unsigned count=state&(SHO_S_LIGHT_TABLE|SHO_S_LIGHT_SCALED)?80:base>=8||(state&SHO_S_COVERAGE)?76:72;
 if(sceGxmProgramParameterGetType(funiform[variant])!=SCE_GXM_PARAMETER_TYPE_F32||sceGxmProgramParameterGetResourceIndex(funiform[variant])*4+count*4>sceGxmProgramGetDefaultUniformBufferSize(fs[variant]))fatal("fragment uniform allocation too small",variant);
 SceGxmBlendInfo b={0};b.colorMask=(d->write_colour?SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B:0)|(d->write_alpha?SCE_GXM_COLOR_MASK_A:0);
 const unsigned masks[]={SCE_GXM_COLOR_MASK_R,SCE_GXM_COLOR_MASK_G,SCE_GXM_COLOR_MASK_B,SCE_GXM_COLOR_MASK_A};
 for(unsigned i=0;i<4;i++){unsigned m=(d->pixel_mask>>(i*8))&255;if(m==255)b.colorMask&=~masks[i];else if(m)approximate_masks++;}
 b.colorFunc=SCE_GXM_BLEND_FUNC_ADD;b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 if(d->blend){b.colorSrc=state&SHO_S_FIXED_ALPHA?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:base>=8&&sho_fixed_source(d)?SCE_GXM_BLEND_FACTOR_ONE:factor(d->src,0,d->fixa);b.colorDst=factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;else if(d->eq!=0)approximate_blends++;}
 if(sho_native_opaque(d,policy))b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_NONE;
 if((state&SHO_S_R16_SHADOW)&&d->target==SG_SHADOW){
   /* Two byte channels encode a U16 shadow without FP16 normalized loss. */
  if(d->blend)fatal("R16 shadow unexpectedly requests blending",variant);
   b.colorMask=SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_NONE;
 }
 int lit=sho_program_vertex_light(normal_key(variant));
 SceGxmProgram *vertex=state&SHO_S_AFFINE?affine_vs[lit]:lit?light_vs:vs;
 SceGxmFragmentProgram *p=NULL;
 int r16_producer=(state&SHO_S_R16_SHADOW)&&d->target==SG_SHADOW;
  int rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,fsid[variant],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,r16_producer?NULL:&b,vertex,&p);
 if(rc){
  fprintf(log_file,"FRAGMENT CREATE FAILED scene=%s key=%u state=%08X target=%08X r16=%d blend=%u/%u rc=%08X\n",names[scene],variant,state,d->target,(state&SHO_S_R16_SHADOW)!=0,b.colorFunc,b.alphaFunc,(unsigned)rc);fflush(log_file);
  if((state&SHO_S_R16_SHADOW)&&(rc==(int)SCE_GXM_ERROR_UNSUPPORTED||rc==(int)SCE_GXM_ERROR_INVALID_VALUE)){
   r16_available=0;fprintf(log_file,"R16 UNAVAILABLE scene=%s; all shadow producers and consumers use control format\n",names[scene]);fflush(log_file);return NULL;
  }
  fatal("fragment program creation",rc);
 }
 return p;
}
static SceGxmFragmentProgram *make_fragment(sg_draw *d,unsigned variant){return make_fragment_policy(d,variant,0);}
static const unsigned r16_codes24[]={0,1,127,128,255,256,32767,32768,65534,65535};
static void r16_begin24(target *dst,int sample,SceGxmFragmentProgram *fp,float *v){
 mark_progress(sample?"R16 BEFORE SAMPLE BeginScene":"R16 BEFORE BYTE BeginScene");
 CHECK(sceGxmBeginScene(ctx,0,dst->rt,NULL,NULL,NULL,sample?&dst->cs:&dst->cs16,&disabled_ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetViewport(ctx,128,128,128,-128,0.5f,0.5f);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 CHECK(sceGxmSetVertexStream(ctx,0,v));CHECK(sceGxmSetFragmentTexture(ctx,0,&white_texture));
 CHECK(sceGxmSetFragmentTexture(ctx,1,sample?&get_target(SG_SHADOW)->tex16:&white_texture));
 void *buf=NULL;float viewport[4]={256,256,0,0};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
}
static void r16_draw24(unsigned key,unsigned count,int constant,unsigned code){
 void *buf=NULL;float u[19][4]={0};u[0][0]=u[0][1]=256;u[18][0]=constant;u[18][1]=code;u[18][3]=65535;
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,funiform[key],0,76,(float*)u));
 CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,count));
}
static unsigned r16_audit24(FILE *report,const char *phase,target *src,int sample,int patches){
 mark_progress(phase);
 unsigned errors=0,pixels=0,maxdiff=0;unsigned stride=(src->w+7)&~7;
 char path[192];snprintf(path,sizeof path,ROOT"/r16-24-%s.u16",phase);
 FILE *raw=fopen(path,"wb");if(!raw)fatal("R16 audit file",-1);
 /* Save every code in the test viewport, including patch edges for diagnosis. */
 for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++){
  unsigned got;
  if(sample){unsigned char *p=(unsigned char*)src->pixels+(y*stride+x)*4;got=p[0]*256u+p[1];}
  else{uint16_t q;memcpy(&q,(unsigned char*)src->r16+(y*stride+x)*2,2);got=q;}
  uint16_t q=(uint16_t)got;if(fwrite(&q,2,1,raw)!=1)fatal("R16 audit write",-1);
  unsigned expected=y*256+x;
  if(patches){
   if(y<10||y>=22||x<10)continue;
   unsigned i=(x-10)/16;if(i>=10||(x-10)%16>=12)continue;
   expected=r16_codes24[i];
  }
  pixels++;
  if(got!=expected){unsigned diff=got>expected?got-expected:expected-got;if(diff>maxdiff)maxdiff=diff;
   if(errors<16)fprintf(log_file,"R16 MISMATCH24 phase=%s x=%u y=%u expected=%u got=%u\n",phase,x,y,expected,got);
   errors++;
  }
 }
 if(fclose(raw))fatal("R16 audit close",-1);
 fprintf(report,"%s,%u,%u,%u,%u\n",phase,pixels,errors,maxdiff,!errors);fflush(report);
 fprintf(log_file,"R16 PHASE24 phase=%s pixels=%u errors=%u maxdiff=%u exact=%d\n",phase,pixels,errors,maxdiff,!errors);fflush(log_file);
 return errors;
}
static int r16_selftest24(draw *producer){
 /* Separate CPU-filled sampling, uniform writes, full-range writes/sampling,
  * and actual producer interpolation. All readbacks are outside frame timings. */
 target *t=get_target(SG_SHADOW),*out=get_target(0x0404C000);
 if(!t||!out||t->w!=256||t->h!=256||out->w<256||out->h<256)return 0;
 float *v=alloc_gpu(66*52,0,0,NULL);memset(v,0,66*52);
 static const unsigned corners[6][2]={{0,0},{1,0},{0,1},{0,1},{1,0},{1,1}};
 for(unsigned i=0;i<11;i++)for(unsigned k=0;k<6;k++){
  float *a=v+(i*6+k)*13;
  a[0]=i==10?corners[k][0]*256.f:8.f+i*16.f+corners[k][0]*16.f;
  a[1]=i==10?corners[k][1]*256.f:8.f+corners[k][1]*16.f;
  a[2]=i==10?0:r16_codes24[i]/65535.f;a[3]=a[4]=a[5]=a[6]=1;a[10]=a[11]=1;
 }
 sg_draw reader={.target=0x0404C000,.write_colour=1,.write_alpha=1};
 sho_material_state state={48,SHO_S_R16_CHECK};
 unsigned readkey=sho_material_intern(material_cache,&material_count,state);if(readkey==UINT_MAX)fatal("R16 sampler cache",-1);
 SceGxmFragmentProgram *readfp=make_fragment(&reader,readkey);
 state.state|=SHO_S_R16_SHADOW|SHO_S_PASS;
 unsigned writekey=sho_material_intern(material_cache,&material_count,state);if(writekey==UINT_MAX)fatal("R16 test writer cache",-1);
 sg_draw writer={.target=SG_SHADOW,.write_colour=1};
 SceGxmFragmentProgram *writefp=make_fragment(&writer,writekey);
 if(!writefp){CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,readfp));return 0;}
 FILE *report=fopen(ROOT"/r16-selftest24.csv","w");if(!report)fatal("R16 report",-1);
 fprintf(report,"phase,pixels,errors,maxdiff,exact\n");sceGxmFinish(ctx);
 loading_status("R16 CHECK 1 OF 6 CPU FILLED SAMPLING");
 unsigned errors=0;uint16_t *codes=t->r16;for(unsigned i=0;i<65536;i++)codes[i]=(uint16_t)i;
 r16_begin24(out,1,readfp,v+60*13);r16_draw24(readkey,6,0,0);CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
 errors+=r16_audit24(report,"cpu_sample",out,1,0);
 loading_status("R16 CHECK 2 OF 6 UNIFORM BYTE WRITES");
 memset(t->r16,0xA5,65536*2);
 r16_begin24(t,0,writefp,v);
 for(unsigned i=0;i<10;i++){CHECK(sceGxmSetVertexStream(ctx,0,v+i*6*13));r16_draw24(writekey,6,1,r16_codes24[i]);}
 CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);errors+=r16_audit24(report,"constant_store",t,0,1);
 loading_status("R16 CHECK 3 OF 6 ALL 65536 WRITES");
 memset(t->r16,0xA5,65536*2);r16_begin24(t,0,writefp,v+60*13);r16_draw24(writekey,6,0,0);
 CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);errors+=r16_audit24(report,"grid_store",t,0,0);
 loading_status("R16 CHECK 4 OF 6 ALL 65536 READS");
 r16_begin24(out,1,readfp,v+60*13);r16_draw24(readkey,6,0,0);CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
 errors+=r16_audit24(report,"grid_sample",out,1,0);
 loading_status("R16 CHECK 5 OF 6 REAL PRODUCER WRITES");
 memset(t->r16,0xA5,65536*2);r16_begin24(t,0,producer->light17_fp,v);r16_draw24(producer->light17_variant,60,0,0);
 CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);errors+=r16_audit24(report,"producer_store",t,0,1);
 loading_status("R16 CHECK 6 OF 6 REAL PRODUCER READS");
 r16_begin24(out,1,readfp,v);r16_draw24(readkey,60,0,0);CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
 errors+=r16_audit24(report,"producer_sample",out,1,1);
 if(fclose(report))fatal("R16 report close",-1);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,readfp));CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,writefp));
 /* Diagnostic reader must not seed the first real frame with its alpha/colors. */
 memset(t->r16,0,65536*2);memset(out->pixels,0,((out->w+7)&~7)*out->h*4);
 fprintf(log_file,"R16 SELFTEST24 phases=6 codes=65536 errors=%u exact=%d write_view=GR88 sample_view=U16_R outside_fps=1\n",errors,!errors);fflush(log_file);
 return !errors;
}
static void prepare_materials(void){
 sceGxmFinish(ctx); /* Compilation and state inspection are never in frame samples. */
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear)for(unsigned sh=0;sh<2;sh++){
  draw *a=&draws[i];if(a->material_fp[sh])continue;
  sho_material_state state=sho_material_select(&a->d,a->vertices,a->light_variant,sh);
  unsigned key=sho_material_intern(material_cache,&material_count,state);
  if(key==UINT_MAX)fatal("material program cache full",material_count);
  unsigned bc=approximate_blends,mc=approximate_masks;
  a->material_variant[sh]=key;a->material_fp[sh]=make_fragment(&a->d,key);
  approximate_blends=bc;approximate_masks=mc;
 }
 fprintf(log_file,"MATERIAL READY scene=%s programs=%u compilation_outside_samples=1 patcher_fragment_bytes=%u\n",names[scene],material_count,sceGxmShaderPatcherGetFragmentUsseMemAllocated(patcher));fflush(log_file);
}
static void prepare_light_table(void){
 if(light_table_ready)return;
 float maximum=1;
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear&&draws[i].d.light){
  float bound=sho_light_max_w(&draws[i].d,draws[i].vertices);
  if(!isfinite(bound)){fprintf(log_file,"LIGHT TABLE unavailable nonfinite-domain\n");fflush(log_file);return;}
  maximum=fmaxf(maximum,bound);
 }
 if(maximum>1024){fprintf(log_file,"LIGHT TABLE unavailable domain-too-wide max_w=%f\n",maximum);fflush(log_file);return;}
 unsigned size=SHO_LIGHT_TABLE_SIZE;
 uint32_t *data=alloc_gpu(size*size*4,1,0,NULL);
 for(unsigned y=0;y<size;y++)for(unsigned x=0;x<size;x++)data[y*size+x]=sho_light_texel(x,y,maximum);
 CHECK(sceGxmTextureInitLinearStrided(&light_table_texture,data,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,size,size,size*4));
 CHECK(sho_gxm_sampler_configure(&light_table_texture,SCE_GXM_TEXTURE_FILTER_LINEAR));
 light_table_max_w=maximum;light_table_ready=1;
 char path[128];snprintf(path,sizeof path,ROOT"/light-table-%s.rgba",names[scene]);FILE *f=fopen(path,"wb");if(f){fwrite(data,4,size*size,f);fclose(f);}
 fprintf(log_file,"LIGHT TABLE scene=%s size=%u max_w=%.9g bytes=%u generated_outside_samples=1\n",names[scene],size,maximum,size*size*4);fflush(log_file);
}
static void prepare_pixels(int mode){
 if(mode<6||mode>8)return;
 prepare_materials();sceGxmFinish(ctx);
 if(mode==8){int any=0;for(unsigned i=0;i<nd;i++)any|=!draws[i].clear&&draws[i].d.light;if(any)prepare_light_table();}
 unsigned affine=0,half=0,lookup=0,stage=(unsigned)mode-6;
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear)for(unsigned sh=0;sh<2;sh++){
  draw *a=&draws[i];if(a->pixel_fp[stage][sh])continue;
  sho_material_state state=material_cache[a->material_variant[sh]-SHO_EXPERIMENT_SHADER_COUNT];
  state.state|=SHO_S_EARLY_ALPHA|SHO_S_NO_FLIP;
  if(sho_affine_denominator(&a->d,a->vertices,&a->affine_denominator)){state.state|=SHO_S_AFFINE;affine++;}
  if(mode==7&&sho_program_base(state.normal)>=8&&a->d.target!=SG_SHADOW&&sho_half_rgb_supported(&a->d,a->vertices)){state.state|=SHO_S_HALF_RGB;half++;}
  if(mode==8&&a->d.light&&a->d.target!=SG_SHADOW&&light_table_ready&&sho_light_max_w(&a->d,a->vertices)<=light_table_max_w){state.state|=SHO_S_LIGHT_TABLE;lookup++;}
  unsigned key=sho_material_intern(material_cache,&material_count,state);
  if(key==UINT_MAX)fatal("pixel program cache full",material_count);
  unsigned bc=approximate_blends,mc=approximate_masks;
  a->pixel_variant[stage][sh]=key;a->pixel_fp[stage][sh]=make_fragment(&a->d,key);
  approximate_blends=bc;approximate_masks=mc;
 }
 fprintf(log_file,"PIXEL PIPELINE scene=%s mode=%d affine_decisions=%u half_decisions=%u lookup_decisions=%u programs=%u patcher_fragment_bytes=%u\n",names[scene],mode,affine,half,lookup,material_count,sceGxmShaderPatcherGetFragmentUsseMemAllocated(patcher));fflush(log_file);
}
static unsigned pixel_stage(int mode){return mode==10?2:mode>=9?0:(unsigned)mode-6;}
static void prepare_regions(void){
 sceGxmFinish(ctx);prepare_pixels(6);
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear&&draws[i].d.light&&draws[i].d.target!=SG_SHADOW)for(unsigned sh=0;sh<2;sh++){
  draw *a=&draws[i];if(a->zero_fp[sh])continue;
  sho_material_state state=material_cache[a->pixel_variant[0][sh]-SHO_EXPERIMENT_SHADER_COUNT];
  state.state|=SHO_S_ZERO_BEAM;state.state&=~(SHO_S_SHADOWS|SHO_S_LIGHT_TABLE);
  unsigned key=sho_material_intern(material_cache,&material_count,state);if(key==UINT_MAX)fatal("zero beam cache full",material_count);
  unsigned bc=approximate_blends,mc=approximate_masks;
  a->zero_variant[sh]=key;a->zero_fp[sh]=make_fragment(&a->d,key);approximate_blends=bc;approximate_masks=mc;
 }
 fprintf(log_file,"LIGHT REGIONS READY scene=%s programs=%u no_geometry_removed=1\n",names[scene],material_count);fflush(log_file);
}
static void prepare_compositor(void){
 prepare_regions();sceGxmFinish(ctx);
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear){
  draw *a=&draws[i];for(unsigned sh=0;sh<2;sh++){
   unsigned parent=a->pixel_variant[0][sh];
   if(sho_fixed_alpha_supported(&a->d)){
    sho_material_state state=material_cache[parent-SHO_EXPERIMENT_SHADER_COUNT];state.state|=SHO_S_FIXED_ALPHA;
    unsigned key=sho_material_intern(material_cache,&material_count,state);if(key==UINT_MAX)fatal("compositor cache full",i);
    a->blend_variant[sh]=key;a->blend_fp[sh]=make_fragment(&a->d,key);parent=key;
   }
   float lo=a->d.texture?alpha_min[a->d.texture]:1;
   if(sho_short_additive_supported(&a->d,a->vertices,lo)){
    sho_material_state state=material_cache[parent-SHO_EXPERIMENT_SHADER_COUNT];state.state|=SHO_S_SHORT_ADDITIVE;
    unsigned key=sho_material_intern(material_cache,&material_count,state);if(key==UINT_MAX)fatal("short cache full",i);
    a->short_variant[sh]=key;a->short_fp[sh]=make_fragment(&a->d,key);
   }
  }
 }
 /* Validate one actual U16 producer before creating any U16 consumer. */
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear&&draws[i].d.target==SG_SHADOW){
  draw *a=&draws[i];unsigned parent=a->pixel_variant[0][1];
  sho_material_state state=material_cache[parent-SHO_EXPERIMENT_SHADER_COUNT];state.state|=SHO_S_R16_SHADOW;
  unsigned key=sho_material_intern(material_cache,&material_count,state);if(key==UINT_MAX)fatal("R16 cache full",i);
  a->light17_variant=key;a->light17_fp=make_fragment(&a->d,key);
   r16_available=a->light17_fp&&r16_selftest24(a);
   fprintf(log_file,"R16 READY24 program_created=%d write_sample_roundtrip=%d active_allowed=%d\n",a->light17_fp!=NULL,r16_available,r16_available);fflush(log_file);
  break;
 }
 int retry23=0;
retry_light_probes23:
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear&&draws[i].d.light&&draws[i].d.target!=SG_SHADOW){
  draw *a=&draws[i];unsigned parent=a->blend_fp[1]?a->blend_variant[1]:a->pixel_variant[0][1];
  for(unsigned probe=1;probe<=7;probe++){
   if(probe!=4&&probe!=6&&probe!=7)continue; /* Only R16 and verified prepass. */
   sho_material_state state=material_cache[parent-SHO_EXPERIMENT_SHADER_COUNT];
   /* Probe 7 now means R16 + prepass, without unrelated arithmetic changes. */
   if((probe==4||probe==7)&&r16_available)state.state|=SHO_S_R16_SHADOW;
   unsigned key=sho_material_intern(material_cache,&material_count,state);if(key==UINT_MAX)fatal("light probe cache full",i);
   a->probe22_variant[probe-1]=key;a->probe22_fp[probe-1]=make_fragment(&a->d,key);
   if(!a->probe22_fp[probe-1]){
    if(!retry23&&!r16_available){
     /* A sampler program may reject a format even when its producer works.
      * Rebuild ALL consumers to control format; never mix two representations. */
     retry23=1;
     for(unsigned j=0;j<nd;j++)for(unsigned k=0;k<7;k++)if(draws[j].probe22_fp[k]){
      CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[j].probe22_fp[k]));draws[j].probe22_fp[k]=NULL;
     }
     fprintf(log_file,"R16 CONSUMER23 unavailable; rebuilding every probe with control shadow\n");fflush(log_file);
     goto retry_light_probes23;
    }
    fatal("light consumer creation",key);
   }
  }
 }
 fprintf(log_file,"PREPARE24 R16 byte-store/U16-sample and depth prepass only; programs=%u\n",material_count);fflush(log_file);
}
/* Pre-plan both CDRAM allocations before uploading any texture. One memblock
 * per layout avoids 256-KiB rounding for each tiny texture. Static upload and
 * reversible swizzle validation run only during scene preparation. */
static void plan_textures(FILE *f){
 memset(&texture_plan,0,sizeof texture_plan);long start=ftell(f);if(start<0)fatal("texture scan position",-1);
 sg_record r;
 for(;;){
  size_t got=fread(&r,1,sizeof r,f);if(!got&&feof(f))break;
  if(got!=sizeof r||r.bytes>64*1024*1024)fatal("texture plan record",-1);
  unsigned remaining=r.bytes;
  if(r.type==SG_TEXTURE){
   sg_texture t;if(r.bytes<sizeof t||fread(&t,1,sizeof t,f)!=sizeof t)fatal("texture plan header",-1);
   if(!sho_texture_add(&texture_plan,t.id,t.w,t.h)||r.bytes!=sizeof t+t.w*t.h*4)fatal("texture plan invalid or non-POT",t.id);
   remaining-=sizeof t;
  }else if(r.type!=SG_DRAW&&(r.type!=SG_CLEAR||r.bytes))fatal("texture plan unknown record",r.type);
  if(fseek(f,(long)remaining,SEEK_CUR))fatal("texture scan seek",-1);
 }
 if(ferror(f)||fseek(f,start,SEEK_SET))fatal("texture scan rewind",-1);
 texture_linear_pool=texture_plan.linear_bytes?alloc_gpu(texture_plan.linear_bytes,1,0,NULL):NULL;
 texture_swizzled_pool=NULL; /* Removed unused TEX2 sweep from the device build. */
 fprintf(log_file,"TEXTURE POOL scene=%s count=%u linear_bytes=%u swizzled_bytes=%u subalign=%u cdram_blocks=%u layout=LINEAR_CDRAM_ONLY\n",names[scene],texture_plan.count,texture_plan.linear_bytes,texture_plan.swizzled_bytes,SHO_TEXTURE_SUBALIGN,texture_plan.count?1:0);fflush(log_file);
}
static void load_scene(void){
 prof23_observer_enable(); /* Observe resource lifetimes outside FPS samples. */
 r16_available=0;
 loading_status("LOADING CAPTURE RESOURCES");mark_progress("BEFORE load_scene Finish");
 fprintf(log_file,"LOAD BEGIN scene=%s scale=%d mode=%d shadow=%d\n",names[scene],scale,specialized,shadow_on);fflush(log_file);
 sceGxmFinish(ctx);
 TRACE_VOID(sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED));TRACE_VOID(sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED));
 mark_progress("BEFORE parking bindings");
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 mark_progress("AFTER parking bindings");
 fprintf(log_file,"LOAD PARKED persistent bindings; releasing previous scene\n");fflush(log_file);
 for(unsigned i=0;i<nd;i++)if(draws[i].light17_fp)CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].light17_fp));
 for(unsigned i=0;i<nd;i++)if(draws[i].depth_fp23)CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].depth_fp23));
 for(unsigned i=0;i<nd;i++)for(unsigned k=0;k<7;k++)if(draws[i].probe22_fp[k])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].probe22_fp[k]));
 for(unsigned i=0;i<nd;i++)for(int k=0;k<4;k++)if(draws[i].fp[k])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].fp[k]));
 for(unsigned i=0;i<nd;i++)for(int k=0;k<3;k++)if(draws[i].experiment_fp[k])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].experiment_fp[k]));
 for(unsigned i=0;i<nd;i++)for(int k=0;k<2;k++)if(draws[i].material_fp[k])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].material_fp[k]));
 for(unsigned i=0;i<nd;i++)for(int k=0;k<3;k++)for(int sh=0;sh<2;sh++)if(draws[i].pixel_fp[k][sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].pixel_fp[k][sh]));
 for(unsigned i=0;i<nd;i++){for(unsigned sh=0;sh<2;sh++)if(draws[i].zero_fp[sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].zero_fp[sh]));sho_light_regions_free(&draws[i].regions);sho_light_regions_free(&draws[i].compact_regions);for(unsigned sh=0;sh<2;sh++)if(draws[i].blend_fp[sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].blend_fp[sh]));for(unsigned sh=0;sh<2;sh++)if(draws[i].short_fp[sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].short_fp[sh]));}
 for(unsigned i=0;i<nd;i++)for(unsigned sh=0;sh<2;sh++){if(draws[i].opaque_fp[sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].opaque_fp[sh]));if(draws[i].opaque_zero_fp[sh])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].opaque_zero_fp[sh]));for(unsigned op=0;op<2;op++)if(draws[i].coverage_fp[sh][op])CHECK(sceGxmShaderPatcherReleaseFragmentProgram(patcher,draws[i].coverage_fp[sh][op]));}
 for(unsigned i=0;i<nt;i++)CHECK(sceGxmDestroyRenderTarget(targets[i].rt));
 free_scene_blocks();nt=nd=triangles=approximate_blends=approximate_masks=frozen_views=0;light_table_ready=0;light_table_max_w=0;memset(draws,0,sizeof draws);memset(tw,0,sizeof tw);
 char path[128];snprintf(path,sizeof path,"app0:/%s.sgxm",names[scene]);FILE *f=fopen(path,"rb");if(!f)fatal("capture missing",-1);
 sg_header h;if(fread(&h,1,sizeof h,f)!=sizeof h||h.magic!=SG_MAGIC||h.version!=SG_VERSION)fatal("capture header invalid",-1);
 plan_textures(f);uint64_t upload_start=sceKernelGetProcessTimeWide();unsigned uploaded=0;
 sg_record r;
 for(;;){
  size_t got=fread(&r,1,sizeof r,f);if(!got&&feof(f))break;if(got!=sizeof r)fatal("capture record truncated",-1);
  if(r.bytes>64*1024*1024)fatal("capture record too large",-1);
  if(r.type==SG_TEXTURE){sg_texture t;if(fread(&t,1,sizeof t,f)!=sizeof t||t.id>=MAX_TEX||t.id==0||t.w==0||t.w>2048||t.h==0||t.h>2048||r.bytes!=sizeof t+t.w*t.h*4)fatal("capture texture invalid",-1);
   unsigned stride=(t.w+7)&~7;unsigned char *p=malloc(stride*t.h*4);if(!p)fatal("texture staging allocation",-1);
   for(unsigned y=0;y<t.h;y++)if(fread(p+y*stride*4,4,t.w,f)!=t.w)fatal("capture texture truncated",-1);
   unsigned lo=255,hi=0;for(unsigned y=0;y<t.h;y++)for(unsigned x=0;x<t.w;x++){unsigned a=p[(y*stride+x)*4+3];if(a<lo)lo=a;if(a>hi)hi=a;}alpha_min[t.id]=lo/255.f;alpha_max[t.id]=hi/255.f;
   mark_progress("BEFORE texture upload");
   sho_texture_entry *entry=&texture_plan.entries[t.id];
   if(entry->w!=t.w||entry->h!=t.h||tw[t.id])fatal("texture upload plan mismatch",t.id);
   unsigned char *linear=texture_linear_pool+entry->linear_offset;
   memcpy(linear,p,entry->linear_bytes);
   if(memcmp(linear,p,entry->linear_bytes))fatal("texture reversible upload failed",t.id);
   
   CHECK(sceGxmTextureInitLinearStrided(&textures[1][t.id],linear,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,t.w,t.h,stride*4));
   textures[0][t.id]=textures[2][t.id]=textures[1][t.id];free(p);
   for(unsigned k=0;k<SHO_TEXTURE_VARIANTS;k++)CHECK(sho_gxm_sampler_configure(&textures[k][t.id],SCE_GXM_TEXTURE_FILTER_POINT));
   tw[t.id]=t.w;th[t.id]=t.h;uploaded++;mark_progress("AFTER texture upload");
   fprintf(log_file,"TEXTURE UPLOAD scene=%s id=%u width=%u height=%u linear_offset=%u swizzled_offset=%u reversible=1\n",names[scene],t.id,t.w,t.h,entry->linear_offset,entry->swizzled_offset);
  }else if(r.type==SG_DRAW){if(nd>=MAX_DRAW)fatal("capture draw count",-1);draw *a=&draws[nd++];if(fread(&a->d,1,sizeof a->d,f)!=sizeof a->d)fatal("capture draw truncated",-1);sg_draw *d=&a->d;
   if(!d->n||d->n>65535||d->n%3||r.bytes!=sizeof *d+d->n*52||d->texture>=MAX_TEX||!d->w||!d->h||d->w>2048||d->h>2048||!d->guest_w||!d->guest_h)fatal("capture vertices invalid",-1);
   a->vertices=alloc_gpu(d->n*52,0,0,NULL);if(fread(a->vertices,52,d->n,f)!=d->n)fatal("capture vertices truncated",-1);triangles+=d->n/3;
   target *t=get_target(d->target);int s=d->target==SG_SHADOW?1:scale;
   if(!t){if(nt==MAX_TARGET)fatal("capture target count",-1);t=&targets[nt++];target_init(t,d->target,d->w*s,d->h*s,d->guest_w,d->guest_h);}
   else if(t->w<d->w*s||t->h<d->h*s){CHECK(sceGxmDestroyRenderTarget(t->rt));target_init(t,d->target,d->w*s,d->h*s,d->guest_w,d->guest_h);}
   float lo=d->texture?alpha_min[d->texture]:1,hi=d->texture?alpha_max[d->texture]:1;
   if(d->texture_addr>=0x04000000&&d->texture_addr<0x04200000){lo=0;hi=1;} /* GPU aliases can change alpha. */
   a->variant=sho_shader_variant(d,a->vertices,lo,hi);
   unsigned bc=approximate_blends,mc=approximate_masks;
   approximate_blends=bc;approximate_masks=mc;
   a->tile_clip=sho_tile_clip(d,s,a->bounds);
   unsigned fast=a->variant;if(a->tile_clip)fast&=~SHO_CLIP;
   unsigned material=d->tex_enable?(unsigned)d->tex_func:5;if(material>5||(d->tex_enable&&material==5))fatal("unsupported material",material);
   a->fast_variant=sho_fast_alpha_supported(d,fast)?8+material*8+fast:a->variant;
   approximate_blends=bc;approximate_masks=mc;
   a->light_variant=sho_light_variant(d,a->fast_variant);
   approximate_blends=bc;approximate_masks=mc;
  }else if(r.type==SG_CLEAR&&r.bytes==0){if(nd==MAX_DRAW)fatal("capture clear count",-1);draws[nd++].clear=1;}
  else fatal("capture unknown record",-1);
 }
 if(ferror(f)||!nd)fatal("capture read failed",-1);
 fclose(f);if(uploaded!=texture_plan.count)fatal("texture upload count mismatch",uploaded);
 fprintf(log_file,"TEXTURE READY scene=%s count=%u reversible=1 load_elapsed_ms=%.3f outside_samples=1\n",names[scene],uploaded,(sceKernelGetProcessTimeWide()-upload_start)/1000.);fflush(log_file);
 scene_bytes=gpu_bytes-scene_baseline;
 unsigned outside=0,lit_triangles=0,spans=0;
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear){
  draw *a=&draws[i];if(!sho_light_regions_build(&a->regions,&a->d,a->vertices))fatal("light region plan allocation",i);
  outside+=a->regions.outside_triangles;lit_triangles+=a->regions.total_triangles;spans+=a->regions.count;
  for(unsigned j=0;j<a->regions.count;j++)fprintf(log_file,"LIGHT REGION scene=%s draw=%u first=%u vertices=%u zero_beam=%u\n",names[scene],i,a->regions.spans[j].first,a->regions.spans[j].count,a->regions.spans[j].zero_beam);
 }
 fprintf(log_file,"LIGHT REGION PLAN scene=%s outside_triangles=%u lit_triangles=%u spans=%u built_outside_samples=1\n",names[scene],outside,lit_triangles,spans);fflush(log_file);
 fprintf(log_file,"SCENE %s scale=%d shadow=%d draw_records=%u triangles=%u mapped_scene=%u mapped_total=%u blend_approximations=%u partial_masks=%u sizeof_draw=%u\n",names[scene],scale,shadow_on,nd,triangles,scene_bytes,gpu_bytes,approximate_blends,approximate_masks,(unsigned)sizeof(sg_draw));fflush(log_file);
 unsigned counts[8]={0};for(unsigned i=0;i<nd;i++)if(!draws[i].clear)counts[draws[i].variant]++;for(unsigned k=0;k<8;k++)fprintf(log_file,"VARIANT %u draws=%u\n",k,counts[k]);fflush(log_file);
 unsigned vertex_lit=0;for(unsigned i=0;i<nd;i++)vertex_lit+=!draws[i].clear&&draws[i].light_variant>=SHO_BASE_SHADER_COUNT;
 fprintf(log_file,"VERTEX LIGHT draws=%u extra_varying_components=6\n",vertex_lit);fflush(log_file);
 fprintf(log_file,"PATCHER host=%u buffer=%u/524288 vertex_usse=%u/262144 fragment_usse=%u/524288\n",sceGxmShaderPatcherGetHostMemAllocated(patcher),sceGxmShaderPatcherGetBufferMemAllocated(patcher),sceGxmShaderPatcherGetVertexUsseMemAllocated(patcher),sceGxmShaderPatcherGetFragmentUsseMemAllocated(patcher));fflush(log_file);
 probe_mask=8191;
 
 if(specialized>=11)prepare_compositor();
 else if(specialized>=9){prepare_pixels(6);prepare_pixels(8);}
 else if(specialized>=6)for(int mode=6;mode<=specialized;mode++)prepare_pixels(mode);
 
 
 const sg_draw *records[MAX_DRAW];for(unsigned i=0;i<nd;i++)records[i]=draws[i].clear?NULL:&draws[i].d;
 for(int sh=0;sh<2;sh++){
  if(!sho_plan_passes(&pass_plans[sh],records,nd,sh))fatal("pass plan capacity",nd);
  if(sh)for(unsigned j=0;j<pass_plans[sh].count;j++){
   const sho_pass *a=&pass_plans[sh].passes[j];target *t=get_target(a->target);
   fprintf(graph_csv,"%s,%u,%08X,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",names[scene],j,a->target,a->first,a->end,a->color_version,a->color_consumers,a->reads_ds,a->discard_ds,a->load_ds,a->store_ds,t->ds_bytes*5);
  }fflush(graph_csv);
  for(unsigned i=0;i<pass_plans[sh].count;i++){
   sho_pass *p=&pass_plans[sh].passes[i];fprintf(log_file,"PASS PLAN scene=%s shadow=%d pass=%u target=%08X first=%u end=%u reads_ds=%u discard_ds=%u\n",names[scene],sh,i+1,p->target,p->first,p->end,p->reads_ds,p->discard_ds);
  }
 }
 fflush(log_file);
 char metadata_path[160];snprintf(metadata_path,sizeof metadata_path,ROOT"/draw-meta23-%s-x%d.csv",names[scene],scale);
 FILE *meta=fopen(metadata_path,"w");if(meta){
  fprintf(meta,"draw,target,vertices,light,shadows,fog,alpha,blend,ztest,zwrite,texture_addr,pixel_key,pixel_state,zero_key,pcf_units_key,scaled_light_key,combined_key,r16_key,r16_combined_key,prepass_key,all_key\n");
  for(unsigned i=0;i<nd;i++)if(!draws[i].clear){draw *a=&draws[i];sg_draw *d=&a->d;unsigned key=a->blend_fp[1]?a->blend_variant[1]:a->pixel_variant[0][1];
   fprintf(meta,"%u,%08X,%u,%d,%d,%d,%d,%d,%d,%d,%08X,%u,%08X,%u,%u,%u,%u,%u,%u,%u,%u\n",i,d->target,d->n,d->light,d->shadows,d->fog,d->atest,d->blend,d->z_test,d->z_write,d->texture_addr,key,material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].state,a->zero_variant[1],a->probe22_variant[0],a->probe22_variant[1],a->probe22_variant[2],a->probe22_variant[3],a->probe22_variant[4],a->probe22_variant[5],a->probe22_variant[6]);
  }fclose(meta);fprintf(log_file,"DRAW META23 saved=%s\n",metadata_path);fflush(log_file);
 }
 prepass_first23=prepass_end23=UINT_MAX;prepass_count23=0;
 for(unsigned i=0;i<nd;i++)if(!draws[i].clear&&draws[i].d.light&&draws[i].d.target!=SG_SHADOW){
  if(prepass_first23==UINT_MAX)prepass_first23=i;
  prepass_end23=i;
 }
 int eligible=prepass_first23!=UINT_MAX;
 for(unsigned i=prepass_first23;eligible&&i<=prepass_end23;i++){
  draw *a=&draws[i];unsigned base=sho_program_base(normal_key(a->pixel_variant[0][1]));
  unsigned flags=base<8?base:(base-8)%8;
  eligible=!a->clear&&a->d.target==draws[prepass_first23].d.target&&sho23_prepass_eligible(&a->d,flags,a->vertices);
 }
 if(eligible){
  prepass_count23=prepass_end23-prepass_first23+1;
  for(unsigned i=prepass_first23;i<=prepass_end23;i++){
   sg_draw depth=draws[i].d;depth.write_colour=depth.write_alpha=0;
   draws[i].depth_fp23=make_fragment(&depth,draws[i].pixel_variant[0][1]);
  }
 }
 fprintf(log_file,"PREPASS PLAN23 first=%u end=%u records=%u eligible=%d coverage=OPAQUE_GEQUAL_CONTIGUOUS extra_scenes=0\n",prepass_first23,prepass_end23,prepass_count23,eligible);fflush(log_file);
 loading_status("RENDERING FIRST CAPTURE FRAME");mark_progress("AFTER load_scene");
 prof23_observer_disable(); /* No timers/cache callbacks in working frames. */
}
static void prof23_prepare_capture_bindings(void){
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,parking_fp);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
}
static void make_vertex(SceGxmProgram *program,SceGxmShaderPatcherId id,SceGxmVertexProgram **out){
 const char *an[]={"aPosition","aColor","aUV","aMeta"};int off[]={0,12,28,36},cnt[]={3,4,2,4};SceGxmVertexAttribute attrs[4]={0};
 for(int k=0;k<4;k++){const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(program,an[k]);if(!p)fatal("shader attribute missing",k);attrs[k].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;attrs[k].offset=off[k];attrs[k].componentCount=cnt[k];attrs[k].regIndex=sceGxmProgramParameterGetResourceIndex(p);}
 SceGxmVertexStream stream={52,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,id,attrs,4,&stream,1,out));
}
static void check_uniform(SceGxmProgram *program,const SceGxmProgramParameter *p,unsigned count){
 if(!p||sceGxmProgramParameterGetType(p)!=SCE_GXM_PARAMETER_TYPE_F32||sceGxmProgramParameterGetResourceIndex(p)*4+count*4>sceGxmProgramGetDefaultUniformBufferSize(program))fatal("vertex uniform ABI mismatch",count);
}
static void init_gxm(void){
 SceGxmInitializeParams ip={0};ip.parameterBufferSize=SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;CHECK(sceGxmInitialize(&ip));
 display_mem=alloc_gpu(1024*544*4,1,0,NULL);
 text(12,12,"INITIALIZING GXM AND COMPILING SHADERS");display_cpu();
 SceGxmContextParams cp={0};cp.hostMem=malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);cp.hostMemSize=SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
 if(!cp.hostMem)fatal("context host memory allocation",-1);
 cp.vdmRingBufferMem=alloc_gpu(SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE,0,0,NULL);cp.vdmRingBufferMemSize=SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
 cp.vertexRingBufferMem=alloc_gpu(SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE,0,0,NULL);cp.vertexRingBufferMemSize=SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
 cp.fragmentRingBufferMem=alloc_gpu(SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE,0,0,NULL);cp.fragmentRingBufferMemSize=SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
 cp.fragmentUsseRingBufferMem=alloc_gpu(SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE,0,2,&cp.fragmentUsseRingBufferOffset);cp.fragmentUsseRingBufferMemSize=SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
 CHECK(sceGxmCreateContext(&cp,&ctx));
 SceGxmShaderPatcherParams pp={0};pp.hostAllocCallback=host_alloc;pp.hostFreeCallback=host_free;pp.bufferMemSize=512*1024;pp.bufferMem=alloc_gpu(pp.bufferMemSize,0,0,NULL);
 pp.vertexUsseMemSize=256*1024;pp.vertexUsseMem=alloc_gpu(pp.vertexUsseMemSize,0,1,&pp.vertexUsseOffset);pp.fragmentUsseMemSize=512*1024;pp.fragmentUsseMem=alloc_gpu(pp.fragmentUsseMemSize,0,2,&pp.fragmentUsseOffset);CHECK(sceGxmShaderPatcherCreate(&pp,&patcher));
 int module=sceKernelLoadStartModule("ur0:/data/libshacccg.suprx",0,NULL,0,NULL,NULL);if(module<0)fatal("load libshacccg.suprx",module);
 CHECK(sceShaccCgSetDefaultAllocator(malloc,free));fprintf(log_file,"COMPILER %s\n",sceShaccCgGetVersionString());fflush(log_file);
 vs=compile_shader("replay_v.cg",0,-1);CHECK(sceGxmShaderPatcherRegisterProgram(patcher,vs,&vsid));
 /* This persistent program also supplies the parking bindings used before
  * retiring scene resources. Keep registration and creation on the same key. */
 fs[SHO_PARKING_SHADER]=compile_shader("replay_f.cg",1,SHO_PARKING_SHADER);
 CHECK(sceGxmShaderPatcherRegisterProgram(patcher,fs[SHO_PARKING_SHADER],&fsid[SHO_PARKING_SHADER]));
 funiform[SHO_PARKING_SHADER]=sceGxmProgramFindParameterByName(fs[SHO_PARKING_SHADER],"u");
 if(!funiform[SHO_PARKING_SHADER])fatal("fragment uniform missing",SHO_PARKING_SHADER);
 make_vertex(vs,vsid,&vp);
 vuniform=sceGxmProgramFindParameterByName(vs,"viewport");if(!vuniform)fatal("shader uniform missing",-1);
 light_vs=compile_shader("replay_v.cg",0,1);CHECK(sceGxmShaderPatcherRegisterProgram(patcher,light_vs,&light_vsid));make_vertex(light_vs,light_vsid,&light_vp);
 light_viewport=sceGxmProgramFindParameterByName(light_vs,"viewport");light_transforms=sceGxmProgramFindParameterByName(light_vs,"transforms");
 check_uniform(light_vs,light_viewport,4);check_uniform(light_vs,light_transforms,24);
 for(int lit=0;lit<2;lit++){
  affine_vs[lit]=compile_shader("replay_v.cg",0,2+lit);CHECK(sceGxmShaderPatcherRegisterProgram(patcher,affine_vs[lit],&affine_vsid[lit]));make_vertex(affine_vs[lit],affine_vsid[lit],&affine_vp[lit]);
  affine_viewport[lit]=sceGxmProgramFindParameterByName(affine_vs[lit],"viewport");affine_texprep[lit]=sceGxmProgramFindParameterByName(affine_vs[lit],"texprep");
  check_uniform(affine_vs[lit],affine_viewport[lit],4);check_uniform(affine_vs[lit],affine_texprep[lit],4);
  if(lit){affine_transforms[lit]=sceGxmProgramFindParameterByName(affine_vs[lit],"transforms");check_uniform(affine_vs[lit],affine_transforms[lit],24);}
 }
 indices=alloc_gpu(65536*2,0,0,NULL);for(unsigned k=0;k<65536;k++)indices[k]=k;
 uint32_t *white=alloc_gpu(64,0,0,NULL);for(unsigned k=0;k<16;k++)white[k]=0xFFFFFFFF;
 CHECK(sceGxmTextureInitLinear(&white_texture,white,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,1,1,0));
 CHECK(sho_gxm_sampler_configure(&white_texture,SCE_GXM_TEXTURE_FILTER_POINT));
 parking_vertices=alloc_gpu(3*52,0,0,NULL);
 SceGxmBlendInfo parking_blend={0};parking_blend.colorFunc=parking_blend.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 parking_blend.colorSrc=parking_blend.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;
 parking_blend.colorDst=parking_blend.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 if(!fs[SHO_PARKING_SHADER])fatal("parking fragment source missing",SHO_PARKING_SHADER);
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,fsid[SHO_PARKING_SHADER],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&parking_blend,vs,&parking_fp));
 fprintf(log_file,"PARKING fragment_key=%u created=1\n",SHO_PARKING_SHADER);fflush(log_file);
 persistent_blocks=nb;scene_baseline=gpu_bytes;
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 CHECK(sceGxmDepthStencilSurfaceInitDisabled(&disabled_ds));
}
static int selected_draw(unsigned i){return !draws[i].clear&&sho_experiment_selected(scene,experiment_group,i,&draws[i].d);}
static void reset_experiment_targets(void){
 /* Equal starting contents for each probe, outside all measured intervals.
  * CPU writes only; no GPU readback. First BeginScene resets depth/stencil. */
 mark_progress("EXPERIMENT before target reset Finish");sceGxmFinish(ctx);
 for(unsigned i=0;i<nt;i++){
  target *t=&targets[i];memset(t->pixels,0,((t->w+7)&~7)*t->h*4);if(t->r16)memset(t->r16,0,((t->w+7)&~7)*t->h*2);t->begun=0;
 }
 mark_progress("EXPERIMENT target reset complete");
}
static unsigned consumer_probe24(void){
 /* A failed scene check must switch BOTH the sampled view and the program.
  * Probe 6 has the unchanged packed-shadow shader; prepass is selected elsewhere. */
 return !r16_available&&(light_probe22==4||light_probe22==7)?6:light_probe22;
}
static unsigned active_variant(const draw *a){
 if(specialized>=11&&(pixel_path&SHO_RASTER_COVERAGE)&&a->coverage_kind==SHO_COVERAGE_SHADER)return a->coverage_variant[!!shadow_on];
 if(specialized>=11&&a->short_fp[!!shadow_on])return a->short_variant[!!shadow_on];
 if(light_probe22&&a->d.light&&a->d.target!=SG_SHADOW)return a->probe22_variant[consumer_probe24()-1];
 if(specialized>=11&&a->blend_fp[!!shadow_on])return a->blend_variant[!!shadow_on];
 if(specialized>=6)return a->pixel_variant[pixel_stage(specialized)][!!shadow_on];
 if(specialized>=4)return a->material_variant[!!shadow_on];
 unsigned key=specialized==3?a->light_variant:specialized==2?a->fast_variant:specialized?a->variant:7;
 if(experiment>=SHO_PROBE_NO_SAMPLE&&experiment<=SHO_PROBE_FLAT&&selected_draw(trace_draw))key=sho_probe_key(a->light_variant,experiment);
 return key;
}
static void begin_target(target *t){
 int discard=0;
 if(specialized>=5){
  unsigned pass=pass_plans[!!shadow_on].map[trace_draw];
  if(pass>=pass_plans[!!shadow_on].count)fatal("unmapped render pass",trace_draw);
  discard=pass_plans[!!shadow_on].passes[pass].discard_ds;
 }
 if(discard)disabled_passes++;
 current_discard_ds=discard;
 const sho_pass *planned=&pass_plans[!!shadow_on].passes[pass_plans[!!shadow_on].map[trace_draw]];
 sceGxmDepthStencilSurfaceSetForceStoreMode(&t->ds,(mode17&SHO17_BUFFERS)&&!planned->store_ds?SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED:SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 sceGxmDepthStencilSurfaceSetForceLoadMode(&t->ds,t->begun?SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED:SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
 prof22_begin_pass(pass_plans[!!shadow_on].map[trace_draw]+1,t->addr);
 tracef("TARGET addr=%08X size=%ux%u pixels=%p load=%d",t->addr,t->w,t->h,t->pixels,t->begun);
 tracef("ATTACHMENT depth_stencil=%s",discard?"DISABLED_DEAD":"PRESERVED");
 TRACE_CHECK(sceGxmBeginScene(ctx,0,t->rt,NULL,NULL,NULL,((mode17&SHO17_LIGHT)&&r16_available&&t->addr==SG_SHADOW)?&t->cs16:&t->cs,discard?&disabled_ds:&t->ds));t->begun=1;
 TRACE_VOID(sceGxmSetViewport(ctx,t->w*0.5f,t->w*0.5f,t->h*0.5f,-(float)t->h*0.5f,0.5f,0.5f));
}
static void issue_range(draw *a,target *t,int live_textures,unsigned first,unsigned count,int zero,const sho_tile_rect *clip){
 sg_draw *d=&a->d;float u[20][4]={0};
 unsigned variant=zero?a->zero_variant[!!shadow_on]:active_variant(a);
 int coverage=specialized>=11&&(pixel_path&SHO_RASTER_COVERAGE)?(int)a->coverage_kind:0;
 if(coverage==SHO_COVERAGE_SHADER)variant=a->coverage_variant[!!shadow_on];
 unsigned normal=normal_key(variant),base=sho_program_base(normal);int vertex_light=sho_program_vertex_light(normal);
 unsigned state=variant>=SHO_EXPERIMENT_SHADER_COUNT?material_cache[variant-SHO_EXPERIMENT_SHADER_COUNT].state:0;
 int affine=!!(state&SHO_S_AFFINE);
 SceGxmFragmentProgram *fp=zero?a->zero_fp[!!shadow_on]:specialized>=6?a->pixel_fp[pixel_stage(specialized)][!!shadow_on]:specialized>=4?a->material_fp[!!shadow_on]:sho_program_probe(normal)?a->experiment_fp[experiment-1]:a->fp[specialized];
 if(!zero&&specialized>=11&&a->blend_fp[!!shadow_on])fp=a->blend_fp[!!shadow_on];
 if(!zero&&specialized>=11&&a->short_fp[!!shadow_on])fp=a->short_fp[!!shadow_on];
 if(specialized>=11&&sho_native_opaque(d,pixel_path)){if(zero&&a->opaque_zero_fp[!!shadow_on])fp=a->opaque_zero_fp[!!shadow_on];else fp=a->opaque_fp[!!shadow_on];opaque_draws++;}
 if(coverage==SHO_COVERAGE_SHADER){fp=a->coverage_fp[!!shadow_on][pixel_path&SHO_RASTER_OPAQUE];coverage_draws++;}
 if(coverage==SHO_COVERAGE_DISABLED)fragment_disabled_draws++;
 if((mode17&SHO17_LIGHT)&&r16_available&&shadow_on&&!zero&&a->light17_fp){fp=a->light17_fp;variant=a->light17_variant;}
 if(!zero&&light_probe22&&d->light&&d->target!=SG_SHADOW){fp=a->probe22_fp[consumer_probe24()-1];variant=a->probe22_variant[consumer_probe24()-1];}
 if(depth_only23){fp=a->depth_fp23;variant=a->pixel_variant[0][1];}
 normal=normal_key(variant);base=sho_program_base(normal);vertex_light=sho_program_vertex_light(normal);
 state=variant>=SHO_EXPERIMENT_SHADER_COUNT?material_cache[variant-SHO_EXPERIMENT_SHADER_COUNT].state:0;affine=!!(state&SHO_S_AFFINE);
 if(!fp)fatal("experiment fragment program not prepared",variant);
 uint64_t cpu0=(mode17&SHO17_PROFILE)?sceKernelGetProcessTimeWide():0;
 tracef("DRAW target=%08X variant=%u fp=%p vertices=%p n=%u light=%d experiment=%s",d->target,variant,fp,a->vertices,d->n,d->light,experiment_names[experiment]);
 tracef("DRAW RANGE first=%u count=%u zero_beam=%d",first,count,zero);
 prof22_draw(trace_draw,first,count,variant,d->light,zero);
 prof22_shader((uintptr_t)patcher,(uintptr_t)fp,2,variant);
 prof22_shader((uintptr_t)patcher,(uintptr_t)(affine?affine_vp[vertex_light]:vertex_light?light_vp:vp),1,affine?2+vertex_light:vertex_light);
 /* Bind live programs before changing their sampler/uniform state. */
 TRACE_VOID(sceGxmSetVertexProgram(ctx,affine?affine_vp[vertex_light]:vertex_light?light_vp:vp));TRACE_VOID(sceGxmSetFragmentProgram(ctx,fp));
 TRACE_VOID(sceGxmSetFrontFragmentProgramEnable(ctx,(depth_only23||coverage==SHO_COVERAGE_DISABLED)?SCE_GXM_FRAGMENT_PROGRAM_DISABLED:SCE_GXM_FRAGMENT_PROGRAM_ENABLED));TRACE_VOID(sceGxmSetBackFragmentProgramEnable(ctx,(depth_only23||coverage==SHO_COVERAGE_DISABLED)?SCE_GXM_FRAGMENT_PROGRAM_DISABLED:SCE_GXM_FRAGMENT_PROGRAM_ENABLED));
 if(mode17&SHO17_PROFILE)stage_program+=(sceKernelGetProcessTimeWide()-cpu0)/1000.;
 cpu0=(mode17&SHO17_PROFILE)?sceKernelGetProcessTimeWide():0;
 u[18][0]=u[18][1]=u[18][2]=1;
 if(specialized>=4&&d->target==SG_SHADOW)u[18][3]=65535;
 if((state&SHO_S_FIXED_ALPHA)||(specialized>=2&&a->fast_variant>=8&&sho_fixed_source(d)))for(int k=0;k<3;k++)u[18][k]=((d->fixa>>(k*8))&255)/255.f;
 int target_scale=d->target==SG_SHADOW?1:scale;
 float vw=d->w*target_scale,vh=d->h*target_scale;
 TRACE_VOID(sceGxmSetViewport(ctx,vw*0.5f,vw*0.5f,vh*0.5f,-vh*0.5f,0.5f,0.5f));
 u[0][0]=d->tex_enable;u[0][1]=d->tex_func;u[0][2]=d->tcc;u[0][3]=d->dbl;
 memcpy(u[1],d->env,12);u[1][3]=d->fog;memcpy(u[2],d->fogcolour,12);u[2][3]=d->light;
 u[3][0]=d->atest;u[3][1]=d->aref;u[3][2]=d->amask;u[3][3]=d->target==SG_SHADOW;
 u[4][0]=d->strength;u[4][1]=d->shadows&&shadow_on;u[4][2]=d->forward;u[4][3]=d->light_zs;
 u[5][0]=d->light_zc;u[5][1]=d->fog_end;u[5][2]=d->fog_range;
 for(int y=0;y<4;y++)for(int x=0;x<4;x++){u[6+y][x]=d->light_matrix[x*4+y];u[10+y][x]=d->eye_matrix[x*4+y];}
 u[14][0]=d->texscale[0];u[14][1]=d->texscale[1];for(int k=0;k<4;k++)u[15][k]=d->scissor[k];
 SceGxmTexture *tx=NULL;target *source=live_textures?get_target(d->texture_addr):NULL;
 /* Exact address aliases use current GPU storage. Reinterpreted/subrect views
  * remain captured texture snapshots and are counted, never silently claimed. */
 if(d->texture&&source&&source!=t&&source->begun&&d->texture_fmt==d->target_fmt){
  tx=&source->texture;u[17][0]=1.f/source->gw;u[17][1]=1.f/source->gh;u[17][2]=0;
 }else if(d->texture&&tw[d->texture]){tx=&textures[texture_storage][d->texture];u[17][0]=1.f/tw[d->texture];u[17][1]=1.f/th[d->texture];u[17][2]=0;if(!first&&d->texture_addr>=0x04000000&&d->texture_addr<0x04200000)frozen_views++;}
 if(!tx)tx=&white_texture;
 if((state&SHO_S_NO_FLIP)&&u[17][2]!=0)fatal("pixel no-flip contract violated",variant);
 if(trace_active)tracef("SAMPLER0 data=%p size=%ux%u",sceGxmTextureGetData(tx),sceGxmTextureGetWidth(tx),sceGxmTextureGetHeight(tx));
 TRACE_CHECK(sho_gxm_sampler_configure(tx,d->filter?SCE_GXM_TEXTURE_FILTER_LINEAR:SCE_GXM_TEXTURE_FILTER_POINT));
 u[16][0]=!d->wrap_s;u[16][1]=!d->wrap_t;
 TRACE_CHECK(sceGxmSetFragmentTexture(ctx,0,tx));target *shadow=get_target(SG_SHADOW);SceGxmTexture *shadow_tx=shadow&&shadow!=t?((mode17&SHO17_LIGHT)&&r16_available?&shadow->tex16:&shadow->texture):&white_texture;
 if(trace_active)tracef("SAMPLER1 data=%p size=%ux%u",sceGxmTextureGetData(shadow_tx),sceGxmTextureGetWidth(shadow_tx),sceGxmTextureGetHeight(shadow_tx));
 TRACE_CHECK(sceGxmSetFragmentTexture(ctx,1,shadow_tx));
 if(state&SHO_S_LIGHT_SCALED){u[19][0]=0.90f*d->strength;u[19][1]=0.88f*d->strength;u[19][2]=0.80f*d->strength;}
 if(state&SHO_S_LIGHT_TABLE){
  TRACE_CHECK(sceGxmSetFragmentTexture(ctx,2,&light_table_texture));
  u[19][0]=1.f/light_table_max_w;u[19][1]=(SHO_LIGHT_TABLE_SIZE-1.f)/SHO_LIGHT_TABLE_SIZE;u[19][2]=.5f/SHO_LIGHT_TABLE_SIZE;
 }
 if(clip){TRACE_VOID(sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,clip->x0,clip->y0,clip->x1-1,clip->y1-1));tile_draws++;}
 else if(specialized>=2&&a->tile_clip){TRACE_VOID(sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,a->bounds[0],a->bounds[1],a->bounds[2],a->bounds[3]));}
 else {TRACE_VOID(sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0));}
 void *buf=NULL;TRACE_CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));if(!buf)fatal("vertex uniform buffer NULL",-1);float viewport[4]={(float)d->guest_w,(float)d->guest_h,u[17][0],u[17][1]};TRACE_CHECK(sceGxmSetUniformDataF(buf,affine?affine_viewport[vertex_light]:vertex_light?light_viewport:vuniform,0,4,viewport));
 if(affine){float texprep[4]={d->texscale[0],d->texscale[1],a->affine_denominator,0};TRACE_CHECK(sceGxmSetUniformDataF(buf,affine_texprep[vertex_light],0,4,texprep));}
 if(vertex_light){float transforms[6][4];memcpy(transforms,u[6],4*4*sizeof(float));memcpy(transforms[4],u[12],2*4*sizeof(float));TRACE_CHECK(sceGxmSetUniformDataF(buf,affine?affine_transforms[vertex_light]:light_transforms,0,24,(float*)transforms));}
 unsigned uniform_count=state&(SHO_S_LIGHT_TABLE|SHO_S_LIGHT_SCALED)?80:base>=8||(state&SHO_S_COVERAGE)?76:72;
 buf=NULL;TRACE_CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));if(!buf)fatal("fragment uniform buffer NULL",-1);
 if(trace_active)tracef("UNIFORM data=%p resource=%u size=%u count=%u",buf,sceGxmProgramParameterGetResourceIndex(funiform[variant]),sceGxmProgramGetDefaultUniformBufferSize(fs[variant]),uniform_count);
 TRACE_CHECK(sceGxmSetUniformDataF(buf,funiform[variant],0,uniform_count,(float*)u));
 if(mode17&SHO17_PROFILE)stage_resources+=(sceKernelGetProcessTimeWide()-cpu0)/1000.;
 cpu0=(mode17&SHO17_PROFILE)?sceKernelGetProcessTimeWide():0;
 int color_equal23=!depth_only23&&(light_probe22==6||light_probe22==7)&&prepass_count23&&trace_draw>=prepass_first23&&trace_draw<=prepass_end23;
 TRACE_VOID(sceGxmSetFrontDepthFunc(ctx,color_equal23?SCE_GXM_DEPTH_FUNC_EQUAL:d->z_test?depth_funcs[d->z_func&7]:SCE_GXM_DEPTH_FUNC_ALWAYS));TRACE_VOID(sceGxmSetBackDepthFunc(ctx,color_equal23?SCE_GXM_DEPTH_FUNC_EQUAL:d->z_test?depth_funcs[d->z_func&7]:SCE_GXM_DEPTH_FUNC_ALWAYS));
 TRACE_VOID(sceGxmSetFrontDepthWriteEnable(ctx,(d->z_write&&!color_equal23)?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED));TRACE_VOID(sceGxmSetBackDepthWriteEnable(ctx,(d->z_write&&!color_equal23)?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED));
 SceGxmStencilFunc st=d->stencil?stencil_funcs[d->stencil_func&7]:SCE_GXM_STENCIL_FUNC_ALWAYS;
 SceGxmStencilOp sf=d->stencil?stencil_ops[d->op_fail%6]:SCE_GXM_STENCIL_OP_KEEP,zf=d->stencil?stencil_ops[d->op_zfail%6]:SCE_GXM_STENCIL_OP_KEEP,zp=d->stencil?stencil_ops[d->op_pass%6]:SCE_GXM_STENCIL_OP_KEEP;
 TRACE_VOID(sceGxmSetFrontStencilFunc(ctx,st,sf,zf,zp,d->stencil_mask,255));TRACE_VOID(sceGxmSetBackStencilFunc(ctx,st,sf,zf,zp,d->stencil_mask,255));TRACE_VOID(sceGxmSetFrontStencilRef(ctx,d->stencil_ref));TRACE_VOID(sceGxmSetBackStencilRef(ctx,d->stencil_ref));
 if(mode17&SHO17_PROFILE)stage_state+=(sceKernelGetProcessTimeWide()-cpu0)/1000.;
 cpu0=(mode17&SHO17_PROFILE)?sceKernelGetProcessTimeWide():0;
 TRACE_CHECK(sceGxmSetVertexStream(ctx,0,(specialized==12?a->compact_vertices:a->vertices)+first*13));TRACE_CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,count));if(mode17&SHO17_PROFILE)stage_draw+=(sceKernelGetProcessTimeWide()-cpu0)/1000.;issued_draws++;submitted_vertices+=count;if(zero)zero_beam_vertices+=count;
}
static void issue(draw *a,target *t,int live_textures){
 unsigned count=specialized==12?a->compact_n:a->d.n;
 if(specialized==12)rejected_vertices+=a->d.n-count;
 sho_light_regions *plan=specialized==12?&a->compact_regions:&a->regions;
 if(specialized>=9&&plan->count){
  for(unsigned i=0;i<plan->count;i++){
   sho_light_span *span=&plan->spans[i];
   issue_range(a,t,live_textures,span->first,span->count,(int)span->zero_beam,NULL);
  }
 }else if(count)issue_range(a,t,live_textures,0,count,0,NULL);
}
typedef struct {double submit,wait,total;unsigned passes,draws,selected,skipped;} sample;
static void validate_live_ds17(target *t,unsigned ordinal){
 const sho_pass *p=&pass_plans[!!shadow_on].passes[ordinal-1];
 if(!p->store_ds)return; /* No later GPU consumer: terminal backing bytes are dead. */
 sceGxmFinish(ctx);unsigned n=t->ds_bytes*5,changed=0,depth_changed=0,stencil_changed=0;uint64_t hash=UINT64_C(14695981039346656037);
 if(suite_round==0){ds_ref17[ordinal-1]=malloc(n);if(!ds_ref17[ordinal-1])fatal("live DS reference allocation",-1);memcpy(ds_ref17[ordinal-1],t->depth,t->ds_bytes*4);memcpy(ds_ref17[ordinal-1]+t->ds_bytes*4,t->stencil,t->ds_bytes);}
 unsigned char *ref=ds_ref17[ordinal-1];if(!ref)fatal("live DS reference missing",ordinal);
 for(unsigned j=0;j<n;j++){
  unsigned char v=j<t->ds_bytes*4?((unsigned char*)t->depth)[j]:((unsigned char*)t->stencil)[j-t->ds_bytes*4];
  if(v!=ref[j]){changed++;if(j<t->ds_bytes*4)depth_changed++;else stencil_changed++;}hash=(hash^v)*UINT64_C(1099511628211);
 }
 fprintf(state_csv,"%d,%s,%d,%u,%08X,live_ds_pass%u,%u,%u,%u,%d,%016llX\n",suite_id,names[scene],suite_round,mode17,t->addr,ordinal,n,changed,changed?255:0,!changed,(unsigned long long)hash);
 fprintf(log_file,"LIVE DS CHECK scene=%s pass=%u mode=%u depth_bytes_changed=%u stencil_bytes_changed=%u initialized_probe=1\n",names[scene],ordinal,mode17,depth_changed,stencil_changed);fflush(log_file);
}
static void end_pass(target *t,int profile,uint64_t start,unsigned count,unsigned selected,unsigned skipped,unsigned ordinal){
 TRACE_CHECK(sceGxmEndScene(ctx,NULL,NULL));
 prof22_end_pass();
 if(validate_pass17)validate_live_ds17(t,ordinal);
 if(trace_active)drain_trace();
 if(profile){uint64_t submitted=sceKernelGetProcessTimeWide();sceGxmFinish(ctx);uint64_t end=sceKernelGetProcessTimeWide();
  fprintf(log_file,"PASS SERIALIZED scene=%s scale=%d specialized=%d group=%s experiment=%s target=%08X w=%u h=%u draws=%u selected=%u skipped=%u submit_ms=%.4f wait_ms=%.4f total_ms=%.4f gpu_mhz=%d\n",names[scene],scale,specialized,group_names[experiment_group],experiment_names[experiment],t->addr,t->w,t->h,count,selected,skipped,(submitted-start)/1000.,(end-submitted)/1000.,(end-start)/1000.,scePowerGetGpuClockFrequency());fflush(log_file);
  fprintf(pass_csv,"%s,%d,%d,%d,%s,%s,%u,%08X,%u,%u,%u,%u,%u,%.4f,%.4f,%.4f,%d,%d,%d,%s,%d,%d,%d,%d,%u,%u,%u\n",names[scene],scale,shadow_on,specialized,group_names[experiment_group],experiment_names[experiment],ordinal,t->addr,t->w,t->h,count,selected,skipped,(submitted-start)/1000.,(end-submitted)/1000.,(end-start)/1000.,scePowerGetGpuClockFrequency(),suite_round,scePowerGetGpuXbarClockFrequency(),preset_names[preset],scePowerGetArmClockFrequency(),scePowerGetBusClockFrequency(),current_discard_ds,suite_id,texture_storage,pixel_path,light_probe22);fflush(pass_csv);
 }
}
static sample render_frame(int profile){
 mark_progress("FRAME BEGIN");
 prof22_frame(live_frame,light_probe_names22[light_probe22]);
 trace_active=!profile&&!!(probe_mask&(1u<<specialized));
 if(trace_active){fprintf(log_file,"PROBE BEGIN scene=%s scale=%d mode=%d shadow=%d group=%s experiment=%s storage=%u path=%u\n",names[scene],scale,specialized,shadow_on,group_names[experiment_group],experiment_names[experiment],texture_storage,pixel_path);fflush(log_file);tracef("FRAME BEGIN scene=%s scale=%d mode=%d shadow=%d group=%s experiment=%s",names[scene],scale,specialized,shadow_on,group_names[experiment_group],experiment_names[experiment]);}
 sample result={0};stage_program=stage_resources=stage_state=stage_draw=0;opaque_draws=coverage_draws=fragment_disabled_draws=0;frozen_views=disabled_passes=issued_draws=zero_beam_vertices=submitted_vertices=rejected_vertices=split_spans=tile_draws=0;for(unsigned i=0;i<nt;i++)targets[i].begun=0;
 uint64_t start=sceKernelGetProcessTimeWide(),pass_start=start;target *current=NULL;unsigned pass_draws=0,pass_selected=0,pass_skipped=0;
 for(unsigned i=0;i<nd;i++){trace_draw=i;draw *a=&draws[i];if(a->clear){tracef("CLEAR RECORD");if(current){end_pass(current,profile,pass_start,pass_draws,pass_selected,pass_skipped,result.passes);current=NULL;}target *s=get_target(SG_SHADOW);if(s)s->begun=0;continue;}
  if(a->d.target==SG_SHADOW&&!shadow_on)continue;
  target *t=get_target(a->d.target);if(t!=current){if(current)end_pass(current,profile,pass_start,pass_draws,pass_selected,pass_skipped,result.passes);pass_start=sceKernelGetProcessTimeWide();pass_draws=pass_selected=pass_skipped=0;begin_target(t);current=t;result.passes++;}
  if(selected_draw(i)){result.selected++;pass_selected++;if(experiment==SHO_PROBE_SKIP){result.skipped++;pass_skipped++;tracef("DIAGNOSTIC SKIP");continue;}}
  if((light_probe22==6||light_probe22==7)&&prepass_count23&&i==prepass_first23){
   depth_only23=1;
   for(unsigned j=prepass_first23;j<=prepass_end23;j++){
    trace_draw=j;draw *z=&draws[j];issue_range(z,t,1,0,z->d.n,0,NULL);result.draws++;pass_draws++;
   }
   depth_only23=0;trace_draw=i;
  }
  issue(a,t,1);result.draws++;pass_draws++;
 }
 if(current)end_pass(current,profile,pass_start,pass_draws,pass_selected,pass_skipped,result.passes);
 uint64_t submitted=sceKernelGetProcessTimeWide();TRACE_VOID(sceGxmFinish(ctx));uint64_t end=sceKernelGetProcessTimeWide();
 if(trace_active){tracef("FRAME COMPLETE");drain_trace();fprintf(log_file,"PROBE COMPLETE scene=%s scale=%d mode=%d shadow=%d\n",names[scene],scale,specialized,shadow_on);fflush(log_file);probe_mask&=~(1u<<specialized);trace_active=0;}
 mark_progress("FRAME COMPLETE");
 result.submit=(submitted-start)/1000.;result.wait=(end-submitted)/1000.;result.total=(end-start)/1000.;
 if((mode17&SHO17_PROFILE)&&live_frame)fprintf(cpu_csv,"%s,%u,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%u\n",names[scene],mode17,live_frame,stage_program,stage_resources,stage_state,stage_draw,result.submit-stage_program-stage_resources-stage_state-stage_draw,result.wait,result.total,suite_id,suite_round,light_probe22);
 return result;
}
static void show_frame(const char *status,sample s){
 mark_progress("BEFORE preview GPU transfer");
 /* Preview copy outside benchmark: diagnostic display, no fake render FPS. */
 target *t=get_target(0x0404C000);if(t){CHECK(sceGxmTransferCopy(480*scale,272*scale,0,0,SCE_GXM_TRANSFER_COLORKEY_NONE,SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,t->pixels,0,0,((t->w+7)&~7)*4,SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,display_mem,0,0,4096,NULL,0,NULL));CHECK(sceGxmTransferFinish());}
 mark_progress("AFTER preview GPU transfer");char row[120];snprintf(row,sizeof row,"%s  X%d  SHADOW %d",names[scene],scale,shadow_on);for(char *p=row;*p;p++)if(*p>='a'&&*p<='z')*p-=32;
 /* Black strip makes the text readable, preserving the scene below it. */
 for(int y=0;y<110;y++)for(int x=0;x<960;x++)display_mem[y*1024+x]=0xFF101010;
 text(12,8,row);snprintf(row,sizeof row,"REPLAY FPS %u  FRAME %u US  SUBMIT %u US  WAIT %u US",s.total>0?(unsigned)(1000/s.total):0,(unsigned)(s.total*1000),(unsigned)(s.submit*1000),(unsigned)(s.wait*1000));text(12,24,row);
 text(12,40,status);text(12,56,"DPAD SCENE  TRIANGLE X1 X2  R SHADOW  CROSS BENCH");text(12,72,"SQUARE 8 R16 SERIES SELECT MODE L CURRENT PROFILE");snprintf(row,sizeof row,"MODE %d PATH %u %s CPU %d GPU %d BUS %d XBAR %d",specialized,mode17,"HIGH",scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuXbarClockFrequency());for(char *p=row;*p;p++)if(*p>='a'&&*p<='z')*p-=32;text(12,88,row);display_cpu();
}
static void screenshot_named(const char *suffix);
static void screenshot(void);
static unsigned char *ref17[MAX_TARGET];
static unsigned ref17_bytes[MAX_TARGET];
static void clear_refs17(void){for(unsigned i=0;i<MAX_TARGET;i++){free(ref17[i]);ref17[i]=NULL;ref17_bytes[i]=0;}for(unsigned i=0;i<SHO_PLAN_MAX;i++){free(ds_ref17[i]);ds_ref17[i]=NULL;}}
static void validate17(void){
 for(unsigned i=0;i<nt;i++){
  target *t=&targets[i];unsigned stride=(t->w+7)&~7;
  int shadow=t->addr==SG_SHADOW;
  unsigned bytes=stride*t->h*(shadow?2:4);
  unsigned char *canonical=malloc(bytes);if(!canonical)fatal("validation allocation",-1);
  if(!shadow)memcpy(canonical,t->pixels,bytes);
  else for(unsigned j=0;j<stride*t->h;j++){
   unsigned short q;if((mode17&SHO17_LIGHT)&&r16_available)memcpy(&q,(unsigned char*)t->r16+j*2,2);
   else {unsigned char *v=(unsigned char*)t->pixels+j*4;q=(unsigned short)((v[0]<<8)|v[1]);}
   memcpy(canonical+j*2,&q,2);
  }
  if(suite_round==0){ref17[i]=malloc(bytes);if(!ref17[i])fatal("reference allocation",-1);memcpy(ref17[i],canonical,bytes);ref17_bytes[i]=bytes;}
  if(!ref17[i]||ref17_bytes[i]!=bytes)fatal("reference layout",i);
  unsigned changed=0,maxdiff=0;uint64_t hash=UINT64_C(14695981039346656037);
  for(unsigned j=0;j<bytes;j++)hash=(hash^canonical[j])*UINT64_C(1099511628211);
  if(shadow)for(unsigned j=0;j<bytes;j+=2){unsigned short x,y;memcpy(&x,canonical+j,2);memcpy(&y,ref17[i]+j,2);unsigned d=(unsigned)abs((int)x-(int)y);changed+=d!=0;if(d>maxdiff)maxdiff=d;}
  else for(unsigned j=0;j<bytes;j++){unsigned d=(unsigned)abs((int)canonical[j]-(int)ref17[i][j]);changed+=d!=0;if(d>maxdiff)maxdiff=d;}
  fprintf(state_csv,"%d,%s,%d,%u,%08X,%s,%u,%u,%u,%d,%016llX\n",suite_id,names[scene],suite_round,mode17,t->addr,shadow?"shadow_u16":"rgba",bytes,changed,maxdiff,!changed,(unsigned long long)hash);
  fprintf(log_file,"VALIDATE17 target=%08X kind=%s mode=%u changed=%u maxdiff=%u exact=%d terminal_ds=NOT_CPU_CONSUMED\n",t->addr,shadow?"shadow_u16":"rgba",mode17,changed,maxdiff,!changed);free(canonical);
 }
 fflush(state_csv);fflush(log_file);
}
static void r16_scenecheck24(void){
 if(!r16_available){fprintf(log_file,"R16 SCENE24 skipped=1 reason=store_sample_gate_failed outside_fps=1\n");fflush(log_file);return;}
 unsigned saved_mode=mode17,saved_probe=light_probe22,errors=0;
 mode17=3;light_probe22=4;reset_experiment_targets();probe_mask=0;live_frame=0;
 loading_status("R16 CHECK REAL ROOM ALL TARGETS BEFORE FPS");
 for(unsigned i=0;i<nt;i++){memset(targets[i].depth,0,targets[i].ds_bytes*4);memset(targets[i].stencil,0,targets[i].ds_bytes);}
 render_frame(0); /* Same initialized seed as the round-zero control probe. */
 for(unsigned i=0;i<nt;i++){
  target *t=&targets[i];unsigned pixels=((t->w+7)&~7)*t->h,changed=0;
  if(!ref17[i])fatal("R16 scene reference missing",i);
  if(t->addr==SG_SHADOW){
   FILE *a=fopen(ROOT"/r16-24-scene-control.u16","wb"),*b=fopen(ROOT"/r16-24-scene-candidate.u16","wb");if(!a||!b)fatal("R16 scene codes open",-1);
   if(fwrite(ref17[i],2,pixels,a)!=pixels||fwrite(t->r16,2,pixels,b)!=pixels)fatal("R16 scene codes write",-1);
   int ca=fclose(a),cb=fclose(b);if(ca||cb)fatal("R16 scene codes close",-1);
   for(unsigned j=0;j<pixels;j++){uint16_t x,y;memcpy(&x,ref17[i]+j*2,2);memcpy(&y,(unsigned char*)t->r16+j*2,2);
    if(x!=y){if(changed<16)fprintf(log_file,"R16 SCENE MISMATCH24 pixel=%u expected=%u got=%u\n",j,x,y);changed++;}
   }
  }else for(unsigned j=0;j<pixels*4;j++)changed+=ref17[i][j]!=((unsigned char*)t->pixels)[j];
  fprintf(log_file,"R16 SCENE TARGET24 suite_id=%d target=%08X kind=%s changed=%u exact=%d\n",suite_id,t->addr,t->addr==SG_SHADOW?"shadow_u16":"rgba",changed,!changed);errors+=changed;
 }
 fprintf(log_file,"R16 SCENE24 suite_id=%d targets=%u changed=%u exact=%d outside_fps=1\n",suite_id,nt,errors,!errors);fflush(log_file);
 if(errors){r16_available=0;fprintf(log_file,"R16 SCENE24 disabled=1 producers_and_consumers=control\n");fflush(log_file);}
 mode17=saved_mode;light_probe22=saved_probe;
}
static int benchmark(void){
 if(!clocks_equal(read_clocks(),expected_clocks)){fprintf(log_file,"BENCH17 CLOCK MISMATCH\n");return 0;}
 reset_experiment_targets();probe_mask=0;live_frame=0;
 sho22_work calibration[2]={{0}};sample warm={0};
 if(mode17&SHO17_PROFILE)prof22_query(log_file);
 for(unsigned k=0;k<SHO17_WARMUP;k++){
  warm=render_frame(0);if(mode17&SHO17_PROFILE)calibration[k]=prof22_checkpoint();
 }
 sho22_seed seed=sho22_calibrate(calibration[0],calibration[1],warm.passes,sceKernelGetProcessId());
 fprintf(log_file,"PROFILE22 calibration first_valid=%d first_scene=%u last_valid=%d last_scene=%u expected_delta=%u accepted=%d\n",calibration[0].valid,calibration[0].scene,calibration[1].valid,calibration[1].scene,warm.passes,seed.valid);
 int hardware=(mode17&SHO17_PROFILE)?prof17_start(log_file,seed):0;
 int observer_used23=hardware; /* Cost remains even if the sampler gets no data. */
 sample samples[SHO17_SAMPLES];int complete=1;
 for(unsigned k=0;k<SHO17_SAMPLES;k++){
  SceCtrlData pad;sceCtrlPeekBufferPositive(0,&pad,1);
  if(pad.buttons&SCE_CTRL_CIRCLE||!clocks_equal(read_clocks(),expected_clocks)){complete=0;break;}
  live_frame=(int)k+1;samples[k]=render_frame(0);
 }
 live_frame=0;
 char path[192];snprintf(path,sizeof path,ROOT"/signals23-%s-suite%d-round%d-mode%u-probe%u.csv",names[scene],suite_id,suite_round,mode17,light_probe22);
 prof17_end(log_file,path);
 if(hardware&&!prof17_successes)hardware=0;
 if((mode17&SHO17_PROFILE)&&!hardware)ui_status="CPU PROFILE ONLY NO SGX SAMPLES";
 if(!complete){fprintf(log_file,"BENCH17 CANCELLED scene=%s mode=%u\n",names[scene],mode17);fflush(log_file);return 0;}
 double sum=0;
 for(unsigned k=0;k<SHO17_SAMPLES;k++){
  sample a=samples[k];sum+=a.total;
  fprintf(csv,"%d,%s,%d,%u,%d,%u,%.6f,%.6f,%.6f,%d,%d,%d,%d,%d,%u,%d,%d\n",suite_id,names[scene],suite_round,mode17,hardware,k,a.submit,a.wait,a.total,expected_clocks.arm,expected_clocks.gpu,expected_clocks.bus,expected_clocks.xbar,((mode17&SHO17_LIGHT)&&r16_available&&shadow_on&&get_target(SG_SHADOW)!=NULL),light_probe22,observer_used23,((light_probe22==6||light_probe22==7)&&prepass_count23>0));
 }
 fprintf(log_file,"BENCH17 scene=%s round=%d mode=%u samples=%u mean_ms=%.6f completed_fps=%.3f hardware_signals=%d lighting_probe=%u\n",names[scene],suite_round,mode17,SHO17_SAMPLES,sum/SHO17_SAMPLES,SHO17_SAMPLES*1000./sum,hardware,light_probe22);fflush(log_file);fflush(csv);fflush(cpu_csv);
 if(suite_round>=0){
  /* Previous measured terminal stores intentionally differ. Compare a separate
   * probe from identical RAM seed; timing above remains untouched. */
  reset_experiment_targets();
  for(unsigned i=0;i<nt;i++){memset(targets[i].depth,0,targets[i].ds_bytes*4);memset(targets[i].stencil,0,targets[i].ds_bytes);}
  validate_pass17=1;render_frame(0);validate_pass17=0;validate17();
 }
 screenshot();
 return 1;
}
static void screenshot_named(const char *suffix){
 char path[192];snprintf(path,sizeof path,ROOT"/%s-x%d-shadow%d-specialized%d-%s-%s%s.ppm",names[scene],scale,shadow_on,specialized,group_names[experiment_group],experiment_names[experiment],suffix);FILE *f=fopen(path,"wb");if(!f){fprintf(log_file,"SCREENSHOT OPEN FAILED %s\n",path);fflush(log_file);return;}
 target *t=get_target(0x0404C000);int ok=t!=NULL;if(t){unsigned w=480*scale,h=272*scale,stride=(t->w+7)&~7;unsigned char *row=malloc(w*3);if(!row)fatal("screenshot row allocation",-1);fprintf(f,"P6\n%u %u\n255\n",w,h);
  for(unsigned y=0;y<h;y++){for(unsigned x=0;x<w;x++)memcpy(row+x*3,(unsigned char*)t->pixels+4*(y*stride+x),3);if(fwrite(row,3,w,f)!=w){ok=0;break;}}free(row);if(ferror(f))ok=0;}
 if(fclose(f))ok=0;
 fprintf(log_file,"SCREENSHOT %s %s\n",ok?"OK":"FAILED",path);fflush(log_file);
}
static void screenshot(void){
 char suffix[112]="";
 snprintf(suffix,sizeof suffix,"-mode%u-%s-arm%d-gpu%d-bus%d-xbar%d",mode17,preset_names[preset],scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuXbarClockFrequency());
 if(suite_round>=0)snprintf(suffix,sizeof suffix,"-v24-mode%u-%s-suite%d-gpu%d-round%d-probe%u",mode17,preset_names[preset],suite_id,scePowerGetGpuClockFrequency(),suite_round,light_probe22);
 screenshot_named(suffix);
 /* Compare the fog intermediate independently of final compositing.
  * Capture the first round of each pixel path, outside sampling. */
 if(scene==0&&scale==2&&preset==1&&scePowerGetGpuClockFrequency()==222&&suite_round>=0&&suite_round<4){
  target *t=get_target(0x04170000);if(t){
   char path[192];snprintf(path,sizeof path,ROOT"/truck-intermediate-mode%d%s.ppm",specialized,suffix);
   FILE *f=fopen(path,"wb");if(!f)fatal("intermediate screenshot open",-1);
   unsigned stride=(t->w+7)&~7;fprintf(f,"P6\n%u %u\n255\n",t->w,t->h);
   unsigned char *row=malloc(t->w*3);if(!row)fatal("intermediate screenshot row",-1);
   for(unsigned y=0;y<t->h;y++){
    for(unsigned x=0;x<t->w;x++)memcpy(row+x*3,(unsigned char*)t->pixels+(y*stride+x)*4,3);
    if(fwrite(row,3,t->w,f)!=t->w)fatal("intermediate screenshot write",-1);
   }free(row);
   if(fclose(f))fatal("intermediate screenshot close",-1);
   fprintf(log_file,"INTERMEDIATE SCREENSHOT %s outside_samples=1\n",path);fflush(log_file);
  }
 }
}
static clocks platform_get_clocks(void *context){(void)context;return read_clocks();}
static int platform_set_clock(void *context,int domain,int mhz){
 (void)context;
 switch(domain){case SHO_CLOCK_ARM:return scePowerSetArmClockFrequency(mhz);case SHO_CLOCK_GPU:return scePowerSetGpuClockFrequency(mhz);case SHO_CLOCK_BUS:return scePowerSetBusClockFrequency(mhz);case SHO_CLOCK_XBAR:return scePowerSetGpuXbarClockFrequency(mhz);default:return -1;}
}
static int apply_clocks(clocks c,int allow_cpu_fallback){
 sceGxmFinish(ctx);
 sho_clock_result r=sho_request_clocks((sho_clock_api){platform_set_clock,platform_get_clocks,NULL},c,allow_cpu_fallback);
 if(r.fallback)fprintf(log_file,"CPU500 UNAVAILABLE rc=%08X; using CPU444\n",(unsigned)r.cpu500_rc);
 c=r.requested;clocks a=r.actual;expected_clocks=c;
 fprintf(log_file,"CLOCK PROFILE preset=%s requested=%d/%d/%d/%d actual=%d/%d/%d/%d rc_arm=%08X rc_gpu=%08X rc_bus=%08X rc_xbar=%08X accepted=%d\n",preset_names[preset],c.arm,c.gpu,c.bus,c.xbar,a.arm,a.gpu,a.bus,a.xbar,(unsigned)r.rc[0],(unsigned)r.rc[1],(unsigned)r.rc[2],(unsigned)r.rc[3],r.ok);fflush(log_file);
 ui_status=r.ok?"CLOCK PROFILE APPLIED":"CLOCK PROFILE REJECTED SEE BOOT LOG";
 return r.ok;
}
static int apply_preset(void){return apply_clocks((clocks){444,222,222,166},0);}
static int run_suite(void){
 int saved_scene=scene,saved_scale=scale,saved_shadow=shadow_on;unsigned saved_mode=mode17;unsigned series=0;int complete=0;suite_id++;
 if(!apply_preset())return 0;
 experiment=SHO_PROBE_NORMAL;experiment_group=SHO_GROUP_PRIMARY;texture_storage=1;pixel_path=0;light_probe22=0;
 /* Palindromic order exposes drift. No clock sweeps or observer cost in FPS. */
 static const unsigned probes[]={0,4,6,7,7,6,4,0};
 int reload=scene!=2||scale!=2;scene=2;scale=2;shadow_on=1;mode17=1;
 if(reload)load_scene();
 clear_refs17();
 for(suite_round=0;suite_round<8;suite_round++){
  light_probe22=probes[suite_round];mode17=(light_probe22==4||light_probe22==7)?3:1;
  char msg[96];snprintf(msg,sizeof msg,"TEST %u OF 8 %s %s",series+1,
   light_probe22==7?"R16 PLUS PREPASS":light_probe22==6?"DEPTH PREPASS":light_probe22==4?"R16":"CONTROL",
   (mode17&SHO17_LIGHT)&&!r16_available?"FALLBACK":"");loading_status(msg);
  if(!benchmark())goto restore;
  series++;
  if(suite_round==0)r16_scenecheck24();
 }
 complete=1;fprintf(log_file,"SUITE24 COMPLETE series=8 frames=96 high_only=1 r16_allowed=%d observer_profiles=0 suite_id=%d\n",r16_available,suite_id);fflush(log_file);
restore:
 int resident_scene=scene,resident_scale=scale;clear_refs17();suite_round=-1;mode17=saved_mode;light_probe22=0;scene=saved_scene;scale=saved_scale;shadow_on=saved_shadow;
 if(scene!=resident_scene||scale!=resident_scale)load_scene();
 ui_status=complete?"TEST COMPLETE CIRCLE EXIT":"TEST CANCELLED SEE BOOT LOG";
 fprintf(log_file,"SUITE24 RESTORED completed=%d series=%u mode=%u lighting_probe=0\n",complete,series,mode17);fflush(log_file);return complete;
}
int main(void){
 sceIoMkdir(ROOT,0777);log_file=fopen(ROOT"/boot.log","w");if(!log_file)return 1;csv=fopen(ROOT"/frames.csv","w");if(!csv)fatal("open frames.csv",-1);
 trace_file=fopen(ROOT"/trace.log","w");if(!trace_file)fatal("open trace.log",-1);setvbuf(trace_file,NULL,_IOFBF,64*1024);fflush(csv);
 fprintf(log_file,"SHO GXM capture host v1.24 exact-r16-byte-store. NOT FULL GAME.\n");fflush(log_file);
 pass_csv=fopen(ROOT"/passes.csv","w");if(!pass_csv)fatal("open passes.csv",-1);setvbuf(pass_csv,NULL,_IOFBF,64*1024);
 fprintf(pass_csv,"scene,scale,shadow,mode,group,experiment,pass,target,width,height,draws,selected,skipped,submit_ms,finish_wait_ms,completed_ms,gpu_mhz,round,xbar_mhz,preset,arm_mhz,bus_mhz,discard_ds,suite_id,texture_storage,pixel_path,lighting_probe\n");fflush(pass_csv);
 draw_csv=fopen(ROOT"/draws.csv","w");if(!draw_csv)fatal("open draws.csv",-1);setvbuf(draw_csv,NULL,_IOFBF,64*1024);
 fprintf(draw_csv,"scene,scale,shadow,mode,draw,target,vertices,variant,texture,light,alpha_func,blend,begin_ms,submit_ms,end_ms,finish_wait_ms,isolated_ms,gpu_mhz,texture_storage,pixel_path\n");fflush(draw_csv);
 mark_progress("STARTUP");observer_id=sceKernelCreateThread("sho_progress",observe_progress,0x10000100,64*1024,0,0,NULL);if(observer_id<0)fatal("create progress observer",observer_id);CHECK(sceKernelStartThread(observer_id,0,NULL));
 fprintf(log_file,"CLOCK arm=%d bus=%d gpu=%d xbar=%d MHz (unchanged)\n",scePowerGetArmClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetGpuXbarClockFrequency());fflush(log_file);
 fprintf(csv,"suite_id,scene,round,mode,hardware_signals,frame,submit_ms,finish_wait_ms,completed_ms,arm_mhz,gpu_mhz,bus_mhz,xbar_mhz,r16_active,lighting_probe,observer_active,prepass_active\n");
 fflush(csv);
 validation_csv=fopen(ROOT"/validation.csv","w");if(!validation_csv)fatal("open validation.csv",-1);
 fprintf(validation_csv,"scene,scale,shadow,mode,round,gpu_mhz,pixels,changed_pixels,max_channel_difference,mae,exact,preset,arm_mhz,bus_mhz,xbar_mhz,suite_id,texture_storage,pixel_path\n");fflush(validation_csv);
 state_csv=fopen(ROOT"/state-validation.csv","w");if(!state_csv)fatal("open state-validation.csv",-1);
 fprintf(state_csv,"suite_id,scene,round,mode,target,kind,bytes,changed,maxdiff,exact,fnv64\n");fflush(state_csv);
 graph_csv=fopen(ROOT"/resource-graph17.csv","w");cpu_csv=fopen(ROOT"/cpu-stages17.csv","w");if(!graph_csv||!cpu_csv)fatal("open17 diagnostics",-1);
 fprintf(graph_csv,"scene,pass,target,first,end,color_version,color_consumers,reads_ds,discard_ds,load_ds,store_ds,ds_backing_bytes\n");
 fprintf(cpu_csv,"scene,mode,frame,program_bind_ms,resource_uniform_ms,depth_stencil_state_ms,draw_submission_ms,other_submit_ms,finish_wait_ms,completed_ms,suite_id,round,lighting_probe\n");
 sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);CHECK(prof22_observer_init());init_gxm();initial_clocks=read_clocks();preset=1;clock_step=1;if(!apply_preset())fatal("High clocks unavailable",-1);load_scene();uint32_t old=0;int first_frame=1;
 for(;;){SceCtrlData pad;CHECK(sceCtrlPeekBufferPositive(0,&pad,1));uint32_t pressed=pad.buttons&~old;old=pad.buttons;
  if(pressed&SCE_CTRL_CIRCLE)break;
  if(pressed&(SCE_CTRL_LEFT|SCE_CTRL_RIGHT)){scene=(scene+(pressed&SCE_CTRL_RIGHT?1:2))%3;load_scene();}
  if(pressed&SCE_CTRL_TRIANGLE){scale=3-scale;load_scene();}
  if(pressed&SCE_CTRL_RTRIGGER)shadow_on=!shadow_on;
  if(pressed&SCE_CTRL_SELECT){sceGxmFinish(ctx);mode17=mode17==0?1:mode17==1?5:0;probe_mask|=1u<<specialized;ui_status=sho17_names[mode17];}
  
  
  if(pressed&SCE_CTRL_LTRIGGER){unsigned saved=mode17;mode17|=SHO17_PROFILE;benchmark();mode17=saved;}
  if(pressed&SCE_CTRL_CROSS)benchmark();
  if(pressed&SCE_CTRL_SQUARE)run_suite();
  sample s=render_frame(0);if(first_frame||(pressed&(SCE_CTRL_START|SCE_CTRL_LEFT|SCE_CTRL_RIGHT|SCE_CTRL_TRIANGLE|SCE_CTRL_RTRIGGER|SCE_CTRL_SELECT)))screenshot();
  if(first_frame){clocks actual=read_clocks();fprintf(log_file,"CLOCK AFTER FRAME arm=%d gpu=%d xbar=%d MHz\n",actual.arm,actual.gpu,actual.xbar);fflush(log_file);first_frame=0;}
  show_frame(ui_status,s);
 }
 sceGxmFinish(ctx);psp2GpuProfGxmSetObserver(NULL,NULL);sceKernelDeleteMutex(prof22_mutex);if(initial_clocks.arm>0)apply_clocks(initial_clocks,0);mark_progress("EXIT");atomic_store_explicit(&observer_stop,1,memory_order_release);CHECK(sceKernelWaitThreadEnd(observer_id,NULL,NULL));CHECK(sceKernelDeleteThread(observer_id));fprintf(log_file,"EXIT OK\n");fclose(graph_csv);fclose(cpu_csv);fclose(state_csv);fclose(validation_csv);fclose(pass_csv);fclose(draw_csv);fclose(csv);fclose(trace_file);fclose(log_file);sceKernelExitProcess(0);return 0;
}
