/* Private renderer binding: share the already initialized GXM context only.
   Own native surface/depth/input allocations and real completion lifetime. */
#include "native_intro_game.h"
#include "native_gpu_vita.h"
static native_world_pipeline intro_world_pipeline;
static native_fog_pipeline intro_fog_pipeline;
static SceGxmRenderTarget *intro_target;
static SceGxmColorSurface intro_colours[3];
static SceGxmDepthStencilSurface intro_depth;
static uint32_t *intro_pixels[3];
static SceGxmVertexProgram *intro_clear_vertex;
static SceGxmFragmentProgram *intro_clear_fragment;
static float *intro_clear_points;static uint16_t *intro_clear_indices;
static unsigned intro_ready,intro_active,intro_buffer,intro_present_pending,intro_notification;
static uint64_t intro_ticket,intro_previous,intro_samples,intro_total;
static uint64_t intro_minimum=UINT64_MAX,intro_maximum;
static native_gpu_vita intro_storage_owner;
static native_gpu_allocator intro_storage_allocator;
int native_intro_gpu_drain(unsigned path){
 (void)path;
 sho_prim161_front_drain();render155_join();present127_idle();complete();
 return 0;
}
int native_intro_gpu_enter(native_frame_renderer *renderer,native_asset_store *store,native_scene_pool *pool){
 if(!intro_ready){
  fprintf(stderr,"INTRO GXM native pipelines begin\n");
  /* Material alphaCutoff deliberately uses clip/discard (retail foliage).
     Declare the alpha variant to the shared compiler's existing guard. */
  SceGxmProgram *wv=compile_shader("native_world_v.cg",0,0),*wf=compile_shader("native_world_f.cg",1,SHO_ALPHA);
  SceGxmProgram *fv=compile_shader("native_fog_v.cg",0,0),*ff=compile_shader("native_fog_f.cg",1,0);
  int rc=native_world_gxm_init(&intro_world_pipeline,patcher,wv,wf);if(rc<0)return rc;
  rc=native_fog_gxm_init(&intro_fog_pipeline,patcher,fv,ff);if(rc<0)return rc;
  SceGxmProgram *v=compile_shader("native_intro_clear_v.cg",0,0),*f=compile_shader("native_intro_clear_f.cg",1,0);SceGxmShaderPatcherId vi,fi;
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,v,&vi));CHECK(sceGxmShaderPatcherRegisterProgram(patcher,f,&fi));
  const SceGxmProgramParameter *point=sceGxmProgramFindParameterByName(v,"point");if(!point)return -110;
  SceGxmVertexAttribute attr={0,0,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,(unsigned short)sceGxmProgramParameterGetResourceIndex(point)};SceGxmVertexStream intro_stream={8,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,vi,&attr,1,&intro_stream,1,&intro_clear_vertex));
  CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,fi,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,NULL,v,&intro_clear_fragment));
  const float points[6]={-1,-1,3,-1,-1,3};intro_clear_points=alloc_gpu(sizeof points,0,0,NULL);memcpy(intro_clear_points,points,sizeof points);
  intro_clear_indices=alloc_gpu(6,0,0,NULL);for(unsigned i=0;i<3;i++)intro_clear_indices[i]=(uint16_t)i;
  SceGxmRenderTargetParams rp={0};rp.width=960;rp.height=544;rp.scenesPerFrame=1;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
  CHECK(sceGxmCreateRenderTarget(&rp,&intro_target));
  for(unsigned i=0;i<3;i++){
   intro_pixels[i]=alloc_gpu(1024*544*4,1,0,NULL);
   CHECK(sceGxmColorSurfaceInit(intro_colours+i,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,960,544,1024,intro_pixels[i]));
  }
  void *ds=alloc_gpu(960*544*4,1,0,NULL);
  CHECK(sceGxmDepthStencilSurfaceInit(&intro_depth,SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,960,ds,NULL));
  sceGxmDepthStencilSurfaceSetBackgroundDepth(&intro_depth,1);sceGxmDepthStencilSurfaceSetBackgroundStencil(&intro_depth,0);
  intro_storage_allocator=native_gpu_vita_init(&intro_storage_owner);
  for(unsigned i=0;i<NATIVE_SCENE_SLOTS;i++){
   native_gpu_allocation vertices,indices;
   rc=intro_storage_allocator.allocate(intro_storage_allocator.context,NATIVE_FOG_MAX_PARTICLES*4*sizeof(native_fog_vertex),16,&vertices);if(rc<0)return rc;
   rc=intro_storage_allocator.allocate(intro_storage_allocator.context,NATIVE_FOG_MAX_PARTICLES*6*sizeof(uint16_t),16,&indices);if(rc<0)return rc;
   renderer->storage[i]=(native_frame_storage){vertices.pixels,NATIVE_FOG_MAX_PARTICLES*4,indices.pixels,NATIVE_FOG_MAX_PARTICLES*6};
  }
  intro_ready=1;fprintf(stderr,"INTRO GXM native pipelines ready\n");
 }
 renderer->frames=pool;renderer->assets=store;renderer->world=&intro_world_pipeline;renderer->fog=&intro_fog_pipeline;
 intro_active=1;intro_present_pending=0;intro_previous=0;intro_samples=intro_total=intro_maximum=0;intro_minimum=UINT64_MAX;return 0;
}
int native_intro_gpu_leave(void){
 native_intro_gpu_drain(1);intro_active=intro_present_pending=0;
 /* Resident sidecars remain owned by the loader, not by a recycled GPU job. */
 return 0;
}
int native_intro_gpu_submit(native_frame_renderer *r,native_scene_lease lease){
 if(!intro_active||lease.slot>=NATIVE_SCENE_SLOTS||intro_notification==UINT_MAX)return -111;
 const native_scene_slot *slot=r->frames->slots+lease.slot;
 if(atomic_load(&slot->state)!=NATIVE_SLOT_READY||atomic_load(&slot->generation)!=lease.generation)return NATIVE_SCENE_STALE;
 /* No old producer work may share an active GXM scene with this direct job. */
 native_intro_gpu_drain(1);
 unsigned buffer=(intro_buffer+1)%3;uint64_t start=sceKernelGetProcessTimeWide();
 sceGxmDepthStencilSurfaceSetForceLoadMode(&intro_depth,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
 CHECK(sceGxmBeginScene(ctx,0,intro_target,NULL,NULL,NULL,intro_colours+buffer,&intro_depth));
 sceGxmSetViewport(ctx,480,480,272,-272,0,1);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_OUTSIDE,0,0,959,543);
 sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_ENABLED);
 sceGxmSetFrontStencilRef(ctx,0);sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_ZERO,SCE_GXM_STENCIL_OP_ZERO,SCE_GXM_STENCIL_OP_ZERO,255,255);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetVertexProgram(ctx,intro_clear_vertex);sceGxmSetFragmentProgram(ctx,intro_clear_fragment);
 CHECK(sceGxmSetVertexStream(ctx,0,intro_clear_points));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,intro_clear_indices,3));
 native_fog_scene surface={.frame_id=slot->frame.id,.camera_revision=slot->frame.camera.revision,.colour_pixels=intro_pixels[buffer],.colour_bytes=1024*544*4,.depth_function=SCE_GXM_DEPTH_FUNC_LESS_EQUAL,.depth_attached=1,.width=960,.height=544};
 /* Separate notification cell from all legacy tracking slots. Finish is
    preserved and completion verified before frame/inputs are retired. */
 SceGxmNotification done={sceGxmGetNotificationRegion()+128,++intro_notification};native_frame_submission submission;
 int rc=native_frame_gxm_submit(r,ctx,&surface,&done,++intro_ticket,&submission);
 if(rc<0){fprintf(stderr,"INTRO GPU submit failed rc=%08X frame=%llu resources quarantined=1\n",(unsigned)rc,(unsigned long long)surface.frame_id);return rc;}
 sceGxmFinish(ctx);
 if(*done.address!=done.value)return -112;
 rc=native_frame_gxm_completed(r,intro_ticket);if(rc<0)return rc;
 uint64_t now=sceKernelGetProcessTimeWide();
 if(intro_previous){uint64_t dt=start-intro_previous;intro_samples++;intro_total+=dt;if(dt<intro_minimum)intro_minimum=dt;if(dt>intro_maximum)intro_maximum=dt;}
 intro_previous=start;intro_buffer=buffer;intro_present_pending=2;
 if(surface.frame_id<=4||!(surface.frame_id%60))fprintf(stderr,"INTRO FRAME frame=%llu draws=%u fog_quads=%u job_ms=%.3f min_ms=%.3f max_ms=%.3f mean_ms=%.3f game_runtime=1 world_GU_GE=0\n",(unsigned long long)surface.frame_id,submission.world_draws,submission.fog_quads,(now-start)/1000.,intro_samples?intro_minimum/1000.:0,intro_maximum/1000.,intro_samples?intro_total/1000./intro_samples:0);
 return 0;
}
int native_intro_gpu_present(void){
 if(!intro_active||!intro_present_pending)return 0;
 unsigned first=intro_present_pending--==2;
 if(first){
  native_intro_gpu_drain(1);
  uint32_t *saved=display_mem;display_mem=intro_pixels[intro_buffer];
  char line[160];snprintf(line,sizeof line,"INTRO NATIVE X2  MIN %.1f MAX %.1f MS",intro_samples?intro_minimum/1000.:0,intro_maximum/1000.);
  game_panel(0,0,960,25);text(12,7,line);game_debug_draw();display_cpu();display_mem=saved;
 }
 return 1;
}
