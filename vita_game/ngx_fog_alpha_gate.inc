/* Startup only: compare the actual native discard/blend and opaque programs
 * on packed S8D24. Check RGB masks, alpha, overlapping depth and stencil.
 * No allocations or waits are added to the ordinary frame. */
typedef struct {uint32_t colour;float x,y,z;} ngx_fog_gate_vertex;
static int ngx_fog_gate_quad(const ngu_record *rec,ngx_fog_gate_vertex *vertices,
 unsigned key,unsigned extent,float z,uint32_t colour){
 const unsigned corners[6]={0,1,2,0,2,3};
 for(unsigned i=0;i<6;i++){
  unsigned c=corners[i];vertices[i]=(ngx_fog_gate_vertex){colour,
   (c==1||c==2)?(float)extent:0,c>=2?(float)extent:0,z};
 }
 __sync_synchronize();ngx_vkey=key;
 const ngu_raster *r=rec->blk[NGU_BLK_RASTER];
 SceGxmFragmentProgram *fp=ngx_fragment(r);if(!fp)return 0;
 sceGxmSetVertexProgram(ctx,ngx_clear_fmt->vp);sceGxmSetFragmentProgram(ctx,fp);
 const float uv[4]={1,1,0,0};
 ngx_vertex_uniforms(rec,ngx_clear_fmt,uv,1);ngx_fragment_uniforms(rec,0);
 CHECK(sceGxmSetFragmentTexture(ctx,0,&white_texture));
 CHECK(sceGxmSetFragmentTexture(ctx,1,&white_texture));
 ngx_raster_state(r,rec->blk[NGU_BLK_VIEW]);
 sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 CHECK(sceGxmSetVertexStream(ctx,0,vertices));
 return sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,ngx_seq,6)>=0;
}
static void ngx_fog_alpha_gate(void){
 if(!ngx_clear_fmt){fprintf(stderr,"NGX FOG ALPHA GATE enabled=0 reason=vertex_format\n");return;}
 end_scene();
 const unsigned saved=nb;target t;target_init(&t,0,64,64,64,64);
 ngx_fog_gate_vertex *vertices=alloc_gpu_try(6u*6u*sizeof *vertices,"ngx-fog-alpha-gate",0,0);
 uint32_t *reference=malloc(2u*64u*64u*4u);
 unsigned errors=0,compared=0;int rc=-1;unsigned opaque_type=UINT_MAX;
 ngx_target small={.w=64,.h=64,.pitch=64,.rt=t.rt,.pixels=t.pixels,.bpp=4,.stride=64};
 ngx_depth ds={0};
 ngx_target *saved_cur=ngx_cur;ngx_depth *saved_depth=ngx_cur_depth;
 typeof(NL) saved_light=NL;memset(&NL,0,sizeof NL);
 if(vertices&&reference){
  rc=sceGxmDepthStencilSurfaceInit(&ds.ds,SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
       SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,64,t.depth,NULL);
  if(rc>=0){
   sceGxmDepthStencilSurfaceSetForceLoadMode(&ds.ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
   sceGxmDepthStencilSurfaceSetForceStoreMode(&ds.ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
   ngx_cur=&small;ngx_cur_depth=&ds;
   ngu_view view={0};view.scissor[2]=view.scissor[3]=63;
   ngu_light_block light={.ambient=0xffffffffu};ngu_texture texture={0};
   ngu_raster raster={0};ngu_record rec={.kind=NGU_REC_DRAW,.prim=3,.vtype=0x800000u|(7u<<2)|(3u<<7),
    .blk={[NGU_BLK_VIEW]=&view,[NGU_BLK_LIGHT]=&light,[NGU_BLK_TEX]=&texture,[NGU_BLK_RASTER]=&raster}};
   for(unsigned optimized=0;optimized<2;optimized++){
    memset(t.depth,0,64u*64u*4u);memset(t.pixels,0,64u*64u*4u);__sync_synchronize();
    CHECK(sceGxmBeginScene(ctx,0,t.rt,NULL,NULL,NULL,&t.cs,&ds.ds));
    sceGxmSetViewport(ctx,32,32,32,-32,0,1);
    sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
    sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    /* Clear actual colour/depth/stencil through native shaders. */
    raster=(ngu_raster){.enable=(1u<<NGU_DEPTH_TEST)|(1u<<NGU_STENCIL_TEST),
     .depth_func=1,.depth_write=1,.stencil_func=1,.stencil_ref=42,.stencil_mask=255,
     .stencil_fail=2,.stencil_zfail=2,.stencil_zpass=2};
    if(!ngx_fog_gate_quad(&rec,vertices,0,64,0,0x40000000u))errors++;
    /* The observed initial reverse-subtract draw preserves zero RGB even
       with a nonzero source. Exercise that preservation on the GPU. */
    raster=(ngu_raster){.enable=(1u<<NGU_BLEND)|(1u<<NGU_STENCIL_TEST),
     .blend_op=2,.blend_src=10,.blend_dst=10,.blend_fix_src=0x00ffffffu,.blend_fix_dst=0x00ffffffu,
     .stencil_func=2,.stencil_ref=42,.stencil_mask=255};
    if(!ngx_fog_gate_quad(&rec,vertices+6,0,64,0,0x80ffeeddU))errors++;
    raster=(ngu_raster){.enable=(1u<<NGU_DEPTH_TEST)|(1u<<NGU_STENCIL_TEST)|
        (optimized?0:((1u<<NGU_ALPHA_TEST)|(1u<<NGU_BLEND))),
     .depth_func=7,.depth_write=1,.alpha_func=6,.alpha_mask=255,.blend_src=2,.blend_dst=3,
     .pixel_mask=optimized?0:0x00ffffffu,.stencil_func=2,.stencil_ref=42,.stencil_mask=255};
    /* Far geometry must fail where the near rectangle already wrote Z. */
    if(!ngx_fog_gate_quad(&rec,vertices+12,optimized?128:8,32,49151,0xff123456u))errors++;
    /* Retain an alpha-sensitive draw between opaque candidates. Both
       variants must preserve its partial alpha and its nearer depth. */
    ngu_raster solid_raster=raster;
    raster.enable|=(1u<<NGU_ALPHA_TEST)|(1u<<NGU_BLEND);raster.pixel_mask=0x00ffffffu;
    if(!ngx_fog_gate_quad(&rec,vertices+18,8,16,57343,0x80123456u))errors++;
    raster=solid_raster;
    if(!ngx_fog_gate_quad(&rec,vertices+24,optimized?128:8,64,16384,0xff123456u))errors++;
    if(optimized){
     SceGxmFragmentProgram *fp=ngx_fragment(&raster);
     if(fp)opaque_type=(unsigned)sceGxmFragmentProgramGetPassType(fp);else errors++;
    }
    /* A later draw probes both depth and unchanged stencil. Preserve alpha. */
    raster.enable=(1u<<NGU_DEPTH_TEST)|(1u<<NGU_STENCIL_TEST);
    raster.depth_write=0;raster.pixel_mask=0xff000000u;
    if(!ngx_fog_gate_quad(&rec,vertices+30,0,64,32768,0xffa0c0e0u))errors++;
    CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
     unsigned i=y*64+x;uint32_t want=(x<32&&y<32)?0xff000000u:0xffa0c0e0u;
     uint32_t actual=((uint32_t*)t.pixels)[i];
     if((actual&0x00ffffffu)!=(want&0x00ffffffu))errors++;
     if(x<16&&y<16){unsigned alpha=actual>>24;if(alpha<190||alpha>192)errors++;}
     else if((actual>>24)!=255u)errors++;
     if(optimized){
      if(((uint32_t*)t.pixels)[i]!=reference[i])errors++;
      if(((uint32_t*)t.depth)[i]!=reference[64u*64u+i])errors++;
     }else{reference[i]=((uint32_t*)t.pixels)[i];reference[64u*64u+i]=((uint32_t*)t.depth)[i];}
     compared++;
    }
   }
  }else errors++;
 }else errors++;
 ngx_cur=saved_cur;ngx_cur_depth=saved_depth;NL=saved_light;
 ngx_vkey=0;ngx_cur_fp=NULL;
 ngx_fog_alpha_gate_ready=!errors&&rc>=0&&opaque_type==SCE_GXM_PASS_TYPE_OPAQUE;
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 free(reference);
 fprintf(stderr,"NGX FOG ALPHA GATE enabled=%u errors=%u compared=%u rc=%08X pass_type=%08X S8D24=1 native_programs=1 RGB_alpha_depth_stencil=1 solid_zero_RGB=1 reverse_subtract_zero=1 alpha_sensitive_retained=1\n",
  ngx_fog_alpha_gate_ready,errors,compared,(unsigned)rc,opaque_type);
}
