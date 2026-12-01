/* Native GXM final-frame blit. REA 08981C2C/08983FF4 describes the output.
 * Immutable ordered-pattern textures use point/repeat address hardware.
 * Source/destination lifetimes, exact 565 colour and all other passes remain.
 * This kernel alone does not bypass the game's GU/GE producer. */
#include "../vita_gxm/texture_storage.h"
#define NOUT06_PATTERNS 32u
static SceGxmFragmentProgram *nout06_fp;
static SceGxmVertexProgram *nout06_vp;
static const SceGxmProgramParameter *nout06_viewport,*nout06_texprep;
static struct {int8_t matrix[16];SceGxmTexture texture;} nout06_patterns[NOUT06_PATTERNS];
static float *nout06_pixels;
static unsigned nout06_count,nout06_available,nout06_testing,nout06_force_old;
unsigned sho_native_output06_gate;
static uint64_t nout06_calls,nout06_fallback;
static const char nout06_source[]=
"float4 main(float4 uv:TEXCOORD0,float4 patternuv:TEXCOORD1,uniform sampler2D image:TEXUNIT0,uniform sampler2D pattern:TEXUNIT1):COLOR0{\n"
" float3 rgb=floor(saturate(tex2D(image,uv.xy).rgb)*255+0.5);\n"
" float d=floor(tex2D(pattern,patternuv.xy).r+0.5);\n"
" rgb=clamp(rgb+d,0,255);\n"
" float3 q=floor(rgb*float3(0.125,0.25,0.125));\n"
" float3 c=floor(q*float3(7.0/31.0,1.0/21.0,7.0/31.0)+0.005);\n"
" return float4((q*float3(8,4,8)+c)/255,1);}\n";
static const char nout06_vertex_source[]=
"void main(float3 aPosition,float4 aColor,float2 aUV,float4 aMeta,uniform float4 viewport,uniform float4 texprep,\n"
"out float4 position:POSITION,out float4 color:COLOR0,out float4 uv:TEXCOORD0,out float4 patternuv:TEXCOORD1){\n"
"position=float4(aPosition.x/viewport.x*2-1,1-aPosition.y/viewport.y*2,aPosition.z*2-1,1);\n"
"color=aColor;uv=float4(aUV*aMeta.y,aMeta.z*aMeta.y,aMeta.x);\n"
"uv.xy=(aUV*aMeta.y/texprep.z)*texprep.xy;uv.xy*=viewport.zw;uv.z=1;\n"
"patternuv=float4(aPosition.xy*0.25,aPosition.z,1);}\n";
/* GXP v1.5 non-dependent sample result type. Read metadata only, never patch
   code. Unknown layouts fail closed instead of guessing a texture contract. */
static int nout13_pattern_precision(const void *program,unsigned size){
 const unsigned char *d=program;
 if(size<156||memcmp(d,"GXP\0",4)||d[4]!=1||d[5]!=5)return -1;
 uint32_t relative;memcpy(&relative,d+44,4);uint64_t varying=44ull+relative;
 if(varying+32>size)return -1;
 uint16_t count;memcpy(&count,d+varying+12,2);
 memcpy(&relative,d+varying+16,4);uint64_t descriptors=varying+16+relative;
 if(count>64||descriptors+16ull*count>size)return -1;
 for(unsigned i=0;i<count;i++){
  uint32_t info,unit,components;const unsigned char *p=d+descriptors+16*i;
  memcpy(&info,p,4);memcpy(&unit,p+4,4);memcpy(&components,p+12,4);
  if(unit==1&&(info&0x40f)!=0xf)return (components>>4)&3;
 }
 return -1;
}
static SceGxmProgram *nout06_compile(const char *name,const char *text,unsigned size,int fragment){
 const SceShaccCgCompileOptions opt=sho_boot1_options(name,fragment,0,1);   /* boot1: shipped GXP / console cache */
 return sho_boot1_program(name,text,size,&opt,0);
}
static void nout06_init(void){
#ifdef SHO_NATIVE_OUTPUT06
 SceGxmProgram *v=nout06_compile("native_output06_v.cg",nout06_vertex_source,sizeof nout06_vertex_source-1,0);
 if(!v){fprintf(stderr,"NATIVE_OUTPUT06 init=0 reason=vertex_compile\n");return;}
 SceGxmShaderPatcherId vid;if(sceGxmShaderPatcherRegisterProgram(patcher,v,&vid)<0)return;
 const char *names[4]={"aPosition","aColor","aUV","aMeta"};const unsigned offsets[4]={0,12,28,36},counts[4]={3,4,2,4};
 SceGxmVertexAttribute attrs[4]={0};
 for(unsigned i=0;i<4;i++){
  const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(v,names[i]);
  if(!p){fprintf(stderr,"NATIVE_OUTPUT06 init=0 missing_attribute=%s\n",names[i]);return;}
  attrs[i].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;attrs[i].offset=offsets[i];attrs[i].componentCount=counts[i];attrs[i].regIndex=sceGxmProgramParameterGetResourceIndex(p);
 }
 SceGxmVertexStream vertex_stream06={52,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
 if(sceGxmShaderPatcherCreateVertexProgram(patcher,vid,attrs,4,&vertex_stream06,1,&nout06_vp)<0)return;
 nout06_viewport=sceGxmProgramFindParameterByName(v,"viewport");nout06_texprep=sceGxmProgramFindParameterByName(v,"texprep");
 const SceGxmProgramParameter *params[2]={nout06_viewport,nout06_texprep};
 for(unsigned i=0;i<2;i++)if(!params[i]||sceGxmProgramParameterGetType(params[i])!=SCE_GXM_PARAMETER_TYPE_F32||sceGxmProgramParameterGetResourceIndex(params[i])*4+16>sceGxmProgramGetDefaultUniformBufferSize(v)){
  fprintf(stderr,"NATIVE_OUTPUT06 init=0 reason=uniform_ABI\n");return;
 }
 SceGxmProgram *p=nout06_compile("native_output06_f.cg",nout06_source,sizeof nout06_source-1,1);
 if(!p||sceGxmProgramIsDiscardUsed(p)){fprintf(stderr,"NATIVE_OUTPUT06 init=0 reason=shader\n");return;}
 const SceGxmProgramParameter *image10=sceGxmProgramFindParameterByName(p,"image"),*pattern10=sceGxmProgramFindParameterByName(p,"pattern");
 if(!image10||!pattern10){fprintf(stderr,"NATIVE_OUTPUT10 ABI valid=0 reason=missing_sampler\n");return;}
 unsigned image_unit10=sceGxmProgramParameterGetResourceIndex(image10),pattern_unit10=sceGxmProgramParameterGetResourceIndex(pattern10);
 fprintf(stderr,"NATIVE_OUTPUT10 ABI image_unit=%u pattern_unit=%u source_float=1 matrix_round=1\n",image_unit10,pattern_unit10);
 if(image_unit10!=0||pattern_unit10!=1)return;
 int precision13=nout13_pattern_precision(p,sceGxmProgramGetSize(p));
 fprintf(stderr,"NATIVE_OUTPUT13 ABI pattern_result_type=%d expected_F16=2 storage=F16_R slot_stride=64 payload=32 shader_unchanged=1 accepted=%u\n",precision13,precision13==2);
 if(precision13!=2)return;
 SceGxmShaderPatcherId id;if(sceGxmShaderPatcherRegisterProgram(patcher,p,&id)<0)return;
 SceGxmBlendInfo b={0};b.colorMask=SCE_GXM_COLOR_MASK_ALL;b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;
 b.colorSrc=b.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE;b.colorDst=b.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
 if(sceGxmShaderPatcherCreateFragmentProgram(patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&b,v,&nout06_fp)<0)return;
 nout06_pixels=alloc_gpu(NOUT06_PATTERNS*16*sizeof(float),0,0,NULL);nout06_available=1;
 fprintf(stderr,"NATIVE_OUTPUT06 init=1 bytes=%u immutable_patterns=%u extra_passes=0\n",NOUT06_PATTERNS*16u*(unsigned)sizeof(float),NOUT06_PATTERNS);
#endif
}
static const SceGxmTexture *nout06_pattern(const psp_blend_state *b){
 static const int8_t zero[16]={0};const int8_t *m=b->dither?&b->dither_m[0][0]:zero;
 for(unsigned i=0;i<nout06_count;i++)if(!memcmp(nout06_patterns[i].matrix,m,16))return &nout06_patterns[i].texture;
 if(nout06_count==NOUT06_PATTERNS)return NULL; /* never reuse in-flight data */
 unsigned i=nout06_count;float *pixels=nout06_pixels+i*16;
 /* Actual main GXP requests F16, including when Cg variables say float.
    Match its sample ABI with exact IEEE half integers, retaining the existing
    Morton helper and 64-byte immutable slot alignment. Only 32 bytes are live. */
 static const uint16_t halves[16]={0xc800,0xc700,0xc600,0xc500,0xc400,0xc200,0xc000,0xbc00,
  0x0000,0x3c00,0x4000,0x4200,0x4400,0x4500,0x4600,0x4700};
 for(unsigned j=0;j<16;j++)if(m[j]<-8||m[j]>7)return NULL;
 uint16_t *half_pixels=(uint16_t*)pixels;memset(pixels,0,64);
 for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
  half_pixels[sho_texture_index(x,y,4,4)]=halves[(int)m[y*4+x]+8];
 __sync_synchronize();SceGxmTexture t;
 int rc;const char *failed=NULL;
 if((rc=sceGxmTextureInitSwizzled(&t,pixels,SCE_GXM_TEXTURE_FORMAT_F16_R,4,4,1))<0)failed="init_swizzled";
 /* Keep the existing type-aware sampler helper, then require REPEAT. */
 else if((rc=sho_gxm_sampler_configure(&t,SCE_GXM_TEXTURE_FILTER_POINT))<0)failed="sampler_configure";
 else if((rc=sceGxmTextureSetUAddrMode(&t,SCE_GXM_TEXTURE_ADDR_REPEAT))<0)failed="repeat_u";
 else if((rc=sceGxmTextureSetVAddrMode(&t,SCE_GXM_TEXTURE_ADDR_REPEAT))<0)failed="repeat_v";
 if(failed){fprintf(stderr,"NATIVE_OUTPUT06 PATTERN rejected_api=%s rc=%08X slot=%u dither=%u\n",failed,(unsigned)rc,i,b->dither);return NULL;}
 memcpy(nout06_patterns[i].matrix,m,16);nout06_patterns[i].texture=t;nout06_count++;
 return &nout06_patterns[i].texture;
}
static const SceGxmTexture *nout06_select(const sho_copy_rect *r,unsigned n,const psp_blend_state *b){
 if(!sho_native_output06_gate||nout06_force_old||!copy_fast146||copy_pipeline!=1||n!=1)return NULL;
 if(!nout06_testing&&(r->w!=480||r->h!=272||r->dy!=0||(r->dx!=0&&r->dx!=480)))return NULL;
 const SceGxmTexture *t=nout06_pattern(b);if(!t)nout06_fallback++;return t;
}
static void nout06_report(uint64_t frame){
 fprintf(stderr,"PERF NATIVE_OUTPUT06 frame=%llu enabled=%u calls=%llu fallback=%llu patterns=%u new_GPU_passes=0 native_GXM=1 GU_GE_bypass=0\n",
  (unsigned long long)frame,sho_native_output06_gate,(unsigned long long)nout06_calls,(unsigned long long)nout06_fallback,nout06_count);
 nout06_calls=nout06_fallback=0;
}
