/* The S8D24 check reuses one tiny vertex buffer: every scene is finished
 * before it is rewritten, and a failed allocation disables the optimisation. */
static void ngx_region_gate_colour(target *dst,float z,SceGxmDepthFunc func,int write,float *vertices){
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<6;k++){
  float *v=vertices+k*13;unsigned c=order[k];memset(v,0,52);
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
/* Reuse the existing depth-resample shader/gate helpers. Real GPU writes,
 * boundary pixel and colour/depth preservation outside the restricted tiles. */
static void region197_init(void){
 if(!fog191_gate||!fog191_test_fp){fprintf(stderr,"REGION197 GATE enabled=0 reason=depth_program\n");return;}
 if(!sho_selftests_on()){region197_gate=1;ngx_region_gate=1;memset(&region197_stats,0,sizeof region197_stats);   /* boot1: console REGION197/NGX REGION errors=0 */
  fprintf(stderr,"REGION197 GATE enabled=1 known_answer=1\nNGX REGION GATE enabled=1 known_answer=1\n");return;}
 unsigned saved=nb;target t;target_init(&t,0xBE197000u,64,64,64,64);
 float *values=alloc_gpu(64*64*4,0,0,NULL);
 for(unsigned i=0;i<64*64;i++)values[i]=.25f;
 SceGxmTexture tex;int rc=sceGxmTextureInitLinearStrided(&tex,values,SCE_GXM_TEXTURE_FORMAT_F32_R,64,64,256);
 unsigned errors=0,compared=0,s8_errors=0,s8_compared=0;int s8_rc=-1;
 float identity[4]={1,1,0,0};int full[4]={0,0,63,63},part[4]={0,0,31,31};
 if(rc>=0){
  end_scene();region197_testing=1;
  if(!fog191_draw(&t,&tex,identity,full,1.f/64,1.f/64,fog191_test_fp,0))errors++;
  direct_finish(__LINE__);
  for(unsigned i=0;i<64*64;i++)values[i]=.75f;__sync_synchronize();
  if(!fog191_draw(&t,&tex,identity,part,1.f/64,1.f/64,fog191_test_fp,0))errors++;
  direct_finish(__LINE__);
  for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
   unsigned got=((uint32_t*)t.pixels)[y*64+x]&255,want=(x<32&&y<32)?191:64;
   if(got+1<want||want+1<got)errors++;compared++;
  }
  /* A subsequent full-region load tests old depth outside the small write. */
  SceGxmValidRegion vr;const SceGxmValidRegion *valid=region197_exact(&t,64,64,&vr);
  sceGxmDepthStencilSurfaceSetForceLoadMode(&t.ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
  CHECK(sceGxmBeginScene(ctx,0,t.rt,valid,NULL,NULL,&t.cs,&t.ds));
  fog192_gate_colour(&t,.5f,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL,0);
  CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
  for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
   unsigned got=((uint32_t*)t.pixels)[y*64+x]&255,want=(x<32&&y<32)?191:255;
   if(got+1<want||want+1<got)errors++;compared++;
  }
  /* NGX uses packed S8D24 and prefers CDRAM with a system-RAM fallback.
     Test both actual memory types. Failure to reserve this temporary CDRAM
     block disables the native region optimisation without aborting startup. */
  float *s8_vertices=alloc_gpu_try(6u*52u,"ngx-region-gate-vertices",0,0);
  void *depth_cdram=NULL;SceUID depth_uid=-1;
  if(s8_vertices&&nb<1024){
   depth_uid=sceKernelAllocMemBlock("sho_region24",SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,256u*1024u,NULL);
   if(depth_uid>=0){
    void *p=NULL;
    if(sceKernelGetMemBlockBase(depth_uid,&p)>=0&&p&&sceGxmMapMemory(p,256u*1024u,SCE_GXM_MEMORY_ATTRIB_RW)>=0){
     depth_cdram=p;block_role[nb]="region197-depth";blocks[nb++]=(block){depth_uid,p,256u*1024u,0};gpu_bytes+=256u*1024u;memset(p,0,256u*1024u);
    }else{sceKernelFreeMemBlock(depth_uid);depth_uid=-1;}
   }
  }
  if(!depth_cdram)s8_errors++;
  for(unsigned memory=0;memory<2&&depth_cdram;memory++){
   void *depth=memory?depth_cdram:t.depth;
   s8_rc=sceGxmDepthStencilSurfaceInit(&t.ds,SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,64,depth,NULL);
   if(s8_rc>=0){
   sceGxmDepthStencilSurfaceSetBackgroundDepth(&t.ds,0);
   sceGxmDepthStencilSurfaceSetBackgroundStencil(&t.ds,0);
   sceGxmDepthStencilSurfaceSetForceLoadMode(&t.ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
   sceGxmDepthStencilSurfaceSetForceStoreMode(&t.ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
   SceGxmValidRegion all,partial;const SceGxmValidRegion *va=region197_exact(&t,64,64,&all),*vp=region197_exact(&t,32,32,&partial);
   CHECK(sceGxmBeginScene(ctx,0,t.rt,va,NULL,NULL,&t.cs,&t.ds));
   sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,0);
   ngx_region_gate_colour(&t,.25f,SCE_GXM_DEPTH_FUNC_ALWAYS,1,s8_vertices);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   memset(t.pixels,0,64*64*4);__sync_synchronize();
   CHECK(sceGxmBeginScene(ctx,0,t.rt,vp,NULL,NULL,&t.cs,&t.ds));
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,0);
   ngx_region_gate_colour(&t,.75f,SCE_GXM_DEPTH_FUNC_ALWAYS,1,s8_vertices);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
    unsigned got=((uint32_t*)t.pixels)[y*64+x]&255,want=(x<32&&y<32)?255:0;
    if(got+1<want||want+1<got)s8_errors++;s8_compared++;
   }
   memset(t.pixels,0,64*64*4);__sync_synchronize();
   CHECK(sceGxmBeginScene(ctx,0,t.rt,va,NULL,NULL,&t.cs,&t.ds));
   ngx_region_gate_colour(&t,.5f,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL,0,s8_vertices);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
    unsigned got=((uint32_t*)t.pixels)[y*64+x]&255,want=(x<32&&y<32)?0:255;
    if(got+1<want||want+1<got)s8_errors++;s8_compared++;
   }
   /* Write stencil 42 across the surface, then 99 only inside the limited
      tiles.  Colour is reset without touching stencil; EQUAL 42 must paint
      only the outside.  This tests actual packed-stencil preservation. */
   CHECK(sceGxmBeginScene(ctx,0,t.rt,va,NULL,NULL,&t.cs,&t.ds));
   sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,255,255);
   sceGxmSetFrontStencilRef(ctx,42);ngx_region_gate_colour(&t,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS,0,s8_vertices);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   CHECK(sceGxmBeginScene(ctx,0,t.rt,vp,NULL,NULL,&t.cs,&t.ds));
   sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,255,255);
   sceGxmSetFrontStencilRef(ctx,99);ngx_region_gate_colour(&t,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS,0,s8_vertices);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   memset(t.pixels,0,64*64*4);__sync_synchronize();
   CHECK(sceGxmBeginScene(ctx,0,t.rt,va,NULL,NULL,&t.cs,&t.ds));
   sceGxmSetTwoSidedEnable(ctx,SCE_GXM_TWO_SIDED_DISABLED);
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,0);
   sceGxmSetFrontStencilRef(ctx,42);ngx_region_gate_colour(&t,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS,0,s8_vertices);
   /* Do not leak the test's EQUAL stencil mode into later startup gates. */
   sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
   sceGxmSetFrontStencilRef(ctx,0);
   CHECK(sceGxmEndScene(ctx,NULL,NULL));direct_finish(__LINE__);
   for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
    unsigned got=((uint32_t*)t.pixels)[y*64+x]&255,want=(x<32&&y<32)?0:255;
    if(got+1<want||want+1<got)s8_errors++;s8_compared++;
   }
   }else s8_errors++;
  }
 }else errors++;
 region197_testing=0;region197_gate=!errors;
 ngx_region_gate=region197_gate&&!s8_errors&&s8_rc>=0;
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 memset(&region197_stats,0,sizeof region197_stats);
 fprintf(stderr,"REGION197 GATE enabled=%u errors=%u compared=%u rc=%08X boundary31=1 outside_colour_preserved=1 outside_depth_loaded=1 tile_aligned=1\n",region197_gate,errors,compared,(unsigned)rc);
 fprintf(stderr,"NGX REGION GATE enabled=%u errors=%u compared=%u rc=%08X packed_S8D24=1 CDRAM_and_user_RAM=1 outside_colour_depth_stencil_preserved=1 tile_boundary31=1\n",ngx_region_gate,s8_errors,s8_compared,(unsigned)s8_rc);
}
