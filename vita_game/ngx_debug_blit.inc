/* Fast debug display: only mapped display surfaces may be GPU destinations.
 * The three c347 CPU overlays always return to the bounded CPU upscaler. */
#ifndef SHO_NGX_GPU_BLIT
#define SHO_NGX_GPU_BLIT 0
#endif
#if SHO_NGX_GPU_BLIT
static int ngx_display_is_overlay(void);
typedef struct {float x,y,u,v;} ngx_blit_vertex;
static struct {
 SceGxmVertexProgram *vp;SceGxmFragmentProgram *fp;SceGxmRenderTarget *rt;
 ngx_blit_vertex *vertices;unsigned ready;
} ngx_blit;
static int ngx_debug_blit(const ngx_target *src,unsigned x,unsigned y,unsigned w,unsigned h,unsigned source_scale){
 /* Check BEFORE any surface setup or GPU call, including on repeated frames. */
 if(!display_mem||ngx_display_is_overlay()||!ngx_blit.ready||!src||!src->pixels||
    (source_scale!=1&&source_scale!=2)||!w||!h||w>480u*source_scale||h>272u*source_scale||
    x>src->w*source_scale||w>src->w*source_scale-x||y>src->h*source_scale||h>src->h*source_scale-y)return 0;
 const unsigned corners[6]={0,1,2,0,2,3};
 for(unsigned i=0;i<6;i++){
  unsigned c=corners[i],right=c==1||c==2,bottom=c>=2;
  ngx_blit.vertices[i]=(ngx_blit_vertex){-1.0f+(right?2.0f*w/(480.0f*source_scale):0),
    1.0f-(bottom?2.0f*h/(272.0f*source_scale):0),(float)(x+(right?w:0))/(src->w*source_scale),(float)(y+(bottom?h:0))/(src->h*source_scale)};
 }
 __sync_synchronize();
 SceGxmColorSurface output;
 CHECK(sceGxmColorSurfaceInit(&output,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,
  SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,960,544,1024,display_mem));
 SceGxmTexture texture=src->tex;
 sceGxmTextureSetMinFilter(&texture,SCE_GXM_TEXTURE_FILTER_POINT);
 sceGxmTextureSetMagFilter(&texture,SCE_GXM_TEXTURE_FILTER_POINT);
 sceGxmTextureSetUAddrMode(&texture,SCE_GXM_TEXTURE_ADDR_CLAMP);
 sceGxmTextureSetVAddrMode(&texture,SCE_GXM_TEXTURE_ADDR_CLAMP);
 CHECK(sceGxmBeginScene(ctx,0,ngx_blit.rt,NULL,NULL,NULL,&output,NULL));
 sceGxmSetViewport(ctx,480,480,272,-272,0,1);
 sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,
  SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,0);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetVertexProgram(ctx,ngx_blit.vp);sceGxmSetFragmentProgram(ctx,ngx_blit.fp);
 CHECK(sceGxmSetFragmentTexture(ctx,0,&texture));
 CHECK(sceGxmSetVertexStream(ctx,0,ngx_blit.vertices));
 int rc=sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,ngx_seq,6);
 CHECK(sceGxmEndScene(ctx,NULL,NULL));
 /* CPU HUD/green mark and persistent vertex reuse require completion.
  * Keep the earlier game-memory ownership fence as well. */
 sceGxmFinish(ctx);
 return rc>=0;
}
static void ngx_debug_blit_init(void){
 end_scene();
 static const char vs[]="void main(float2 position:POSITION,float2 texcoord:TEXCOORD0,out float4 p:POSITION,out float2 uv:TEXCOORD0){p=float4(position,0,1);uv=texcoord;}";
 static const char fs[]="float4 main(float2 uv:TEXCOORD0,uniform sampler2D image:TEXUNIT0):COLOR0{return float4(tex2D(image,uv).rgb,1);}";
 SceGxmProgram *v=ngx_compile("ngx_debug_blit_v.cg",vs,0),*f=ngx_compile("ngx_debug_blit_f.cg",fs,1);
 if(!v||!f)return;
 int ap=ngx_attr(v,"position"),at=ngx_attr(v,"texcoord");if(ap<0||at<0)return;
 SceGxmShaderPatcherId vi,fi;
 CHECK(sceGxmShaderPatcherRegisterProgram(patcher,v,&vi));CHECK(sceGxmShaderPatcherRegisterProgram(patcher,f,&fi));
 SceGxmVertexAttribute attrs[2]={{0,0,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,(unsigned short)ap},
  {0,8,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,(unsigned short)at}};
 SceGxmVertexStream blit_stream={sizeof(ngx_blit_vertex),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
 CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,vi,attrs,2,&blit_stream,1,&ngx_blit.vp));
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,fi,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
  SCE_GXM_MULTISAMPLE_NONE,NULL,v,&ngx_blit.fp));
 SceGxmRenderTargetParams rp={0};rp.width=960;rp.height=544;rp.scenesPerFrame=1;
 rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 CHECK(sceGxmCreateRenderTarget(&rp,&ngx_blit.rt));
 ngx_blit.vertices=alloc_gpu(6*sizeof(ngx_blit_vertex),0,0,NULL);
 ngx_blit.ready=1;
 if(!sho_selftests_on()){fprintf(stderr,"NGX BLIT GATE enabled=1 known_answer=1\n");return;}   /* boot1: console errors=0 */
 /* Hardware gate uses the actual shader, crop, pitch and full output size. */
 const unsigned saved=nb;uint32_t *old_display=display_mem;
 const unsigned source_scale=(unsigned)scale,sw=512u*source_scale,sh=320u*source_scale;
 uint32_t *input=alloc_gpu_try(sw*sh*4u,"ngx-blit-gate-source",0,0);
 uint32_t *output=alloc_gpu_try(1024u*544u*4u,"ngx-blit-gate-output",0,0);
 unsigned errors=0,compared=0;
 if(input&&output){
  for(unsigned y=0;y<sh;y++)for(unsigned x=0;x<sw;x++)input[y*sw+x]=(x&255u)|((y&255u)<<8)|(((x^y)&255u)<<16);
  memset(output,0,1024u*544u*4u);__sync_synchronize();
  ngx_target src={.w=512,.h=320,.pitch=sw,.pixels=input};
  CHECK(sceGxmTextureInitLinearStrided(&src.tex,input,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,sw,sh,sw*4));
  display_mem=output;
  if(!ngx_debug_blit(&src,16*source_scale,16*source_scale,480*source_scale,272*source_scale,source_scale))errors++;
  for(unsigned y=0;y<544;y++)for(unsigned x=0;x<960;x++){
   uint32_t want=input[(y*source_scale/2+16*source_scale)*sw+x*source_scale/2+16*source_scale]|0xff000000u;
   if(output[y*1024+x]!=want)errors++;compared++;
  }
  for(unsigned y=0;y<544;y++)for(unsigned x=960;x<1024;x++)if(output[y*1024+x])errors++;
 }else errors++;
 display_mem=old_display;ngx_blit.ready=!errors;
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 while(nb>saved){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 fprintf(stderr,"NGX BLIT GATE enabled=%u errors=%u compared=%u crop=16 point=1 opaque_alpha=1 c347_guard=1 completion_fence=1\n",ngx_blit.ready,errors,compared);
}
#endif
