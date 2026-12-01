/* Claude 273: fog-mask scenes at 1x (see f273.h). */
#undef sceGxmBeginScene
static int f273_overlaps(const void *base,unsigned bytes){
 if(!f273.t||!base)return 0;
 const uintptr_t a=(uintptr_t)base,b=(uintptr_t)f273.t->pixels;
 const uintptr_t tb=(uintptr_t)((f273.t->w+7u)&~7u)*f273.t->h*4u;
 return a<b+tb&&b<a+(bytes?bytes:1u);
}
/* Anything but the upsample writing the 2x memory: the 1x copy is stale. */
static void f273_note_write(const void *base,unsigned bytes){
 if(f273.in_upsample||!f273_overlaps(base,bytes))return;
 if(f273.pending&&!live_scene_open)f273_flush();
 if(f273.synced)f273.stale++;
 f273.synced=0;
}
static int f273_begin_scene(SceGxmContext *c,unsigned flags,const SceGxmRenderTarget *rt,const SceGxmValidRegion *vr,
 SceGxmSyncObject *vs,SceGxmSyncObject *fs,const SceGxmColorSurface *cs,const SceGxmDepthStencilSurface *ds){
 if(cs!=&f273.s.cs&&!f273.in_upsample){
  if(f273.pending)f273_flush();
  f273_note_write(sceGxmColorSurfaceGetData(cs),4u);
 }
 return sceGxmBeginScene(c,flags,rt,vr,vs,fs,cs,ds);
}
static int f273_make(const target *t){
 const unsigned w=t->gw,h=t->gh,aw=(w+31u)&~31u,ah=(h+31u)&~31u,stride=(w+7u)&~7u;
 if(!derived_copy_fp)return 0;
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};
 const unsigned bytes=stride*h*4u+aw*ah*5u+6u*52u;
 if(!sceKernelGetFreeMemorySize(&m)&&m.size_cdram<bytes+RETIRE200_MARGIN)return 0;
 render155_join();
 target *s=&f273.s;memset(s,0,sizeof *s);s->w=w;s->h=h;s->gw=w;s->gh=h;s->addr=t->addr;
 SceGxmRenderTargetParams rp={0};rp.width=w;rp.height=h;rp.scenesPerFrame=8;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 CHECK(sceGxmCreateRenderTarget(&rp,&s->rt));
 s->pixels=alloc_gpu(stride*h*4u,1,0,NULL);
 CHECK(sceGxmColorSurfaceInit(&s->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,w,h,stride,s->pixels));
 CHECK(sceGxmTextureInitLinearStrided(&s->texture,s->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,w,h,stride*4u));
 f273.depth=alloc_gpu(aw*ah*4u,1,0,NULL);f273.stencil=alloc_gpu(aw*ah,1,0,NULL);
 CHECK(sceGxmDepthStencilSurfaceInit(&f273.ds,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,aw,f273.depth,f273.stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(&f273.ds,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(&f273.ds,0);
 /* the fog scene clears and draws rows 0..271 (512x272 clear sprites) */
 const unsigned qh=h<272u?h:272u;
 float *q=f273.quad=alloc_gpu(6u*52u,0,0,NULL);memset(q,0,6u*52u);const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){float *v=q+j*13;const unsigned k=order[j];
  v[0]=(float)((k==1||k==2)?w:0);v[1]=(float)(k>=2?qh:0);v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;}
 f273.made=1;
 fprintf(stderr,"F273 surface guest=%ux%u bytes=%u target=%08X\n",w,h,bytes,t->addr);
 return 1;
}
/* A full-target clear first: the 1x copy need not hold the old content.
 * sceGuClear emits it as strips (the truck capture: 16 sprites, 32 vertices),
 * which may arrive as several leading packets. Each packet is a run of
 * 6-vertex rectangles; the strips do not overlap, so a full bounding box plus
 * a summed area of the whole clear region means full coverage. */
static int f273_clear_like(const live_packet *p){
 const sg_draw *d=&p->d;
 return !p->model&&!p->sprite79&&!d->tex_enable&&!d->blend&&d->write_colour&&d->write_alpha&&d->n>=6&&d->n%6==0;
}
static int f273_full_clear(const target *t){
 float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f,area=0;
 for(unsigned k=0;k<packet_count&&f273_clear_like(&packets[k]);k++){
  const live_packet *p=&packets[k];
  for(unsigned r=0;r<p->d.n;r+=6){float a0=1e9f,b0=1e9f,a1=-1e9f,b1=-1e9f;
   for(unsigned j=0;j<6;j++){const float *v=stream+(size_t)(p->first+r+j)*13;
    if(v[0]<a0)a0=v[0];if(v[0]>a1)a1=v[0];if(v[1]<b0)b0=v[1];if(v[1]>b1)b1=v[1];}
   area+=(a1-a0)*(b1-b0);if(a0<x0)x0=a0;if(a1>x1)x1=a1;if(b0<y0)y0=b0;if(b1>y1)y1=b1;}
 }
 const float h=t->gh<272u?(float)t->gh:272.f;
 return x0<=.5f&&y0<=.5f&&x1>=(float)t->gw-.5f&&y1>=h-.5f&&area>=(float)t->gw*h-1.f;
}
/* 275 (diagnostic): what the fog scene really starts with, first declines only. */
static void f273_dump(const target *t){
 static unsigned dumps;if(dumps>=8)return;dumps++;
 fprintf(stderr,"F273 DECLINE packets=%u gw=%u gh=%u\n",packet_count,t->gw,t->gh);
 for(unsigned k=0;k<packet_count&&k<4;k++){const live_packet *p=&packets[k];const sg_draw *d=&p->d;
  float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f;
  if(!p->model&&!p->sprite79)for(unsigned j=0;j<d->n;j++){const float *v=stream+(size_t)(p->first+j)*13;
   if(v[0]<x0)x0=v[0];if(v[0]>x1)x1=v[0];if(v[1]<y0)y0=v[1];if(v[1]>y1)y1=v[1];}
  fprintf(stderr,"F273 PACKET k=%u n=%u model=%u sprite79=%u tex=%d blend=%d wc=%d wa=%d z=%d/%d/%d stencil=%d mask=%08X xy=%.1f/%.1f..%.1f/%.1f\n",
   k,d->n,(unsigned)p->model,p->sprite79,d->tex_enable,d->blend,d->write_colour,d->write_alpha,d->z_test,d->z_func,d->z_write,d->stencil,d->pixel_mask,x0,y0,x1,y1);
 }
}
static int f273_admit(target *t){
 if(!f273_enabled||t->addr!=0x04170000u)return 0;
 const target_info *info=&live_info[target_index(t)];
 if(info->fmt!=3||info->stride!=512||t->w!=2u*t->gw||t->h!=2u*t->gh){f273.declined[0]++;return 0;}
 if(render157_current()->depth_address!=0x041C0000u){f273.declined[1]++;return 0;}
 /* The stencil bridge slot of 04170000 is fine: only a packet that tests or
  * writes stencil needs the 2x plane; stencil_colour_written() after the
  * upsample re-derives it from alpha. */
 for(unsigned k=0;k<packet_count;k++)if(packets[k].d.stencil){f273.declined[2]++;return 0;}
 if(!f273.made&&!f273_make(t)){f273.declined[3]++;return 0;}
 if(f273.t!=t||f273.s.gw!=t->gw||f273.s.gh!=t->gh){
  if(f273.made&&(f273.s.gw!=t->gw||f273.s.gh!=t->gh)){f273.declined[3]++;return 0;}
  f273.t=t;f273.synced=0;
 }
 if(!f273.synced){
  if(!packet_count||!f273_full_clear(t)){f273.declined[4]++;f273_dump(t);return 0;}
  f273.synced=1;f273.ds_begun=0;
 }
 return 1;
}
/* Begin the redirected scene (submit_packets, no scene open). */
static void f273_begin(target *t,int needs_ds){
 present127_before_target_write(t);
 SceGxmDepthStencilSurface *a=needs_ds?&f273.ds:&disabled_ds;
 if(needs_ds){
  sceGxmDepthStencilSurfaceSetForceStoreMode(a,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
  sceGxmDepthStencilSurfaceSetForceLoadMode(a,f273.ds_begun?SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED:SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
  f273.ds_begun=1;
 }
 CHECK(sceGxmBeginScene(ctx,0,f273.s.rt,NULL,NULL,NULL,&f273.s.cs,a));
 f273.active=1;f273.pending=1;f273.scenes++;
}
/* The bilinear upsample into the 2x target (no scene open). */
static void f273_flush(void){
 if(!f273.pending||f273.in_upsample)return;
 target *t=f273.t;f273.pending=0;
 if(!t||t->addr!=0x04170000u)return;
 f273.in_upsample=1;
 present127_before_target_write(t);
 CHECK(sceGxmBeginScene(ctx,0,t->rt,NULL,NULL,present127_target_sync(t),&t->cs,&disabled_ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,derived_copy_fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(t);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 SceGxmTexture tex=f273.s.texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_LINEAR));CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));
 void *buf;float viewport[4]={(float)t->gw,(float)t->gh,1,1};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 const float u[4]={1.f/t->gw,1.f/t->gh,0,0};
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,derived_copy_u,0,4,u));
 CHECK(sceGxmSetVertexStream(ctx,0,f273.quad));
 CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
 target *saved=active_target;const int saved_ds=live_scene_ds;
 active_target=t;live_scene_ds=0;end124_call(27300);active_target=saved;live_scene_ds=saved_ds;
 end_writer164(t);stencil_colour_written(t);
 f273.upsamples++;f273.in_upsample=0;
}
static void f273_report(unsigned long long frame){
 fprintf(stderr,"PERF F273 frame=%llu scenes=%llu upsamples=%llu stale=%llu declined_format=%llu declined_depth=%llu declined_stencil=%llu declined_memory=%llu declined_no_clear=%llu enabled=%d fog_mask_1x=1\n",
  frame,(unsigned long long)f273.scenes,(unsigned long long)f273.upsamples,(unsigned long long)f273.stale,
  (unsigned long long)f273.declined[0],(unsigned long long)f273.declined[1],(unsigned long long)f273.declined[2],
  (unsigned long long)f273.declined[3],(unsigned long long)f273.declined[4],f273_enabled);
 f273.scenes=f273.upsamples=f273.stale=0;memset(f273.declined,0,sizeof f273.declined);
}
#define sceGxmBeginScene(...) f273_begin_scene(__VA_ARGS__)
