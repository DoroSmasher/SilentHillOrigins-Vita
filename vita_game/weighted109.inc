/* Persistent unskinned float84 records + packet-owned palette. No guest
 * pointer is retained in a packet. No buffer can be replaced while in flight. */
static sho_weighted_cache109 weighted_cache109;
#include "weighted_diff132.h"
static sho_weighted_track132 weighted_tracks132[SHO_W132_TRACKS];
static int weighted_diff_enabled132;
static uint64_t weighted_diff_us132;
static int weighted_enabled109;
static int weighted_batch_enabled111=1;
static unsigned weighted_limit111=SHO_W109_VERTICES; /* 01.30: bank-local U16, 128 immutable slots. */
static uint64_t weighted_large130,weighted_large_vertices130,weighted_large_misses130;
static uint64_t weighted_relocated131,weighted_source131,weighted_index131,weighted_state131;
static uint64_t weighted_merges111;
static sho_weighted_vertex109 weighted_decode_scratch111[SHO_W109_VERTICES];
extern void sho_ge_weighted_admission111(uint64_t [12][2]) __attribute__((weak));
static uint64_t weighted_calls109,weighted_vertices109,weighted_hits109,weighted_misses109,
 weighted_refresh109,weighted_full109,weighted_reject109,weighted_prepare109,weighted_decode109;
static void weighted109_buffer(void){   /* mem1: on first use */
 if(!weighted_gpu109){weighted_gpu109=alloc_gpu(SHO_W109_SLOTS*SHO_W109_VERTICES*sizeof(sho_weighted_vertex109),0,0,NULL);legacy_alloc_note("weighted109",SHO_W109_SLOTS*SHO_W109_VERTICES*sizeof(sho_weighted_vertex109));}
}
static void weighted109_init(void){
 const char *batch=getenv("SHO_WEIGHTED_BATCH111");weighted_batch_enabled111=!batch||atoi(batch)!=0;
 const char *limit=getenv("SHO_WEIGHTED_LIMIT111");if(limit&&(atoi(limit)==256||atoi(limit)==512||atoi(limit)==1024))weighted_limit111=(unsigned)atoi(limit);
 for(unsigned lit=0;lit<2;lit++){
  weighted_vs109[lit]=compile_shader("skin_v109.cg",0,(int)lit);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,weighted_vs109[lit],&weighted_vsid109[lit]));
  const char *names[]={"sourcePosition","aColor","aUV","sourceNormal","aWeight0","aWeight1"};
  const unsigned off[]={0,12,28,36,52,68},counts[]={3,4,2,3,4,4};
  SceGxmVertexAttribute attrs[6]={0};
  for(unsigned i=0;i<6;i++){
   const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(weighted_vs109[lit],names[i]);
   if(!p)game_fatal("skin109 attribute",i);
   attrs[i].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;attrs[i].offset=off[i];attrs[i].componentCount=counts[i];
   attrs[i].regIndex=sceGxmProgramParameterGetResourceIndex(p);
  }
  SceGxmVertexStream vs={sizeof(sho_weighted_vertex109),SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,weighted_vsid109[lit],attrs,6,&vs,1,&weighted_vp109[lit]));
  weighted_model109[lit]=sceGxmProgramFindParameterByName(weighted_vs109[lit],"modelU");check_uniform(weighted_vs109[lit],weighted_model109[lit],48);
  weighted_light109[lit]=sceGxmProgramFindParameterByName(weighted_vs109[lit],"geLight");check_uniform(weighted_vs109[lit],weighted_light109[lit],SHO_MODEL_LIGHT_ROWS*4);
  weighted_uv109[lit]=sceGxmProgramFindParameterByName(weighted_vs109[lit],"residentU");check_uniform(weighted_vs109[lit],weighted_uv109[lit],8);
  weighted_bones109[lit]=sceGxmProgramFindParameterByName(weighted_vs109[lit],"skinBones");check_uniform(weighted_vs109[lit],weighted_bones109[lit],96);
  if(lit){weighted_transforms109=sceGxmProgramFindParameterByName(weighted_vs109[lit],"transforms");check_uniform(weighted_vs109[lit],weighted_transforms109,24);}
 }
}
static int weighted_equal111(const live_packet *a,const live_packet *b){
 if(a->model!=4||b->model!=4||!a->resident_indexed95||!b->resident_indexed95||
    b->d.n>65532||a->d.n>65532-b->d.n||a->resident_index_first95+a->d.n!=b->resident_index_first95)return 0;
 /* Absolute U16 indices select the immutable weighted vertex bank. first is
    irrelevant to the indexed binding; all uniforms, palette, texture handles,
    blend/depth/stencil/scissor and material choices must remain identical. */
 live_packet x=*a,y=*b;x.first=y.first=0;x.d.n=y.d.n=0;
 x.resident_index_first95=y.resident_index_first95=0;
 return !memcmp(&x,&y,sizeof x);
}
static void weighted_palette109(float out[24][4],const float *bones){
 for(unsigned i=0;i<8;i++)for(unsigned j=0;j<3;j++)for(unsigned k=0;k<4;k++)out[i*3+j][k]=bones[i*12+k*3+j];
}
static unsigned weighted109_selftest(void){
 unsigned saved_blocks=nb;target probe,shadow;
 target_init(&probe,0,64,32,32,16);target_init(&shadow,SG_SHADOW,64,32,32,16);
 unsigned errors=0,compared=0,max_delta=0;uint32_t reference[2048];
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned test=0;test<4;test++)for(unsigned r16=0;r16<2;r16++){
  sho_weighted_vertex109 input[6]={0};float bones[96]={0};unsigned weights=1u<<test;
  for(unsigned i=0;i<8;i++){
   bones[12*i]=1; bones[12*i+4]=1; bones[12*i+8]=1;
   bones[12*i+3]=i&1?.125f:-.125f; /* rotation/shear + translation */
   bones[12*i+9]=i*.03125f; bones[12*i+10]=(int)i*.015625f;
  }
  for(unsigned j=0;j<6;j++){
   unsigned k=order[j];float *v=input[j].f;
   float w=test&1?(k==2?2.f:1.f):1.f;
   v[0]=((k==1||k==2)? .5f:-.5f)*w;v[1]=(k>=2?-.5f:.5f)*w;v[2]=-w;
   v[3]=.75f;v[4]=.5f;v[5]=.25f;v[6]=1;v[11]=v[12]=1;
   for(unsigned i=0;i<weights;i++)input[j].w[i]=1.f/weights;
  }
  unsigned test_base130=SHO_W130_SLOTS_PER_BANK*SHO_W109_VERTICES;
  /* The second bank contains the actual mesh; a zero first bank detects an
     ignored packet source. Existing cases/draw count are unchanged. */
  weighted109_buffer();memset(weighted_gpu109,0,sizeof input);memcpy(weighted_gpu109+test_base130,input,sizeof input);__sync_synchronize();
  for(unsigned path=0;path<2;path++){
   target *t=r16?&shadow:&probe;live_packet *p=&packets[0];memset(p,0,sizeof *p);
   p->d=(sg_draw){.target=r16?SG_SHADOW:0,.w=64,.h=32,.guest_w=32,.guest_h=16,.n=6,.write_colour=1,.write_alpha=1,.atest=-1};
   p->d.scissor[2]=31;p->d.scissor[3]=15;p->d.texscale[0]=p->d.texscale[1]=1;
   if(!r16&&test>=2){p->d.light=1;p->d.strength=1;p->d.light_matrix[0]=1.f/32;p->d.light_matrix[5]=1.f/16;p->d.light_matrix[10]=.1f;p->d.light_matrix[15]=1;p->d.light_zs=p->d.light_zc=32767.5f;}
   p->texture=white_texture;p->tw=p->th=1;p->model=path?4:3;p->cull=SCE_GXM_CULL_NONE;
   if(path)p->geometry_gpu129=(unsigned char*)(weighted_gpu109+test_base130);
   p->resident_uniforms[0]=p->resident_uniforms[1]=1;
   psp_xform_state xs={0};xs.world[0]=xs.world[4]=xs.world[8]=xs.view[0]=xs.view[4]=xs.view[8]=1;
   xs.proj[0]=xs.proj[5]=1;xs.proj[11]=-1;xs.vp_set=1;
   xs.vp_xs=xs.vp_xc=16;xs.vp_ys=-8;xs.vp_yc=8;xs.vp_zs=xs.vp_zc=32768;
   sho_model_prepare(&xs,32,16,&p->model_uniforms);p->selection=model_selection(&p->d);weighted_palette109(p->skin_bones109,bones);
   /* Also exercise normal skinning and vertex colour light. */
   if(!r16&&test&1){
    for(unsigned i=0;i<3;i++)p->model_light.u[i][i]=1;
    p->model_light.u[4][0]=p->model_light.u[4][1]=p->model_light.u[4][2]=128;p->model_light.u[4][3]=1;
    p->model_light.u[3][3]=255;p->model_light.u[5][3]=p->model_light.u[6][3]=1;
    p->model_light.u[8][2]=1;p->model_light.u[9][3]=1;
    p->model_light.u[10][0]=p->model_light.u[10][1]=p->model_light.u[10][2]=128;
   }
   if(!path)for(unsigned j=0;j<6;j++){
    psp_model_vertex v;sho_weighted_skin109(input+j,bones,&v);float *o=stream+j*13;
    memcpy(o,input[j].f,52);memcpy(o,v.pos,12);memcpy(o+9,v.nrm,12);
   }
   if(r16)memset(t->r16,0,4096);else memset(t->pixels,0,8192);
   active_target=t;packet_count=1;complete();unsigned covered=0,case_errors=0;
   for(unsigned j=0;j<2048;j++){
    uint32_t value=r16?((uint16_t*)t->r16)[j]:((uint32_t*)t->pixels)[j];covered+=value!=0;
    if(!path){reference[j]=value;continue;}
    unsigned bad=0;
    if(r16){unsigned d=value>reference[j]?value-reference[j]:reference[j]-value;bad=d>2;if(d>max_delta)max_delta=d;}
    else for(unsigned c=0;c<4;c++){unsigned a=(value>>(c*8))&255,b=(reference[j]>>(c*8))&255,d=a>b?a-b:b-a;if(d>2)bad=1;if(d>max_delta)max_delta=d;}
    case_errors+=bad;compared++;
   }
   if(!covered)errors++;errors+=case_errors;stream_reset();
  }
 }
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));
 CHECK(sceGxmDestroyRenderTarget(probe.rt));CHECK(sceGxmDestroyRenderTarget(shadow.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 weighted_enabled109=!errors;fprintf(stderr,"GPU WEIGHTED109 SELFTEST errors=%u compared=%u max_delta=%u enabled=%d weights=1/2/4/8 normals=1 RGBA_R16=1 forward_light=1 tolerance=2 explicit_bank130=1\n",errors,compared,max_delta,weighted_enabled109);
 stream_reset();draw_count=0;submit_us=wait_us=0;return errors;
}
int sho_ge_try_weighted109(unsigned prim,const sho_weighted_key109 *input,const psp_xform_state *xs,
 const float *bones,sho_weighted_decode109 decode){
 if(!weighted_enabled109||!model_enabled||!homogeneous96_enabled||!resident_mode93)return 0;
 WALL44_SCOPE(W44_BACKEND,0);
 uint64_t at=sceKernelGetProcessTimeWide();weighted_calls109++;
 if(!input||!decode||input->count<3||input->count>weighted_limit111||input->stride==0||input->stride>128||input->bones<1||input->bones>8||
    !sho_resident95_count(prim,input->count)||
    sho_model_state_reason(xs,blend_state.shade_flat,semantic_clear,light_plan.mode)!=SHO_MODEL_ACCEPT)goto rejected;
 sho_weighted_key109 key=*input;key.address&=PSP_ADDR_MASK;key.index_address&=PSP_ADDR_MASK;
 psp_model_vertex state_probe[3]={0};
 if(!sho_homogeneous96_valid(PSP_PRIM_TRIANGLES,state_probe,3,xs))goto rejected;
 unsigned isz=(key.vtype>>11)&3u;if(isz>2)goto rejected;
 key.index_bytes=isz*key.count;unsigned hi=key.count-1;
 const unsigned char *idx=NULL;
 if(isz){
  if(key.index_address<PSP_RAM_BASE||key.index_address>PSP_RAM_BASE+PSP_RAM_SIZE-key.index_bytes)goto rejected;
  idx=psp_mem_read_ptr(key.index_address,key.index_bytes);if(!idx)goto rejected;hi=0;
  for(unsigned i=0;i<key.count;i++){unsigned x=isz==1?idx[i]:(unsigned)idx[2*i]|((unsigned)idx[2*i+1]<<8);if(x>hi)hi=x;}
 }
 key.source_bytes=(hi+1)*key.stride;
 if(key.source_bytes>65536||key.address<PSP_RAM_BASE||key.address>PSP_RAM_BASE+PSP_RAM_SIZE-key.source_bytes)goto rejected;
 const void *src=psp_mem_read_ptr(key.address,key.source_bytes);if(!src)goto rejected;
 uint64_t sg=psp_mem_range_generation(key.address,key.source_bytes),ig=isz?psp_mem_range_generation(key.index_address,key.index_bytes):0;
 unsigned refreshed=0;int slot=sho_weighted_lookup109(&weighted_cache109,&key,src,idx,sg,ig,&refreshed);
 weighted_refresh109+=refreshed;
 if(key.count>512){
  weighted_relocated131+=weighted_cache109.hit131;
  if(slot<0){weighted_source131+=(weighted_cache109.miss131&1)!=0;
   weighted_index131+=(weighted_cache109.miss131&2)!=0;weighted_state131+=weighted_cache109.miss131==4;}
 }
 if(slot<0){
  if(key.count>512&&weighted_diff_enabled132){
   WALL44_SCOPE(W44_REPORT,0);
   uint64_t diagnostic_at=sceKernelGetProcessTimeWide();
   sho_weighted_capture132(&weighted_cache109,&key,src,idx,weighted_tracks132);
   weighted_diff_us132+=sceKernelGetProcessTimeWide()-diagnostic_at;
  }
  weighted_misses109++;weighted_large_misses130+=key.count>512;slot=sho_weighted_victim109(&weighted_cache109,gpu_epoch);
  if(slot<0){weighted_full109++;goto rejected;}
  sho_weighted_vertex109 *vertices=weighted_decode_scratch111;
  uint64_t dt=sceKernelGetProcessTimeWide();int ok=decode(&key,vertices);weighted_decode109+=sceKernelGetProcessTimeWide()-dt;
  if(!ok||!sho_weighted_finite109(vertices,key.count,bones))goto rejected;
  if(!sho_weighted_store109(&weighted_cache109,(unsigned)slot,&key,src,idx,sg,ig))goto rejected;
  weighted109_buffer();memcpy(weighted_gpu109+(unsigned)slot*SHO_W109_VERTICES,vertices,key.count*sizeof *vertices);__sync_synchronize();
 }else{weighted_hits109++;for(unsigned i=0;i<96;i++)if(!isfinite(bones[i])||fabsf(bones[i])>1e12f)goto rejected;}
 /* Uniform-state bounds are checked independently of cached geometry. */
 for(unsigned i=0;i<12;i++)if(!isfinite(xs->world[i])||!isfinite(xs->view[i]))goto rejected;
 for(unsigned i=0;i<16;i++)if(!isfinite(xs->proj[i]))goto rejected;
 unsigned n=sho_resident95_count(prim,key.count);
 flush_batch();mixed_flush();
 if(n>RESIDENT_INDEX_CAPACITY95-resident_index_used95)complete();
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)goto rejected;
 sample_y0=sample_y1=0;SceGxmTexture texture=texture_for(t);
 draw_y0=sc[1]>0?(unsigned)sc[1]:0;draw_y1=sc[3]>=0?(unsigned)sc[3]+1:0;
 if(draw_y0>t->gh)draw_y0=t->gh;if(draw_y1>t->gh)draw_y1=t->gh;
 begin_live(t);if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 live_packet p={.d=current_state(t),.texture=texture,.tw=prepared_texture_w,.th=prepared_texture_h,.model=4,
  .first=sho_weighted_first130((unsigned)slot),.geometry_gpu129=(unsigned char*)(weighted_gpu109+sho_weighted_base130((unsigned)slot)),
  .resident_indexed95=1,.resident_index_first95=resident_index_used95,
  .cull=xs->cull_enable?((!!xs->cull_ccw^resident_cull_flip93)?SCE_GXM_CULL_CCW:SCE_GXM_CULL_CW):SCE_GXM_CULL_NONE};
 p.d.n=n;p.d.texscale[0]=p.d.texscale[1]=1;p.d.texture_addr=canonical(tex_state.addr);
 p.selection=model_selection(&p.d);sho_model_prepare(xs,t->gw,t->gh,&p.model_uniforms);
 p.resident_uniforms[0]=p.resident_uniforms[1]=1;p.resident_uniforms[4]=(float)xs->depth_clamp;
 if(t->addr!=SG_SHADOW)sho_ge_model_light_state(p.model_light.u);
 else{p.model_uniforms.u[7][2]=0;p.model_uniforms.u[11][0]=0;}
 weighted_palette109(p.skin_bones109,bones);
 unsigned written=sho_resident95_indices(prim,p.first,key.count,resident_index_cpu95+resident_index_used95,RESIDENT_INDEX_CAPACITY95-resident_index_used95);
 if(written!=n)game_fatal("skin109 indices",written);resident_index_used95+=written;
 if(weighted_batch_enabled111&&packet_count&&weighted_equal111(&packets[packet_count-1],&p)){
  packets[packet_count-1].d.n+=n;weighted_merges111++;
 }else{packets[packet_count++]=p;opt_packets++;}
 weighted_cache109.e[slot].pinned_epoch=gpu_epoch;
 if(t->addr!=SG_SHADOW&&(p.d.write_colour||p.d.write_alpha||p.d.stencil)){
  int x0=sc[0]>0?sc[0]:0,x1=sc[2]+1;if(x1>(int)t->gw)x1=t->gw;
  mark_target_dirty(t,(sho_rect){x0,(int)draw_y0,x1,(int)draw_y1});
 }
 if(key.count>512){weighted_large130++;weighted_large_vertices130+=key.count;}
 weighted_vertices109+=key.count;weighted_prepare109+=sceKernelGetProcessTimeWide()-at;return 1;
rejected:
 weighted_reject109++;weighted_prepare109+=sceKernelGetProcessTimeWide()-at;return 0;
}
static void weighted109_report(unsigned long long frame){
 /* Start after initial loading. At most four comparisons per semantic mesh,
    one pending sample per report, sixteen identities: no per-vertex logging. */
 weighted_diff_enabled132=frame>=500;
 for(unsigned i=0;i<SHO_W132_TRACKS;i++){
  sho_weighted_track132 *t=weighted_tracks132+i;if(!t->pending)continue;
  fprintf(stderr,"PERF WEIGHTED132 frame=%llu track=%u sample=%u source=%08X reference=%08X reference_age=%llu vtype=%u count=%u stride=%u source_bytes=%u bones=%u want_normal=%d pos_off=%d norm_off=%d tex_off=%d col_off=%d changed_records=%u weight_bytes=%u position_bytes=%u normal_bytes=%u UV_bytes=%u colour_bytes=%u ignored_bytes=%u unreferenced_bytes=%u index_bytes_changed=%u first_offset=%u old_byte=%u new_byte=%u diagnostic_only=1\n",frame,i,t->samples,t->source,t->reference,(unsigned long long)t->reference_age,t->key.vtype,t->key.count,t->key.stride,t->key.source_bytes,t->key.bones,t->key.want_normal,t->key.pos_off,t->key.norm_off,t->key.tex_off,t->key.col_off,t->diff.records,t->diff.bytes[W132_WEIGHT],t->diff.bytes[W132_POSITION],t->diff.bytes[W132_NORMAL],t->diff.bytes[W132_UV],t->diff.bytes[W132_COLOUR],t->diff.bytes[W132_IGNORED],t->diff.bytes[W132_UNREFERENCED],t->index_changed,t->diff.first,t->diff.old_byte,t->diff.new_byte);
  t->pending=0;
 }
 fprintf(stderr,"PERF WEIGHTED132_COST frame=%llu compare_ms=%.3f max_tracks=%u max_samples_per_track=4 diagnostic_only=1\n",frame,weighted_diff_us132/1000.,SHO_W132_TRACKS);weighted_diff_us132=0;
 fprintf(stderr,"PERF WEIGHTED131 frame=%llu large_content_reuse=%llu large_miss_source=%llu large_miss_index=%llu large_miss_no_state=%llu exact_bytes=1 immutable_GPU=1\n",frame,(unsigned long long)weighted_relocated131,(unsigned long long)weighted_source131,(unsigned long long)weighted_index131,(unsigned long long)weighted_state131);
 weighted_relocated131=weighted_source131=weighted_index131=weighted_state131=0;
 fprintf(stderr,"PERF WEIGHTED130 frame=%llu banks=%u slots=%u GPU_bytes=%u large_draws=%llu large_vertices=%llu large_misses=%llu local_U16=1 GE_commands_retained=1\n",frame,SHO_W130_BANKS,SHO_W109_SLOTS,(unsigned)(SHO_W109_SLOTS*SHO_W109_VERTICES*sizeof(sho_weighted_vertex109)),(unsigned long long)weighted_large130,(unsigned long long)weighted_large_vertices130,(unsigned long long)weighted_large_misses130);
 weighted_large130=weighted_large_vertices130=weighted_large_misses130=0;
 uint64_t admission111[12][2]={{0}};
 if(sho_ge_weighted_admission111)sho_ge_weighted_admission111(admission111);
 fprintf(stderr,"PERF WEIGHTED111 frame=%llu bank_vertices=%u limit=%u batch=%d merges=%llu admission_calls_vertices=",frame,SHO_W109_SLOTS*SHO_W109_VERTICES,weighted_limit111,weighted_batch_enabled111,(unsigned long long)weighted_merges111);
 for(unsigned i=0;i<12;i++)fprintf(stderr,"%s%u:%llu/%llu",i?",":"",i,(unsigned long long)admission111[i][0],(unsigned long long)admission111[i][1]);
 fprintf(stderr,"\n");weighted_merges111=0;
 fprintf(stderr,"PERF WEIGHTED109 frame=%llu mode=%u enabled=%d calls=%llu vertices=%llu hits=%llu misses=%llu generation_refresh=%llu pinned_full=%llu rejected=%llu prepare_inclusive_ms=%.3f decode_nested_ms=%.3f GPU_skin=1 palette_owned=1\n",frame,resident_mode93,weighted_enabled109,
  (unsigned long long)weighted_calls109,(unsigned long long)weighted_vertices109,(unsigned long long)weighted_hits109,(unsigned long long)weighted_misses109,(unsigned long long)weighted_refresh109,(unsigned long long)weighted_full109,(unsigned long long)weighted_reject109,weighted_prepare109/1000.,weighted_decode109/1000.);
 weighted_calls109=weighted_vertices109=weighted_hits109=weighted_misses109=weighted_refresh109=weighted_full109=weighted_reject109=weighted_prepare109=weighted_decode109=0;
}
