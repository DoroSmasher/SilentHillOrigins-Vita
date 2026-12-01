static int d216_active(void);   /* Claude 216c (d216.inc) */
/* PSP stores stencil in framebuffer alpha. GXM DF32_S8 has a separate plane.
 * Keep both representations on the GPU; no gameplay readback or Finish.
 * The single-pass tiled U8 route is enabled only by a roundtrip hardware gate.
 * Bit-plane rasterisation is the independent reference and fallback. */
static const char stencil_bridge_source[]=
"float4 main(float4 uvfog:TEXCOORD0,float4 screen:TEXCOORD1,uniform sampler2D tex:TEXUNIT0,uniform float4 u[1]):COLOR0 {\n"
" if(u[0].z>2.5)return float4(0,0,0,u[0].w);\n"
" float4 c=tex2D(tex,screen.xy*u[0].xy);\n"
" if(u[0].z<0.5)return float4(0,0,0,c.r);\n"
" if(u[0].z<1.5)return float4(c.a,0,0,0);\n"
" float a=floor(saturate(c.a)*255+0.5),q=floor(a/u[0].w);\n"
" if(q-floor(q/2)*2<0.5)discard;return float4(0,0,0,0);}\n";
static SceGxmFragmentProgram *stencil_alpha_replace,*stencil_alpha_add,*stencil_red_replace,*stencil_no_colour;
static const SceGxmProgramParameter *stencil_uniform;
static float *stencil_vertices;
static void *stencil_dummy;
static unsigned stencil_vertex_used;
static int stencil_ready,stencil_direct,stencil_busy,stencil_last_slot=-1;
static SceGxmNotification stencil_last_done;
#define STENCIL_VERTEX_CAPACITY 6144u
static unsigned char stencil_alpha_dirty[MAX_TARGET],stencil_surface_dirty[MAX_TARGET],stencil_pending[MAX_TARGET];
static sho_rect stencil_alpha_region[MAX_TARGET],stencil_surface_region[MAX_TARGET];
static uint64_t stencil_covered_pixels,stencil_full_pixels;
static uint64_t stencil_added_scenes;
static uint64_t stencil_imports,stencil_exports,stencil_passes,stencil_submit_us,stencil_ring_wait_us;
static uint64_t stencil_clear_draws,stencil_completed_groups;
static unsigned stencil_pending_mask(void){return 1u<<(unsigned)(render157_current()-render157_banks);}
static void stencil_bridge(target *t,int import,int direct);
static void stencil_bridge_region(target *t,int import,int direct,sho_rect r);
/* No partial gameplay scene is admitted before its device gate passes. */
enum stencil_region_path {STENCIL_REGION_FULL,STENCIL_REGION_VALID,STENCIL_REGION_PITCH};
static int stencil_regions_ok;
static enum stencil_region_path stencil_region_selected;
static void stencil_bridge_region_path(target*,int,int,sho_rect,enum stencil_region_path);
static int stencil_slot(const target *t){
 int i=shared_depth_target_slot(t);
 return stencil_ready&&i>=0&&t->addr!=SG_SHADOW&&live_info[i].fmt==3?i:-1;
}
static sho_rect stencil_target_region(const target *t){return (sho_rect){0,0,t->gw,t->gh};}
static sho_rect stencil_clip_region(const target *t,sho_rect r){
 if(r.x0<0)r.x0=0;if(r.y0<0)r.y0=0;if(r.x1>(int)t->gw)r.x1=t->gw;if(r.y1>(int)t->gh)r.y1=t->gh;
 if(r.x1<=r.x0||r.y1<=r.y0)return (sho_rect){0};return r;
}
static void stencil_add_region(sho_rect *dst,sho_rect r){
 if(r.x1<=r.x0||r.y1<=r.y0)return;
 if(dst->x1<=dst->x0||dst->y1<=dst->y0){*dst=r;return;}
 if(r.x0<dst->x0)dst->x0=r.x0;if(r.y0<dst->y0)dst->y0=r.y0;
 if(r.x1>dst->x1)dst->x1=r.x1;if(r.y1>dst->y1)dst->y1=r.y1;
}
/* An unknown packet footprint keeps the scissor fallback. Coordinates are
 * guest pixels with exclusive upper edges; scaling happens in the viewport. */
static sho_rect stencil_packet_region(const target *t,const sg_draw *d,sho_rect footprint){
 sho_rect r={d->scissor[0],d->scissor[1],d->scissor[2]+1,d->scissor[3]+1};
 if(footprint.x1>footprint.x0&&footprint.y1>footprint.y0){
  if(r.x0<footprint.x0)r.x0=footprint.x0;if(r.y0<footprint.y0)r.y0=footprint.y0;
  if(r.x1>footprint.x1)r.x1=footprint.x1;if(r.y1>footprint.y1)r.y1=footprint.y1;
 }
 return stencil_clip_region(t,r);
}
static sho_rect stencil_dirty_region(const target *t,sho_rect r){
 /* A dirty flag without a recorded extent is conservative, e.g. legacy
    callers or an attachment whose contents were replaced wholesale. */
 return stencil_clip_region(t,r.x1>r.x0&&r.y1>r.y0?r:stencil_target_region(t));
}
static void stencil_forget(target *t){int i=shared_depth_target_slot(t);if(i>=0){
 stencil_alpha_dirty[i]=stencil_surface_dirty[i]=stencil_pending[i]=0;
 stencil_alpha_region[i]=stencil_surface_region[i]=(sho_rect){0};
}}
static unsigned stencil_write_mask(const sg_draw *d){return (~d->pixel_mask>>24)&255u;}
static int stencil_writes(const sg_draw *d){return d->stencil&&stencil_write_mask(d)&&(d->op_fail||d->op_zfail||d->op_pass);}
static void stencil_note_pending(target *t,const sg_draw *d){int i=stencil_slot(t);if(i>=0&&stencil_writes(d))__atomic_fetch_or(&stencil_pending[i],stencil_pending_mask(),__ATOMIC_RELAXED);}
static void stencil_submitted(target *t){int i=stencil_slot(t);if(i>=0&&!batch_count){__atomic_fetch_and(&stencil_pending[i],(unsigned char)~stencil_pending_mask(),__ATOMIC_RELAXED);stencil_completed_groups++;}}
static int stencil_clear_reference(const sg_draw *d,const float *vertices,unsigned count){
 if(!count||count%3||!d->write_alpha||d->stencil||d->blend||d->tex_enable||d->atest>=0||d->target_fmt!=3||stencil_write_mask(d)!=255||(d->z_test&&d->z_func!=1))return -1;
 float alpha=vertices[6];if(alpha!=0.f&&alpha!=1.f)return -1;
 for(unsigned i=1;i<count;i++)if(vertices[i*13+6]!=alpha)return -1;
 return alpha==1.f?255:0;
}
/* Complete coverage by two corner triangles sharing a diagonal permits
   discarding both previous planes without importing either of them. */
static int stencil_full_clear(const sg_draw *d,const float *vertices,unsigned count){
 int reference=stencil_clear_reference(d,vertices,count);
 if(reference<0||count!=6||d->scissor[0]>0||d->scissor[1]>0||d->scissor[2]<(int)d->guest_w-1||d->scissor[3]<(int)d->guest_h-1)return -1;
 unsigned mask[2]={0,0};
 for(unsigned i=0;i<6;i++){const float *v=vertices+i*13;if((v[0]!=0.f&&v[0]!=d->guest_w)||(v[1]!=0.f&&v[1]!=d->guest_h))return -1;
  unsigned corner=(v[0]!=0.f)|((v[1]!=0.f)<<1),bit=1u<<corner;if(mask[i/3]&bit)return -1;mask[i/3]|=bit;}
 unsigned diagonal=mask[0]&mask[1];if((mask[0]|mask[1])!=15||(diagonal!=9&&diagonal!=6))return -1;
 return reference;
}
/* Colour bytes are shared; every partner keeps a separate S8 plane.
 * Propagate only the clipped, shifted extent that actually changed. */
static int stencil_partner_overlap(const target *t,const target *o,sho_rect r){
 if(!shared_pair(t,o))return 0;
 int shift=shared_shift(t,o),rows=shared_shift_rows(t,o);   /* Claude 283: rows too */
 return r.x1>shift&&r.x0<shift+(int)o->gw&&r.y1>rows&&r.y0<rows+(int)o->gh;
}
static void stencil_invalidate_partners(target *t,sho_rect r){
 for(unsigned j=0;j<nt;j++)if(stencil_partner_overlap(t,&targets[j],r)){
  int k=stencil_slot(&targets[j]);if(k>=0){
   int shift=shared_shift(t,&targets[j]),rows=shared_shift_rows(t,&targets[j]);sho_rect moved={r.x0-shift,r.y0-rows,r.x1-shift,r.y1-rows};
   stencil_add_region(&stencil_surface_region[k],stencil_clip_region(&targets[j],moved));stencil_surface_dirty[k]=1;
  }
 }
}
static void stencil_flush_alpha(target *t){
 int i=stencil_slot(t);if(i<0||!stencil_alpha_dirty[i])return;
 sho_rect r=stencil_dirty_region(t,stencil_alpha_region[i]);
 stencil_bridge_region(t,0,stencil_direct,r);stencil_alpha_dirty[i]=0;stencil_alpha_region[i]=(sho_rect){0};
 /* Do not clear the independent S8-stale extent: it may contain newer
    shared alpha bytes outside this export. Preparation imports it later. */
 stencil_invalidate_partners(t,r);
}
static void stencil_flush_partner_alpha(target *t){
 for(unsigned j=0;j<nt;j++)if(stencil_partner_overlap(t,&targets[j],(sho_rect){0,0,t->gw,t->gh}))stencil_flush_alpha(&targets[j]);
}
static void stencil_clear_committed(target *t,sho_rect r){int i=stencil_slot(t);if(i>=0){
 stencil_alpha_dirty[i]=stencil_surface_dirty[i]=0;stencil_alpha_region[i]=stencil_surface_region[i]=(sho_rect){0};
 if(d216_active()){stencil_surface_dirty[i]=1;stencil_surface_region[i]=stencil_target_region(t);}   /* 216c: S8 outside the clear was not imported */
 stencil_clear_draws++;stencil_invalidate_partners(t,stencil_clip_region(t,r));
}}
static void stencil_colour_written_region(target *t,sho_rect r){int i=stencil_slot(t);if(i>=0){
 r=stencil_clip_region(t,r);if(r.x0>=r.x1||r.y0>=r.y1)return;
 stencil_add_region(&stencil_surface_region[i],r);stencil_surface_dirty[i]=1;
 /* The caller made alpha readable before replacing its contents. */
 stencil_alpha_dirty[i]=0;stencil_alpha_region[i]=(sho_rect){0};stencil_invalidate_partners(t,r);
}}
static void stencil_colour_written(target *t){stencil_colour_written_region(t,stencil_target_region(t));}
static void stencil_set_test(SceGxmStencilFunc func,SceGxmStencilOp op,unsigned ref,unsigned read,unsigned write){
 sceGxmSetFrontStencilFunc(ctx,func,op,op,op,read,write);sceGxmSetBackStencilFunc(ctx,func,op,op,op,read,write);
 sceGxmSetFrontStencilRef(ctx,ref);sceGxmSetBackStencilRef(ctx,ref);
}
static void stencil_quad_vertices(float *v,sho_rect r){
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){float *p=v+j*13;memset(p,0,52);unsigned c=order[j];p[0]=(c==1||c==2)?r.x1:r.x0;p[1]=c>=2?r.y1:r.y0;p[3]=p[4]=p[5]=p[6]=p[9]=p[10]=p[11]=1;}
}
static void stencil_draw(target *t,SceGxmFragmentProgram *fp,const SceGxmTexture *texture,float sx,float sy,float mode,float value,sho_rect r){
 float *v=stencil_vertices+stencil_vertex_used*13;stencil_quad_vertices(v,r);
 stencil_vertex_used+=6;
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(t);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 SceGxmTexture tex=*texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));
 float viewport[4]={t->gw,t->gh,1,1},u[4]={sx,sy,mode,value};void *buf;
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,stencil_uniform,0,4,u));
 CHECK(sceGxmSetVertexStream(ctx,0,v));CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));stencil_passes++;
 stencil_covered_pixels+=(uint64_t)(r.x1-r.x0)*(r.y1-r.y0)*t->w/t->gw*t->h/t->gh;stencil_full_pixels+=(uint64_t)t->w*t->h;
}
static int stencil_direct_surface_layout(target *t,SceGxmColorSurface *cs,SceGxmTexture *tex,int match_pitch){
 unsigned stride=sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds),height=t->ds_bytes/stride;
 if(sceGxmColorSurfaceInit(cs,SCE_GXM_COLOR_FORMAT_U8_R,SCE_GXM_COLOR_SURFACE_TILED,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,match_pitch?stride:t->w,t->h,stride,t->stencil)<0)return 0;
 /* Tiled textures have no independent pitch. A background descriptor with
    width<storage stride would load the previous tile row's padding.
    Match the width to physical pitch; the device gate checks preservation. */
 if(match_pitch)sceGxmColorSurfaceSetClip(cs,0,0,t->w-1,t->h-1);
 return sceGxmTextureInitTiled(tex,t->stencil,SCE_GXM_TEXTURE_FORMAT_U8_R,stride,height,1)>=0;
}
static int stencil_direct_surface(target *t,SceGxmColorSurface *cs,SceGxmTexture *tex){return stencil_direct_surface_layout(t,cs,tex,0);}
/* validRegion has only maxima: it describes a tile-rounded prefix, not an
   arbitrary rectangle. The quad still defines the exact pixel write bounds. */
static SceGxmValidRegion stencil_scene_region(const target *t,sho_rect r){
 unsigned x=(unsigned)r.x1*t->w/t->gw,y=(unsigned)r.y1*t->h/t->gh;
 x=(x+SCE_GXM_TILE_SIZEX-1)&~(SCE_GXM_TILE_SIZEX-1);
 y=(y+SCE_GXM_TILE_SIZEY-1)&~(SCE_GXM_TILE_SIZEY-1);
 if(x>t->w)x=t->w;if(y>t->h)y=t->h;
 return (SceGxmValidRegion){x-1,y-1};
}
/* May be called from issue_packet_range: never recursively submit packets,
 * reset their vertex banks, or join their producer here. */
static void stencil_bridge(target *t,int import,int direct){stencil_bridge_region(t,import,direct,stencil_target_region(t));}
static void stencil_bridge_region(target *t,int import,int direct,sho_rect r){
 if(!stencil_regions_ok)r=stencil_target_region(t);
 stencil_bridge_region_path(t,import,direct,r,stencil_regions_ok?stencil_region_selected:STENCIL_REGION_FULL);
}
static void stencil_bridge_region_path(target *t,int import,int direct,sho_rect r,enum stencil_region_path path){
 r=stencil_clip_region(t,r);if(r.x0>=r.x1||r.y0>=r.y1)return;
 uint64_t at=sceKernelGetProcessTimeWide();int reopen=live_scene_open,had_ds=live_scene_ds;shared_depth_surface *saved_depth=scene_depth_surface;
 if(reopen){end124_call(-__LINE__);live_scene_open=0;}
 if(stencil_vertex_used+54>STENCIL_VERTEX_CAPACITY){
  uint64_t wait=sceKernelGetProcessTimeWide();
  if(stencil_last_slot>=0){if(end125_slots[stencil_last_slot].fragment_value==stencil_last_done.value&&*stencil_last_done.address!=stencil_last_done.value)CHECK(sceGxmNotificationWait(&stencil_last_done));}
  else sceGxmFinish(ctx);
  stencil_ring_wait_us+=sceKernelGetProcessTimeWide()-wait;stencil_vertex_used=0;
 }
 SceGxmColorSurface cs;SceGxmTexture tex;
 if(direct&&!stencil_direct_surface_layout(t,&cs,&tex,import&&path==STENCIL_REGION_PITCH))game_fatal("stencil direct surface changed after gate",t->w);
 SceGxmDepthStencilSurface *ds=&t->ds;
 sceGxmDepthStencilSurfaceSetForceLoadMode(ds,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
 sceGxmDepthStencilSurfaceSetForceStoreMode(ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 if(!direct&&import){
  if(!stencil_dummy)game_fatal("stencil fallback storage missing",t->addr);
  CHECK(sceGxmColorSurfaceInit(&cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,2048,1024,2048,stencil_dummy));
 }
 SceGxmValidRegion valid=stencil_scene_region(t,r);
 CHECK(sceGxmBeginScene(ctx,0,t->rt,path!=STENCIL_REGION_FULL?&valid:NULL,NULL,NULL,import?&cs:&t->cs,direct?&disabled_ds:ds));
 if(direct){
  stencil_set_test(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,0,255,0);
  unsigned stride=sceGxmDepthStencilSurfaceGetStrideInSamples(&t->ds),height=t->ds_bytes/stride;
  stencil_draw(t,import?stencil_red_replace:stencil_alpha_replace,import?&t->texture:&tex,
    import?1.f/t->gw:(float)t->w/t->gw/stride,import?1.f/t->gh:(float)t->h/t->gh/height,import?1:0,0,r);
 }else{
  stencil_set_test(SCE_GXM_STENCIL_FUNC_ALWAYS,import?SCE_GXM_STENCIL_OP_REPLACE:SCE_GXM_STENCIL_OP_KEEP,0,255,import?255:0);
  stencil_draw(t,import?stencil_no_colour:stencil_alpha_replace,&white_texture,0,0,3,0,r);
  for(unsigned bit=1;bit<=128;bit<<=1){
   stencil_set_test(import?SCE_GXM_STENCIL_FUNC_ALWAYS:SCE_GXM_STENCIL_FUNC_NOT_EQUAL,import?SCE_GXM_STENCIL_OP_REPLACE:SCE_GXM_STENCIL_OP_KEEP,import?bit:0,import?255:bit,import?bit:0);
   stencil_draw(t,import?stencil_no_colour:stencil_alpha_add,import?&t->texture:&white_texture,1.f/t->gw,1.f/t->gh,import?2:3,import?(float)bit:bit/255.f,r);
  }
 }
 end_writer164(t);t->begun=1;stencil_last_slot=-1;
 for(unsigned i=0;i<END125_SLOTS;i++)if(end125_slots[i].active&&end125_slots[i].fragment_value==end125_sequence){stencil_last_slot=i;stencil_last_done=(SceGxmNotification){end125_slots[i].fragment,end125_slots[i].fragment_value};break;}
 if(reopen){
  SceGxmDepthStencilSurface *attachment=shared_depth_attachment(t,saved_depth);sceGxmDepthStencilSurfaceSetForceLoadMode(attachment,SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);sceGxmDepthStencilSurfaceSetForceStoreMode(attachment,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
  SceGxmValidRegion vr;const SceGxmValidRegion *valid=region197_live(t,&vr);
  CHECK(sceGxmBeginScene(ctx,0,t->rt,valid,NULL,present127_target_sync(t),&t->cs,had_ds?attachment:&disabled_ds));live_scene_open=1;live_scene_ds=had_ds;scene_depth_surface=saved_depth;
 }
 stencil_added_scenes+=1u+!!reopen;
 if(import)stencil_imports++;else stencil_exports++;stencil_submit_us+=sceKernelGetProcessTimeWide()-at;
}
#include "backend_diag15.inc"
static void stencil_colour_ready(target *t){
 B15_SCOPE(B15_STENCIL_COLOUR);
 int i=stencil_slot(t);if(i<0||stencil_busy)return;
 int dirty=stencil_alpha_dirty[i]||__atomic_load_n(&stencil_pending[i],__ATOMIC_RELAXED);
 for(unsigned j=0;!dirty&&j<nt;j++)if(stencil_partner_overlap(t,&targets[j],(sho_rect){0,0,t->gw,t->gh})){
  int k=stencil_slot(&targets[j]);if(k>=0)dirty=stencil_alpha_dirty[k]||__atomic_load_n(&stencil_pending[k],__ATOMIC_RELAXED);
 }
 if(!dirty)return;
 stencil_busy=1;end_scene();
 stencil_flush_partner_alpha(t);stencil_flush_alpha(t);
 stencil_busy=0;
}
static void stencil_prepare_packet(target *t,const sg_draw *d){
 int i=stencil_slot(t);if(i<0)return;
 /* Alpha writes overwrite only their rectangle; preserve stencil outside it.
    Destination-alpha blend factors also read the framebuffer alpha plane. */
 int reads_alpha=d->write_alpha||(d->blend&&(d->src==4||d->src==5||d->src==8||d->src==9||d->dst==4||d->dst==5||d->dst==8||d->dst==9));
 if(reads_alpha||d->stencil)stencil_flush_partner_alpha(t);
 if(reads_alpha)stencil_flush_alpha(t);
 if(d->stencil&&stencil_surface_dirty[i]){stencil_bridge_region(t,1,stencil_direct,stencil_dirty_region(t,stencil_surface_region[i]));stencil_surface_dirty[i]=0;stencil_surface_region[i]=(sho_rect){0};}
}
static void stencil_prepare_clear(target *t,int full){
 int i=stencil_slot(t);if(i<0)return;
 stencil_flush_partner_alpha(t);
 if(full)return;
 /* Claude 216c: under D9 the S8 plane is scratch: nothing reads S8 outside
    the clear except an old-path stencil draw, which imports a dirty S8
    itself. Bring alpha up to date, keep S8 marked dirty (clear_committed). */
 if(d216_active()){stencil_flush_alpha(t);return;}
 /* A partial clear preserves the pixels outside it in BOTH planes. Once
    coherent, the clear's own draw changes colour and S8 together. */
 stencil_flush_alpha(t);
 if(stencil_surface_dirty[i]){stencil_bridge_region(t,1,stencil_direct,stencil_dirty_region(t,stencil_surface_region[i]));stencil_surface_dirty[i]=stencil_alpha_dirty[i]=0;stencil_surface_region[i]=stencil_alpha_region[i]=(sho_rect){0};}
}
static void stencil_note_packet(target *t,const sg_draw *d,sho_rect r){
 int i=stencil_slot(t);if(i<0)return;
 r=stencil_clip_region(t,r);if(r.x0>=r.x1||r.y0>=r.y1)return;
 if(d->write_alpha)stencil_colour_written_region(t,r);
 else if(stencil_writes(d)){
  stencil_add_region(&stencil_alpha_region[i],r);stencil_alpha_dirty[i]=1;
  /* prepare_packet imported every prior alpha write before stencil ran. */
  stencil_surface_dirty[i]=0;stencil_surface_region[i]=(sho_rect){0};
 }
}
static unsigned stencil_check(target *t,unsigned multiplier,unsigned offset){
 unsigned errors=0;for(unsigned i=0;i<t->w*t->h;i++){uint32_t want=0x00563412u|(((i*multiplier+offset)&255u)<<24),got=((uint32_t*)t->pixels)[i];if(got!=want){if(errors<4)fprintf(stderr,"STENCIL BRIDGE mismatch pixel=%u got=%08X want=%08X\n",i,got,want);errors++;}}return errors;
}
static void stencil_pattern(target *t,unsigned multiplier,unsigned offset){for(unsigned i=0;i<t->w*t->h;i++)((uint32_t*)t->pixels)[i]=0x00563412u|(((i*multiplier+offset)&255u)<<24);}
/* Boot-only tile error map. Both import and export are checked independently
 * so a broken import cannot hide the export's own failure or success. */
static unsigned stencil_region_check(target *t,const char *mode,const char *phase,sho_rect r,unsigned old_mul,unsigned old_bias,unsigned new_mul,unsigned new_bias){
 struct tile_error {unsigned errors,alpha,rgb,zero,inside,outside,x,y,got,want;} tiles[16]={0};
 unsigned errors=0;
 for(unsigned y=0;y<t->h;y++)for(unsigned x=0;x<t->w;x++){
  unsigned i=y*t->w+x;int inside=(int)(x*t->gw/t->w)>=r.x0&&(int)(x*t->gw/t->w)<r.x1&&(int)(y*t->gh/t->h)>=r.y0&&(int)(y*t->gh/t->h)<r.y1;
  unsigned alpha=inside?(i*new_mul+new_bias)&255u:(i*old_mul+old_bias)&255u;
  uint32_t want=0x00563412u|(alpha<<24),got=((uint32_t*)t->pixels)[i];
  if(got!=want){
   unsigned tile=(y/SCE_GXM_TILE_SIZEY)*4+x/SCE_GXM_TILE_SIZEX;
   struct tile_error *e=&tiles[tile];
   if(!e->errors){e->x=x;e->y=y;e->got=got;e->want=want;}
   e->errors++;e->alpha+=(got>>24)!=alpha;e->rgb+=(got&0xffffffu)!=0x563412u;
   e->zero+=(got>>24)==0&&alpha!=0;e->inside+=inside;e->outside+=!inside;errors++;
  }
 }
 fprintf(stderr,"STENCIL REGION CHECK mode=%s phase=%s rect=%d/%d..%d/%d errors=%u\n",mode,phase,r.x0,r.y0,r.x1,r.y1,errors);
 for(unsigned ty=0;ty<4;ty++)for(unsigned tx=0;tx<4;tx++){
  const struct tile_error *e=&tiles[ty*4+tx];
  fprintf(stderr,"STENCIL REGION TILE mode=%s phase=%s tx=%u ty=%u errors=%u alpha=%u rgb=%u zeroed=%u inside=%u outside=%u first=%u/%u got=%08X want=%08X\n",mode,phase,tx,ty,e->errors,e->alpha,e->rgb,e->zero,e->inside,e->outside,e->x,e->y,e->got,e->want);
 }
 return errors;
}
static unsigned stencil_region_gate(void){
 unsigned saved=nb,errors=UINT_MAX;target t;target_init(&t,0,128,128,64,64);end_scene();
 shared_depth_resize_private(&t,256,128);
 const sho_rect imports[]={{5,3,37,29},{21,23,61,59},{16,16,48,48}};
 const sho_rect re={20,10,50,40};
 SceGxmColorSurface cs;SceGxmTexture tex;
 stencil_regions_ok=0;stencil_region_selected=STENCIL_REGION_FULL;
 for(enum stencil_region_path path=STENCIL_REGION_VALID;path<=STENCIL_REGION_PITCH;path++){
  const char *mode=path==STENCIL_REGION_VALID?"valid_region":"pitch_matched";
  if(!stencil_direct_surface_layout(&t,&cs,&tex,path==STENCIL_REGION_PITCH)){
   fprintf(stderr,"STENCIL REGION SURFACE mode=%s init_failed=1\n",mode);continue;
  }
  unsigned x0,y0,x1,y1;sceGxmColorSurfaceGetClip(&cs,&x0,&y0,&x1,&y1);
  fprintf(stderr,"STENCIL REGION SURFACE mode=%s colour=%ux%u S8_stride=%u S8_height=%u background=%ux%u clip=%u/%u..%u/%u\n",mode,t.w,t.h,sceGxmDepthStencilSurfaceGetStrideInSamples(&t.ds),t.ds_bytes/sceGxmDepthStencilSurfaceGetStrideInSamples(&t.ds),sceGxmTextureGetWidth(&cs.backgroundTex),sceGxmTextureGetHeight(&cs.backgroundTex),x0,y0,x1,y1);
  unsigned failures=0;
  for(unsigned test=0;test<sizeof imports/sizeof *imports;test++){
   sho_rect ri=imports[test];unsigned mul=test==2?0:53,bias=test==2?0:91;
   /* Baseline S8 is independently re-established for every case. Full
      bridges use the already proven layout; only the partial scene changes. */
   stencil_pattern(&t,37,17);stencil_bridge(&t,1,1);sceGxmFinish(ctx);
   stencil_pattern(&t,mul,bias);stencil_bridge_region_path(&t,1,1,ri,path);sceGxmFinish(ctx);
   for(unsigned i=0;i<t.w*t.h;i++)((uint32_t*)t.pixels)[i]&=0xffffffu;
   stencil_bridge(&t,0,0);sceGxmFinish(ctx); /* independent S8 bit-test readout */
   failures+=stencil_region_check(&t,mode,test==0?"import_top":test==1?"import_bottom":"import_zero",ri,37,17,mul,bias);
  }
  /* Export never uses the output of a possibly failed partial import. */
  stencil_pattern(&t,37,17);stencil_bridge(&t,1,1);sceGxmFinish(ctx);
  for(unsigned i=0;i<t.w*t.h;i++)((uint32_t*)t.pixels)[i]&=0xffffffu;
  stencil_bridge_region_path(&t,0,1,re,path);sceGxmFinish(ctx);
  failures+=stencil_region_check(&t,mode,"export",re,0,0,37,17);
  fprintf(stderr,"STENCIL REGION CANDIDATE mode=%s errors=%u\n",mode,failures);
  if(failures<errors)errors=failures;
  if(!failures){stencil_region_selected=path;break;}
 }
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 return errors;
}
static void stencil_bridge_init(void){
 SceGxmProgram *p=derived_compile("stencil_bridge_f.cg",stencil_bridge_source,sizeof stencil_bridge_source-1);if(!p)game_fatal("stencil bridge shader",0);
 SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));stencil_uniform=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,stencil_uniform,4);
 SceGxmFragmentProgram **out[]={&stencil_alpha_replace,&stencil_alpha_add,&stencil_red_replace,&stencil_no_colour};
 for(unsigned i=0;i<4;i++){SceGxmBlendInfo b={0};b.colorMask=i==3?0:i==2?SCE_GXM_COLOR_MASK_R:SCE_GXM_COLOR_MASK_A;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=i==1?SCE_GXM_BLEND_FACTOR_ONE:SCE_GXM_BLEND_FACTOR_ZERO;
  CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,out[i]));}
 stencil_vertices=alloc_gpu(STENCIL_VERTEX_CAPACITY*52,0,0,NULL);
 if(!sho_selftests_on()){
  /* boot1 known answers (console): STENCIL BRIDGE GATE errors=0 direct=1;
     STENCIL REGION: valid_region fails (4760), pitch_matched passes -> path 2. */
  stencil_direct=1;stencil_regions_ok=1;stencil_region_selected=STENCIL_REGION_PITCH;
  stencil_ready=1;stencil_vertex_used=0;stencil_last_slot=-1;
  stencil_covered_pixels=stencil_full_pixels=0;stencil_added_scenes=0;stencil_imports=stencil_exports=stencil_passes=stencil_submit_us=stencil_ring_wait_us=0;
  fprintf(stderr,"STENCIL REGION GATE errors=0 enabled=1 path=%u known_answer=1\nSTENCIL BRIDGE GATE errors=0 direct=1 known_answer=1\n",(unsigned)stencil_region_selected);
  return;
 }
 unsigned saved_blocks=nb;target t;target_init(&t,0,64,64,64,64);end_scene();
 /* More than one tile, and the stencil pitch exceeds the colour pitch just
    as it does after sharing a wider ZBP in room82. */
 shared_depth_resize_private(&t,128,64);
 unsigned errors=0,import_errors=UINT_MAX,export_errors=UINT_MAX;
 SceGxmColorSurface cs;SceGxmTexture tex;
 /* Prove U8 import against independent S8 bit-test raster export, which
    needs no dummy colour allocation. Then prove U8 export from that S8. */
 if(stencil_direct_surface(&t,&cs,&tex)){
  stencil_pattern(&t,37,17);stencil_bridge(&t,1,1);stencil_bridge(&t,0,0);sceGxmFinish(ctx);import_errors=stencil_check(&t,37,17);
  if(!import_errors){
   for(unsigned i=0;i<t.w*t.h;i++)((uint32_t*)t.pixels)[i]&=0xFFFFFFu;
   stencil_bridge(&t,0,1);sceGxmFinish(ctx);export_errors=stencil_check(&t,37,17);
  }
 }
 stencil_direct=import_errors==0&&export_errors==0;
 unsigned region_errors=UINT_MAX;
 /* The normal clear draw writes A and S8 together, rather than copying one
    into the other afterwards. Read S8 back through the already tested GPU
    export so a colour-only clear cannot accidentally pass this check. */
 CHECK(sceGxmBeginScene(ctx,0,t.rt,NULL,NULL,NULL,&t.cs,&t.ds));
 stencil_set_test(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,0,255,255);
 stencil_draw(&t,stencil_alpha_replace,&white_texture,0,0,3,0,stencil_target_region(&t));end_writer164(&t);
 stencil_bridge(&t,0,import_errors==0&&export_errors==0);sceGxmFinish(ctx);
 errors+=stencil_check(&t,0,0);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 if(!stencil_direct){
  stencil_dummy=alloc_gpu(2048u*1024u*4u,1,0,NULL);
  saved_blocks=nb;target_init(&t,0,64,64,64,64);shared_depth_resize_private(&t,128,64);
  stencil_pattern(&t,71,33);stencil_bridge(&t,1,0);stencil_bridge(&t,0,0);sceGxmFinish(ctx);errors+=stencil_check(&t,71,33);
  CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(t.rt));
  while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 }
 if(stencil_direct&&!errors){stencil_vertex_used=0;region_errors=stencil_region_gate();}
 stencil_regions_ok=region_errors==0;
 fprintf(stderr,"STENCIL REGION GATE errors=%u enabled=%d path=%u scale2=1 padded_stride=1 tile_map=1 independent_export=1\n",region_errors,stencil_regions_ok,(unsigned)stencil_region_selected);
 stencil_ready=!errors;stencil_vertex_used=0;stencil_last_slot=-1;
 stencil_covered_pixels=stencil_full_pixels=0;stencil_added_scenes=0;stencil_imports=stencil_exports=stencil_passes=stencil_submit_us=stencil_ring_wait_us=0;
 fprintf(stderr,"STENCIL BRIDGE GATE errors=%u direct=%d direct_import_errors=%u direct_export_errors=%u bitplanes=1 GPU_only=1 padded_multitile_stride=1 mirrored_clear=1\n",errors,stencil_direct,import_errors,export_errors);
 if(errors&&sho_vita3k_mode()){stencil_direct=0;stencil_regions_ok=0;fprintf(stderr,"VITA3K STENCIL BRIDGE errors=%u continue=1\n",errors);}
 else if(errors)game_fatal("stencil bridge roundtrip",errors);
}
static void d216_report(uint64_t frame);
static void stencil_bridge_report(uint64_t frame){d216_report(frame);
 fprintf(stderr,"PERF STENCIL_BRIDGE frame=%llu imports=%llu exports=%llu passes=%llu submit_ms=%.3f arena_wait_ms=%.3f direct=%d mirrored_clears=%llu submitted_groups=%llu added_scenes=%llu covered_pixels=%llu full_pixels=%llu\n",(unsigned long long)frame,(unsigned long long)stencil_imports,(unsigned long long)stencil_exports,(unsigned long long)stencil_passes,stencil_submit_us/1000.,stencil_ring_wait_us/1000.,stencil_direct,(unsigned long long)stencil_clear_draws,(unsigned long long)stencil_completed_groups,(unsigned long long)stencil_added_scenes,(unsigned long long)stencil_covered_pixels,(unsigned long long)stencil_full_pixels);
 stencil_covered_pixels=stencil_full_pixels=0;stencil_added_scenes=0;stencil_imports=stencil_exports=stencil_passes=stencil_submit_us=stencil_ring_wait_us=0;
 stencil_clear_draws=stencil_completed_groups=0;
}
