/* GXM attachments follow physical PSP depth identity, not colour-target
 * identity. Only the submission owner allocates/mutates these surfaces.
 * A larger attachment keeps the old tiled pixels after a real GPU fence. */
struct shared_depth_surface {
 uint32_t address,stride;
 unsigned width,height;
 void *depth;
 int used,begun;
};
static shared_depth_surface shared_depth_surfaces[MAX_TARGET];
static shared_depth_surface *scene_depth_surface;
static SceGxmDepthStencilSurface shared_depth_attachments[MAX_TARGET];
static uint64_t shared_depth_hits,shared_depth_creates,shared_depth_grows,shared_depth_fallbacks,shared_depth_switches,shared_depth_grow_us;
static uint64_t shared_depth_private_resizes;
static uint64_t shared_depth_alloc_fallbacks259;
static unsigned shared_depth_rejects[4],shared_depth_bind_logs;
/* Offscreen gates own stack targets, outside the persistent targets table.
 * Pointer subtraction/indexing is only valid after membership is established. */
static int shared_depth_target_slot(const target *t){
 for(unsigned i=0;i<MAX_TARGET;i++)if(t==&targets[i])return (int)i;
 return -1;
}
static void shared_depth_release(void *p){
 for(unsigned i=persistent_blocks;i<nb;i++)if(blocks[i].base==p){
  CHECK(sceGxmUnmapMemory(p));CHECK(sceKernelFreeMemBlock(blocks[i].uid));gpu_bytes-=blocks[i].bytes;
  memmove(blocks+i,blocks+i+1,(nb-i-1)*sizeof *blocks);nb--;return;
 }
 game_fatal("shared depth allocation missing",0);
}
static void shared_depth_copy_tiles(void *out,unsigned new_width,const void *in,unsigned width,unsigned height,unsigned bytes){
 const unsigned tile_w=SCE_GXM_TILE_SIZEX,tile_h=SCE_GXM_TILE_SIZEY;
 size_t tile_bytes=(size_t)tile_w*tile_h*bytes;
 for(unsigned y=0;y<height/tile_h;y++)for(unsigned x=0;x<width/tile_w;x++)
  memcpy((unsigned char*)out+((size_t)y*(new_width/tile_w)+x)*tile_bytes,
         (const unsigned char*)in+((size_t)y*(width/tile_w)+x)*tile_bytes,tile_bytes);
}
static void shared_depth_storage_fence(void){
 if(live_scene_open){end124_call(-__LINE__);live_scene_open=0;}
 /* No recursive packet submission or stream reset during attachment growth. */
 sceGxmFinish(ctx);
}
static void shared_depth_resize_private(target *t,unsigned width,unsigned height){
 unsigned old_width=sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds);
 unsigned old_height=t->ds_bytes/old_width;
 if(old_width==width&&old_height>=height)return;
 if(height<old_height)height=old_height;
 /* 259b: a lazy target has no private plane to keep; widen the stencil only. */
 const int lazy=target_depth_lazy259(t)&&(uint64_t)width*height*4<=LAZY_DEPTH259_BYTES;
 void *depth=lazy?lazy_depth259:alloc_gpu_named(width*height*4,0,0,NULL,"resize-private-depth",t->addr,gpu_allocation_zbp),*stencil=alloc_gpu_named(width*height,0,0,NULL,"resize-private-stencil",t->addr,gpu_allocation_zbp);
 if(!lazy){
  if(target_depth_lazy259(t)){t->depth=NULL;if(lazy_depth_live259)lazy_depth_live259--;}
  if(t->depth){shared_depth_copy_tiles(depth,width,t->depth,old_width,old_height,4);shared_depth_release(t->depth);}
 }
 shared_depth_copy_tiles(stencil,width,t->stencil,old_width,old_height,1);
 shared_depth_release(t->stencil);
 t->depth=depth;t->stencil=stencil;t->ds_bytes=width*height;
 CHECK(sceGxmDepthStencilSurfaceInit(&t->ds,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,width,depth,stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(&t->ds,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(&t->ds,0);
 shared_depth_private_resizes++;
}
static shared_depth_surface *shared_depth_acquire(target *t,uint32_t address,uint32_t stride){
 int reject=shared_depth_target_slot(t)<0?0:t->addr==SG_SHADOW?1:(!stride||stride>2048)?2:-1;
 if(reject>=0){shared_depth_fallbacks++;shared_depth_rejects[reject]++;return NULL;}
 shared_depth_surface *s=NULL,*empty=NULL;
 for(unsigned i=0;i<MAX_TARGET;i++){
  shared_depth_surface *p=shared_depth_surfaces+i;
  if(p->used&&p->address==address&&p->stride==stride){s=p;break;}
  if(!p->used&&!empty)empty=p;
 }
 if(!s)s=empty;
 /* Keep all cached keys intact rather than silently evicting live depth. */
 if(!s){shared_depth_fallbacks++;shared_depth_rejects[3]++;return NULL;}
 unsigned width=(t->w+31u)&~31u,height=(t->h+31u)&~31u;
 unsigned private_width=sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds);
 if(!private_width){shared_depth_fallbacks++;shared_depth_rejects[2]++;return NULL;}
 if(width<private_width)width=private_width;
 if(s->used){if(width<s->width)width=s->width;if(height<s->height)height=s->height;}
 unsigned private_height=t->ds_bytes/private_width,required_height=(t->h+31u)&~31u;
 int grow=s->used&&(width>s->width||height>s->height);
 int resize=private_width!=width||private_height<required_height;
 uint64_t at=0;
 if(grow||resize){at=sceKernelGetProcessTimeWide();shared_depth_storage_fence();}
 /* A common GXM stride applies to both planes. Widen the colour-owned
    stencil (and its private fallback depth) once, preserving every old tile.
    GPU and CPU paths continue using t->stencil: no second shadow owner. */
 if(resize)shared_depth_resize_private(t,width,required_height);
 if(s->used&&!grow){shared_depth_hits++;return s;}
 /* 259: make room the way new targets do (retire the oldest idle target),
  * and if memory is still refused keep the old surface and give this target
  * its private depth instead of stopping the game (p258, 80024302). */
 {const unsigned victim=retire200_victim(0,width*height*4u);
  if(victim<MAX_TARGET&&&targets[victim]!=t&&targets[victim].addr!=SG_SHADOW)retire200(victim,t->addr);}
 void *depth=alloc_gpu_try(width*height*4,"shared-depth",t->addr,address);
 if(!depth){shared_depth_fallbacks++;shared_depth_rejects[3]++;shared_depth_alloc_fallbacks259++;return NULL;}
 if(s->used){
  shared_depth_copy_tiles(depth,width,s->depth,s->width,s->height,4);
  shared_depth_release(s->depth);
  shared_depth_grows++;shared_depth_grow_us+=sceKernelGetProcessTimeWide()-at;
 }else{shared_depth_creates++;s->address=address;s->stride=stride;s->used=1;}
 s->width=width;s->height=height;s->depth=depth;
 fprintf(stderr,"SHARED DEPTH STORAGE ZBP=%08X ZBW=%u width=%u height=%u depth_bytes=%u\n",address,stride,width,height,width*height*4);
 return s;
}
static SceGxmDepthStencilSurface *shared_depth_attachment(target *t,shared_depth_surface *s){
 int slot=shared_depth_target_slot(t);
 if(!s||slot<0){target_materialize_depth259(t);return &t->ds;}
 SceGxmDepthStencilSurface *attachment=&shared_depth_attachments[slot];
 if(target_depth_surfaces[slot]!=s&&shared_depth_bind_logs<8){
  fprintf(stderr,"SHARED DEPTH BIND FBP=%08X ZBP=%08X ZBW=%u colour=%ux%u depth=%ux%u stencil_stride=%u private_bytes=%u\n",t->addr,s->address,s->stride,t->w,t->h,s->width,s->height,sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds),t->ds_bytes);
  shared_depth_bind_logs++;
 }
 CHECK(sceGxmDepthStencilSurfaceInit(attachment,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,s->width,s->depth,t->stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(attachment,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(attachment,0);
 return attachment;
}
static int shared_depth_texture(target *t,SceGxmTexture *texture,unsigned *width,unsigned *height){
 int slot=shared_depth_target_slot(t);
 shared_depth_surface *s=slot>=0?target_depth_surfaces[slot]:NULL;
 if(!s)target_materialize_depth259(t);
 *width=s?s->width:sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds);
 if(!*width)*width=(t->w+31u)&~31u;
 *height=s?s->height:t->ds_bytes/(*width);
 return sceGxmTextureInitTiled(texture,s?s->depth:t->depth,SCE_GXM_TEXTURE_FORMAT_F32_R,*width,*height,1);
}
static void shared_depth_report(unsigned long long frame){
 unsigned count=0;uint64_t bytes=0;
 for(unsigned i=0;i<MAX_TARGET;i++)if(shared_depth_surfaces[i].used){count++;bytes+=(uint64_t)shared_depth_surfaces[i].width*shared_depth_surfaces[i].height*4;}
 fprintf(stderr,"PERF SHARED_DEPTH frame=%llu keys=%u bytes=%llu hits=%llu creates=%llu grows=%llu fallback=%llu switches=%llu grow_us=%llu keyed_ZBP_ZBW=1 retained_tiles=1\n",frame,count,(unsigned long long)bytes,(unsigned long long)shared_depth_hits,(unsigned long long)shared_depth_creates,(unsigned long long)shared_depth_grows,(unsigned long long)shared_depth_fallbacks,(unsigned long long)shared_depth_switches,(unsigned long long)shared_depth_grow_us);
 shared_depth_hits=shared_depth_creates=shared_depth_grows=shared_depth_fallbacks=shared_depth_switches=shared_depth_grow_us=0;
 fprintf(stderr,"PERF SHARED_DEPTH_REASONS frame=%llu private=%u shadow=%u invalid=%u capacity=%u private_resizes=%llu alloc_fallbacks=%llu wider_stride_supported=1\n",frame,shared_depth_rejects[0],shared_depth_rejects[1],shared_depth_rejects[2],shared_depth_rejects[3],(unsigned long long)shared_depth_private_resizes,(unsigned long long)shared_depth_alloc_fallbacks259);
 memset(shared_depth_rejects,0,sizeof shared_depth_rejects);shared_depth_private_resizes=0;shared_depth_bind_logs=0;
}
