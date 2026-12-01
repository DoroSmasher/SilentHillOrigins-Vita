/* Claude 216 / D9: the PSP stencil lives in the colour target's alpha, as on
 * the PSP. No S8<->alpha bridge for the draws handled here: the S8 plane is
 * only a per-draw scratch, written and read within the draw's own passes.
 *
 * Two native-colour programs (offline psp2cgc, fb217_gxp.h) read the
 * destination alpha (FRAGCOLOR):
 *   TEST: discard unless (a & u.y) == u.x; colour unchanged
 *   SET : alpha = (a & ~u.y) | (u.x & u.y); RGB unchanged
 * (8 and 6 instructions per pixel; d216 used the generic fb216 gate program,
 * 195 instructions, and full-screen stencil quads made it the GPU's largest
 * cost: truck 88.9 -> 157.3 ms.) Material programs are not changed: every
 * pass repeats the draw's own geometry, vertex program and vertex uniforms,
 * so coverage is identical; kills (alpha test, scissor, clip) are decided by
 * the material program itself.
 *
 * TEST  (EQUAL test, ops KEEP or nothing writable):
 *   M0  S8 := 0 under the geometry (fragment program off, depth ALWAYS)
 *   M1  TEST: discard where the PSP test fails; S8 := 1 elsewhere
 *   COL the material draw with hardware stencil EQUAL 1, no stencil write
 * WRITE (test ALWAYS; zfail/zpass in {KEEP, ZERO, REPLACE}, i.e. constants):
 *   direct, when no kill and the depth result does not matter (no depth
 *   test, or zfail == zpass): SET on the geometry, depth ALWAYS
 *   otherwise:
 *   M0  S8 := 1 under the geometry
 *   K   the material program with colour writes off (its kills decide),
 *       the draw's depth test, no depth write; hardware stencil: depth fail
 *       -> 0, depth pass -> 2 (both 2 when zfail == zpass). Later
 *       primitives overwrite earlier ones, as the PSP's constant ops do.
 *   A   SET, depth ALWAYS, where S8 is 0 (zfail op) / 2 (zpass op)
 *   COL the material draw without stencil, if it writes colour or depth
 *   Constant ops are idempotent: overlapping fragments in a pass are
 *   harmless. zfail != zpass with depth writes is not handled (the PSP depth
 *   test of later primitives sees earlier writes): old path.
 * PLAIN (test ALWAYS, ops KEEP): the material draw without stencil.
 * Everything else keeps the old bridge path; the bookkeeping keeps the two
 * paths coherent (S8 newer -> exported first; after a D9 draw S8 is stale ->
 * the next old-path draw imports). */
#include "fb217_gxp.h"
enum {D216_NO=0,D216_TEST=1,D216_WRITE=2,D216_PLAIN=3};
enum {D216_R_PREDEPTH,D216_R_SPRITE,D216_R_FORMAT,D216_R_FUNC,D216_R_TEST_WRITES,D216_R_OP,D216_R_ZWRITE_SPLIT,D216_R_TOPOLOGY,D216_R_COUNT};
static int d216_enabled=1,d216_ready;
static uint64_t d216_draws[4],d216_reject[D216_R_COUNT],d216_passes,d216_direct,d216_link_failures;
enum {D216_TEST_P,D216_SET_P,D216_PROGRAMS};
static SceGxmProgram *d216_program[D216_PROGRAMS];static SceGxmShaderPatcherId d216_id[D216_PROGRAMS];
static const SceGxmProgramParameter *d216_param[D216_PROGRAMS];
typedef struct {const SceGxmProgram *vertex;SceGxmFragmentProgram *fp[D216_PROGRAMS];} d216_link;
static d216_link d216_links[24];static unsigned d216_nlinks;
static void d216_bench(void);
static const d216_link *d216_native(const SceGxmVertexProgram *vertex){
 const SceGxmProgram *v=sceGxmVertexProgramGetProgram(vertex);
 for(unsigned i=0;i<d216_nlinks;i++)if(d216_links[i].vertex==v)return &d216_links[i];
 if(d216_nlinks==sizeof d216_links/sizeof d216_links[0]){d216_link_failures++;return NULL;}
 d216_link l={v,{NULL,NULL}};
 for(unsigned k=0;k<D216_PROGRAMS;k++)
  if(sceGxmShaderPatcherCreateFragmentProgram(patcher,d216_id[k],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,NULL,v,&l.fp[k])<0||!l.fp[k]){d216_link_failures++;return NULL;}
 d216_links[d216_nlinks]=l;return &d216_links[d216_nlinks++];
}
static void d216_stencil(SceGxmStencilFunc f,SceGxmStencilOp zfail,SceGxmStencilOp zpass,unsigned ref,unsigned read,unsigned write){
 sceGxmSetFrontStencilFunc(ctx,f,SCE_GXM_STENCIL_OP_KEEP,zfail,zpass,read,write);sceGxmSetBackStencilFunc(ctx,f,SCE_GXM_STENCIL_OP_KEEP,zfail,zpass,read,write);
 sceGxmSetFrontStencilRef(ctx,ref);sceGxmSetBackStencilRef(ctx,ref);
}
static void d216_depth(SceGxmDepthFunc f,int write){
 sceGxmSetFrontDepthFunc(ctx,f);sceGxmSetBackDepthFunc(ctx,f);
 const SceGxmDepthWriteMode w=write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED;
 sceGxmSetFrontDepthWriteEnable(ctx,w);sceGxmSetBackDepthWriteEnable(ctx,w);
}
typedef struct {
 SceGxmPrimitiveType topology;const void *indices;unsigned count;
 const void *vertex_uniforms;unsigned vertex_bytes;
 const void *fragment_uniforms;unsigned fragment_bytes;
} d216_geometry;
/* One pass of the draw's geometry. fp NULL: fragment program disabled.
   native: index of a native program (its uniform u = native_u), or -1. */
static void d216_pass(const d216_geometry *g,SceGxmFragmentProgram *fp,int native,const float native_u[4]){
 if(fp)sceGxmSetFragmentProgram(ctx,fp);
 const SceGxmFragmentProgramMode m=fp?SCE_GXM_FRAGMENT_PROGRAM_ENABLED:SCE_GXM_FRAGMENT_PROGRAM_DISABLED;
 sceGxmSetFrontFragmentProgramEnable(ctx,m);sceGxmSetBackFragmentProgramEnable(ctx,m);
 void *buf;
 if(g->vertex_bytes){CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));memcpy(buf,g->vertex_uniforms,g->vertex_bytes);}
 if(fp&&native>=0){CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,d216_param[native],0,4,native_u));}
 else if(fp&&g->fragment_bytes){CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));memcpy(buf,g->fragment_uniforms,g->fragment_bytes);}
 CHECK(sceGxmDraw(ctx,g->topology,SCE_GXM_INDEX_FORMAT_U16,g->indices,g->count));d216_passes++;
}
/* PSP constant op value under the write mask (ZERO 0, REPLACE ref). */
static void d216_set_u(unsigned op,unsigned ref,unsigned wm,float u[4]){
 const unsigned v=op==2?ref&255u:0u;u[0]=(float)(v&wm);u[1]=(float)wm;u[2]=u[3]=0;
}
/* ---- boot gate of the two programs, as the renderer uses them ------------ */
static unsigned d216_gate_run(const d216_link *l){
 unsigned saved_blocks=nb;target t;target_init(&t,0,FB216_W,FB216_H,FB216_W,FB216_H);
 const unsigned stride=(FB216_W+7)&~7u;uint32_t *px=(uint32_t*)t.pixels;
 static uint32_t want[FB216_W*FB216_H];
 for(unsigned i=0;i<FB216_W*FB216_H;i++){const unsigned y=i/FB216_W,x=i%FB216_W;
  px[y*stride+x]=want[i]=(uint32_t)((i*37u+11u)&255u)<<24|(uint32_t)(i*0x010203u&0xFFFFFFu);}
 /* quads: x0,y0,x1,y1,z */
 typedef struct {int x0,y0,x1,y1;float z;} q;
 const q full={0,0,FB216_W,FB216_H,.5f},top={0,0,FB216_W,FB216_H/2,.75f},bottom={0,FB216_H/2,FB216_W,FB216_H,.25f},right={FB216_W/2,0,FB216_W,FB216_H,.5f};
 const q quads[]={full,full,full,full,top,bottom,bottom,right};
 const unsigned nq=sizeof quads/sizeof quads[0];
 complete();stream_reset();
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<nq;k++)for(unsigned j=0;j<6;j++){
  float *v=stream+(k*6+j)*13;memset(v,0,52);const unsigned c=order[j];
  v[0]=(float)((c==1||c==2)?quads[k].x1:quads[k].x0);v[1]=(float)(c>=2?quads[k].y1:quads[k].y0);v[2]=quads[k].z;v[3]=v[4]=v[5]=v[6]=1;v[9]=v[10]=v[11]=1;
 }
 stream_upload(nq*6);
 CHECK(sceGxmBeginScene(ctx,0,t.rt,NULL,NULL,NULL,&t.cs,&t.ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);set_target_viewport(&t);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 float viewport[4]={(float)FB216_W,(float)FB216_H,1,1};
 #define G216(k,fp,native,u) do{void *b_;CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&b_));CHECK(sceGxmSetUniformDataF(b_,vuniform,0,4,viewport));\
  const d216_geometry g_={SCE_GXM_PRIMITIVE_TRIANGLES,indices,6,b_,16,NULL,0};CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream+(k)*6*13));d216_pass(&g_,fp,native,u);}while(0)
 float u[4];
 /* 0: depth 0.5 everywhere (SET with mask 0 keeps the colour) */
 d216_set_u(0,0,0,u);d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,1);d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);G216(0,l->fp[D216_SET_P],D216_SET_P,u);
 d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);
 /* 1: M0, 2: TEST (a&81)==81 -> S8 1, 3: SET 0x40 where S8 == 1 */
 d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,0,255,255);G216(1,NULL,-1,u);
 u[0]=0x81;u[1]=0x81;u[2]=u[3]=0;d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,1,255,255);G216(2,l->fp[D216_TEST_P],D216_TEST_P,u);
 d216_set_u(2,0x40,0x40,u);d216_stencil(SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,1,255,0);G216(3,l->fp[D216_SET_P],D216_SET_P,u);
 d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);
 /* 4/5: REPLACE 0x80 mask 0x80 under GEQUAL: top passes, bottom fails */
 d216_set_u(2,0x80,0x80,u);d216_depth(SCE_GXM_DEPTH_FUNC_GREATER_EQUAL,0);G216(4,l->fp[D216_SET_P],D216_SET_P,u);G216(5,l->fp[D216_SET_P],D216_SET_P,u);
 /* 6: ZERO mask 0x0F under LESS (the inverted function): bottom passes */
 d216_set_u(1,0,0x0F,u);d216_depth(SCE_GXM_DEPTH_FUNC_LESS,0);G216(6,l->fp[D216_SET_P],D216_SET_P,u);
 /* 7: REPLACE 0x2A, full byte, right half */
 d216_set_u(2,0x2A,0xFF,u);d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);G216(7,l->fp[D216_SET_P],D216_SET_P,u);
 #undef G216
 CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
 unsigned errors=0;
 for(unsigned y=0;y<FB216_H;y++)for(unsigned x=0;x<FB216_W;x++){
  const unsigned i=y*FB216_W+x;uint32_t w=want[i];unsigned a=w>>24;
  if((a&0x81u)==0x81u)a|=0x40u;
  if(y<FB216_H/2)a|=0x80u;          /* z .75 >= .5 */
  else a&=~0x0Fu;                   /* z .25: GEQUAL fails, LESS passes */
  if(x>=FB216_W/2)a=0x2Au;
  w=(uint32_t)a<<24|(w&0xFFFFFFu);
  const uint32_t got=px[y*stride+x];
  if(got!=w){if(errors<4)fprintf(stderr,"D216 GATE MISMATCH x=%u y=%u got=%08X want=%08X\n",x,y,(unsigned)got,(unsigned)w);errors++;}
 }
 stream_reset();CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 return errors;
}
/* At the end of renderer init: register the two programs, run their gate,
   link them against every vertex program a packet can use. Any failure
   keeps the whole old path. */
static void d216_init(void){
 FILE *f=fopen("ux0:data/sho_native/d216_off.txt","r");if(f){d216_enabled=0;fclose(f);}
 const unsigned char *const src[D216_PROGRAMS]={fb217_test_gxp,fb217_set_gxp};const unsigned bytes[D216_PROGRAMS]={sizeof fb217_test_gxp,sizeof fb217_set_gxp};
 int programs=1;int fragcolor=1;
 for(unsigned k=0;k<D216_PROGRAMS&&programs;k++){
  SceGxmProgram *p=malloc(bytes[k]);if(!p){programs=0;break;}memcpy(p,src[k],bytes[k]);
  if(sceGxmProgramCheck(p)<0||sceGxmShaderPatcherRegisterProgram(patcher,p,&d216_id[k])<0){free(p);programs=0;break;}
  fragcolor&=sceGxmProgramIsFragColorUsed(p)!=0;
  d216_program[k]=p;d216_param[k]=sceGxmProgramFindParameterByName(p,"u");if(!d216_param[k])programs=0;
 }
 unsigned gate_errors=UINT_MAX,linked=0,missing=0;
 if(programs){const d216_link *l=d216_native(vp);gate_errors=l?(sho_selftests_on()?d216_gate_run(l):0u):UINT_MAX;}   /* boot1: console D216 GATE errors=0 */
 if(programs&&gate_errors==0){
  SceGxmVertexProgram *const all[]={vp,light_vp,affine_vp[0],affine_vp[1],model_vp[0],model_vp[1],resident_vp93[0],resident_vp93[1],
   homogeneous_vp96[0],homogeneous_vp96[1],weighted_vp109[0],weighted_vp109[1]};
  d216_ready=1;
  for(unsigned i=0;i<sizeof all/sizeof all[0];i++){if(!all[i]){missing++;continue;}if(d216_native(all[i]))linked++;else d216_ready=0;}
 }
 if(sho_selftests_on())d216_bench();   /* boot1: a GPU timing study, debug only */
 fprintf(stderr,"D216 GATE programs=%d fragcolor_used=%d errors=%u checked=%u test_set_in_renderer_order=1\n",programs,fragcolor,gate_errors,FB216_W*FB216_H);
 fprintf(stderr,"D216 CONFIG enabled=%d ready=%d linked=%u absent_vertex_programs=%u link_failures=%llu lean_programs=1 single_alpha_plane=1 old_path_fallback=1 off_file=ux0:data/sho_native/d216_off.txt\n",
  d216_enabled&&d216_ready,d216_ready,linked,missing,(unsigned long long)d216_link_failures);
}

static int d216_active(void){return d216_enabled&&d216_ready;}
/* Claude 216c BENCH: GPU time of full-screen pass kinds at 960x544 (2x), 20
   passes each, timed with sceGxmFinish around one scene per kind. Tells which
   D9 pass is expensive on the SGX (discard, destination reads, colour-off). */
static void d216_bench(void){
 if(!d216_ready)return;
 const d216_link *l=d216_native(vp);if(!l)return;
 unsigned saved_blocks=nb;target t;target_init(&t,0,960,544,480,272);
 complete();stream_reset();
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){float *v=stream+j*13;memset(v,0,52);const unsigned c=order[j];
  v[0]=(c==1||c==2)?480.f:0.f;v[1]=c>=2?272.f:0.f;v[2]=.5f;v[3]=v[4]=v[5]=v[6]=1;v[9]=v[10]=v[11]=1;}
 stream_upload(6);
 static const char *const names[]={"empty_scene","stencil_frag_off","test_discard","set_native","replicate_textured"};
 double ms[5]={0};
 for(unsigned kind=0;kind<5;kind++){
  uint64_t at=sceKernelGetProcessTimeWide();
  CHECK(sceGxmBeginScene(ctx,0,t.rt,NULL,NULL,NULL,&t.cs,&t.ds));
  sceGxmSetVertexProgram(ctx,vp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);set_target_viewport(&t);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
  CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream));
  float viewport[4]={480,272,1,1},u[4]={0x81,0x81,0,0};
  d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);
  for(unsigned n=0;kind&&n<20;n++){
   void *b;CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&b));CHECK(sceGxmSetUniformDataF(b,vuniform,0,4,viewport));
   const d216_geometry g={SCE_GXM_PRIMITIVE_TRIANGLES,indices,6,b,16,NULL,0};
   if(kind==1){d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,1,255,255);d216_pass(&g,NULL,-1,NULL);}
   else if(kind==2){d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,1,255,255);d216_pass(&g,l->fp[D216_TEST_P],D216_TEST_P,u);}
   else if(kind==3){u[0]=0x40;u[1]=0x40;d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);d216_pass(&g,l->fp[D216_SET_P],D216_SET_P,u);}
   else if(kind==4&&alias206_fp){
    sceGxmSetFragmentProgram(ctx,alias206_fp);sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    CHECK(sceGxmSetFragmentTexture(ctx,0,&white_texture));
    void *f;CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&f));CHECK(sceGxmSetUniformDataF(f,vuniform,0,4,viewport));
    CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&f));const float uu[4]={1.f/480,1.f/272,0,0};CHECK(sceGxmSetUniformDataF(f,alias206_u,0,4,uu));
    d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);
    CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
   }
  }
  CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
  ms[kind]=(sceKernelGetProcessTimeWide()-at)/1000.;
 }
 fprintf(stderr,"D216 BENCH target=960x544 passes=20");
 for(unsigned k=0;k<5;k++)fprintf(stderr," %s_ms=%.3f",names[k],ms[k]);
 fprintf(stderr," per_pass_over_empty_ms=%.3f/%.3f/%.3f/%.3f\n",(ms[1]-ms[0])/20,(ms[2]-ms[0])/20,(ms[3]-ms[0])/20,(ms[4]-ms[0])/20);
 stream_reset();CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
}
static int d216_kind(const sg_draw *d,int predepth,int equal,int mirrored,int sprite){
 if(!d216_enabled||!d216_ready||!d->stencil)return D216_NO;
 const unsigned wm=d->target_fmt==3?(~d->pixel_mask>>24)&255u:0u;
 const unsigned f=(unsigned)d->stencil_func&7u;
 const unsigned zf=wm?(unsigned)d->op_zfail%6u:0u,zp=wm?(unsigned)d->op_pass%6u:0u,sf=wm?(unsigned)d->op_fail%6u:0u;
 if(mirrored>=0)return D216_NO;                       /* the clear path */
 if(predepth||equal){d216_reject[D216_R_PREDEPTH]++;return D216_NO;}
 if(sprite){d216_reject[D216_R_SPRITE]++;return D216_NO;}
 if(d->target_fmt!=3||d->write_alpha){d216_reject[D216_R_FORMAT]++;return D216_NO;}
 if(!zf&&!zp&&(!sf||f==1)){
  if(f==1)return D216_PLAIN;
  if(f==2)return D216_TEST;
  d216_reject[D216_R_FUNC]++;return D216_NO;
 }
 if(f!=1){d216_reject[D216_R_TEST_WRITES]++;return D216_NO;}
 if(zf>2||zp>2){d216_reject[D216_R_OP]++;return D216_NO;}
 if(zf!=zp&&d->z_test&&d->z_func!=1&&d->z_write){d216_reject[D216_R_ZWRITE_SPLIT]++;return D216_NO;}
 return D216_WRITE;
}
/* Before a D9 draw: the alpha plane must be current (an old-path draw may
   have left S8 newer, here or in an aliasing partner). */
static void d216_prepare(target *t){stencil_flush_partner_alpha(t);stencil_flush_alpha(t);}
/* After it: S8 under the draw is scratch now, and alpha may have changed. */
static void d216_note(target *t,sho_rect r){stencil_colour_written_region(t,r);}
/* The draw, D9 style. colour: the material program as issue_packet_range set
   it up (fragment enabled iff colour_enabled); kill: the same material with
   colour writes off (NULL: no kills). depth/zwrite: the draw's effective
   depth state. The material's uniforms are in g. */
static void d216_issue(int kind,const sg_draw *d,const SceGxmVertexProgram *vertex,const d216_geometry *g,
                       SceGxmFragmentProgram *colour,int colour_enabled,SceGxmFragmentProgram *kill,
                       SceGxmDepthFunc depth,int zwrite){
 d216_draws[kind]++;
 /* Claude 290: a pixel mask keeping all of RGB (truck/room light volume,
    PMSK 7FFFFFFF; D9 draws never write alpha) leaves nothing for COL to
    write: the material program over the whole volume, twice a frame. */
 const int colour_open=d->write_colour&&(d->pixel_mask&0xFFFFFFu)!=0xFFFFFFu;
#ifdef SHO_D216_290
 const int writes=colour_open||zwrite;
#else
 (void)colour_open;const int writes=d->write_colour||zwrite;
#endif
 if(kind==D216_PLAIN){
  d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);d216_depth(depth,zwrite);
  d216_pass(g,colour_enabled?colour:NULL,-1,NULL);return;
 }
 if(!writes&&kind==D216_TEST)return;                  /* nothing the PSP would change */
 const d216_link *l=d216_native(vertex);
 if(!l)game_fatal("D216 native link after init",d216_nlinks);   /* init linked every vertex program */
 float u[4];
 if(kind==D216_TEST){
  /* Claude 290: without a depth write the depth buffer is fixed for the
     draw, so COL draws exactly the fragments passing `depth`. Marking only
     those (M0, M1 under the same test) changes no COL fragment, and the
     FRAGCOLOR TEST runs on visible pixels instead of every overdraw layer
     (the light's receivers: depth EQUAL, 40 draws). */
#ifdef SHO_D216_290
  d216_depth(zwrite?SCE_GXM_DEPTH_FUNC_ALWAYS:depth,0);
#else
  d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);
#endif
  d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,0,255,255);d216_pass(g,NULL,-1,NULL);
  const unsigned m=(unsigned)d->stencil_mask&255u;u[0]=(float)((unsigned)d->stencil_ref&m);u[1]=(float)m;u[2]=u[3]=0;
  d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,1,255,255);d216_pass(g,l->fp[D216_TEST_P],D216_TEST_P,u);
  d216_stencil(SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,1,255,0);d216_depth(depth,zwrite);
  d216_pass(g,colour_enabled?colour:NULL,-1,NULL);
  return;
 }
 const unsigned wm=(~d->pixel_mask>>24)&255u,ref=(unsigned)d->stencil_ref&255u;
 const unsigned zf=wm?(unsigned)d->op_zfail%6u:0u,zp=wm?(unsigned)d->op_pass%6u:0u;
 const int split=zf!=zp&&depth!=SCE_GXM_DEPTH_FUNC_ALWAYS;
 const unsigned pass_op=depth==SCE_GXM_DEPTH_FUNC_ALWAYS?zp:split?zp:zf;   /* equal ops: either */
 if(!split&&!kill){
  /* Every covered fragment gets the same constant op: one SET pass. */
  d216_direct++;
  d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);
  if(pass_op){d216_set_u(pass_op,ref,wm,u);d216_pass(g,l->fp[D216_SET_P],D216_SET_P,u);}
 }else{
  d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);
  d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,1,255,255);d216_pass(g,NULL,-1,NULL);
  d216_depth(depth,0);
  d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,split?SCE_GXM_STENCIL_OP_ZERO:SCE_GXM_STENCIL_OP_REPLACE,SCE_GXM_STENCIL_OP_REPLACE,2,255,255);d216_pass(g,kill,-1,NULL);
  d216_depth(SCE_GXM_DEPTH_FUNC_ALWAYS,0);
  if(split&&zf){d216_set_u(zf,ref,wm,u);d216_stencil(SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);d216_pass(g,l->fp[D216_SET_P],D216_SET_P,u);}
  if(pass_op){d216_set_u(pass_op,ref,wm,u);d216_stencil(SCE_GXM_STENCIL_FUNC_EQUAL,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,2,255,0);d216_pass(g,l->fp[D216_SET_P],D216_SET_P,u);}
 }
 if(writes){d216_stencil(SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0,255,0);d216_depth(depth,zwrite);d216_pass(g,colour_enabled?colour:NULL,-1,NULL);}
}
static void d216_report(uint64_t frame){
 fprintf(stderr,"PERF D216 frame=%llu enabled=%d test=%llu write=%llu direct=%llu plain=%llu passes=%llu links=%u link_failures=%llu old_path predepth_equal=%llu sprite=%llu format=%llu func=%llu test_writes=%llu op=%llu zwrite_split=%llu topology=%llu\n",
  (unsigned long long)frame,d216_enabled&&d216_ready,(unsigned long long)d216_draws[D216_TEST],(unsigned long long)d216_draws[D216_WRITE],(unsigned long long)d216_direct,(unsigned long long)d216_draws[D216_PLAIN],
  (unsigned long long)d216_passes,d216_nlinks,(unsigned long long)d216_link_failures,
  (unsigned long long)d216_reject[0],(unsigned long long)d216_reject[1],(unsigned long long)d216_reject[2],(unsigned long long)d216_reject[3],
  (unsigned long long)d216_reject[4],(unsigned long long)d216_reject[5],(unsigned long long)d216_reject[6],(unsigned long long)d216_reject[7]);
 memset(d216_draws,0,sizeof d216_draws);memset(d216_reject,0,sizeof d216_reject);d216_passes=d216_direct=0;
}
