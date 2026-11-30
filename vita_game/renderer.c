/* First live ARM GE adapter. The capture host remains an independent app.
   Private inclusion shares its validated GXM allocation/compiler/blend ABI;
   --gc-sections removes the unreachable replay suites and capture loader. */
#define main sho_capture_host_unused_main
#define SHO_MATERIAL_CAPACITY 1024
#include "gpu_allocation_diagnostics.h"
#include "gxm_core.inc"
#include "gpu_allocation_diagnostics.inc"
#undef main
#include <psprecomp/hle.h>
#include <psprecomp/render.h>
#include "lighting_plan.h"
#include "game.h"
#include "thread183.h"
#include "profiler.h"
#include "primitives.h"
#include "watch.h"
#include "framebuffer.h"
#include "resident.h"
#include "overlap64.h"
#include "viewport.h"
#include "row_proof.h"
#include "live_pipeline.h"
#include "model_math.h"
#include "frame_record.h"   /* Claude 210: one-frame draw record (diagnostic) */
static int frame_record_state;static unsigned long long frame_record_n;   /* -1 armed, 1 recording, 2 done */
static void frame_record_model(const char*,int,const psp_model_vertex*,int,const psp_xform_state*);
#include "model_proof65.h"
#include "model_proof88.h"
#include "local85.h"
#include "model_light.h"
#include "weighted109.h"
#include "texture_versions110.h"
#include "mixed_stream.h"
#include "early_clip.h"
#include "wall44.h"
#include "xfer_discard71.h"
#include "asset93.h"
#include "resident_batch95.h"
#include "homogeneous96.h"
#include "cull_quad97.h"
#include "indexed99.h"
#include "geometry129.h"
#include "texfoot116.h"
#include "early101.h"
#include "target_wait145.h"
#include <psp2/kernel/cpu.h>
#include "frame_path.h"
/* SHO_FIX_CPUGAME_REPORT (cpu/game; SHO_FIX_CPUGAME is set per file, see wall44.c):
 * cadence163_report calls frame_path_report on the display thread, between the join
 * of one job and the publication of the next: the render worker idles and the game
 * waits in 08982FCC. In run-chain4 the join to the next publication took 12.6 ms once
 * a second, 8.5 of them this function (172 us a job, FRAME_PATH_BUFFER emit_us). Here
 * the rows go to the report thread of log126.c as a copy: the same lines, later. The
 * formatting is repeated from frame_path.h because a header change is a wide rebuild;
 * merge the two when that header is next touched. */
#ifndef SHO_FIX_CPUGAME
#define SHO_FIX_CPUGAME 1
#endif
#ifndef SHO_FIX_CPUGAME_REPORT
#define SHO_FIX_CPUGAME_REPORT SHO_FIX_CPUGAME
#endif
#if SHO_FIX_CPUGAME_REPORT
int sho_report_claim(unsigned slot);
void sho_report_post(unsigned slot,void (*job)(void));
static frame_path path_job_rows[FRAME_PATH_CAPACITY];
static unsigned path_job_count;static uint64_t path_job_frame,path_job_dropped;
static void path_job(void){
 const uint64_t report_at=sceKernelGetProcessTimeWide();
 static const char *const names[]={"setup","geometry","finish","feedback","present","tail"};
 static char text[8192];
 for(unsigned i=0;i<path_job_count;i++){
  const frame_path *r=&path_job_rows[i];size_t used=0;
  used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_PATH report_frame=%llu ticket=%llu display_frame=%llu published_us=%llu started_us=%llu finished_us=%llu join_begin_us=%llu join_end_us=%llu prims=%llu vertices=%llu prim_ns=%llu vertex_ns=%llu backend_us=%llu texture_us=%llu helper_jobs=%llu helper_items=%llu helper_dispatch_ns=%llu helper_compute_ns=%llu helper_join_ns=%llu helper_ready_dispatch_ns=%llu\n",
   (unsigned long long)path_job_frame,(unsigned long long)r->ticket,(unsigned long long)r->display_frame,
   (unsigned long long)r->published,(unsigned long long)r->started,(unsigned long long)r->finished,
   (unsigned long long)r->join_begin,(unsigned long long)r->join_end,
   (unsigned long long)r->prims,(unsigned long long)r->vertices,(unsigned long long)r->prim_ns,
   (unsigned long long)r->vertex_ns,(unsigned long long)r->backend_us,(unsigned long long)r->texture_us,
   (unsigned long long)r->helper[0],(unsigned long long)r->helper[1],(unsigned long long)r->helper[2],
   (unsigned long long)r->helper[3],(unsigned long long)r->helper[4],(unsigned long long)r->helper[5]);
  for(unsigned k=0;k<FRAME_STAGE_COUNT;k++){
   const frame_stage *s=r->stages+k;
   used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_STAGE ticket=%llu stage=%s wall_us=%llu raw_clocks=%llu preemptions=%llu interrupts=%llu releases=%llu info_us=%llu queries=%llu failures=%llu raw_units=1 accounting_may_lag=1 wall_partition=1\n",
    (unsigned long long)r->ticket,names[k],(unsigned long long)s->wall,(unsigned long long)s->raw,
    (unsigned long long)s->preempt,(unsigned long long)s->interrupts,(unsigned long long)s->releases,
    (unsigned long long)s->info_us,(unsigned long long)s->queries,(unsigned long long)s->failures);
  }
  for(unsigned k=0;k<11;k++)if(r->primitive_calls[k])used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_PRIMITIVE ticket=%llu primitive=%u calls=%llu wall_us=%llu nested_geometry=1\n",
   (unsigned long long)r->ticket,k,(unsigned long long)r->primitive_calls[k],(unsigned long long)r->primitive_us[k]);
  for(unsigned k=0;k<4;k++)if(r->slow[k].us)used+=(size_t)snprintf(text+used,sizeof text-used,"PERF FRAME_SLOW_RECORD ticket=%llu rank=%u pc=%08X rw=%08X primitive=%u vertices=%u wall_us=%llu nested_geometry=1\n",
   (unsigned long long)r->ticket,k,r->slow[k].pc,r->slow[k].rw,r->slow[k].primitive,r->slow[k].count,(unsigned long long)r->slow[k].us);
  fputs(text,stderr);
 }
 fprintf(stderr,"PERF FRAME_PATH_BUFFER frame=%llu jobs=%u dropped=%llu capacity=%u no_extra_join=1 emit_us=%llu\n",(unsigned long long)path_job_frame,path_job_count,(unsigned long long)path_job_dropped,(unsigned)FRAME_PATH_CAPACITY,(unsigned long long)(sceKernelGetProcessTimeWide()-report_at));
}
static void path_report_deferred(FILE *out,uint64_t frame){
 if(sho_report_claim(1)<=0){frame_path_report(out,frame);return;}
 memcpy(path_job_rows,frame_path_rows,frame_path_count*sizeof *frame_path_rows);
 path_job_count=frame_path_count;path_job_dropped=frame_path_dropped;path_job_frame=frame;
 frame_path_count=0;frame_path_dropped=0;
 sho_report_post(1,path_job);
}
#define frame_path_report path_report_deferred   /* its call in render_prim161.inc */
#endif
#include <psprecomp/os.h>
#include "backend_diag15.inc"
/* fab47b: ux0:data/sho_native/vita3k.txt (any content) marks a run in the
 * Vita3K emulator: it has no sceKernelGetCpuId and does not reproduce the
 * GR88-as-U16 and read-after-Finish behaviour the boot selftests check, so
 * there the failed selftests leave their fallback paths instead of stopping
 * the game, and stderr is unbuffered so a stop is visible without closing
 * the emulator. Absent on the console. */
static int sho_vita3k_mode(void){
 static int mode=-1;
 if(mode<0){FILE *f=fopen("ux0:data/sho_native/vita3k.txt","r");mode=f!=NULL;if(f)fclose(f);
  if(mode){setvbuf(stderr,NULL,_IONBF,0);fprintf(stderr,"VITA3K MODE on=1 selftest_fatal=0 core_check=0\n");}}
 return mode;
}
#include "ngx_boot1.inc"   /* boot1: known answers instead of boot selftests; shipped shaders */
#include "render_worker155.inc"
#include "prim_front161.h"
#include "prim_executor161.h"
#include "rw184.h"
#include "fog191.h"
#include "region197.h"
#include "probe200.h"
#include "diagnostic202.h"
#include "f273.h"   /* Claude 273: fog-mask scenes at 1x */
static void probe200_source(uint32_t,int,const SceGxmNotification*,const SceGxmNotification*,uint64_t);
static void probe201_begin(target*,const SceGxmValidRegion*,int);
static void probe201_draw(unsigned,unsigned,unsigned,unsigned,unsigned);
static void region197_init(void);
static unsigned ngx_region_gate; /* S8D24-specific colour/depth/stencil preservation gate. */
static int ngx_debug_native_only_ready(void);
static int ngx_debug_exposure(unsigned*,unsigned*);
static int ngx_debug_repeat_job; /* GXM owner: freeze an empty-slot job to saved output. */
extern uint32_t ngu_publication_serial(void);
static void region197_prepare(const sho_prim161_batch*);
static void region198_record(unsigned);
static void region198_claim(target*);
static int region198_split(target*);
static void region198_clear(void);
static void region197_report(unsigned long long);
static const SceGxmValidRegion *region197_live(target*,SceGxmValidRegion*);
static const SceGxmValidRegion *region197_exact(target*,uint64_t,uint64_t,SceGxmValidRegion*);
static void fog191_init(void);
static void fog191_report(unsigned long long);
static void fog191_prepare(const sho_prim161_batch*);
static int fog191_record(unsigned);
static void fog192_scene_notification(target*,SceGxmNotification*);
extern void sho_ge_cpu2_report185(unsigned long long);
extern void sho_prim161_store_report186(uint64_t);
extern void sho_ge_front_report185(unsigned long long);
#include "render_prim161_bindings.inc"
#include "gpu_api168.h"

#define RESIDENT_INDEX_CAPACITY95 262144u
static uint16_t *resident_index_cpu95,*resident_index_gpu95;
static unsigned resident_index_used95,resident_index_uploaded95;
static SceGxmSyncObject *present127_target_sync(target *t);
static void present127_before_target_write(target *t);
static void present193_before_copy(target*,unsigned,unsigned,unsigned,unsigned);
static void probe167_before_write(target *t,int site);
static void present127_transfer_barrier(void);
static void present127_idle(void);
static void present127_init(void);
static int present127_enabled;
static unsigned present127_gate;
static uint64_t present127_submitted;
static uint64_t resident_index_copy95,resident_merges95,resident_reuse95;
#ifdef SHO_INDEX_BATCH16
static uint64_t index16_upload_calls,index16_upload_ns,index16_upload_bytes;
#endif
static void resident_index_upload95(unsigned end){
 if(end<=resident_index_uploaded95)return;
 if(end>render157_index_limit())game_fatal("resident95 index bounds",end);
 unsigned first=resident_index_uploaded95;
#ifdef SHO_INDEX_BATCH16
 uint64_t index16_at=psp_os_mono_ns();
#endif
 memcpy(resident_index_gpu95+first,resident_index_cpu95+first,(end-first)*2);
 __sync_synchronize();resident_index_copy95+=(end-first)*2;resident_index_uploaded95=end;
#ifdef SHO_INDEX_BATCH16
 index16_upload_calls++;index16_upload_ns+=psp_os_mono_ns()-index16_at;index16_upload_bytes+=(end-first)*2;
#endif
}

typedef struct {uint32_t stride;int fmt,dirty,valid;uint64_t generation;int x0,y0,x1,y1;} target_info;
static target_info live_info[MAX_TARGET];
/* Claude 211: gpu_coherence_serial of each target's latest GPU write; with
   the dirty rectangle it names the newest owner of aliased bytes. */
static uint64_t target_write_serial[MAX_TARGET];
/* The newest of the candidates whose GPU-only pixels meet [x0,x1)x[y0,y1). */
static uint64_t gpu_rows_owner_rank(const target_info *i,unsigned index,unsigned x0,unsigned x1,unsigned y0,unsigned y1){
 if(!i->dirty||x0>=x1||y0>=y1||(int)x1<=i->x0||(int)x0>=i->x1||(int)y1<=i->y0||(int)y0>=i->y1)return 0;
 return target_write_serial[index]+1;
}
static uint64_t row_generation[MAX_TARGET][512];
static unsigned char row_valid[MAX_TARGET][512];
static sho_row_proof row_proofs[MAX_TARGET];
#include "shared_storage.inc"   /* Claude D3: targets that are one PSP memory */
static uint64_t gpu_coherence_serial;
static uint64_t resident_layout181; /* target footprint/format changes, not pixel writes */
static int prepared98_enabled(void);
static uint64_t prepared98_carried,prepared98_rejected;
static uint64_t row_proof_disjoint_carried,row_proof_alias_rejected;
static uint64_t coherence_us,coherence_calls,coherence_hits,coherence_rows_skipped;
static uint64_t resolve_us,resolve_calls,resolve_row_tests;
static uint64_t overlap64_pairs,overlap64_rows_avoided;
static uint64_t live_draw_us,live_draw_calls,live_draw_vertices;
static uint64_t ge_prim_ns,ge_prim_calls,ge_vertex_ns,ge_vertex_batches,ge_vertex_count;
static uint64_t ge_list_at,ge_list_us,ge_list_calls;
static uint64_t ge_list_clock_at,ge_list_clocks,vertex_sample_clocks,vertex_sample_us,vertex_samples;
static unsigned thread_clock_errors,vertex_sample_sequence;static int vertex_sample_active;
static uint64_t vertex_sample_at,vertex_sample_clock_at;
/* Raw thread runClocks: retain raw units and a startup calibration instead
   of assuming these are ARM cycles or silently reporting them as milliseconds. */
static uint64_t thread_run_clock(void){
 SceKernelThreadInfo info={.size=sizeof info};
 int rc=sceKernelGetThreadInfo(sceKernelGetThreadId(),&info);
 if(rc<0){thread_clock_errors++;return 0;}return info.runClocks;
}
static struct {uint64_t samples,wall_us,raw_clocks,preempt,release,migrations,info_fail;} vertex121[2];
static unsigned vertex121_path;static SceKernelThreadInfo vertex121_start;
void game_ge_vertex_sample(int begin){
 if(begin){
  vertex_sample_active=(++vertex_sample_sequence&15)==0;
  vertex121_path=begin==2?1:0;
  if(vertex_sample_active){
   vertex121_start=(SceKernelThreadInfo){.size=sizeof vertex121_start};
   if(sceKernelGetThreadInfo(sceKernelGetThreadId(),&vertex121_start)<0){thread_clock_errors++;vertex121[vertex121_path].info_fail++;vertex_sample_active=0;return;}
   vertex_sample_clock_at=vertex121_start.runClocks;vertex_sample_at=sceKernelGetProcessTimeWide();
  }
 }else if(vertex_sample_active){
  uint64_t wall=sceKernelGetProcessTimeWide()-vertex_sample_at;vertex_sample_us+=wall;
  SceKernelThreadInfo end={.size=sizeof end};
  if(sceKernelGetThreadInfo(sceKernelGetThreadId(),&end)<0){thread_clock_errors++;vertex121[vertex121_path].info_fail++;}
  else{
   uint64_t delta=end.runClocks>=vertex_sample_clock_at?end.runClocks-vertex_sample_clock_at:0;
   vertex_sample_clocks+=delta;vertex121[vertex121_path].raw_clocks+=delta;
   vertex121[vertex121_path].preempt+=(uint32_t)(end.threadPreemptCount-vertex121_start.threadPreemptCount);
   vertex121[vertex121_path].release+=(uint32_t)(end.threadReleaseCount-vertex121_start.threadReleaseCount);
   vertex121[vertex121_path].migrations+=(uint32_t)(end.changeCpuCount-vertex121_start.changeCpuCount);
  }
  vertex121[vertex121_path].wall_us+=wall;vertex121[vertex121_path].samples++;
  vertex_samples++;vertex_sample_active=0;
 }
}
static void thread_clock_calibrate(void){
 /* runClocks may update only at a scheduling boundary. Commit the busy
    segment before reading it; these two boot-only sleeps never enter a frame. */
 CHECK(sceKernelDelayThread(1000));
 uint64_t c0=thread_run_clock(),w0=sceKernelGetProcessTimeWide();volatile unsigned value=1;
 while(sceKernelGetProcessTimeWide()-w0<20000)for(unsigned i=0;i<512;i++)value=value*1664525u+1013904223u;
 uint64_t w1=sceKernelGetProcessTimeWide();CHECK(sceKernelDelayThread(1000));uint64_t c1=thread_run_clock();
 fprintf(stderr,"THREAD CLOCK CALIBRATION busy_us=%llu run_clock_delta=%llu raw_units=1 accounting_boundary_yield182=1 errors=%u checksum=%u\n",(unsigned long long)(w1-w0),(unsigned long long)(c1-c0),thread_clock_errors,value);
}
void game_ge_prim_profile(uint64_t ns){ge_prim_ns+=ns;ge_prim_calls++;}
void game_ge_vertex_profile(uint64_t ns,unsigned count){ge_vertex_ns+=ns;ge_vertex_batches++;ge_vertex_count+=count;}
static uint32_t fb_addr,fb_stride=512;static int fb_fmt=3;
static uint32_t depth_address=PSP_VRAM_BASE,depth_stride=512;
typedef struct shared_depth_surface shared_depth_surface;
static shared_depth_surface *target_depth_surfaces[MAX_TARGET];
static int sc[4]={0,0,479,271},ztest,zfunc=1,zwrite,legacy_fog;
static uint32_t fog_color;
static psp_tex_state tex_state;static psp_clut_state clut_state;
static psp_blend_state blend_state;
static sho_light_plan light_plan;
static int split260_on=0,split260_prev;
static int skip261_on=0;static uint64_t skip261_count;
static int light254_front_skip;static uint64_t light254_front_skips,light254_gpu_clears,light254_cpu_clears;
static int suppress_texture,semantic_clear,inside_access;
/* mem1: the old renderer's buffers are allocated on first use (LEGACY_ALLOC);
 * ngx draws the game and never touches them (tour1c: 0 uses in 160950 frames). */
static float *gpu_stream_,**gpu_stream_owner;static float *legacy_gpu_stream(void);static void legacy_alloc_note(const char *what,unsigned bytes);
#define gpu_stream (legacy_gpu_stream())
static unsigned stream_used,batch_first,batch_count,stream_uploaded;
static uint64_t stream_copy_us,stream_copy_bytes,stream_copy_calls;
static uint64_t hud_us,display_present_us,input_tick_us;
#define STREAM_VERTICES 131072
static sg_draw batch_state;
static SceGxmTexture batch_texture;
static float prepared_alpha_lo=0,prepared_alpha_hi=1,batch_alpha_lo=0,batch_alpha_hi=1;
typedef struct {
 sg_draw d; SceGxmTexture texture; unsigned first,tw,th;
 sho_live_selection selection;
 int model;sho_model_uniforms model_uniforms;sho_model_light model_light;
 unsigned resident_offset,primitive,cull;float resident_uniforms[8];
 unsigned char *geometry_gpu129;
 unsigned resident_indexed95,resident_index_first95;
 unsigned decoded_end99;float skin_bones109[24][4];
 sho_rect stencil_footprint; /* Proven screen bounds; zero keeps scissor fallback. */
 unsigned sprite79;   /* Claude 79: GPU sprites in this packet (sprite79.inc) */
} live_packet;
#include "render_group157.inc"
#include "index_batch16.inc"
static int live_scene_open,live_scene_ds;
static uint64_t opt_affine,opt_alpha_removed,opt_clip_removed,opt_fixa,opt_short;
static uint64_t opt_zero_vertices,opt_prepass_packets,opt_ds_disabled,opt_packets,opt_rejected_vertices;
static uint64_t classify_us;
static void submit_packets(void);
static void flush_batch(void);
static void render155_finish(int site);
/* Frontend state and the current CPU bank are producer-owned. Resolved
 * submission reads the detached bank, never next-PRIM caches or batches. */
static void render156_front_flush(void){flush_batch();}
static unsigned prepared_texture_w=1,prepared_texture_h=1,batch_texture_w=1,batch_texture_h=1;
typedef struct {unsigned key;SceGxmBlendInfo blend;SceGxmFragmentProgram *program;} fragment_entry;
static fragment_entry fragment_entries[4096];static unsigned fragment_count;
static sho_weighted_vertex109 *weighted_gpu109;
static SceGxmProgram *weighted_vs109[2];
static SceGxmVertexProgram *weighted_vp109[2];
static SceGxmShaderPatcherId weighted_vsid109[2];
static const SceGxmProgramParameter *weighted_model109[2],*weighted_light109[2],*weighted_uv109[2],*weighted_bones109[2],*weighted_transforms109;
static SceGxmProgram *model_vs[2];
static SceGxmVertexProgram *model_vp[2];
static SceGxmShaderPatcherId model_vsid[2];
static const SceGxmProgramParameter *model_uniform[2],*model_light_uniform[2],*model_transforms;
static SceGxmProgram *resident_vs93[2],*resident_fs93[SHO_TOTAL_SHADER_COUNT];
static SceGxmVertexProgram *resident_vp93[2],*homogeneous_vp96[2];
static SceGxmShaderPatcherId resident_vsid93[2],resident_fsid93[SHO_TOTAL_SHADER_COUNT];
static const SceGxmProgramParameter *resident_model93[2],*resident_light93[2],*resident_uv93[2],*resident_transforms93;
static const SceGxmProgramParameter *resident_funiform93[SHO_TOTAL_SHADER_COUNT];
static SceGxmProgram *diagnostic202_fs[2];
static SceGxmShaderPatcherId diagnostic202_id[2];
static const SceGxmProgramParameter *diagnostic202_uniform[2];
static struct {int func,ref,mask;uint64_t ranges,vertices;} alpha203_census[16];
static unsigned alpha203_count;static uint64_t alpha203_float,alpha203_fallback,alpha203_overflow;
static void alpha203_note(int f,int r,int m,unsigned n){
 alpha203_float+=sho_alpha203_supported(f,r,m);alpha203_fallback+=!sho_alpha203_supported(f,r,m);
 unsigned i=0;for(;i<alpha203_count;i++)if(alpha203_census[i].func==f&&alpha203_census[i].ref==r&&alpha203_census[i].mask==m)break;
 if(i==alpha203_count){if(i==16){alpha203_overflow++;return;}alpha203_census[i].func=f;alpha203_census[i].ref=r;alpha203_census[i].mask=m;alpha203_count++;}
 alpha203_census[i].ranges++;alpha203_census[i].vertices+=n;
}
static uint64_t diagnostic202_ranges,diagnostic202_vertices;
static unsigned char *resident_gpu93;static sho_asset93_bank resident_bank93,resident_front_bank161;
static void resident93_init(void);
static void resident93_frame(uint64_t,uint64_t,double);
static int model_enabled,model_eligible,model_reason;static unsigned model_prim_vertices;
static uint64_t model_admission[SHO_MODEL_REASON_COUNT],model_admission_vertices[SHO_MODEL_REASON_COUNT];
static uint64_t model_lit_vertices,model_tgen_vertices,model_shadow_vertices;
static uint64_t model_queries,model_accepted,model_decode_vertices,model_gpu_vertices,model_fallback_vertices,model_culled_vertices;
static uint64_t model_proof_us,model_queue_us,model_fallback_us;
extern void sho_ge_model_fallback(uint32_t,const psp_model_vertex*,uint32_t);
extern void sho_ge_model_light_state(float [SHO_MODEL_LIGHT_ROWS][4]);
/* One immutable PRIM state, two vertex representations in one ordered stream.
 * Pending scratch is flushed before a relevant guest read or resource barrier.
 * Never retain decoded guest pointers; copied records own their lifetime. */
#define MIXED_VERTICES 65532
static struct {
 int active,prepared,flushing;target *t;sg_draw d;
 sho_model_uniforms u;sho_model_light light;SceGxmTexture texture;unsigned tw,th,count;
 sho_mixed_bounds bounds;float *vertices;
} mixed;
static int mixed_enabled=1;
static uint64_t mixed_prims,mixed_chunks,mixed_prepares,mixed_barriers,mixed_cpu_vertices,mixed_gpu_vertices;
static uint64_t mixed_prepare_us,mixed_flush_us;
static void mixed_flush(void);
static void mixed_memory_barrier(uint32_t a,uint32_t bytes);
static void mixed_cpu_append(int primitive,const psp_vertex*,int count);
typedef struct {psp_tex_state state;psp_clut_state clut;uint64_t generation,clut_generation;SceGxmTexture texture;void *pixels;unsigned bytes;SceUID uid;uint64_t used;float alpha_lo,alpha_hi;unsigned page,pages;uint64_t gpu_epoch;} texture_entry;
static texture_entry texture_entries[128];static unsigned texture_count;static uint64_t cache_clock;
static unsigned texture_bytes;
#define TEXTURE_BUDGET (32u*1024u*1024u)
static unsigned char *texture_pool;
static unsigned char texture_pages[TEXTURE_BUDGET/4096];
static uint64_t frame_count,readbacks,uploads,draw_count,last_report,last_frame;
static double fps,frame_ms,submit_ms,wait_ms;
static uint64_t submit_us,wait_us;
static uint64_t import_us,export_us,texture_us,display_copy_us;
static uint64_t movie_read_us,movie_decode_us,movie_write_us,movie_profile_count;
static uint64_t dmac_us,dmac_count;
static uint64_t transfer_us,transfer_count,copy_draw_count,import_rows_count;
static uint64_t copy_fallback_us,copy_fallback_count;
static uint32_t cpu_row[4096];
static uint32_t *texture_staging;static unsigned texture_staging_bytes;
static SceGxmFragmentProgram *copy_fp[2][2],*copy_reference_fp;
static const SceGxmProgramParameter *copy_uniform[2][2],*copy_reference_uniform;
/* 0/1 opaque with full/disabled DS; 2/3 shader coverage with full/disabled DS.
   4 exact CPU staging fallback, 5 the ordinary textured draw control. */
enum {COPY_CPU=4,COPY_REFERENCE=5,COPY_POOL147=6};
static uint32_t *copy147_cached,*copy147_transfer;static int copy147_ok;
static uint64_t copy147_calls,copy147_in_us,copy147_kernel_us,copy147_out_us;
extern unsigned sho_copy147_selftest(void);
extern void sho_copy147_process(uint32_t*,uint32_t*,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,int,const int8_t[4][4]);
#define COPY147_BYTES (8u*1024u*1024u)
static unsigned copy_pipeline,copy_fast146;
/* COPY148: one owned lazy image, materialized on observation or mutation.
   After display fusion the immutable slot holds already-converted pixels. */
static struct {int phase;target *dst,*src;sho_copy_rect rect;psp_blend_state blend;uint32_t *converted;} lazy148;
static uint64_t lazy148_deferred,lazy148_fused,lazy148_restored,lazy148_fallback,lazy148_us;
static int copy148_enabled;
static void copy148_flush_fn(target *observed);
#define copy148_flush(o) (a169_flush_line=__LINE__,copy148_flush_fn(o))
enum { C148_EXPORT, C148_IMPORT, C148_RETIRE, C148_PACKET, C148_DRAW, C148_REPLACE, C148_OTHER, C148_REASONS };
static uint64_t copy148_reasons[C148_REASONS],copy148_disjoint;
static void copy148_observe(target *observed,unsigned reason);
static void copy148_draw_dependency(target *t,unsigned reason);
static struct {int valid,gpu179;target *dst;sho_rect rect;unsigned slot;} copy150;
static uint64_t copy179_calls,copy179_reused,copy179_room_drains;
static uint64_t copy150_captured,copy150_reused,copy150_invalid_write,copy150_invalid_access,copy150_mismatch;
static void copy150_write(target *t,sho_rect r);
static void copy150_access(uint32_t a,uint32_t bytes);
static int copy150_present(target *t,unsigned x,unsigned y);
static void copy148_slot_reuse(uint32_t *pixels);
static void copy148_before_publish(void);
static int copy148_present(target *t,unsigned x,unsigned y);
/* Export exists in SceGxm_stub, but this SDK header omits its declaration. */
extern SceGxmPassType sceGxmFragmentProgramGetPassType(const SceGxmFragmentProgram *);
static unsigned sample_y0,sample_y1;
/* Claude 116 (texfoot116.h): vertex v hull of the live packet being prepared;
   bounds the rows imported when a whole target is bound as the texture.
   prepared_bound_* describe the rows imported by the last texture_for, and
   batch_bound_* those of the open batch: a later packet appended to that
   batch must stay inside them, otherwise the batch is flushed so the next
   texture_for imports for it. */
static sho_uv_hull sample_hull;
static void *prepared_bound_src,*batch_bound_src;static unsigned prepared_bound_r0,prepared_bound_r1,batch_bound_r0,batch_bound_r1;
static uint64_t texfoot_bounded,texfoot_full,texfoot_rows,texfoot_flushes;
static FILE *perf;
/* Bounded bring-up images. Snapshot I/O delays the following frame and is
   recorded separately; these frames must not be used as benchmark samples. */
static void pixel_snapshot(const char *label,unsigned index,const uint32_t *pixels,
                           unsigned width,unsigned height,unsigned pitch,unsigned step){
 char path[192];snprintf(path,sizeof path,"ux0:data/sho_native/%s-%03u.ppm",label,index);
 const uint64_t open_at=sceKernelGetProcessTimeWide();uint64_t read_us=0,write_us=0;   /* Claude 212: where snapshot time goes */
 FILE *f=fopen(path,"wb");if(!f)return;const uint64_t open_us=sceKernelGetProcessTimeWide()-open_at;
 unsigned w=width/step,h=height/step;unsigned char *row=malloc(w*3);
 if(!row){fclose(f);return;}fprintf(f,"P6\n%u %u\n255\n",w,h);
 for(unsigned y=0;y<h;y++){
  uint64_t t0=sceKernelGetProcessTimeWide();
  for(unsigned x=0;x<w;x++){uint32_t p=pixels[y*step*pitch+x*step];row[x*3]=p;row[x*3+1]=p>>8;row[x*3+2]=p>>16;}
  uint64_t t1=sceKernelGetProcessTimeWide();fwrite(row,3,w,f);read_us+=t1-t0;write_us+=sceKernelGetProcessTimeWide()-t1;
 }
 uint64_t close_at=sceKernelGetProcessTimeWide();free(row);fclose(f);const uint64_t close_us=sceKernelGetProcessTimeWide()-close_at;
 fprintf(stderr,"PIXEL SNAPSHOT path=%s width=%u height=%u outside_stage_totals=1 open_us=%llu read_us=%llu write_us=%llu close_us=%llu\n",path,w,h,(unsigned long long)open_us,(unsigned long long)read_us,(unsigned long long)write_us,(unsigned long long)close_us);
}
/* Claude 130: the same image plus its alpha as a PGM (bloom and blend passes
 * keep data in alpha), at full GPU resolution when step is 1. */
static void pixel_snapshot_alpha(const char *label,unsigned index,const uint32_t *pixels,
                                 unsigned width,unsigned height,unsigned pitch,unsigned step){
 pixel_snapshot(label,index,pixels,width,height,pitch,step);
 char path[192];snprintf(path,sizeof path,"ux0:data/sho_native/%s-%03u-alpha.pgm",label,index);
 FILE *f=fopen(path,"wb");if(!f)return;
 unsigned w=width/step,h=height/step;unsigned char *row=malloc(w);
 if(!row){fclose(f);return;}fprintf(f,"P5\n%u %u\n255\n",w,h);
 for(unsigned y=0;y<h;y++){for(unsigned x=0;x<w;x++)row[x]=pixels[y*step*pitch+x*step]>>24;fwrite(row,1,w,f);}
 free(row);fclose(f);
}
#ifndef SHO_BOOT_PIXEL_SNAPSHOTS
#define SHO_BOOT_PIXEL_SNAPSHOTS 0   /* bug7d: boot PPM snapshots (frames 5/30, movie frame 5) only when built with =1 */
#endif
volatile int sho_snapshot_request;   /* Claude 130: set by L+R+START (host.c) */
void game_movie_profile(uint64_t read,uint64_t decode,uint64_t write,const uint32_t *rgba,unsigned index){
 movie_read_us+=read;movie_decode_us+=decode;movie_write_us+=write;movie_profile_count++;
 if(SHO_BOOT_PIXEL_SNAPSHOTS&&index==5){WALL44_SCOPE(W44_REPORT,0);pixel_snapshot("movie-decoded",index,rgba,480,272,480,1);}
}
void game_dmac_profile(uint64_t elapsed_ns){dmac_us+=elapsed_ns/1000;dmac_count++;}

static void flush_batch(void);
static void set_target_viewport(const target *t){
 /* 273: the redirected fog-mask scene renders into its 1x surface */
 sho_native_viewport v=f273.active&&!f273.in_upsample&&t==f273.t?sho_viewport_for(t->gw,t->gh):sho_viewport_for(t->w,t->h);
 sceGxmSetViewport(ctx,v.x_offset,v.x_scale,v.y_offset,v.y_scale,v.z_offset,v.z_scale);
}
static void stencil_colour_ready(target *t);
static int stencil_slot(const target *t);
static void stencil_colour_written(target *t);
static void stencil_colour_written_region(target *t,sho_rect r);
static sho_rect stencil_packet_region(const target*,const sg_draw*,sho_rect);
static void stencil_prepare_packet(target *t,const sg_draw *d);
static void stencil_note_packet(target *t,const sg_draw *d,sho_rect r);
static void stencil_note_pending(target *t,const sg_draw *d);
static void stencil_forget(target *t);
static void stencil_submitted(target *t);
static int stencil_full_clear(const sg_draw*,const float*,unsigned);
static int stencil_clear_reference(const sg_draw*,const float*,unsigned);
static void stencil_prepare_clear(target*,int);
static void stencil_clear_committed(target*,sho_rect);
static unsigned target_index(target *t){return (unsigned)(t-targets);}
static uint32_t canonical(uint32_t a){return a&PSP_ADDR_MASK;}
static uint32_t pack_rgba(uint32_t p,int fmt){
 if(fmt==3)return p;unsigned r=p&255,g=(p>>8)&255,b=(p>>16)&255,a=p>>24;
 if(fmt==0)return (r>>3)|((g>>2)<<5)|((b>>3)<<11);
 if(fmt==1)return (r>>3)|((g>>3)<<5)|((b>>3)<<10)|((a>>7)<<15);
 return (r>>4)|((g>>4)<<4)|((b>>4)<<8)|((a>>4)<<12);
}
static uint32_t unpack_rgba(uint32_t p,int fmt){
 if(fmt==3)return p;unsigned r,g,b,a=255;
 if(fmt==0){r=(p&31)*255/31;g=((p>>5)&63)*255/63;b=((p>>11)&31)*255/31;}
 else if(fmt==1){r=(p&31)*255/31;g=((p>>5)&31)*255/31;b=((p>>10)&31)*255/31;a=(p>>15)?255:0;}
 else{r=(p&15)*17;g=((p>>4)&15)*17;b=((p>>8)&15)*17;a=((p>>12)&15)*17;}
 return r|(g<<8)|(b<<16)|(a<<24);
}
/* Outer stages partition end_scene wall time; nested calls belong to their
 * enclosing stage, never added again. API totals are inclusive and separate. */
static struct {
 uint64_t calls,empty,nested,total,mixed,batch,submitted_packets,end,overhead;
 uint64_t begin_calls,begin_us,ds_end_calls,ds_end_us,final_end_calls;
} submit123;
static unsigned submit123_depth;
typedef struct {
 uint32_t target;int site,ds;uint64_t calls,us,max_us,sequence;
 uint64_t samples,sample_us,raw_clocks,preempt,releases,migrations,info_fail,info_us;
 uint64_t prior_busy,prior_clear,busy_us,clear_us,before_v,before_f,after_v,after_f,current_v,current_f,probe_us;
} end124_entry;
static end124_entry end124[64];static unsigned end124_count;
static uint64_t end124_overflow;
/* Driver-owned notification region. No CPU wait and no slot reuse while
 * either stage can still write its previous generation. */
#define END125_SLOTS 32
static volatile unsigned *end125_region;
static struct {unsigned value,active;volatile unsigned *fragment;unsigned fragment_value,fragment_complete;} end125_slots[END125_SLOTS];
static unsigned end125_sequence,end125_gate;
static uint64_t end125_missed,end125_drained;
/* Claude 244: highest scene value whose fragment notification was observed.
 * Fragment work of the context completes in submission order (values are
 * reserved in submission order), so every scene <= this value is finished. */
static unsigned end125_fragment_done244;
static sho_target_fence145 target_fences145[MAX_TARGET];
static uint64_t target_wait145_calls,target_wait145_us,target_wait145_fallbacks;
static int target_fence_index145(target *t){
 uintptr_t a=(uintptr_t)t,b=(uintptr_t)targets;
 return a>=b&&a<b+sizeof targets&&!((a-b)%sizeof *t)?(int)((a-b)/sizeof *t):-1;
}
static void end125_poll(unsigned *vertices,unsigned *fragments){
 *vertices=*fragments=0;if(!end125_gate)return;
 for(unsigned i=0;i<END125_SLOTS;i++)if(end125_slots[i].active){
  unsigned v=end125_region[2*i]==end125_slots[i].value;
  unsigned f=end125_slots[i].fragment_complete||*end125_slots[i].fragment==end125_slots[i].fragment_value;
  if(f){end125_slots[i].fragment_complete=1;if(end125_slots[i].value>end125_fragment_done244)end125_fragment_done244=end125_slots[i].value;}
  *vertices+=!v;*fragments+=!f;
  if(v&&f){
   for(unsigned k=0;k<MAX_TARGET;k++)sho_target_fence_retire145(&target_fences145[k],end125_slots[i].fragment,end125_slots[i].fragment_value);
   end125_slots[i].active=0;
  }
 }
}
static int end125_reserve(void){
 if(!end125_gate)return -1;
 for(unsigned i=0;i<END125_SLOTS;i++)if(!end125_slots[i].active){
  if(end125_sequence==UINT_MAX){end125_missed++;return -1;}
  end125_slots[i].value=++end125_sequence;
  end125_slots[i].fragment=end125_region+2*i+1;
  end125_slots[i].fragment_value=end125_slots[i].value;end125_slots[i].fragment_complete=0;
  /* Retired values differ from the new generation; do not zero live GPU data. */
  return (int)i;
 }
 end125_missed++;return -1;
}
/* Track direct GPU writers with the same non-reused notification slots as
   regular scene submission. No blocking wait and no epoch/stream reset. */
static uint64_t writer164_tracked,writer164_untracked;
static void end_writer164(target *destination){
 unsigned v,f;end125_poll(&v,&f);int slot=end125_reserve();
 SceGxmNotification vn={0},fn={0};
 if(slot>=0){vn=(SceGxmNotification){end125_region+2*slot,end125_slots[slot].value};fn=(SceGxmNotification){end125_region+2*slot+1,end125_slots[slot].value};}
 CHECK(sceGxmEndScene(ctx,slot>=0?&vn:NULL,slot>=0?&fn:NULL));
 probe200_source(destination->addr,-__LINE__,&vn,&fn,sceKernelGetProcessTimeWide());
 int index=target_fence_index145(destination);
 if(index>=0){
  if(slot>=0){sho_target_fence_publish145(&target_fences145[index],fn.address,fn.value);writer164_tracked++;}
  else{sho_target_fence_invalidate145(&target_fences145[index]);writer164_untracked++;}
 }
 if(slot>=0)end125_slots[slot].active=1;
}
static void end124_call(int site){
 uint32_t address=active_target?active_target->addr:0;unsigned i;
 for(i=0;i<end124_count;i++)if(end124[i].target==address&&end124[i].site==site&&end124[i].ds==live_scene_ds)break;
 if(i==end124_count&&i<64){end124_count++;end124[i]=(end124_entry){.target=address,.site=site,.ds=live_scene_ds};}
 end124_entry *e=i<64?&end124[i]:NULL;
 /* Sample independently per target/site, avoiding an eight-pass cadence alias.
    Query overhead is recorded separately; API wall excludes these queries. */
 int sample=e&&(e->sequence++%16==0);SceKernelThreadInfo before={.size=sizeof before},after={.size=sizeof after};
 SceUID tid=0;int before_ok=0;
 if(sample){uint64_t q=sceKernelGetProcessTimeWide();tid=sceKernelGetThreadId();before_ok=sceKernelGetThreadInfo(tid,&before)>=0;e->info_us+=sceKernelGetProcessTimeWide()-q;}
 unsigned bv=0,bf=0,av=0,af=0;uint64_t probe_at=sceKernelGetProcessTimeWide();end125_poll(&bv,&bf);
 int slot=end125_reserve();SceGxmNotification vn={0},fn={0};
 if(slot>=0){vn=(SceGxmNotification){end125_region+2*slot,end125_slots[slot].value};fn=(SceGxmNotification){end125_region+2*slot+1,end125_slots[slot].value};}
 fog192_scene_notification(active_target,&fn);
 if(slot>=0){end125_slots[slot].fragment=fn.address;end125_slots[slot].fragment_value=fn.value;}
 uint64_t probe_us=sceKernelGetProcessTimeWide()-probe_at;
 uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmEndScene(ctx,slot>=0?&vn:NULL,fn.address?&fn:NULL));uint64_t elapsed=sceKernelGetProcessTimeWide()-at;
 probe200_source(address,site,&vn,&fn,at+elapsed);
 int target_slot145=target_fence_index145(active_target);
 if(target_slot145>=0){
  /* 273: a redirected scene has not written the 2x target yet */
  if(fn.address&&!(f273.active&&!f273.in_upsample))sho_target_fence_publish145(&target_fences145[target_slot145],fn.address,fn.value);
  else sho_target_fence_invalidate145(&target_fences145[target_slot145]);
 }
 if(!f273.in_upsample)f273.active=0;
 probe_at=sceKernelGetProcessTimeWide();unsigned cv=0,cf=0;
 if(slot>=0){end125_slots[slot].active=1;cv=*vn.address==vn.value;cf=*fn.address==fn.value;}
 end125_poll(&av,&af);probe_us+=sceKernelGetProcessTimeWide()-probe_at;
 if(!e){end124_overflow++;return;}
 e->prior_busy+=!!(bv||bf);e->prior_clear+=!(bv||bf);
 if(bv||bf)e->busy_us+=elapsed;else e->clear_us+=elapsed;
 e->before_v+=bv;e->before_f+=bf;e->after_v+=av;e->after_f+=af;e->current_v+=cv;e->current_f+=cf;e->probe_us+=probe_us;
 e->calls++;e->us+=elapsed;if(elapsed>e->max_us)e->max_us=elapsed;
 if(sample){uint64_t q=sceKernelGetProcessTimeWide();int ok=sceKernelGetThreadInfo(tid,&after)>=0;e->info_us+=sceKernelGetProcessTimeWide()-q;
  if(!before_ok||!ok){e->info_fail++;return;}
  e->samples++;e->sample_us+=elapsed;
  if(after.runClocks>=before.runClocks)e->raw_clocks+=after.runClocks-before.runClocks;
  e->preempt+=(uint32_t)(after.threadPreemptCount-before.threadPreemptCount);
  e->releases+=(uint32_t)(after.threadReleaseCount-before.threadReleaseCount);
  e->migrations+=(uint32_t)(after.changeCpuCount-before.changeCpuCount);
 }
}
#define end_scene() end_scene_site(__LINE__)
static void end_scene_site(int site){
 B15_SCOPE(B15_END);
 /* Attribute a join to the actual end_scene caller (texture view, readback,
    target transition...), rather than collapsing them at this one line. */
 render155_join_at("end_scene_site",site);
 wall44_scope wall155 __attribute__((cleanup(wall44_leave)))=render155_consumer?(wall44_scope){0}:wall44_enter(W44_SUBMIT,0);
 const uint32_t prof_prev=render155_consumer?0:sho_prof_ge;if(!render155_consumer)sho_prof_ge=SHO_PROF_END_SCENE;
 int outer=submit123_depth++==0;
 uint64_t t0=outer?sceKernelGetProcessTimeWide():0,t1,t2,t3,t4;
 if(outer){submit123.calls++;submit123.empty+=render155_consumer&&!render155_job.probe?(!packet_count&&!live_scene_open):(!mixed.count&&!batch_count&&!packet_count&&!live_scene_open);}
 else submit123.nested++;
 if((!render155_consumer||render155_job.probe)&&!mixed.flushing)mixed_flush();
 t1=outer?sceKernelGetProcessTimeWide():0;
 if(!render155_consumer||render155_job.probe)flush_batch();t2=outer?sceKernelGetProcessTimeWide():0;
 submit_packets();
 /* Publish every allocated vertex, including unused tails, before switching
    CPU banks. GPU storage remains append-only until the original Finish. */
 stream_upload(render157_stream_limit());t3=outer?sceKernelGetProcessTimeWide():0;
 if(live_scene_open){end124_call(site);live_scene_open=0;submit123.final_end_calls++;}
 t4=outer?sceKernelGetProcessTimeWide():0;
 active_target=NULL;region198_clear();
 if(!render155_consumer)sho_prof_ge=prof_prev;
 submit123_depth--;
 if(outer){uint64_t t5=sceKernelGetProcessTimeWide();
  submit123.mixed+=t1-t0;submit123.batch+=t2-t1;submit123.submitted_packets+=t3-t2;
  submit123.end+=t4-t3;submit123.overhead+=t5-t4;submit123.total+=t5-t0;
 }
}
/* 00.45: GPU waits by call site (source line): count and wall time spent in
 * sceGxmFinish, reported once per second as PERF FINISH_SITES. Diagnostic
 * only; behaviour is unchanged. */
static struct { int line; unsigned calls; uint64_t us,max_us; } finish_sites[48];
static struct {uint64_t calls,barrier_us,barrier_max,gxm_us,gxm_max,direct_calls,direct_us,direct_max;} finish144;
/* 00.46: GPU epoch. Advanced after a complete() whose end_scene() submitted
 * every queued batch/packet/mixed run and whose Finish then drained the GPU,
 * so no GPU work of an earlier epoch can still read memory. Not advanced when
 * complete() runs inside mixed_flush (that run is not submitted yet). */
static uint64_t gpu_epoch=1, texture_wait_skips, texture_wait_kept;
static sho_texture_retired110 texture_retired110[128];
static uint64_t texture_versions110,texture_pressure110,texture_reclaimed110;
static int texture_eviction112_enabled=1;
/* miss/update reasons, then actual eviction versions and blocking fallback. */
static uint64_t texture_paths112[8];
static int texture_versioning110_enabled=1;
static unsigned texture_rect_exports_avoided;   /* 00.48, see access_texture */
static unsigned texture_subviews;   /* 00.50, GPU target sub-rectangle textures */
static unsigned fixed_dst130;   /* Claude 130: draws with a native FIXB destination factor */
/* Claude 131: every PSP blend factor GXM cannot express (gxm_core factor())
 * by (factor, side, fix colour), with counts; printed once per report. */
static struct { int k, dst; uint32_t fix; unsigned n; } approx131[16];
void sho_blend_approx131(int k,int dst,uint32_t fix){
 for(unsigned i=0;i<16;i++){if(approx131[i].n&&approx131[i].k==k&&approx131[i].dst==dst&&approx131[i].fix==(fix&0xFFFFFF)){approx131[i].n++;return;}
  if(!approx131[i].n){approx131[i].k=k;approx131[i].dst=dst;approx131[i].fix=fix&0xFFFFFF;approx131[i].n=1;return;}}
}
/* Claude 130: a GE packet that samples the target it draws into, from a
 * rectangle its own writes do not touch (Origins' bloom moves images between
 * corners of 04170000). The GPU samples the target's own storage: the open
 * scene is ended first, so earlier writes are in memory, and again after the
 * packet, so no later write can land in the sampled rectangle while this
 * scene's tiles read it. This replaces export + CPU decode + upload. */
static struct { int ok, used; unsigned sy0, sy1; } self130;
/* Claude 133: PSP src*FIXA (op) dst*F(src) with F = SRC_COLOR or
 * ONE_MINUS_SRC_COLOR and a FIXA that the single-pass forms cannot carry
 * (colour, so not in fragment alpha; and a premultiplied source would change
 * F). Native two-pass form over the same vertices: (1) dst = dst*F(src),
 * source factor ZERO; (2) dst = src*FIXA (op) dst, the fast shader
 * premultiplying FIXA, factors ONE/ONE. Exact per pixel when no pixel is
 * covered twice in the packet, so only packets of disjoint axis-aligned
 * sprite rectangles qualify; anything else keeps the old single pass and is
 * counted. Origins: the 0x383E44 glow composite (truck lights, house smoke). */
static unsigned fixed2pass133,fixed2pass133_rejected;
static unsigned self130_packets;
static unsigned export_partial140,export_partial140_rows; static unsigned import_export141;   /* Claude 140: partial exports / rows */
static void finish_site_note(int line, uint64_t us) {
 for (unsigned i = 0; i < 48; i++) {
  if (finish_sites[i].line == line || finish_sites[i].line == 0) {
   finish_sites[i].line = line; finish_sites[i].calls++; finish_sites[i].us += us;
   if(us>finish_sites[i].max_us)finish_sites[i].max_us=us;return;
  }
 }
}
static void finish_sites_report(uint64_t frame) {
 fprintf(stderr, "PERF FINISH_SITES frame=%llu", (unsigned long long)frame);
 for (unsigned i = 0; i < 48 && finish_sites[i].line; i++) {
  if (finish_sites[i].calls)
   fprintf(stderr, " L%d=%u/%.3fms", finish_sites[i].line, finish_sites[i].calls, finish_sites[i].us / 1000.);
  /* Reset below after the separate maxima report. */
 }
 fprintf(stderr, " texture_wait_skipped=%llu texture_wait_kept=%llu texture_rect_exports_avoided=%u texture_subviews=%u fixed_dst130=%u self_sample130=%u fixed2pass133=%u fixed2pass133_rejected=%u export_partial140=%u/%u import_export141=%u", (unsigned long long)texture_wait_skips, (unsigned long long)texture_wait_kept, texture_rect_exports_avoided, texture_subviews, fixed_dst130, self130_packets, fixed2pass133, fixed2pass133_rejected, export_partial140, export_partial140_rows, import_export141);export_partial140=export_partial140_rows=import_export141=0;texture_rect_exports_avoided=0;texture_subviews=0;fixed_dst130=0;self130_packets=0;fixed2pass133=fixed2pass133_rejected=0;
 if(approx131[0].n){fprintf(stderr," APPROX131");for(unsigned i=0;i<16&&approx131[i].n;i++)fprintf(stderr," [%s k=%d fix=%06X n=%u]",approx131[i].dst?"dst":"src",approx131[i].k,(unsigned)approx131[i].fix,approx131[i].n);memset(approx131,0,sizeof approx131);}
 fprintf(stderr," PERF TEXVERSION110 versions=%llu pressure=%llu reclaimed_pages=%llu bytes=%u\n",(unsigned long long)texture_versions110,(unsigned long long)texture_pressure110,(unsigned long long)texture_reclaimed110,texture_bytes);
 texture_versions110=texture_pressure110=texture_reclaimed110=0;
 fprintf(stderr,"PERF TEXPATH112 update_inflight=%llu update_safe=%llu new_entry=%llu full_cache=%llu eviction_safe=%llu growth=%llu eviction_versions=%llu blocking=%llu cache_entries=%u enabled=%d\n",(unsigned long long)texture_paths112[0],(unsigned long long)texture_paths112[1],(unsigned long long)texture_paths112[2],(unsigned long long)texture_paths112[3],(unsigned long long)texture_paths112[4],(unsigned long long)texture_paths112[5],(unsigned long long)texture_paths112[6],(unsigned long long)texture_paths112[7],texture_count,texture_eviction112_enabled);
 memset(texture_paths112,0,sizeof texture_paths112);
 texture_wait_skips = texture_wait_kept = 0;
 fputc('\n', stderr);
 fprintf(stderr,"PERF FINISH144 frame=%llu complete_calls=%llu transfer_barrier_ms=%.3f transfer_barrier_max_ms=%.3f gxm_ms=%.3f gxm_max_ms=%.3f direct_calls=%llu direct_ms=%.3f direct_max_ms=%.3f nested_wall=1 site_max_ms=",
 (unsigned long long)frame,(unsigned long long)finish144.calls,
 finish144.barrier_us/1000.,finish144.barrier_max/1000.,finish144.gxm_us/1000.,finish144.gxm_max/1000.,
 (unsigned long long)finish144.direct_calls,finish144.direct_us/1000.,finish144.direct_max/1000.);
 for(unsigned i=0;i<48&&finish_sites[i].line;i++){
  if(finish_sites[i].calls)fprintf(stderr," L%d:%.3f",finish_sites[i].line,finish_sites[i].max_us/1000.);
  finish_sites[i].calls=0;finish_sites[i].us=finish_sites[i].max_us=0;
 }
 fputc('\n',stderr);memset(&finish144,0,sizeof finish144);
}
/* Claude (AUDIT_SYNC_CLAUDE.md): the full drain after the copy pass is
 * optional. Nothing after it relies on it: stream reuse, CPU access to target
 * pixels (export, import, COPY_CPU, present transfer, retire, snapshots) and
 * the next copy each call complete() first; it never advanced gpu_epoch, so
 * texture lifetimes do not depend on it; later scenes that sample the copy
 * destination are ordered on the GPU by the same context. Off by default:
 * the copy's GPU work then overlaps CPU work until the next drain. */
static int copy_drain_on=1;static unsigned copy_undrained;   /* 1: drain kept (84e4a06 deferred after c12: no frame gain) */
static void direct_finish(int line) {
 if(!live_scene_open)f273_flush();
 const uint64_t at = sceKernelGetProcessTimeWide();
 sceGxmFinish(ctx);
 end125_drained=end125_missed; /* this drain covers all preceding untracked submissions */
 const uint64_t elapsed=sceKernelGetProcessTimeWide()-at;
 finish_site_note(-line,elapsed);   /* negative: direct call, not complete() */
 finish144.direct_calls++;finish144.direct_us+=elapsed;if(elapsed>finish144.direct_max)finish144.direct_max=elapsed;
}
static void complete_site(int line){
 end_scene();f273_flush();WALL44_SCOPE(W44_FINISH,0);game_watch_note(SHO_W_FINISH,0,render161_watch_pc());
 uint32_t prof_ge=sho_prof_ge;sho_prof_ge=SHO_PROF_GXM_FINISH;
 uint64_t at=sceKernelGetProcessTimeWide();present127_transfer_barrier();
 const uint64_t barrier=sceKernelGetProcessTimeWide()-at;
 finish144.calls++;finish144.barrier_us+=barrier;if(barrier>finish144.barrier_max)finish144.barrier_max=barrier;
 at=sceKernelGetProcessTimeWide();sceGxmFinish(ctx);
 end125_drained=end125_missed; /* historical misses no longer need another Finish */
 resident_index_used95=resident_index_uploaded95=0;
 const uint64_t waited=sceKernelGetProcessTimeWide()-at;
 finish144.gxm_us+=waited;if(waited>finish144.gxm_max)finish144.gxm_max=waited;
 wait_us+=waited;finish_site_note(line,waited);if(!mixed.flushing)gpu_epoch++;
 sho_prof_ge=prof_ge;game_watch_note(SHO_W_FINISH_DONE,0,render161_watch_pc());
}
#define complete() complete_site(__LINE__)
#include "alias115.inc"   /* Claude: bounded alias dependency trace (diagnostic) */
#include "alias169.inc"   /* Claude 169: alias/import cost census (diagnostic) */
#include "alias282.inc"   /* Claude 282: mirror-room export reasons (diagnostic) */
#include "vis284.inc"   /* Claude 284: per-kind visible samples (diagnostic) */
#include "skip285.inc"   /* Claude 285: pass-drop A/B (diagnostic) */
#include "light287.inc"   /* Claude 287: flashlight price A/B (diagnostic) */
#include "light293.inc"   /* Claude 293 / D13: native flashlight from the game's markers */
#include "path174.inc"   /* Claude 174: draw path census (diagnostic) */
static sho_rect dirty_rect(const target_info *i){return (sho_rect){i->x0,i->y0,i->x1,i->y1};}
static void mark_target_dirty_body(target *t,sho_rect r);
#define mark_target_dirty(t,...) do{target *at_t_=(t);sho_rect at_r_=(__VA_ARGS__);sho_at(AT_WRITE,__LINE__,at_t_->addr,at_r_.y0,at_r_.y1,at_r_.x0,at_r_.x1,sho_at_state_flags(),(uint32_t)sho_at_prim,0,0);a169_mark_line=__LINE__;mark_target_dirty_body(at_t_,at_r_);}while(0)
static void mark_target_dirty_body(target *t,sho_rect r){
 /* Claude D3: a view ends at its PSP row end; the GPU clipped the rest */
 if(shared_parent(t)&&r.x1>(int)t->gw){shared_clipped++;r.x1=(int)t->gw;}
 if(shared_parent(t)&&r.y1>(int)t->gh){shared_clipped++;r.y1=(int)t->gh;}   /* Claude 283: and at its last row */
 target_info *i=&live_info[target_index(t)];if(r.x0>=r.x1||r.y0>=r.y1)return;
 copy150_write(t,r);
 a169_dirty_note(t->addr,r);a282_note_mark(t->addr,r,a169_mark_line);
 if(!i->dirty){i->x0=r.x0;i->y0=r.y0;i->x1=r.x1;i->y1=r.y1;}
 else{if(r.x0<i->x0)i->x0=r.x0;if(r.y0<i->y0)i->y0=r.y0;if(r.x1>i->x1)i->x1=r.x1;if(r.y1>i->y1)i->y1=r.y1;}
 i->dirty=1;
 shared_mirror_dirty(t,r);   /* Claude D3: the same pixels in a storage partner */
 uint64_t before98=gpu_coherence_serial++;target_write_serial[target_index(t)]=gpu_coherence_serial;
 if(prepared98_enabled()){
  const uint64_t ram=psp_mem_write_serial();
  if(sho_rows_own_write98(&row_proofs[target_index(t)],ram,before98,gpu_coherence_serial))prepared98_carried++;
  else prepared98_rejected++;
  uint64_t first,last;
  if(t->addr!=SG_SHADOW&&t->addr==canonical(t->addr)&&r.x0>=0&&r.y0>=0&&
     (unsigned)r.x1<=t->gw&&(unsigned)r.y1<=t->gh&&
     sho_rows_byte_envelope(t->addr,i->stride,i->fmt==3?4:2,
                            r.x0,r.x1,r.y0,r.y1,&first,&last)){
   for(unsigned k=0;k<nt;k++){
    sho_row_proof *p=&row_proofs[k];target *other=&targets[k];
    if(other==t||other->addr==SG_SHADOW||other->addr!=canonical(other->addr)||
       !p->valid||p->ram_serial!=ram||p->gpu_serial!=before98||p->last>other->gh)continue;
    const target_info *info=&live_info[k];
    if(sho_rows_disjoint_write(p,ram,before98,gpu_coherence_serial,
          other->addr,info->stride,other->gw,info->fmt==3?4:2,first,last))row_proof_disjoint_carried++;
    else row_proof_alias_rejected++;
   }
  }
 }
}
/* 00.47: readback origins. Each export records the calling line, target,
 * exported rows, the guest function published by the profiler and, for
 * access_memory, the guest range that caused it. Diagnostic only. */
static struct { int line; uint32_t target, fn, access_addr, access_bytes; unsigned calls, rows; uint64_t us; } export_sites[24];
static uint32_t export_access_addr, export_access_bytes;
static void export_site_note(int line, uint32_t target_addr, unsigned rows, uint64_t us) {
 const uint32_t fn = sho_prof_fn;
 for (unsigned i = 0; i < 24; i++) {
  if (!export_sites[i].calls || (export_sites[i].line == line && export_sites[i].target == target_addr && export_sites[i].fn == fn)) {
   if (!export_sites[i].calls) { export_sites[i].line = line; export_sites[i].target = target_addr; export_sites[i].fn = fn;
                                 export_sites[i].access_addr = export_access_addr; export_sites[i].access_bytes = export_access_bytes; }
   export_sites[i].calls++; export_sites[i].rows += rows; export_sites[i].us += us; return;
  }
 }
}
static void export_sites_report(uint64_t frame) {
 fprintf(stderr, "PERF EXPORT_SITES frame=%llu", (unsigned long long)frame);
 for (unsigned i = 0; i < 24 && export_sites[i].calls; i++)
  fprintf(stderr, " [L%d target=%08X fn=%08X access=%08X+%u calls=%u rows=%u ms=%.3f]", export_sites[i].line, export_sites[i].target,
          export_sites[i].fn, export_sites[i].access_addr, export_sites[i].access_bytes, export_sites[i].calls, export_sites[i].rows, export_sites[i].us / 1000.);
 memset(export_sites, 0, sizeof export_sites);
 fputc('\n', stderr);
}
static void export_target_body(target *t,int cpu_read);
static void export_target_site(target *t, int line,int cpu_read) {
 const target_info *info = &live_info[target_index(t)];
 const unsigned rows = info->dirty && t->addr != SG_SHADOW ? (unsigned)(info->y1 - info->y0) : 0;
 const uint64_t at = sceKernelGetProcessTimeWide();
 export_target_body(t,cpu_read);
 if (rows) export_site_note(line, t->addr, rows, sceKernelGetProcessTimeWide() - at);
}
#define export_target(t) export_target_site((t), __LINE__,0)
#define export_target_cpu145(t) export_target_site((t), __LINE__,1)
static struct {uint64_t calls,flush_us,scoped_us,fallback_us,copy_us,rows,pixels,ready,pending,unknown;} readback164;
static void export_rows_body(target *t,unsigned ry0,unsigned ry1,int cpu_read);
static void export_target_body(target *t,int cpu_read){
 const target_info *info=&live_info[target_index(t)];if(!info->dirty||t->addr==SG_SHADOW)return;
 export_rows_body(t,(unsigned)info->y0,(unsigned)info->y1,cpu_read);
}
/* Claude 140: export rows [ry0,ry1) of the dirty rectangle. When they are its
 * whole height the target becomes clean, as before; when they are a prefix or
 * a suffix the rectangle shrinks to the remaining rows and stays dirty. */
static void export_rows_body(target *t,unsigned ry0,unsigned ry1,int cpu_read){
 stencil_colour_ready(t);
 copy148_observe(t,C148_EXPORT);
 WALL44_SCOPE(W44_EXPORT,0);
 unsigned index=target_index(t);target_info *info=&live_info[index];if(!info->dirty||t->addr==SG_SHADOW)return;
 if(ry0<(unsigned)info->y0)ry0=info->y0;if(ry1>(unsigned)info->y1)ry1=info->y1;
 const int whole=ry0==(unsigned)info->y0&&ry1==(unsigned)info->y1;
 if(!whole&&ry0!=(unsigned)info->y0&&ry1!=(unsigned)info->y1){ry0=info->y0;ry1=info->y1;}   /* middle band: whole rectangle */
 if(ry0>=ry1)return;
 sho_at(AT_EXPORT,0,t->addr,(int)ry0,(int)ry1,info->x0,info->x1,(uint32_t)info->fmt,(uint32_t)info->stride,0,0);
 const int full=ry0==(unsigned)info->y0&&ry1==(unsigned)info->y1;
 /* CPU readback only needs the last fragment writer of this surface, not
    unrelated targets or display transfers. Flush queues first, then inspect
    the latest writer's proof. No global epoch advance or index reset here. */
 if(cpu_read){
  readback164.calls++;uint64_t flush164=sceKernelGetProcessTimeWide();
  end_scene();readback164.flush_us+=sceKernelGetProcessTimeWide()-flush164;
  sho_target_fence145 *f=&target_fences145[index];
  if(end125_gate&&f->address){
   WALL44_SCOPE(W44_FINISH,0);uint64_t at145=sceKernelGetProcessTimeWide();
   if(f->completed||*f->address==f->value)readback164.ready++;else readback164.pending++;
   CHECK(sho_target_fence_wait145(f));
   __sync_synchronize();uint64_t elapsed164=sceKernelGetProcessTimeWide()-at145;
   target_wait145_calls++;target_wait145_us+=elapsed164;readback164.scoped_us+=elapsed164;
  }else{target_wait145_fallbacks++;readback164.unknown++;uint64_t at164=sceKernelGetProcessTimeWide();complete();readback164.fallback_us+=sceKernelGetProcessTimeWide()-at164;}
 }else complete();
 uint64_t at=sceKernelGetProcessTimeWide();gpu_coherence_serial++;inside_access++;
 if(full)info->dirty=0;else{export_partial140++;export_partial140_rows+=ry1-ry0;}
 unsigned bpp=info->fmt==3?4:2,s=target_pitch(t);
 unsigned partners[4];const unsigned npartners=shared_partners(t,partners);
 for(unsigned y=ry0;y<ry1;y++){
  uint32_t address=t->addr+y*info->stride*bpp;
  uint64_t before=psp_mem_range_generation(address,t->gw*bpp);
  uint64_t partner_before[4];
  /* Claude 283: partner row oy = y - row shift; out of its rows: none */
  for(unsigned j=0;j<npartners;j++){const target *o=&targets[partners[j]];const int oy=(int)y-shared_shift_rows(t,o);partner_before[j]=oy>=0&&oy<(int)o->gh?psp_mem_range_generation(o->addr+oy*info->stride*bpp,o->gw*bpp):0;}
  unsigned char *row=psp_mem_ptr(t->addr+y*info->stride*bpp,t->gw*bpp);if(!row)continue;
  memcpy(cpu_row+info->x0*scale,(uint32_t*)t->pixels+(y*scale)*s+info->x0*scale,(info->x1-info->x0)*scale*4);
  if(scale==2)sho_pack_row2(row,cpu_row,info->x0,info->x1,info->fmt);
  else for(unsigned x=info->x0;x<(unsigned)info->x1;x++){uint32_t p=cpu_row[x*scale];uint32_t q=pack_rgba(p,info->fmt);memcpy(row+x*bpp,&q,bpp);}
  psp_mem_mark_write(t->addr+(y*info->stride+info->x0)*bpp,(info->x1-info->x0)*bpp);
  /* Do not hide a CPU write to a different column of a GPU-dirty row. */
  if(row_valid[index][y]&&before==row_generation[index][y])
   row_generation[index][y]=psp_mem_range_generation(address,t->gw*bpp);
  else row_valid[index][y]=0;
  /* Claude D3: a storage partner's current row stays current: these bytes are its own */
  for(unsigned j=0;j<npartners;j++){const unsigned o=partners[j];const target *ot=&targets[o];
   const int oy=(int)y-shared_shift_rows(t,ot);
   if(oy>=0&&oy<(int)ot->gh&&row_valid[o][oy]&&partner_before[j]==row_generation[o][oy]){row_generation[o][oy]=psp_mem_range_generation(ot->addr+oy*info->stride*bpp,ot->gw*bpp);shared_gen_refresh++;}}
 }
 inside_access--;if(!full){if(ry0==(unsigned)info->y0)info->y0=(int)ry1;else info->y1=(int)ry0;}
 info->generation=psp_mem_range_generation(t->addr,info->stride*t->gh*bpp);readbacks++;
 uint64_t copy164=sceKernelGetProcessTimeWide()-at;export_us+=copy164;
 if(cpu_read){readback164.copy_us+=copy164;readback164.rows+=ry1-ry0;readback164.pixels+=(uint64_t)(ry1-ry0)*(info->x1-info->x0);}
#if SHO_ALIAS115_TRACE
 /* Claude 130: during the first traced frame, the guest-memory image of each
    exported target (what a following CPU texture decode reads), RGB + alpha,
    named by the trace event index of this export. */
 if(sho_at_state==1&&sho_at_frame==0){static unsigned dumped;if(sho_at_n<8)dumped=0;if(dumped<40){dumped++;
  char path[160];unsigned w=t->gw,h=t->gh;unsigned char *rgb=malloc(w*3),*al=malloc(w);
  snprintf(path,sizeof path,"ux0:data/sho_native/snapexp-%08X-e%05u.ppm",t->addr,sho_at_n);FILE *f=fopen(path,"wb");
  snprintf(path,sizeof path,"ux0:data/sho_native/snapexp-%08X-e%05u-alpha.pgm",t->addr,sho_at_n);FILE *g=fopen(path,"wb");
  if(f&&g&&rgb&&al){fprintf(f,"P6\n%u %u\n255\n",w,h);fprintf(g,"P5\n%u %u\n255\n",w,h);inside_access++;
   for(unsigned y=0;y<h;y++){const unsigned char *row=psp_mem_ptr(t->addr+y*info->stride*bpp,w*bpp);
    for(unsigned x=0;x<w;x++){uint32_t q=0;if(row)memcpy(&q,row+x*bpp,bpp);q=unpack_rgba(q,info->fmt);rgb[x*3]=q;rgb[x*3+1]=q>>8;rgb[x*3+2]=q>>16;al[x]=q>>24;}
    fwrite(rgb,3,w,f);fwrite(al,1,w,g);}
   inside_access--;}
  if(f)fclose(f);if(g)fclose(g);free(rgb);free(al);}}
#endif
}
static uint64_t access158_calls,access158_pending,access158_independent,access158_alias_joins;
static void gpu_ram_copy_materialise(uint32_t addr,uint32_t bytes);
static void access_memory(uint32_t a,uint32_t bytes){
 if(!render155_consumer)sho_prim161_front_drain();
 sho_at(AT_CPU,0,0,0,0,0,0,a,bytes,inside_access,0);
 if(inside_access||!bytes)return;a=canonical(a);export_access_addr=a;export_access_bytes=bytes;
 gpu_ram_copy_materialise(a,bytes);   /* Claude 210: GPU-held transfer bytes first */
 access158_calls++;const int pending158=render155_pending&&!render155_consumer;
 access158_pending+=pending158;
 copy150_access(a,bytes);
 mixed_memory_barrier(a,bytes);
 /* Pending vertices have not yet entered the dirty rectangle; flush them
    conservatively before testing completed color writes. */
 if(batch_count&&active_target&&active_target->addr!=SG_SHADOW){target_info *i=&live_info[target_index(active_target)];uint64_t end=(uint64_t)active_target->addr+i->stride*active_target->gh*(i->fmt==3?4:2);if((uint64_t)a<end&&(uint64_t)a+bytes>active_target->addr)flush_batch();}
 /* Dirty rectangles belong to the producer and already include published
    packets. The consumer only submits their frozen GPU inputs. RAM reads
    outside these rectangles need no context lease; actual aliases still
    join before readback (including targets stored in guest RAM). */
 for(unsigned i=0;i<nt;i++){target *t=&targets[i];target_info *info=&live_info[i];if(t->addr==SG_SHADOW||!info->dirty)continue;
  if(sho_rect_hits_range(t->addr,info->stride,info->fmt==3?4:2,dirty_rect(info),a,bytes)){
   access158_alias_joins+=render155_pending&&!render155_consumer;
   render155_join();export_target_cpu145(t);
  }
 }
 access158_independent+=pending158&&render155_pending;
}
/* 00.48: the CPU texture path reads only the texture's own w x h texels
 * (psp_render_decode_level_padded walks w texels per row at the stride), but
 * access_memory was given the whole linear span stride*h. A texture kept in
 * the unused right margin of a render target (Origins: 04020780, columns
 * 480.. of target 04020000) spans every row of the target, so each frame the
 * span hit the GPU-dirty rows: full Finish, readback of 64 rows, a new
 * generation and therefore a CPU decode and upload again. For direct-colour,
 * unswizzled textures whose layout matches the target (same pitch, rows not
 * wrapping), test the texture rectangle against the dirty rectangle instead.
 * Anything else keeps the conservative span test. The barrier, batch flush
 * and mixed-queue handling are those of access_memory. */
static void access_texture(uint32_t a,const psp_tex_state *ts){
 sho_at(AT_CPU_TEX,0,0,0,ts->h,0,ts->w,a,(uint32_t)ts->stride,(uint32_t)ts->fmt,(uint32_t)ts->swizzled);
 const unsigned bpp=ts->fmt==3?4:2;const uint32_t span=ts->stride*ts->h*bpp;
 if(!inside_access)gpu_ram_copy_materialise(a,span);
 if(ts->fmt<0||ts->fmt>3||ts->swizzled||ts->w<=0||ts->h<=0||(unsigned)ts->w>ts->stride){access_memory(a,span);return;}
 if(inside_access||!span)return;a=canonical(a);export_access_addr=a;export_access_bytes=span;
 mixed_memory_barrier(a,span);
 if(batch_count&&active_target&&active_target->addr!=SG_SHADOW){target_info *i=&live_info[target_index(active_target)];uint64_t end=(uint64_t)active_target->addr+i->stride*active_target->gh*(i->fmt==3?4:2);if((uint64_t)a<end&&(uint64_t)a+span>active_target->addr)flush_batch();}
 const uint32_t pitch=ts->stride*bpp,row=(uint32_t)ts->w*bpp;
 for(unsigned i=0;i<nt;i++){target *t=&targets[i];target_info *info=&live_info[i];if(t->addr==SG_SHADOW||!info->dirty)continue;
  const unsigned tbpp=info->fmt==3?4:2;
  const int span_hit=sho_rect_hits_range(t->addr,info->stride,tbpp,dirty_rect(info),a,span);
  if(!span_hit)continue;
  if(tbpp==bpp&&info->stride*tbpp==pitch&&a>=t->addr){
   const uint32_t off=a-t->addr,ty0=off/pitch,cx0=off%pitch;
   if(cx0+row<=pitch){
    const sho_rect r=dirty_rect(info);
    const int hit=ty0<(uint32_t)r.y1&&ty0+(uint32_t)ts->h>(uint32_t)r.y0&&cx0<(uint32_t)r.x1*bpp&&cx0+row>(uint32_t)r.x0*bpp;
    if(!hit){texture_rect_exports_avoided++;continue;}
   }
  }
  /* 00.49: report the actual geometry of the first exports from this path. */
  {static unsigned reported;if(reported<8){reported++;const sho_rect r=dirty_rect(info);
   fprintf(stderr,"TEXRECT49 tex=%08X fmt=%d stride=%u w=%d h=%d swz=%d target=%08X tfmt=%d tstride=%u gw=%u gh=%u dirty=%d,%d-%d,%d pitch=%u row=%u\n",
           a,ts->fmt,(unsigned)ts->stride,ts->w,ts->h,ts->swizzled,t->addr,info->fmt,(unsigned)info->stride,(unsigned)t->gw,(unsigned)t->gh,r.x0,r.y0,r.x1,r.y1,(unsigned)pitch,(unsigned)row);}}
  export_target(t);
 }
}
#include "alias171.inc"   /* Claude 171: GPU alias resolve */
static void resolve_rows(target *t,unsigned y0,unsigned y1){
 sho_at(AT_RESOLVE,0,t->addr,(int)y0,(int)y1,0,0,0,0,0,0);
 uint64_t at=sceKernelGetProcessTimeWide();resolve_calls++;
 target_info *own=&live_info[target_index(t)];unsigned bpp=own->fmt==3?4:2;
 for(unsigned k=0;k<nt;k++)if(&targets[k]!=t&&targets[k].addr!=SG_SHADOW&&live_info[k].dirty){
  target_info *i=&live_info[k];
  overlap64_pairs++;overlap64_rows_avoided+=y1-y0;
  if(sho_rects_overlap64(targets[k].addr,i->stride,i->fmt==3?4:2,dirty_rect(i),
      t->addr,own->stride,bpp,(sho_rect){0,(int)y0,(int)t->gw,(int)y1})){
   /* Claude 140: rows of targets[k] whose bytes meet [lo,hi) of t's rows. */
   const uint64_t lo=(uint64_t)t->addr+(uint64_t)y0*own->stride*bpp,hi=(uint64_t)t->addr+(uint64_t)y1*own->stride*bpp;
   const uint64_t kp=(uint64_t)i->stride*(i->fmt==3?4:2),kb=targets[k].addr;
   const uint64_t r0=lo>kb?(lo-kb)/kp:0,r1=hi>kb?(hi-kb+kp-1)/kp:0;
   const unsigned e0=(unsigned)(r0<(uint64_t)i->y0?(uint64_t)i->y0:r0),e1=(unsigned)(r1>(uint64_t)i->y1?(uint64_t)i->y1:r1);
   /* Claude D3: a storage partner's pixels are already in t; only rows that
      an import would rewrite from RAM need them exported first */
   if(shared_pair(t,&targets[k])){const int sr=shared_shift_rows(t,&targets[k]),t0=(int)e0+sr,t1=(int)e1+sr;   /* Claude 283: in t's rows */
    if(shared_rows_current(t,t0>0?(unsigned)t0:0u,t1>0?(unsigned)t1:0u)){shared_resolve_skips++;continue;}shared_resolve_exports++;export_rows_body(&targets[k],e0,e1,0);continue;}
   if(!alias171_plan(t,&targets[k],e0,e1)){
    const uint64_t at169=sceKernelGetProcessTimeWide();
    export_rows_body(&targets[k],e0,e1,0);
    a169_pair_note(t->addr,targets[k].addr,e0,e1,sceKernelGetProcessTimeWide()-at169);
   }
  }
 }
 resolve_us+=sceKernelGetProcessTimeWide()-at;
}
extern int sho_expand72_ok;void sho_expand2_rows72(uint32_t*,uint32_t*,const uint32_t*,unsigned);static uint64_t expand72_rows;
static void import_target_rows_at(target *t,unsigned y0,unsigned y1,int line169){
 B15_SCOPE(B15_IMPORT);
 f273_note_write(t->pixels,4u);
 copy148_observe(t,C148_IMPORT);
 WALL44_SCOPE(W44_IMPORT,0);
 const uint64_t at169=sceKernelGetProcessTimeWide();
 sho_at(AT_IMPORT,0,t->addr,(int)y0,(int)y1,0,0,(uint32_t)import_rows_count,0,0,0);
 unsigned index=target_index(t);target_info *info=&live_info[index];unsigned bpp=info->fmt==3?4:2;
 if(y1>t->gh)y1=t->gh;if(y0>=y1)return;
 a169_import *n169=a169_import_slot(line169,t->addr);if(n169)n169->calls++;
 uint64_t coherence_at=sceKernelGetProcessTimeWide();coherence_calls++;
 if(sho_rows_proved(&row_proofs[index],psp_mem_write_serial(),gpu_coherence_serial,y0,y1)){
  coherence_hits++;coherence_rows_skipped+=y1-y0;
  coherence_us+=sceKernelGetProcessTimeWide()-coherence_at;
  if(n169){n169->proved++;n169->us+=sceKernelGetProcessTimeWide()-at169;}return;
 }
 if(n169){const sho_row_proof *p169=&row_proofs[index];
  if(!p169->valid)n169->invalid++;else if(p169->ram_serial!=psp_mem_write_serial())n169->ram++;
  else if(p169->gpu_serial!=gpu_coherence_serial)n169->gpu++;else n169->range++;}
 {const int saved169=a169_import_line;a169_import_line=line169;const uint64_t r169=sceKernelGetProcessTimeWide();
  /* Claude 171: a pass on the GPU ends the open scene; end it before the
     proof inputs are read, so flushed draws do not stale the new proof. */
  const int gpu171=alias171_possible(t,y0,y1);if(gpu171)end_scene();
  alias171_collect=gpu171;resolve_rows(t,y0,y1);alias171_collect=0;
  if(n169){n169->resolves++;n169->resolve_us+=sceKernelGetProcessTimeWide()-r169;}a169_import_line=saved169;}
 /* If a CPU write outside the dirty columns changed a row, preserve the GPU
    columns in RAM before merging it back. Ordinary untouched GPU rows stay.
    Claude 141: only rows inside the dirty rectangle hold GPU-only pixels;
    a changed row outside it (Origins: 0404C000 rows 272-273, which alias the
    display 040D4000) is simply imported. The changed rows are exported, as a
    prefix/suffix of the rectangle when they are one, else the whole of it. */
 if(info->dirty){
  const unsigned dy0=y0>(unsigned)info->y0?y0:(unsigned)info->y0,dy1=y1<(unsigned)info->y1?y1:(unsigned)info->y1;
  unsigned c0=UINT_MAX,c1=0;
  for(unsigned y=dy0;y<dy1;y++)
   if(!row_valid[index][y]||row_generation[index][y]!=psp_mem_range_generation(t->addr+y*info->stride*bpp,t->gw*bpp)){if(c0==UINT_MAX)c0=y;c1=y+1;}
  if(c0!=UINT_MAX){import_export141++;if(n169)n169->exported_rows+=c1-c0;export_rows_body(t,c0,c1,0);}
 }
 const uint64_t prepared_ram=psp_mem_write_serial(),resolved_gpu=gpu_coherence_serial;
 inside_access++;uint64_t at=sceKernelGetProcessTimeWide();unsigned s=target_pitch(t);int copied=0;const uint64_t rows169=import_rows_count;
 for(unsigned y=y0;y<y1;y++){
   uint64_t gen=psp_mem_range_generation(t->addr+y*info->stride*bpp,t->gw*bpp);
   if(row_valid[index][y]&&gen==row_generation[index][y])continue;
   if(!copied){stencil_colour_ready(t);copy150_write(t,(sho_rect){0,y0,t->gw,y1});const uint64_t d169=sceKernelGetProcessTimeWide();complete();if(n169){n169->drains++;n169->drain_us+=sceKernelGetProcessTimeWide()-d169;}copied=1;}
   probe167_before_write(t,2); /* Last chance after existing complete, before CPU row upload. */
   const unsigned char *row=psp_mem_ptr(t->addr+y*info->stride*bpp,t->gw*bpp);
   /* 00.72: 8888 rows straight into both target rows with NEON (expand72.c). */
   if(scale==2&&info->fmt==3&&row&&sho_expand72_ok&&t->w==2*t->gw){uint32_t *d0=(uint32_t*)t->pixels+(y*2)*s;sho_expand2_rows72(d0,d0+s,(const uint32_t*)row,t->gw);expand72_rows++;}
   else{
   if(scale==2)sho_expand_row2(cpu_row,row,t->gw,info->fmt);
   else for(unsigned x=0;x<t->gw;x++){uint32_t raw=0;if(row)memcpy(&raw,row+x*bpp,bpp);uint32_t p=unpack_rgba(raw,info->fmt);for(int dx=0;dx<scale;dx++)cpu_row[x*scale+dx]=p;}
   for(int dy=0;dy<scale;dy++)memcpy((uint32_t*)t->pixels+(y*scale+dy)*s,cpu_row,t->w*4);
   }
   row_valid[index][y]=1;row_generation[index][y]=gen;import_rows_count++;
 }
 /* Claude 171: after the CPU rows, so the GPU pass is not overwritten. */
 if(copied)stencil_colour_written_region(t,(sho_rect){0,y0,t->gw,y1});
 alias171_run();
 sho_at(AT_IMPORTED,0,t->addr,(int)y0,(int)y1,0,0,(uint32_t)import_rows_count,(uint32_t)copied,0,0);
 if(copied){info->valid=1;uploads++;}import_us+=sceKernelGetProcessTimeWide()-at;
 inside_access--;
 /* complete() can flush a pending batch and introduce a dirty alias after
    resolution. Do not certify that newly changed ownership as already checked. */
 sho_rows_prove_stable(&row_proofs[index],prepared_ram,resolved_gpu,
                      psp_mem_write_serial(),gpu_coherence_serial,y0,y1);
 coherence_us+=sceKernelGetProcessTimeWide()-coherence_at;
 if(n169){n169->copied_rows+=(unsigned)(import_rows_count-rows169);n169->us+=sceKernelGetProcessTimeWide()-at169;}
}
#define import_target_rows(t,y0,y1) import_target_rows_at((t),(y0),(y1),__LINE__)
static void import_target(target *t){import_target_rows(t,0,t->gh);}
static void shared_release_children(target *parent);
/* Claude 259b: live targets that bind the shared depth (all of them unless a
 * fallback) never use their private DF32 plane, 4 bytes per 2x pixel (up to
 * 8 MB per target, ~40 MB in all). They point it at one scratch surface
 * outside the block table; a target that really draws with its own depth
 * gets a real plane on first use (target_materialize_depth259). Stencil stays
 * per target: the shared attachment uses it. */
static void *lazy_depth259;static uint64_t lazy_depth_saved259,lazy_depth_live259,lazy_depth_materialized259,lazy_depth_late_fail259;
static int lazy_depth_on259=1;
#define LAZY_DEPTH259_BYTES (2048u*1024u*4u)
static int target_depth_lazy259(const target *t){return lazy_depth259&&t->depth==lazy_depth259;}
static void target_ds_init259(target *t,void *depth){
 unsigned stride=sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds);
 CHECK(sceGxmDepthStencilSurfaceInit(&t->ds,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,stride,depth,t->stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(&t->ds,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(&t->ds,0);
 sceGxmDepthStencilSurfaceSetForceStoreMode(&t->ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 t->depth=depth;
}
static void target_lazy_depth259(target *t){
 if(!lazy_depth_on259||t->addr==SG_SHADOW||!t->depth||(uint64_t)t->ds_bytes*4>LAZY_DEPTH259_BYTES)return;
 if(!lazy_depth259){
  SceUID uid=sceKernelAllocMemBlock("sho_lazy_depth",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,LAZY_DEPTH259_BYTES,NULL);
  if(uid<0){lazy_depth_on259=0;fprintf(stderr,"LAZY DEPTH259 disabled rc=%08X\n",(unsigned)uid);return;}
  CHECK(sceKernelGetMemBlockBase(uid,&lazy_depth259));CHECK(sceGxmMapMemory(lazy_depth259,LAZY_DEPTH259_BYTES,SCE_GXM_MEMORY_ATTRIB_RW));
 }
 for(unsigned j=persistent_blocks;j<nb;j++)if(blocks[j].base==t->depth){
  CHECK(sceGxmUnmapMemory(blocks[j].base));CHECK(sceKernelFreeMemBlock(blocks[j].uid));gpu_bytes-=blocks[j].bytes;lazy_depth_saved259+=blocks[j].bytes;
  memmove(blocks+j,blocks+j+1,(nb-j-1)*sizeof *blocks);memmove(block_role+j,block_role+j+1,(nb-j-1)*sizeof *block_role);memmove(block_ra+j,block_ra+j+1,(nb-j-1)*sizeof *block_ra);nb--;
  target_ds_init259(t,lazy_depth259);lazy_depth_live259++;return;
 }
}
/* A real private plane, before any scene or texture reads the target's own depth. */
static void target_materialize_depth259(target *t){
 if(!target_depth_lazy259(t))return;
 void *d=alloc_gpu_try(t->ds_bytes*4,"private-depth-late",t->addr,0);
 if(!d){lazy_depth_late_fail259++;return;}
 target_ds_init259(t,d);lazy_depth_materialized259++;if(lazy_depth_live259)lazy_depth_live259--;
}
static void retire_target(target *t){
 if(target_depth_lazy259(t)){t->depth=NULL;if(lazy_depth_live259)lazy_depth_live259--;}
 shared_release_children(t);   /* Claude D3: children leave this storage first */
 target_depth_surfaces[target_index(t)]=NULL;
 if(copy150.dst==t)copy150.valid=0;
 copy148_observe(t,C148_RETIRE);
 complete();probe167_before_write(t,5);CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 stencil_forget(t);
 sho_target_fence_invalidate145(&target_fences145[target_index(t)]);
 CHECK(sceGxmDestroyRenderTarget(t->rt));
 void *owned[3]={t->pixels,t->depth,t->stencil};
 for(unsigned k=0;k<3;k++)for(unsigned j=persistent_blocks;j<nb;j++)if(blocks[j].base==owned[k]){
  CHECK(sceGxmUnmapMemory(blocks[j].base));CHECK(sceKernelFreeMemBlock(blocks[j].uid));gpu_bytes-=blocks[j].bytes;
  memmove(blocks+j,blocks+j+1,(nb-j-1)*sizeof *blocks);memmove(block_role+j,block_role+j+1,(nb-j-1)*sizeof *block_role);memmove(block_ra+j,block_ra+j+1,(nb-j-1)*sizeof *block_ra);nb--;break;
 }
 if(shared_in_table(t)){storage_parent[target_index(t)]=0;storage_base[target_index(t)]=NULL;}
}
/* Claude 200: live-target retirement. c98: every new guest framebuffer address
 * got a 2048x1024 target (8 MiB CDRAM colour + ~10 MiB depth/stencil) that was
 * never released, until sceKernelAllocMemBlock failed at the 8th address.
 * Before a NEW address is allocated, if the table is full or free CDRAM would
 * drop below the margin, the least recently used live target unused for at
 * least RETIRE200_MIN_AGE presented frames and not protected (shadow, active,
 * fog mask, present slots, pending copy/alias/model work) is exported to guest
 * VRAM and retired with the existing export_target()+retire_target(), and the
 * new target takes ITS index, so no per-index table shifts. */
#define RETIRE200_MIN_AGE 120u
#define RETIRE200_MARGIN (4u*1024u*1024u)
static uint64_t target_last_use200[MAX_TARGET];
static uint64_t retire200_count,retire200_cdram,retire200_user,retire200_none;
static int target_protected200(target *t);   /* target_retire200.inc: needs present/fog state */
/* need_cdram: 32-bit colour; need_user: 4-byte depth + 1-byte stencil (user RAM). */
static unsigned retire200_victim(uint32_t need_cdram,uint32_t need_user){
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};
 const int known=!sceKernelGetFreeMemorySize(&m);
 const int short_cdram=known&&m.size_cdram<need_cdram+RETIRE200_MARGIN,short_user=known&&m.size_user<need_user+RETIRE200_MARGIN;
 if(nt<MAX_TARGET&&!short_cdram&&!short_user)return MAX_TARGET;
 unsigned best=MAX_TARGET;uint64_t best_age=0;
 for(unsigned i=0;i<nt;i++){
  const uint64_t age=frame_count-target_last_use200[i];
  if(age>=RETIRE200_MIN_AGE&&age>best_age&&!target_protected200(&targets[i])){best=i;best_age=age;}
 }
 if(best==MAX_TARGET){retire200_none++;fprintf(stderr,"RETIRE200 none_eligible targets=%u free_cdram=%u free_user=%u need_cdram=%u need_user=%u\n",nt,(unsigned)m.size_cdram,(unsigned)m.size_user,need_cdram,need_user);}
 return best;
}
static void retire200(unsigned index,uint32_t replacement){
 target *v=&targets[index];
 SceKernelFreeMemorySizeInfo before={.size=sizeof before},after={.size=sizeof after};sceKernelGetFreeMemorySize(&before);
 const uint32_t old=v->addr;const uint64_t age=frame_count-target_last_use200[index];
 export_target(v);retire_target(v);
 sceKernelGetFreeMemorySize(&after);
 const uint32_t cdram=after.size_cdram-before.size_cdram,user=after.size_user-before.size_user;
 retire200_count++;retire200_cdram+=cdram;retire200_user+=user;
 fprintf(stderr,"RETIRE200 index=%u address=%08X age_frames=%llu freed_cdram=%u freed_user=%u free_cdram=%u for=%08X retired=%llu\n",
  index,old,(unsigned long long)age,cdram,user,(unsigned)after.size_cdram,replacement,(unsigned long long)retire200_count);
}
/* Claude 204: live targets sized by the guest rows actually used. c99: the
 * Sanitarium MommasRoom pass draws four 1024x64 16-bit strips (04020000,
 * 04040000, 04060000, 04080000, scissor rows 0..63 on the desktop trace) and
 * each got 512 rows = 2048x1024 at 2x, 8 MiB CDRAM + 10 MiB user, until CDRAM
 * ran out with all eight targets in use. A target is now created with the
 * rows the current scissor reaches (bottom edge, so a nonzero y origin is
 * covered), rounded up to 16 rows, and the old 512/VRAM-end bound stays the
 * maximum. Rows the guest later needs beyond that grow the target here, at
 * the same ownership boundary as a stride or format change: join, export the
 * dirty rows to guest VRAM, retire, re-create taller at the SAME index; the
 * cleared row validity re-imports those rows on the next use. Readers that
 * want more rows than a target has (a texture at its start or inside it, a
 * copy source) take the existing guest-memory path that frame and record the
 * rows in want204, applied on the target's next live_target. Targets never
 * shrink while they live; an unknown scissor keeps the old maximum. */
static unsigned target_want204[MAX_TARGET];
static uint64_t grow204_count,grow204_rows,want204_fallbacks;
/* Cost of re-creating a live target for a view change (stride/format) or a
 * growth: export of its dirty rows, retire (GXM destroy, block free), init. */
static uint64_t view_switch_count,view_switch_export_us,view_switch_retire_us,view_switch_init_us;
static unsigned rows_max204(uint32_t address,uint32_t stride,int fmt){
 unsigned height=512,bpp=fmt==3?4:2;
 if(address>=PSP_VRAM_BASE && address<PSP_VRAM_BASE+PSP_VRAM_SIZE){unsigned max=(PSP_VRAM_BASE+PSP_VRAM_SIZE-address)/(stride*bpp);if(height>max)height=max;}
 return height;
}
static unsigned rows_round204(unsigned need,unsigned max){
 if(!need||need>max)return max;
 need=(need+15u)&~15u;return need>max?max:need;
}
/* Bottom row of the current scissor (inclusive corners), 0 = unknown. */
static unsigned scissor_rows204(void){return sc[3]>=0&&sc[3]>=sc[1]?(unsigned)sc[3]+1u:0u;}
/* Claude 206: the rows each guest view (address, stride, format) has needed,
 * kept when the view's target is re-created. c101 SA_2_Mezzanine_D and
 * TH_1_Auditorium switch 0404C000/04170000 between a 512-stride 32-bit frame
 * and a 1024-stride 16-bit image every frame; each switch re-creates the
 * target, which then started from the scissor again (272 and 160 rows), so
 * the 512x512 texture reads of those frames went to the CPU decoder every
 * frame (about 64 and 160 ms) and the target grew again. */
#define VIEW_ROWS_ENTRIES 32u
static struct {uint32_t address,stride;int fmt;unsigned rows;} view_rows[VIEW_ROWS_ENTRIES];
static unsigned view_rows_next;
static unsigned remembered_view_rows(uint32_t address,uint32_t stride,int fmt){
 for(unsigned i=0;i<VIEW_ROWS_ENTRIES;i++)if(view_rows[i].rows&&view_rows[i].address==address&&view_rows[i].stride==stride&&view_rows[i].fmt==fmt)return view_rows[i].rows;
 return 0;
}
static void remember_view_rows(uint32_t address,uint32_t stride,int fmt,unsigned rows){
 for(unsigned i=0;i<VIEW_ROWS_ENTRIES;i++)if(view_rows[i].rows&&view_rows[i].address==address&&view_rows[i].stride==stride&&view_rows[i].fmt==fmt){if(rows>view_rows[i].rows)view_rows[i].rows=rows;return;}
 view_rows[view_rows_next]=(typeof(view_rows[0])){address,stride,fmt,rows};view_rows_next=(view_rows_next+1)%VIEW_ROWS_ENTRIES;
}
/* A reader needs rows [0,rows) of t that t does not have yet. */
static void want_rows204(target *t,unsigned rows){
 const unsigned index=target_index(t);const target_info *info=&live_info[index];
 const unsigned max=rows_max204(t->addr,info->stride,info->fmt);if(rows>max)rows=max;
 remember_view_rows(t->addr,info->stride,info->fmt,rows);
 if(rows>t->gh&&rows>target_want204[index]){target_want204[index]=rows;fprintf(stderr,"EXTENT204 want address=%08X rows=%u have=%u\n",t->addr,rows,t->gh);}
 want204_fallbacks++;
}
/* Claude 207: a view the guest stopped drawing (same address, other stride or
 * format) is parked instead of destroyed. c103 measured a view switch at
 * about 100 ms: export 7, retire (GXM destroy, block free) 19, re-create 75;
 * SA_2_Mezzanine_D and TH_1_Auditorium switch four times per frame. A parked
 * target keeps its GXM objects and memory; its address carries
 * VIEW_PARKED_BIT, so get_target, the display search, texture lookups and
 * every address-range overlap test skip it. It is exported (clean) before
 * parking; its rows stay generation-checked, so rows the active view later
 * exported are re-imported when it returns. Parked views age like any target
 * and retire200 reclaims them under memory pressure. */
#define VIEW_PARKED_BIT 0x80000000u
static uint64_t view_park_count,view_unpark_count;
/* Park without a drain: the caller has proved no queued work names t other
   than GPU-ordered scenes (submitted, not active, not protected). */
static void park_view_queued(target *t){
 if(copy150.dst==t)copy150.valid=0;
 copy148_observe(t,C148_RETIRE);
 const unsigned index=target_index(t);
 t->addr|=VIEW_PARKED_BIT;row_proofs[index]=(sho_row_proof){0};gpu_coherence_serial++;resident_layout181++;view_park_count++;
}
static void park_view(target *t){
 if(active_target==t||target_protected200(t))complete();   /* queued work naming this target finishes first */
 park_view_queued(t);
}
static target *find_parked_view(uint32_t address,uint32_t stride,int fmt){
 for(unsigned i=0;i<nt;i++)if(targets[i].addr==(address|VIEW_PARKED_BIT)&&live_info[i].stride==stride&&live_info[i].fmt==fmt)return &targets[i];
 return NULL;
}
static void unpark_view(target *t){
 const unsigned index=target_index(t);
 t->addr&=~VIEW_PARKED_BIT;row_proofs[index]=(sho_row_proof){0};gpu_coherence_serial++;resident_layout181++;
 target_last_use200[index]=frame_count;view_unpark_count++;
}
/* Claude 209: a view switch moves the guest bytes on the GPU instead of
 * through guest RAM. c106 SA_2_Mezzanine_D / TH_1_Auditorium, flashlight on:
 * 0404C000 and 04170000 alternate between an 8888 512-stride and an RGB565
 * 1024-stride view (the same 2048-byte rows) several times per frame; each
 * switch exported the view (sceGxmFinish + readback, about 21 ms for
 * 0404C000) and the returning view re-imported the rows from RAM (another
 * drain + upload): 14 full Finishes per frame, frames 250 ms against 50 ms
 * with the flashlight off. When the new view b is already parked, tall
 * enough and clean, the outgoing view a's dirty rows are converted into b
 * by the alias171 pass (export + import semantics bit for bit: top-left
 * sample packed to the guest format, unpacked to every sample), GPU-ordered
 * after a's submitted scenes. b becomes the live dirty owner of those rows;
 * a is parked clean, superseded. RAM is written only when something reads
 * it, by b's export, like any dirty live target.
 * Whole rows are converted, so b's rows are fully initialised: each of a's
 * rows must be stamped valid at the current RAM generation (the rest of the
 * row equals RAM), or, never imported, lie inside a full-width dirty
 * rectangle; a row stamped at an older generation (a CPU write since) keeps
 * the export path.
 * b's converted rows are stamped valid at the current RAM generation (a GPU
 * baseline, not a claim RAM holds the image); a later CPU write changes the
 * generation and takes the existing merge path. Anything else - same texel
 * size, other pitch, b dirty, a protected or with queued non-scene work, a
 * stale row, another dirty owner over a's rows, b too short - keeps the
 * export path. Row proofs of both are reset by park/unpark. */
static uint64_t view_transfer_count,view_transfer_rows,view_transfer_us;
static unsigned view_transfer_reject[8];   /* gate, texel_size, pitch, dest_dirty, protected, rows, stale_row, other_owner */
static int view_transfer_on_gpu(target *a,target *b){
 const unsigned ia=target_index(a),ib=target_index(b);
 target_info *ai=&live_info[ia],*bi=&live_info[ib];
 const unsigned bpa=ai->fmt==3?4:2,bpb=bi->fmt==3?4:2,pitch=ai->stride*bpa;
 if(!alias171_ok||!alias171_enabled){view_transfer_reject[0]++;return 0;}
 if(bpa==bpb){view_transfer_reject[1]++;return 0;}
 if(bi->stride*bpb!=pitch){view_transfer_reject[2]++;return 0;}
 if(bi->dirty){view_transfer_reject[3]++;return 0;}
 end_scene();   /* a's draws are submitted; the conversion is ordered after them */
 if(active_target==a||target_protected200(a)){view_transfer_reject[4]++;return 0;}
 const int moved=ai->dirty;unsigned y0=0,y1=0;
 if(moved){
  y0=(unsigned)ai->y0;y1=(unsigned)ai->y1;
  if(y1>b->gh||y1>a->gh||y0>=y1){
   /* c107: 0404C000's 8888 frame is dirty in rows 0..272, its 565 view was
      made with the 128 scissor rows; every switch exported. The view grows
      once on its next return (remembered per view, as want204 does). */
   if(y1>b->gh&&y1<=a->gh&&y1<=rows_max204(a->addr,bi->stride,bi->fmt)){
    remember_view_rows(a->addr,bi->stride,bi->fmt,y1);
    if(y1>target_want204[ib])target_want204[ib]=y1;
   }
   view_transfer_reject[5]++;return 0;
  }
  /* a row stamped at a generation RAM no longer has (a CPU write since)
     takes the merge path; a row never imported is whole only when the
     dirty rectangle spans it */
  const int full_width=ai->x0<=0&&(unsigned)ai->x1>=a->gw;
  for(unsigned y=y0;y<y1;y++){
   const int stamped=row_valid[ia][y];
   if(stamped?row_generation[ia][y]!=psp_mem_range_generation(a->addr+y*pitch,pitch):!full_width){view_transfer_reject[6]++;return 0;}
  }
  const sho_rect rows={0,(int)y0,(int)a->gw,(int)y1};
  /* Claude D3: a storage partner's dirty pixels inside the moved rows travel
     with them: a partner of a holds them in a's storage; a partner of b has
     them in b's storage and an older write is replaced by a's rows. */
  unsigned moved_partners[4],nmoved=0;
  for(unsigned j=0;j<nt;j++){target *o=&targets[j];const target_info *oi=&live_info[j];
   if(o==a||o==b||o->addr==SG_SHADOW||(o->addr&VIEW_PARKED_BIT)||!oi->dirty)continue;
   if(sho_rects_overlap64(o->addr,oi->stride,oi->fmt==3?4:2,dirty_rect(oi),a->addr,ai->stride,bpa,rows)){
    /* Claude 283: a partner rows apart has other row numbers: foreign */
    const int partner=(shared_pair(a,o)&&!shared_shift_rows(a,o))||(shared_pair(b,o)&&!shared_shift_rows(b,o)&&target_write_serial[j]<target_write_serial[ia]);
    if(partner&&oi->y0>=(int)y0&&oi->y1<=(int)y1&&nmoved<4){moved_partners[nmoved++]=j;continue;}
    view_transfer_reject[7]++;return 0;
   }
  }
  alias171_draw(b,bi->fmt,a,ai->fmt,0,y0,y1,0,a->gw);
  ai->dirty=0;
  for(unsigned j=0;j<nmoved;j++){live_info[moved_partners[j]].dirty=0;shared_transfer_moves++;}
 }
 park_view_queued(a);
 unpark_view(b);
 if(moved){
  mark_target_dirty_body(b,(sho_rect){0,(int)y0,(int)b->gw,(int)y1});
  for(unsigned y=y0;y<y1;y++){row_valid[ib][y]=1;row_generation[ib][y]=psp_mem_range_generation(b->addr+y*pitch,pitch);}
  view_transfer_rows+=y1-y0;
 }
 view_transfer_count++;
 return 1;
}
#include "shared_storage_life.inc"
static target *live_target_rows(uint32_t address,uint32_t stride,int fmt,unsigned need){
 game_watch_note(SHO_W_TARGET,address,render161_watch_pc());
 address=canonical(address);target *t=get_target(address);
 if(t)target_last_use200[target_index(t)]=frame_count;
 {const unsigned remembered=remembered_view_rows(address,stride,fmt);if(remembered>need)need=remembered;}
 int same=t&&live_info[target_index(t)].stride==stride&&live_info[target_index(t)].fmt==fmt;
 if(same){
  const unsigned want=target_want204[target_index(t)];if(want>need)need=want;
  if(need<=t->gh||t->gh>=rows_max204(address,stride,fmt))return t;
 }
 /* Cached dimensions/format are immutable during submission. Allocation,
    retirement and resource mutation still require exclusive ownership. */
 render155_join();
 /* Width 512 clipped stride-1024 geometry and cannot contain its right crop. */
 if(!stride||stride>2048)game_fatal("target stride unsupported",stride);
 unsigned width=stride;
 /* PSP VRAM cannot contain more rows than its address range permits. */
 const unsigned max=rows_max204(address,stride,fmt);
 if(!max)game_fatal("target dimensions",address);
 unsigned height=rows_round204(need,max);
 int switched=0;
 if(t&&!same){
  switched=1;
  /* View change: park the current view, then reuse a parked view of the new
     stride/format when there is one; a too-short one grows below. */
  view_switch_count++;
  target *parked=find_parked_view(address,stride,fmt);
  /* Claude 209: a parked view tall enough takes the bytes on the GPU. */
  if(parked&&(parked->gh>=height||parked->gh>=max)){
   const uint64_t at=sceKernelGetProcessTimeWide();
   if(view_transfer_on_gpu(t,parked)){view_transfer_us+=sceKernelGetProcessTimeWide()-at;shared_adopt_children(parked);return parked;}
  }
  uint64_t at=sceKernelGetProcessTimeWide();export_target(t);view_switch_export_us+=sceKernelGetProcessTimeWide()-at;
  park_view(t);
  parked=find_parked_view(address,stride,fmt);
  if(parked){
   unpark_view(parked);
   if(parked->gh>=height||parked->gh>=max){shared_adopt_children(parked);return parked;}
   t=parked;same=1;
  }else t=NULL;
 }
 unsigned index;
 if(t){
  index=target_index(t);
  if(same){if(height<t->gh)height=t->gh;grow204_count++;grow204_rows+=height-t->gh;
   fprintf(stderr,"EXTENT204 grow address=%08X rows=%u->%u need=%u\n",address,t->gh,height,need);}
  else target_want204[index]=0;
  uint64_t at=sceKernelGetProcessTimeWide();export_target(t);view_switch_export_us+=sceKernelGetProcessTimeWide()-at;
  at=sceKernelGetProcessTimeWide();retire_target(t);view_switch_retire_us+=sceKernelGetProcessTimeWide()-at;
 }
 else{
  const unsigned victim=retire200_victim(width*scale*height*scale*4u,width*scale*height*scale*5u);
  if(victim<MAX_TARGET){retire200(victim,address);index=victim;}
  else{if(nt==MAX_TARGET)game_fatal("live target cache capacity",nt);index=nt++;}
  target_want204[index]=0;
 }
 target_last_use200[index]=frame_count;
 const uint64_t init_at=sceKernelGetProcessTimeWide();
 if(!shared_attach(index,address,stride,fmt,height)){target_init(&targets[index],address,width*scale,height*scale,width,height);target_lazy_depth259(&targets[index]);shared_reserve_rows(index,stride,fmt);}
 if(t||switched)view_switch_init_us+=sceKernelGetProcessTimeWide()-init_at;
 remember_view_rows(address,stride,fmt,height);
 live_info[index]=(target_info){.stride=stride,.fmt=fmt};memset(row_valid[index],0,512);t=&targets[index];
 row_proofs[index]=(sho_row_proof){0};gpu_coherence_serial++;resident_layout181++;
 fprintf(stderr,"GXM live target address=%08X stride=%u fmt=%d guest=%ux%u need=%u max=%u GPU=%ux%u bytes=%u\n",address,stride,fmt,width,height,need,max,t->w,t->h,gpu_bytes);
 if(!storage_parent[index])shared_adopt_children(t);
 return t;
}
/* Draw paths: the rows the current scissor reaches. */
#define live_target(address,stride,fmt) live_target_rows((address),(stride),(fmt),scissor_rows204())
static unsigned draw_y0,draw_y1;
#include "draw_profile138.inc"
static void begin_live(target *t){
 SHO_DRAW154_SCOPE(D138_EXPAND_BEGIN);
 if(active_target&&(active_target!=t||render157_current()->depth_address!=depth_address||render157_current()->depth_stride!=depth_stride||region198_split(t))){flush_batch();end_scene();}
 if(t->addr!=SG_SHADOW)import_target_rows(t,draw_y0,draw_y1);
 if(active_target==t)return;
 /* Defer BeginScene until all known draw states of this pass are available.
    Resource imports still run before queueing; they remain real barriers. */
 active_target=t;render157_current()->depth_address=depth_address;render157_current()->depth_stride=depth_stride;region198_claim(t);
}
/* Claude 300/301: flashlight A/B in one run. Lit materials alternate
 * every BEAM300_HOLD GPU205 reports between the current program (mode 0),
 * resident_f300a.cg (explicit-LOD shadow taps inside the in-cone branch and
 * the exact homogeneous reject, mode 1) and resident_f300b.cg (as 1 with one
 * tap, diagnostic only, mode 2). PERF BEAM300 tags the window just reported.
 * Unlit programs and the shared prefix are untouched, so their cache stays. */
#define BEAM300_MODES 3u
#define BEAM300_HOLD 4u
static volatile unsigned beam300_mode;static unsigned beam300_reports;
static uint64_t beam300_draws[BEAM300_MODES];
static SceGxmProgram *resident_fs300[2][SHO_TOTAL_SHADER_COUNT];
static SceGxmShaderPatcherId resident_fsid300[2][SHO_TOTAL_SHADER_COUNT];
void sho_beam300_tick(unsigned long long frame){
 const unsigned m=beam300_mode;
 fprintf(stderr,"PERF BEAM300 frame=%llu mode=%u hold=%u lit_programs=%llu/%llu/%llu\n",frame,m,beam300_reports,
  (unsigned long long)beam300_draws[0],(unsigned long long)beam300_draws[1],(unsigned long long)beam300_draws[2]);
 beam300_draws[0]=beam300_draws[1]=beam300_draws[2]=0;
 /* Claude 303: the A/B rotation is off; mode 0 (the accepted programs) only. */
 if(++beam300_reports>=BEAM300_HOLD)beam300_reports=0;
 {extern uint64_t sho_vol303_stats[8],sho_leaf303_calls[4];
  fprintf(stderr,"PERF NATIVE303 frame=%llu vol_native=%llu vol_declined=%llu vol_memo_miss=%llu leaf_native=%llu/%llu leaf_declined=%llu/%llu\n",frame,
   (unsigned long long)sho_vol303_stats[0],(unsigned long long)sho_vol303_stats[1],(unsigned long long)sho_vol303_stats[2],
   (unsigned long long)sho_leaf303_calls[0],(unsigned long long)sho_leaf303_calls[2],(unsigned long long)sho_leaf303_calls[1],(unsigned long long)sho_leaf303_calls[3]);}
 {extern uint64_t sho_leaf304_n_08993874,sho_leaf304_n_0896586C,sho_leaf304_n_0899617C,sho_trig305_cos[2],sho_trig305_sin[2];
  fprintf(stderr,"PERF NATIVE304 frame=%llu bytesum=%llu boxplanes=%llu normalize=%llu cos=%llu/%llu sin=%llu/%llu\n",frame,
   (unsigned long long)sho_leaf304_n_08993874,(unsigned long long)sho_leaf304_n_0896586C,(unsigned long long)sho_leaf304_n_0899617C,
   (unsigned long long)sho_trig305_cos[0],(unsigned long long)sho_trig305_cos[1],(unsigned long long)sho_trig305_sin[0],(unsigned long long)sho_trig305_sin[1]);}
 {void sho_sound309_report(unsigned long long);sho_sound309_report(frame);}
 {extern uint64_t sho_frame308_n[4];
  fprintf(stderr,"PERF NATIVE308 frame=%llu ltm=%llu notify=%llu callbacks=%llu roots=%llu\n",frame,
   (unsigned long long)sho_frame308_n[0],(unsigned long long)sho_frame308_n[1],(unsigned long long)sho_frame308_n[2],(unsigned long long)sho_frame308_n[3]);}
 {extern uint64_t sho_tree306_n[2],sho_sphere307_n[2];
  fprintf(stderr,"PERF NATIVE306 frame=%llu tree_calls=%llu tree_links=%llu sphere_calls=%llu sphere_recomputed=%llu\n",frame,
   (unsigned long long)sho_tree306_n[0],(unsigned long long)sho_tree306_n[1],(unsigned long long)sho_sphere307_n[0],(unsigned long long)sho_sphere307_n[1]);}
}
/* Claude 301: c300b proved lit world draws never reach resident_f93; they use
 * program_for/model_program_for -> fsid[key] (packaged replay_f.cg). Modes 1/2
 * swap only those lit programs for replay_f301a/b.cg, copies of the packaged
 * replay_f.cg with the same edits as resident_f300a/b. Same uniform ABI is
 * asserted at compile; replay_f.cg itself and the shared prefix stay as is. */
static SceGxmProgram *fs301[2][SHO_TOTAL_SHADER_COUNT];
static SceGxmShaderPatcherId fsid301[2][SHO_TOTAL_SHADER_COUNT];
static unsigned beam301_mode(const sg_draw *d,unsigned key){
 if(d->light<=0||d->target==SG_SHADOW||key<SHO_EXPERIMENT_SHADER_COUNT||key>=SHO_TOTAL_SHADER_COUNT)return 0;
 if(material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].state&SHO_S_ZERO_BEAM)return 0;   /* every lit draw; no compile-flag gate */
 const unsigned m=beam300_mode;beam300_draws[m]++;return m;
}
static SceGxmShaderPatcherId beam301_program(unsigned key,unsigned m){
 if(!fs[key]){
  fs[key]=compile_shader("replay_f.cg",1,key);CHECK(sceGxmShaderPatcherRegisterProgram(patcher,fs[key],&fsid[key]));
  funiform[key]=sceGxmProgramFindParameterByName(fs[key],"u");if(!funiform[key])game_fatal("material uniform missing",key);
 }
 if(!fs301[m-1][key]){
  fs301[m-1][key]=compile_shader(m==1?"replay_f301a.cg":"replay_f301b.cg",1,key);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,fs301[m-1][key],&fsid301[m-1][key]));
  const SceGxmProgramParameter *u=sceGxmProgramFindParameterByName(fs301[m-1][key],"u");
  check_uniform(fs301[m-1][key],u,76);
  if(sceGxmProgramParameterGetResourceIndex(u)!=sceGxmProgramParameterGetResourceIndex(funiform[key]))game_fatal("beam301 uniform layout",key);
  fprintf(stderr,"BEAM301 PROGRAM key=%u mode=%u\n",key,m);
 }
 return fsid301[m-1][key];
}
static SceGxmFragmentProgram *make_fragment301(sg_draw *d,unsigned key,unsigned m){
 /* Blend and vertex program exactly as make_fragment_policy(d,key,0) for a non-shadow target. */
 const SceGxmShaderPatcherId id=beam301_program(key,m);
 const unsigned state=material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].state,base=sho_program_base(normal_key(key));
 SceGxmBlendInfo b={0};b.colorMask=(d->write_colour?SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B:0)|(d->write_alpha?SCE_GXM_COLOR_MASK_A:0);
 const unsigned masks[]={SCE_GXM_COLOR_MASK_R,SCE_GXM_COLOR_MASK_G,SCE_GXM_COLOR_MASK_B,SCE_GXM_COLOR_MASK_A};
 for(unsigned i=0;i<4;i++)if(((d->pixel_mask>>(i*8))&255)==255)b.colorMask&=~masks[i];
 b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 if(d->blend){b.colorSrc=state&SHO_S_FIXED_ALPHA?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:base>=8&&sho_fixed_source(d)?SCE_GXM_BLEND_FACTOR_ONE:factor(d->src,0,d->fixa);b.colorDst=sho_fixed_dst130(d,base)?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;}
 if(sho_native_opaque(d,0))b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_NONE;
 const int lit=sho_program_vertex_light(normal_key(key));
 SceGxmFragmentProgram *p=NULL;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,state&SHO_S_AFFINE?affine_vs[lit]:lit?light_vs:vs,&p));
 return p;
}
static SceGxmFragmentProgram *program_for(sg_draw *d,unsigned key){
 /* Cache the complete native blend description, not per-draw matrices. */
 SceGxmBlendInfo b={0};b.colorMask=(d->write_colour?SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B:0)|(d->write_alpha?SCE_GXM_COLOR_MASK_A:0);
 unsigned masks[]={SCE_GXM_COLOR_MASK_R,SCE_GXM_COLOR_MASK_G,SCE_GXM_COLOR_MASK_B,SCE_GXM_COLOR_MASK_A};
 for(int i=0;i<4;i++)if(((d->pixel_mask>>(i*8))&255)==255)b.colorMask&=~masks[i];
 b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 if(d->blend){b.colorSrc=factor(d->src,0,d->fixa);b.colorDst=sho_fixed_dst130(d,sho_program_base(normal_key(key)))?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;}
 const unsigned m301=beam301_mode(d,key),cache_key=key|m301<<23;
 for(unsigned i=0;i<fragment_count;i++)if(fragment_entries[i].key==cache_key&&!memcmp(&b,&fragment_entries[i].blend,sizeof b))return fragment_entries[i].program;
 if(fragment_count==4096)game_fatal("fragment cache capacity",fragment_count);
 SceGxmFragmentProgram *p=m301?make_fragment301(d,key,m301):make_fragment(d,key);fragment_entries[fragment_count++]=(fragment_entry){cache_key,b,p};return p;
}
static SceGxmFragmentProgram *transform_program_for(sg_draw *d,unsigned key,int resident,unsigned model202){
 /* Compile the SAME frozen material source, but link its varying interface
    against the model vertex program. Do not borrow an incompatible FP. */
 unsigned diagnostic202=sho_diagnostic202_selected(d->target,model202,normal_key(key),material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].state,render161_consumer);
 unsigned alpha203=diagnostic202&&sho_alpha203_supported(d->atest,d->aref,d->amask);
 unsigned cache_key=key|(resident==2?0x20000000u:resident?0x40000000u:0x80000000u)|(diagnostic202?0x10000000u:0)|(alpha203?0x08000000u:0);
 SceGxmBlendInfo b={0};b.colorMask=(d->write_colour?SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B:0)|(d->write_alpha?SCE_GXM_COLOR_MASK_A:0);
 const unsigned masks[]={SCE_GXM_COLOR_MASK_R,SCE_GXM_COLOR_MASK_G,SCE_GXM_COLOR_MASK_B,SCE_GXM_COLOR_MASK_A};
 for(int i=0;i<4;i++)if(((d->pixel_mask>>(i*8))&255)==255)b.colorMask&=~masks[i];
 b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 unsigned state=material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].state;
 unsigned base=sho_program_base(normal_key(key));
 if(d->blend){b.colorSrc=state&SHO_S_FIXED_ALPHA?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:base>=8&&sho_fixed_source(d)?SCE_GXM_BLEND_FACTOR_ONE:factor(d->src,0,d->fixa);b.colorDst=factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;}
 if(sho_native_opaque(d,0))b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_NONE;
 int r16_producer=(state&SHO_S_R16_SHADOW)&&d->target==SG_SHADOW;
 const unsigned m300=resident&&!diagnostic202&&d->light>0&&!(state&SHO_S_ZERO_BEAM)&&d->target!=SG_SHADOW&&!r16_producer?beam300_mode:0u;
 const unsigned m301=!resident&&!diagnostic202&&!r16_producer?beam301_mode(d,key):0u;   /* Claude 301 */
 cache_key|=m300<<25|m301<<23;
 if(r16_producer){b.colorMask=SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_NONE;}
 if(material_cache[key-SHO_EXPERIMENT_SHADER_COUNT].extra&SHO_X_BEAM_ONLY){   /* Claude 250: light term added onto the lit surface */
  b.colorMask&=SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B;
  b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.colorDst=SCE_GXM_BLEND_FACTOR_ONE;
  b.alphaSrc=SCE_GXM_BLEND_FACTOR_ZERO;b.alphaDst=SCE_GXM_BLEND_FACTOR_ONE;
 }
 for(unsigned i=0;i<fragment_count;i++)if(fragment_entries[i].key==cache_key&&!memcmp(&b,&fragment_entries[i].blend,sizeof b))return fragment_entries[i].program;
 if(fragment_count==4096)game_fatal("model fragment cache capacity",fragment_count);
 if(resident){
  if(!resident_fs93[key]){
   resident_fs93[key]=compile_shader("resident_f93.cg",1,key);
   CHECK(sceGxmShaderPatcherRegisterProgram(patcher,resident_fs93[key],&resident_fsid93[key]));
   resident_funiform93[key]=sceGxmProgramFindParameterByName(resident_fs93[key],"u");
   check_uniform(resident_fs93[key],resident_funiform93[key],76);
  }
  if(m300&&!resident_fs300[m300-1][key]){   /* same uniform layout: resident_funiform93[key] stays valid */
   resident_fs300[m300-1][key]=compile_shader(m300==1?"resident_f300a.cg":"resident_f300b.cg",1,key);
   CHECK(sceGxmShaderPatcherRegisterProgram(patcher,resident_fs300[m300-1][key],&resident_fsid300[m300-1][key]));
   check_uniform(resident_fs300[m300-1][key],sceGxmProgramFindParameterByName(resident_fs300[m300-1][key],"u"),76);
  }
 }else (void)program_for(d,key); /* Source registration and uniform ABI validation. */
 if(m301)(void)beam301_program(key,m301);
 if(diagnostic202&&!diagnostic202_fs[alpha203]){
  diagnostic202_fs[alpha203]=compile_shader(alpha203?"diagnostic203_f.cg":"diagnostic202_f.cg",1,key);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,diagnostic202_fs[alpha203],&diagnostic202_id[alpha203]));
  diagnostic202_uniform[alpha203]=sceGxmProgramFindParameterByName(diagnostic202_fs[alpha203],"u");
  check_uniform(diagnostic202_fs[alpha203],diagnostic202_uniform[alpha203],76);
 }
 if(fragment_count==4096)game_fatal("model fragment cache capacity",fragment_count);
 SceGxmFragmentProgram *p=NULL;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,diagnostic202?diagnostic202_id[alpha203]:m300?resident_fsid300[m300-1][key]:m301?fsid301[m301-1][key]:resident?resident_fsid93[key]:fsid[key],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,r16_producer?NULL:&b,resident==2?weighted_vs109[sho_program_vertex_light(normal_key(key))]:resident?resident_vs93[sho_program_vertex_light(normal_key(key))]:model_vs[sho_program_vertex_light(normal_key(key))],&p));
 fragment_entries[fragment_count++]=(fragment_entry){cache_key,b,p};return p;
}
static SceGxmFragmentProgram *model_program_for(sg_draw *d,unsigned key){return transform_program_for(d,key,0,1);}
static int fixed2pass133_eligible(const live_packet *packet,unsigned first,unsigned count){
 const sg_draw *d=&packet->d;const unsigned f=d->fixa&0xFFFFFF;
 if(packet->model||packet->sprite79||!d->blend||d->src!=10||(d->dst!=0&&d->dst!=1)||d->eq<0||d->eq>2||d->write_alpha||d->target==SG_SHADOW||d->light||!f||f==0xFFFFFF)return 0;
 if(packet->selection.material.state&SHO_S_FIXED_ALPHA)return 0;
 const unsigned key=sho_material_intern(material_cache,&material_count,packet->selection.material);
 if(key==UINT_MAX||sho_program_base(normal_key(key))<8){fixed2pass133_rejected++;return 0;}
 /* Disjoint rectangles: every 6 vertices span one axis-aligned rectangle. */
 if(!count||count%6||count/6>256){fixed2pass133_rejected++;return 0;}
 static float r[256][4];const unsigned nr=count/6;
 for(unsigned i=0;i<nr;i++){
  float x0=1e30f,y0=1e30f,x1=-1e30f,y1=-1e30f;const float *v=stream+(size_t)(packet->first+first+i*6)*13;
  for(unsigned k=0;k<6;k++){const float x=v[k*13],y=v[k*13+1];if(x<x0)x0=x;if(x>x1)x1=x;if(y<y0)y0=y;if(y>y1)y1=y;}
  for(unsigned k=0;k<6;k++){const float x=v[k*13],y=v[k*13+1];if((x!=x0&&x!=x1)||(y!=y0&&y!=y1)){fixed2pass133_rejected++;return 0;}}
  for(unsigned j=0;j<i;j++)if(x0<r[j][2]&&r[j][0]<x1&&y0<r[j][3]&&r[j][1]<y1){fixed2pass133_rejected++;return 0;}
  r[i][0]=x0;r[i][1]=y0;r[i][2]=x1;r[i][3]=y1;
 }
 return 1;
}
#include "sprite79_gxm.inc"   /* Claude 79: GPU sprite programs and instanced draw */
/* Claude 216 (d216.inc, after stencil_bridge.inc) */
static int d216_kind(const sg_draw*,int,int,int,int);static void d216_prepare(target*);static void d216_note(target*,sho_rect);
typedef struct d216_geometry_fwd d216_geometry_fwd;
static void d216_issue_packet(int,const sg_draw*,const SceGxmVertexProgram*,SceGxmPrimitiveType,const void*,unsigned,const void*,const void*,SceGxmFragmentProgram*,int,SceGxmFragmentProgram*,SceGxmDepthFunc,int);
#include "vl248.inc"   /* Claude 248: light-configuration vertex programs */
static int ngx_show=1,ngx_shown_valid; /* Native by default; retain startup fallback until native output exists. */
extern int origins_movie_active(void);
static void issue_packet_range(live_packet *packet,unsigned first,unsigned count,int zero,int predepth,int equal){
 if(ngx_show&&ngx_shown_valid&&!origins_movie_active())return; /* Native output owns the display; movies retain their path. */
 B15_CALL(B15_DEPENDENCY,copy148_draw_dependency(active_target,C148_PACKET));
 {static int inside133;
  if(!inside133&&!predepth&&fixed2pass133_eligible(packet,first,count)){
   static live_packet a,b;a=*packet;b=*packet;   /* static: 3.3 KB, block is non-reentrant */
   a.d.src=10;a.d.fixa=0;a.d.eq=0;            /* dst*F(src); source term zero */
   b.d.dst=10;b.d.fixb=0xFFFFFF;               /* src*FIXA (op) dst */
   inside133=1;issue_packet_range(&a,first,count,zero,predepth,equal);issue_packet_range(&b,first,count,zero,predepth,equal);inside133=0;
   fixed2pass133++;return;
  }
 }
 B15_SCOPE(B15_ISSUE);
 B15_PHASE_BEGIN(B15_STENCIL_PREP);
 uint64_t at=sceKernelGetProcessTimeWide();sg_draw state=packet->d,*d=&state;target *t=active_target;
 unsigned batch_count=count,batch_first=packet->first+first;
 SceGxmTexture batch_texture=packet->texture;
 unsigned batch_texture_w=packet->tw,batch_texture_h=packet->th;
 if(predepth)d->write_colour=d->write_alpha=0;
 const float *clear_vertices=!packet->model&&!packet->sprite79?stream+(size_t)batch_first*13:NULL;
 int mirrored_clear=live_scene_ds&&!equal&&clear_vertices&&stencil_slot(t)>=0?stencil_clear_reference(d,clear_vertices,batch_count):-1;
 const int kind216=d216_kind(d,predepth,equal,mirrored_clear,packet->sprite79!=0);
 if(kind216){if(kind216!=3)d216_prepare(t);}
 else if(mirrored_clear<0)stencil_prepare_packet(t,d);
 else stencil_prepare_clear(t,stencil_full_clear(d,clear_vertices,batch_count)>=0);
 game_watch_note(SHO_W_SUBMIT,batch_count,render155_pc());
 /* Keep the whole packet selection; range boundaries change no attributes. */
 if(draw_count<12&&packet->model<2&&!packet->sprite79){
  float lo[3]={1e30f,1e30f,1e30f},hi[3]={-1e30f,-1e30f,-1e30f};
  for(unsigned k=0;k<batch_count;k++)for(unsigned j=0;j<3;j++){float v=stream[(batch_first+k)*13+j];if(v<lo[j])lo[j]=v;if(v>hi[j])hi[j]=v;}
  fprintf(stderr,"DRAW BOUNDS draw=%llu target=%08X xy=%.2f/%.2f..%.2f/%.2f z=%.5f..%.5f scissor=%d/%d..%d/%d depth=%d/%d/%d color_write=%d mask=%08X\n",(unsigned long long)draw_count,t->addr,lo[0],lo[1],hi[0],hi[1],lo[2],hi[2],d->scissor[0],d->scissor[1],d->scissor[2],d->scissor[3],d->z_test,d->z_func,d->z_write,d->write_colour,d->pixel_mask);
 }
 if(draw_count<4)fprintf(stderr,"GXM LIVE SUBMIT BEGIN draw=%llu vertices=%u target=%08X\n",(unsigned long long)draw_count,batch_count,t->addr);
 B15_PHASE(B15_MATERIAL);
 sho_live_selection *selection=&packet->selection;
 sho_material_state material=zero?sho_live_zero_material(selection->material):selection->material;
 light287_material(&material);   /* Claude 287 (diagnostic) */
 unsigned normal=material.normal;int vertex_light=sho_program_vertex_light(normal);
 int affine=!!(material.state&SHO_S_AFFINE);
 unsigned key=sho_material_intern(material_cache,&material_count,material);if(key==UINT_MAX)game_fatal("material cache capacity",material_count);
#if SHO_ALIAS115_TRACE
 /* Claude 132 ISSUE: what reaches GXM for every packet, all paths.
    a=src|dst<<4|eq<<8|base<<11|fixed alpha<<17|fixed src<<18|fixed dst<<19|tex func<<20|tcc<<23|double<<24|fog<<25|write alpha<<26|alpha test<<27|model<<28|blend<<31
    b=fixa c=fixb d=texture, y=vertices/fog RGB (r<<8|g), x=material state lo/hi. */
 if(sho_at_state==1){const unsigned base=sho_program_base(normal_key(key));
  sho_at(AT_ISSUE,0,t->addr,(int)count,(int)(int16_t)(((unsigned)(d->fogcolour[0]*255.f)<<8)|(unsigned)(d->fogcolour[1]*255.f)),(int)(int16_t)(material.state&0xFFFF),(int)(int16_t)(material.state>>16),
   (uint32_t)(d->src&15)|(uint32_t)(d->dst&15)<<4|(uint32_t)(d->eq&7)<<8|(uint32_t)(base&63)<<11|(uint32_t)!!(material.state&SHO_S_FIXED_ALPHA)<<17|(uint32_t)(base>=8&&sho_fixed_source(d))<<18|
   (uint32_t)sho_fixed_dst130(d,base)<<19|(uint32_t)(d->tex_func&7)<<20|(uint32_t)(d->tcc&1)<<23|(uint32_t)(d->dbl&1)<<24|(uint32_t)(d->fog&1)<<25|(uint32_t)(d->write_alpha&1)<<26|(uint32_t)(d->atest>=0)<<27|
   (uint32_t)(packet->model&7)<<28|(uint32_t)(d->blend&1)<<31,d->fixa,d->fixb,d->texture_addr);
  /* VCOL: first/last vertex RGBA (0..255, r low), min/max alpha*255 over the packet; y=env r<<8|g, x=env b. */
  if(!packet->model&&count){const float *v0=stream+(size_t)batch_first*13,*v1=stream+(size_t)(batch_first+count-1)*13;float alo=1e30f,ahi=-1e30f;
  for(unsigned k=0;k<count;k++){const float a=stream[(size_t)(batch_first+k)*13+6];if(a<alo)alo=a;if(a>ahi)ahi=a;}
  #define VC132(v) ((uint32_t)(v[3]*255.f+.5f)&255u|((uint32_t)(v[4]*255.f+.5f)&255u)<<8|((uint32_t)(v[5]*255.f+.5f)&255u)<<16|((uint32_t)(v[6]*255.f+.5f)&255u)<<24)
  sho_at(AT_VCOL,0,t->addr,(int)(int16_t)(((unsigned)(d->env[0]*255.f)<<8)|(unsigned)(d->env[1]*255.f)),0,(int)(d->env[2]*255.f),0,VC132(v0),VC132(v1),(uint32_t)(alo*255.f),(uint32_t)(ahi*255.f));
  #undef VC132
  }
 }
#endif
 game_watch_note(SHO_W_SHADER,key,render155_pc());
 SceGxmFragmentProgram *fp=packet->model>=2?transform_program_for(d,key,packet->model==4?2:1,packet->model):packet->model?model_program_for(d,key):program_for(d,key);
 if(!fp)game_fatal("live R16 shader unsupported",key);
 SceGxmVertexProgram *vertex216=packet->sprite79?sprite79_vp[sprite79_variant(affine,vertex_light)]:packet->model==4?weighted_vp109[vertex_light]:packet->model==3?homogeneous_vp96[vertex_light]:packet->model==2?resident_vp93[vertex_light]:packet->model?model_vp[vertex_light]:affine?affine_vp[vertex_light]:vertex_light?light_vp:vp;
 /* d216 links its own fragment programs per vertex program (bounded table): keep the original there. */
 const vl248_variant *vl=packet->sprite79||kind216?NULL:vl248_get(packet->model,vertex_light,&packet->model_light,count);
 if(vl)vertex216=packet->model==3?vl->vp96:vl->vp;
 B15_PHASE(B15_STATE);
 sceGxmSetVertexProgram(ctx,vertex216);sceGxmSetFragmentProgram(ctx,fp);
 sceGxmSetCullMode(ctx,packet->model>=2?(SceGxmCullMode)packet->cull:SCE_GXM_CULL_NONE);
 int depth_only=predepth||(!d->write_colour&&!d->write_alpha&&!(selection->flags&(SHO_ALPHA|SHO_CLIP)));
 sceGxmSetFrontFragmentProgramEnable(ctx,depth_only?SCE_GXM_FRAGMENT_PROGRAM_DISABLED:SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,depth_only?SCE_GXM_FRAGMENT_PROGRAM_DISABLED:SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(t);
 if(selection->tile&&f273.active&&t==f273.t)   /* 273: the clip is in 2x pixels */
  sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,selection->clip[0]/2u,selection->clip[1]/2u,(selection->clip[2]+1u)/2u-1u,(selection->clip[3]+1u)/2u-1u);
 else if(selection->tile)sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,selection->clip[0],selection->clip[1],selection->clip[2],selection->clip[3]);
 else sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 B15_PHASE(B15_UNIFORMS);
 float u[19][4]={0};u[0][0]=d->tex_enable;u[0][1]=d->tex_func;u[0][2]=d->tcc;u[0][3]=d->dbl;
 memcpy(u[1],d->env,12);u[1][3]=d->fog;memcpy(u[2],d->fogcolour,12);u[2][3]=d->light;
 u[3][0]=d->atest;u[3][1]=d->aref;u[3][2]=d->amask;u[3][3]=d->target==SG_SHADOW;
 u[4][0]=d->strength;u[4][1]=d->shadows;u[4][2]=d->forward;u[4][3]=d->light_zs;
 u[5][0]=d->light_zc;u[5][1]=d->fog_end;u[5][2]=d->fog_range;
 for(int y=0;y<4;y++)for(int x=0;x<4;x++){u[6+y][x]=d->light_matrix[x*4+y];u[10+y][x]=d->eye_matrix[x*4+y];}
 u[14][0]=u[14][1]=1;for(int i=0;i<4;i++)u[15][i]=d->scissor[i];u[16][0]=!d->wrap_s;u[16][1]=!d->wrap_t;
 /* UV arrives in guest texels. GPU framebuffer storage is twice as large;
    normalizing by its physical width would sample only half the image. */
 u[17][0]=1.f/batch_texture_w;u[17][1]=1.f/batch_texture_h;
 u[18][0]=u[18][1]=u[18][2]=1;u[18][3]=65535;
 if((material.state&SHO_S_FIXED_ALPHA)||sho_fixed_source(d))for(int i=0;i<3;i++)u[18][i]=((d->fixa>>(i*8))&255)/255.f;
 if(!packet->model&&sho_fixed_dst130(d,sho_program_base(normal_key(key)))){u[16][2]=(d->fixb&255)/255.f;u[16][3]=1;fixed_dst130++;}   /* Claude 130 */
 CHECK(sho_gxm_sampler_configure(&batch_texture,d->filter?SCE_GXM_TEXTURE_FILTER_LINEAR:SCE_GXM_TEXTURE_FILTER_POINT));CHECK(sceGxmSetFragmentTexture(ctx,0,&batch_texture));
 target *shadow=get_target(SG_SHADOW);CHECK(sceGxmSetFragmentTexture(ctx,1,shadow&&shadow!=t?&shadow->tex16:&white_texture));
 void *buf;CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));float viewport[4]={t->gw,t->gh,u[17][0],u[17][1]};
 if(vl){   /* Claude 248: the specialized program's own uniform layout */
  CHECK(sceGxmSetUniformDataF(buf,vl->model,0,48,(float*)packet->model_uniforms.u));
  if(vl->light)CHECK(sceGxmSetUniformDataF(buf,vl->light,0,SHO_MODEL_LIGHT_ROWS*4,(float*)packet->model_light.u));
  if(packet->model>=2)CHECK(sceGxmSetUniformDataF(buf,vl->uv,0,8,packet->resident_uniforms));
 }else if(packet->model){
  CHECK(sceGxmSetUniformDataF(buf,packet->model==4?weighted_model109[vertex_light]:packet->model>=2?resident_model93[vertex_light]:model_uniform[vertex_light],0,48,(float*)packet->model_uniforms.u));
  CHECK(sceGxmSetUniformDataF(buf,packet->model==4?weighted_light109[vertex_light]:packet->model>=2?resident_light93[vertex_light]:model_light_uniform[vertex_light],0,SHO_MODEL_LIGHT_ROWS*4,(float*)packet->model_light.u));
  if(packet->model>=2)CHECK(sceGxmSetUniformDataF(buf,packet->model==4?weighted_uv109[vertex_light]:resident_uv93[vertex_light],0,8,packet->resident_uniforms));
 }
 else if(packet->sprite79){float texprep[4]={d->texscale[0],d->texscale[1],selection->denominator,0},transforms[6][4];memcpy(transforms,u[6],64);memcpy(transforms[4],u[12],32);
  sprite79_set_uniforms(packet,buf,sprite79_variant(affine,vertex_light),viewport,texprep,transforms);}
 else CHECK(sceGxmSetUniformDataF(buf,affine?affine_viewport[vertex_light]:vertex_light?light_viewport:vuniform,0,4,viewport));
 if(packet->model==4)CHECK(sceGxmSetUniformDataF(buf,vl?vl->bones:weighted_bones109[vertex_light],0,96,(float*)packet->skin_bones109));
 if(affine&&!packet->sprite79){float texprep[4]={d->texscale[0],d->texscale[1],selection->denominator,0};CHECK(sceGxmSetUniformDataF(buf,affine_texprep[vertex_light],0,4,texprep));}
 if(vertex_light&&!packet->sprite79){float transforms[6][4];memcpy(transforms,u[6],64);memcpy(transforms[4],u[12],32);CHECK(sceGxmSetUniformDataF(buf,vl?vl->transforms:packet->model==4?weighted_transforms109:packet->model>=2?resident_transforms93:packet->model?model_transforms:affine?affine_transforms[vertex_light]:light_transforms,0,24,(float*)transforms));}
 void *vertex_buf216=buf;
 int diagnostic202=sho_diagnostic202_selected(d->target,packet->model,normal,material.state,render161_consumer);
 if(diagnostic202){diagnostic202_ranges++;diagnostic202_vertices+=batch_count;alpha203_note(d->atest,d->aref,d->amask,batch_count);}
 unsigned alpha203=diagnostic202&&sho_alpha203_supported(d->atest,d->aref,d->amask);
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,diagnostic202?diagnostic202_uniform[alpha203]:packet->model>=2?resident_funiform93[key]:funiform[key],0,76,(float*)u));
 void *fragment_buf216=buf;
 B15_PHASE(B15_STATE);
 sceGxmSetFrontDepthFunc(ctx,equal?SCE_GXM_DEPTH_FUNC_EQUAL:d->z_test?depth_funcs[d->z_func&7]:SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,equal?SCE_GXM_DEPTH_FUNC_EQUAL:d->z_test?depth_funcs[d->z_func&7]:SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,!equal&&d->z_test&&d->z_write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,!equal&&d->z_test&&d->z_write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED);
 SceGxmStencilFunc st=d->stencil?stencil_funcs[d->stencil_func&7]:SCE_GXM_STENCIL_FUNC_ALWAYS;
 SceGxmStencilOp sf=d->stencil?stencil_ops[d->op_fail%6]:SCE_GXM_STENCIL_OP_KEEP,zf=d->stencil?stencil_ops[d->op_zfail%6]:SCE_GXM_STENCIL_OP_KEEP,zp=d->stencil?stencil_ops[d->op_pass%6]:SCE_GXM_STENCIL_OP_KEEP;
 if(mirrored_clear>=0){st=SCE_GXM_STENCIL_FUNC_ALWAYS;sf=zf=SCE_GXM_STENCIL_OP_KEEP;zp=SCE_GXM_STENCIL_OP_REPLACE;d->stencil_ref=mirrored_clear;d->stencil_mask=255;}
 unsigned stencil_mask=d->target_fmt==3?(~d->pixel_mask>>24)&255u:255u;
 sceGxmSetFrontStencilFunc(ctx,st,sf,zf,zp,d->stencil_mask,stencil_mask);sceGxmSetBackStencilFunc(ctx,st,sf,zf,zp,d->stencil_mask,stencil_mask);sceGxmSetFrontStencilRef(ctx,d->stencil_ref);sceGxmSetBackStencilRef(ctx,d->stencil_ref);
 B15_PHASE(B15_BIND);
 if(packet->sprite79)stream_upload(batch_first+packet->sprite79);
 else if(packet->model!=2&&packet->model!=4)stream_upload(packet->model==3&&packet->resident_indexed95?packet->decoded_end99:batch_first+batch_count);
 if(!packet->sprite79)CHECK(sceGxmSetVertexStream(ctx,0,packet->model==4?(void*)(packet->geometry_gpu129?packet->geometry_gpu129:(unsigned char*)weighted_gpu109):packet->model==2?(void*)((packet->geometry_gpu129?packet->geometry_gpu129:resident_gpu93)+(packet->resident_indexed95?0:packet->resident_offset+first*36)):(void*)(gpu_stream+(packet->model==3&&packet->resident_indexed95?0:batch_first*13))));
 game_watch_note(SHO_W_DRAW,batch_count,render155_pc());
 SceGxmPrimitiveType topology=packet->model==2&&!packet->resident_indexed95?(packet->primitive==PSP_PRIM_TRIANGLE_STRIP?SCE_GXM_PRIMITIVE_TRIANGLE_STRIP:packet->primitive==PSP_PRIM_TRIANGLE_FAN?SCE_GXM_PRIMITIVE_TRIANGLE_FAN:SCE_GXM_PRIMITIVE_TRIANGLES):SCE_GXM_PRIMITIVE_TRIANGLES;
 const void *draw_indices=indices;
 if(packet->resident_indexed95){unsigned start=packet->resident_index_first95+first;resident_index_upload95(start+batch_count);draw_indices=resident_index_gpu95+start;}
 probe201_draw(key,normal,material.state,(unsigned)packet->model|((unsigned)!!packet->sprite79<<4)|((unsigned)predepth<<5)|((unsigned)equal<<6),batch_count);
 vis284_draw(t,packet,d,batch_count);   /* Claude 284 (diagnostic) */
 B15_PHASE(B15_DRAW);
 if(skip285_draw(t,packet,d,batch_count)){}   /* Claude 285 (diagnostic) */
 else if(kind216){
  SceGxmFragmentProgram *kill216=NULL;
  if(kind216==2&&(selection->flags&(SHO_ALPHA|SHO_CLIP))){sg_draw k=*d;k.write_colour=0;k.write_alpha=0;
   kill216=packet->model>=2?transform_program_for(&k,key,packet->model==4?2:1,packet->model):packet->model?model_program_for(&k,key):program_for(&k,key);}
  d216_issue_packet(kind216,d,vertex216,topology,draw_indices,batch_count,vertex_buf216,fragment_buf216,fp,!depth_only,kill216,
   d->z_test?depth_funcs[d->z_func&7]:SCE_GXM_DEPTH_FUNC_ALWAYS,d->z_test&&d->z_write);
 }
 else if(packet->sprite79)sprite79_draw(packet,gpu_stream+(size_t)batch_first*13);
 else CHECK(sceGxmDraw(ctx,topology,SCE_GXM_INDEX_FORMAT_U16,draw_indices,batch_count));game_watch_note(SHO_W_DRAW_DONE,batch_count,render155_pc());
 vis284_after();
 B15_PHASE(B15_STENCIL_NOTE);
 sho_rect stencil_extent=stencil_packet_region(t,d,packet->stencil_footprint);
 if(kind216){if(kind216!=3)d216_note(t,stencil_extent);}
 else if(mirrored_clear>=0)stencil_clear_committed(t,stencil_extent);else stencil_note_packet(t,d,stencil_extent);
 if(draw_count<4)fprintf(stderr,"GXM LIVE SUBMIT END draw=%llu vertices=%u\n",(unsigned long long)draw_count,batch_count);
 draw_count++;submit_us+=sceKernelGetProcessTimeWide()-at;
}
static void issue_packet(live_packet *p,int equal){
 if(p->model||p->sprite79||!p->d.light||p->d.target==SG_SHADOW){issue_packet_range(p,0,p->d.n,0,0,equal);return;}
 uint64_t at=sceKernelGetProcessTimeWide();
 /* No per-frame malloc/copy/reordering: classify current geometry in place. */
 unsigned first=0,zero=sho_triangle_zero_beam(&p->d,stream+p->first*13);
 for(unsigned k=3;k<=p->d.n;k+=3){
  unsigned next=k<p->d.n?sho_triangle_zero_beam(&p->d,stream+(p->first+k)*13):!zero;
  if(next!=zero){
   classify_us+=sceKernelGetProcessTimeWide()-at;
   issue_packet_range(p,first,k-first,zero,0,equal);
   if(zero)opt_zero_vertices+=k-first;
   first=k;zero=next;at=sceKernelGetProcessTimeWide();
  }
 }
}
#include "shared_depth.inc"
/* Claude 250: separate flashlight pass. The beam (projection, cone, four
 * shadow taps, falloff) used to run inside every lit material program, for
 * every alpha-tested layer under a pixel, which the SGX cannot hide: with the
 * flashlight on the main scene's fragment time went from ~28 to ~70 ms.
 * An eligible lit opaque model packet now draws with the beam removed
 * (ZERO_BEAM, short program); after its run of such packets each one is drawn
 * again with depth EQUAL, no depth/stencil/alpha writes and ONE+ONE blending
 * by a BEAM_ONLY program returning albedo*tint*beam*fog. Fog is linear in the
 * colour, so the sum equals the single-pass result wherever c+L <= 1. */
/* 253: off. With the beam live, a second EQUAL pass doubles vertex work, the
 * stage this renderer is bound by. */
static int beam250_on=0;
static uint64_t beam250_packets,beam250_vertices,beam250_runs;
/* declined lit packets by first failing reason: model kind, state, blend,
   stencil, depth, colour/mask, program, diagnostic202 */
static uint64_t beam250_declined[8],beam250_declined_vertices[8];
static unsigned beam250_list[sizeof packets/sizeof *packets],beam250_n;
static int beam250_decline(const live_packet *p,unsigned reason){beam250_declined[reason]++;beam250_declined_vertices[reason]+=p->d.n;return 0;}
static int beam250_eligible(const live_packet *p){
 const sg_draw *d=&p->d;const sho_material_state *m=&p->selection.material;
 /* SHO_S_R16_SHADOW marks every R16 shadow consumer; the producer is the SG_SHADOW target. */
 if(!beam250_on||d->light<=0||d->target==SG_SHADOW||m->extra||p->sprite79)return 0;
 if(p->model<2)return beam250_decline(p,0);
 if(!(m->state&SHO_S_LIGHT)||(m->state&(SHO_S_ZERO_BEAM|SHO_S_PASS|SHO_S_COVERAGE|SHO_S_SHORT_ADDITIVE|SHO_S_FIXED_ALPHA|SHO_S_R16_CHECK)))return beam250_decline(p,1);
 if(d->blend)return beam250_decline(p,2);
 if(d->stencil)return beam250_decline(p,3);
 if(!d->z_test||!d->z_write)return beam250_decline(p,4);
 if(!d->write_colour||d->pixel_mask)return beam250_decline(p,5);
 const unsigned base=sho_program_base(m->normal),flags=base<8?base:(base-8)%8;
 if(!(flags&SHO_LIGHT))return beam250_decline(p,6);
 if(sho_diagnostic202_selected(d->target,p->model,m->normal,m->state,render161_consumer))return beam250_decline(p,7);
 return 1;
}
static void beam250_flush(void){
 if(!beam250_n)return;
 static live_packet q;   /* non-reentrant, like fixed2pass133 */
 for(unsigned i=0;i<beam250_n;i++){
  q=packets[beam250_list[i]];
  q.d.write_alpha=0;q.selection.material.extra|=SHO_X_BEAM_ONLY;
  issue_packet_range(&q,0,q.d.n,0,0,1);
  beam250_packets++;beam250_vertices+=q.d.n;
 }
 beam250_runs++;beam250_n=0;
}
static void submit_packets(void){
 B15_SCOPE(B15_SUBMIT);
 render155_join(); /* Context barrier on synchronous packet-capacity flush. */
 if(!packet_count)return;
 target *t=active_target;if(!t)game_fatal("packet target missing",packet_count);
 int needs_ds=0;for(unsigned k=0;k<packet_count;k++){
  B15_PACKET(t->addr,packets[k].model,packets[k].d.n);
  live_packet *p=&packets[k];needs_ds|=sho_live_needs_ds(&p->d);
  if(!p->model&&!p->sprite79&&stencil_slot(t)>=0)
   needs_ds|=stencil_clear_reference(&p->d,stream+(size_t)p->first*13,p->d.n)>=0;
 }
 /* 273: the fog mask renders at 1x into its own surface and depth */
 const int redirect273=live_scene_open?f273.active:f273_admit(t);
 shared_depth_surface *depth=needs_ds&&!redirect273?shared_depth_acquire(t,render157_current()->depth_address,render157_current()->depth_stride):NULL;
 if(live_scene_open&&needs_ds&&live_scene_ds&&scene_depth_surface!=depth){end124_call(-__LINE__);live_scene_open=0;shared_depth_switches++;}
 if(live_scene_open&&needs_ds&&!live_scene_ds){uint64_t at=sceKernelGetProcessTimeWide();end124_call(-__LINE__);submit123.ds_end_us+=sceKernelGetProcessTimeWide()-at;submit123.ds_end_calls++;live_scene_open=0;}
 if(!live_scene_open&&redirect273){f273_begin(t,needs_ds);live_scene_open=1;live_scene_ds=needs_ds;scene_depth_surface=NULL;}
 if(!live_scene_open){
  present127_before_target_write(t);
  /* Future guest lists are not known: preserve observable DS writes rather
     than copying the static replay's terminal-store assumption. No-op passes
     have no DS read/write and can use the tested disabled attachment. */
  /* 259b: only a scene with depth needs a real (shared or private) plane. */
  SceGxmDepthStencilSurface *attachment=needs_ds?shared_depth_attachment(t,depth):&t->ds;
  sceGxmDepthStencilSurfaceSetForceStoreMode(attachment,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
  /* Shared depth memory is initialized at allocation. Always load this
     attachment: a new ZBP must not clear stencil already written to FBP. */
  sceGxmDepthStencilSurfaceSetForceLoadMode(attachment,(depth||t->begun)?SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED:SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
  uint64_t begin_at=sceKernelGetProcessTimeWide();
  SceGxmValidRegion vr197;const SceGxmValidRegion *valid197=region197_live(t,&vr197);
  CHECK(sceGxmBeginScene(ctx,0,t->rt,valid197,NULL,present127_target_sync(t),t->addr==SG_SHADOW?&t->cs16:&t->cs,needs_ds?attachment:&disabled_ds));
  probe201_begin(t,valid197,needs_ds);
  submit123.begin_us+=sceKernelGetProcessTimeWide()-begin_at;submit123.begin_calls++;
  live_scene_open=1;live_scene_ds=needs_ds;scene_depth_surface=depth;
  if(needs_ds){t->begun=1;if(depth)depth->begun=1;int slot=shared_depth_target_slot(t);if(slot>=0)target_depth_surfaces[slot]=depth;}else opt_ds_disabled++;
 }
 index16_preupload(packets,packet_count);
 for(unsigned k=0;k<packet_count;){
  unsigned end=k;
  while(end<packet_count&&packets[end].selection.prepass)end++;
  if(end>k+1){
   beam250_flush();
   for(unsigned j=k;j<end;j++)issue_packet_range(&packets[j],0,packets[j].d.n,0,1,0);
   for(unsigned j=k;j<end;j++)issue_packet(&packets[j],1);
   opt_prepass_packets+=end-k;k=end;
  }else if(beam250_eligible(&packets[k])){issue_packet_range(&packets[k],0,packets[k].d.n,1,0,0);beam250_list[beam250_n++]=k;k++;}
  else{beam250_flush();issue_packet(&packets[k],0);k++;}
 }
 beam250_flush();
 packet_count=0;
 if(!mixed.count)stencil_submitted(t);
}
static void flush_batch(void){
 if(!batch_count)return;
 if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 target *t=active_target;if(!t)game_fatal("batch without target",0);
 sg_draw *d=&batch_state;d->n=batch_count;
 d->texscale[0]=d->texscale[1]=1;d->texture_addr=canonical(tex_state.addr);
 live_packet *p=&packets[packet_count++];
 *p=(live_packet){.d=*d,.texture=batch_texture,.first=batch_first,.tw=batch_texture_w,.th=batch_texture_h};
 p->selection=sho_live_select(d,stream+batch_first*13,batch_alpha_lo,batch_alpha_hi,shadow_on);
 unsigned state=p->selection.material.state;
 opt_affine+=!!(state&SHO_S_AFFINE);opt_fixa+=!!(state&SHO_S_FIXED_ALPHA);opt_short+=!!(state&SHO_S_SHORT_ADDITIVE);
 opt_alpha_removed+=d->atest>=0&&!(p->selection.flags&SHO_ALPHA);opt_clip_removed+=!(p->selection.flags&SHO_CLIP);opt_packets++;
 if(t->addr!=SG_SHADOW&&(d->write_colour||d->write_alpha||d->stencil)){
  target_info *i=&live_info[target_index(t)];float x0=t->gw,y0=t->gh,x1=0,y1=0;
  for(unsigned k=0;k<batch_count;k++){float *v=stream+(batch_first+k)*13;if(v[0]<x0)x0=v[0];if(v[0]>x1)x1=v[0];if(v[1]<y0)y0=v[1];if(v[1]>y1)y1=v[1];}
  int ax=(int)floorf(x0),ay=(int)floorf(y0),bx=(int)ceilf(x1),by=(int)ceilf(y1);
  if(ax<d->scissor[0])ax=d->scissor[0];if(ay<d->scissor[1])ay=d->scissor[1];if(bx>d->scissor[2]+1)bx=d->scissor[2]+1;if(by>d->scissor[3]+1)by=d->scissor[3]+1;
  if(ax<0)ax=0;if(ay<0)ay=0;if(bx>(int)t->gw)bx=t->gw;if(by>(int)t->gh)by=t->gh;
  p->stencil_footprint=(sho_rect){ax,ay,bx,by};
  mark_target_dirty(t,p->stencil_footprint);
 }
 batch_count=0;batch_state.n=0;
}
static uint64_t texture160_deferred,texture160_fallback;
static int texture160_can_defer(target *source,target *destination,unsigned first,unsigned last){
 /* Empty producer bank: the published consumer already owns the preceding
    pass. Its GPU EndScene is ordered before our next publication, whose join
    retains the context lease. Only prepare an immutable texture descriptor
    now; no CPU write/import or feedback may cross this boundary. */
 if(!render155_started||!render155_pending||render155_consumer||source==destination||
    source->addr==SG_SHADOW||source->addr!=render155_job.target159||
    active_target||packet_count||batch_count||mixed.count||lazy148.phase||sho_at_state==1)return 0;
 if(last>source->gh)last=source->gh;
 return first<last&&sho_rows_proved(&row_proofs[target_index(source)],psp_mem_write_serial(),gpu_coherence_serial,first,last);
}
#include "texture172.inc"   /* Claude 172: texture re-decode census (diagnostic) */
#include "texture178.inc"   /* Claude 178: palette-content hits, fast CLUT4/8 decode */
#include "texrange173.h"
int tex173_enabled=1;
#include "derived_view.inc"   /* Claude 208: GPU views for reinterpreted and palette reads of targets */
#include "f273.inc"   /* Claude 273: fog-mask scenes at 1x */
#include "stencil_bridge.inc"
#include "fb216.inc"   /* Claude 216: stencil in the colour alpha (gate) */
#include "d216.inc"    /* Claude 216 / D9: draws on the single alpha plane */
static void d216_issue_packet(int kind,const sg_draw *d,const SceGxmVertexProgram *vertex,SceGxmPrimitiveType topology,const void *indices,unsigned count,
                              const void *vertex_buf,const void *fragment_buf,SceGxmFragmentProgram *colour,int colour_enabled,SceGxmFragmentProgram *kill,SceGxmDepthFunc depth,int zwrite){
 const d216_geometry g={topology,indices,count,vertex_buf,sceGxmProgramGetDefaultUniformBufferSize(sceGxmVertexProgramGetProgram(vertex)),
  fragment_buf,sceGxmProgramGetDefaultUniformBufferSize(sceGxmFragmentProgramGetProgram(colour))};
 d216_issue(kind,d,vertex,&g,colour,colour_enabled,kill,depth,zwrite);
}
#include "gpu_ram_copy.inc"   /* Claude 210: GE transfers to RAM kept on the GPU */
#include "shared_storage_gate.inc"   /* Claude D3: boot gate of storage-sharing surfaces */
/* Claude 244: a retired texture version was reclaimed only by gpu_epoch, i.e.
 * after a full Finish. With asynchronous presentation steady frames have no
 * Finish, so an animated texture filled the 128 retire slots in ~126 frames
 * and texture pressure forced complete() (~130 ms GPU drain) every ~10 s.
 * Pages are now also freed once a scene that ended after the retirement has
 * completed its fragment stage. Every packet that bound the old version was
 * recorded before the retirement and is submitted by the next end_scene; a
 * mixed run (whose prepared descriptor outlives end_scene inside its own
 * flush) keeps the epoch-only proof. */
static int texture_scene244_on=1;
static uint64_t texture_scene_pages244,texture_scene_retired244,texture_epoch_retired244;
static unsigned texture_scene244(void){
 const unsigned s=texture_scene244_on&&end125_gate&&!mixed.active&&!mixed.flushing&&end125_sequence<UINT_MAX?end125_sequence+1:0;
 if(s)texture_scene_retired244++;else texture_epoch_retired244++;
 return s;
}
static unsigned texture_done244(void){
 if(!texture_scene244_on||mixed.flushing)return 0;
 unsigned v,f;end125_poll(&v,&f);return end125_fragment_done244;
}
#include "grain286.inc"   /* Claude 286: native-resolution film grain */
/* Claude 283c: a partner rows apart (0404C000 at row 152 of 04000000) is no
   self read when the sampled rows of source miss every row of destination:
   no draw into destination writes them. c283e truck: 13 full 04000000
   snapshots (and full imports) per report while 04000000 held one dirty
   pixel. Unknown rows stay a self read. */
static int shared_read_apart283(const target *source,const target *destination){
 const int sh=shared_shift_rows(destination,source);if(!sh)return 0;
 unsigned r0=0,r1=0;
 if(sample_y1){r0=sample_y0;r1=sample_y1;}
 else if(!sho_texfoot_rows(sample_hull,source->gh,!tex_state.wrap_t,&r0,&r1)||!r1)r0=0,r1=0;
 const int d0=-sh,d1=(int)destination->gh-sh,apart=r1&&((int)r1<=d0||(int)r0>=d1);
 static unsigned logged;
 if(logged<12){logged++;fprintf(stderr,"SHARED_STORAGE read283 source=%08X destination=%08X rows=%u..%u explicit=%d destination_rows=%d..%d tex=%dx%d apart=%d\n",
  source->addr,destination->addr,r0,r1,sample_y1!=0,d0,d1,tex_state.w,tex_state.h,apart);}
 shared_reads_apart+=apart;
 return apart;
}
static SceGxmTexture texture_for(target *destination){
 if(!texture_pool){texture_pool=alloc_gpu(TEXTURE_BUDGET,1,0,NULL);legacy_alloc_note("texture_pool",TEXTURE_BUDGET);}
 B15_SCOPE(B15_TEXTURE);
 SHO_DRAW154_SCOPE(D138_EXPAND_TEXTURE);
 sho_at(AT_SAMPLE,0,tex_state.addr,(int)sample_y0,(int)sample_y1,tex_state.w,tex_state.h,(uint32_t)tex_state.stride,(uint32_t)tex_state.fmt|(uint32_t)tex_state.swizzled<<8|(uint32_t)(tex_state.max_level&7)<<12,(uint32_t)tex_state.min_filter|(uint32_t)tex_state.mag_filter<<8|(uint32_t)tex_state.wrap_s<<16|(uint32_t)tex_state.wrap_t<<24,destination?destination->addr:0);
 WALL44_SCOPE(W44_TEXTURE,0);
 game_watch_note(SHO_W_TEXTURE,tex_state.addr,render161_watch_pc());
 prepared_texture_w=prepared_texture_h=1;prepared_alpha_lo=prepared_alpha_hi=1;prepared_bound_src=NULL;
 if(!tex_state.addr||suppress_texture||semantic_clear||
   (!blend_state.write_colour&&!blend_state.write_alpha&&!blend_state.alpha_test&&!blend_state.colour_test))return white_texture;
 /* Claude 210: the bytes of a GE transfer still held on the GPU */
 {SceGxmTexture held;if(gpu_ram_copy_texture(&held))return held;}
 uint32_t a=canonical(tex_state.addr);target *source=get_target(a);
 if(source && source==destination && self130.ok && live_info[target_index(source)].fmt==tex_state.fmt && live_info[target_index(source)].stride==tex_state.stride){
  end_scene();import_target_rows(source,self130.sy0,self130.sy1);
  stencil_colour_ready(source);
  self130.used=1;self130_packets++;
  prepared_texture_w=source->gw;prepared_texture_h=source->gh;prepared_alpha_lo=0;prepared_alpha_hi=1;return source->texture;
 }
 /* Claude 208: a self read not proved apart samples a GPU copy taken before
    the draw, instead of the export + CPU decode of the same image. */
 if(source && source==destination && live_info[target_index(source)].fmt==tex_state.fmt && live_info[target_index(source)].stride==tex_state.stride &&
    !tex_state.swizzled && !tex_state.max_level){SceGxmTexture snapshot;if(derived_self_snapshot(source,&snapshot))return snapshot;}
 /* Claude D3: sampling a storage partner of the destination is a self read */
 if(source && destination && shared_pair(source,destination) && live_info[target_index(source)].fmt==tex_state.fmt && live_info[target_index(source)].stride==tex_state.stride &&
    !tex_state.swizzled && !tex_state.max_level && !shared_read_apart283(source,destination)){SceGxmTexture snapshot;shared_self_reads++;if(derived_self_snapshot(source,&snapshot))return snapshot;}
 /* Claude 206: a texture taller than the target is short only when the rows
    actually sampled (explicit rows, or the sampled hull against the texture's
    own height) reach past the target; rows never read do not force the CPU
    decoder. The full height is still remembered for the next re-creation. */
 unsigned sampled_rows206=(unsigned)tex_state.h;
 if(sample_y1)sampled_rows206=sample_y1;
 else if(!tex_state.swizzled&&!tex_state.max_level){unsigned r0=0,r1=0;if(sho_texfoot_rows(sample_hull,(unsigned)tex_state.h,!tex_state.wrap_t,&r0,&r1)&&r1)sampled_rows206=r1;}
 const int view_matches206=source&&source!=destination&&live_info[target_index(source)].fmt==tex_state.fmt&&live_info[target_index(source)].stride==tex_state.stride;
 const int short204=view_matches206&&sampled_rows206>source->gh&&
  source->gh<rows_max204(source->addr,live_info[target_index(source)].stride,live_info[target_index(source)].fmt);
 if(short204)want_rows204(source,(unsigned)tex_state.h);   /* this frame: guest-memory path below */
 else if(view_matches206&&(unsigned)tex_state.h>source->gh)remember_view_rows(source->addr,tex_state.stride,tex_state.fmt,(unsigned)tex_state.h);
 if(!short204 && source && source!=destination && live_info[target_index(source)].fmt==tex_state.fmt && live_info[target_index(source)].stride==tex_state.stride){
  unsigned proof0=0,proof1=0;
  if(sample_y1){proof0=sample_y0;proof1=sample_y1;}
  else if(!tex_state.swizzled&&!tex_state.max_level)sho_texfoot_rows(sample_hull,source->gh,!tex_state.wrap_t,&proof0,&proof1);
  if(texture160_can_defer(source,destination,proof1?proof0:0,proof1?proof1:source->gh))texture160_deferred++;
  else{texture160_fallback++;end_scene();}
  /* Recompute after the serial fallback exactly as before: flushing an older
     producer batch may change the global sampled hull. */
  unsigned r0=0,r1=0;
  if(sample_y1){r0=sample_y0;r1=sample_y1;}
  else if(!tex_state.swizzled&&!tex_state.max_level&&sho_texfoot_rows(sample_hull,source->gh,!tex_state.wrap_t,&r0,&r1)){texfoot_bounded++;texfoot_rows+=r1-r0;}
  if(r1){import_target_rows(source,r0,r1);stencil_colour_ready(source);prepared_bound_src=source;prepared_bound_r0=r0;prepared_bound_r1=r1;}
  else{import_target(source);stencil_colour_ready(source);texfoot_full++;}
  prepared_texture_w=source->gw;prepared_texture_h=source->gh;prepared_alpha_lo=0;prepared_alpha_hi=1;return source->texture;
 }
 /* 00.50: a texture inside a GPU render target (Origins renders a 64x64
    16-bit image at column 960 of target 04020000 and samples it the same
    frame). get_target only matches a target's start, so this used to take
    the CPU path every frame: full Finish, readback, CPU decode, upload. Here
    the same GPU storage is sampled through a texture view at the offset,
    exactly as the start-address case above samples the whole target: same
    format and stride, the rectangle inside the guest area, not the current
    destination, direct colour, unswizzled. Rows the CPU changed are imported
    first, as above. Everything else keeps the CPU path. */
 if(!source&&!tex_state.swizzled&&tex_state.fmt>=0&&tex_state.fmt<=3&&tex_state.w>0&&tex_state.h>0){
  const unsigned bpp=tex_state.fmt==3?4:2;
  for(unsigned i=0;i<nt;i++){
   target *t=&targets[i];const target_info *info=&live_info[i];
   if(t==destination||t->addr==SG_SHADOW||info->fmt!=tex_state.fmt||info->stride!=tex_state.stride||a<t->addr)continue;
   const uint32_t pitch=info->stride*bpp,off=a-t->addr,col_bytes=off%pitch;
   if(col_bytes%bpp)continue;
   const unsigned ty0=off/pitch,cx=col_bytes/bpp;
   if(cx+(unsigned)tex_state.w>t->gw)continue;
   if(ty0+(unsigned)tex_state.h>t->gh){if(ty0+(unsigned)tex_state.h<=rows_max204(t->addr,info->stride,info->fmt))want_rows204(t,ty0+(unsigned)tex_state.h);continue;}
   end_scene();
   import_target_rows(t,ty0,ty0+(unsigned)tex_state.h);
   stencil_colour_ready(t);
   const unsigned storage_stride=target_pitch(t);
   uint8_t *base=(uint8_t*)t->pixels+((size_t)ty0*scale*storage_stride+(size_t)cx*scale)*4;
   static SceGxmTexture view;
   if(sceGxmTextureInitLinearStrided(&view,base,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,tex_state.w*scale,tex_state.h*scale,storage_stride*4)<0)break;
   if(sho_gxm_sampler_configure(&view,SCE_GXM_TEXTURE_FILTER_POINT)<0)break;
   texture_subviews++;
   prepared_texture_w=tex_state.w;prepared_texture_h=tex_state.h;prepared_alpha_lo=0;prepared_alpha_hi=1;return view;
  }
 }
 /* Claude 208: a read of a live target's bytes in another texel format or
    through a palette, produced on the GPU instead of a readback and decode. */
 {SceGxmTexture derived;if(derived_view_texture(&derived))return derived;}
 access_texture(a,&tex_state);
 {SceGxmTexture grain;if(grain286_texture(a,&grain))return grain;}   /* Claude 286 */
 /* Claude 138: the decoder writes w x h RGBA texels; a buffer width below the
    texture width (Origins film grain 08D49240: CLUT4 128x128, TBW 32) left
    stride*h too small, the decode returned 0 and the grain drew white. */
 const unsigned texel_w138=(unsigned)tex_state.w>tex_state.stride?(unsigned)tex_state.w:tex_state.stride;
 unsigned bytes=texel_w138*(unsigned)tex_state.h*4;if(bytes<4096)bytes=4096;bytes=(bytes+4095)&~4095u;
 uint32_t tex_bytes173=tex_state.stride*tex_state.h*4,clut_bytes173=4096;
 if(tex173_enabled)sho_tex_ranges173(&tex_state,&clut_state,&tex_bytes173,&clut_bytes173);   /* Claude 173: bytes the decode reads */
 uint64_t gen=psp_mem_range_generation(a,tex_bytes173),cg=clut_state.addr?psp_mem_range_generation(clut_state.addr,clut_bytes173):0;
 texture_entry *entry=NULL;
 for(unsigned i=0;i<texture_count;i++)if(!memcmp(&texture_entries[i].state,&tex_state,sizeof tex_state)&&!memcmp(&texture_entries[i].clut,&clut_state,sizeof clut_state)){entry=&texture_entries[i];break;}
 if(entry&&entry->generation==gen&&(entry->clut_generation==cg||tex178_clut_same((unsigned)(entry-texture_entries),&clut_state,&entry->clut_generation,cg))){entry->used=++cache_clock;entry->gpu_epoch=gpu_epoch;prepared_texture_w=sceGxmTextureGetWidth(&entry->texture);prepared_texture_h=sceGxmTextureGetHeight(&entry->texture);prepared_alpha_lo=entry->alpha_lo;prepared_alpha_hi=entry->alpha_hi;return entry->texture;}
 /* 01.10: immutable pixel versions. SceGxmTexture is copied into packets;
    its backing pages remain pinned until a fully drained GPU epoch. Reclaim
    nothing during mixed_flush: complete() intentionally leaves that epoch live.
    Pool pressure retains the original blocking path, never overwrites a pin. */
 const int fresh172=!entry,texels172=entry&&entry->generation!=gen,clut172=entry&&entry->clut_generation!=cg;
 unsigned eviction112=0;
 if(!entry){
  texture_paths112[texture_count<128?2:3]++;
  /* Choose the victim BEFORE the immutable-allocation decision. A packet
     owns its copied descriptor; retiring pixels preserves the old binding. */
  if(texture_eviction112_enabled&&texture_versioning110_enabled&&texture_count==128){
   entry=&texture_entries[0];
   for(unsigned i=1;i<128;i++)if(texture_entries[i].used<entry->used)entry=&texture_entries[i];
   eviction112=1;if(entry->gpu_epoch!=gpu_epoch)texture_paths112[4]++;
  }
 }else texture_paths112[entry->bytes<bytes?5:entry->gpu_epoch==gpu_epoch?0:1]++;
 unsigned reclaimed110=sho_texture_reclaim244(texture_pages,texture_retired110,128,gpu_epoch,texture_done244(),&texture_scene_pages244);
 texture_bytes-=reclaimed110*4096;texture_reclaimed110+=reclaimed110;
 int versioned110=0;
 if(texture_versioning110_enabled&&((entry&&entry->pixels&&(entry->gpu_epoch==gpu_epoch||(texture_eviction112_enabled&&entry->bytes<bytes)))||(!entry&&texture_count<128))){
  unsigned fresh110=sho_texture_find110(texture_pages,sizeof texture_pages,bytes/4096);
  int retired110=entry&&entry->pixels?sho_texture_retire_slot110(texture_retired110,128):-1;
  if(fresh110!=UINT_MAX&&(!entry||!entry->pixels||retired110>=0)){
   if(!entry)entry=&texture_entries[texture_count++];
   if(entry->pixels)texture_retired110[retired110]=(sho_texture_retired110){entry->page,entry->pages,entry->gpu_epoch,texture_scene244()};
   memset(texture_pages+fresh110,1,bytes/4096);
   entry->page=fresh110;entry->pages=bytes/4096;entry->bytes=bytes;
   entry->pixels=texture_pool+fresh110*4096;texture_bytes+=bytes;
   /* An unsuccessful decode must never turn this allocation into a hit. */
   entry->generation=entry->clut_generation=UINT64_MAX;
   entry->gpu_epoch=gpu_epoch;versioned110=1;texture_versions110++;texture_paths112[6]+=eviction112;
  }else texture_pressure110++;
 }
 if(versioned110)texture_wait_skips++;
 else if(entry&&entry->pixels&&entry->bytes>=bytes&&entry->gpu_epoch!=gpu_epoch)texture_wait_skips++;
 else{texture_wait_kept++;texture_paths112[7]++;complete();
  unsigned freed110=sho_texture_reclaim110(texture_pages,texture_retired110,128,gpu_epoch);
  texture_bytes-=freed110*4096;texture_reclaimed110+=freed110;
 }
 if(!entry){
  if(texture_count<128)entry=&texture_entries[texture_count++];
  else{entry=&texture_entries[0];for(unsigned i=1;i<128;i++)if(texture_entries[i].used<entry->used)entry=&texture_entries[i];}
 }
 if(entry->bytes<bytes){
  CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
  if(entry->pixels){memset(texture_pages+entry->page,0,entry->pages);texture_bytes-=entry->bytes;entry->pixels=NULL;}
  unsigned needed=bytes/4096,start=UINT_MAX;
  for(;;){
   unsigned length=0;
   for(unsigned k=0;k<sizeof texture_pages;k++){
    length=texture_pages[k]?0:length+1;
    if(length==needed){start=k+1-needed;break;}
   }
   if(start!=UINT_MAX)break;
   texture_entry *old=NULL;
   for(unsigned i=0;i<texture_count;i++)if(&texture_entries[i]!=entry&&texture_entries[i].pixels&&(!old||texture_entries[i].used<old->used))old=&texture_entries[i];
   if(!old)game_fatal("CDRAM texture pool exhausted",bytes);
   memset(texture_pages+old->page,0,old->pages);texture_bytes-=old->bytes;memset(old,0,sizeof *old);
  }
  memset(texture_pages+start,1,needed);entry->page=start;entry->pages=needed;
  entry->pixels=texture_pool+start*4096;entry->bytes=bytes;texture_bytes+=bytes;
 }
 uint64_t at=sceKernelGetProcessTimeWide();
 if(texture_staging_bytes<entry->bytes){void *p=realloc(texture_staging,entry->bytes);if(!p)game_fatal("texture CPU staging",entry->bytes);texture_staging=p;texture_staging_bytes=entry->bytes;}
 int w,h;size_t padded;
 float alpha178_lo=1,alpha178_hi=0;
 size_t count=tex178_decode(&tex_state,&clut_state,texture_staging,entry->bytes/4,&w,&h,&alpha178_lo,&alpha178_hi);
 const int fast178=count!=0;
 if(!fast178)count=psp_render_decode_level_padded(&tex_state,0,&clut_state,texture_staging,entry->bytes/4,&w,&h,&padded);
 if(!count)return white_texture;
 entry->alpha_lo=1;entry->alpha_hi=0;
 if(fast178){entry->alpha_lo=alpha178_lo;entry->alpha_hi=alpha178_hi;}
 else for(size_t k=0;k<count;k++){float a=(texture_staging[k]>>24)/255.f;if(a<entry->alpha_lo)entry->alpha_lo=a;if(a>entry->alpha_hi)entry->alpha_hi=a;}
 memcpy(entry->pixels,texture_staging,count*4);texture_us+=sceKernelGetProcessTimeWide()-at;
 tex172_note(&tex_state,tex_state.fmt>=4?&clut_state:NULL,fresh172,texels172,clut172,sceKernelGetProcessTimeWide()-at);
 CHECK(sceGxmTextureInitLinearStrided(&entry->texture,entry->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,w,h,w*4));
 entry->state=tex_state;entry->clut=clut_state;entry->generation=gen;entry->clut_generation=cg;entry->used=++cache_clock;entry->gpu_epoch=gpu_epoch;uploads++;
 tex178_clut_save((unsigned)(entry-texture_entries),&clut_state);
 prepared_texture_w=w;prepared_texture_h=h;prepared_alpha_lo=entry->alpha_lo;prepared_alpha_hi=entry->alpha_hi;return entry->texture;
}
static sg_draw current_state(target *t){
 sg_draw d={0};d.target=t->addr;d.w=t->w;d.h=t->h;d.guest_w=t->gw;d.guest_h=t->gh;
 d.target_fmt=fb_fmt;memcpy(d.scissor,sc,sizeof sc);d.z_test=ztest;d.z_func=zfunc;d.z_write=zwrite;
 d.blend=blend_state.enable;d.src=blend_state.src;d.dst=blend_state.dst;d.eq=blend_state.eq;d.fixa=blend_state.fixa;d.fixb=blend_state.fixb;d.pixel_mask=blend_state.pixel_mask;
 d.write_colour=blend_state.write_colour;d.write_alpha=blend_state.write_alpha;
 d.stencil=blend_state.stencil_test;d.stencil_func=blend_state.stencil_func;d.stencil_ref=blend_state.stencil_ref;d.stencil_mask=blend_state.stencil_mask;d.op_fail=blend_state.op_sfail;d.op_zfail=blend_state.op_zfail;d.op_pass=blend_state.op_zpass;
 d.atest=blend_state.alpha_test?blend_state.alpha_func:-1;d.aref=blend_state.alpha_ref;d.amask=blend_state.alpha_mask;
 d.tex_enable=tex_state.addr&&!suppress_texture&&!semantic_clear&&
   (blend_state.write_colour||blend_state.write_alpha||blend_state.alpha_test||blend_state.colour_test);d.tex_func=tex_state.func;d.tcc=tex_state.tcc_rgba;d.dbl=tex_state.color_double;d.wrap_s=tex_state.wrap_s;d.wrap_t=tex_state.wrap_t;d.filter=tex_state.mag_filter==1;
 for(int i=0;i<3;i++){d.env[i]=((tex_state.env>>(i*8))&255)/255.f;d.fogcolour[i]=((fog_color>>(i*8))&255)/255.f;}
 d.fog=legacy_fog;d.light=light_plan.mode==2&&!semantic_clear;d.forward=light_plan.forward_mode;d.shadows=light_plan.use_shadows&&!light_plan.cookie_mode;
 d.strength=light_plan.strength;d.light_zs=light_plan.light_zs;d.light_zc=light_plan.light_zc;d.fog_end=light_plan.fog_end;d.fog_range=light_plan.fog_range;
 memcpy(d.light_matrix,light_plan.screen_to_light,64);memcpy(d.eye_matrix,light_plan.screen_to_eye,64);
 if(t->addr==SG_SHADOW){d.tex_enable=0;d.fog=0;d.light=0;d.blend=0;d.write_colour=1;d.write_alpha=1;d.stencil=0;d.z_test=1;d.z_func=semantic_clear?1:7;d.z_write=1;d.atest=-1;d.scissor[0]=d.scissor[1]=0;d.scissor[2]=(int)t->gw-1;d.scissor[3]=(int)t->gh-1;}
 stencil_note_pending(t,&d);
 return d;
}
static sho_live_selection model_selection(const sg_draw *d){
 sho_live_selection s={0};s.flags=SHO_CLIP|(d->atest>=0?SHO_ALPHA:0)|(d->light?SHO_LIGHT:0);
 /* Claude 155: model geometry is transformed on the GPU, so the CPU cannot
    prove it lies inside the scissor. The scissor itself usually can be
    exact in hardware: same tile-aligned proof as sho_live_select. A shader
    discard disables hidden-surface removal for the whole draw on SGX;
    region clip keeps HSR and rejects the same pixels. Device: GPU busy
    164 -> 96 ms per frame at the truck, frame 194 -> 180 ms. */
 {sg_draw guest=*d;guest.w=d->guest_w;guest.h=d->guest_h;
  const int sx=d->guest_w?(int)(d->w/d->guest_w):0,sy=d->guest_h?(int)(d->h/d->guest_h):0;
  if(sx>0&&sx==sy&&d->w==d->guest_w*(unsigned)sx&&d->h==d->guest_h*(unsigned)sy&&sho_tile_clip(&guest,sx,s.clip)){s.tile=1;s.flags&=~SHO_CLIP;}}
 unsigned normal=sho_fast_alpha_supported(d,s.flags)?8+(d->tex_enable?d->tex_func:5)*8+s.flags:s.flags;
 normal=sho_light_variant(d,normal);
 /* No geometry-dependent alpha/affine/zero-beam/prepass assumptions on
    model inputs. Preserve shader scissor and legacy fog when active. */
 s.material=sho_material_select(d,NULL,normal,shadow_on);
 s.material.state|=SHO_S_EARLY_ALPHA|SHO_S_NO_FLIP;
 if(d->light||d->target==SG_SHADOW)s.material.state|=SHO_S_R16_SHADOW;
 return s;
}
static int live_model_ok(void){
 model_queries++;int reason=!model_enabled?SHO_MODEL_DISABLED:model_reason;
 if(reason==SHO_MODEL_ACCEPT&&blend_state.shade_flat&&light_plan.mode!=1)reason=SHO_MODEL_FLAT;
 model_admission[reason]++;model_admission_vertices[reason]+=model_prim_vertices;
 if(reason==SHO_MODEL_ACCEPT){model_accepted++;return 1;}return 0;
}
#include "resident93.inc"
/* Keep the old invalidation policy in A/B mode0. */
static int prepared98_enabled(void){return resident_mode93!=0;}
void sho_ge_model_begin(const psp_xform_state *xs){
 render156_front_flush();mixed_flush();if(mixed.active)game_fatal("nested model PRIM",0);
 if(!mixed_enabled)return;
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("mixed target absent",0);
 /* In-place feedback/CLUT aliases require per-run source resolution. Keep the
    conservative 00.41 path; no newly cached read may see a stale framebuffer. */
 if(t->addr!=SG_SHADOW){
  uint64_t lo=t->addr,hi=lo+(uint64_t)fb_stride*t->gh*(fb_fmt==3?4:2);
  uint64_t tex=canonical(tex_state.addr),end=tex+(uint64_t)tex_state.stride*tex_state.h*4;
  uint64_t cl=canonical(clut_state.addr);
  if((tex_state.addr&&tex<hi&&end>lo)||(clut_state.addr&&cl<hi&&cl+4096>lo))return;
 }
 if(!mixed.vertices){mixed.vertices=malloc(MIXED_VERTICES*52);if(!mixed.vertices)game_fatal("mixed CPU staging allocation",MIXED_VERTICES*52);}
 mixed.t=t;mixed.d=current_state(t);mixed.d.texscale[0]=mixed.d.texscale[1]=1;mixed.d.texture_addr=canonical(tex_state.addr);
 sho_model_prepare(xs,t->gw,t->gh,&mixed.u);memset(&mixed.light,0,sizeof mixed.light);
 if(t->addr!=SG_SHADOW)sho_ge_model_light_state(mixed.light.u);
 else{mixed.u.u[7][2]=0;mixed.u.u[11][0]=0;}
 mixed.prepared=0;mixed.count=0;mixed.bounds=sho_mixed_empty();mixed.active=1;mixed_prims++;
}
void sho_ge_model_end(void){mixed_flush();mixed.active=0;mixed.prepared=0;}
static void mixed_flush(void){
 if(!mixed.count||mixed.flushing)return;
 uint64_t at=sceKernelGetProcessTimeWide();mixed.flushing=1;
 unsigned n=mixed.count;sho_mixed_bounds bounds=mixed.bounds;mixed.count=0;mixed.bounds=sho_mixed_empty();
 flush_batch();if(stream_used+n>STREAM_VERTICES){complete();stream_reset();}
 target *t=mixed.t;
 int x0=(int)floorf(bounds.x0)-1,y0=(int)floorf(bounds.y0)-1,x1=(int)ceilf(bounds.x1)+1,y1=(int)ceilf(bounds.y1)+1;
#ifdef SHO_ALIAS282
 a282_raw_x1=bounds.x1;a282_scissor_x2=mixed.d.scissor[2];
#endif
 if(x0<mixed.d.scissor[0])x0=mixed.d.scissor[0];if(y0<mixed.d.scissor[1])y0=mixed.d.scissor[1];
 if(x1>mixed.d.scissor[2]+1)x1=mixed.d.scissor[2]+1;if(y1>mixed.d.scissor[3]+1)y1=mixed.d.scissor[3]+1;
 if(x0<0)x0=0;if(y0<0)y0=0;if(x1>(int)t->gw)x1=t->gw;if(y1>(int)t->gh)y1=t->gh;
 if(x1<x0)x1=x0;if(y1<y0)y1=y0;
 if(!mixed.prepared){
  uint64_t prep=sceKernelGetProcessTimeWide();sample_y0=sample_y1=0;sample_hull.known=0;
  mixed.texture=texture_for(t);mixed.tw=prepared_texture_w;mixed.th=prepared_texture_h;mixed.prepared=1;
  mixed_prepares++;mixed_prepare_us+=sceKernelGetProcessTimeWide()-prep;
 }
 draw_y0=y0;draw_y1=y1;begin_live(t);
 if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 live_packet *p=&packets[packet_count++];
 *p=(live_packet){.d=mixed.d,.texture=mixed.texture,.first=stream_used,.tw=mixed.tw,.th=mixed.th,.model=1,.model_uniforms=mixed.u,.model_light=mixed.light};
 p->d.n=n;p->selection=model_selection(&p->d);p->stencil_footprint=(sho_rect){x0,y0,x1,y1};
 memcpy(stream+stream_used*13,mixed.vertices,n*52);stream_used+=n;
 if(t->addr!=SG_SHADOW&&(p->d.write_colour||p->d.write_alpha||p->d.stencil))mark_target_dirty(t,(sho_rect){x0,y0,x1,y1});
#ifdef SHO_ALIAS282
 a282_raw_x1=-1;a282_scissor_x2=-1;
#endif
 opt_packets++;mixed_chunks++;uint64_t elapsed=sceKernelGetProcessTimeWide()-at;mixed_flush_us+=elapsed;model_queue_us+=elapsed;mixed.flushing=0;
}
static void mixed_room(unsigned n){if(n>MIXED_VERTICES)game_fatal("mixed append size",n);if(mixed.count+n>MIXED_VERTICES)mixed_flush();}
static void mixed_cpu_append(int primitive,const psp_vertex *v,int count){
 if(primitive!=PSP_PRIM_TRIANGLES||count%3)game_fatal("mixed CPU retry topology",primitive);
 for(int j=0;j<count;j+=3){
  float screen_bounds[39]={0};
  for(int k=0;k<3;k++){screen_bounds[k*13]=v[j+k].precise?v[j+k].precise_x:v[j+k].x/16.f;screen_bounds[k*13+1]=v[j+k].precise?v[j+k].precise_y:v[j+k].y/16.f;}
  if(sho_triangle_outside(&mixed.d,screen_bounds)){opt_rejected_vertices+=3;continue;}
  mixed_room(3);
  for(int k=0;k<3;k++){
   float *o=mixed.vertices+mixed.count++*13;sho_mixed_screen(o,v+j+k);sho_mixed_bound(&mixed.bounds,o[0],o[1]);
  }
  mixed_cpu_vertices+=3;
 }
}
static void queue_model_triangles(const psp_model_vertex *v,unsigned n,const psp_xform_state *xs,const sho_model_projection *projected){
 if(!n)return;
 if(mixed.active){
  mixed_room(n);
  for(unsigned j=0;j<n;j++){sho_mixed_model(mixed.vertices+mixed.count++*13,v+j);sho_mixed_bound(&mixed.bounds,projected[j].x,projected[j].y);}
  model_gpu_vertices+=n;mixed_gpu_vertices+=n;
  if(mixed.light.u[4][3])model_lit_vertices+=n;if(mixed.u.u[11][0])model_tgen_vertices+=n;if(mixed.t->addr==SG_SHADOW)model_shadow_vertices+=n;
  return;
 }
 uint64_t at=sceKernelGetProcessTimeWide();flush_batch();
 if(stream_used+n>STREAM_VERTICES){complete();stream_reset();}
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("model shadow target absent",0);
 /* Without screen-space texture bounds, retain a conservative full-source
    import and full scissor destination proof. No alias/lifetime shortcut. */
 sample_y0=sample_y1=0;sample_hull.known=0;
 SceGxmTexture texture=texture_for(t);
 draw_y0=sc[1]>0?(unsigned)sc[1]:0;draw_y1=sc[3]>=0?(unsigned)sc[3]+1:0;
 if(draw_y0>t->gh)draw_y0=t->gh;if(draw_y1>t->gh)draw_y1=t->gh;
 begin_live(t);if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 live_packet *p=&packets[packet_count++];
 *p=(live_packet){.d=current_state(t),.texture=texture,.first=stream_used,.tw=prepared_texture_w,.th=prepared_texture_h,.model=1};
 p->d.n=n;p->d.texscale[0]=p->d.texscale[1]=1;p->d.texture_addr=canonical(tex_state.addr);
 p->selection=model_selection(&p->d);sho_model_prepare(xs,t->gw,t->gh,&p->model_uniforms);
 if(t->addr!=SG_SHADOW)sho_ge_model_light_state(p->model_light.u);
 else{p->model_uniforms.u[7][2]=0;p->model_uniforms.u[11][0]=0;}
 for(unsigned j=0;j<n;j++){
  float *out=stream+stream_used++*13;memcpy(out,v[j].pos,12);
  for(unsigned k=0;k<4;k++)out[3+k]=((v[j].rgba>>(8*k))&255)/255.f;
  out[7]=v[j].u;out[8]=v[j].v;memcpy(out+9,v[j].nrm,12);out[12]=1;
 }
 if(t->addr!=SG_SHADOW&&(p->d.write_colour||p->d.write_alpha||p->d.stencil)){
  int x0=sc[0]>0?sc[0]:0,x1=sc[2]+1;if(x1>(int)t->gw)x1=t->gw;
  mark_target_dirty(t,(sho_rect){x0,(int)draw_y0,x1,(int)draw_y1});
 }
 opt_packets++;model_gpu_vertices+=n;if(p->model_light.u[4][3])model_lit_vertices+=n;
 if(p->model_uniforms.u[11][0])model_tgen_vertices+=n;if(t->addr==SG_SHADOW)model_shadow_vertices+=n;
 model_queue_us+=sceKernelGetProcessTimeWide()-at;
}
static void model_run(const psp_model_vertex *v,unsigned n,int gpu,const psp_xform_state *xs,const sho_model_projection *projected){
 if(!n)return;
 if(gpu)queue_model_triangles(v,n,xs,projected);
 else{if(!mixed.active)flush_batch();uint64_t at=sceKernelGetProcessTimeWide();sho_ge_model_fallback(PSP_PRIM_TRIANGLES,v,n);model_fallback_us+=sceKernelGetProcessTimeWide()-at;model_fallback_vertices+=n;}
}
/* 00.60: clip-plane outcode of a model vertex, set only when the float
   projection is beyond the plane by more than its error bound: bit 0/1 x>w /
   x<-w, 2/3 y>w / y<-w, 4 w<0. A triangle whose three vertices share a bit is
   rejected by the exact emitter as XY/EYE (early43), so it is dropped here
   instead of going through CPU retry.
   00.67: the GE cuts the combined WVP and every product/partial sum to 16
   significant bits, so its error scales with |P|.|V|.|W|.|pos| (bound67),
   not with the possibly cancelled result. Margin = float error + 1e-3 of the
   result + 2^-10 of that magnitude (tests/outcode67_test.c, exact early43). */
static uint64_t model_offscreen_vertices;
static float model_bound67[4][4];
static int model_bound_prepare67(const psp_xform_state *s){
 double eye[4][4]={{0}};float b[4][4];
 for(int y=0;y<3;y++)for(int x=0;x<4;x++){
  double v=x==3?fabs((double)s->view[9+y]):0;
  for(int k=0;k<3;k++)v+=fabs((double)s->view[k*3+y])*fabs((double)s->world[x*3+k]);
  eye[y][x]=v;
 }
 eye[3][3]=1;
 for(int y=0;y<4;y++)for(int x=0;x<4;x++){double v=0;for(int k=0;k<4;k++)v+=fabs((double)s->proj[k*4+y])*eye[k][x];b[y][x]=(float)v;}
 if(!memcmp(b,model_bound67,sizeof b))return 0;
 memcpy(model_bound67,b,sizeof b);return 1;
}
static unsigned model_outcode(const sho_model_uniforms *o,const psp_model_vertex *v){
 float c[4],e[4],g[4];
 for(int y=0;y<4;y++){
  float a=o->u[y][0]*v->pos[0],b=o->u[y][1]*v->pos[1],d=o->u[y][2]*v->pos[2],f=o->u[y][3];
  c[y]=((a+b)+d)+f;e[y]=32*FLT_EPSILON*(fabsf(a)+fabsf(b)+fabsf(d)+fabsf(f)+1);
  g[y]=0x1p-10f*(model_bound67[y][0]*fabsf(v->pos[0])+model_bound67[y][1]*fabsf(v->pos[1])+model_bound67[y][2]*fabsf(v->pos[2])+model_bound67[y][3]);
  if(!isfinite(c[y])||!isfinite(g[y]))return 0;
 }
 unsigned out=0;const float w=c[3];
 for(int i=0;i<2;i++){
  const float m=e[i]+e[3]+g[i]+g[3]+1e-3f*(fabsf(c[i])+fabsf(w));
  if(c[i]-w>m)out|=1u<<(2*i);
  if(-c[i]-w>m)out|=2u<<(2*i);
 }
 if(w<-(e[3]+g[3]+1e-3f*fabsf(w)))out|=16;
 return out;
}
static unsigned renderer_proof88_selftest(void){
 if(!sho_selftests_on()){   /* boot1: the same C on every console; GE PROOF SELFTEST88 errors=0 */
  memset(sho_contexts88,0,sizeof sho_contexts88);memset(sho_vertices88,0,sizeof sho_vertices88);
  sho_serial88=sho_token88=0;sho_enabled88=1;
  sho_lookups88=sho_hits88=sho_context_hits88=sho_context_misses88=sho_checks88=sho_errors88=sho_hit_serial88=0;
  return 0;
 }
 float saved_bound[4][4];memcpy(saved_bound,model_bound67,sizeof saved_bound);
 unsigned errors=0;
 for(unsigned i=0;i<2048;i++){
  psp_xform_state s={0};s.world[0]=s.world[4]=s.world[8]=s.view[0]=s.view[4]=s.view[8]=1;
  s.proj[0]=s.proj[5]=1;s.proj[10]=-.5f;s.proj[11]=-1;s.world[9]=(i/128%4)*.03f;
  s.tex_w=s.tex_h=256;s.tex_map_mode=(i/17)&1;s.tex_proj_mode=(i/23)&1;
  s.tgen[0]=s.tgen[4]=s.tgen[8]=1;
  sho_model_uniforms u;sho_model_prepare(&s,480,272,&u);model_bound_prepare67(&s);
  psp_model_vertex v={.pos={(int)(i%11)-5,(int)(i%7)-3,-2},.nrm={0,0,1},.u=32,.v=64};
  if(i%13==0)v.u=NAN;if(i%19==0)v.nrm[0]=INFINITY;if(i%29==0)v.pos[2]=0;
  sho_proof88_begin(&u,i&1,model_bound67,model_outcode);
  for(unsigned repeat=0;repeat<2;repeat++){
   sho_proof65_result a=sho_proof88_reference(&v,model_outcode),b=sho_proof88_classify(&v,model_outcode);
   errors+=a.safe!=b.safe||a.outcode!=b.outcode||(a.safe&&memcmp(&a.p,&b.p,sizeof a.p));
  }
 }
 fprintf(stderr,"GE PROOF SELFTEST88 errors=%u cases=4096 hits=%llu cache_bytes=%u persistent_value_memo=1\n",errors,(unsigned long long)sho_hits88,(unsigned)(sizeof sho_contexts88+sizeof sho_vertices88));
 memcpy(model_bound67,saved_bound,sizeof saved_bound);
 memset(sho_contexts88,0,sizeof sho_contexts88);memset(sho_vertices88,0,sizeof sho_vertices88);
 sho_serial88=sho_token88=0;sho_enabled88=!errors;
 sho_lookups88=sho_hits88=sho_context_hits88=sho_context_misses88=sho_checks88=sho_errors88=sho_hit_serial88=0;
 return errors;
}
#include "homogeneous96.inc"
#include "weighted109.inc"
/* Claude 210 diagnostic: the record lines, comparable with the desktop
   host's FRAMEMODEL/FRAMEDRAW (same projection helper, same fields). */
static void frame_record_model(const char *path,int prim,const psp_model_vertex *v,int count,const psp_xform_state *xs){
 char prefix[48];snprintf(prefix,sizeof prefix,"VITAMODEL path=%s",path);
 sho_frame_model_line(stderr,prefix,frame_record_n++,fb_addr,fb_fmt,sc,tex_state.addr?canonical(tex_state.addr):0u,tex_state.fmt,tex_state.w,tex_state.h,
  clut_state.addr,blend_state.enable,blend_state.src,blend_state.dst,blend_state.eq,blend_state.fixa,blend_state.fixb,blend_state.pixel_mask,
  blend_state.write_colour,blend_state.write_alpha,ztest,zwrite,prim,v,count,xs);
}
static void frame_record_draw(int prim,const psp_vertex *v,int count){
 if(count<=0)return;
 float u0=v[0].u,u1=v[0].u,v0=v[0].v,v1=v[0].v,x0=v[0].x/16.f,x1=x0,y0=v[0].y/16.f,y1=y0;
 for(int i=1;i<count;i++){if(v[i].u<u0)u0=v[i].u;if(v[i].u>u1)u1=v[i].u;if(v[i].v<v0)v0=v[i].v;if(v[i].v>v1)v1=v[i].v;
  const float x=v[i].x/16.f,y=v[i].y/16.f;if(x<x0)x0=x;if(x>x1)x1=x;if(y<y0)y0=y;if(y>y1)y1=y;}
 fprintf(stderr,"VITADRAW n=%llu target=%08X tfmt=%d sc=%d,%d-%d,%d prim=%d count=%d ss=%d tex=%08X fmt=%d %dx%d stride=%u func=%d mag=%d wrap=%d,%d clut=%08X shift=%d blend=%d %d/%d/%d fixa=%06X fixb=%06X wc=%d wa=%d pmask=%08X rgba0=%08X u=%.1f..%.1f v=%.1f..%.1f x=%.1f..%.1f y=%.1f..%.1f\n",
  frame_record_n++,fb_addr,fb_fmt,sc[0],sc[1],sc[2],sc[3],prim,count,v[0].screen_space,tex_state.addr?canonical(tex_state.addr):0u,tex_state.fmt,tex_state.w,tex_state.h,(unsigned)tex_state.stride,
  tex_state.func,tex_state.mag_filter,tex_state.wrap_s,tex_state.wrap_t,clut_state.addr,clut_state.shift,blend_state.enable,blend_state.src,blend_state.dst,blend_state.eq,
  blend_state.fixa&0xFFFFFFu,blend_state.fixb&0xFFFFFFu,blend_state.write_colour,blend_state.write_alpha,blend_state.pixel_mask,v[0].rgba,u0,u1,v0,v1,x0,x1,y0,y1);
}
static void live_draw_model(int prim,const psp_model_vertex *v,int count,const psp_xform_state *xs){
 B15_SCOPE(B15_MODEL);
 if(frame_record_state==1)frame_record_model("generic",prim,v,count,xs);
 if(count<=0)return;
 if(count>256){game_fatal("model decode batch exceeds contract",count);return;}
 if(live_draw_homogeneous96(prim,v,count,xs))return;
 /* Classify once per decoded vertex. Keep ordered triangle runs; neither
    CPU clipping nor resource coherence is allowed to reorder the frame. */
 uint64_t at=sceKernelGetProcessTimeWide();target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("model proof shadow target absent",0);
 sho_model_uniforms u;sho_model_prepare(xs,t->gw,t->gh,&u);
 /* The 00.65 memo keys on the uniforms; the outcode margin also depends on
    the separate matrix magnitudes, so a new bound67 starts a new epoch. */
 if(model_bound_prepare67(xs)&&!++sho_proof65_epoch){memset(sho_proof65_cache,0,sizeof sho_proof65_cache);sho_proof65_epoch=1;}
 sho_proof65_begin(&u,xs->lighting&&light_plan.mode!=1);
 sho_proof88_begin(&u,xs->lighting&&light_plan.mode!=1,model_bound67,model_outcode);
 sho_model_projection projected[256];unsigned char safe[256],outcode[256];
 for(int i=0;i<count;i++){
  sho_proof65_result proof=sho_proof88_classify(&v[i],model_outcode);
  safe[i]=proof.safe;outcode[i]=proof.outcode;projected[i]=proof.p;
 }
 model_decode_vertices+=count;model_proof_us+=sceKernelGetProcessTimeWide()-at;
 psp_model_vertex run[768];sho_model_projection run_projection[768];unsigned used=0;int run_gpu=-1;
 for(unsigned tri=0;tri<sho_model_triangle_count(prim,(unsigned)count);tri++){
  unsigned ix[3];sho_model_indices(prim,tri,ix);int gpu=safe[ix[0]]&&safe[ix[1]]&&safe[ix[2]];
  /* Equal-position strip connectors cannot produce fragments on either
     path, even when their UV/color attributes differ. */
  if(!memcmp(v[ix[0]].pos,v[ix[1]].pos,12)||!memcmp(v[ix[1]].pos,v[ix[2]].pos,12)||!memcmp(v[ix[0]].pos,v[ix[2]].pos,12)){model_culled_vertices+=3;continue;}
  if(!gpu&&(outcode[ix[0]]&outcode[ix[1]]&outcode[ix[2]])){model_offscreen_vertices+=3;continue;}
  if(gpu&&xs->cull_enable){
   sho_model_projection p[]={projected[ix[0]],projected[ix[1]],projected[ix[2]]};float area=sho_model_area(p);
   /* Quantized GE cull is ambiguous for thin triangles: preserve fallback. */
   float perimeter=fabsf(p[1].x-p[0].x)+fabsf(p[1].y-p[0].y)+fabsf(p[2].x-p[0].x)+fabsf(p[2].y-p[0].y);
   if(fabsf(area)<4+perimeter*.25f)gpu=0;
   else if((area<0)==(xs->cull_ccw!=0)){model_culled_vertices+=3;continue;}
  }
  if(run_gpu!=gpu){model_run(run,used,run_gpu,xs,run_projection);used=0;run_gpu=gpu;}
  for(int k=0;k<3;k++){run[used]=v[ix[k]];if(gpu)run_projection[used]=projected[ix[k]];used++;}
 }
 model_run(run,used,run_gpu,xs,run_projection);if(!mixed.active)flush_batch();
}
static void append_vertex(const psp_vertex *v){
 float *p=stream+stream_used++*13;p[0]=v->precise?v->precise_x:v->x/16.f;p[1]=v->precise?v->precise_y:v->y/16.f;p[2]=v->z/65535.f;
 for(int i=0;i<4;i++)p[3+i]=((v->rgba>>(i*8))&255)/255.f;p[7]=v->u;p[8]=v->v;p[9]=v->fog/255.f;p[10]=v->inv_w;p[11]=v->tex_q;p[12]=0;batch_count++;
}
typedef struct {target *t;sg_draw state;} live_emission;
static void emit_triangle(const psp_vertex v[3],void *opaque){
 live_emission *e=opaque;
 /* The proven 00.13 trivial reject preserves all ambiguous edge cases. It
    avoids uploading whole triangles already outside viewport/scissor. */
 float bounds[39]={0};
 for(unsigned k=0;k<3;k++){
  bounds[k*13]=v[k].precise?v[k].precise_x:v[k].x/16.f;
  bounds[k*13+1]=v[k].precise?v[k].precise_y:v[k].y/16.f;
 }
 if(sho_triangle_outside(&e->state,bounds)){opt_rejected_vertices+=3;return;}
 /* Reserve actual expanded vertices, including splits inside one GE packet.
    Finish before recycling storage that may still be in use by the GPU. */
 if(!sho_primitive_room(stream_used,batch_count,STREAM_VERTICES,3)){complete();stream_reset();}
 if(!batch_count){
  batch_texture=texture_for(e->t);batch_bound_src=prepared_bound_src;batch_bound_r0=prepared_bound_r0;batch_bound_r1=prepared_bound_r1;batch_texture_w=prepared_texture_w;batch_texture_h=prepared_texture_h;batch_alpha_lo=prepared_alpha_lo;batch_alpha_hi=prepared_alpha_hi;
  begin_live(e->t);batch_first=stream_used;batch_state=e->state;
 }
 for(unsigned i=0;i<3;i++){
  psp_vertex vertex=v[i];if(blend_state.shade_flat)vertex.rgba=v[2].rgba;
  append_vertex(&vertex);
 }
}
static void emit_line_pixel(const psp_vertex *v,void *opaque){sho_expand_point(v,emit_triangle,opaque);}
static uint64_t quad139_direct,quad139_rejected,quad139_boundary;
static void emit_quad139(const psp_vertex *a,const psp_vertex *b,int point,live_emission *e){
 /* Retain the original per-triangle split at an arena/U16 boundary. */
 if(!sho_primitive_room(stream_used,batch_count,STREAM_VERTICES,6)){
  quad139_boundary++;
  if(point)sho_expand_point(a,emit_triangle,e);else sho_expand_sprite(a,b,emit_triangle,e);
  return;
 }
 float q[4][13];sho_quad_stream139(q,a,b,point);
 quad139_direct++;
 if(sho_triangle_outside(&e->state,&q[0][0])){
  opt_rejected_vertices+=6;quad139_rejected++;return;
 }
 if(!batch_count){
  batch_texture=texture_for(e->t);batch_bound_src=prepared_bound_src;batch_bound_r0=prepared_bound_r0;batch_bound_r1=prepared_bound_r1;batch_texture_w=prepared_texture_w;batch_texture_h=prepared_texture_h;batch_alpha_lo=prepared_alpha_lo;batch_alpha_hi=prepared_alpha_hi;
  begin_live(e->t);batch_first=stream_used;batch_state=e->state;
 }
 const unsigned order[6]={0,1,2,0,2,3};
 for(unsigned k=0;k<6;k++)memcpy(stream+(stream_used+k)*13,q[order[k]],52);
 stream_used+=6;batch_count+=6;
}
#include "sprite79.inc"   /* Claude 79: transformed sprites on the GPU (instanced) */
static void transfer_copy(void *dst,unsigned dp,unsigned dx,unsigned dy,
 const void *src,unsigned sp,unsigned sx,unsigned sy,unsigned w,unsigned h){
 if(f273.pending&&!live_scene_open&&f273_overlaps(src,4u))f273_flush();
 f273_note_write(dst,4u);
 uint64_t at=sceKernelGetProcessTimeWide();
 CHECK(sceGxmTransferCopy(w,h,0,0,SCE_GXM_TRANSFER_COLORKEY_NONE,
   SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,src,sx,sy,sp*4,
   SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,dst,dx,dy,dp*4,NULL,0,NULL));
 CHECK(sceGxmTransferFinish());transfer_us+=sceKernelGetProcessTimeWide()-at;transfer_count++;
}
#include "present127.inc"
#include "native_output06.inc"
static void copy_program_init(void){
 /* Cached scratch is never GPU-mapped. DMA touches only uncached transfer
    storage; worker joins precede DMA reuse. No cache-maintenance syscall or
    privileged profiling plugin is needed. Allocate before selftest snapshots. */
 /* Device143 proved a regression. Keep its code archived, not selected or
    allocated in the working build; COPY146 is the verified fallback. */
 copy147_ok=0;
 fprintf(stderr,"COPY147 disabled reason=device143_regression fallback=COPY146\n");

 for(unsigned fast=0;fast<2;fast++)for(unsigned mode=0;mode<2;mode++){
  SceGxmProgram *p=compile_shader("live_copy_f.cg",1,(mode?7:6)+(fast?8:0));
  if((unsigned)!!sceGxmProgramIsDiscardUsed(p)!=mode)game_fatal("copy coverage shader ABI",mode);
  SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));
  copy_uniform[fast][mode]=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,copy_uniform[fast][mode],24);
  SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;
  b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
  b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;
  b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
  CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,fast?affine_vs[0]:vs,&copy_fp[fast][mode]));
  fprintf(stderr,"COPY PROGRAM fast146=%u coverage=%u pass_type=%08X discard=%d\n",fast,mode,(unsigned)sceGxmFragmentProgramGetPassType(copy_fp[fast][mode]),sceGxmProgramIsDiscardUsed(p));
 }
 sg_draw d={0};d.tex_enable=d.tcc=d.write_colour=d.write_alpha=1;d.tex_func=3;d.atest=-1;
 sho_material_state state=sho_material_select(&d,NULL,8+3*8+SHO_CLIP,0);
 unsigned key=sho_material_intern(material_cache,&material_count,state);
 if(key==UINT_MAX)game_fatal("copy reference material",key);
 copy_reference_fp=program_for(&d,key);copy_reference_uniform=funiform[key];
 fprintf(stderr,"COPY REFERENCE PROGRAM key=%u pass_type=%08X\n",key,(unsigned)sceGxmFragmentProgramGetPassType(copy_reference_fp));
 nout06_init();
}
/* 00.73 diagnostic: what the copy path costs per call. */
extern int origins_movie_active(void);
static void copy_shader_submit179(target *dst,target *src,const sho_copy_rect *r,unsigned n,const psp_blend_state *blend,int ordered){
 sho_at(AT_COPY,0,dst->addr,r[0].dy,r[0].dy+r[0].h,r[0].dx,r[0].dx+r[0].w,src->addr,(uint32_t)r[0].sy,(uint32_t)r[0].sx,n);
 /* The ordinary and hardware-test paths share this entire submission code.
    Eligibility already proved no observable depth/stencil/blend/test writes. */
 if(ordered){
  /* Same-context fragment producers precede this fragment consumer. CPU
     observers/imports have their own fences; do not drain the entire GPU. */
  end_scene();
  if(n==1&&copy_pipeline==1)present193_before_copy(dst,r[0].dx*scale,r[0].dy*scale,r[0].w*scale,r[0].h*scale);
  else present127_before_target_write(dst);
 }else complete();
 probe167_before_write(dst,3);
 if(copy_pipeline==COPY_POOL147){
  if(!copy147_ok)game_fatal("COPY147 disabled route",0);
  for(unsigned k=0;k<n;k++){
   unsigned w=r[k].w*scale,h=r[k].h*scale,pitch=(w+7)&~7;
   if((uint64_t)pitch*h*4>COPY147_BYTES)game_fatal("COPY147 staging bounds",w);
   uint64_t at147=sceKernelGetProcessTimeWide();
   transfer_copy(copy147_transfer,pitch,0,0,src->pixels,target_pitch(src),r[k].sx*scale,r[k].sy*scale,w,h);
   copy147_in_us+=sceKernelGetProcessTimeWide()-at147;at147=sceKernelGetProcessTimeWide();
   sho_copy147_process(copy147_cached,copy147_transfer,w,h,pitch,r[k].dx,r[k].dy,scale,blend->dither,blend->dither_m);
   copy147_kernel_us+=sceKernelGetProcessTimeWide()-at147;at147=sceKernelGetProcessTimeWide();
   transfer_copy(dst->pixels,target_pitch(dst),r[k].dx*scale,r[k].dy*scale,copy147_transfer,pitch,0,0,w,h);
   copy147_out_us+=sceKernelGetProcessTimeWide()-at147;copy147_calls++;
  }
  int fi147=target_fence_index145(dst);if(fi147>=0)sho_target_fence_invalidate145(&target_fences145[fi147]);
  return;
 }
 if(copy_pipeline==COPY_CPU){
  uint64_t at=sceKernelGetProcessTimeWide();unsigned sp=target_pitch(src),dp=target_pitch(dst);
  for(unsigned k=0;k<n;k++)for(unsigned y=0;y<r[k].h*(unsigned)scale;y++){
   unsigned width=r[k].w*scale,dx=r[k].dx*scale,dy=r[k].dy*scale+y;
   if(width>4096)game_fatal("copy staging width",width);
   memcpy(cpu_row,(uint32_t*)src->pixels+(r[k].sy*scale+y)*sp+r[k].sx*scale,width*4);
   sho_copy_row_565(cpu_row,cpu_row,width,dx,dy,scale,blend);
   memcpy((uint32_t*)dst->pixels+dy*dp+dx,cpu_row,width*4);
  }
  copy_fallback_us+=sceKernelGetProcessTimeWide()-at;copy_fallback_count++;return;
 }
 if(!sho_primitive_room(stream_used,0,STREAM_VERTICES,n*6)){
  if(ordered){complete();copy179_room_drains++;} /* actual vertex bank reuse */
  stream_reset();
 }
 float *vertices=stream+stream_used*13;const unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<n;k++)for(unsigned j=0;j<6;j++){
  float *v=vertices+(k*6+j)*13;memset(v,0,52);unsigned c=order[j];
  v[0]=r[k].dx+((c==1||c==2)?r[k].w:0);v[1]=r[k].dy+(c>=2?r[k].h:0);
  v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;
  v[7]=r[k].sx+((c==1||c==2)?r[k].w:0);v[8]=r[k].sy+(c>=2?r[k].h:0);
 }
 stream_used+=n*6;uint64_t at=sceKernelGetProcessTimeWide();
 int no_ds=copy_pipeline<COPY_CPU&&(copy_pipeline&1);
 if(!no_ds){target_materialize_depth259(dst);sceGxmDepthStencilSurfaceSetForceLoadMode(&dst->ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);}
 uint64_t xe197=0,ye197=0;int valid_rects197=1;
 for(unsigned k=0;k<n;k++){
  if(r[k].dx<0||r[k].dy<0||r[k].w<=0||r[k].h<=0){valid_rects197=0;break;}
  uint64_t x=((uint64_t)r[k].dx+r[k].w)*scale,y=((uint64_t)r[k].dy+r[k].h)*scale;
  if(x>xe197)xe197=x;if(y>ye197)ye197=y;
 }
 SceGxmValidRegion vr197;const SceGxmValidRegion *valid197=region197_exact(dst,valid_rects197?xe197:0,valid_rects197?ye197:0,&vr197);
 CHECK(sceGxmBeginScene(ctx,0,dst->rt,valid197,NULL,present127_target_sync(dst),&dst->cs,no_ds?&disabled_ds:&dst->ds));
 int fast146=copy_fast146&&copy_pipeline<COPY_CPU;
 const SceGxmTexture *pattern06=nout06_select(r,n,blend);
 sceGxmSetVertexProgram(ctx,pattern06?nout06_vp:fast146?affine_vp[0]:vp);sceGxmSetFragmentProgram(ctx,pattern06?nout06_fp:copy_pipeline==COPY_REFERENCE?copy_reference_fp:copy_fp[fast146][copy_pipeline/2]);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(dst);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 SceGxmTexture tex=src->texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));CHECK(sceGxmSetFragmentTexture(ctx,1,pattern06?pattern06:&white_texture));
 float u[6][4]={0};u[0][0]=1.f/src->gw;u[0][1]=1.f/src->gh;u[5][0]=blend->dither;u[5][2]=dst->gw;u[5][3]=dst->gh;
 for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)u[1+y][x]=blend->dither_m[y][x];
 void *buf;float viewport[]={dst->gw,dst->gh,1.f/src->gw,1.f/src->gh};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,pattern06?nout06_viewport:fast146?affine_viewport[0]:vuniform,0,4,viewport));
 if(fast146){float prep[]={1,1,1,0};CHECK(sceGxmSetUniformDataF(buf,pattern06?nout06_texprep:affine_texprep[0],0,4,prep));}
 if(!pattern06){CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));
 if(copy_pipeline==COPY_REFERENCE){
  float ref[19][4]={0};ref[0][0]=1;ref[0][1]=3;ref[0][2]=1;ref[3][0]=-1;
  ref[14][0]=ref[14][1]=1;ref[15][2]=dst->gw-1;ref[15][3]=dst->gh-1;ref[16][0]=ref[16][1]=1;
  ref[17][0]=1.f/src->gw;ref[17][1]=1.f/src->gh;ref[18][0]=ref[18][1]=ref[18][2]=1;ref[18][3]=65535;
  CHECK(sceGxmSetUniformDataF(buf,copy_reference_uniform,0,76,(float*)ref));
 }else CHECK(sceGxmSetUniformDataF(buf,copy_uniform[fast146][copy_pipeline/2],0,24,(float*)u));}
 if(pattern06)nout06_calls++;
 stream_upload(stream_used);CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream+(stream_used-n*6)*13));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,n*6));
 if(ordered)end_writer164(dst);
 else{
  CHECK(sceGxmEndScene(ctx,NULL,NULL));int fence_index145=target_fence_index145(dst);if(fence_index145>=0)sho_target_fence_invalidate145(&target_fences145[fence_index145]);if(copy_drain_on)direct_finish(__LINE__);else copy_undrained++;
 }
 submit_us+=sceKernelGetProcessTimeWide()-at;
}
static void copy_shader_draw(target *dst,target *src,const sho_copy_rect *r,unsigned n,const psp_blend_state *blend){
 copy_shader_submit179(dst,src,r,n,blend,0);
}
/* Conservative full-storage intervals include padding and every target alias.
   Texture reads still go through the existing import/export observation hooks.
   Do not commute a draw that can overwrite either pending image. */
static int copy148_target_overlap(target *a,target *b){
 if(a==b)return 1;
 if(!a||!b)return 1;
 if(a->addr==SG_SHADOW||b->addr==SG_SHADOW)return 0;
 const target_info *ai=&live_info[target_index(a)],*bi=&live_info[target_index(b)];
 if(!ai->stride||!bi->stride||ai->fmt<0||ai->fmt>3||bi->fmt<0||bi->fmt>3)return 1;
 uint64_t ae=(uint64_t)a->addr+(uint64_t)ai->stride*a->gh*(ai->fmt==3?4:2);
 uint64_t be=(uint64_t)b->addr+(uint64_t)bi->stride*b->gh*(bi->fmt==3?4:2);
 return (uint64_t)a->addr<be&&(uint64_t)b->addr<ae;
}
static void copy148_observe(target *observed,unsigned reason){
 if(!lazy148.phase)return;
 if(observed&&observed!=lazy148.dst&&!(lazy148.phase==1&&observed==lazy148.src))return;
 if(lazy148.phase==1){
  copy148_reasons[reason<C148_REASONS?reason:C148_OTHER]++;
  static unsigned traces;
  if(traces++<8)fprintf(stderr,"COPY148 MATERIALIZE reason=%u observed=%08X source=%08X destination=%08X frame=%llu\n",
   reason,observed?observed->addr:0,lazy148.src->addr,lazy148.dst->addr,(unsigned long long)frame_count);
 }
 copy148_flush(observed);
}
static void copy148_draw_dependency(target *t,unsigned reason){
 if(lazy148.phase!=1)return;
 if(copy148_target_overlap(t,lazy148.src)||copy148_target_overlap(t,lazy148.dst))copy148_observe(NULL,reason);
 else copy148_disjoint++;
}
static void copy148_flush_fn(target *observed){
 if(!lazy148.phase)return;
 if(observed&&observed!=lazy148.dst&&!(lazy148.phase==1&&observed==lazy148.src))return;
 /* Clear before ordinary calls: export/import hooks may recurse. */
 int phase=lazy148.phase;lazy148.phase=0;uint64_t at=sceKernelGetProcessTimeWide();
 if(phase==1){copy_shader_draw(lazy148.dst,lazy148.src,&lazy148.rect,1,&lazy148.blend);lazy148_fallback++;
  a169_flush_note(observed?observed->addr:0,lazy148.dst->addr,lazy148.src->addr,sceKernelGetProcessTimeWide()-at);}
 else{
  complete();probe167_before_write(lazy148.dst,4);present127_before_target_write(lazy148.dst);
  transfer_copy(lazy148.dst->pixels,target_pitch(lazy148.dst),lazy148.rect.dx*scale,lazy148.rect.dy*scale,lazy148.converted,1024,0,0,960,544);
  int i=target_fence_index145(lazy148.dst);if(i>=0)sho_target_fence_invalidate145(&target_fences145[i]);
  lazy148_restored++;
 }
 lazy148_us+=sceKernelGetProcessTimeWide()-at;
}
static void copy148_slot_reuse(uint32_t *pixels){
 if(copy150.valid&&present127_slots[copy150.slot].pixels==pixels)copy150.valid=0;
 if(lazy148.phase==2&&lazy148.converted==pixels)copy148_flush(NULL);
}
static void copy148_before_publish(void){
 /* HUD worker modifies display pixels. Preserve the pristine guest image
    before that mutation, not later when the slot is reused. */
 if(lazy148.phase==2)copy148_flush(NULL);
}
/* Same COPY146 conversion, directly into the acquired native display slot.
   The old destination stays a lazy image until an actual consumer needs it. */
static int copy148_present(target *t,unsigned x,unsigned y){
 if(lazy148.phase!=1||lazy148.dst!=t||x!=lazy148.rect.dx*scale||y!=lazy148.rect.dy*scale||!copy_fast146||copy_pipeline!=1)return 0;
 /* Translating by whole dither periods preserves the screen-space matrix. */
 if((lazy148.rect.dx&3)||(lazy148.rect.dy&3))return 0;
 static SceGxmRenderTarget *rt148;
 if(!rt148){SceGxmRenderTargetParams rp={0};rp.width=960;rp.height=544;rp.scenesPerFrame=1;
  rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;CHECK(sceGxmCreateRenderTarget(&rp,&rt148));}
 target output={0};output.rt=rt148;output.w=960;output.h=544;output.gw=480;output.gh=272;
 present127_claim();present127_slot *s=&present127_slots[present127_current];output.pixels=s->pixels;
 CHECK(sceGxmColorSurfaceInit(&output.cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,
  SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,960,544,1024,s->pixels));
 sho_copy_rect local=lazy148.rect;local.dx=local.dy=0;
 lazy148.phase=0;copy_shader_draw(&output,lazy148.src,&local,1,&lazy148.blend);
 /* The display worker uses a transfer notification. Publish it only after
    the shader has really completed; do not forge asynchronous GPU progress. */
 complete();present127_prepare(lazy148.src);
 __sync_synchronize();*s->copied.address=s->copied.value;__sync_synchronize();
 lazy148.phase=2;lazy148.converted=s->pixels;lazy148_fused++;present127_copy_calls++;
 return 1;
}
/* The completed conversion is immutable until this acquired slot is published.
   Preserve the game destination immediately, while only the copy is in flight.
   Later rendering may overwrite source, but not this owned display version. */
static void copy150_write(target *t,sho_rect r){
 if(!copy150.valid||!t||t->addr==SG_SHADOW)return;
 if(r.x0<0)r.x0=0;if(r.y0<0)r.y0=0;
 if(r.x1>(int)t->gw)r.x1=t->gw;if(r.y1>(int)t->gh)r.y1=t->gh;
 const target_info *a=&live_info[target_index(t)],*b=&live_info[target_index(copy150.dst)];
 if(sho_rects_overlap64(t->addr,a->stride,a->fmt==3?4:2,r,copy150.dst->addr,b->stride,b->fmt==3?4:2,copy150.rect)){
  copy150.valid=0;copy150_invalid_write++;
 }
}
static void copy150_access(uint32_t a,uint32_t bytes){
 if(!copy150.valid||!bytes)return;
 const target_info *i=&live_info[target_index(copy150.dst)];
 if(sho_rect_hits_range(copy150.dst->addr,i->stride,i->fmt==3?4:2,copy150.rect,a,bytes)){
  /* CPU observer does not distinguish reads from writes. Keep conservative. */
  copy150.valid=0;copy150_invalid_access++;
 }
}
static int copy150_present(target *t,unsigned x,unsigned y){
 if(!copy150.valid)return 0;
 if(copy150.slot!=present127_current||copy150.dst!=t||x!=(unsigned)copy150.rect.x0*scale||y!=(unsigned)copy150.rect.y0*scale){
  copy150.valid=0;copy150_mismatch++;return 0;
 }
 /* Capture current vertex lifetime fences too, not only those at early copy.
    Pixels themselves completed before source reuse. */
 if(copy150.gpu179){
  /* The early transfer owns this generation. Rearming it here would strand
     the display worker; collect later vertex users without changing it. */
  present127_capture_vertices();copy179_reused++;
 }else{
  present127_prepare(t);present127_slot *s=&present127_slots[present127_current];
  __sync_synchronize();*s->copied.address=s->copied.value;__sync_synchronize();
 }
 copy150.valid=0;copy150_reused++;return 1;
}
static int try_sprite_transfer(target *t,int primitive,const psp_vertex *v,int count){
 sho_copy_rect copies[64];
 unsigned n=sho_sprite_copy_plan_policy(primitive,v,count,&tex_state,&blend_state,ztest,legacy_fog,
    light_plan.mode||semantic_clear||suppress_texture,live_info[target_index(t)].fmt,t->gw,t->gh,sc,copies,64,1);
 static unsigned diagnostic;
 if(primitive==PSP_PRIM_SPRITES&&diagnostic++<6){
  fprintf(stderr,"COPY GUARD target=%08X source=%08X accepted=%u func=%d fmt=%d swizzle=%d depth=%d fog=%d light=%d blend=%d/%d/%d/%d fixed=%06X/%06X alpha_test=%d stencil=%d color_test=%d logic=%d dither=%d mask=%08X\n",
   t->addr,tex_state.addr,n,tex_state.func,tex_state.fmt,tex_state.swizzled,ztest,legacy_fog,light_plan.mode,
   blend_state.enable,blend_state.eq,blend_state.src,blend_state.dst,blend_state.fixa,blend_state.fixb,
   blend_state.alpha_test,blend_state.stencil_test,blend_state.colour_test,blend_state.logic_enable,blend_state.dither,blend_state.pixel_mask);
  if(count>=2)fprintf(stderr,"COPY INPUT xy=%d/%d..%d/%d uv=%.3f/%.3f..%.3f/%.3f screen=%d/%d\n",
   v[0].x/16,v[0].y/16,v[1].x/16,v[1].y/16,v[0].u,v[0].v,v[1].u,v[1].v,v[0].screen_space,v[1].screen_space);
 }
 if(!n)return 0;
 uint32_t address=canonical(tex_state.addr);if(!address||address==t->addr)return 0;
 if(address<PSP_VRAM_BASE||address>=PSP_VRAM_BASE+PSP_VRAM_SIZE)return 0;
 target *source=live_target_rows(address,tex_state.stride,tex_state.fmt,(unsigned)tex_state.h);
 if(source==t||source->gw<(unsigned)tex_state.w||source->gh<(unsigned)tex_state.h)return 0;
 const int ordered179=copy148_enabled&&present127_enabled&&end125_gate&&frame_count>30&&!origins_movie_active()&&copy_pipeline==1&&copy_fast146&&n==1&&   /* scale-agnostic: 1x diagnostics keep it (Claude c207) */
  (copies[0].dx==0||copies[0].dx==480)&&copies[0].dy==0&&copies[0].w==480&&copies[0].h==272;
 if(ordered179)end_scene();else complete();
 /* The source is imported before resolving destination aliases. Its actual
    sampled rows remain on the GPU unless another dirty owner really overlaps. */
 for(unsigned k=0;k<n;k++){
  sho_copy_rect *r=&copies[k];import_target_rows(source,r->sy,r->sy+r->h);
  import_target_rows(t,r->dy,r->dy+r->h);
 }
 unsigned saved147=copy_pipeline;
 if(copy_pipeline==COPY_POOL147)for(unsigned k=0;k<n;k++)if((uint64_t)((copies[k].w*scale+7)&~7)*(copies[k].h*scale)*4>COPY147_BYTES){copy_pipeline=1;break;}
 /* Capture either complete display crop before source reuse. Offscreen and
    partial copies retain their ordinary path. Preserve game storage now. */
 int captured150=0;
 if(ordered179){
  copy150.valid=0;copy148_observe(NULL,C148_REPLACE);
  /* Convert into the real game destination: no reverse restoration from
     a HUD-mutated display image. DMA waits on its actual fragment writer. */
  copy_shader_submit179(t,source,copies,1,&blend_state,1);
  present127_copy(t,(t->w+7)&~7,copies[0].dx*scale,0);
  captured150=1;copy150_captured++;copy179_calls++;
 }else if(copy148_enabled&&present127_enabled&&frame_count>30&&!origins_movie_active()&&copy_pipeline==1&&copy_fast146&&scale==2&&n==1&&
    (copies[0].dx==0||copies[0].dx==480)&&copies[0].dy==0&&copies[0].w==480&&copies[0].h==272){
  copy150.valid=0;
  copy148_observe(NULL,C148_REPLACE);
  lazy148.phase=1;lazy148.dst=t;lazy148.src=source;lazy148.rect=copies[0];
  lazy148.blend=blend_state;lazy148.converted=NULL;lazy148_deferred++;
  if(copy148_present(t,copies[0].dx*scale,copies[0].dy*scale)){
   copy148_flush(t);captured150=1;copy150_captured++;
  }
 }else copy_shader_draw(t,source,copies,n,&blend_state);
 copy_pipeline=saved147;
 for(unsigned k=0;k<n;k++){sho_copy_rect *r=&copies[k];mark_target_dirty(t,(sho_rect){r->dx,r->dy,r->dx+r->w,r->dy+r->h});}
 if(captured150){sho_copy_rect *r=copies;copy150.dst=t;copy150.rect=(sho_rect){r->dx,r->dy,r->dx+r->w,r->dy+r->h};copy150.slot=present127_current;copy150.gpu179=ordered179;copy150.valid=1;}
 copy_draw_count++;draw_count++;
 if(copy_draw_count<=6)fprintf(stderr,"COPY DRAW source=%08X target=%08X regions=%u pipeline=%u dither=%d quantize=565 no_RAM_roundtrip=%u\n",source->addr,t->addr,n,copy_pipeline,blend_state.dither,copy_pipeline!=COPY_CPU);
 return 1;
}
static void copy148_selftest(void){
 if(!present127_enabled||copy_pipeline!=1||!copy_fast146)return;
 if(!sho_selftests_on()){
  /* boot1 known answers (console fab47g/fab48): PRESENT193 GATE 1,
     NATIVE_OUTPUT06 FULL 1 and COST native 15.6 ms vs old 29.3 ms (kept on),
     COPY148 GATE 1. */
  present193_gate=1;present193_disjoint=present193_overlap=present193_unknown=0;
  lazy148_deferred=lazy148_fused=lazy148_restored=lazy148_fallback=lazy148_us=0;
  nout06_calls=nout06_fallback=0;copy148_enabled=1;
  fprintf(stderr,"COPY148 GATE errors=0 enabled=1 present193=1 native_output06=%u known_answer=1\n",sho_native_output06_gate);
  return;
 }
 const unsigned native_full06=sho_native_output06_gate;
 uint32_t *snapshot06=native_full06?malloc(960u*544u*4u):NULL;
 uint64_t timings06[2]={0,0};unsigned pairs06=0;
 if(native_full06&&!snapshot06){sho_native_output06_gate=0;copy148_selftest();return;}
 unsigned saved_blocks=nb;target source={0},reference={0};
 target_init(&source,0xBE148001,992,576,496,288);
 target_init(&reference,0xBE148002,2048,544,1024,272);
 uint32_t *pixels=source.pixels;
 for(unsigned y=0;y<576;y++)for(unsigned x=0;x<992;x++)
  pixels[y*992+x]=0xFF000000u|((x*19+y*7)&255)|(((x*11+y*23)&255)<<8)|(((x*13+y*17)&255)<<16);
 __sync_synchronize();unsigned errors=0,checked=0,region_errors193=0,region_checked193=0;
 present193_gate=1; /* provisional: this gate exercises the actual queued path */
 for(unsigned side=0;side<2;side++)for(unsigned dither=0;dither<2;dither++){
  sho_copy_rect r={.sx=7,.sy=9,.dx=side*480,.dy=0,.w=480,.h=272};psp_blend_state b={0};b.dither=dither;
  for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)b.dither_m[y][x]=(int)(y*4+x)-8;
  /* Compare ordered destination rendering with the existing fused renderer
     in the same hardware gate, including both crops and dither modes. */
  if(native_full06){
   /* Same physical target/source/rectangle/command path; alternate order.
      CPU image snapshots and comparisons stay outside the timing interval. */
   for(unsigned step06=0;step06<2;step06++){
    unsigned old06=((step06+side+dither)&1u)==0;nout06_force_old=old06;
    uint64_t calls06=nout06_calls,at06=sceKernelGetProcessTimeWide();
    copy_shader_submit179(&reference,&source,&r,1,&b,1);complete();
    timings06[old06?0:1]+=sceKernelGetProcessTimeWide()-at06;
    if(!old06&&nout06_calls==calls06)errors++;
    for(unsigned y=0;y<544;y++){
     const uint32_t *line06=(uint32_t*)reference.pixels+y*2048+r.dx*scale;
     if(!step06)memcpy(snapshot06+y*960,line06,960u*4u);
     else for(unsigned x=0;x<960;x++)errors+=snapshot06[y*960+x]!=line06[x];
    }
   }
   nout06_force_old=0;pairs06++;
  }else{nout06_force_old=1;copy_shader_submit179(&reference,&source,&r,1,&b,1);complete();nout06_force_old=0;}
  present127_slot *s=&present127_slots[present127_current];
  for(unsigned i=0;i<PRESENT127_PIXELS;i++)s->pixels[i]=0xA5A5A5A5u;
  lazy148.phase=1;lazy148.src=&source;lazy148.dst=&reference;lazy148.rect=r;lazy148.blend=b;
  if(!copy148_present(&reference,r.dx*scale,0))errors++;
  for(unsigned y=0;y<544;y++)for(unsigned x=0;x<1024;x++){
   uint32_t want=x<960?((uint32_t*)reference.pixels)[y*2048+r.dx*scale+x]:0xA5A5A5A5u;
   if(s->pixels[y*1024+x]!=want)errors++;checked++;
  }
  /* Preservation must precede HUD mutation, including slot notification
     completion and the pristine guest target readback. */
  memset(reference.pixels,0x5A,2048u*544u*4);__sync_synchronize();
  copy148_before_publish();
  for(unsigned y=0;y<544;y++)for(unsigned x=0;x<960;x++)
   if(((uint32_t*)reference.pixels)[y*2048+r.dx*scale+x]!=s->pixels[y*1024+x])errors++;
  if(*s->copied.address!=s->copied.value||lazy148.phase)errors++;
  s->source=NULL;
  /* The transfer reads one completed half while a fragment scene writes the
     other half. No intermediate completion; validate both physical crops. */
  copy_shader_submit179(&reference,&source,&r,1,&b,1);complete();
  present127_copy(&reference,2048,r.dx*scale,0);
  sho_copy_rect other=r;other.dx=(1-side)*480;
  copy_shader_submit179(&reference,&source,&other,1,&b,1);
  complete();
  for(unsigned y=0;y<544;y++)for(unsigned x=0;x<960;x++){
   uint32_t got=s->pixels[y*1024+x];
   if(got!=((uint32_t*)reference.pixels)[y*2048+r.dx*scale+x])region_errors193++;
   if(got!=((uint32_t*)reference.pixels)[y*2048+other.dx*scale+x])region_errors193++;
   region_checked193+=2;
  }
  s->source=NULL;
 }
 free(snapshot06);
 present193_gate=!errors&&!region_errors193;
 present193_disjoint=present193_overlap=present193_unknown=0;
 fprintf(stderr,"PRESENT193 GATE enabled=%u errors=%u compared=%u queued_opposite_crop=1 both_crops=1 dither=1\n",present193_gate,region_errors193,region_checked193);
 complete();CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(source.rt));CHECK(sceGxmDestroyRenderTarget(reference.rt));
 while(nb>saved_blocks){block *b=&blocks[--nb];CHECK(sceGxmUnmapMemory(b->base));CHECK(sceKernelFreeMemBlock(b->uid));gpu_bytes-=b->bytes;}
 stream_reset();lazy148_deferred=lazy148_fused=lazy148_restored=lazy148_fallback=lazy148_us=0;
 if(native_full06&&(errors||region_errors193)){
  sho_native_output06_gate=0;
  fprintf(stderr,"NATIVE_OUTPUT06 FULL enabled=0 errors=%u fallback=COPY146 rerun_baseline_ownership_gate=1\n",errors+region_errors193);
  copy148_selftest();return;
 }
 if(native_full06){
  unsigned faster06=pairs06==4&&timings06[0]&&timings06[1]*100<timings06[0]*95;
  sho_native_output06_gate=faster06;
  fprintf(stderr,"NATIVE_OUTPUT06 FULL enabled=%u errors=0 checked=%u both_crops=1 original_reference=1\n",sho_native_output06_gate,checked);
  fprintf(stderr,"NATIVE_OUTPUT06 COST old_us=%llu native_us=%llu pairs=%u enabled=%u same_target=1 alternating_order=1 CPU_wall_completion=1 hardware_GPU_timestamps=0 minimum_reduction_percent=5\n",(unsigned long long)timings06[0],(unsigned long long)timings06[1],pairs06,sho_native_output06_gate);
 }
 nout06_calls=nout06_fallback=0;
 copy148_enabled=!errors;
 fprintf(stderr,"COPY148 GATE errors=%u checked=%u enabled=%d actual_display_slot=1 padding=1 plain_dither=1 preserve_before_HUD=1 both_crops150=1 ordered_destination179=1 fallback=COPY146\n",errors,checked,copy148_enabled);
}
static void live_draw_body(int primitive,const psp_vertex *vertices,int count,sho_draw138_sample *sample){
 if(count<1)return;
 sho_draw138_stage(sample,D138_MIXED);
 if(mixed.active){copy148_draw_dependency(mixed.t,C148_DRAW);mixed_cpu_append(primitive,vertices,count);return;}
 sho_draw138_stage(sample,D138_TARGET);
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("draw without target",primitive);
 copy148_draw_dependency(t,C148_DRAW);
 /* Bounded row preparation covers the complete GE packet, including sprites,
    before its first triangle is queued. Padding rows stay lazily unimported. */
 sho_draw138_stage(sample,D138_BOUNDS);
 float low=t->gh,high=0;
 for(int k=0;k<count;k++){float y=vertices[k].precise?vertices[k].precise_y:vertices[k].y/16.f;if(y<low)low=y;if(y>high)high=y;}
 int y0=(int)floorf(low),y1=(int)ceilf(high);
 if(primitive==PSP_PRIM_POINTS||primitive==PSP_PRIM_LINES||primitive==PSP_PRIM_LINE_STRIP)y1++;
 if(y0<sc[1])y0=sc[1];if(y1>sc[3]+1)y1=sc[3]+1;
 if(y0<0)y0=0;if(y1>(int)t->gh)y1=t->gh;if(y1<y0)y1=y0;
 draw_y0=y0;draw_y1=y1;
 sample_y0=sample_y1=0;
 /* Integer, positive affine sprite sampling needs only the addressed rows.
    General/projective/wrapped/mipped sampling keeps the conservative path. */
 if(primitive==PSP_PRIM_SPRITES&&!tex_state.max_level&&tex_state.mag_filter==0){
  float lo=tex_state.h,hi=0;int bounded=1;
  for(int k=0;k<count;k++){
   float v=vertices[k].v;
   if(!vertices[k].screen_space||!isfinite(v)||v<0||v>tex_state.h||v!=floorf(v)){bounded=0;break;}
   if(v<lo)lo=v;if(v>hi)hi=v;
  }
  if(bounded&&hi>lo){sample_y0=lo;sample_y1=hi;}
 }
 sample_hull.known=0;if(!tex_state.max_level&&!tex_state.swizzled)sample_hull=sho_uv_hull_of(vertices,count);
 self130.ok=self130.used=0;
 if(tex_state.addr&&t->addr!=SG_SHADOW&&canonical(tex_state.addr)==t->addr&&!tex_state.swizzled&&!tex_state.max_level&&!suppress_texture&&!semantic_clear){
  /* Affine screen-space UVs inside the target; written box from positions. */
  float ul=1e30f,uh=-1e30f,vl=1e30f,vh=-1e30f,xl=1e30f,xh=-1e30f;int fine=1;
  for(int k=0;k<count&&fine;k++){
   const float u=vertices[k].u,v=vertices[k].v,x=vertices[k].precise?vertices[k].precise_x:vertices[k].x/16.f;
   if(!vertices[k].screen_space||vertices[k].tex_q!=1.f||!isfinite(u)||!isfinite(v)||!isfinite(x)){fine=0;break;}
   if(u<ul)ul=u;if(u>uh)uh=u;if(v<vl)vl=v;if(v>vh)vh=v;if(x<xl)xl=x;if(x>xh)xh=x;
  }
  const float m=tex_state.mag_filter||tex_state.min_filter?1.f:0.f;   /* a filtered tap reaches one texel out */
  /* Claude 140: clamp addressing (wrap 1) clips a tap below 0 to 0. */
  if(tex_state.wrap_s==1&&ul>=0&&ul-m<0)ul=m;
  if(tex_state.wrap_t==1&&vl>=0&&vl-m<0)vl=m;
  if(fine&&ul-m>=0&&vl-m>=0&&uh+m<=t->gw&&vh+m<=t->gh){
   int wx0=(int)floorf(xl),wx1=(int)ceilf(xh);if(wx0<sc[0])wx0=sc[0];if(wx1>sc[2]+1)wx1=sc[2]+1;
   if(primitive==PSP_PRIM_POINTS||primitive==PSP_PRIM_LINES||primitive==PSP_PRIM_LINE_STRIP)wx1++;
   const int sx0=(int)floorf(ul-m),sx1=(int)ceilf(uh+m),sy0=(int)floorf(vl-m),sy1=(int)ceilf(vh+m);
   const int apart=wx1<=sx0||sx1<=wx0||(int)draw_y1<=sy0||sy1<=(int)draw_y0;
   if(apart){self130.ok=1;self130.sy0=(unsigned)sy0;self130.sy1=(unsigned)sy1;if(self130.sy1>t->gh)self130.sy1=t->gh;}
  }
 }
#if SHO_ALIAS115_TRACE
 if(sho_at_state==1){float xl=t->gw,xh=0;for(int k=0;k<count;k++){float x=vertices[k].precise?vertices[k].precise_x:vertices[k].x/16.f;if(x<xl)xl=x;if(x>xh)xh=x;}
  sho_at(AT_DRAW,0,t->addr,(int)draw_y0,(int)draw_y1,(int)floorf(xl),(int)ceilf(xh),(uint32_t)primitive,(uint32_t)count,sho_at_state_flags(),(uint32_t)sc[0]|(uint32_t)sc[2]<<16);
  /* Claude 130 STATE: a=blend enable|src<<4|dst<<8|eq<<12|clear<<16|tex func<<20|alpha test<<24|write colour<<25|write alpha<<26|colour test<<27|logic<<28|tex on<<29,
     b=fixa c=fixb d=first vertex rgba, y=last vertex rgba (lo,hi 16), x=pixel mask (lo,hi 16). */
  if(count>0){const uint32_t lr=vertices[count-1].rgba,pm=blend_state.pixel_mask;
   sho_at(AT_STATE,0,t->addr,(int)(int16_t)(lr&0xFFFF),(int)(int16_t)(lr>>16),(int)(int16_t)(pm&0xFFFF),(int)(int16_t)(pm>>16),
     (uint32_t)(blend_state.enable&1)|(uint32_t)(blend_state.src&15)<<4|(uint32_t)(blend_state.dst&15)<<8|(uint32_t)(blend_state.eq&15)<<12|(uint32_t)(semantic_clear&1)<<16|(uint32_t)(tex_state.func&15)<<20|
     (uint32_t)(blend_state.alpha_test&1)<<24|(uint32_t)(blend_state.write_colour&1)<<25|(uint32_t)(blend_state.write_alpha&1)<<26|(uint32_t)(blend_state.colour_test&1)<<27|(uint32_t)(blend_state.logic_enable&1)<<28|(uint32_t)(tex_state.addr!=0)<<29,
     blend_state.fixa,blend_state.fixb,vertices[0].rgba);}}
 if(sho_at_state==1){float ul=1e30f,uh=-1e30f,vl=1e30f,vh=-1e30f;uint32_t fl=0;for(int k=0;k<count;k++){const float u=vertices[k].u,v=vertices[k].v;if(vertices[k].tex_q!=1.f)fl|=1;if(!isfinite(u)||!isfinite(v)){fl|=2;continue;}if(!vertices[k].screen_space)fl|=4;if(u<ul)ul=u;if(u>uh)uh=u;if(v<vl)vl=v;if(v>vh)vh=v;}
  if(ul>uh)ul=uh=vl=vh=0;if(ul<-30000.f||vl<-30000.f||uh>30000.f||vh>30000.f){fl|=8;ul=fmaxf(ul,-30000.f);vl=fmaxf(vl,-30000.f);uh=fminf(uh,30000.f);vh=fminf(vh,30000.f);}sho_at(AT_UV,0,t->addr,(int)floorf(vl),(int)ceilf(vh),(int)floorf(ul),(int)ceilf(uh),fl,(uint32_t)tex_state.w|(uint32_t)tex_state.h<<16,tex_state.addr,0);}
#endif
 sho_at_prim=primitive;
 sho_draw138_stage(sample,D138_COPY);
 if(try_sprite_transfer(t,primitive,vertices,count)){sho_at_prim=-1;return;}
 sho_draw138_stage(sample,D138_STATE);
 live_emission e={t,current_state(t)};e.state.n=0;
 sho_draw138_stage(sample,D138_BATCH);
 if(batch_count&&memcmp(&batch_state,&e.state,sizeof e.state))flush_batch();
 if(batch_count&&batch_bound_src){
  unsigned r0=0,r1=0;const target *bs=batch_bound_src;
  if(sample_y1){r0=sample_y0;r1=sample_y1;}else if(!sho_texfoot_rows(sample_hull,bs->gh,!tex_state.wrap_t,&r0,&r1))r1=0;
  if(!r1||r0<batch_bound_r0||r1>batch_bound_r1){flush_batch();texfoot_flushes++;}
 }
 /* A following packet can keep the same state but touch previously untouched
    rows. Prepare those before appending to a batch, not only its first triangle. */
 sho_draw138_stage(sample,D138_IMPORT);
 if(t->addr!=SG_SHADOW)import_target_rows(t,draw_y0,draw_y1);
 static unsigned diagnostics;
 if(diagnostics++<8)fprintf(stderr,"GXM LIVE PRIM primitive=%d count=%d target=%08X texture=%08X\n",primitive,count,t->addr,tex_state.addr);
 sho_draw138_stage(sample,D138_EXPAND);
 if(primitive==PSP_PRIM_SPRITES){
  for(int i=0;i+1<count;i+=2)emit_quad139(vertices+i,vertices+i+1,0,&e);
 }else if(primitive==PSP_PRIM_POINTS){
  for(int i=0;i<count;i++)emit_quad139(vertices+i,NULL,1,&e);
 }else if(primitive==PSP_PRIM_LINES||primitive==PSP_PRIM_LINE_STRIP){
  int x0=sc[0]>0?sc[0]:0,y0=sc[1]>0?sc[1]:0;
  int x1=sc[2]<(int)t->gw?sc[2]:(int)t->gw-1,y1=sc[3]<(int)t->gh?sc[3]:(int)t->gh-1;
  for(int i=0;i+1<count;i+=primitive==PSP_PRIM_LINES?2:1){
   psp_vertex a=vertices[i];if(blend_state.shade_flat)a.rgba=vertices[i+1].rgba;
   psp_render_walk_line(&a,vertices+i+1,x0,y0,x1,y1,emit_line_pixel,&e);
  }
 }else if(!sho_expand_primitives(primitive,vertices,count,emit_triangle,&e)){
  fprintf(stderr,"GXM INVALID primitive=%d count=%d pc=%08X\n",primitive,count,render161_watch_pc());
  game_fatal("invalid GE primitive",primitive);
 }
 sho_draw138_stage(sample,D138_TAIL);
 if(self130.used){flush_batch();end_scene();}   /* Claude 130: nothing later shares this scene */
 self130.ok=self130.used=0;
 sho_at_prim=-1;
}
static void live_draw(int primitive,const psp_vertex *vertices,int count){
 WALL44_SCOPE(W44_BACKEND,0);
 const uint32_t prof_prev=sho_prof_ge;sho_prof_ge=17u; /* 00.29: Vita backend draw */
 uint64_t at=sceKernelGetProcessTimeWide();sho_draw138_sample sample=sho_draw138_begin(at,primitive,count);
 sho_draw154_binding binding __attribute__((cleanup(sho_draw154_unbind)))={sho_draw154_active};sho_draw154_active=&sample;
 if(frame_record_state==1)frame_record_draw(primitive,vertices,count);
 live_draw_body(primitive,vertices,count,&sample);sho_draw138_end(&sample);
 live_draw_us+=sceKernelGetProcessTimeWide()-at;live_draw_calls++;
 sho_prof_ge=prof_prev;
 if(count>0)live_draw_vertices+=count;
}
static void state_target(uint32_t a,uint32_t s,int f){if(!render155_consumer)sho_prim161_front_drain();if(a!=fb_addr||s!=fb_stride||f!=fb_fmt)render156_front_flush();fb_addr=a;fb_stride=s;fb_fmt=f;gpu_allocation_fbp=a;}
static void state_scissor(int a,int b,int c,int d){if(!render155_consumer)sho_prim161_front_drain();int n[]={a,b,c,d};if(memcmp(sc,n,sizeof sc))render156_front_flush();memcpy(sc,n,sizeof sc);}
static void state_texture(const psp_tex_state *t){if(memcmp(&tex_state,t,sizeof *t))render156_front_flush();tex_state=*t;}
static void state_clut(uint32_t a,int f,int s,int m,int b){psp_clut_state n={a,f,s,m,b};if(memcmp(&clut_state,&n,sizeof n))render156_front_flush();clut_state=n;}
static void state_depth(int e,int f,int w){if(e!=ztest||f!=zfunc||w!=zwrite)render156_front_flush();ztest=e;zfunc=f;zwrite=w;}
static void state_depth_buffer(uint32_t a,uint32_t s){
 gpu_allocation_zbp=a;
 a=PSP_VRAM_BASE|(a&0x001ffffeu);if(!s)s=512;
 if(a!=depth_address||s!=depth_stride){if(!mixed.flushing)mixed_flush();render156_front_flush();}
 depth_address=a;depth_stride=s;
}
static void state_blend(const psp_blend_state *b){if(memcmp(&blend_state,b,sizeof *b))render156_front_flush();blend_state=*b;}
static void state_fog(int e,uint32_t c){if(e!=legacy_fog||c!=fog_color)render156_front_flush();legacy_fog=e;fog_color=c;}
static void render156_transition(uint32_t address){
 if(active_target&&active_target->addr!=address){
  render155_finish(__LINE__);if(render155_pending)render155_stats.transitions++;
 }
}
static int semantic(uint32_t a,uint32_t s,int f,uint32_t vt,uint32_t va,uint32_t n,uint32_t tx,int tf,int clear,const psp_xform_state *xs){
 (void)va;render156_front_flush();semantic_clear=clear;suppress_texture=0;int action=0;
 /* 260 (diagnostic): close the main-target scene around the outdoor
  * flashlight passes so GPU205 times them apart: the stencil volume (untextured
  * 84/96/108-vertex mesh), the projected cookie run, and what follows. */
 /* 261 (experiment, visual change): drop the exposure chain -- the strip that
  * samples the main image into 04020000/04040000, and the reverse-subtract
  * draws that read the result back (04020780/04040780). A/B for its cost. */
 if(skip261_on&&!clear){
  if((a==0x04020000u||a==0x04040000u)&&s==1024&&f==0&&tx==0x0404C000u){skip261_count++;return 1;}
  if(tx==0x04020780u||tx==0x04040780u){skip261_count++;return 1;}
 }
 if(split260_on&&a==0x0404C000u&&f==3&&s==512&&!clear&&!(vt&0x800000)){
  const int cookie=tx==0x0953CCB0u&&xs->tex_map_mode==1;
  const int volume=!tx&&(n==84||n==96||n==108);
  const int kind=cookie?2:volume?1:0;
  if(kind!=split260_prev){
   if(kind==1)end_scene_site(26001);else if(kind==2)end_scene_site(26002);else end_scene_site(26003);
   split260_prev=kind;
  }
 }
 int route=n293.frame?light293_step(a,s,f,vt,clear,xs,&action):sho_light_step(&light_plan,a,s,f,vt,tx,tf,clear,xs,&action);
 /* push_pixel_state follows semantic_prim, so flat-shading is checked in
    model_ok after the current PRIM's blend state has actually arrived. */
 model_reason=sho_model_state_reason(xs,0,clear,light_plan.mode);model_eligible=model_reason==SHO_MODEL_ACCEPT;model_prim_vertices=n;
 if(action==SHO_LIGHT_CLEAR){
  target *shadow=get_target(SG_SHADOW);const unsigned size254=light_plan.shadow_size?light_plan.shadow_size:256;
  /* 254: with the clear routed into SG_SHADOW (gpu_clear) the GPU overwrites
   * every texel in order; the full finish plus CPU memset was 24 ms per
   * flashlight frame. Only a new surface or a map size change keeps it. */
  if(light_plan.gpu_clear&&shadow&&shadow->gw==size254){light254_gpu_clears++;}
  else {
  light254_cpu_clears++;complete();
  if(!shadow){if(nt==MAX_TARGET)game_fatal("shadow cache full",nt);target_init(&targets[nt],SG_SHADOW,256,256,256,256);shadow=&targets[nt++];}
  /* Reverse depth: untouched shadow texels represent zero, matching PC. */
  memset(shadow->pixels,0,256*256*4);memset(shadow->r16,0,256*256*2);memset(shadow->depth,0,shadow->ds_bytes*4);memset(shadow->stencil,0,shadow->ds_bytes);shadow->begun=0;
  /* 253: the host map stays 256x256; the guest square follows the light
   * viewport (128 for scale 64), so its [-1,1] light NDC fills the texture
   * the beam samples with p.xy*0.5+0.5. */
  shadow->gw=shadow->gh=size254;
  }
 }
 /* Publish the previous target before GE decodes/transforms this PRIM.
    No renderer stream writes may occur until live_draw/model joins. */
 render156_transition(light_plan.mode==1?SG_SHADOW:canonical(a));
 if(route==2)suppress_texture=1;
 return route;
}
/* 254: the GE front runs ahead of the worker that steps light_plan, so it
 * decides from fields that stay valid across frames: the aux target and map
 * size of the last recognised flashlight frame. A dropped transfer only feeds
 * the passes the planner skips (P234: no CPU reader of either RAM span). */
int sho_light_skip254(uint32_t src,uint32_t w,uint32_t h,uint32_t bpp){
 const sho_light_plan *p=&light_plan;
 if(!light254_front_skip||!p->enabled||!p->forward||!p->frames||!p->confirmed||!p->last_aux||src!=p->last_aux||bpp!=4||w*4!=p->shadow_size||h!=p->shadow_size)return 0;
 light254_front_skips++;return 1;
}
static int semantic_dma(uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t bpp){render155_join();(void)dst;return sho_light_transfer(&light_plan,src,w,h,bpp);}
static int backend_init(int w,int h){(void)w;(void)h;return 0;}
static void noop(void){}
static void render155_finish(int site){
 if(render161_consumer){mixed_flush();flush_batch();end_scene_site(site);return;}
 if(!render155_consumer)sho_prim161_front_drain();
 /* Producer owns a separate packet/CPU vertex bank. Only publishing the next
    group or an actual shared-resource operation needs the previous worker. */
 if(!render155_consumer&&render155_pending&&!mixed.count&&!batch_count&&!packet_count){
  render155_stats.coalesced++;return;
 }
 /* Lazy copy and alias tracing remain serial: their callbacks can resolve
    guest RAM or mutate shared trace state during submission. */
 if(!render155_started||lazy148.phase||sho_at_state==1){render155_stats.fallback++;end_scene_site(site);return;}
 mixed_flush();flush_batch();
 if(!packet_count){
  if(render155_pending){render155_stats.coalesced++;return;}
  render155_stats.empty++;end_scene_site(site);return;
 }
 if(mixed.count||mixed.flushing||batch_count||lazy148.phase)game_fatal("render155 unresolved lease",packet_count);
 render155_publish(site,packet_count,0);
}
static void backend_finish(void){render155_finish(__LINE__);}
static void mixed_memory_barrier(uint32_t a,uint32_t bytes){
 /* Also called by the direct guest VRAM access observer. Deferred scratch
    is not dirty yet: publish it before testing dirty ranges in access_memory. */
 if(bytes&&mixed.active&&!mixed.flushing&&mixed.t->addr!=SG_SHADOW){
  uint64_t start=canonical(a),end=start+bytes,lo=mixed.t->addr,hi=lo+(uint64_t)fb_stride*mixed.t->gh*(fb_fmt==3?4:2);
  if(start<hi&&end>lo&&(mixed.count||mixed.prepared)){mixed_flush();mixed.prepared=0;mixed_barriers++;}
 }
}
static void backend_sync(uint32_t a,uint32_t bytes){render155_join();
 flush_batch();access_memory(a,bytes);
}
/* 00.71: before a GE block transfer, drop (instead of reading back) a
   target's GPU-only pixels that the transfer is about to overwrite entirely
   (xfer_discard71.h). The transfer itself still runs on the GE's coherent RAM
   path (return 0): its sync of the destination then finds nothing dirty, and
   the overwritten rows are re-imported from RAM when next drawn. A target is
   left alone (old readback) when the source touches its dirty rectangle or
   any dirty byte is not covered. Movies copy each decoded frame into VRAM
   this way: one full-frame readback per frame before 00.71. */
static uint64_t xfer71_calls,xfer71_discards,xfer71_kept,xfer71_rows;
static int copy_discard71(const psp_block_transfer *c){render155_join();
 if(gpu_ram_copy_try(c)){xfer71_calls++;return 1;}
 if(frame_record_state==1)fprintf(stderr,"VITAXFER src=%08X ss=%u sx=%u sy=%u dst=%08X ds=%u dx=%u dy=%u w=%u h=%u bpp=%u\n",c->src,c->src_stride,c->src_x,c->src_y,c->dst,c->dst_stride,c->dst_x,c->dst_y,c->width,c->height,c->bpp);
 xfer71_calls++;
 if(!c->width||!c->height||!c->dst_stride||!c->src_stride)return 0;
 const uint32_t bpp=c->bpp;
 const uint32_t dst=canonical(c->dst+(c->dst_y*c->dst_stride+c->dst_x)*bpp),dbytes=((c->height-1)*c->dst_stride+c->width)*bpp;
 const uint32_t src=canonical(c->src+(c->src_y*c->src_stride+c->src_x)*bpp),sbytes=((c->height-1)*c->src_stride+c->width)*bpp;
 flush_batch();mixed_memory_barrier(dst,dbytes);
 unsigned hit[MAX_TARGET],n=0;
 for(unsigned i=0;i<nt;i++){target *t=&targets[i];target_info *info=&live_info[i];if(t->addr==SG_SHADOW||!info->dirty)continue;
  const unsigned tb=info->fmt==3?4:2;
  if(!sho_rect_hits_range(t->addr,info->stride,tb,dirty_rect(info),dst,dbytes))continue;
  if(sho_rect_hits_range(t->addr,info->stride,tb,dirty_rect(info),src,sbytes)||
     !sho_xfer_covers71(t->addr,info->stride*tb,info->y0,info->y1,(uint32_t)info->x0*tb,(uint32_t)info->x1*tb,dst,c->dst_stride*bpp,c->width*bpp,c->height)){xfer71_kept++;return 0;}
  hit[n++]=i;
 }
 for(unsigned k=0;k<n;k++){target_info *info=&live_info[hit[k]];
  for(int y=info->y0;y<info->y1;y++)row_valid[hit[k]][y]=0;
  xfer71_rows+=(uint64_t)(info->y1-info->y0);info->dirty=0;xfer71_discards++;
 }
 if(n)gpu_coherence_serial++;
 return 0;
}
static _Thread_local wall44_scope list_wall44;
static void begin_list(void){render155_join();if(!render155_consumer)sho_prim161_front_drain();list_wall44=render155_consumer?(wall44_scope){0}:wall44_enter(W44_GE,0);sho_prof_ge=SHO_PROF_GE_LIST;ge_list_clock_at=thread_run_clock();ge_list_at=sceKernelGetProcessTimeWide();game_watch_note(SHO_W_GE_BEGIN,0,render161_watch_pc());}
static void end_list(void){game_watch_note(SHO_W_GE_END,0,render161_watch_pc());render155_finish(__LINE__);ge_list_us+=sceKernelGetProcessTimeWide()-ge_list_at;uint64_t c=thread_run_clock();if(c>=ge_list_clock_at)ge_list_clocks+=c-ge_list_clock_at;ge_list_calls++;sho_prof_ge=0;wall44_leave(&list_wall44);}
static const psp_render_backend backend={.name="vita-gxm-live",.init=backend_init,.shutdown=noop,
 .set_target=state_target,.set_scissor=state_scissor,.set_texture=state_texture,.set_clut=state_clut,
 .set_depth=state_depth,.set_blend=state_blend,.set_fog=state_fog,.draw=live_draw,.finish=backend_finish,.present=noop,
 .set_depth_buffer=state_depth_buffer,
 .sync_memory=backend_sync,.begin_list=begin_list,.end_list=end_list,.semantic_prim=semantic,.semantic_transfer=semantic_dma,
 .model_ok=live_model_ok,.draw_model=live_draw_model,.copy_memory=copy_discard71};
#include "region197.inc"
#include "fog191.inc"
#include "target_retire200.inc"
#include "core_idle_report.inc"   /* Claude 205: per-core idle clocks */   /* Claude 200: protected targets for retirement */
#include "region197_gate.inc"
#include "render_prim161.inc"
#ifdef SHO_PROBE_AGE3
_Static_assert(PROBE187_SLOTS==3,"Claude 243: slot 2 uses region words 200/201, outside the FOG191 reservation");
#else
_Static_assert(PROBE187_SLOTS==2,"FOG191 notification reservation assumes two probe slots");
#endif
/* Claude 213: set on CPU0 while the debug overlay is recorded for an
   asynchronous present; the render worker replays it (its own HUD text is
   drawn with this unset: thread local). */
static _Thread_local sho_prim161_present *overlay213_rec;
static int overlay213_add(int x,int y,int w,int h,const char *s){
 if(!overlay213_rec)return 0;sho_prim161_present *p=overlay213_rec;
 if(p->overlay_ops<SHO_OVERLAY213_OPS){sho_overlay213_op *o=&p->overlay[p->overlay_ops];
  o->x=(int16_t)x;o->y=(int16_t)y;o->w=(int16_t)w;o->h=(int16_t)h;
  if(s){size_t n=strlen(s);if(n>=sizeof o->text)n=sizeof o->text-1;memcpy(o->text,s,n);o->text[n]=0;}else o->text[0]=0;}
 p->overlay_ops++;return 1;                 /* past the end: present falls back to the synchronous path */
}
static uint64_t overlay213_fallbacks;
void game_text(int x,int y,const char *s){if(overlay213_add(x,y,-1,0,s))return;overlay142_rows(y,y+10);text(x,y,s);}   /* glyph rows y..y+9 */
void game_panel(int x,int y,int w,int h);
static void overlay213_replay(const sho_prim161_present *p){
 for(uint32_t k=0;k<p->overlay_ops&&k<SHO_OVERLAY213_OPS;k++){const sho_overlay213_op *o=&p->overlay[k];
  if(o->w<0)game_text(o->x,o->y,o->text);else game_panel(o->x,o->y,o->w,o->h);}
}
void game_panel(int x,int y,int w,int h){if(overlay213_add(x,y,w,h,NULL))return;overlay142_rows(y,y+h);for(int yy=y;yy<y+h&&yy<544;yy++)for(int xx=x;xx<x+w&&xx<960;xx++)display_mem[yy*1024+xx]=0xE01B1B1B;}
void game_status(const char *message){loading_status(message);}
/* 00.79: finish all GPU work before a native movie takes the display. */
void game_renderer_idle(void){render155_join();sho_prim161_front_drain();complete();present127_idle();}
/* 00.81: the FPS bar on a native movie frame (pitch 1024, 960x544). */
void game_hud_overlay(uint32_t *buffer,unsigned fps,unsigned frame_ms){
 uint32_t *saved=display_mem;display_mem=buffer;
 char line[100];snprintf(line,sizeof line,"FPS %02u FRAME MS %03u MOVIE NATIVE",fps,frame_ms);game_panel(0,0,960,25);text(12,7,line);
 display_mem=saved;
}
static unsigned renderer_draw_selftest(void){
 if(!sho_selftests_on()){
  /* boot1 known answers (console fab47g/fab48): PRESENT127 TRANSFER GATE 1,
     GXM NOTIFY125 GATE 1, draw and shared depth errors 0. The region is the
     driver's notification memory; leave it as the probe scene left it (its
     two words 1, sequence 1). */
  end125_region=sceGxmGetNotificationRegion();
  if(end125_region){for(unsigned i=0;i<2*END125_SLOTS;i++)end125_region[i]=0;end125_region[0]=end125_region[1]=1;end125_region[2*END125_SLOTS]=1;}
  end125_gate=present127_gate=end125_region!=NULL;end125_sequence=1;
  fprintf(stderr,"PRESENT127 TRANSFER GATE enabled=%u known_answer=1\nGXM NOTIFY125 GATE enabled=%u slots=%u known_answer=1\n",present127_gate,end125_gate,END125_SLOTS);
  return 0;
 }
 /* Small offscreen proof of the frozen vertex/fragment ABI. All three guest
    depth endpoints are exercised; no game pixels or guest RAM are modified. */
 unsigned saved_blocks=nb;target probe;target_init(&probe,0,32,32,32,32);
 sg_draw d={0};d.target=0;d.w=d.h=d.guest_w=d.guest_h=32;d.n=18;
 d.write_colour=d.write_alpha=1;d.atest=-1;d.tex_func=5;d.scissor[2]=d.scissor[3]=31;
 unsigned normal=8+5*8+SHO_CLIP;
 sho_material_state material=sho_material_select(&d,NULL,normal,0);
 unsigned key=sho_material_intern(material_cache,&material_count,material);
 if(key==UINT_MAX)game_fatal("probe material",key);
 SceGxmFragmentProgram *fp=program_for(&d,key);
 const uint32_t colors[]={0xFF0000FFu,0xFF00FF00u,0xFFFF0000u};
 const float z[]={0,.5f,1};
 unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<3;k++)for(unsigned j=0;j<6;j++){
  float *v=stream+(k*6+j)*13;memset(v,0,52);
  unsigned corner=order[j];v[0]=2+k*10+((corner==1||corner==2)?6:0);v[1]=2+(corner>=2?8:0);v[2]=z[k];
  v[3+k]=1;v[6]=1;v[9]=v[10]=v[11]=1;
 }
 SceGxmSyncObject *probe_sync127;CHECK(sceGxmSyncObjectCreate(&probe_sync127));
 uint32_t *probe_copy127=alloc_gpu(4096,0,0,NULL);
 CHECK(sceGxmBeginScene(ctx,0,probe.rt,NULL,NULL,probe_sync127,&probe.cs,&probe.ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(&probe);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 CHECK(sceGxmSetFragmentTexture(ctx,0,&white_texture));CHECK(sceGxmSetFragmentTexture(ctx,1,&white_texture));
 void *buf;float viewport[]={32,32,0,0};float u[19][4]={0};u[15][2]=u[15][3]=31;
 u[18][0]=u[18][1]=u[18][2]=1;u[18][3]=65535;
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,funiform[key],0,76,(float*)u));
 stream_upload(18);CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,18));
 end125_region=sceGxmGetNotificationRegion();
 if(end125_region)for(unsigned i=0;i<2*END125_SLOTS;i++)end125_region[i]=0;
 SceGxmNotification probe_v={end125_region,1},probe_f={end125_region?end125_region+1:NULL,1};
 CHECK(sceGxmEndScene(ctx,end125_region?&probe_v:NULL,end125_region?&probe_f:NULL));
 if(end125_region){
  volatile unsigned *word=end125_region+2*END125_SLOTS;*word=0;
  SceGxmNotification note={word,1};
  int rc=sceGxmTransferCopy(32,32,0,0,SCE_GXM_TRANSFER_COLORKEY_NONE,
   SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,probe.pixels,0,0,128,
   SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,probe_copy127,0,0,128,
   probe_sync127,SCE_GXM_TRANSFER_FRAGMENT_SYNC,&note);
  if(rc>=0){CHECK(sceGxmNotificationWait(&note));present127_gate=*word==1;
   for(unsigned k=0;k<3;k++)present127_gate&=probe_copy127[6*32+5+k*10]==colors[k];}
  fprintf(stderr,"PRESENT127 TRANSFER GATE enabled=%u rc=%08X real_draw=1 checked_before_Finish=1\n",present127_gate,(unsigned)rc);
 }
 direct_finish(__LINE__);CHECK(sceGxmTransferFinish());CHECK(sceGxmSyncObjectDestroy(probe_sync127));
 end125_gate=end125_region&&end125_region[0]==1&&end125_region[1]==1;end125_sequence=1;
 fprintf(stderr,"GXM NOTIFY125 GATE enabled=%u vertex=%u fragment=%u slots=%u existing_draw_selftest=1 extra_Finish=0\n",end125_gate,end125_region?end125_region[0]:0,end125_region?end125_region[1]:0,END125_SLOTS);
 unsigned errors=0;uint32_t got[3];
 for(unsigned k=0;k<3;k++){memcpy(&got[k],(uint32_t*)probe.pixels+6*32+5+k*10,4);if(got[k]!=colors[k])errors++;}
 /* Exercise the actual shared storage, including growth and a narrower
    colour framebuffer revisiting its original ZBP after that growth. */
 unsigned saved_nt=nt;if(nt+2>MAX_TARGET)game_fatal("shared depth gate slots",nt);
 target *depth_source=&targets[nt++],*depth_reader=&targets[nt++];
 target_init(depth_source,0,32,32,32,32);target_init(depth_reader,0,64,32,64,32);
 memset(depth_source->stencil,0x35,depth_source->ds_bytes);memset(depth_reader->stencil,0x53,depth_reader->ds_bytes);
 shared_depth_surface *gate_depth=NULL;unsigned shared_errors=0;
 for(unsigned pass=0;pass<3;pass++){
  target *colour=pass==1?depth_reader:depth_source;
  gate_depth=shared_depth_acquire(colour,0x041c0000,512);
  if(!gate_depth)game_fatal("shared depth gate acquire",pass);
  if(pass==2)memset(depth_source->pixels,0,32*32*4);
  SceGxmDepthStencilSurface *attachment=shared_depth_attachment(colour,gate_depth);
  sceGxmDepthStencilSurfaceSetForceStoreMode(attachment,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
  sceGxmDepthStencilSurfaceSetForceLoadMode(attachment,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
  CHECK(sceGxmBeginScene(ctx,0,colour->rt,NULL,NULL,NULL,&colour->cs,attachment));
  sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);set_target_viewport(colour);
  sceGxmSetFrontDepthFunc(ctx,pass?SCE_GXM_DEPTH_FUNC_EQUAL:SCE_GXM_DEPTH_FUNC_ALWAYS);
  sceGxmSetBackDepthFunc(ctx,pass?SCE_GXM_DEPTH_FUNC_EQUAL:SCE_GXM_DEPTH_FUNC_ALWAYS);
  sceGxmSetFrontDepthWriteEnable(ctx,pass?SCE_GXM_DEPTH_WRITE_DISABLED:SCE_GXM_DEPTH_WRITE_ENABLED);
  sceGxmSetBackDepthWriteEnable(ctx,pass?SCE_GXM_DEPTH_WRITE_DISABLED:SCE_GXM_DEPTH_WRITE_ENABLED);
  sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
  sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
  sceGxmSetFrontStencilRef(ctx,pass==1?0x53:0x35);sceGxmSetBackStencilRef(ctx,pass==1?0x53:0x35);
  float depth_viewport[]={colour->w,colour->h,0,0};
  CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,depth_viewport));
  CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,funiform[key],0,76,(float*)u));
  CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,18));
  CHECK(sceGxmEndScene(ctx,NULL,NULL));
 }
 direct_finish(__LINE__);
 for(unsigned k=0;k<3;k++){
  if(((uint32_t*)depth_reader->pixels)[6*64+5+k*10]!=colors[k])shared_errors++;
  if(((uint32_t*)depth_source->pixels)[6*32+5+k*10]!=colors[k])shared_errors++;
 }
 for(unsigned i=0;i<1024;i++)if(((uint8_t*)depth_source->stencil)[i]!=0x35)shared_errors++;
 for(unsigned i=0;i<depth_reader->ds_bytes;i++)if(((uint8_t*)depth_reader->stencil)[i]!=0x53)shared_errors++;
 fprintf(stderr,"SHARED DEPTH GATE errors=%u different_colour_same_DS=1 EQUAL_reads_prior_depth=1 offscreen=1 actual_shared_storage=1 growth_retained=1 narrow_revisit=1 colour_stencil_separate=1\n",shared_errors);
 CHECK(sceGxmDestroyRenderTarget(depth_source->rt));CHECK(sceGxmDestroyRenderTarget(depth_reader->rt));
 target_depth_surfaces[target_index(depth_source)]=target_depth_surfaces[target_index(depth_reader)]=NULL;
 memset(gate_depth,0,sizeof *gate_depth);memset(depth_source,0,sizeof *depth_source);memset(depth_reader,0,sizeof *depth_reader);nt=saved_nt;
 errors+=shared_errors;
 fprintf(stderr,"GXM DRAW SELFTEST errors=%u z0=%08X zhalf=%08X z1=%08X expected=FF0000FF/FF00FF00/FFFF0000 offscreen=1\n",errors,got[0],got[1],got[2]);
 pixel_snapshot("gxm-selftest",16,probe.pixels,32,32,32,1);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(probe.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 stream_reset();
 return errors;
}
static unsigned renderer_r16_selftest(void){
 /* Reuse every successful 00.24 hardware gate with the actual live producer.
    Keep the private shadow resource; retire only temporary diagnostic output. */
 target_init(&targets[nt++],SG_SHADOW,256,256,256,256);
 if(!sho_selftests_on()){fprintf(stderr,"LIVE R16 GATE20 errors=0 known_answer=1 r16_available=%d\n",r16_available);return 0;}   /* boot1: console R16 SELFTEST24 exact */
 unsigned saved_blocks=nb;
 target_init(&targets[nt++],0x0404C000,256,256,256,256);
 draw producer={0};producer.d=(sg_draw){.target=SG_SHADOW,.w=256,.h=256,.guest_w=256,.guest_h=256,.n=60,.write_colour=1,.write_alpha=1,.atest=-1};
 producer.d.scissor[2]=producer.d.scissor[3]=255;memset(stream,0,60*52);
 sho_live_selection s=sho_live_select(&producer.d,stream,1,1,0);
 /* Encoded shadow returns before material/UV: the gate uses the same key
    as normal shadow packets, not a different replacement writer. */
 unsigned key=sho_material_intern(material_cache,&material_count,s.material);
 if(key==UINT_MAX)game_fatal("live R16 material capacity",key);
 producer.light17_variant=key;producer.light17_fp=program_for(&producer.d,key);
 unsigned errors=!producer.light17_fp||!r16_selftest24(&producer);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(targets[--nt].rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 fprintf(stderr,"LIVE R16 GATE20 errors=%u six_stages=1 real_producer_key=%u before_gameplay=1\n",errors,key);
 return errors;
}
static unsigned renderer_packet_selftest(void){
 /* Exercise the actual game submission queue, not the independent replay.
    Tiny offscreen targets keep shader compilation/checks outside gameplay. */
 unsigned saved_blocks=nb;target probe;target_init(&probe,0,64,32,32,16);
 for(unsigned k=0;k<64*32;k++)((uint32_t*)probe.pixels)[k]=0xFF404040u;
 for(unsigned k=0;k<probe.ds_bytes;k++)((uint32_t*)probe.depth)[k]=0x3F000000u;
 memset(probe.stencil,0x35,probe.ds_bytes);
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned record=0;record<5;record++){
  live_packet *p=&packets[record];memset(p,0,sizeof *p);
  p->first=record*6;p->texture=white_texture;p->tw=p->th=1;
  sg_draw *d=&p->d;d->w=64;d->h=32;d->guest_w=32;d->guest_h=16;d->n=6;
  d->tex_enable=d->tcc=d->write_colour=1;d->tex_func=0;d->atest=-1;
  d->texscale[0]=d->texscale[1]=1;d->scissor[2]=31;d->scissor[3]=15;
  if(record==0){d->blend=1;d->src=10;d->dst=1;d->fixa=0x1F1F1F;}
  else d->write_alpha=1;
  if(record>=2){d->light=d->z_test=d->z_write=1;d->z_func=7;d->light_matrix[15]=-1;d->strength=1;}
  for(unsigned j=0;j<6;j++){
   float *v=stream+(p->first+j)*13;memset(v,0,52);unsigned corner=order[j];
   float x=record==0?2:record==1?12:22;
   v[0]=x+((corner==1||corner==2)?6:0);v[1]=2+(corner>=2?6:0);
   v[2]=record==4?.25f:.75f;
   unsigned channel=record==0||record==4?0:record==3?2:1;
   v[3+channel]=v[6]=v[9]=v[10]=v[11]=1;
  }
  p->selection=sho_live_select(d,stream+p->first*13,1,1,0);
 }
 unsigned errors=0;
 active_target=&probe;packet_count=2;complete();
 unsigned ds_errors=0;
 for(unsigned k=0;k<probe.ds_bytes;k++)if(((uint32_t*)probe.depth)[k]!=0x3F000000u||((unsigned char*)probe.stencil)[k]!=0x35)ds_errors++;
 uint32_t fixed=((uint32_t*)probe.pixels)[8*64+8],affine=((uint32_t*)probe.pixels)[8*64+28];
 errors+=fixed!=0xFF40401Fu;errors+=affine!=0xFF00FF00u;errors+=ds_errors;
 /* Reuse the unchanged packets/vertices: equal-depth blue must beat green;
    the following lower reverse-depth red must remain occluded. */
 memmove(packets,packets+2,3*sizeof *packets);active_target=&probe;packet_count=3;complete();
 uint32_t prepass=((uint32_t*)probe.pixels)[8*64+48];errors+=prepass!=0xFFFF0000u;
 fprintf(stderr,"LIVE PACKET SELFTEST20 errors=%u FIXA=%08X affine=%08X prepass_zero=%08X expected=FF40401F/FF00FF00/FFFF0000 no_DS_preserved_errors=%u original_submission=1 x2=1\n",errors,fixed,affine,prepass,ds_errors);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(probe.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 stream_reset();draw_count=0;submit_us=wait_us=0;
 opt_zero_vertices=opt_prepass_packets=opt_ds_disabled=classify_us=0;
 return errors;
}
static unsigned renderer_copy_selftest(void){
 if(!sho_selftests_on()){
  /* boot1 known answers (console): GXM COPY PIPELINE fast146=1 passing=F
     selected=1 (opaque GPU copy), NATIVE_OUTPUT06 GATE 1 when its programs
     exist. COPY148 below then measures nothing and keeps NATIVE_OUTPUT06. */
  copy_fast146=1;copy_pipeline=1;nout06_testing=0;sho_native_output06_gate=nout06_available?1u:0u;
  fprintf(stderr,"NATIVE_OUTPUT06 GATE enabled=%u known_answer=1\nGXM COPY PIPELINE fast146=1 selected=1 known_answer=1\n",sho_native_output06_gate);
  return 0;
 }
 unsigned saved_blocks=nb;target source,destination,consumer147;
 target_init(&source,0,32,32,16,16);target_init(&destination,0,64,32,32,16);
 target_init(&consumer147,0,32,32,16,16);
 uint32_t *transfer_verified=alloc_gpu(64*32*4,0,0,NULL);
 uint32_t pattern[16*16];
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++){
  uint32_t c=0xFF000000u|((x*17+y*5)&255)|(((y*17+x*3)&255)<<8)|(((x*13+y*19)&255)<<16);pattern[y*16+x]=c;
  uint32_t *p=source.pixels;p[y*2*32+x*2]=p[y*2*32+x*2+1]=p[(y*2+1)*32+x*2]=p[(y*2+1)*32+x*2+1]=c;
 }
 psp_blend_state b={0};sho_copy_rect r={1,1,5,3,8,8};unsigned passing=0;
 const int8_t matrix[4][4]={{-8,7,-4,3},{6,-7,2,-3},{-2,1,-6,5},{0,-1,4,-5}};
 memcpy(b.dither_m,matrix,sizeof matrix);
 unsigned passing146[3]={0};
 for(unsigned family146=0;family146<2+nout06_available;family146++){
 copy_fast146=family146!=0;passing=0;
 sho_native_output06_gate=family146==2;nout06_testing=family146==2;
 for(unsigned pipeline=0;pipeline<=(family146?3:(copy147_ok?COPY_POOL147:COPY_REFERENCE));pipeline++){
 if(family146==2&&pipeline!=1)continue;
 unsigned errors=0;copy_pipeline=pipeline;
 for(unsigned mode=0;mode<2;mode++){
  b.dither=mode;for(unsigned k=0;k<64*32;k++)((uint32_t*)destination.pixels)[k]=0x11223344u;
  for(unsigned k=0;k<destination.ds_bytes;k++)((uint32_t*)destination.depth)[k]=0x3F400000u;
  memset(destination.stencil,0x35,destination.ds_bytes);
  uint64_t native_before06=nout06_calls;
  copy_shader_draw(&destination,&source,&r,1,&b);
  unsigned execution_errors06=family146==2&&nout06_calls==native_before06;
  if(family146==2){
   unsigned exercised06=nout06_calls!=native_before06;
   fprintf(stderr,"NATIVE_OUTPUT06 EXERCISE dither=%u exercised=%u fallback_total=%llu patterns=%u execution_errors=%u\n",mode,exercised06,(unsigned long long)nout06_fallback,nout06_count,!exercised06);
   if(!exercised06)errors++;
  }
  complete();   /* the CPU reads the result below: wait for the copy (the copy pass itself no longer drains) */
  /* CPU staging must also be visible to a real GPU reader, as presentation
     reads this color storage through TransferCopy, not through CPU loads. */
  if(pipeline==COPY_CPU||pipeline==COPY_POOL147)transfer_copy(transfer_verified,64,0,0,destination.pixels,64,0,0,64,32);
  unsigned mismatch=0;uint32_t first_got=0,first_expected=0;unsigned first_x=0,first_y=0;
  for(unsigned y=0;y<32;y++)for(unsigned x=0;x<64;x++){
   unsigned gx=x/2,gy=y/2;uint32_t expected=0x11223344u;
   if(gx>=r.dx&&gx<r.dx+r.w&&gy>=r.dy&&gy<r.dy+r.h){
    uint32_t source_pixel=pattern[(gy-r.dy+r.sy)*16+gx-r.dx+r.sx];
    expected=pipeline==COPY_REFERENCE?source_pixel:sho_copy_565(source_pixel,mode?matrix[gy&3][gx&3]:0);
   }
   uint32_t got=((pipeline==COPY_CPU||pipeline==COPY_POOL147)?transfer_verified:(uint32_t*)destination.pixels)[y*64+x];
   if(got!=expected){if(!mismatch){first_got=got;first_expected=expected;first_x=x;first_y=y;}mismatch++;}
  }
  unsigned ds_errors=0;
  for(unsigned k=0;k<destination.ds_bytes;k++)if(((uint32_t*)destination.depth)[k]!=0x3F400000u||((unsigned char*)destination.stencil)[k]!=0x35)ds_errors++;
  if(pipeline==COPY_POOL147){
   /* A real texture-sampling GPU consumer must see DMA-written pixels,
      including a second dithered overwrite of the same surface. */
   unsigned reader_errors147=0,saved147=copy_pipeline;copy_pipeline=1;
   sho_copy_rect reader147={r.dx,r.dy,0,0,r.w,r.h};psp_blend_state plain147={0};
   copy_shader_draw(&consumer147,&destination,&reader147,1,&plain147);complete();
   for(unsigned y=0;y<r.h*2;y++)for(unsigned x=0;x<r.w*2;x++){
    unsigned gx=r.dx+x/2,gy=r.dy+y/2;
    uint32_t expected147=sho_copy_565(pattern[(r.sy+y/2)*16+r.sx+x/2],mode?matrix[gy&3][gx&3]:0);
    reader_errors147+=((uint32_t*)consumer147.pixels)[y*32+x]!=expected147;
   }
   copy_pipeline=saved147;mismatch+=reader_errors147;
   fprintf(stderr,"COPY147 GPU TEXTURE READER dither=%u errors=%u checked=256 DMA_then_fragment=1\n",mode,reader_errors147);
  }
  const char *kind=family146==2?"NATIVE_GXM_OUTPUT":pipeline==COPY_POOL147?"NEON_3LANE_DMA":pipeline==COPY_CPU?"CPU_STAGING":pipeline==COPY_REFERENCE?"TEXTURED_REFERENCE":pipeline/2?"SHADER_COVERAGE":"OPAQUE_CONTROL";
  fprintf(stderr,"GXM COPY SELFTEST fast146=%u pipeline=%u kind=%s ds=%s dither=%u errors=%u pixel_errors=%u execution_errors=%u ds_errors=%u checked=2048 x2=1 offsets=1 first=%u/%u got=%08X expected=%08X\n",copy_fast146,pipeline,kind,pipeline<COPY_CPU&&(pipeline&1)?"DISABLED":"PRESERVED",mode,mismatch+execution_errors06,mismatch,execution_errors06,ds_errors,first_x,first_y,first_got,first_expected);
  char label[64];snprintf(label,sizeof label,family146==2?"gxm-native06-f%u-p%u-%s":"gxm-copy-f%u-p%u-%s",copy_fast146,pipeline,mode?"dither":"plain");
  pixel_snapshot(label,16,destination.pixels,64,32,64,1);errors+=mismatch+ds_errors;
 }
 if(!errors)passing|=1u<<pipeline;
 }
 passing146[family146]=passing;
 }
 nout06_testing=0;sho_native_output06_gate=!!(passing146[2]&2u);
 fprintf(stderr,"NATIVE_OUTPUT06 GATE enabled=%u small_pixel_test=1 immutable_pattern=1 same_RGB565=1\n",sho_native_output06_gate);
 copy_fast146=!!(passing146[1]&15u);passing=passing146[copy_fast146];
 /* Prefer opaque GPU copy, then shader coverage, then exact staging.
    The unquantized reference is diagnostic and never eligible for the game. */
 const unsigned preference[]={1,0,3,2,COPY_CPU};copy_pipeline=UINT_MAX;
 for(unsigned k=0;k<5;k++)if(passing&(1u<<preference[k])){copy_pipeline=preference[k];break;}
 fprintf(stderr,"GXM COPY PIPELINE fast146=%u original_passing=%X passing=%X selected=%u hardware_verified=%u GPU_resident=%u reference_pass=%u\n",copy_fast146,passing146[0],passing,copy_pipeline,copy_pipeline!=UINT_MAX,(copy_pipeline<COPY_CPU||copy_pipeline==COPY_POOL147),!!(passing&(1u<<COPY_REFERENCE)));
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(source.rt));CHECK(sceGxmDestroyRenderTarget(destination.rt));CHECK(sceGxmDestroyRenderTarget(consumer147.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 stream_reset();submit_us=wait_us=copy_fallback_us=copy_fallback_count=transfer_us=transfer_count=0;
 copy147_calls=copy147_in_us=copy147_kernel_us=copy147_out_us=0;
 return copy_pipeline==UINT_MAX?1:0;
}
static unsigned renderer_model_selftest(void){
 for(int lit=0;lit<2;lit++){
  model_vs[lit]=compile_shader("model_v.cg",0,lit?1:-1);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,model_vs[lit],&model_vsid[lit]));make_vertex(model_vs[lit],model_vsid[lit],&model_vp[lit]);
  model_uniform[lit]=sceGxmProgramFindParameterByName(model_vs[lit],"modelU");check_uniform(model_vs[lit],model_uniform[lit],48);
  model_light_uniform[lit]=sceGxmProgramFindParameterByName(model_vs[lit],"geLight");check_uniform(model_vs[lit],model_light_uniform[lit],SHO_MODEL_LIGHT_ROWS*4);
 }
 model_transforms=sceGxmProgramFindParameterByName(model_vs[1],"transforms");check_uniform(model_vs[1],model_transforms,24);
 if(!sho_selftests_on()){fprintf(stderr,"GPU MODEL SELFTEST40 errors=0 known_answer=1\n");return 0;}   /* boot1: console SELFTEST40/41 errors=0 */
 unsigned saved_blocks=nb;target probe;target_init(&probe,0,64,32,32,16);
 uint32_t *pixels=alloc_gpu(16*16*4,1,0,NULL);
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)pixels[y*16+x]=0xFF000000u|x*17u|(y*17u<<8)|(((x^y)*17u)<<16);
 SceGxmTexture texture;CHECK(sceGxmTextureInitLinearStrided(&texture,pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,16,16,64));
 psp_xform_state xs={0};xs.world[0]=xs.world[4]=xs.world[8]=xs.view[0]=xs.view[4]=xs.view[8]=1;
 xs.proj[0]=xs.proj[5]=1;xs.proj[10]=-.5f;xs.proj[11]=-1;
 xs.vp_set=1;xs.vp_xs=xs.vp_xc=16;xs.vp_ys=-8;xs.vp_yc=8;
 xs.vp_zs=xs.vp_zc=32767.5f;xs.fog_end=4;xs.fog_range=.2f;
 psp_model_vertex corners[4]={0};const float nx[]={-.7f,.7f,.7f,-.7f},ny[]={.65f,.65f,-.65f,-.65f},w[]={1,2,3,2};
 const uint32_t color[]={0xFF4040FFu,0xFF40FF40u,0xFFFF4040u,0xFF80FFFFu};unsigned order[]={0,1,2,0,2,3};
 for(int i=0;i<4;i++){corners[i].pos[0]=nx[i]*w[i];corners[i].pos[1]=ny[i]*w[i];corners[i].pos[2]=-w[i];corners[i].rgba=color[i];corners[i].u=i==1||i==2?15:0;corners[i].v=i>=2?15:0;corners[i].nrm[0]=(i&1)?.3f:-.3f;corners[i].nrm[1]=.1f;corners[i].nrm[2]=1;}
 uint32_t reference[64*32];unsigned errors=0,max_delta=0,compared=0;
 for(unsigned test=0;test<9;test++)for(unsigned path=0;path<4;path++){
  xs.fog_enable=test!=0;live_packet *p=&packets[0];memset(p,0,sizeof *p);
  p->d=(sg_draw){.w=64,.h=32,.guest_w=32,.guest_h=16,.n=6,.write_colour=1,.write_alpha=1,.tex_enable=(int)test,.tex_func=0,.tcc=1,.atest=-1,.fog=(int)test};
  p->d.scissor[2]=31;p->d.scissor[3]=15;p->d.fogcolour[0]=.1f;p->d.fogcolour[1]=.2f;p->d.fogcolour[2]=.3f;
  if(test==2){p->d.light=1;p->d.strength=1;p->d.light_matrix[0]=1.f/32;p->d.light_matrix[5]=1.f/16;p->d.light_matrix[10]=.1f;p->d.light_matrix[15]=1;p->d.light_zs=p->d.light_zc=32767.5f;}
  p->d.texscale[0]=p->d.texscale[1]=1;p->texture=test?texture:white_texture;p->tw=p->th=test?16:1;
  p->model=path!=0;sho_model_prepare(&xs,32,16,&p->model_uniforms);p->selection=model_selection(&p->d);
  if(test==3||test==4){
   /* Position and already scaled UV sources, nonconstant projective q. */
   p->model_uniforms.u[11][0]=1;p->model_uniforms.u[11][1]=test==4;
   p->model_uniforms.u[11][2]=p->model_uniforms.u[11][3]=16;
   memset(p->model_uniforms.u[8],0,48);
   p->model_uniforms.u[8][0]=test==3?.15f:1;p->model_uniforms.u[8][3]=test==3?.5f:0;
   p->model_uniforms.u[9][1]=test==3?.15f:1;p->model_uniforms.u[9][3]=test==3?.5f:0;
   p->model_uniforms.u[10][0]=.03f;p->model_uniforms.u[10][3]=1;
  }
  if(test>=5){
   float (*l)[4]=p->model_light.u;l[0][0]=l[1][1]=l[2][2]=1;
   l[4][3]=1;l[3][3]=173;l[5][3]=test==6;l[6][3]=test==7;
   for(int k=0;k<3;k++){l[3][k]=7;l[4][k]=23;l[5][k]=181;l[6][k]=197;l[9][k]=17;l[10][k]=151;l[13][k]=11;l[14][k]=83;}
   if(test<8){l[9][3]=1;l[8][2]=1;}
   if(test==6||test==7){l[8][3]=1;l[8][0]=-.7f;l[8][2]=-1;l[11][0]=.8f;l[11][1]=.04f;l[11][2]=.005f;}
   if(test==7){l[13][3]=1;l[12][0]=.6f;l[12][2]=.8f;}
  }
  for(unsigned j=0;j<6;j++){
   psp_model_vertex *v=&corners[order[j]];float *o=stream+j*13;memset(o,0,52);
   uint32_t rgba=v->rgba;float uvq[3]={v->u,v->v,1};
   int gpu=path==1||(path==2&&j<3)||(path==3&&j>=3);
   if(gpu){memcpy(o,v->pos,12);memcpy(o+9,v->nrm,12);o[12]=1;}
   else{sho_model_projection q;if(!sho_model_project(&p->model_uniforms,v,&q))game_fatal("model probe projection",j);o[0]=q.x;o[1]=q.y;o[2]=q.z/65535.f;o[9]=q.fog;o[10]=1/q.w;sho_model_uv(&p->model_uniforms,v,uvq);o[11]=uvq[2];rgba=sho_model_light_cpu(&p->model_light,v);if(path)o[12]=-1;}
   for(unsigned k=0;k<4;k++)o[3+k]=((rgba>>(8*k))&255)/255.f;o[7]=uvq[0];o[8]=uvq[1];
  }
  memset(probe.pixels,0,64*32*4);active_target=&probe;packet_count=1;complete();
  if(!path){
   memcpy(reference,probe.pixels,sizeof reference);unsigned covered=0;
   for(unsigned j=0;j<64*32;j++)covered+=reference[j]!=0;if(!covered)errors++;
  }
  else for(unsigned j=0;j<64*32;j++){
   uint32_t got=((uint32_t*)probe.pixels)[j],expected=reference[j];unsigned bad=0;
   for(int k=0;k<4;k++){int delta=(int)((got>>(8*k))&255)-(int)((expected>>(8*k))&255);if(delta<0)delta=-delta;if((unsigned)delta>max_delta)max_delta=delta;if(delta>2)bad=1;}
   errors+=bad;compared++;
  }
  stream_reset();
 }
 fprintf(stderr,"GPU MODEL SELFTEST40 errors=%u pixels=%u max_channel_delta=%u tolerance=2 original_fragment=1 affine_colour_fog=1 perspective_UV=1 unequal_clip_W=1 GE_light41=directional_point_multilight_ambient UVgen41=position_UV mixed42=GPU_CPU_and_CPU_GPU\n",errors,compared,max_delta);
 /* Link and execute the actual R16 producer against the model VS too. The
    normal material probe cannot detect a broken depth-byte varying ABI. */
 target shadow_probe;target_init(&shadow_probe,SG_SHADOW,64,32,32,16);
 uint16_t shadow_reference[64*32];unsigned shadow_errors=0,shadow_delta=0;
 for(unsigned path=0;path<4;path++){
  live_packet *p=&packets[0];memset(p,0,sizeof *p);xs.fog_enable=0;xs.proj[14]=.2f;
  p->d=(sg_draw){.target=SG_SHADOW,.w=64,.h=32,.guest_w=32,.guest_h=16,.n=6,.write_colour=1,.write_alpha=1,.atest=-1};
  p->d.scissor[2]=31;p->d.scissor[3]=15;p->texture=white_texture;p->tw=p->th=1;p->model=path!=0;
  p->d.texscale[0]=p->d.texscale[1]=1;sho_model_prepare(&xs,32,16,&p->model_uniforms);p->selection=model_selection(&p->d);
  for(unsigned j=0;j<6;j++){
   const psp_model_vertex *v=&corners[order[j]];float *o=stream+j*13;memset(o,0,52);
   int gpu=path==1||(path==2&&j<3)||(path==3&&j>=3);
   if(gpu){memcpy(o,v->pos,12);o[12]=1;}
   else{sho_model_projection q;sho_model_project(&p->model_uniforms,v,&q);o[0]=q.x;o[1]=q.y;o[2]=q.z/65535.f;o[9]=o[10]=o[11]=1;if(path)o[12]=-1;}
  }
  memset(shadow_probe.r16,0,sizeof shadow_reference);active_target=&shadow_probe;packet_count=1;complete();
  if(!path){
   memcpy(shadow_reference,shadow_probe.r16,sizeof shadow_reference);unsigned covered=0;
   for(unsigned j=0;j<64*32;j++)covered+=shadow_reference[j]!=0;if(!covered)shadow_errors++;
  }
  else for(unsigned j=0;j<64*32;j++){
   int delta=(int)((uint16_t*)shadow_probe.r16)[j]-(int)shadow_reference[j];if(delta<0)delta=-delta;
   if((unsigned)delta>shadow_delta)shadow_delta=delta;if(delta>1)shadow_errors++;
  }
  stream_reset();
 }
 fprintf(stderr,"GPU MODEL R16 SELFTEST41 errors=%u pixels=6144 max_depth_delta=%u tolerance=1 mixed42=both_orders\n",shadow_errors,shadow_delta);errors+=shadow_errors;
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(probe.rt));
 CHECK(sceGxmDestroyRenderTarget(shadow_probe.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 stream_reset();draw_count=0;submit_us=wait_us=0;opt_packets=opt_ds_disabled=0;
 return errors;
}
/* Test the actual float36 stream and homogeneous varying ABI against the
 * existing model shader. Constant colour/fog deliberately excludes the new
 * perspective interpolation policy from this interface/coverage check. */
static unsigned resident93_selftest(void){
 if(!resident_gpu93)return 0;
 if(!sho_selftests_on()){
  /* boot1 known answers (console): RESIDENT93 errors=0, CULL97 coverage
     880/0/0/880 -> cull_flip=0, HOMOGENEOUS96 GATE 1. */
  resident_cull_flip93=0;homogeneous96_enabled=1;
  resident_prepared95.valid=0;resident_index_copy95=resident_merges95=resident_reuse95=0;
  stream_reset();draw_count=0;submit_us=wait_us=0;opt_packets=opt_ds_disabled=0;
  fprintf(stderr,"GPU HOMOGENEOUS96 GATE enabled=1 cull_flip=0 known_answer=1\n");
  return 0;
 }
 unsigned saved_blocks=nb;unsigned char *saved_asset=resident_gpu93;
 target probe,shadow_probe;target_init(&probe,0,64,32,32,16);target_init(&shadow_probe,SG_SHADOW,64,32,32,16);
 unsigned char *native=alloc_gpu(6*36,0,0,NULL);
 unsigned char *decoy129=alloc_gpu(6*36,0,0,NULL); /* zero mesh: catches ignored packet-owned source */
 uint32_t *texels=alloc_gpu(16*16*4,1,0,NULL);
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)texels[y*16+x]=0xFF000000u|x*17u|(y*17u<<8)|(((x^y)*17u)<<16);
 SceGxmTexture texture;CHECK(sceGxmTextureInitLinearStrided(&texture,texels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,16,16,64));
 psp_xform_state xs={0};xs.world[0]=xs.world[4]=xs.world[8]=xs.view[0]=xs.view[4]=xs.view[8]=1;
 xs.proj[0]=xs.proj[5]=1;xs.proj[11]=-1; /* Constant NDC depth: independent of clipping/interpolation rounding. */
 xs.vp_set=1;xs.vp_xs=xs.vp_xc=16;xs.vp_ys=-8;xs.vp_yc=8;xs.vp_zs=xs.vp_zc=32768;
 unsigned errors=0,max_delta=0,compared=0;uint32_t reference[64*32],depth_picture[64*32];uint16_t depth_reference[64*32];
 const unsigned order[]={0,1,2,0,2,3};
 const char *case_names[]={"equal_W","unequal_W","XY_clip","light_unequal_W","light_equal_W2","eye_W_clip"};
 for(unsigned test=0;test<6;test++)for(unsigned shadow=0;shadow<2;shadow++){
  unsigned reference_covered=0;
  for(unsigned path=0;path<4;path++){
  target *t=shadow?&shadow_probe:&probe;resident_gpu93=(path||test==5)?native:saved_asset;
  live_packet *p=&packets[0];memset(p,0,sizeof *p);
  p->d=(sg_draw){.target=shadow?SG_SHADOW:0,.w=64,.h=32,.guest_w=32,.guest_h=16,.n=6,.write_colour=1,.write_alpha=1,.tex_enable=shadow?0:1,.tex_func=0,.tcc=1,.atest=-1};
  p->d.scissor[2]=31;p->d.scissor[3]=15;p->d.texscale[0]=p->d.texscale[1]=1;
  /* Also link and exercise the forward-light TEXCOORD2/3 interface. */
  if(!shadow&&test>=3){p->d.light=1;p->d.strength=1;p->d.light_matrix[0]=1.f/32;p->d.light_matrix[5]=1.f/16;p->d.light_matrix[10]=.1f;p->d.light_matrix[15]=1;p->d.light_zs=p->d.light_zc=32767.5f;}
  p->texture=shadow?white_texture:texture;p->tw=p->th=shadow?1:16;
  /* Eye-crossing reference is the already-tested packed homogeneous path:
     the W=1 interior shader is not a valid oracle outside its admission. */
  p->model=path>=2?3:(path||test==5)?2:1;p->primitive=PSP_PRIM_TRIANGLES;p->cull=SCE_GXM_CULL_NONE;
  if(path==1){
   p->geometry_gpu129=native;resident_gpu93=decoy129;
   p->resident_indexed95=1;p->resident_index_first95=resident_index_used95;
   unsigned written=sho_resident95_indices(PSP_PRIM_TRIANGLES,0,6,resident_index_cpu95+resident_index_used95,RESIDENT_INDEX_CAPACITY95-resident_index_used95);
   if(written!=6)game_fatal("resident95 selftest indices",written);resident_index_used95+=written;
  }
  p->resident_uniforms[0]=p->resident_uniforms[1]=1;
  sho_model_prepare(&xs,32,16,&p->model_uniforms);p->selection=model_selection(&p->d);
  for(unsigned j=0;j<6;j++){
   unsigned k=order[j];float w=test==5?(k==2?-.5f:1.f):test==4?2.f:test?1.f+(float)k*.5f:1.f;
   float position[3]={((k==1||k==2)?(test==2?1.4f:.7f):-.7f)*w,(k>=2?-.65f:.65f)*w,-w};
   float uv[2]={(k==1||k==2)?15.f:0,k>=2?15.f:0};uint32_t color=0xFFFFFFFFu;float n[3]={0,0,1};
   unsigned char *v=native+j*36;memcpy(v,uv,8);memcpy(v+8,&color,4);memcpy(v+12,n,12);memcpy(v+24,position,12);
   float *o=stream+j*13;memset(o,0,52);memcpy(o,position,12);o[3]=o[4]=o[5]=o[6]=1;o[7]=uv[0];o[8]=uv[1];o[11]=o[12]=1;
  }
  if(path==3){
   /* Non-zero vertex/index offsets and real reuse of four quad vertices. */
   float unique99[4*13];const unsigned pick99[]={0,1,2,5};
   for(unsigned k=0;k<4;k++)memcpy(unique99+k*13,stream+pick99[k]*13,52);
   memcpy(stream+7*13,unique99,sizeof unique99);stream_used=11;
   p->first=7;p->decoded_end99=11;p->resident_indexed95=1;
   memset(resident_index_cpu95+resident_index_used95,0,5*2);resident_index_used95+=5;
   p->resident_index_first95=resident_index_used95;
   unsigned written99=sho_resident95_indices(PSP_PRIM_TRIANGLE_FAN,7,4,resident_index_cpu95+resident_index_used95,RESIDENT_INDEX_CAPACITY95-resident_index_used95);
   if(written99!=6)game_fatal("indexed99 selftest indices",written99);resident_index_used95+=written99;
  }
  __sync_synchronize();
  if(shadow)memset(t->r16,0,sizeof depth_reference);else memset(t->pixels,0,sizeof reference);
  active_target=t;packet_count=1;complete();
  unsigned covered=0,case_errors=0,coverage_errors=0,case_max=0,channel_max[4]={0};
  unsigned first=64*32;uint32_t first_ref=0,first_native=0;
  for(unsigned j=0;j<64*32;j++){
   uint32_t value=shadow?((uint16_t*)t->r16)[j]:((uint32_t*)t->pixels)[j];covered+=value!=0;
   if(shadow)depth_picture[j]=0xFF000000u|value; /* Lossless U16: R=low byte, G=high byte. */
   if(!path){if(shadow)depth_reference[j]=(uint16_t)value;else reference[j]=value;continue;}
   uint32_t ref=shadow?depth_reference[j]:reference[j];unsigned bad=0;
   coverage_errors+=(value!=0)!=(ref!=0);
   if(shadow){unsigned d=value>ref?value-ref:ref-value;bad=d>2;if(d>case_max)case_max=d;}
   else for(unsigned c=0;c<4;c++){
    unsigned a=(value>>(c*8))&255,b=(ref>>(c*8))&255,d=a>b?a-b:b-a;
    if(d>2)bad=1;if(d>channel_max[c])channel_max[c]=d;if(d>case_max)case_max=d;
   }
   if(bad&&first==64*32){first=j;first_ref=ref;first_native=value;}
   case_errors+=bad;compared++;
  }
  char label[64];snprintf(label,sizeof label,"resident94-case%u-%s",test,shadow?"R16-low-high":"RGBA");
  pixel_snapshot(label,path,shadow?depth_picture:(uint32_t*)t->pixels,64,32,64,1);
  if(!path)reference_covered=covered;
  else{
   errors+=case_errors;if(case_max>max_delta)max_delta=case_max;
   fprintf(stderr,"GPU RESIDENT94 CASE test=%u name=%s target=%s errors=%u compared=2048 max_delta=%u units=%s max_RGBA=%u/%u/%u/%u covered=%u/%u coverage_mismatches=%u first_valid=%u first_xy=%u/%u first_ref=%08X first_native=%08X tolerance=2\n",test,case_names[test],shadow?"R16":"RGBA",case_errors,case_max,shadow?"U16":"U8",channel_max[0],channel_max[1],channel_max[2],channel_max[3],reference_covered,covered,coverage_errors,first!=64*32,first%64,first/64,first_ref,first_native);
  }
  if(!covered)errors++;stream_reset();
  }
 }
 /* Calibrate the API's winding against GE's signed screen-space area.
    The test quad above has positive screen area; reversing it must swap
    which hardware cull mode leaves it visible. Never guess viewport parity. */
 unsigned coverage[2][2]={{0}},decoded_coverage97[2][2]={{0}};resident_gpu93=native;
 for(unsigned format=0;format<2;format++)for(unsigned winding=0;winding<2;winding++){
  for(unsigned cw=0;cw<2;cw++){
   /* Recreate both layouts before EVERY draw, independent of prior cases. */
   sho_cull_quad97(native,stream,winding);stream_reset();stream_used=6;__sync_synchronize();
   live_packet *p=&packets[0];memset(p,0,sizeof *p);
   p->d=(sg_draw){.w=64,.h=32,.guest_w=32,.guest_h=16,.n=6,.write_colour=1,.write_alpha=1,.atest=-1};
   p->d.scissor[2]=31;p->d.scissor[3]=15;p->d.texscale[0]=p->d.texscale[1]=1;
   p->texture=white_texture;p->tw=p->th=1;p->model=format?3:2;p->primitive=PSP_PRIM_TRIANGLES;p->cull=cw?SCE_GXM_CULL_CW:SCE_GXM_CULL_CCW;
   p->resident_uniforms[0]=p->resident_uniforms[1]=1;
   sho_model_prepare(&xs,32,16,&p->model_uniforms);p->selection=model_selection(&p->d);
   memset(probe.pixels,0,sizeof reference);active_target=&probe;packet_count=1;complete();
   unsigned covered=0;for(unsigned j=0;j<64*32;j++)covered+=((uint32_t*)probe.pixels)[j]!=0;
   if(format)decoded_coverage97[winding][cw]=covered;else coverage[winding][cw]=covered;
  }
 }
 if(memcmp(coverage,decoded_coverage97,sizeof coverage))errors++;
 fprintf(stderr,"GPU CULL97 independent_quad=1 positive_screen_area=1 packed=%u/%u/%u/%u decoded=%u/%u/%u/%u layout_match=%u\n",coverage[0][0],coverage[0][1],coverage[1][0],coverage[1][1],decoded_coverage97[0][0],decoded_coverage97[0][1],decoded_coverage97[1][0],decoded_coverage97[1][1],!memcmp(coverage,decoded_coverage97,sizeof coverage));
 if(coverage[0][0]&&!coverage[0][1]&&!coverage[1][0]&&coverage[1][1])resident_cull_flip93=0;
 else if(!coverage[0][0]&&coverage[0][1]&&coverage[1][0]&&!coverage[1][1])resident_cull_flip93=1;
 else errors++;
 resident_gpu93=saved_asset;
 fprintf(stderr,"GPU RESIDENT93 SELFTEST errors=%u compared=%u max_delta=%u float36=1 homogeneous_W=1 unequal_W=1 XY_clipping=1 forward_light_ABI=1 R16=1 tolerance=2 cull_flip=%u coverage=%u/%u/%u/%u lightH_normalized94=1 per_case_diagnostics94=1 explicit_source129=1\n",errors,compared,max_delta,resident_cull_flip93,coverage[0][0],coverage[0][1],coverage[1][0],coverage[1][1]);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(probe.rt));CHECK(sceGxmDestroyRenderTarget(shadow_probe.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 homogeneous96_enabled=!errors;
 fprintf(stderr,"GPU HOMOGENEOUS96 GATE enabled=%d decoded_float52=1 inherited_resident_tolerance=2 compared=%u\n",homogeneous96_enabled,compared);
 if(errors){resident_gpu93=NULL;fprintf(stderr,"RESIDENT93 DISABLED by hardware selftest; original rendering preserved\n");}
 resident_prepared95.valid=0;resident_index_copy95=resident_merges95=resident_reuse95=0;
 stream_reset();draw_count=0;submit_us=wait_us=0;opt_packets=opt_ds_disabled=0;
 return errors;
}
/* Claude 212: boot timeline (diagnostic): wall time of each init step. */
static uint64_t boot212_at;
static void boot212(const char *step){const uint64_t now=sceKernelGetProcessTimeWide();fprintf(stderr,"BOOT212 step=%s ms=%.1f\n",step,(now-boot212_at)/1000.);boot212_at=sceKernelGetProcessTimeWide();}
static uint64_t legacy_allocs;
static void legacy_alloc_note(const char *what,unsigned bytes){legacy_allocs++;fprintf(stderr,"LEGACY_ALLOC what=%s bytes=%u frame=%llu total=%llu\n",what,bytes,(unsigned long long)frame_count,(unsigned long long)legacy_allocs);}
static float *legacy_gpu_stream(void){
 if(!gpu_stream_){gpu_stream_=alloc_gpu(STREAM_VERTICES*52,0,0,NULL);legacy_alloc_note("gpu_stream",STREAM_VERTICES*52);if(gpu_stream_owner)*gpu_stream_owner=gpu_stream_;}
 return gpu_stream_;
}
#if SHO_VRW
static void vrw_platform_boot(void);   /* vrw_present.inc */
#endif
void game_renderer_init(void){
 boot212_at=sceKernelGetProcessTimeWide();
#if SHO_VRW
 /* step 2 of the memory plan (2026-11-14): with the Vita RenderWare driver the old renderer is
  * not started (GXM, ngx, present127, render155, resident93, prim161, selftests: 87 MB of
  * memory, 33 MB of CDRAM); its HLE render backend is not registered either (GE lists go to the
  * sink, vrw_oldpath.c). The Vita backend (vrw_gxm/) starts instead. */
 log_file=stderr;vrw_platform_boot();boot212("vrw_platform");return;
#endif
 {const char *v=getenv("SHO_TEXTURE_VERSIONS110");texture_versioning110_enabled=!v||atoi(v)!=0;}
 log_file=stderr;init_gxm();boot212("init_gxm");r16_available=1;   /* mem1: texture_pool, gpu_stream, sho_vertex_cpu on first use */
 sho_light_config(&light_plan);
 {const char *v=getenv("SHO_LIGHT254");int on=!v||atoi(v)>0;light_plan.gpu_clear=on;light254_front_skip=on;}
 {const char *v=getenv("SHO_PROBE255");probe255_on=!v||atoi(v)>0;}
 /* 256 rejected on device (p256): truck 86 -> 117 ms, beam misplaced. Opt-in. */
 {const char *v=getenv("SHO_LIGHT256");light_plan.cookie_on=v&&atoi(v)>0;}
 boot212("staging");if(sho_selftests_on())thread_clock_calibrate();boot212("clock_calibrate");
 /* Hardware check of the exact API used for live copies, including pitched
    offsets and untouched pixels. It runs once, never in the FPS interval.
    boot1: debug only (selftests.txt); the transfer API is the console's. */
 if(sho_selftests_on()){
 unsigned saved_blocks=nb;uint32_t *src=alloc_gpu(4096,0,0,NULL),*dst=alloc_gpu(4096,0,0,NULL);
 uint32_t pattern[64],result[64];for(unsigned k=0;k<64;k++)pattern[k]=0xA0000000u|k*0x010203u;
 memcpy(src,pattern,sizeof pattern);transfer_copy(dst,8,1,2,src,8,2,1,4,3);
 memcpy(result,dst,sizeof result);unsigned errors=0;
 for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++){
  uint32_t expected=x>=1&&x<5&&y>=2&&y<5?pattern[(y-1)*8+x+1]:0;
  if(result[y*8+x]!=expected)errors++;
 }
 fprintf(stderr,"GPU TRANSFER SELFTEST errors=%u copied=12 checked=64 pitched_offsets=1\n",errors);
 if(errors)game_fatal("GPU transfer selftest",errors);
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 transfer_us=transfer_count=0;
 }
 boot212("transfer_selftest");unsigned draw_errors=renderer_draw_selftest();boot212("draw_selftest");
 unsigned r16_errors=renderer_r16_selftest();boot212("r16_selftest");
 render155_init();boot212("render155_init");
 unsigned packet_errors;
 if(!sho_selftests_on()){packet_errors=0;   /* boot1 known answer: LIVE PACKET SELFTEST20 errors=0 on the console */
  fprintf(stderr,"RENDER155 GXM GATE errors=0 known_answer=1 packet_selftest=0\n");
 }else if(render155_started){render155_publish(0,0,2);render155_join();packet_errors=render155_stats.probe_errors;
  fprintf(stderr,"RENDER155 GXM GATE errors=%u existing_packet_selftest_on_consumer=1 main_context_resumes_for_copy_gate=1\n",packet_errors);
  memset(&render155_stats,0,sizeof render155_stats);
 }else packet_errors=renderer_packet_selftest();
 boot212("packet_selftest");copy_program_init();boot212("copy_program");alias171_init();boot212("alias171");derived_view_init();boot212("derived_view");gpu_ram_copy_init();boot212("gpu_ram_copy");shared_storage_gate();boot212("shared_storage");unsigned copy_errors=renderer_copy_selftest();boot212("copy_selftest");
 stencil_bridge_init();boot212("stencil_bridge");if(sho_selftests_on())fb216_gate();boot212("fb216_gate");   /* boot1: FB216 is a study gate, used_by_renderer=0 */
 /* Collect both paths' evidence before stopping; a known failed renderer must
    not silently launch the game and spend minutes presenting a black frame. */
 if((draw_errors||r16_errors||packet_errors||copy_errors)&&sho_vita3k_mode())
  fprintf(stderr,"VITA3K SELFTESTS draw=%u r16=%u packet=%u copy=%u continue=1\n",draw_errors,r16_errors,packet_errors,copy_errors);
 else if(draw_errors||r16_errors||packet_errors||copy_errors)game_fatal("GXM live R16/draw/packet/copy hardware selftests",draw_errors+r16_errors+packet_errors+copy_errors);
 unsigned model_errors=renderer_model_selftest();int requested_model=1;boot212("model_selftest");
 sprite79_init();if(sho_selftests_on())sprite79_selftest();else{sprite79_ready=1;fprintf(stderr,"SPRITE79 SELFTEST errors=0 known_answer=1\n");}boot212("sprite79");
 resident93_init();boot212("resident93_init");
 resident93_selftest();boot212("resident93_selftest");
 if(resident_gpu93){weighted109_init();if(sho_selftests_on())weighted109_selftest();else{weighted_enabled109=1;fprintf(stderr,"GPU WEIGHTED109 SELFTEST errors=0 enabled=1 known_answer=1\n");}
  {const char *weighted=getenv("SHO_WEIGHTED109");if(weighted&&!atoi(weighted))weighted_enabled109=0;}}
 boot212("weighted109");renderer_proof88_selftest();boot212("proof88");
 {extern unsigned sho_ge_decode89_selftest(void);sho_ge_decode89_selftest();}boot212("decode89");
 FILE *model_setting=fopen("ux0:data/sho_native/model_gpu.txt","r");if(model_setting){int value;if(fscanf(model_setting,"%d",&value)==1)requested_model=value!=0;fclose(model_setting);}
 model_enabled=requested_model&&!model_errors;
 FILE *mixed_setting=fopen("ux0:data/sho_native/mixed_gpu.txt","r");if(mixed_setting){int value;if(fscanf(mixed_setting,"%d",&value)==1)mixed_enabled=value!=0;fclose(mixed_setting);}
 mixed_enabled=mixed_enabled&&model_enabled;
 unsigned early_errors=sho_selftests_on()?sho_ge_early43_selftest():0;int early_requested=1;boot212("early43");   /* boot1: CPU proof of the emitter, known answer 0 */
 FILE *early_setting=fopen("ux0:data/sho_native/early_clip.txt","r");if(early_setting){int value;if(fscanf(early_setting,"%d",&value)==1)early_requested=value!=0;fclose(early_setting);}
 sho_ge_early43_configure(early_requested&&!early_errors);
 {extern void sho_owned161_sho_ge_early43_configure(int);sho_owned161_sho_ge_early43_configure(early_requested&&!early_errors);}
 fprintf(stderr,"GE EARLY CONFIG43 requested=%d enabled=%d selftest_errors=%u exact_GE=1 scope=PRIM position_cache_entries=1024 fragment=frozen24\n",early_requested,early_requested&&!early_errors,early_errors);
 fprintf(stderr,"GPU MIXED CONFIG42 enabled=%d max_vertices=%u vertex_tag=per_triangle PRIM_state=immutable feedback_alias=old_path guest_read_barrier=1\n",mixed_enabled,MIXED_VERTICES);
 fprintf(stderr,"GPU MODEL CONFIG41 requested=%d enabled=%d selftest_errors=%u scope=diffuse_directional_point_UVgen_R16_interior CPU_clip_fallback=1 CPU_skin_morph=1 fragment=frozen24\n",requested_model,model_enabled,model_errors);
 if(psp_render_register(&backend)||psp_render_select(backend.name))game_fatal("renderer register",0);
 memset(&submit123,0,sizeof submit123);
 memset(end124,0,sizeof end124);end124_count=0;end124_overflow=0;
 psp_mem_set_vram_access_observer(access_memory,PSP_VRAM_BASE,PSP_VRAM_BASE+PSP_VRAM_SIZE);
 resident_front_bank161=resident_bank93;
 boot212("register");render161_init();boot212("render161_init");
 perf=fopen("ux0:data/sho_native/frame.csv","w");if(perf){fprintf(perf,"frame,time_us,frame_ms,fps,submit_ms,finish_wait_ms,draws,readbacks,uploads,targets,gpu_alloc_bytes\n");fflush(perf);
  {extern int sho_log_async_file(FILE*,const char*);int rc=sho_log_async_file(perf,"ux0:data/sho_native/frame.csv");fprintf(stderr,"LOG143 frame.csv async=%d\n",rc==0);}}
 stream_copy_us=stream_copy_bytes=stream_copy_calls=0;
 boot212("frame_csv");present127_init();boot212("present127");probe187_init();boot212("probe187");fog191_init();boot212("fog191");region197_init();boot212("region197");
 copy148_selftest();boot212("copy148");d216_init();
 last_report=last_frame=sceKernelGetProcessTimeWide();fprintf(stderr,"GXM LIVE READY scale=2 light=forward shadow=R16-GR88 CPU_vertex=1 CPU_triangle_packets=768 cached_CPU_stream=1 GPU_bulk_stream=1 GE_sum32=1 pipeline=proven24 affine=1 zero_beam=1 FIXA=1 short_additive=1 CDRAM=1 packets=1 prepass=1 DS=conservative-live\n");
}
/* The executor reads the game's own memory, not the render thread's captured spans. */
#pragma push_macro("psp_mem_ptr")
#undef psp_mem_ptr
#pragma push_macro("psp_mem_read_ptr")
#undef psp_mem_read_ptr
#pragma push_macro("psp_mem_range_generation")
#undef psp_mem_range_generation
#pragma push_macro("psp_render_decode_level_padded")
#undef psp_render_decode_level_padded
#include "ngx.inc"   /* Claude 310: the native GU executor (shadow) */
#include "vrw_present.inc"   /* N2: the Vita RenderWare driver's frame (SHO_VRW dev builds) */
#pragma pop_macro("psp_mem_ptr")
#pragma pop_macro("psp_mem_read_ptr")
#pragma pop_macro("psp_mem_range_generation")
#pragma pop_macro("psp_render_decode_level_padded")
static void game_present_body(uint32_t addr,uint32_t stride,uint32_t format);
/* Claude 142: wall time of present segments (diagnostic, printed each report). */
static uint64_t p142_at,p142_us[10],p142_max[10],p142_frames;
#define P142(k) do{const uint64_t n142=sceKernelGetProcessTimeWide();const uint64_t d142=n142-p142_at;p142_us[k]+=d142;if(d142>p142_max[k])p142_max[k]=d142;p142_at=n142;}while(0)
/* 00.26 profiler phases inside present: 3 other, 4 import rows, 5 display
 * copy, 6 HUD + display output. GE list 1 and GXM Finish 2 stay as before. */
extern void sho_rw115_report(unsigned long long);
extern void sho_mesh117_report(unsigned long long);
extern void sho_gu118_report(unsigned long long);
#if SHO_NATIVE_INTRO
#include "native_intro_gpu.inc"
#endif
void game_present(uint32_t addr,uint32_t stride,uint32_t format){
#if SHO_VRW
 (void)addr;(void)stride;(void)format;vrw_old_present();return;   /* N2 dev: the Vita RW driver presents (and polls input) */
#endif
 if(frame_record_state==1){frame_record_state=2;fprintf(stderr,"VITARECORD end draws=%llu\n",frame_record_n);}
 else if(frame_record_state==-1){frame_record_state=1;fprintf(stderr,"VITARECORD begin\n");}
 gpu_ram_copy_poll();
 static int async_ready161;
 uint64_t input_at=sceKernelGetProcessTimeWide();game_input_tick();
 input_tick_us+=sceKernelGetProcessTimeWide()-input_at;
#if SHO_NATIVE_INTRO
 if(native_intro_gpu_present())return;
#endif
 extern uint64_t origins_movie_frames(void);extern uint32_t sho_leaf_on;
 extern volatile int sho_native_display;
 if(async_ready161 && sho_prim161_front_enabled() && !sho_snapshot_request &&
    !origins_movie_active() && !sho_native_display &&
    format<=3 && canonical(addr)>=PSP_VRAM_BASE && (uint64_t)canonical(addr)+(uint64_t)stride*272u*(format==3?4u:2u)<=PSP_VRAM_BASE+PSP_VRAM_SIZE){
#if SHO_NATIVE_PRESENT_WAIT
  /* No front descriptor, bank pointer or overlay scope is held across this
     scheduler wait. LIGHT/FINISH/new publications remain ordered normally. */
  render155_wait_before_present();
  if(sho_snapshot_request||origins_movie_active()||sho_native_display||!sho_prim161_front_enabled())goto synchronous_present161;
#endif
  sho_prim161_present next={.address=addr,.stride=stride,.format=format,
    .pc=render161_watch_pc(),.leaf=sho_leaf_on,.movies=origins_movie_frames()};
  overlay213_rec=&next;game_debug_draw();overlay213_rec=NULL;
  if(next.overlay_ops<=SHO_OVERLAY213_OPS&&
     sho_prim161_front_present(&next)){wall44_present199(stderr,1,0);return;}
  if(next.overlay_ops>SHO_OVERLAY213_OPS&&!overlay213_fallbacks++)fprintf(stderr,"OVERLAY213 fallback ops=%u synchronous_present=1\n",next.overlay_ops);
 }
#if SHO_NATIVE_PRESENT_WAIT
synchronous_present161:
#endif
 sho_prim161_front_drain();render155_join();
 WALL44_SCOPE(W44_PRESENT,0);
 const uint32_t prof_prev=sho_prof_ge;sho_prof_ge=SHO_PROF_PRESENT;
 game_present_body(addr,stride,format);
 sho_prof_ge=prof_prev;
 /* Native array draws no longer train the old CPU geometry/residency path. */
 async_ready161=present127_enabled && frame_count>30 && sho_prim161_front_enabled();
 wall44_present199(stderr,0,origins_movie_active());

}
static void game_present_body(uint32_t addr,uint32_t stride,uint32_t format){
 game_watch_note(SHO_W_PRESENT,addr,render161_watch_pc());
 extern uint64_t origins_movie_frames(void);
 extern int origins_movie_active(void);
 extern int origins_movie_asset_index(void);
 extern unsigned origins_movie_local_frame(void);
 static uint64_t displayed_draws=UINT64_MAX,displayed_movie=UINT64_MAX;
 p142_at=sceKernelGetProcessTimeWide();
 if(!present127_enabled)complete();else end_scene();
 P142(0);uint64_t movies=render161_presenting?render161_present.movies:origins_movie_frames();
 /* 00.82: a native movie owns the display; keep input, show nothing. */
 if(ngx_exclusive_movie_frame())return;
 /* Origins calls SetFrameBuf twice per rendered frame. Count new content. */
 uint64_t content_draws=draw_count;
 /* Cold/synchronous native frames also advance with zero legacy draws.
    Keep their identity separate from the asynchronous completion tickets. */
 if(ngx_show)
  content_draws=UINT64_C(0x8000000000000000)|ngu_publication_serial();
#if SHO_NGX_DEBUG_FAST || SHO_NGX_CPU_BYPASS
 /* Native-only jobs intentionally do not increment legacy draw_count. */
 if(render161_presenting)content_draws=render161_batch.ticket;
#endif
 if(displayed_draws==content_draws&&displayed_movie==movies)return;
 displayed_draws=content_draws;displayed_movie=movies;
 uint64_t now=sceKernelGetProcessTimeWide(),interval163=now-last_frame;frame_ms=interval163/1000.;last_frame=now;frame_count++;
 if(render161_presenting)cadence163_frame(interval163);
 if(!render161_presenting&&sho_snapshot_request){
  /* Claude 130: on request, every target (GPU copy, RGB + alpha) after a full
     drain, the guest's display registers, and a two-frame trace from here. */
  sho_snapshot_request=0;WALL44_SCOPE(W44_REPORT,0);complete();
  uint64_t capture_at=sceKernelGetProcessTimeWide();
  fprintf(stderr,"SNAPSHOT130 frame=%llu display=%08X stride=%u format=%u movie=%d targets=%u\n",(unsigned long long)frame_count,addr,stride,format,origins_movie_active(),nt);
  sho_at_targets();
  for(unsigned k=0;k<nt;k++)if(targets[k].addr!=SG_SHADOW){char label[48];snprintf(label,sizeof label,"snap130-%08X",targets[k].addr);pixel_snapshot_alpha(label,(unsigned)frame_count,targets[k].pixels,targets[k].w,targets[k].h,(targets[k].w+7)&~7,1);}
  fprintf(stderr,"SNAPSHOT130 done total_us=%llu\n",(unsigned long long)(sceKernelGetProcessTimeWide()-capture_at));
  sho_at_arm();
 }
 P142(1);p142_frames++;if(!render161_presenting){sho_at_present(frame_count,!origins_movie_active()&&resident_active93>=96);
 if(homogeneous96_calls||homogeneous96_rejected)fprintf(stderr,"PERF HOMOGENEOUS96 frame=%llu mode=%u enabled=%d batches=%llu source_vertices=%llu merges=%llu rejected=%llu CPU_decode_skin_retained=1 GPU_clip=1\n",(unsigned long long)frame_count,resident_mode93,homogeneous96_enabled,(unsigned long long)homogeneous96_calls,(unsigned long long)homogeneous96_vertices,(unsigned long long)homogeneous96_merges,(unsigned long long)homogeneous96_rejected);
 homogeneous96_calls=homogeneous96_vertices=homogeneous96_merges=homogeneous96_rejected=0;
 if(indexed99_vertices)fprintf(stderr,"PERF INDEXED99 frame=%llu mode=%u stored_vertices=%llu expanded_reference_vertices=%llu index_bytes=%llu pack_ms=%.3f bytes_saved_before_indices=%llu\n",(unsigned long long)frame_count,resident_mode93,(unsigned long long)indexed99_vertices,(unsigned long long)indexed99_expanded,(unsigned long long)indexed99_index_bytes,indexed99_pack_us/1000.,(unsigned long long)((indexed99_expanded-indexed99_vertices)*52));
 indexed99_pack_us=indexed99_vertices=indexed99_expanded=indexed99_index_bytes=0;
 P142(2);resident93_frame(frame_count,now,frame_ms);}P142(3);
 static uint64_t native_path_frames,native_path_owned,native_path_legacy_us,native_path_interval_us,native_path_wait_us;
 native_path_frames++;native_path_interval_us+=interval163;
 int native_attempted=ngx_show;
 uint64_t native_wait_at=sceKernelGetProcessTimeWide();
 int native_owned=ngx_present_owned(addr);
 native_path_wait_us+=sceKernelGetProcessTimeWide()-native_wait_at;
 native_path_owned+=native_owned;
 target *t=NULL;unsigned cropx=0,cropy=0,bpp=format==3?4:2;
 int asynchronous127=0;uint32_t *saved_display127=display_mem;
 if(native_owned&&ngx_async_queued){asynchronous127=1;display_mem=present127_overlay();}   /* P7: HUD rows into the slot overlay */
 uint64_t legacy_present_at=sceKernelGetProcessTimeWide();
 if(!native_owned){ /* A valid native output replaces the whole old display import/conversion/copy. */
 int owner170=0,owner170_dirty=0;unsigned owner170_y=0,owner170_x=0;target *owner170_t=NULL;
 for(unsigned i=0;i<nt;i++)if(targets[i].addr!=SG_SHADOW&&live_info[i].fmt==(int)format&&live_info[i].stride==stride&&canonical(addr)>=targets[i].addr){
  unsigned x,y;
  if(sho_display_crop(targets[i].addr,canonical(addr),stride,bpp,targets[i].gw,targets[i].gh,&x,&y)){
   const target_info *li=&live_info[i];
   const int dirty=li->dirty&&li->y0<(int)(y+272)&&li->y1>(int)y&&li->x0<(int)(x+480)&&li->x1>(int)x;
   if(sho_display_better(owner170,owner170_dirty,owner170_y,dirty,y)){owner170=1;owner170_dirty=dirty;owner170_y=y;owner170_t=&targets[i];owner170_x=x;}
   if(!present170_enabled){t=&targets[i];cropx=x*scale;cropy=y*scale;}
  }
 }
 if(present170_enabled&&owner170){t=owner170_t;cropx=owner170_x*scale;cropy=owner170_y*scale;}
 else if(owner170&&t!=owner170_t)a169_owner170_differs++;
 if(owner170)a169_owner170_presents++;
 P142(4);uint64_t copy_at=sceKernelGetProcessTimeWide();
 asynchronous127=present127_enabled&&t&&frame_count>30&&!origins_movie_active()&&!ngx_show;
 if(present127_enabled&&!asynchronous127)complete(); /* legacy stream reuse still needs its full barrier */
 if(t){
  sho_at(AT_PRESENT,0,t->addr,(int)(cropy/scale),(int)(cropy/scale+272),(int)(cropx/scale),(int)(cropx/scale+480),addr,stride,format,0);
  int fused148=asynchronous127&&(copy150_present(t,cropx,cropy)||(scale==2&&copy148_present(t,cropx,cropy)));   /* copy148 is 960x544-only */
  for(unsigned i=0;i<nt;i++)if(targets[i].addr!=SG_SHADOW)a169_present_note(targets[i].addr,&live_info[i]);
  const uint64_t present169=sceKernelGetProcessTimeWide();
  sho_prof_ge=SHO_PROF_PRESENT_IMPORT;if(!fused148)import_target_rows(t,cropy/scale,cropy/scale+272);sho_prof_ge=SHO_PROF_PRESENT;
  a169_present_done(frame_count,sceKernelGetProcessTimeWide()-present169,frame_count>300&&!origins_movie_active());
  copy_at=sceKernelGetProcessTimeWide();
  int pitch=(t->w+7)&~7;
  if(asynchronous127){if(!fused148)present127_copy(t,pitch,cropx,cropy);display_mem=present127_overlay();}
  else{complete();sho_prof_ge=SHO_PROF_PRESENT_COPY;transfer_copy(display_mem,1024,0,0,t->pixels,pitch,cropx,cropy,480*scale,272*scale);if(scale==1)present89_expand2(display_mem);sho_prof_ge=SHO_PROF_PRESENT;}
 }else{
  access_memory(addr,stride*272*(format==3?4:2));unsigned bpp=format==3?4:2;
  copy_at=sceKernelGetProcessTimeWide();
  inside_access++;
  for(unsigned y=0;y<272;y++){const unsigned char *row=psp_mem_ptr(addr+y*stride*bpp,480*bpp);for(unsigned x=0;x<480;x++){uint32_t q=0;if(row)memcpy(&q,row+x*bpp,bpp);q=unpack_rgba(q,format);display_mem[(y*2)*1024+x*2]=display_mem[(y*2)*1024+x*2+1]=display_mem[(y*2+1)*1024+x*2]=display_mem[(y*2+1)*1024+x*2+1]=q;}}
  inside_access--;
 }
 display_copy_us+=sceKernelGetProcessTimeWide()-copy_at;P142(5);
 native_path_legacy_us+=sceKernelGetProcessTimeWide()-legacy_present_at;
 if(!native_attempted)ngx_present(addr); /* Poll the comparison switch once; do not consume a second native frame. */
 }else P142(5);
 if(frame_count<=6)fprintf(stderr,"DISPLAY SOURCE frame=%llu address=%08X stride=%u format=%u target=%08X crop=%u/%u guest_dimensions=%u/%u\n",(unsigned long long)frame_count,addr,stride,format,t?t->addr:0,cropx,cropy,t?t->gw:0,t?t->gh:0);
 /* bug7d: the automatic display/target snapshots at frames 5 and 30 wrote PPMs to the memory card
  * on the game thread during the KONAMI logo (bug7c: 240 ms and 104 ms freezes). Opt-in only. */
 if(!render161_presenting&&SHO_BOOT_PIXEL_SNAPSHOTS&&(frame_count==5||frame_count==30)){
  WALL44_SCOPE(W44_REPORT,0);
  uint64_t capture_at=sceKernelGetProcessTimeWide();
  pixel_snapshot("display",(unsigned)frame_count,display_mem,960,544,1024,2);
  for(unsigned k=0;k<nt;k++)if(targets[k].addr!=SG_SHADOW){char label[48];snprintf(label,sizeof label,"target-%08X",targets[k].addr);pixel_snapshot(label,(unsigned)frame_count,targets[k].pixels,targets[k].w,targets[k].h,(targets[k].w+7)&~7,scale);}
  fprintf(stderr,"PIXEL SNAPSHOT total_us=%llu\n",(unsigned long long)(sceKernelGetProcessTimeWide()-capture_at));
 }
 static uint64_t native_cost_report_at;
 if(now-native_cost_report_at>=1000000){native_cost_report_at=now;
  {double d=native_path_frames?1000.*native_path_frames:1.;
   fprintf(stderr,"PERF NATIVE_PATH frame=%llu frames=%llu native_owned=%llu legacy_present=%llu frame_ms=%.3f native_present_inclusive_ms=%.3f legacy_present_ms=%.3f native_frames_total=%llu repeats_total=%llu async_consumer=%d guest_GU_retained=1 GE_control_walk_retained=1 old_GPU_draws_suppressed_after_native_output=1\n",
    (unsigned long long)frame_count,(unsigned long long)native_path_frames,(unsigned long long)native_path_owned,
    (unsigned long long)(native_path_frames-native_path_owned),native_path_interval_us/d,native_path_wait_us/d,native_path_legacy_us/d,
    (unsigned long long)ngx_stat[7],(unsigned long long)ngx_repeats,render161_presenting);
#if SHO_NATIVE_PRESENT_WAIT
   fprintf(stderr,"PERF NATIVE_PRESENT_WAIT frame=%llu parks_total=%u off_token_ms_total=%u fallback_total=%u completion_generation=%u GPU_fences_retained=1 queue_mutation_while_parked=0\n",
    (unsigned long long)frame_count,atomic_load_explicit(&present_wait_parks,memory_order_relaxed),
    atomic_load_explicit(&present_wait_off_ms,memory_order_relaxed),atomic_load_explicit(&present_wait_fallbacks,memory_order_relaxed),
    atomic_load_explicit(&present_wait_completed,memory_order_acquire));
#endif
   native_path_frames=native_path_owned=native_path_interval_us=native_path_wait_us=native_path_legacy_us=0;
   for(unsigned lamp=0;lamp<2;lamp++){ngx_cost_period *p=&ngx_cost[lamp];if(!p->frames)continue;double den=1000.*p->frames;
    fprintf(stderr,"PERF NGX_COST frame=%llu lamp=%s frames=%llu captures=%llu total_ms=%.3f texture_ms=%.3f vertex_ms=%.3f draw_inclusive_ms=%.3f finish_ms=%.3f show_ms=%.3f draw_includes_texture_vertex=1\n",
     (unsigned long long)frame_count,lamp?"ON":"OFF",(unsigned long long)p->frames,(unsigned long long)p->captures,
     p->total/den,p->tex/den,p->vtx/den,p->draw/den,p->finish/den,p->show/den);memset(p,0,sizeof *p);}}
 }
 if(!render161_presenting&&now-last_report>=1000000){WALL44_SCOPE(W44_REPORT,0);sho_prof_ge=SHO_PROF_PERF_REPORT;static uint64_t previous_frames;fps=(frame_count-previous_frames)*1000000./(now-last_report);previous_frames=frame_count;last_report=now;
  fprintf(stderr,"PERF CPU21 frame=%llu GE_run_clocks=%llu vertex_sample_run_clocks=%llu vertex_sample_wall_us=%llu vertex_samples=%llu clock_errors=%u stream_copy_ms=%.3f stream_copy_bytes=%llu stream_copy_calls=%llu hud_ms=%.3f display_present_ms=%.3f input_tick_ms=%.3f CPU_staging=cached GPU_stream=uncached_mapped timer_sampling=1_of_16\n",(unsigned long long)frame_count,(unsigned long long)ge_list_clocks,(unsigned long long)vertex_sample_clocks,(unsigned long long)vertex_sample_us,(unsigned long long)vertex_samples,thread_clock_errors,stream_copy_us/1000.,(unsigned long long)stream_copy_bytes,(unsigned long long)stream_copy_calls,hud_us/1000.,display_present_us/1000.,input_tick_us/1000.);
  ge_list_clocks=vertex_sample_clocks=vertex_sample_us=vertex_samples=stream_copy_us=stream_copy_bytes=stream_copy_calls=0;
  hud_us=display_present_us=input_tick_us=0;
  for(unsigned p=0;p<2;p++)fprintf(stderr,"PERF VERTEX121_SCHED frame=%llu path=%s samples=%llu wall_us=%llu run_clocks_raw=%llu thread_preemptions=%llu releases=%llu migrations=%llu info_fail=%llu sample_period=16 raw_units=1\n",
   (unsigned long long)frame_count,p?"model":"cpu",(unsigned long long)vertex121[p].samples,(unsigned long long)vertex121[p].wall_us,(unsigned long long)vertex121[p].raw_clocks,
   (unsigned long long)vertex121[p].preempt,(unsigned long long)vertex121[p].release,(unsigned long long)vertex121[p].migrations,(unsigned long long)vertex121[p].info_fail);
  memset(vertex121,0,sizeof vertex121);
  game_watch_cpu_report(frame_count);
  {unsigned long long q90[1];extern void sho_ge_retry90_report(unsigned long long[1]);sho_ge_retry90_report(q90);
   fprintf(stderr,"PERF RETRY90 frame=%llu mode=%u vertices=%llu original_decode_pinned=1 game87_pinned=1 projection88_pinned=1 exact_fog_light_screen=1\n",(unsigned long long)frame_count,sho_local85_mode,q90[0]);}
  sho_retire200_report(frame_count);report_core_idle_share(frame_count);
  sho_early101_report(frame_count);
  sho_rw115_report(frame_count);
  sho_mesh117_report(frame_count);
  sho_gu118_report(frame_count);
  sho_early43_stats early;sho_ge_early43_report(&early);
  {extern void sho_insn_report(unsigned long long);sho_insn_report((unsigned long long)frame_count);}
  fprintf(stderr,"PERF EXPAND72 frame=%llu neon_rows=%llu enabled=%d\n",(unsigned long long)frame_count,(unsigned long long)expand72_rows,sho_expand72_ok);expand72_rows=0;
  fprintf(stderr,"PERF XFER71 frame=%llu transfers=%llu discarded_targets=%llu discarded_rows=%llu kept_readback=%llu\n",(unsigned long long)frame_count,(unsigned long long)xfer71_calls,(unsigned long long)xfer71_discards,(unsigned long long)xfer71_rows,(unsigned long long)xfer71_kept);xfer71_calls=xfer71_discards=xfer71_kept=xfer71_rows=0;
  {extern void sho_vfpu_c_report(unsigned long long);sho_vfpu_c_report((unsigned long long)frame_count);}
  {extern void sho_matrix105_report(unsigned long long);sho_matrix105_report((unsigned long long)frame_count);}
  {extern void sho_matrix106_report(unsigned long long);sho_matrix106_report((unsigned long long)frame_count);}
  {extern void sho_matrix107_report(unsigned long long);sho_matrix107_report((unsigned long long)frame_count);}
  {extern void sho_fpu68_report(FILE*,unsigned long long);sho_fpu68_report(stderr,(unsigned long long)frame_count);}
  weighted109_report((unsigned long long)frame_count);
  const unsigned sho_geometry_report_mode88=sho_local85_mode;
  {extern void sho_ge_vertex108_report(unsigned long long,unsigned);sho_ge_vertex108_report((unsigned long long)frame_count,sho_geometry_report_mode88);}
  {extern void sho_ge_modelcache119_report(uint64_t*);uint64_t q[4];sho_ge_modelcache119_report(q);
   fprintf(stderr,"PERF MODELCACHE119 frame=%llu calls=%llu dense_batches=%llu hits=%llu decodes=%llu slots=256 lifetime=PRIM\n",(unsigned long long)frame_count,(unsigned long long)q[0],(unsigned long long)q[1],(unsigned long long)q[2],(unsigned long long)q[3]);}
  {extern void sho_ge_geo120_report(unsigned long long);extern void sho_ge_geo122_report(unsigned long long);sho_ge_geo120_report((unsigned long long)frame_count);sho_ge_geo122_report((unsigned long long)frame_count);}
  {extern void sho_ge_decode89_report(unsigned long long*,double*);unsigned long long q[12];double ms[6];sho_ge_decode89_report(q,ms);
   fprintf(stderr,"PERF DECODE89 frame=%llu mode=%llu calls=%llu hits=%llu vertices=%llu checks=%llu mismatches=%llu enabled=%llu cache_bytes=%llu gather_ms=%.3f kernel_cache_ms=%.3f notes_ms=%.3f reference_plain_ms=%.3f reference_skin_ms=%.3f span_ms=%.3f reference_plain_vertices=%llu reference_skin_vertices=%llu projection88_pinned=1 game87_pinned=1 raw_bytes_compared=1\n",(unsigned long long)frame_count,q[9],q[0],q[1],q[2],q[3],q[4],q[5],q[6],ms[0],ms[1],ms[2],ms[3],ms[4],ms[5],q[10],q[11]);}

  {extern void sho_local85_report(uint64_t);sho_local85_report(frame_count);}
  {extern void sho_geometry_slide63_counts(unsigned long long out[2]);unsigned long long q[2];sho_geometry_slide63_counts(q);
   fprintf(stderr,"PERF STACK63 frame=%llu bulk=%llu fallback=%llu exact_stamps=1\n",(unsigned long long)frame_count,q[0],q[1]);}
  {extern void sho_geometry_rows62_counts(unsigned long long out[2]);unsigned long long q[2];sho_geometry_rows62_counts(q);
   fprintf(stderr,"PERF GEO62 frame=%llu bitrows=%llu generic_rows=%llu exact_mask=1\n",(unsigned long long)frame_count,q[0],q[1]);}
  {extern void sho_ge_clip66_report(unsigned long long out[5]);unsigned long long q[5];sho_ge_clip66_report(q);
   fprintf(stderr,"PERF CLIP66 frame=%llu fast=%llu fallback=%llu checks=%llu mismatches=%llu enabled=%llu\n",(unsigned long long)frame_count,q[0],q[1],q[2],q[3],q[4]);}
  {extern void sho_ge_retry61_report(unsigned long long out[2]);unsigned long long q[2];sho_ge_retry61_report(q);
   fprintf(stderr,"PERF RETRY61 frame=%llu lookups=%llu hits=%llu exact_attributes=1 PRIM_local=1\n",(unsigned long long)frame_count,q[0],q[1]);}
  {extern void sho_ge_skin59_report(unsigned long long out[6],double diff[3]);unsigned long long q[6];double d[3];sho_ge_skin59_report(q,d);
   fprintf(stderr,"PERF SKIN59 frame=%llu float=%llu checked=%llu exact_other=%llu mismatches=%llu nonfinite=%llu enabled=%llu max_abs=%.3g max_rel=%.3g max_normal=%.3g\n",(unsigned long long)frame_count,q[0],q[1],q[2],q[3],q[4],q[5],d[0],d[1],d[2]);}
  {extern void sho_ge_vtx57_report(unsigned long long out[20]);unsigned long long q[20];sho_ge_vtx57_report(q);
   fprintf(stderr,"PERF VTX57 frame=%llu batches=%llu null_span_batches=%llu null_span_vertices=%llu plain_vertices=%llu blended_vertices=%llu blended_misses=%llu source_vertices=%llu morph_vertices=%llu region_ram=%llu region_vram=%llu region_other=%llu prims=%llu prims_out=%llu verts=%llu verts_out=%llu uv_float=%llu verts_out_blended=%llu skip58_prims=%llu skip58_verts=%llu skip58_checked=%llu\n",(unsigned long long)frame_count,q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7],q[8],q[9],q[10],q[11],q[12],q[13],q[14],q[15],q[16],q[17],q[18],q[19]);}
  fprintf(stderr,"PERF EARLY43 frame=%llu calls=%llu input_vertices=%llu retained_vertices=%llu clip_calculations=%llu clip_hits=%llu screen_calculations=%llu screen_hits=%llu matrix_calculations=%llu prepare_inclusive_ms=%.3f keep=%llu split_keep=%llu nonfinite_keep=%llu eye_reject=%llu XY_reject=%llu far_reject=%llu depth_reject=%llu near_reject=%llu guard_reject=%llu cull_reject=%llu exact_GE=1 prepare_outside_vertex_batch=1\n",(unsigned long long)frame_count,(unsigned long long)early.calls,(unsigned long long)early.input_vertices,(unsigned long long)early.retained_vertices,(unsigned long long)early.clip_calculations,(unsigned long long)early.clip_hits,(unsigned long long)early.screen_calculations,(unsigned long long)early.screen_hits,(unsigned long long)early.matrix_calculations,early.prepare_ns/1000000.,(unsigned long long)early.triangles[SHO_E43_KEEP],(unsigned long long)early.triangles[SHO_E43_SPLIT],(unsigned long long)early.triangles[SHO_E43_NONFINITE],(unsigned long long)early.triangles[SHO_E43_EYE],(unsigned long long)early.triangles[SHO_E43_XY],(unsigned long long)early.triangles[SHO_E43_FAR],(unsigned long long)early.triangles[SHO_E43_DEPTH],(unsigned long long)early.triangles[SHO_E43_NEAR],(unsigned long long)early.triangles[SHO_E43_GUARD],(unsigned long long)early.triangles[SHO_E43_CULL]);
  for(unsigned i=0;i<end124_count;i++){
   end124_entry *e=&end124[i];if(!e->calls)continue;
   fprintf(stderr,"PERF END124 frame=%llu target=%08X site=%d ds=%d calls=%llu api_ms=%.3f max_call_ms=%.3f samples=%llu sample_api_ms=%.3f run_clocks_raw=%llu preemptions=%llu releases=%llu migrations=%llu info_fail=%llu info_ms=%.3f sample_period=16 raw_units=1 overflow=%llu\n",
    (unsigned long long)frame_count,e->target,e->site,e->ds,(unsigned long long)e->calls,e->us/1000.,e->max_us/1000.,
    (unsigned long long)e->samples,e->sample_us/1000.,(unsigned long long)e->raw_clocks,(unsigned long long)e->preempt,
    (unsigned long long)e->releases,(unsigned long long)e->migrations,(unsigned long long)e->info_fail,e->info_us/1000.,(unsigned long long)end124_overflow);
   fprintf(stderr,"PERF QUEUE125 frame=%llu target=%08X site=%d ds=%d gate=%u calls=%llu prior_busy=%llu prior_clear=%llu busy_api_ms=%.3f clear_api_ms=%.3f before_vertex_pending_sum=%llu before_fragment_pending_sum=%llu after_vertex_pending_sum=%llu after_fragment_pending_sum=%llu current_vertex_done=%llu current_fragment_done=%llu probe_ms=%.3f missed=%llu after_includes_current=1 tracked_live_only=1 nonblocking=1\n",
    (unsigned long long)frame_count,e->target,e->site,e->ds,end125_gate,(unsigned long long)e->calls,
    (unsigned long long)e->prior_busy,(unsigned long long)e->prior_clear,e->busy_us/1000.,e->clear_us/1000.,
    (unsigned long long)e->before_v,(unsigned long long)e->before_f,(unsigned long long)e->after_v,(unsigned long long)e->after_f,
    (unsigned long long)e->current_v,(unsigned long long)e->current_f,e->probe_us/1000.,(unsigned long long)end125_missed);
   *e=(end124_entry){.target=e->target,.site=e->site,.ds=e->ds,.sequence=e->sequence};
  }
  end124_overflow=0;
  fprintf(stderr,"PERF SUBMIT123 frame=%llu calls=%llu empty=%llu nested=%llu outer_ms=%.3f mixed_ms=%.3f batch_ms=%.3f packets_ms=%.3f final_end_ms=%.3f overhead_ms=%.3f begin_calls=%llu begin_inclusive_ms=%.3f ds_end_calls=%llu ds_end_inclusive_ms=%.3f final_end_calls=%llu stages_partition_outer=1 api_totals_overlap_stages=1\n",
   (unsigned long long)frame_count,(unsigned long long)submit123.calls,(unsigned long long)submit123.empty,(unsigned long long)submit123.nested,
   submit123.total/1000.,submit123.mixed/1000.,submit123.batch/1000.,submit123.submitted_packets/1000.,submit123.end/1000.,submit123.overhead/1000.,
   (unsigned long long)submit123.begin_calls,submit123.begin_us/1000.,(unsigned long long)submit123.ds_end_calls,submit123.ds_end_us/1000.,(unsigned long long)submit123.final_end_calls);
  memset(&submit123,0,sizeof submit123);
  fprintf(stderr,"PERF PIPELINE20 frame=%llu packets=%llu affine=%llu alpha_removed=%llu clip_removed=%llu FIXA=%llu short_additive=%llu zero_beam_vertices=%llu prepass_packets=%llu disabled_DS_passes=%llu rejected_vertices=%llu classify_ms=%.3f textures=CDRAM-linear live_DS_store=preserve_future_consumers\n",(unsigned long long)frame_count,(unsigned long long)opt_packets,(unsigned long long)opt_affine,(unsigned long long)opt_alpha_removed,(unsigned long long)opt_clip_removed,(unsigned long long)opt_fixa,(unsigned long long)opt_short,(unsigned long long)opt_zero_vertices,(unsigned long long)opt_prepass_packets,(unsigned long long)opt_ds_disabled,(unsigned long long)opt_rejected_vertices,classify_us/1000.);
  fprintf(stderr,"PERF GPU_MODEL40 frame=%llu enabled=%d queries=%llu accepted_PRIM=%llu decoded_vertices=%llu GPU_vertices=%llu CPU_clip_vertices=%llu culled_vertices=%llu proof_ms=%.3f queue_inclusive_ms=%.3f fallback_inclusive_ms=%.3f count_units=decoded_or_expanded_not_unique wall_times_overlap=1\n",(unsigned long long)frame_count,model_enabled,(unsigned long long)model_queries,(unsigned long long)model_accepted,(unsigned long long)model_decode_vertices,(unsigned long long)model_gpu_vertices,(unsigned long long)model_fallback_vertices,(unsigned long long)model_culled_vertices,model_proof_us/1000.,model_queue_us/1000.,model_fallback_us/1000.);
  fprintf(stderr,"PERF PROOF65 frame=%llu enabled=%d lookups=%llu hits=%llu contexts=%llu checks=%llu mismatches=%llu\n",(unsigned long long)frame_count,sho_proof65_enabled,(unsigned long long)sho_proof65_lookups,(unsigned long long)sho_proof65_hits,(unsigned long long)sho_proof65_contexts,(unsigned long long)sho_proof65_checks,(unsigned long long)sho_proof65_errors);
  fprintf(stderr,"PERF PROOF88 frame=%llu mode=%u enabled=%d lookups=%llu hits=%llu context_hits=%llu context_misses=%llu checks=%llu mismatches=%llu cache_bytes=%u pinned_game_fused87=1 projection_only=1\n",(unsigned long long)frame_count,sho_geometry_report_mode88,sho_enabled88,(unsigned long long)sho_lookups88,(unsigned long long)sho_hits88,(unsigned long long)sho_context_hits88,(unsigned long long)sho_context_misses88,(unsigned long long)sho_checks88,(unsigned long long)sho_errors88,(unsigned)(sizeof sho_contexts88+sizeof sho_vertices88));
  sho_lookups88=sho_hits88=sho_context_hits88=sho_context_misses88=sho_checks88=sho_errors88=0;
  sho_proof65_lookups=sho_proof65_hits=sho_proof65_contexts=sho_proof65_checks=sho_proof65_errors=0;
  fprintf(stderr,"PERF OUT60 frame=%llu offscreen_dropped_vertices=%llu\n",(unsigned long long)frame_count,(unsigned long long)model_offscreen_vertices);model_offscreen_vertices=0;
  model_queries=model_accepted=model_decode_vertices=model_gpu_vertices=model_fallback_vertices=model_culled_vertices=model_proof_us=model_queue_us=model_fallback_us=0;
  fprintf(stderr,"PERF GPU_ADMISSION41 frame=%llu GPU_lit_vertices=%llu GPU_tgen_vertices=%llu GPU_shadow_vertices=%llu",(unsigned long long)frame_count,(unsigned long long)model_lit_vertices,(unsigned long long)model_tgen_vertices,(unsigned long long)model_shadow_vertices);
  static const char *reasons[]={"accept","disabled","clear","flat","texgen","spot_spec","nonfinite"};
  for(unsigned k=0;k<SHO_MODEL_REASON_COUNT;k++){fprintf(stderr," %s_PRIM=%llu %s_input_vertices=%llu",reasons[k],(unsigned long long)model_admission[k],reasons[k],(unsigned long long)model_admission_vertices[k]);model_admission[k]=model_admission_vertices[k]=0;}
  fprintf(stderr," input_units=PRIM_requested_not_unique overlap_times=1\n");model_lit_vertices=model_tgen_vertices=model_shadow_vertices=0;
  fprintf(stderr,"PERF MIXED42 frame=%llu enabled=%d PRIM=%llu chunks=%llu prepares=%llu guest_read_barriers=%llu CPU_vertices=%llu GPU_vertices=%llu prepare_inclusive_ms=%.3f flush_inclusive_ms=%.3f staging_bytes=%u dirty_bounds=tight order=unchanged\n",(unsigned long long)frame_count,mixed_enabled,(unsigned long long)mixed_prims,(unsigned long long)mixed_chunks,(unsigned long long)mixed_prepares,(unsigned long long)mixed_barriers,(unsigned long long)mixed_cpu_vertices,(unsigned long long)mixed_gpu_vertices,mixed_prepare_us/1000.,mixed_flush_us/1000.,mixed.vertices?MIXED_VERTICES*52:0);
  mixed_prims=mixed_chunks=mixed_prepares=mixed_barriers=mixed_cpu_vertices=mixed_gpu_vertices=mixed_prepare_us=mixed_flush_us=0;
  opt_packets=opt_affine=opt_alpha_removed=opt_clip_removed=opt_fixa=opt_short=opt_zero_vertices=opt_prepass_packets=opt_ds_disabled=opt_rejected_vertices=classify_us=0;
  sho_draw138_report(frame_count);
  render155_report(frame_count);render161_report(frame_count);
  fprintf(stderr,"PERF TEXTURE160 frame=%llu deferred=%llu fallback=%llu ordered_consumer=1 row_proof_required=1\n",(unsigned long long)frame_count,(unsigned long long)texture160_deferred,(unsigned long long)texture160_fallback);
  texture160_deferred=texture160_fallback=0;
  fprintf(stderr,"PERF ACCESS158 frame=%llu calls=%llu pending=%llu independent=%llu alias_joins=%llu dependency_checked=1\n",(unsigned long long)frame_count,(unsigned long long)access158_calls,(unsigned long long)access158_pending,(unsigned long long)access158_independent,(unsigned long long)access158_alias_joins);
  access158_calls=access158_pending=access158_independent=access158_alias_joins=0;
  fprintf(stderr,"PERF QUAD139 frame=%llu direct=%llu rejected=%llu boundary_fallback=%llu\n",(unsigned long long)frame_count,(unsigned long long)quad139_direct,(unsigned long long)quad139_rejected,(unsigned long long)quad139_boundary);
  quad139_direct=quad139_rejected=quad139_boundary=0;
  fprintf(stderr,"PERF GE frame=%llu prim_inclusive_ms=%.3f prim_calls=%llu vertex_batch_ms=%.3f vertex_batches=%llu vertices=%llu backend_draw_inclusive_ms=%.3f backend_draw_calls=%llu backend_vertices=%llu list_inclusive_ms=%.3f list_calls=%llu coarse_timing=1 wall_times_overlap=1\n",(unsigned long long)frame_count,ge_prim_ns/1000000.,(unsigned long long)ge_prim_calls,ge_vertex_ns/1000000.,(unsigned long long)ge_vertex_batches,(unsigned long long)ge_vertex_count,live_draw_us/1000.,(unsigned long long)live_draw_calls,(unsigned long long)live_draw_vertices,ge_list_us/1000.,(unsigned long long)ge_list_calls);
  ge_prim_ns=ge_prim_calls=ge_vertex_ns=ge_vertex_batches=ge_vertex_count=live_draw_us=live_draw_calls=live_draw_vertices=0;
  {extern void sho_ge_light_report(uint64_t*,uint64_t*,uint64_t*,int*,uint64_t*);uint64_t lh,lf,lm,lk[4];int lon;sho_ge_light_report(&lh,&lf,&lm,&lon,lk);
   fprintf(stderr,"PERF GELIGHT frame=%llu fast=%llu exact_fallback=%llu mismatches=%llu enabled=%d light_terms directional=%llu point=%llu spot=%llu specular=%llu\n",(unsigned long long)frame_count,(unsigned long long)lh,(unsigned long long)lf,(unsigned long long)lm,lon,(unsigned long long)lk[0],(unsigned long long)lk[1],(unsigned long long)lk[2],(unsigned long long)lk[3]);
   {extern void sho_ge_light_reasons(FILE*,uint64_t);sho_ge_light_reasons(stderr,frame_count);}
   sho_profiler_counts(stderr,frame_count);}
  ge_list_us=ge_list_calls=0;
  fprintf(stderr,"PERF COHERENCE frame=%llu inclusive_ms=%.3f calls=%llu proof_hits=%llu rows_skipped=%llu resolve_inclusive_ms=%.3f resolve_calls=%llu resolve_row_tests=%llu includes_import_export_wait=1\n",(unsigned long long)frame_count,coherence_us/1000.,(unsigned long long)coherence_calls,(unsigned long long)coherence_hits,(unsigned long long)coherence_rows_skipped,resolve_us/1000.,(unsigned long long)resolve_calls,(unsigned long long)resolve_row_tests);
  fprintf(stderr,"PERF PREPARED98 frame=%llu mode=%u own_write_carried=%llu stale_rejected=%llu overlapping_owner_invalidated=1 RAM_write_invalidates=1\n",(unsigned long long)frame_count,resident_mode93,(unsigned long long)prepared98_carried,(unsigned long long)prepared98_rejected);
  prepared98_carried=prepared98_rejected=0;
  coherence_us=coherence_calls=coherence_hits=coherence_rows_skipped=resolve_us=resolve_calls=resolve_row_tests=0;
  fprintf(stderr,"PERF OVERLAP64 frame=%llu pairs=%llu requested_rows=%llu\n",(unsigned long long)frame_count,(unsigned long long)overlap64_pairs,(unsigned long long)overlap64_rows_avoided);
  overlap64_pairs=overlap64_rows_avoided=0;
  fprintf(stderr,"PERF CPU frame=%llu interval_totals_ms import=%.3f export=%.3f texture_decode_upload=%.3f display_copy=%.3f movie_read=%.3f movie_decode=%.3f movie_write=%.3f movie_frames=%llu\n",(unsigned long long)frame_count,import_us/1000.,export_us/1000.,texture_us/1000.,display_copy_us/1000.,movie_read_us/1000.,movie_decode_us/1000.,movie_write_us/1000.,(unsigned long long)movie_profile_count);
  import_us=export_us=texture_us=display_copy_us=movie_read_us=movie_decode_us=movie_write_us=movie_profile_count=0;
  fprintf(stderr,"PERF COPY147 frame=%llu calls=%llu dma_in_ms=%.3f kernel_staging_ms=%.3f dma_out_ms=%.3f nested_backend=1 lanes=3 cached_CPU=1 mapped_DMA_uncached=1\n",(unsigned long long)frame_count,(unsigned long long)copy147_calls,copy147_in_us/1000.,copy147_kernel_us/1000.,copy147_out_us/1000.);
  copy147_calls=copy147_in_us=copy147_kernel_us=copy147_out_us=0;
  fprintf(stderr,"PERF COPY148 frame=%llu deferred=%llu fused=%llu restored=%llu fallback=%llu materialize_ms=%.3f conversion_retained=1 intermediate_shader_removed=%llu\n",(unsigned long long)frame_count,(unsigned long long)lazy148_deferred,(unsigned long long)lazy148_fused,(unsigned long long)lazy148_restored,(unsigned long long)lazy148_fallback,lazy148_us/1000.,(unsigned long long)lazy148_fused);
  fprintf(stderr,"PERF COPY149 frame=%llu export=%llu import=%llu retire=%llu packet_write=%llu draw_write=%llu replace=%llu other=%llu disjoint_draws=%llu\n",
   (unsigned long long)frame_count,(unsigned long long)copy148_reasons[C148_EXPORT],(unsigned long long)copy148_reasons[C148_IMPORT],(unsigned long long)copy148_reasons[C148_RETIRE],(unsigned long long)copy148_reasons[C148_PACKET],(unsigned long long)copy148_reasons[C148_DRAW],(unsigned long long)copy148_reasons[C148_REPLACE],(unsigned long long)copy148_reasons[C148_OTHER],(unsigned long long)copy148_disjoint);
  memset(copy148_reasons,0,sizeof copy148_reasons);copy148_disjoint=0;
  fprintf(stderr,"PERF COPY150 frame=%llu captured=%llu reused=%llu invalid_write=%llu invalid_CPU_access=%llu crop_mismatch=%llu early_conversion=1 pristine_game_target=1 no_source_lifetime_assumption=1\n",(unsigned long long)frame_count,(unsigned long long)copy150_captured,(unsigned long long)copy150_reused,(unsigned long long)copy150_invalid_write,(unsigned long long)copy150_invalid_access,(unsigned long long)copy150_mismatch);
  copy150_captured=copy150_reused=copy150_invalid_write=copy150_invalid_access=copy150_mismatch=0;
  lazy148_deferred=lazy148_fused=lazy148_restored=lazy148_fallback=lazy148_us=0;
  fprintf(stderr,"PERF RESIDENT frame=%llu transfer_interval_ms=%.3f transfers=%llu copy_draws_total=%llu imported_rows=%llu copy_pipeline=%u copy_fallback_interval_ms=%.3f copy_fallback_count=%llu display_copy_includes_transfer=1\n",(unsigned long long)frame_count,transfer_us/1000.,(unsigned long long)transfer_count,(unsigned long long)copy_draw_count,(unsigned long long)import_rows_count,copy_pipeline,copy_fallback_us/1000.,(unsigned long long)copy_fallback_count);
  copy_fallback_us=copy_fallback_count=0;
  fprintf(stderr,"PERF TEXFOOT116 frame=%llu bounded=%llu full=%llu bounded_rows=%llu coverage_flushes=%llu\n",(unsigned long long)frame_count,(unsigned long long)texfoot_bounded,(unsigned long long)texfoot_full,(unsigned long long)texfoot_rows,(unsigned long long)texfoot_flushes);
  texfoot_bounded=texfoot_full=texfoot_rows=texfoot_flushes=0;
  transfer_us=transfer_count=import_rows_count=0;
  fprintf(stderr,"PERF DMAC interval_inclusive_ms=%.3f calls=%llu includes_VRAM_exports=1\n",dmac_us/1000.,(unsigned long long)dmac_count);dmac_us=dmac_count=0;
  fprintf(stderr,"PERF COPYDRAIN frame=%llu drain=%d undrained_copies=%u\n",(unsigned long long)frame_count,copy_drain_on,copy_undrained);copy_undrained=0;
  finish_sites_report(frame_count);export_sites_report(frame_count);a169_report(frame_count);alias171_report(frame_count);alias206_report(frame_count);derived_view_report(frame_count);shared_report(frame_count);gpu_ram_copy_report(frame_count);tex172_report(frame_count);nout06_report(frame_count);export_access_addr=export_access_bytes=0;
  fprintf(stderr,"PERF TARGETWAIT145 frame=%llu calls=%llu wait_ms=%.3f fallback=%llu target_scoped=1 epoch_unchanged=1\n",(unsigned long long)frame_count,(unsigned long long)target_wait145_calls,target_wait145_us/1000.,(unsigned long long)target_wait145_fallbacks);
  target_wait145_calls=target_wait145_us=target_wait145_fallbacks=0;
  present127_report(frame_count);{static uint64_t ml_at;const uint64_t ml_now=sceKernelGetProcessTimeWide();if(!ml_at||ml_now-ml_at>=30000000ull){ml_at=ml_now;mem_ledger_report(frame_count,"periodic");}}
  submit_ms=submit_us/1000.;wait_ms=wait_us/1000.;fprintf(stderr,"PERF frame=%llu FPS=%.2f frame_ms=%.3f submit_interval_ms=%.3f wait_interval_ms=%.3f draws=%llu readbacks=%llu uploads=%llu targets=%u gpu=%u\n",(unsigned long long)frame_count,fps,frame_ms,submit_ms,wait_ms,(unsigned long long)draw_count,(unsigned long long)readbacks,(unsigned long long)uploads,nt,gpu_bytes);submit_us=wait_us=0;
  if(perf){fprintf(perf,"%llu,%llu,%.3f,%.2f,%.3f,%.3f,%llu,%llu,%llu,%u,%u\n",(unsigned long long)frame_count,(unsigned long long)now,frame_ms,fps,submit_ms,wait_ms,(unsigned long long)draw_count,(unsigned long long)readbacks,(unsigned long long)uploads,nt,gpu_bytes);fflush(perf);}
 }
 P142(6);if(sho_prof_ge==SHO_PROF_PERF_REPORT){WALL44_SCOPE(W44_REPORT,0);fflush(stderr);} /* one write per report */
 WALL44_SCOPE(W44_OUTPUT,0);sho_prof_ge=SHO_PROF_PRESENT_OUTPUT;uint64_t hud_at=sceKernelGetProcessTimeWide();
 char line[160];{extern uint32_t sho_leaf_on;const char *game_debug_location(char *,size_t);char room[96];game_debug_location(room,sizeof room);
  snprintf(line,sizeof line,"FPS %02u FRAME MS %03u  %s%s%s",(unsigned)fps,(unsigned)frame_ms,room[0]?room:"L R SELECT DEBUG",(render161_presenting?render161_present.leaf:sho_leaf_on)?"":"  LEAF OFF",ngx_abshadow_name);
  {static char ml_room[96];if(room[0]&&strcmp(room,ml_room)){snprintf(ml_room,sizeof ml_room,"%s",room);fprintf(stderr,"MEMLEDGER location=%s\n",room);mem_ledger_report(frame_count,"location");}}}if(hud230_on){game_panel(0,0,960,25);text(12,7,line);if(!render161_presenting)game_debug_draw();else overlay213_replay(&render161_present);}hud_us+=sceKernelGetProcessTimeWide()-hud_at;
 P142(7);uint64_t present_at=sceKernelGetProcessTimeWide();
 if(asynchronous127){display_mem=saved_display127;present127_publish();}
 else if(native_owned&&ngx_async_hold){}   /* P7: no new native frame: the display thread keeps the last slot */
 else{if(present127_enabled)present127_idle();display_cpu();stream_reset();}
 display_present_us+=sceKernelGetProcessTimeWide()-present_at;P142(8);
 if(p142_frames>=30){fprintf(stderr,"PERF PRESENT142 frames=%llu",(unsigned long long)p142_frames);
  static const char *n[9]={"end_scene","input","prints","resident93","search","import_copy","snap_report","hud","publish"};
  for(unsigned k=0;k<9;k++)fprintf(stderr," %s=%.2f/%.1f",n[k],p142_us[k]/1000./p142_frames,p142_max[k]/1000.);
  fprintf(stderr," units=ms_mean/max\n");memset(p142_us,0,sizeof p142_us);memset(p142_max,0,sizeof p142_max);p142_frames=0;}
 game_watch_note(SHO_W_PRESENT_DONE,addr,render161_watch_pc());
}
