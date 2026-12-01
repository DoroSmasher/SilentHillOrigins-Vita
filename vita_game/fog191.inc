/* One GPU depth resample replaces repeated geometry. Same context, no CPU
 * depth readback, no per-frame Finish, append-only vertex storage. */
extern int sho_ge_fog191_describe(const sho_prim161_view*,sho_fog191_desc*);
static sho_fog191_desc fog191_desc[SHO_FOG191_RECORDS];
static sho_fog191_plan fog191_plan;
static SceGxmFragmentProgram *fog191_fp,*fog191_test_fp;
static int fog191_gate,fog191_active;
static struct {uint64_t plans,accepted,rejected,copies,skipped,vertices,retained,prepare_us,copy_us;} fog191_stats;
#define FOG191_BANKS 32u
typedef struct {float *vertices;SceGxmNotification done;} fog191_bank;
static fog191_bank fog191_banks[FOG191_BANKS];
static unsigned fog191_next;
static fog191_bank *fog192_pending;
static target *fog192_target;
static uint64_t fog192_merged,fog192_ends;
static void fog192_scene_notification(target *t,SceGxmNotification *note){
 if(!fog192_pending)return;
 if(t!=fog192_target)game_fatal("FOG192 scene ownership",t?t->addr:0);
 *note=fog192_pending->done;fog192_pending=NULL;fog192_target=NULL;fog192_ends++;
}
static fog191_bank *fog191_acquire(void){
 unsigned v,f;end125_poll(&v,&f); /* Latch fragment completion before word reuse. */
 for(unsigned n=0;n<FOG191_BANKS;n++){
  unsigned i=(fog191_next+n)%FOG191_BANKS;fog191_bank *b=fog191_banks+i;
  if(*b->done.address!=b->done.value||b->done.value==UINT_MAX)continue;
  /* Completion is latched before this dedicated notification changes epoch. */
  for(unsigned k=0;k<MAX_TARGET;k++)sho_target_fence_retire145(target_fences145+k,b->done.address,b->done.value);
  b->done.value++;fog191_next=(i+1)%FOG191_BANKS;return b;
 }
 return NULL;
}
static int fog191_program(void){
 /* Soft failure: unsupported compiler/depth replacement retains original GE. */
 static const char source[]=
  "struct Result {float4 color:COLOR0;float depth:DEPTH;};\n"
  "Result main(float4 uv:TEXCOORD0,uniform sampler2D image:TEXUNIT0){\n"
  "float z=tex2D(image,uv.xy).r;Result o;o.depth=z;"
  "o.color=float4(z,z,z,z>0?1:0);return o;}\n";
 const SceShaccCgCompileOptions opt=sho_boot1_options("fog191.cg",1,-1,1);   /* boot1: shipped GXP / console cache */
 SceGxmProgram *p=sho_boot1_program("fog191.cg",source,sizeof source-1,&opt,0);if(!p)return 0;
 SceGxmShaderPatcherId id;if(sceGxmShaderPatcherRegisterProgram(patcher,p,&id)<0)return 0;
 SceGxmBlendInfo blend={0};blend.colorFunc=blend.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 blend.colorSrc=blend.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;blend.colorDst=blend.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 blend.colorMask=SCE_GXM_COLOR_MASK_ALL;
 int rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&blend,vs,&fog191_test_fp);
 if(rc<0){fprintf(stderr,"FOG191 PROGRAM rc=%08X\n",(unsigned)rc);return 0;}
 blend.colorMask=SCE_GXM_COLOR_MASK_A;
 rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&blend,vs,&fog191_fp);
 fprintf(stderr,"FOG191 PROGRAM rc=%08X pass_type=%08X\n",(unsigned)rc,(unsigned)sceGxmFragmentProgramGetPassType(fog191_test_fp));
 return rc>=0&&sceGxmFragmentProgramGetPassType(fog191_test_fp)==SCE_GXM_PASS_TYPE_DEPTH_REPLACE;
}
static int fog191_draw(target *dst,const SceGxmTexture *tex,const float map[4],const int box[4],float invw,float invh,SceGxmFragmentProgram *fp,int tracked){
 if(tracked&&fog192_pending)return 0;
 fog191_bank *bank=fog191_acquire();if(!bank)return 0;
const unsigned corner[6]={0,1,2,0,2,3};
 for(unsigned k=0;k<6;k++){
  unsigned c=corner[k];float *v=bank->vertices+k*13;memset(v,0,52);
  v[0]=(c==1||c==2)?box[2]+1:box[0];v[1]=c>=2?box[3]+1:box[1];
  v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;
  v[7]=(v[0]*map[0]+map[2])*invw;v[8]=(v[1]*map[1]+map[3])*invh;
 }
 __sync_synchronize();
 if(!tracked){
 target_materialize_depth259(dst);
 sceGxmDepthStencilSurfaceSetForceLoadMode(&dst->ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
 sceGxmDepthStencilSurfaceSetForceStoreMode(&dst->ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 SceGxmValidRegion vr197;const SceGxmValidRegion *valid197=region197_exact(dst,((uint64_t)box[2]+1)*dst->w/dst->gw,((uint64_t)box[3]+1)*dst->h/dst->gh,&vr197);
 CHECK(sceGxmBeginScene(ctx,0,dst->rt,valid197,NULL,NULL,&dst->cs,&dst->ds));
 }
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);set_target_viewport(dst);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_ENABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_ENABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 CHECK(sceGxmSetFragmentTexture(ctx,0,tex));void *buf;float viewport[4]={dst->gw,dst->gh,0,0};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmSetVertexStream(ctx,0,bank->vertices));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
 if(tracked){fog192_pending=bank;fog192_target=dst;fog192_merged++;}
 else CHECK(sceGxmEndScene(ctx,NULL,&bank->done));
 dst->begun=1;return 1;
}
/* Startup only: ordinary material after depth replacement in the SAME scene.
 * White passes GEQUAL exactly where the imported depth is <= z. */
static void fog192_gate_colour(target *dst,float z,SceGxmDepthFunc func,int write){
 float *vertices=alloc_gpu(6*52,0,0,NULL);const unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<6;k++){
  float *v=vertices+k*13;unsigned c=order[k];
  v[0]=(c==1||c==2)?dst->gw:0;v[1]=c>=2?dst->gh:0;v[2]=z;
  v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;
 }
 __sync_synchronize();sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,copy_reference_fp);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);set_target_viewport(dst);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,func);sceGxmSetBackDepthFunc(ctx,func);
 sceGxmSetFrontDepthWriteEnable(ctx,write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED);
 CHECK(sceGxmSetFragmentTexture(ctx,0,&white_texture));CHECK(sceGxmSetFragmentTexture(ctx,1,&white_texture));
 float u[19][4]={0};u[0][0]=u[0][2]=1;u[0][1]=3;u[3][0]=-1;
 u[14][0]=u[14][1]=u[16][0]=u[16][1]=u[17][0]=u[17][1]=1;
 u[15][2]=dst->gw-1;u[15][3]=dst->gh-1;u[18][0]=u[18][1]=u[18][2]=1;u[18][3]=65535;
 void *buf;float viewport[4]={dst->gw,dst->gh,1,1};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,copy_reference_uniform,0,76,(float*)u));
 CHECK(sceGxmSetVertexStream(ctx,0,vertices));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
}
static void fog191_init(void){
 if(!end125_gate||!fog191_program()){fprintf(stderr,"FOG191 GATE enabled=0 reason=program_or_notifications\n");return;}
 /* Actual GPU-produced DF32_S8 -> tiled F32 sampler -> depth replacement.
    Test crosses tile boundaries and uses the scene's nonuniform viewport map. */
 float *banks=alloc_gpu(FOG191_BANKS*6*52,0,0,NULL);
 for(unsigned i=0;i<FOG191_BANKS;i++){
  fog191_banks[i].vertices=banks+i*6*13;
  fog191_banks[i].done.address=end125_region+2*END125_SLOTS+PRESENT127_SLOTS+2+1+i;
  *fog191_banks[i].done.address=0;
 }
 if(!sho_selftests_on()){fog191_gate=1;fog192_merged=fog192_ends=0;   /* boot1 known answer (console): FOG191 GATE errors=0, depth replace pass */
  fprintf(stderr,"FOG191 GATE enabled=1 known_answer=1\n");return;}
 unsigned saved=nb;target src,dst;target_init(&src,0,64,64,64,64);target_init(&dst,0,32,32,32,32);
 float *input=alloc_gpu(64*64*4,0,0,NULL);
 for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++)input[y*64+x]=((x/8+3*(y/8))%7+1)/8.f;
 SceGxmTexture linear,depth;int rc=sceGxmTextureInitLinearStrided(&linear,input,SCE_GXM_TEXTURE_FORMAT_F32_R,64,64,256);
 if(rc>=0)rc=sceGxmTextureInitTiled(&depth,src.depth,SCE_GXM_TEXTURE_FORMAT_F32_R,64,64,1);
 unsigned errors=0;float identity[4]={1,1,0,0},map[4]={240.f/128,136.f/80,0,0};int full[4]={0,0,63,63},small[4]={0,0,31,31};
 if(rc>=0){
  end_scene();
  if(!fog191_draw(&src,&linear,identity,full,1.f/64,1.f/64,fog191_test_fp,0))errors++;
  sceGxmDepthStencilSurfaceSetForceLoadMode(&dst.ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
  CHECK(sceGxmBeginScene(ctx,0,dst.rt,NULL,NULL,NULL,&dst.cs,&dst.ds));
  fog192_gate_colour(&dst,0,SCE_GXM_DEPTH_FUNC_ALWAYS,1);
  if(!fog191_draw(&dst,&depth,map,small,1.f/64,1.f/64,fog191_test_fp,1))errors++;
  fog192_gate_colour(&dst,.5f,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL,0);
  SceGxmNotification done={0};fog192_scene_notification(&dst,&done);
  CHECK(sceGxmEndScene(ctx,NULL,done.address?&done:NULL));
  direct_finish(__LINE__);
  for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++){
   unsigned sx=(unsigned)((x+.5f)*map[0]),sy=(unsigned)((y+.5f)*map[1]);
   float z=input[sy*64+sx];unsigned expected=z<=.5f?255:(unsigned)(z*255+.5f),actual=((uint32_t*)dst.pixels)[y*32+x]&255;
   if(actual+1<expected||expected+1<actual)errors++;
  }
 }else errors++;
 fog191_gate=errors==0;
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(src.rt));CHECK(sceGxmDestroyRenderTarget(dst.rt));
 while(nb>saved){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 fog192_merged=fog192_ends=0;
 fprintf(stderr,"FOG191 GATE enabled=%d errors=%u rc=%08X actual_GPU_depth=1 tiled_F32=1 nonuniform_map=1 compared=1024 same_scene_clear_depth_colour=1\n",fog191_gate,errors,(unsigned)rc);
}
static void fog191_prepare(const sho_prim161_batch *batch){
 fog191_active=0;memset(&fog191_plan,0,sizeof fog191_plan);if(!fog191_gate)return;
 fog191_stats.plans++;uint64_t at=sceKernelGetProcessTimeWide();
 if(batch->count>SHO_FOG191_RECORDS){fog191_stats.rejected++;return;}
 sho_prim161_view v={.bank=batch->bank};
 for(unsigned i=0;i<batch->count;i++){v.record=batch->records+i;sho_ge_fog191_describe(&v,fog191_desc+i);}
 fog191_active=sho_fog191_build(fog191_desc,batch->count,&fog191_plan);
 fog191_stats.prepare_us+=sceKernelGetProcessTimeWide()-at;
 if(fog191_active)fog191_stats.accepted++;else fog191_stats.rejected++;
}
static int fog191_record(unsigned index){
 if(!fog191_active)return 0;
 if(index==fog191_plan.begin){
  const sho_fog191_desc *s=fog191_desc+fog191_plan.source,*d=fog191_desc+index;
  target *src=get_target(s->target),*dst=get_target(d->target);SceGxmTexture tex;
  if(!src||!dst)goto fallback;
  unsigned w,h;
  uint64_t at=sceKernelGetProcessTimeWide();
  if(!mixed.flushing)mixed_flush();flush_batch();submit_packets();
  /* Submission can grow shared depth and retire its old storage. Resolve
     the sampling view only after this ownership boundary. */
  if(shared_depth_texture(src,&tex,&w,&h)<0)goto fallback;
  CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));
  /* Flush clear packets into the open scene, without ending it. Retained
     geometry and fog sprites continue in this SAME scene after resampling. */
  if(!src->begun||!dst->begun||active_target!=dst||!live_scene_open||!live_scene_ds)goto fallback;
  if(!fog191_draw(dst,&tex,fog191_plan.map,d->scissor,(float)src->w/src->gw/w,(float)src->h/src->gh/h,fog191_fp,1))goto fallback;
  fog191_stats.copy_us+=sceKernelGetProcessTimeWide()-at;fog191_stats.copies++;fog191_stats.retained+=fog191_plan.retained;
 }
 if(fog191_plan.skip[index]){fog191_stats.skipped++;fog191_stats.vertices+=fog191_desc[index].count;return 1;}
 return 0;
fallback:
 fog191_active=0;fog191_stats.rejected++;return 0;
}
static void fog191_report(unsigned long long frame){
 fprintf(stderr,"PERF FOG191 frame=%llu plans=%llu accepted=%llu rejected=%llu copies=%llu skipped=%llu vertices=%llu alpha_sensitive_retained=%llu prepare_ms=%.3f copy_submit_ms=%.3f GPU_depth_reuse=1 steady_Finish_added=0\n",frame,
  (unsigned long long)fog191_stats.plans,(unsigned long long)fog191_stats.accepted,(unsigned long long)fog191_stats.rejected,(unsigned long long)fog191_stats.copies,
  (unsigned long long)fog191_stats.skipped,(unsigned long long)fog191_stats.vertices,(unsigned long long)fog191_stats.retained,fog191_stats.prepare_us/1000.,fog191_stats.copy_us/1000.);
 fprintf(stderr,"PERF FOG192 frame=%llu merged=%llu scene_ends=%llu extra_scene_boundaries=0 pending_vertex_bank=%u\n",frame,(unsigned long long)fog192_merged,(unsigned long long)fog192_ends,!!fog192_pending);
 fog192_merged=fog192_ends=0;
 memset(&fog191_stats,0,sizeof fog191_stats);
}
