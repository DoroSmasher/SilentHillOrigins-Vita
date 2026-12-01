/* Fable s3b (2026-11-02): resident static world models (world_draw.h), drawn
 * with the subsystem's own programs. Included by ngx.inc after ngx_draw.
 *
 * Per object: the state blocks the marker kept give the target, the view and
 * the model matrix the game uploaded; the meshes are resident (own vertex
 * format: float position, ABGR colour, float uv; u16 indices), the textures
 * palette textures (P8 + ABGR palette). Shading: the unlit RenderWare
 * material (material colour x prelit vertex colour) x texture, the fog by
 * view depth, the flashlight beam and its shadow map as ngx draws them, the
 * alpha test the pass holds. No GE state is emulated beyond what this shading
 * needs: no vtype, no lighting model, no texture function table. */
#include "world_draw.h"

static const char ngx_wd_v_src[] =
"struct VOut { float4 pos : POSITION; float4 col : COLOR0; float4 uvf : TEXCOORD0; float4 lh : TEXCOORD1; };\n"
"float3 m43(float3 v, float4 r0, float4 r1, float4 r2, float4 r3, float w){ return v.x * r0.xyz + v.y * r1.xyz + v.z * r2.xyz + w * r3.xyz; }\n"
"VOut main(float3 aPos, float4 aCol, float2 aUv,\n"
"  uniform float4 uWorld[4], uniform float4 uView[4], uniform float4 uProj[4],\n"
"  uniform float4 uScreen, uniform float4 uTarget, uniform float4 uUv,\n"
"  uniform float4 uColour,   /* material colour; w: 1 when the vertex colour multiplies it */\n"
"  uniform float4 uFog,      /* far, dist, enable */\n"
"  uniform float4 uLightVP[4])\n"
"{\n"
"  VOut o;\n"
"  float3 wp = m43(aPos, uWorld[0], uWorld[1], uWorld[2], uWorld[3], 1.0);\n"
"  float3 ep = m43(wp, uView[0], uView[1], uView[2], uView[3], 1.0);\n"
"  float4 cp = ep.x * uProj[0] + ep.y * uProj[1] + ep.z * uProj[2] + uProj[3];\n"
"  o.pos.x = (cp.x * uScreen.x + cp.w * uScreen.z) * uTarget.x - cp.w;\n"
"  o.pos.y = cp.w - (cp.y * uScreen.y + cp.w * uScreen.w) * uTarget.y;\n"
"  o.pos.z = cp.z * uTarget.z + cp.w * uTarget.w;\n"
"  o.pos.w = cp.w;\n"
"  float4 vc = uColour.w > 0.5 ? aCol : float4(1.0, 1.0, 1.0, 1.0);\n"
"  o.col = float4(saturate(uColour.rgb * vc.rgb), vc.a);\n"
"  float fogf = uFog.z > 0.5 ? saturate((uFog.x + ep.z) * uFog.y) : 1.0;\n"
"  o.uvf = float4(aUv * uUv.xy + uUv.zw, fogf, 1.0);\n"
"  o.lh = wp.x * uLightVP[0] + wp.y * uLightVP[1] + wp.z * uLightVP[2] + uLightVP[3];\n"
"  return o;\n"
"}\n";
static const char ngx_wd_f_src[] =
"float4 main(float4 col : COLOR0, float4 uvf : TEXCOORD0, float4 lh : TEXCOORD1, uniform sampler2D tex : TEXUNIT0,\n"
"  uniform float4 uBeam, uniform float4 uFogCol, uniform float4 uAlpha, uniform float4 uShadow, uniform sampler2D smap : TEXUNIT1)\n"
"{\n"
"  float4 t = tex2D(tex, uvf.xy);\n"
"  float4 c = float4(col.rgb * t.rgb, col.a * t.a);\n"
"  float3 albedo = c.rgb;\n"
"  if (uBeam.x > 0.5 && uBeam.y > 0.5 && lh.w > 0.000001) {   /* the flashlight, as ngx's V_BEAM */\n"
"    float3 lp = lh.xyz / lh.w;\n"
"    float cone = 1.0 - smoothstep(0.40, 1.0, length(lp.xy));\n"
"    if (lp.z >= -1.0 && lp.z <= 1.0 && cone > 0.0) {\n"
"      float vis = 1.0;\n"
"      if (uShadow.x > 1.5) {\n"
"        float2 suv = lp.xy * 0.5 + 0.5; suv.y = 1.0 - suv.y; float dd = uShadow.z;\n"
"        const float2 kz = float2(255.0, 65280.0) * (2.0 / 65535.0);\n"
"        float4 sz = float4(dot(tex2D(smap, suv + float2(dd, dd)).rg, kz), dot(tex2D(smap, suv - float2(dd, dd)).rg, kz),\n"
"                           dot(tex2D(smap, suv + float2(dd, -dd)).rg, kz), dot(tex2D(smap, suv + float2(-dd, dd)).rg, kz)) - 1.0;\n"
"        vis = dot(step(-0.0035, (lp.z - sz) * uShadow.y), float4(0.25, 0.25, 0.25, 0.25));\n"
"      }\n"
"      float d1 = lh.w - 1.5, beam = saturate(2.0 * cone * vis * (1.0 / (1.0 + 0.05 * lh.w * lh.w) + 1.0 / (1.0 + 0.05 * d1 * d1)) * uBeam.z);\n"
"      c.rgb = min(c.rgb + albedo * float3(0.90, 0.88, 0.80) * beam, max(c.rgb, albedo));\n"
"    }\n"
"  }\n"
"  c.rgb = lerp(uFogCol.rgb, saturate(c.rgb), uvf.z);\n"
"#if WD_ALPHA\n"
"  { float a8 = floor(c.a * 255.0 + 0.5), r = uAlpha.z; float f = uAlpha.y; bool ok = true;\n"
"    if (f < 0.5) ok = false; else if (f < 1.5) ok = true; else if (f < 2.5) ok = a8 == r; else if (f < 3.5) ok = a8 != r;\n"
"    else if (f < 4.5) ok = a8 < r; else if (f < 5.5) ok = a8 <= r; else if (f < 6.5) ok = a8 > r; else ok = a8 >= r;\n"
"    if (!ok) discard; }\n"
"#endif\n"
"  return saturate(c);\n"
"}\n";

static struct {
 int ready;   /* 0 not tried, 1 ready, -1 failed */
 SceGxmProgram *vp,*fp[2];SceGxmShaderPatcherId vid,fid[2];
 SceGxmVertexProgram *vprog;SceGxmFragmentProgram *fprog[2];
 const SceGxmProgramParameter *uWorld,*uView,*uProj,*uScreen,*uTarget,*uUv,*uColour,*uFog,*uLightVP;
 const SceGxmProgramParameter *uBeam[2],*uFogCol[2],*uAlpha[2],*uShadow[2];
 uint64_t objects,meshes,skipped,failed;
} WD;

static void ngx_wd_init(void){
 WD.ready=-1;
 static char fsrc[sizeof ngx_wd_f_src+64];
 WD.vp=ngx_compile("wd_v.cg",ngx_wd_v_src,0);
 for(int k=0;k<2;k++){snprintf(fsrc,sizeof fsrc,"#define WD_ALPHA %d\n%s",k,ngx_wd_f_src);WD.fp[k]=ngx_compile(k?"wd_fa.cg":"wd_f.cg",fsrc,1);}
 if(!WD.vp||!WD.fp[0]||!WD.fp[1]){fprintf(stderr,"NGX WORLD_DRAW shader compile failed\n");return;}
 if(sceGxmShaderPatcherRegisterProgram(patcher,WD.vp,&WD.vid)<0)return;
 for(int k=0;k<2;k++)if(sceGxmShaderPatcherRegisterProgram(patcher,WD.fp[k],&WD.fid[k])<0)return;
 const SceGxmProgramParameter *ap=sceGxmProgramFindParameterByName(WD.vp,"aPos"),*ac=sceGxmProgramFindParameterByName(WD.vp,"aCol"),*au=sceGxmProgramFindParameterByName(WD.vp,"aUv");
 if(!ap||!ac||!au)return;
 const SceGxmVertexAttribute at[3]={
  {0,(unsigned short)offsetof(wd_vertex,pos),SCE_GXM_ATTRIBUTE_FORMAT_F32,3,(unsigned short)sceGxmProgramParameterGetResourceIndex(ap)},
  {0,(unsigned short)offsetof(wd_vertex,colour),SCE_GXM_ATTRIBUTE_FORMAT_U8N,4,(unsigned short)sceGxmProgramParameterGetResourceIndex(ac)},
  {0,(unsigned short)offsetof(wd_vertex,uv),SCE_GXM_ATTRIBUTE_FORMAT_F32,2,(unsigned short)sceGxmProgramParameterGetResourceIndex(au)}};
 const SceGxmVertexStream st={sizeof(wd_vertex),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
 if(sceGxmShaderPatcherCreateVertexProgram(patcher,WD.vid,at,3,&st,1,&WD.vprog)<0)return;
 for(int k=0;k<2;k++)if(sceGxmShaderPatcherCreateFragmentProgram(patcher,WD.fid[k],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,NULL,WD.vp,&WD.fprog[k])<0)return;
#define WD_P(prog,n) WD.n=sceGxmProgramFindParameterByName(prog,#n)
 WD_P(WD.vp,uWorld);WD_P(WD.vp,uView);WD_P(WD.vp,uProj);WD_P(WD.vp,uScreen);WD_P(WD.vp,uTarget);WD_P(WD.vp,uUv);WD_P(WD.vp,uColour);WD_P(WD.vp,uFog);WD_P(WD.vp,uLightVP);
#undef WD_P
 for(int k=0;k<2;k++){
  WD.uBeam[k]=sceGxmProgramFindParameterByName(WD.fp[k],"uBeam");WD.uFogCol[k]=sceGxmProgramFindParameterByName(WD.fp[k],"uFogCol");
  WD.uAlpha[k]=sceGxmProgramFindParameterByName(WD.fp[k],"uAlpha");WD.uShadow[k]=sceGxmProgramFindParameterByName(WD.fp[k],"uShadow");
 }
 WD.ready=1;fprintf(stderr,"NGX WORLD_DRAW programs ready\n");
}

/* RenderWare's filter/address word (material+80), read as the old path's
 * n1_sampler does: address 3 and up clamp (mirror 2 has no GE mode and
 * repeats), filters 2/4/6 are linear. */
static void ngx_wd_sampler(SceGxmTexture *t,uint32_t f){
 const unsigned u=f>>8&15u,v=f>>12&15u,m=f&0xFFu;
 const unsigned cu=((u>>1)&u&1u)|((u>>2)&1u),cv=((v>>1)&v&1u)|((v>>2)&1u);
 sceGxmTextureSetUAddrMode(t,cu?SCE_GXM_TEXTURE_ADDR_CLAMP:SCE_GXM_TEXTURE_ADDR_REPEAT);
 sceGxmTextureSetVAddrMode(t,cv?SCE_GXM_TEXTURE_ADDR_CLAMP:SCE_GXM_TEXTURE_ADDR_REPEAT);
 const SceGxmTextureFilter fl=(m&1u)||!m?SCE_GXM_TEXTURE_FILTER_POINT:SCE_GXM_TEXTURE_FILTER_LINEAR;
 sceGxmTextureSetMinFilter(t,fl);sceGxmTextureSetMagFilter(t,fl);
}

static void ngx_world_draw(const ngu_record *rec){
 const ngu_raster *r=rec->blk[NGU_BLK_RASTER];const ngu_view *v=rec->blk[NGU_BLK_VIEW];
 const ngu_xform *x=rec->blk[NGU_BLK_XFORM];const ngu_texture *tx=rec->blk[NGU_BLK_TEX];
 const wd_draw *d=rec->vertex_data;
 if(!WD.ready)ngx_wd_init();
 if(WD.ready<0||!d||!d->model||NL.in_shadow||ngx_smap_pass){WD.skipped++;return;}
 ngx_target *t=ngx_target_for(r->fbp,r->fbw,r->psm);
 if(!t){WD.skipped++;return;}
 ngx_begin(t,r->zbp,2u);
 if(!ngx_cur){WD.failed++;return;}
 ngx_vfog_note(rec,r,v);
 NL.beam=NL.scene&&NL.vp_ok&&r->psm==3&&r->fbw==512;
 const int alpha=(r->enable>>NGU_ALPHA_TEST&1)!=0;
 sceGxmSetVertexProgram(ctx,WD.vprog);sceGxmSetFragmentProgram(ctx,WD.fprog[alpha]);
 ngx_raster_state(r,v);
 sceGxmSetCullMode(ctx,(r->enable>>NGU_CULL_FACE&1)?(r->front_face?SCE_GXM_CULL_CCW:SCE_GXM_CULL_CW):SCE_GXM_CULL_NONE);
 sceGxmSetFragmentTexture(ctx,1,ngx_smap?&ngx_smap->tex:&white_texture);
 float world[16],view[16];ngx_rows43(world,&x->world);ngx_rows43(view,&v->view);
 const float tg[4]={2.0f/(float)t->w,2.0f/(float)t->h,0,0};
 float zs=(v->depth_range[0]+v->depth_range[1])*0.5f-v->depth_range[0],zc=(v->depth_range[0]+v->depth_range[1])*0.5f;
 if(zs==0.0f){zs=32767.5f;zc=32767.5f;}
 const float target[4]={tg[0],tg[1],zs/65535.0f,zc/65535.0f};
 const float screen[4]={v->vp_scale[0],v->vp_scale[1],v->vp_centre[0]-v->off[0],v->vp_centre[1]-v->off[1]};
 const float uv[4]={tx->uv_scale[0],tx->uv_scale[1],tx->uv_off[0],tx->uv_off[1]};
 const float fog[4]={r->fog_far,r->fog_dist,(float)(r->enable>>NGU_FOG&1),0};
 static const float off16[16]={0};
 const float *lvp=NL.beam&&NL.active?ngx_lp.light_vp:off16;
 float fogc[4];ngx_rgb(fogc,r->fog_color,1);
 const float am[4]={(float)alpha,(float)r->alpha_func,(float)r->alpha_ref,0};
 const float bm[4]={(float)(NL.beam&&ngx_gdiag!=1),(float)NL.active,NL.colour,0};
 const float sh[4]={NL.beam&&NL.active&&NL.shadow_frame&&ngx_smap_drawn?2.0f:0.0f,ngx_smap_k*ngx_abshadow_k,ngx_abshadow_tap*0.5f/(float)NGX_SMAP_SIZE,0};
 const wd_model *m=d->model;
 for(unsigned i=0;i<m->mesh_count&&i<WD_MESHES;i++){
  const wd_mesh *s=&m->mesh[i];
  if(!s->index_count)continue;
  SceGxmTexture tex;
  if(s->texture){memcpy(&tex,s->texture,sizeof tex);ngx_wd_sampler(&tex,s->sampler);}
  sceGxmSetFragmentTexture(ctx,0,s->texture?&tex:&white_texture);
  void *u;
  if(sceGxmReserveVertexDefaultUniformBuffer(ctx,&u)<0){WD.failed++;return;}
  const uint32_t c=d->material[i];
  const float use_vc=(d->prelit&&s->has_colour)?1.0f:0.0f;
  const float ucol[4]={(float)(c&0xFFu)/255.0f,(float)(c>>8&0xFFu)/255.0f,(float)(c>>16&0xFFu)/255.0f,use_vc};
  ngx_uset(u,WD.uWorld,16,world);ngx_uset(u,WD.uView,16,view);ngx_uset(u,WD.uProj,16,&v->proj.r[0][0]);
  ngx_uset(u,WD.uScreen,4,screen);ngx_uset(u,WD.uTarget,4,target);ngx_uset(u,WD.uUv,4,uv);
  ngx_uset(u,WD.uColour,4,ucol);ngx_uset(u,WD.uFog,4,fog);ngx_uset(u,WD.uLightVP,16,lvp);
  void *fu;
  if(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&fu)<0){WD.failed++;return;}
  ngx_uset(fu,WD.uBeam[alpha],4,bm);ngx_uset(fu,WD.uFogCol[alpha],4,fogc);ngx_uset(fu,WD.uAlpha[alpha],4,am);ngx_uset(fu,WD.uShadow[alpha],4,sh);
  sceGxmSetVertexStream(ctx,0,s->vertices);
  ngx_w2_class=ngx_w2_classify(r,WD.fprog[alpha],0);   /* world2: read by the sceGxmDraw wrapper */
  const int rc=sceGxmDraw(ctx,s->prim==WD_STRIP?SCE_GXM_PRIMITIVE_TRIANGLE_STRIP:s->prim==WD_FAN?SCE_GXM_PRIMITIVE_TRIANGLE_FAN:SCE_GXM_PRIMITIVE_TRIANGLES,
   SCE_GXM_INDEX_FORMAT_U16,s->indices,s->index_count);
  if(rc<0)WD.failed++;else WD.meshes++;
 }
 WD.objects++;t->drawn++;t->written_frame=ngx_stat[7]+1;t->mem_serial=ngx_frame_mem_serial;
 if(ngx_cur)ngx_scene_draws++;
}
static void ngx_wd_report(unsigned long long frame){
 fprintf(stderr,"PERF WORLD_DRAW_GPU frame=%llu ready=%d objects=%llu meshes=%llu skipped=%llu failed=%llu\n",frame,WD.ready,
  (unsigned long long)WD.objects,(unsigned long long)WD.meshes,(unsigned long long)WD.skipped,(unsigned long long)WD.failed);
 WD.objects=WD.meshes=WD.skipped=WD.failed=0;
}
