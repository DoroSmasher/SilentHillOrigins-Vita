/* Claude 248: vertex programs specialized to the GE light configuration.
 *
 * model_v / resident_v93 / skin_v109 evaluate all four GE lights, every light
 * type (directional/point/spot) and kind (diffuse/specular/powered) per
 * vertex, selected by uniform flags. On the SGX the vertex stage of a scene
 * completes before its tiles are shaded and shares the USSE with fragment
 * work, so this per-vertex cost is on the GPU critical path (main truck scene:
 * ~42 ms vertex stage per frame).
 *
 * A configuration key holds only the branch classes the shaders test (light
 * enabled, type 0/1/2, kind 0/1/2, spot-direction flag, colour-material and
 * separate-specular flags). The specialized program gets one representative
 * literal per class, so every comparison takes the same branch as the uniform
 * version; the numeric light data still comes from geLight. A variant is used
 * only when its uniform layout is the full original one; otherwise, while it
 * compiles, or for any failure the original program draws.
 * 248c: an uncached compile takes 2-4 s on the Vita, so compiles run on a
 * low-priority CPU2 thread (compile_shader is serialized by a lock); the
 * shader patcher is not thread-safe, so registration and vertex-program
 * creation stay on the renderer thread. */
#define VL248_MAX 48
typedef struct {
 uint32_t key;unsigned kind,lit,ok;
 int state;   /* 0 queued, 1 compiled (program or NULL), 2 finished; written with release */
 uint64_t compile_us;
 SceGxmProgram *program;SceGxmShaderPatcherId id;
 SceGxmVertexProgram *vp,*vp96;
 const SceGxmProgramParameter *model,*light,*uv,*bones,*transforms;
 unsigned bytes;uint64_t vertices,draws;
} vl248_variant;
static vl248_variant vl248[VL248_MAX];static unsigned vl248_count;
static int vl248_on=1;
static uint64_t vl248_compiles,vl248_compile_us,vl248_failures;
static SceUID vl248_thread=-1,vl248_sema=-1;static unsigned vl248_published;
static uint64_t vl248_hit_vertices,vl248_wait_vertices,vl248_full_vertices,vl248_unlit_vertices;
/* sho_vl248_prefix (extra vertex defines) is declared in gxm_core.inc by build.py. */
static uint32_t vl248_key(const sho_model_light *l){
 const float (*u)[4]=l->u;
 if(!(u[4][3]>0.5f))return 0;   /* lighting off: one key per kind */
 uint32_t k=1u|(uint32_t)(u[5][3]>0.5f)<<1|(uint32_t)(u[6][3]>0.5f)<<2|(uint32_t)(u[7][3]>0.5f)<<3|(uint32_t)!(u[33][3]<0.5f)<<4;
 for(unsigned i=0;i<4;i++){
  const float e=u[9+4*i][3],t=u[8+4*i][3],kd=u[10+4*i][3],s=u[25+2*i][3];
  if(e<0.5f)continue;
  const unsigned tc=t>1.5f?2:t>0.5f?1:0,kc=kd>1.5f?2:(kd>0.5f&&kd<1.5f)?1:0,sc=tc==2&&s>0.5f;
  k|=(1u|tc<<1|kc<<3|sc<<5)<<(5+6*i);
 }
 return k;
}
static const SceGxmProgramParameter *vl248_param(const SceGxmProgram *p,const char *name,unsigned floats,int *full){
 const SceGxmProgramParameter *q=sceGxmProgramFindParameterByName(p,name);
 if(q&&sceGxmProgramParameterGetComponentCount(q)*sceGxmProgramParameterGetArraySize(q)!=floats)*full=0;
 return q;
}
static void vl248_compile(vl248_variant *v){   /* compile thread */
 static const char *const files[]={"model_v.cg","resident_v93.cg","skin_v109.cg"};
 char prefix[640];const uint32_t k=v->key;
 int n=snprintf(prefix,sizeof prefix,"#define SHO_VL 1\n#define VL_ON %d.0\n#define VL_CA %u.0\n#define VL_CD %u.0\n#define VL_CS %u.0\n#define VL_SEP %u.0\n",
  k?1:0,(k>>1)&1,(k>>2)&1,(k>>3)&1,(k>>4)&1);
 for(unsigned i=0;i<4;i++){
  const unsigned f=(k>>(5+6*i))&63;
  n+=snprintf(prefix+n,sizeof prefix-n,"#define VL_E%u %u.0\n#define VL_T%u %u.0\n#define VL_K%u %u.0\n#define VL_S%u %u.0\n",i,f&1,i,(f>>1)&3,i,(f>>3)&3,i,(f>>5)&1);
 }
 uint64_t at=sceKernelGetProcessTimeWide();
 v->program=compile_shader_vl248(files[v->kind],v->kind==0?(v->lit?1:-1):(int)v->lit,prefix);
 v->compile_us=sceKernelGetProcessTimeWide()-at;
 __atomic_store_n(&v->state,1,__ATOMIC_RELEASE);
}
static int vl248_worker(SceSize size,void *arg){
 (void)size;(void)arg;unsigned done=0;
 for(;;){
  CHECK(sceKernelWaitSema(vl248_sema,1,NULL));
  const unsigned n=__atomic_load_n(&vl248_published,__ATOMIC_ACQUIRE);
  while(done<n)vl248_compile(&vl248[done++]);
 }
 return 0;
}
static void vl248_finish(vl248_variant *v){   /* renderer thread */
 const uint32_t k=v->key;
 vl248_compile_us+=v->compile_us;vl248_compiles++;
 if(!v->program||sceGxmShaderPatcherRegisterProgram(patcher,v->program,&v->id)<0){vl248_failures++;return;}
 int full=1;
 v->model=vl248_param(v->program,"modelU",48,&full);
 v->light=vl248_param(v->program,"geLight",SHO_MODEL_LIGHT_ROWS*4,&full);
 v->uv=v->kind?vl248_param(v->program,"residentU",8,&full):NULL;
 v->bones=v->kind==2?vl248_param(v->program,"skinBones",96,&full):NULL;
 v->transforms=v->lit?vl248_param(v->program,"transforms",24,&full):NULL;
 if(!v->model||(v->kind&&!v->uv)||(v->kind==2&&!v->bones)||(v->lit&&!v->transforms))full=0;
 if(!full){vl248_failures++;return;}
 if(v->kind==0)make_vertex(v->program,v->id,&v->vp);
 else if(v->kind==1){
  const char *names[]={"aPosition","aColor","aUV","aMeta"};
  unsigned offsets[]={24,8,0,12},counts[]={3,4,2,3};SceGxmVertexAttribute attrs[4]={0};
  for(unsigned i=0;i<4;i++){
   const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(v->program,names[i]);if(!p){vl248_failures++;return;}
   attrs[i].format=i==1?SCE_GXM_ATTRIBUTE_FORMAT_U8N:SCE_GXM_ATTRIBUTE_FORMAT_F32;
   attrs[i].offset=offsets[i];attrs[i].componentCount=counts[i];attrs[i].regIndex=sceGxmProgramParameterGetResourceIndex(p);
  }
  SceGxmVertexStream native_stream={36,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  if(sceGxmShaderPatcherCreateVertexProgram(patcher,v->id,attrs,4,&native_stream,1,&v->vp)<0){vl248_failures++;return;}
  const unsigned decoded[]={0,12,28,36};
  for(unsigned i=0;i<4;i++){attrs[i].offset=decoded[i];attrs[i].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;}
  SceGxmVertexStream decoded_stream={52,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  if(sceGxmShaderPatcherCreateVertexProgram(patcher,v->id,attrs,4,&decoded_stream,1,&v->vp96)<0){vl248_failures++;return;}
 }else{
  const char *names[]={"sourcePosition","aColor","aUV","sourceNormal","aWeight0","aWeight1"};
  const unsigned off[]={0,12,28,36,52,68},counts[]={3,4,2,3,4,4};SceGxmVertexAttribute attrs[6]={0};
  for(unsigned i=0;i<6;i++){
   const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(v->program,names[i]);if(!p){vl248_failures++;return;}
   attrs[i].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;attrs[i].offset=off[i];attrs[i].componentCount=counts[i];
   attrs[i].regIndex=sceGxmProgramParameterGetResourceIndex(p);
  }
  SceGxmVertexStream skin_stream={sizeof(sho_weighted_vertex109),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  if(sceGxmShaderPatcherCreateVertexProgram(patcher,v->id,attrs,6,&skin_stream,1,&v->vp)<0){vl248_failures++;return;}
 }
 v->bytes=sceGxmProgramGetSize(v->program);v->ok=1;
 fprintf(stderr,"VL248 VARIANT kind=%u lit=%u key=%08X bytes=%u compile_ms=%.3f background=1\n",v->kind,v->lit,(unsigned)k,v->bytes,v->compile_us/1000.);
}
/* model: packet->model (1 model_v, 2/3 resident_v93, 4 skin_v109). */
static const vl248_variant *vl248_get(unsigned model,unsigned lit,const sho_model_light *light,unsigned vertices){
 if(!vl248_on||!model||model>4)return NULL;
 const unsigned kind=model==1?0:model==4?2:1;
 const uint32_t key=vl248_key(light);
 if(!key)vl248_unlit_vertices+=vertices;
 for(unsigned i=0;i<vl248_count;i++){
  vl248_variant *v=&vl248[i];
  if(v->key==key&&v->kind==kind&&v->lit==lit){
   const int state=__atomic_load_n(&v->state,__ATOMIC_ACQUIRE);
   if(state==0){vl248_wait_vertices+=vertices;return NULL;}
   if(state==1){vl248_finish(v);v->state=2;}
   if(!v->ok){vl248_full_vertices+=vertices;return NULL;}
   v->vertices+=vertices;v->draws++;vl248_hit_vertices+=vertices;return v;
  }
 }
 if(vl248_count==VL248_MAX){vl248_full_vertices+=vertices;return NULL;}
 if(vl248_thread<0){
  if(vl248_sema<0)vl248_sema=sceKernelCreateSema("sho_vl248",0,0,VL248_MAX,NULL);
  /* below every game and helper thread; CPU2 only (CPU0 guest, CPU1 renderer) */
  if(vl248_sema>=0)vl248_thread=sho_thread183_create("sho_vl248",vl248_worker,0xA0,0x40000,SCE_KERNEL_CPU_MASK_USER_2);
  if(vl248_thread<0||sceKernelStartThread(vl248_thread,0,NULL)<0){vl248_on=0;fprintf(stderr,"VL248 disabled: compile thread\n");return NULL;}
 }
 vl248_variant *v=&vl248[vl248_count++];*v=(vl248_variant){.key=key,.kind=kind,.lit=lit};
 __atomic_store_n(&vl248_published,vl248_count,__ATOMIC_RELEASE);CHECK(sceKernelSignalSema(vl248_sema,1));
 vl248_wait_vertices+=vertices;return NULL;
}
static void vl248_report(uint64_t frame){
 fprintf(stderr,"PERF VL248 frame=%llu enabled=%d variants=%u compiles=%llu compile_ms=%.3f failures=%llu hit_vertices=%llu wait_vertices=%llu fallback_vertices=%llu unlit_vertices=%llu\n",
  (unsigned long long)frame,vl248_on,vl248_count,(unsigned long long)vl248_compiles,vl248_compile_us/1000.,(unsigned long long)vl248_failures,
  (unsigned long long)vl248_hit_vertices,(unsigned long long)vl248_wait_vertices,(unsigned long long)vl248_full_vertices,(unsigned long long)vl248_unlit_vertices);
 vl248_hit_vertices=vl248_wait_vertices=vl248_full_vertices=vl248_unlit_vertices=0;
 static uint64_t last;if(frame-last<300)return;last=frame;
 for(unsigned i=0;i<vl248_count;i++)if(vl248[i].draws)
  fprintf(stderr,"VL248 USE kind=%u lit=%u key=%08X ok=%u bytes=%u draws=%llu vertices=%llu\n",vl248[i].kind,vl248[i].lit,(unsigned)vl248[i].key,vl248[i].ok,vl248[i].bytes,
   (unsigned long long)vl248[i].draws,(unsigned long long)vl248[i].vertices);
}
