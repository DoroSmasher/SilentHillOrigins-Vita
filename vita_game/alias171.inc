/* Claude 171: resolve aliased render-target rows on the GPU.
 *
 * Origins keeps several targets in overlapping VRAM: 0404C000 (8888, stride
 * 512) rows 272.. are the bytes of 040D4000 (565, stride 1024) rows 0..; every
 * aliasing pair in the game has the same 2048-byte pitch, one 16-bit and one
 * 32-bit format. When import_target_rows needs rows of t whose bytes a dirty
 * target k holds, resolve_rows exported k to RAM (full sceGxmFinish), and the
 * import copied the bytes back on the CPU (another drain when rows changed).
 * The mirror in the hospital did this every frame (121 ms).
 *
 * Here the same bytes are produced on the GPU, in submission order: one pass
 * into t samples k and reproduces export + import bit for bit -- export packs
 * the top-left sample of each 2x2 guest pixel (sho_pack_row2) to the guest
 * format, import unpacks the guest pixel (sho_expand_row2) to all four
 * samples. RAM is not written: k stays dirty there, t's GPU copy now holds
 * what RAM would have held, so the rows are not re-imported. A boot selftest
 * compares the pass with the CPU reference for every format pair and leaves
 * the path off on any mismatch. Anything not proved simple (pitch, column
 * offset, odd 16-bit columns, t dirty in the region, a third dirty owner)
 * keeps the export. Flag: alias171_enabled. */
static const char alias171_source[]=
"float byte8(float c){return floor(saturate(c)*255+0.5);}\n"
"float pack16(float4 c,float f){\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" if(f<0.5)return floor(r/8)+floor(g/4)*32+floor(b/8)*2048;\n"
" if(f<1.5)return floor(r/8)+floor(g/8)*32+floor(b/8)*1024+floor(a/128)*32768;\n"
" return floor(r/16)+floor(g/16)*16+floor(b/16)*256+floor(a/16)*4096;\n"
"}\n"
"float4 unpack16(float q,float f){\n"
" float r,g,b,a=255;\n"
" if(f<0.5){float r5=q-floor(q/32)*32,g6=floor(q/32)-floor(q/2048)*64,b5=floor(q/2048);\n"
"  r=floor((r5*255+0.5)/31);g=floor((g6*255+0.5)/63);b=floor((b5*255+0.5)/31);}\n"
" else if(f<1.5){float r5=q-floor(q/32)*32,g5=floor(q/32)-floor(q/1024)*32,b5=floor(q/1024)-floor(q/32768)*32;\n"
"  r=floor((r5*255+0.5)/31);g=floor((g5*255+0.5)/31);b=floor((b5*255+0.5)/31);a=q>=32768?255:0;}\n"
" else{r=(q-floor(q/16)*16)*17;g=(floor(q/16)-floor(q/256)*16)*17;b=(floor(q/256)-floor(q/4096)*16)*17;a=floor(q/4096)*17;}\n"
" return float4(r,g,b,a);\n"
"}\n"
"/* u0: 1/src gw, 1/src gh, row offset (dst row = src row + z), mode (0 dst 32-bit <- src 16-bit, 1 dst 16-bit <- src 32-bit)\n"
"   u1: src format, dst format */\n"
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform float4 u[2]) : COLOR0 {\n"
" float x=floor(screen.x),y=floor(screen.y),sy=(y-u[0].z+0.25)*u[0].y;\n"
" if(u[0].w<0.5){\n"
"  float q0=pack16(tex2D(tex,float2((2*x+0.25)*u[0].x,sy)),u[1].x),q1=pack16(tex2D(tex,float2((2*x+1.25)*u[0].x,sy)),u[1].x);\n"
"  float h0=floor(q0/256),h1=floor(q1/256);\n"
"  return float4(q0-h0*256,h0,q1-h1*256,h1)/255;\n"
" }\n"
" float4 c=tex2D(tex,float2((floor(x/2)+0.25)*u[0].x,sy));\n"
" float r=byte8(c.r),g=byte8(c.g),b=byte8(c.b),a=byte8(c.a);\n"
" float q=x-floor(x/2)*2<0.5?r+g*256:b+a*256;\n"
" return unpack16(q,u[1].y)/255;\n"
"}\n";
int alias171_enabled=1;
static int alias171_ok;
static SceGxmFragmentProgram *alias171_fp;static const SceGxmProgramParameter *alias171_u;
typedef struct { target *t,*k; int R; unsigned ky0,ky1,kx0,kx1; } alias171_job;
static alias171_job alias171_jobs[8];static unsigned alias171_njobs;static int alias171_collect;
static uint64_t alias171_passes,alias171_rows,alias171_us;
static unsigned alias171_reject[8];   /* off, pitch, offset, align, bounds, t_dirty, third_owner, full */
static unsigned alias171_bpp(int fmt){return fmt==3?4:2;}
static SceGxmProgram *alias171_compile_source(const char *name,const char *source,unsigned size){
 /* boot1: shipped GXP / console cache; 16-bit codes need float32 */
 const SceShaccCgCompileOptions options=sho_boot1_options(name,1,0,1);
 return sho_boot1_program(name,source,size,&options,0);
}
/* One pass: rows [ky0,ky1) x columns [kx0,kx1) of k (guest pixels) into the
 * bytes they occupy in t. Formats come from the callers (scratch targets in
 * the selftest have no live_info). */
static SceGxmProgram *alias171_compile(void){return alias171_compile_source("alias171_f.cg",alias171_source,(unsigned)(sizeof alias171_source-1));}
/* Claude c206: the pass output is constant over each 2x2 sample block (export
 * reads the top-left sample, import writes all four), yet at 2x the float
 * pack/unpack ran once per sample. GPU205 (d4g, room 82 ON): the four view
 * format transfers cost about 60 ms of GPU per frame. Now the conversion runs
 * once per guest pixel into a scale-1 scratch (same guest coordinates: the
 * screen-space vertex program passes guest positions), and a point-sampled
 * copy replicates it into t. Bytes are identical (UCHAR4 out, 8888 in); the
 * boot selftest checks both paths against the CPU reference. Regions beyond
 * the scratch keep the single pass. */
#define ALIAS206_W 1024u
#define ALIAS206_H 512u
static const char alias206_source[]=
"float4 main(float4 uvfog : TEXCOORD0,float4 screen : TEXCOORD1,uniform sampler2D tex : TEXUNIT0,uniform float4 u[1]) : COLOR0 {\n"
" return tex2D(tex,(floor(screen.xy)+0.5)*u[0].xy);\n"
"}\n";
int alias206_enabled=1;
static int alias206_ok,alias206_force_off;
static target alias206;
static SceGxmFragmentProgram *alias206_fp;static const SceGxmProgramParameter *alias206_u;
static uint64_t alias206_passes,alias206_fallbacks,alias206_samples_saved;
/* Common state of one alias pass into dst (guest coordinates), the quad at
   gpu_stream vertex `first`. */
static void alias171_pass(target *dst,SceGxmFragmentProgram *fp,const SceGxmTexture *texture,const SceGxmProgramParameter *param,const float *u,unsigned floats,unsigned first){
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(dst);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 SceGxmTexture tex=*texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));
 void *buf;float viewport[4]={(float)dst->gw,(float)dst->gh,1,1};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,param,0,floats,u));
 CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream+first*13));
 CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
}
/* Persistent scale-1 scratch (2 MiB), made once at init outside the selftest's
   block rollback. */
static void alias206_init(void){
 SceGxmProgram *p=alias171_compile_source("alias206_f.cg",alias206_source,(unsigned)(sizeof alias206_source-1));
 if(!p){fprintf(stderr,"ALIAS206 compile=0\n");return;}
 SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));
 alias206_u=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,alias206_u,4);
 SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&alias206_fp));
 target *s=&alias206;memset(s,0,sizeof *s);s->addr=0xBE206000u;s->w=s->gw=ALIAS206_W;s->h=s->gh=ALIAS206_H;
 SceGxmRenderTargetParams rp={0};rp.width=s->w;rp.height=s->h;rp.scenesPerFrame=4;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 CHECK(sceGxmCreateRenderTarget(&rp,&s->rt));
 s->pixels=alloc_gpu(ALIAS206_W*ALIAS206_H*4,1,0,NULL);
 CHECK(sceGxmColorSurfaceInit(&s->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,s->w,s->h,s->w,s->pixels));
 CHECK(sceGxmTextureInitLinearStrided(&s->texture,s->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,s->w,s->h,s->w*4));
 CHECK(sho_gxm_sampler_configure(&s->texture,SCE_GXM_TEXTURE_FILTER_POINT));
 alias206_ok=1;
}
static void alias206_report(uint64_t frame){
 fprintf(stderr,"PERF ALIAS206 frame=%llu enabled=%d ok=%d passes=%llu fallbacks=%llu samples_saved=%llu guest_resolution=1\n",
  (unsigned long long)frame,alias206_enabled,alias206_ok,(unsigned long long)alias206_passes,(unsigned long long)alias206_fallbacks,(unsigned long long)alias206_samples_saved);
 alias206_passes=alias206_fallbacks=alias206_samples_saved=0;
}
static void alias171_draw(target *t,int tfmt,target *k,int kfmt,int R,unsigned ky0,unsigned ky1,unsigned kx0,unsigned kx1){
 const int mode=alias171_bpp(tfmt)==2;   /* 1: t 16-bit <- k 32-bit */
 const unsigned tx0=mode?kx0*2:kx0/2,tx1=mode?kx1*2:kx1/2;const int ty0=(int)ky0+R,ty1=(int)ky1+R;
 if(tx0>=tx1||ty0>=ty1)return;
 stencil_colour_ready(k);
 uint64_t at=sceKernelGetProcessTimeWide();
 copy148_observe(k,C148_OTHER);copy148_draw_dependency(t,C148_OTHER);
 copy150_write(t,(sho_rect){(int)tx0,ty0,(int)tx1,ty1});
 sho_at(AT_COPY,__LINE__,t->addr,ty0,ty1,(int)tx0,(int)tx1,k->addr,ky0,kx0,171);
 end_scene();
 /* append-only until a drain: queued draws still read the stream (Sol review) */
 if(!sho_primitive_room(stream_used,0,STREAM_VERTICES,6)){complete();stream_reset();}
 float *vertices=stream+stream_used*13;const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){float *v=vertices+j*13;memset(v,0,52);unsigned c=order[j];
  v[0]=(float)((c==1||c==2)?tx1:tx0);v[1]=(float)(c>=2?ty1:ty0);v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;}
 stream_used+=6;
 stream_upload(stream_used);const unsigned first=stream_used-6;
 const float u171[8]={1.f/k->gw,1.f/k->gh,(float)R,(float)mode,(float)kfmt,(float)tfmt,0,0};
 const int c206=alias206_ok&&alias206_enabled&&!alias206_force_off&&scale>1&&tx1<=ALIAS206_W&&ty0>=0&&(unsigned)ty1<=ALIAS206_H;
 if(c206){
  /* conversion once per guest pixel into the scratch, same guest coordinates */
  SceGxmValidRegion sr={tx1-1,(unsigned)ty1-1};
  CHECK(sceGxmBeginScene(ctx,0,alias206.rt,&sr,NULL,NULL,&alias206.cs,&disabled_ds));
  alias171_pass(&alias206,alias171_fp,&k->texture,alias171_u,u171,8,first);
  CHECK(sceGxmEndScene(ctx,NULL,NULL));
  alias206_passes++;alias206_samples_saved+=(uint64_t)(tx1-tx0)*(unsigned)(ty1-ty0)*((unsigned)(scale*scale)-1u);
 }else alias206_fallbacks++;
 present127_before_target_write(t);
 SceGxmValidRegion vr197;const SceGxmValidRegion *valid197=region197_exact(t,(uint64_t)tx1*scale,(uint64_t)ty1*scale,&vr197);
 CHECK(sceGxmBeginScene(ctx,0,t->rt,valid197,NULL,present127_target_sync(t),&t->cs,&disabled_ds));
 if(c206){const float u206[4]={1.f/ALIAS206_W,1.f/ALIAS206_H,0,0};alias171_pass(t,alias206_fp,&alias206.texture,alias206_u,u206,4,first);}
 else alias171_pass(t,alias171_fp,&k->texture,alias171_u,u171,8,first);
 end_writer164(t);
 stencil_colour_written(t);
 alias171_passes++;alias171_rows+=(unsigned)(ty1-ty0);alias171_us+=sceKernelGetProcessTimeWide()-at;
}
/* resolve_rows asks before exporting k for rows [e0,e1) of k. 1: queued (the
 * import draws it after its own CPU rows), 0: export as before. */
static int alias171_plan(target *t,target *k,unsigned e0,unsigned e1){
 if(!alias171_collect||!alias171_ok||!alias171_enabled){alias171_reject[0]++;return 0;}
 const target_info *ti=&live_info[target_index(t)],*ki=&live_info[target_index(k)];
 const unsigned bt=alias171_bpp(ti->fmt),bk=alias171_bpp(ki->fmt),P=ti->stride*bt;
 if(bt==bk||ki->stride*bk!=P||!P){alias171_reject[1]++;a282_note_reject(t,k,1,0,0,(int)e0,(int)e1,ti);return 0;}
 const int64_t D=(int64_t)k->addr-(int64_t)t->addr;
 if(D%(int64_t)P){alias171_reject[2]++;return 0;}
 const int R=(int)(D/(int64_t)P);
 unsigned kx0=(unsigned)ki->x0,kx1=(unsigned)ki->x1;
 if(bk==2&&((kx0|kx1)&1)){alias171_reject[3]++;return 0;}
 const unsigned tx0=bt==2?kx0*2:kx0/2,tx1=bt==2?kx1*2:kx1/2;const int ty0=(int)e0+R,ty1=(int)e1+R;
 if(ty0<0||ty1>(int)t->gh||tx1>t->gw||e0>=e1){alias171_reject[4]++;return 0;}
 if(ti->dirty&&ti->x0<(int)tx1&&ti->x1>(int)tx0&&ti->y0<ty1&&ti->y1>ty0){alias171_reject[5]++;a282_note_reject(t,k,5,(int)tx0,(int)tx1,ty0,ty1,ti);return 0;}
 for(unsigned j=0;j<nt;j++){target *o=&targets[j];if(o==t||o==k||o->addr==SG_SHADOW||!live_info[j].dirty)continue;
  const target_info *oi=&live_info[j];
  if(sho_rects_overlap64(o->addr,oi->stride,alias171_bpp(oi->fmt),dirty_rect(oi),k->addr,ki->stride,bk,(sho_rect){(int)kx0,(int)e0,(int)kx1,(int)e1})){alias171_reject[6]++;return 0;}}
 if(alias171_njobs==8){alias171_reject[7]++;return 0;}
 alias171_jobs[alias171_njobs++]=(alias171_job){t,k,R,e0,e1,kx0,kx1};return 1;
}
/* Cheap precheck before resolve: is there a dirty owner this path can take? */
static int alias171_possible(target *t,unsigned y0,unsigned y1){
 if(!alias171_ok||!alias171_enabled)return 0;
 const target_info *ti=&live_info[target_index(t)];const unsigned bt=alias171_bpp(ti->fmt),P=ti->stride*bt;
 for(unsigned j=0;j<nt;j++){target *k=&targets[j];const target_info *ki=&live_info[j];
  if(k==t||k->addr==SG_SHADOW||!ki->dirty)continue;
  const unsigned bk=alias171_bpp(ki->fmt);if(bk==bt||ki->stride*bk!=P||!P)continue;
  const int64_t D=(int64_t)k->addr-(int64_t)t->addr;if(D%(int64_t)P)continue;
  const int R=(int)(D/(int64_t)P);
  if(ki->y0+R<(int)y1&&ki->y1+R>(int)y0)return 1;}
 return 0;
}
static void alias171_run(void){
 for(unsigned i=0;i<alias171_njobs;i++){const alias171_job *j=&alias171_jobs[i];
  alias171_draw(j->t,live_info[target_index(j->t)].fmt,j->k,live_info[target_index(j->k)].fmt,j->R,j->ky0,j->ky1,j->kx0,j->kx1);}
 alias171_njobs=0;
}
static void alias171_report(uint64_t frame){
 fprintf(stderr,"PERF ALIAS171 frame=%llu enabled=%d ok=%d passes=%llu rows=%llu ms=%.3f reject_off=%u pitch=%u offset=%u align=%u bounds=%u t_dirty=%u third_owner=%u full=%u\n",
  (unsigned long long)frame,alias171_enabled,alias171_ok,(unsigned long long)alias171_passes,(unsigned long long)alias171_rows,alias171_us/1000.,
  alias171_reject[0],alias171_reject[1],alias171_reject[2],alias171_reject[3],alias171_reject[4],alias171_reject[5],alias171_reject[6],alias171_reject[7]);
 alias171_passes=alias171_rows=alias171_us=0;memset(alias171_reject,0,sizeof alias171_reject);
}
/* CPU reference of export (pack top-left sample) + import (unpack to 2x2). */
static uint32_t alias171_expected(const uint32_t *kp,unsigned kpitch,int kfmt,int tfmt,unsigned tx,unsigned ky){
 if(alias171_bpp(tfmt)==4){
  uint32_t q0=pack_rgba(kp[(ky*2)*kpitch+(2*tx)*2],kfmt)&0xFFFF,q1=pack_rgba(kp[(ky*2)*kpitch+(2*tx+1)*2],kfmt)&0xFFFF;
  return q0|q1<<16;
 }
 uint32_t c=pack_rgba(kp[(ky*2)*kpitch+(tx/2)*2],kfmt);   /* 32-bit k: the raw word */
 return unpack_rgba((tx&1)?c>>16:c&0xFFFF,tfmt);
}
static void alias171_init(void){
 SceGxmProgram *p=alias171_compile();
 if(!p){fprintf(stderr,"ALIAS171 GATE compile=0 enabled=0\n");return;}
 SceGxmShaderPatcherId id;CHECK(sceGxmShaderPatcherRegisterProgram(patcher,p,&id));
 alias171_u=sceGxmProgramFindParameterByName(p,"u");check_uniform(p,alias171_u,8);
 SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 CHECK(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,vs,&alias171_fp));
 alias206_init();
 if(!sho_selftests_on()){   /* boot1 known answers (console): ALIAS171 GATE errors=0, ALIAS206 errors=0 */
  alias171_ok=1;alias206_force_off=0;alias171_passes=alias171_rows=alias171_us=0;alias206_passes=alias206_fallbacks=alias206_samples_saved=0;
  fprintf(stderr,"ALIAS171 GATE compile=1 enabled=%d known_answer=1\nALIAS206 GATE enabled=%d known_answer=1\n",alias171_ok&&alias171_enabled,alias206_ok&&alias206_enabled);
  return;
 }
 /* Selftest: every 16-bit format against 8888 in both directions, a row
  * offset, a partial column range, and untouched pixels around it. */
 unsigned saved_blocks=nb;target k,t;target_init(&k,0,64,32,32,16);target_init(&t,0,64,32,32,16);
 unsigned errors=0,checked=0,seed=171,errors206=0;
 /* c206: path 0 = single pass (the fallback), path 1 = guest-resolution scratch */
 for(int path=0;path<2;path++){alias206_force_off=!path;unsigned before=errors;
 for(int dir=0;dir<2;dir++)for(int f16=0;f16<3;f16++){
  const int kfmt=dir?3:f16,tfmt=dir?f16:3,R=dir?-2:3;const unsigned ky0=dir?4:1,ky1=dir?12:9,kx0=dir?3:6,kx1=dir?9:20;
  for(unsigned i=0;i<64*32;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;((uint32_t*)t.pixels)[i]=0x5A5A5A5Au^i;}
  alias171_draw(&t,tfmt,&k,kfmt,R,ky0,ky1,kx0,kx1);complete();
  const unsigned tx0=dir?kx0*2:kx0/2,tx1=dir?kx1*2:kx1/2;
  for(unsigned y=0;y<32;y++)for(unsigned x=0;x<64;x++){
   const unsigned gx=x/2,gy=y/2;uint32_t expected=0x5A5A5A5Au^(y*64+x);
   if(gx>=tx0&&gx<tx1&&(int)gy>=(int)ky0+R&&(int)gy<(int)ky1+R)expected=alias171_expected(k.pixels,64,kfmt,tfmt,gx,(unsigned)((int)gy-R));
   const uint32_t got=((uint32_t*)t.pixels)[y*64+x];checked++;
   if(got!=expected){if(errors<6)fprintf(stderr,"ALIAS171 MISMATCH path=%d dir=%d f16=%d x=%u y=%u got=%08X expected=%08X\n",path,dir,f16,x,y,got,expected);errors++;}
  }
 }
 if(path){errors206=errors-before;errors=before;}
 }
 alias206_force_off=0;if(errors206||!alias206_passes)alias206_ok=0;
 CHECK(sceGxmDestroyRenderTarget(k.rt));CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 stream_reset();alias171_passes=alias171_rows=alias171_us=0;
 alias171_ok=!errors;if(!alias171_ok)alias206_ok=0;
 fprintf(stderr,"ALIAS171 GATE compile=1 checked=%u errors=%u enabled=%d\n",checked,errors,alias171_ok&&alias171_enabled);
 fprintf(stderr,"ALIAS206 GATE errors=%u passes=%llu enabled=%d scratch=%ux%u\n",errors206,(unsigned long long)alias206_passes,alias206_ok&&alias206_enabled,ALIAS206_W,ALIAS206_H);
 alias206_passes=alias206_fallbacks=alias206_samples_saved=0;
}
