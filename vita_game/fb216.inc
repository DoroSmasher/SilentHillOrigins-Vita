/* Claude 216: PSP stencil in the colour target's own alpha (boot gate).
 *
 * The PSP keeps the stencil in the framebuffer's alpha byte. The port keeps
 * a separate S8 plane and bridges the two (stencil_bridge.inc): in the dark
 * zones with the flashlight this is about 56 ms of GPU per frame (t1c, room
 * 82). A fragment program that reads the destination colour (GXM FRAGCOLOR)
 * can evaluate the stencil test and the stencil operation on that alpha
 * directly, so there is a single plane and nothing to bridge.
 *
 * CENSUS215 (all zone sweep points): every stencil draw targets 8888 (full
 * 8-bit stencil); no draw whose test can fail has sfail != KEEP, so a test
 * is a discard; operations that differ between depth pass and depth fail are
 * two draws in the same scene (the depth-fail one with the inverted depth
 * function and no depth write).
 *
 * This file is only the hardware gate: which FRAGCOLOR syntax compiles, and
 * whether discard, a bit-masked write and both depth regions give exactly the
 * CPU reference on all 256 alpha values. Nothing uses it yet. */
#define FB216_W 64u
#define FB216_H 64u
int fb216_ok;                /* gate passed: a later renderer path may use it */
static SceGxmProgram *fb216_prog;static SceGxmShaderPatcherId fb216_id;static const SceGxmProgramParameter *fb216_param;   /* the passing program, kept registered */
static int fb216_candidate=-1;
/* u[0]: x masked ref, y op (0 keep 1 zero 2 replace 3 invert 4 incr 5 decr),
         z ref, w test (0 always, 1 equal)
   u[1], u[2]: test mask bits 1,2,4,..,128 (0/1)
   u[3], u[4]: write mask bits
   u[5]: rgb to write (0..255) and w: 1 write rgb, 0 keep destination rgb */
#define FB216_BODY \
" float a=D.w;float p=1;float m=0;float wa=0;\n" \
" float bits[8];\n" \
" for(int k=0;k<8;k++){bits[k]=fmod(floor(a/p),2);p*=2;}\n" \
" float tm[8]={u[1].x,u[1].y,u[1].z,u[1].w,u[2].x,u[2].y,u[2].z,u[2].w};\n" \
" float wm[8]={u[3].x,u[3].y,u[3].z,u[3].w,u[4].x,u[4].y,u[4].z,u[4].w};\n" \
" p=1;for(int k=0;k<8;k++){m+=bits[k]*tm[k]*p;wa+=bits[k]*wm[k]*p;p*=2;}\n" \
" if(u[0].w>0.5&&abs(m-u[0].x)>0.5)discard;\n" \
" float r=a;\n" \
" if(u[0].y>0.5&&u[0].y<1.5)r=0;\n" \
" else if(u[0].y<2.5&&u[0].y>1.5)r=u[0].z;\n" \
" else if(u[0].y<3.5&&u[0].y>2.5)r=255-a;\n" \
" else if(u[0].y<4.5&&u[0].y>3.5)r=min(a+1,255);\n" \
" else if(u[0].y>4.5)r=max(a-1,0);\n" \
" p=1;float wr=0;for(int k=0;k<8;k++){wr+=fmod(floor(r/p),2)*wm[k]*p;p*=2;}\n" \
" float na=a-wa+wr;\n" \
" float3 rgb=u[5].w>0.5?u[5].xyz:D.xyz;\n"
/* History on the device: the runtime SceShaccCg (a reduced psp2cgc) never
   set FRAGCOLOR_USED in 216/216b/216c/216d (26 declarations, useFx 0 and 1):
   __regformat was "an identifier", and "uniform T : FRAGCOLOR" was a plain
   uniform. Sony's offline psp2cgc says why: "using 'FRAGCOLOR' requires the
   entry function to be declared as '__nativecolor'", the COLOR output must
   be __regformat too. The one accepted form:
     __nativecolor __regformat unsigned char4 main(__regformat unsigned char4 dst : FRAGCOLOR, ...) : COLOR
   Candidate 0: that source through the device compiler (useFx 1, then 0).
   Candidate 1: the same source compiled offline (fb216_gxp.h). */
#include "fb216_gxp.h"
#define FB216_CANDIDATES 3u
static char fb216_src[4096];
static void fb216_source(void){
 snprintf(fb216_src,sizeof fb216_src,"__nativecolor __regformat unsigned char4 main(__regformat unsigned char4 dst : FRAGCOLOR,uniform float4 u[6]) : COLOR {\n"
  " float4 D=float4((float)dst.r,(float)dst.g,(float)dst.b,(float)dst.a);\n" FB216_BODY " return unsigned char4(rgb.x,rgb.y,rgb.z,na);\n}\n");
}
extern SceBool sceGxmProgramIsFragColorUsed(const SceGxmProgram *program);
extern SceBool sceGxmProgramIsNativeColorUsed(const SceGxmProgram *program);
static SceGxmProgram *fb216_compile(unsigned c){
 if(c==2){SceGxmProgram *p=malloc(sizeof fb216_gxp);if(!p)return NULL;memcpy(p,fb216_gxp,sizeof fb216_gxp);
  if(sceGxmProgramCheck(p)<0){fprintf(stderr,"FB216 OFFLINE program_check=0\n");free(p);return NULL;}return p;}
 static char name[40];snprintf(name,sizeof name,"fb216e_%u_f.cg",c);
 fb216_source();
 const SceShaccCgCompileOptions options=sho_boot1_options(name,1,0,c==0);   /* boot1: cache first */
 return sho_boot1_program(name,fb216_src,(unsigned)strlen(fb216_src),&options,1);
}
static const char *fb216_describe(unsigned c,char *b,size_t n){snprintf(b,n,"%s",c==2?"offline_psp2cgc":c==0?"device_fx1":"device_fx0");return b;}
static unsigned fb216_masked(unsigned v,unsigned m){return v&m;}
static unsigned fb216_op(unsigned a,unsigned op,unsigned ref){
 switch(op){case 1:return 0;case 2:return ref;case 3:return 255-a;case 4:return a<255?a+1:255;case 5:return a?a-1:0;default:return a;}
}
typedef struct {unsigned test,ref,tmask,op,wmask,rgb,write_rgb;int x0,y0,x1,y1;float z;SceGxmDepthFunc depth;} fb216_draw;
static void fb216_uniforms(const fb216_draw *d,float u[24]){
 memset(u,0,24*sizeof(float));
 u[0]=(float)fb216_masked(d->ref,d->tmask);u[1]=(float)d->op;u[2]=(float)d->ref;u[3]=(float)d->test;
 for(unsigned k=0;k<8;k++){u[4+k]=(float)((d->tmask>>k)&1u);u[12+k]=(float)((d->wmask>>k)&1u);}
 u[20]=(float)(d->rgb&255u);u[21]=(float)((d->rgb>>8)&255u);u[22]=(float)((d->rgb>>16)&255u);u[23]=(float)d->write_rgb;
}
/* CPU reference of one draw on one pixel (ABGR word: alpha in the top byte). */
static uint32_t fb216_reference(uint32_t px,const fb216_draw *d,float zbuf){
 const unsigned a=px>>24;
 int depth_pass;switch(d->depth){case SCE_GXM_DEPTH_FUNC_GREATER_EQUAL:depth_pass=d->z>=zbuf;break;case SCE_GXM_DEPTH_FUNC_LESS:depth_pass=d->z<zbuf;break;default:depth_pass=1;}
 if(!depth_pass)return px;
 if(d->test&&fb216_masked(a,d->tmask)!=fb216_masked(d->ref,d->tmask))return px;
 const unsigned r=fb216_op(a,d->op,d->ref),na=(a&~d->wmask)|(r&d->wmask);
 const uint32_t rgb=d->write_rgb?(d->rgb&0xFFFFFFu):(px&0xFFFFFFu);
 return (uint32_t)na<<24|rgb;
}
static unsigned fb216_run(SceGxmFragmentProgram *fp,const SceGxmProgramParameter *param,unsigned *first_bad){
 unsigned saved_blocks=nb;target t;target_init(&t,0,FB216_W,FB216_H,FB216_W,FB216_H);
 const unsigned stride=(FB216_W+7)&~7u;uint32_t *px=(uint32_t*)t.pixels;
 static uint32_t want[FB216_W*FB216_H];
 for(unsigned y=0;y<FB216_H;y++)for(unsigned x=0;x<FB216_W;x++){
  const unsigned i=y*FB216_W+x;px[y*stride+x]=want[i]=(uint32_t)((i*37u+11u)&255u)<<24|(uint32_t)(i*0x010203u&0xFFFFFFu);
 }
 /* the background depth is 0: a first draw sets depth 0.5 everywhere */
 const fb216_draw draws[]={
  {0,0,0,0,0,0,0,0,0,FB216_W,FB216_H,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS},                                    /* depth only, keeps colour */
  {1,0x81,0x81,0,0,0x332211u,1,0,0,FB216_W,FB216_H,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS},                    /* EQUAL ref 81 mask 81 */
  {0,0x80,0xFF,2,0x80,0,0,0,0,FB216_W,FB216_H/2,.75f,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL},               /* zpass REPLACE 0x80 */
  {0,0x80,0xFF,2,0x80,0,0,0,FB216_H/2,FB216_W,FB216_H,.25f,SCE_GXM_DEPTH_FUNC_GREATER_EQUAL},         /* same draw, depth fails */
  {0,0,0xFF,1,0x40,0,0,0,FB216_H/2,FB216_W,FB216_H,.25f,SCE_GXM_DEPTH_FUNC_LESS},                      /* zfail ZERO 0x40 (inverted) */
  {0,0,0xFF,3,0x0F,0,0,FB216_W/2,0,FB216_W,FB216_H,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS},                    /* INVERT 0x0F */
  {1,0x02,0x03,4,0xFF,0x00FF00u,1,0,0,FB216_W/2,FB216_H,.5f,SCE_GXM_DEPTH_FUNC_ALWAYS},               /* EQUAL&3==2: INCR */
 };
 const unsigned nd=sizeof draws/sizeof draws[0];
 complete();stream_reset();
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned k=0;k<nd;k++)for(unsigned j=0;j<6;j++){
  float *v=stream+(k*6+j)*13;memset(v,0,52);const unsigned c=order[j];const fb216_draw *d=&draws[k];
  v[0]=(float)((c==1||c==2)?d->x1:d->x0);v[1]=(float)(c>=2?d->y1:d->y0);v[2]=d->z;v[3]=v[4]=v[5]=v[6]=1;v[9]=v[10]=v[11]=1;
 }
 stream_upload(nd*6);
 CHECK(sceGxmBeginScene(ctx,0,t.rt,NULL,NULL,NULL,&t.cs,&t.ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(&t);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 for(unsigned k=0;k<nd;k++){const fb216_draw *d=&draws[k];
  sceGxmSetFrontDepthFunc(ctx,d->depth);sceGxmSetBackDepthFunc(ctx,d->depth);
  const SceGxmDepthWriteMode dw=k==0?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED;
  sceGxmSetFrontDepthWriteEnable(ctx,dw);sceGxmSetBackDepthWriteEnable(ctx,dw);
  void *buf;float viewport[4]={(float)FB216_W,(float)FB216_H,1,1},u[24];fb216_uniforms(d,u);
  CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
  CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,param,0,24,u));
  CHECK(sceGxmSetVertexStream(ctx,0,gpu_stream+k*6*13));
  CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
 }
 CHECK(sceGxmEndScene(ctx,NULL,NULL));sceGxmFinish(ctx);
 /* reference: per pixel, the depth buffer as the draws leave it */
 unsigned errors=0;*first_bad=UINT_MAX;
 for(unsigned y=0;y<FB216_H;y++)for(unsigned x=0;x<FB216_W;x++){
  const unsigned i=y*FB216_W+x;float zbuf=0;uint32_t w=want[i];
  for(unsigned k=0;k<nd;k++){const fb216_draw *d=&draws[k];
   if((int)x<d->x0||(int)x>=d->x1||(int)y<d->y0||(int)y>=d->y1)continue;
   if(k==0){zbuf=d->z;continue;}
   w=fb216_reference(w,d,zbuf);
  }
  const uint32_t got=px[y*stride+x];
  if(got!=w){if(!errors)*first_bad=i;errors++;
   if(errors<=4)fprintf(stderr,"FB216 MISMATCH x=%u y=%u got=%08X want=%08X\n",x,y,(unsigned)got,(unsigned)w);}
 }
 stream_reset();
 CHECK(sceGxmDestroyRenderTarget(t.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 return errors;
}
static void fb216_gate(void){
 for(unsigned c=0;c<FB216_CANDIDATES&&!fb216_ok;c++){
  char what[32];fb216_describe(c,what,sizeof what);
  SceGxmProgram *p=fb216_compile(c);
  if(!p){fprintf(stderr,"FB216 CANDIDATE index=%u source=%s compile=0\n",c,what);continue;}
  const int fragcolor=(int)sceGxmProgramIsFragColorUsed(p),native=(int)sceGxmProgramIsNativeColorUsed(p),discard=(int)sceGxmProgramIsDiscardUsed(p);
  SceGxmShaderPatcherId id;int reg=sceGxmShaderPatcherRegisterProgram(patcher,p,&id);
  if(reg<0){fprintf(stderr,"FB216 CANDIDATE index=%u source=%s register=0 rc=%08X\n",c,what,(unsigned)reg);free(p);continue;}
  const SceGxmProgramParameter *param=sceGxmProgramFindParameterByName(p,"u");
  SceGxmFragmentProgram *fp=NULL;
  /* A native-colour program blends itself: no fixed-function blend. */
  int rc=sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,NULL,vs,&fp);
  if(rc<0||!param){fprintf(stderr,"FB216 CANDIDATE index=%u source=%s fragcolor_used=%d native=%d fragment_program=%08X uniform=%d\n",c,what,fragcolor,native,(unsigned)rc,param!=NULL);
   if(rc>=0&&fp)sceGxmShaderPatcherReleaseFragmentProgram(patcher,fp);sceGxmShaderPatcherUnregisterProgram(patcher,id);free(p);continue;}
  unsigned first_bad;const unsigned errors=fb216_run(fp,param,&first_bad);
  fprintf(stderr,"FB216 CANDIDATE index=%u source=%s fragcolor_used=%d native=%d discard=%d errors=%u first_bad=%d checked=%u\n",c,what,fragcolor,native,discard,errors,errors?(int)first_bad:-1,FB216_W*FB216_H);
  if(!errors){fb216_ok=1;fb216_candidate=(int)c;fb216_prog=p;fb216_id=id;fb216_param=param;}
  else{sceGxmShaderPatcherReleaseFragmentProgram(patcher,fp);sceGxmShaderPatcherUnregisterProgram(patcher,id);free(p);}
 }
 char what[32];
 fprintf(stderr,"FB216 GATE enabled=%d candidate=%d source=%s alpha_values=256 discard=1 bit_masked_write=1 depth_pass_and_inverted_fail=1 invert_incr=1 used_by_renderer=0\n",
  fb216_ok,fb216_candidate,fb216_candidate>=0?fb216_describe((unsigned)fb216_candidate,what,sizeof what):"none");
}
