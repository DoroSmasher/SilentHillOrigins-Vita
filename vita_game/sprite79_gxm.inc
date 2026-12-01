/* Claude 79: transformed GE sprites drawn on the GPU (sprite79.h): the GXM
 * part, included before issue_packet_range. The producer and the hardware
 * gate follow in sprite79.inc.
 *
 * Producer side (CPU1 front, called from the GE sprite path): one packet per
 * call, the repacked sprite slots appended to the live CPU stream, so the
 * existing stream_upload copies them to the GPU arena and their lifetime is
 * the live stream's (pinned until complete()). The packet is an ordinary
 * model-0 live packet (same state, texture, fragment program, blend, depth,
 * stencil, region clip) with sprite79 = number of sprites; issue_packet_range
 * only swaps the vertex program, its uniforms, the second stream and the
 * instanced draw. Selection is made from a conservative synthetic vertex
 * set: positions outside the scissor (exact fragment clip kept), the actual
 * colour alpha range, non-neutral fog when fog is on.
 * Enabled only after sprite79_selftest compares it with the CPU path on the
 * hardware. Flag: sho_sprite79_enabled. */
#include "sprite79.h"
static SceGxmProgram *sprite79_vs[4];static SceGxmShaderPatcherId sprite79_vsid[4];
static SceGxmVertexProgram *sprite79_vp[4];   /* index: affine*2 + vertex light */
static const SceGxmProgramParameter *sprite79_viewport[4],*sprite79_rows[4],*sprite79_texprep[4],*sprite79_transforms[4];
static uint16_t *sprite79_index_gpu;static float *sprite79_corner_gpu;
static int sprite79_ready;
int sho_sprite79_enabled=1;
static uint64_t sprite79_packets,sprite79_sprites,sprite79_declined[6],sprite79_us;
static void sprite79_init(void){
 static const int variant[4]={-1,1,2,3};
 for(unsigned k=0;k<4;k++){
  sprite79_vs[k]=compile_shader("sprite_v79.cg",0,variant[k]);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,sprite79_vs[k],&sprite79_vsid[k]));
  const char *names[]={"aPosA","aPosB","aRawUV","aColorB","aFlags","aCorner"};
  const unsigned offsets[]={0,12,24,40,44,0},counts[]={3,3,4,4,1,1},streams[]={0,0,0,0,0,1};
  SceGxmVertexAttribute attrs[6]={0};
  for(unsigned a=0;a<6;a++){
   const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(sprite79_vs[k],names[a]);
   if(!p)game_fatal("sprite79 missing vertex attribute",a);
   attrs[a].streamIndex=streams[a];attrs[a].offset=offsets[a];attrs[a].componentCount=counts[a];
   attrs[a].format=a==3?SCE_GXM_ATTRIBUTE_FORMAT_U8N:SCE_GXM_ATTRIBUTE_FORMAT_F32;
   attrs[a].regIndex=sceGxmProgramParameterGetResourceIndex(p);
  }
  SceGxmVertexStream vs[2]={{52,SCE_GXM_INDEX_SOURCE_INSTANCE_16BIT},{4,SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
  CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,sprite79_vsid[k],attrs,6,vs,2,&sprite79_vp[k]));
  sprite79_viewport[k]=sceGxmProgramFindParameterByName(sprite79_vs[k],"viewport");check_uniform(sprite79_vs[k],sprite79_viewport[k],4);
  sprite79_rows[k]=sceGxmProgramFindParameterByName(sprite79_vs[k],"spriteU");check_uniform(sprite79_vs[k],sprite79_rows[k],SHO_SPRITE79_ROWS*4);
  if(k>=2){sprite79_texprep[k]=sceGxmProgramFindParameterByName(sprite79_vs[k],"texprep");check_uniform(sprite79_vs[k],sprite79_texprep[k],4);}
  if(k&1){sprite79_transforms[k]=sceGxmProgramFindParameterByName(sprite79_vs[k],"transforms");check_uniform(sprite79_vs[k],sprite79_transforms[k],24);}
 }
 /* Permanent: corner ids and the quad index pattern for every instance
    (written out in full, so the draw needs no assumption on index wrap). */
 sprite79_corner_gpu=alloc_gpu(16,0,0,NULL);
 for(unsigned k=0;k<4;k++)sprite79_corner_gpu[k]=(float)k;
 sprite79_index_gpu=alloc_gpu(SHO_SPRITE79_MAX*6*2,0,0,NULL);
 static const uint16_t order[6]={0,1,2,0,2,3};
 for(unsigned i=0;i<SHO_SPRITE79_MAX*6;i++)sprite79_index_gpu[i]=order[i%6];
 __sync_synchronize();
}
static unsigned sprite79_variant(int affine,int vertex_light){return (affine?2u:0u)+(vertex_light?1u:0u);}
/* issue_packet_range hooks (renderer.c). */
static void sprite79_set_uniforms(const live_packet *packet,void *buf,unsigned variant,const float viewport[4],
                                  const float texprep[4],const float transforms[6][4]){
 CHECK(sceGxmSetUniformDataF(buf,sprite79_viewport[variant],0,4,viewport));
 CHECK(sceGxmSetUniformDataF(buf,sprite79_rows[variant],0,SHO_SPRITE79_ROWS*4,(const float*)packet->model_uniforms.u));
 if(variant>=2)CHECK(sceGxmSetUniformDataF(buf,sprite79_texprep[variant],0,4,texprep));
 if(variant&1)CHECK(sceGxmSetUniformDataF(buf,sprite79_transforms[variant],0,24,(const float*)transforms));
}
static void sprite79_draw(const live_packet *packet,const void *instances){
 CHECK(sceGxmSetVertexStream(ctx,0,instances));
 CHECK(sceGxmSetVertexStream(ctx,1,sprite79_corner_gpu));
 CHECK(sceGxmDrawInstanced(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,sprite79_index_gpu,packet->sprite79*6,6));
}

