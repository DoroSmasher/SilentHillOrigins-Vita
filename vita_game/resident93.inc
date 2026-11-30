/* Included only in the live renderer. Own immutable buffers outlive every
 * queued packet; no guest address is used by GXM and no source readback exists. */
static void *resident_file93;
extern uint32_t sho_matrix104_on;
static FILE *resident_perf93;
static unsigned resident_mode93,resident_policy93=2,resident_active93;
static unsigned resident_cull_flip93;
static uint64_t resident_eligible93,resident_draws93,resident_vertices93,resident_prepare93;
static struct {
 int valid;target *t;sg_draw d;psp_tex_state tex;psp_clut_state clut;
 uint64_t ram,gpu,epoch;unsigned queued;
 SceGxmTexture texture;unsigned tw,th;
} resident_prepared95;
static int resident_equal95(const live_packet *a,const live_packet *b){
 if(!a->resident_indexed95||!b->resident_indexed95||a->model!=2||b->model!=2||
    b->d.n>65532||a->d.n>65532-b->d.n||a->resident_index_first95+a->d.n!=b->resident_index_first95)return 0;
 /* Compare exactly the same bytes without copying two 1.7 KB packets to
    the stack just to zero three fields. Preserve padding comparisons too. */
 const unsigned char *x=(const unsigned char*)a,*y=(const unsigned char*)b;
 const size_t n=offsetof(live_packet,d)+offsetof(sg_draw,n),
   r=offsetof(live_packet,resident_offset),i=offsetof(live_packet,resident_index_first95);
 const size_t ne=n+sizeof a->d.n,re=r+sizeof a->resident_offset,ie=i+sizeof a->resident_index_first95;
 return !memcmp(x,y,n)&&!memcmp(x+ne,y+ne,r-ne)&&
   !memcmp(x+re,y+re,i-re)&&!memcmp(x+ie,y+ie,sizeof *a-ie);
}
#include "resident181.inc"
#include "resident182.inc"
static sho_geometry129_cache geometry_cache129;
int sho_early166_enabled=1;
static uint64_t early166_live;
static uint64_t geometry_draws129,geometry_vertices129,geometry_prepare129;
static sho_geometry129_entry *geometry_live129(uint32_t address,unsigned count,const void *source){
 uint32_t a=address&PSP_ADDR_MASK;uint64_t bytes=(uint64_t)count*36;
 if(!source||a<PSP_RAM_BASE||(uint64_t)a+bytes>PSP_RAM_BASE+PSP_RAM_SIZE)return NULL;
 /* GPU-written RAM aliases have a different ownership/version domain. */
 for(unsigned k=0;k<nt;k++){
  if(targets[k].addr==SG_SHADOW)continue;
  uint64_t n=(uint64_t)live_info[k].stride*targets[k].gh*(live_info[k].fmt==3?4:2);
  if(sho_resident95_overlap(a,bytes,targets[k].addr,n))return NULL;
 }
 if(!geometry_cache129.gpu){render155_join();geometry_cache129.gpu=alloc_gpu(SHO_G129_PAGES*SHO_G129_PAGE,0,0,NULL);}
 return sho_geometry129_get(&geometry_cache129,a,count,source,psp_mem_range_generation(a,(unsigned)bytes),gpu_epoch);
}
static void resident93_init(void){
 /* vrw265: no game data shipped. The IntroRoad sidecar (vertex arrays taken
    from the game archive) is gone; the bank stays empty, so sho_asset93_find
    always misses and IntroRoad goes through the live geometry cache (129) like
    every other level. resident_gpu93 is only the enable switch of the resident,
    early166 and weighted109 paths now: a small zeroed buffer, never a source. */
 (void)resident_file93;
 resident_gpu93=alloc_gpu(6*36,0,0,NULL);
 memset(resident_gpu93,0,6*36);__sync_synchronize();
 resident_index_cpu95=malloc(RESIDENT_INDEX_CAPACITY95*2);
 if(!resident_index_cpu95)game_fatal("resident95 cached indices",RESIDENT_INDEX_CAPACITY95*2);
 resident_index_gpu95=alloc_gpu(RESIDENT_INDEX_CAPACITY95*2,0,0,NULL);
 for(unsigned lit=0;lit<2;lit++){
  resident_vs93[lit]=compile_shader("resident_v93.cg",0,(int)lit);
  CHECK(sceGxmShaderPatcherRegisterProgram(patcher,resident_vs93[lit],&resident_vsid93[lit]));
  const char *names[]={"aPosition","aColor","aUV","aMeta"};
  unsigned offsets[]={24,8,0,12},counts[]={3,4,2,3};SceGxmVertexAttribute attrs[4]={0};
  for(unsigned k=0;k<4;k++){
   const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(resident_vs93[lit],names[k]);
   if(!p)game_fatal("resident93 missing vertex attribute",k);
   attrs[k].format=k==1?SCE_GXM_ATTRIBUTE_FORMAT_U8N:SCE_GXM_ATTRIBUTE_FORMAT_F32;
   attrs[k].offset=offsets[k];attrs[k].componentCount=counts[k];attrs[k].regIndex=sceGxmProgramParameterGetResourceIndex(p);
  }
  SceGxmVertexStream native_stream={36,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,resident_vsid93[lit],attrs,4,&native_stream,1,&resident_vp93[lit]));
  const unsigned decoded_offsets96[]={0,12,28,36};
  for(unsigned k=0;k<4;k++){attrs[k].offset=decoded_offsets96[k];attrs[k].format=SCE_GXM_ATTRIBUTE_FORMAT_F32;}
  SceGxmVertexStream decoded_stream96={52,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
  CHECK(sceGxmShaderPatcherCreateVertexProgram(patcher,resident_vsid93[lit],attrs,4,&decoded_stream96,1,&homogeneous_vp96[lit]));
  resident_model93[lit]=sceGxmProgramFindParameterByName(resident_vs93[lit],"modelU");check_uniform(resident_vs93[lit],resident_model93[lit],48);
  resident_light93[lit]=sceGxmProgramFindParameterByName(resident_vs93[lit],"geLight");check_uniform(resident_vs93[lit],resident_light93[lit],SHO_MODEL_LIGHT_ROWS*4);
  resident_uv93[lit]=sceGxmProgramFindParameterByName(resident_vs93[lit],"residentU");check_uniform(resident_vs93[lit],resident_uv93[lit],8);
  if(lit){resident_transforms93=sceGxmProgramFindParameterByName(resident_vs93[lit],"transforms");check_uniform(resident_vs93[lit],resident_transforms93,24);}
 }
 FILE *f=fopen("ux0:data/sho_native/resident_assets93.txt","r");
 if(f){unsigned policy;if(fscanf(f,"%u",&policy)==1&&policy<=2)resident_policy93=policy;fclose(f);}
 resident_policy93=1; /* 01.15: proven path pinned; no historical startup A/B. */
 resident_mode93=resident_policy93==1;
 sho_matrix104_on=resident_mode93;
 resident_perf93=fopen("ux0:data/sho_native/resident93.csv","w");
 if(resident_perf93){fprintf(resident_perf93,"frame,time_us,frame_ms,mode,active_frame,eligible_prims,resident_prims,resident_vertices,prepare_us,version_checks,binding_hits,comparisons,compared_bytes,invalidations,early_calls,early_accepted,early_vertices,early_dirty_planes\n");fflush(resident_perf93);}
 /* Claude 143: per-frame rows go to the card on the log writer thread (log126.c). */
 if(resident_perf93){extern int sho_log_async_file(FILE*,const char*);int rc=sho_log_async_file(resident_perf93,"ux0:data/sho_native/resident93.csv");fprintf(stderr,"LOG143 resident93.csv async=%d\n",rc==0);}
 fprintf(stderr,"RESIDENT93 READY assets=%u vertices=%u gpu_bytes=%u policy=%u mode=%u block_frames=32 source=live129_only sidecar=0 vtype=000001FF hardware_clipping=1 guest_RenderWare_bypassed=0\n",
  resident_bank93.count,resident_bank93.ref_count,(unsigned)resident_bank93.bytes,resident_policy93,resident_mode93);
}
int sho_early101_asset(unsigned prim,unsigned count,uint32_t address){
 if(!resident_gpu93||!resident_mode93||count<3||count>65532||
    (prim!=PSP_PRIM_TRIANGLES&&prim!=PSP_PRIM_TRIANGLE_STRIP)||
    (prim==PSP_PRIM_TRIANGLES&&count%3))return 0;
 unsigned indices=sho_resident95_count(prim,count);uint32_t offset;
 if(!indices||indices>65532)return 0;
 const void *source=psp_mem_read_ptr(address,count*36);
 if(sho_asset93_find(&resident_front_bank161,address,source,count,psp_mem_range_generation,&offset)&&
    offset%36==0&&offset/36+count<=65536)return 1;
 /* Integrated c66: producer admits CPU data only; CPU1 creates the live
  * GPU copy from captured inputs, with exact GE fallback if refused.
  * Claude 166: any other level. The live geometry cache keeps a GPU copy of
  * the guest array checked against its RAM write generation (a changed
  * vertex makes a new copy), so the unclipped strip can go to the GPU the
  * same way IntroRoad's does. Arrays the cache refuses keep the guest clip. */
 if(sho_early166_enabled&&source&&(address&PSP_ADDR_MASK)>=PSP_RAM_BASE&&
    (uint64_t)(address&PSP_ADDR_MASK)+(uint64_t)count*36<=PSP_RAM_BASE+PSP_RAM_SIZE&&
    sho_geometry129_finite(source,count)){early166_live++;return 1;}
 return 0;
}
/* Claude 176 (diagnostic): where a resident93 PRIM spends its time, by phase
 * and topology (0 strip/list, 1 fan): find, texture, begin, prepare, tail. */
static uint64_t r176_us[2][6],r176_prims[2];
static struct {uint64_t calls,us[9];} resident_prep;
static void resident_prep_step(int enabled,uint64_t *at,unsigned stage){
 if(!enabled)return;
 uint64_t now=sceKernelGetProcessTimeWide();resident_prep.us[stage]+=now-*at;*at=now;
}
static void resident_prep_report(uint64_t frame){
 static const char *const names[]={"find","flush","index_reuse","target_state","texture","begin","uniforms","indices","tail"};
 fprintf(stderr,"PERF ASSET_BINDING frame=%llu cumulative_probes=%llu cumulative_hits=%llu bucket_steps=%llu linear_binding_scan=0 exact_generation=1\n",(unsigned long long)frame,(unsigned long long)resident_bank93.probes,(unsigned long long)resident_bank93.hits,(unsigned long long)resident_bank93.binding_steps);
 resident_bank93.binding_steps=0;
 for(unsigned i=0;i<9;i++)fprintf(stderr,"PERF SMALL_FAN_PREP frame=%llu stage=%s calls=%llu wall_us=%llu vertices_max=8 nested_resident=1\n",(unsigned long long)frame,names[i],(unsigned long long)resident_prep.calls,(unsigned long long)resident_prep.us[i]);
 memset(&resident_prep,0,sizeof resident_prep);
}
int sho_ge_try_resident93(unsigned prim,unsigned count,uint32_t address,const psp_xform_state *xs,const float *uv){
 if(frame_record_state==1){   /* Claude 210: vtype 0x1FF, stride 36: uv f32x2, colour 8888, normal f32x3, position f32x3 */
  static psp_model_vertex rec[512];const unsigned n=count<512?count:512;const uint8_t *raw=psp_mem_ptr(address,n*36u);
  if(raw){for(unsigned i=0;i<n;i++){const uint8_t *e=raw+i*36u;float f[8];memcpy(f,e,8);memcpy(f+2,e+12,24);
    rec[i].u=f[0]*uv[0]+uv[2];rec[i].v=f[1]*uv[1]+uv[3];memcpy(&rec[i].rgba,e+8,4);
    rec[i].nrm[0]=f[2];rec[i].nrm[1]=f[3];rec[i].nrm[2]=f[4];rec[i].pos[0]=f[5];rec[i].pos[1]=f[6];rec[i].pos[2]=f[7];}
   frame_record_model("resident93",(int)prim,rec,(int)n,xs);}
 }
 if(!resident_gpu93||count<3||count>65535||(prim==PSP_PRIM_TRIANGLES&&count%3)||
    sho_model_state_reason(xs,blend_state.shade_flat,semantic_clear,light_plan.mode)!=SHO_MODEL_ACCEPT)return 0;
 for(unsigned i=0;i<4;i++)if(!isfinite(uv[i]))return 0;
 for(unsigned i=0;i<12;i++)if(!isfinite(xs->world[i])||!isfinite(xs->view[i]))return 0;
 for(unsigned i=0;i<16;i++)if(!isfinite(xs->proj[i]))return 0;
 unsigned index_count=sho_resident95_count(prim,count);
 if(!index_count||index_count>65532)return 0;
 /* Cached geometry versions stay pinned to gpu_epoch. New indices append
    beyond the frozen consumer limit; packet mutation is producer-bank local. */
 sho_resident182_sample sched182 __attribute__((cleanup(resident182_end)))=resident182_begin(prim);
 uint64_t at=sceKernelGetProcessTimeWide();uint32_t offset;
 const int profile_small_fan=render161_consumer&&prim==PSP_PRIM_TRIANGLE_FAN&&count<=8;
 uint64_t prep_at=at;if(profile_small_fan)resident_prep.calls++;
 sho_geometry129_entry *geometry129=NULL;
 const void *src=psp_mem_read_ptr(address,count*36);
 if(!sho_asset93_find(&resident_bank93,address,src,count,psp_mem_range_generation,&offset)){
  uint64_t cache_at=sceKernelGetProcessTimeWide();
  if(resident_mode93)geometry129=geometry_live129(address,count,src);
  geometry_prepare129+=sceKernelGetProcessTimeWide()-cache_at;
  if(!geometry129){resident_prepare93+=sceKernelGetProcessTimeWide()-at;return 0;}
  offset=0;
 }
 const int f176=prim==PSP_PRIM_TRIANGLE_FAN;uint64_t m176=sceKernelGetProcessTimeWide();r176_us[f176][0]+=m176-at;r176_prims[f176]++;
 resident_prep_step(profile_small_fan,&prep_at,0);
 resident_eligible93++;
 if(!resident_mode93){resident_prepare93+=sceKernelGetProcessTimeWide()-at;return 0;}
 if(offset%36||offset/36+count>65536){resident_prepare93+=sceKernelGetProcessTimeWide()-at;return 0;}
 flush_batch();mixed_flush();resident_prep_step(profile_small_fan,&prep_at,1);
 if(index_count>RESIDENT_INDEX_CAPACITY95-resident_index_used95)complete();
 resident_prep_step(profile_small_fan,&prep_at,2);
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("resident93 target missing",fb_addr);
 sg_draw state=current_state(t);
 int reuse=resident_prepared95.valid&&active_target==t&&resident_prepared95.t==t&&
   packet_count&&packet_count==resident_prepared95.queued&&packets[packet_count-1].model==2&&
   resident_prepared95.ram==psp_mem_write_serial()&&resident_prepared95.gpu==gpu_coherence_serial&&
   resident_prepared95.epoch==gpu_epoch&&!memcmp(&state,&resident_prepared95.d,sizeof state)&&
   !memcmp(&tex_state,&resident_prepared95.tex,sizeof tex_state)&&!memcmp(&clut_state,&resident_prepared95.clut,sizeof clut_state);
 resident_prep_step(profile_small_fan,&prep_at,3);
 SceGxmTexture texture;unsigned tw,th;
 if(reuse){texture=resident_prepared95.texture;tw=resident_prepared95.tw;th=resident_prepared95.th;resident_reuse95++;}
 else{
  texture_entry *hot181=resident_texture181(&state);
  if(hot181){texture=hot181->texture;tw=sceGxmTextureGetWidth(&texture);th=sceGxmTextureGetHeight(&texture);}
  else{sample_y0=sample_y1=0;texture=texture_for(t);tw=prepared_texture_w;th=prepared_texture_h;}
 }
 {const uint64_t n176=sceKernelGetProcessTimeWide();r176_us[f176][1]+=n176-m176;m176=n176;}
 resident_prep_step(profile_small_fan,&prep_at,4);
 int y0=sc[1]>0?sc[1]:0,y1=sc[3]+1;if(y1>(int)t->gh)y1=t->gh;if(y0>y1)y0=y1;
 draw_y0=(unsigned)y0;draw_y1=(unsigned)y1;
 if(!reuse)begin_live(t);if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 {const uint64_t n176=sceKernelGetProcessTimeWide();r176_us[f176][2]+=n176-m176;m176=n176;}
 resident_prep_step(profile_small_fan,&prep_at,5);
 live_packet candidate={0},*p=&candidate;
 *p=(live_packet){.d=state,.texture=texture,.tw=tw,.th=th,
   .model=2,.resident_offset=0,.primitive=PSP_PRIM_TRIANGLES,
   .geometry_gpu129=geometry129?geometry_cache129.gpu+geometry129->page*SHO_G129_PAGE:NULL,
   .resident_indexed95=1,.resident_index_first95=resident_index_used95,
   .cull=xs->cull_enable?((!!xs->cull_ccw^resident_cull_flip93)?SCE_GXM_CULL_CCW:SCE_GXM_CULL_CW):SCE_GXM_CULL_NONE};
 p->d.n=index_count;p->d.texscale[0]=p->d.texscale[1]=1;p->d.texture_addr=canonical(tex_state.addr);
 p->selection=model_selection(&p->d);resident_uniforms181(xs,t->gw,t->gh,&p->model_uniforms);
 memcpy(p->resident_uniforms,uv,16);p->resident_uniforms[4]=(float)xs->depth_clamp;
 if(t->addr!=SG_SHADOW)sho_ge_model_light_state(p->model_light.u);
 else{p->model_uniforms.u[7][2]=0;p->model_uniforms.u[11][0]=0;}
 {const uint64_t n176=sceKernelGetProcessTimeWide();r176_us[f176][3]+=n176-m176;m176=n176;}
 resident_prep_step(profile_small_fan,&prep_at,6);
 unsigned written=sho_resident95_indices(prim,offset/36,count,resident_index_cpu95+resident_index_used95,RESIDENT_INDEX_CAPACITY95-resident_index_used95);
 if(written!=index_count)game_fatal("resident95 topology",written);
 resident_index_used95+=written;resident_prep_step(profile_small_fan,&prep_at,7);
 if(reuse&&packet_count&&resident_equal95(packets+packet_count-1,p)){packets[packet_count-1].d.n+=index_count;resident_merges95++;}
 else{packets[packet_count++]=*p;opt_packets++;}
 if(t->addr!=SG_SHADOW&&(p->d.write_colour||p->d.write_alpha||p->d.stencil)){
  int x0=sc[0]>0?sc[0]:0,x1=sc[2]+1;if(x1>(int)t->gw)x1=t->gw;if(x0>x1)x0=x1;
  mark_target_dirty(t,(sho_rect){x0,y0,x1,y1});
 }
 /* Cache only ordinary RAM textures: a target/CLUT feedback view must retain
    all original barriers even if its descriptor happens to be unchanged. */
 uint32_t ta=canonical(tex_state.addr),ca=canonical(clut_state.addr);
 resident_prepared95.valid=(!state.tex_enable||(ta>=PSP_RAM_BASE&&ta<PSP_RAM_BASE+PSP_RAM_SIZE))&&
   (!clut_state.addr||(ca>=PSP_RAM_BASE&&ca<PSP_RAM_BASE+PSP_RAM_SIZE));
 /* Targets may also live in guest RAM. Exclude every alias, including padded
    rows and CLUT reads, rather than assuming that RAM means CPU ownership. */
 uint64_t tex_bytes=(uint64_t)tex_state.stride*tex_state.h*4;
 if(tex_bytes<4096)tex_bytes=4096;
 if(state.tex_enable&&((uint64_t)ta+tex_bytes>PSP_RAM_BASE+PSP_RAM_SIZE))resident_prepared95.valid=0;
 if(clut_state.addr&&((uint64_t)ca+4096>PSP_RAM_BASE+PSP_RAM_SIZE))resident_prepared95.valid=0;
 for(unsigned k=0;resident_prepared95.valid&&k<nt;k++){
  if(targets[k].addr==SG_SHADOW)continue;
  uint64_t bytes=(uint64_t)live_info[k].stride*targets[k].gh*(live_info[k].fmt==3?4:2);
  if((state.tex_enable&&sho_resident95_overlap(ta,tex_bytes,targets[k].addr,bytes))||
     (clut_state.addr&&sho_resident95_overlap(ca,4096,targets[k].addr,bytes)))resident_prepared95.valid=0;
 }
 resident_prepared95.t=t;resident_prepared95.d=state;resident_prepared95.tex=tex_state;resident_prepared95.clut=clut_state;
 resident_prepared95.ram=psp_mem_write_serial();resident_prepared95.gpu=gpu_coherence_serial;resident_prepared95.epoch=gpu_epoch;
 resident_prepared95.texture=texture;resident_prepared95.tw=tw;resident_prepared95.th=th;resident_prepared95.queued=packet_count;
 if(geometry129){
  /* Texture preparation may have completed a prior epoch. Pin at enqueue,
     after every operation that can advance it, not just at cache lookup. */
  geometry129->epoch=gpu_epoch;geometry_draws129++;geometry_vertices129+=count;__sync_synchronize();
 }
 resident_draws93++;resident_vertices93+=count;
 r176_us[f176][4]+=sceKernelGetProcessTimeWide()-m176;
 resident_prep_step(profile_small_fan,&prep_at,8);
 resident_prepare93+=sceKernelGetProcessTimeWide()-at;return 1;
}
static void resident93_frame(uint64_t frame,uint64_t now,double ms){
 if(!resident_gpu93)return;
 resident181_report(frame);
 fprintf(stderr,"PERF GEOMETRY129 frame=%llu draws=%llu vertices=%llu hits=%llu version_rechecks=%llu copies=%llu upload_bytes=%llu pressure_fallbacks=%llu nonfinite_fallbacks=%llu prepare_ms=%.3f owned_GPU_bytes=%u format=raw36 command_GE_retained=1 early166_live=%llu\n",(unsigned long long)frame,(unsigned long long)geometry_draws129,(unsigned long long)geometry_vertices129,(unsigned long long)geometry_cache129.hits,(unsigned long long)geometry_cache129.rechecks,(unsigned long long)geometry_cache129.copies,(unsigned long long)geometry_cache129.copy_bytes,(unsigned long long)geometry_cache129.pressure,(unsigned long long)geometry_cache129.nonfinite,geometry_prepare129/1000.,geometry_cache129.gpu?SHO_G129_PAGES*SHO_G129_PAGE:0,(unsigned long long)early166_live);
 geometry_draws129=geometry_vertices129=geometry_prepare129=0;
 geometry_cache129.hits=geometry_cache129.rechecks=geometry_cache129.copies=geometry_cache129.copy_bytes=geometry_cache129.pressure=geometry_cache129.nonfinite=0;
 uint64_t early101[4];sho_early101_frame_stats(early101);
 if(resident_eligible93)fprintf(stderr,"PERF RESIDENT95 frame=%llu mode=%u merges=%llu preparation_reuse=%llu index_upload_bytes=%llu\n",(unsigned long long)frame,resident_mode93,(unsigned long long)resident_merges95,(unsigned long long)resident_reuse95,(unsigned long long)resident_index_copy95);
 resident_merges95=resident_reuse95=resident_index_copy95=0;
 sho_asset93_bank *b=&resident_bank93;
 if(resident_perf93){fprintf(resident_perf93,"%llu,%llu,%.3f,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
  (unsigned long long)frame,(unsigned long long)now,ms,resident_mode93,!!resident_eligible93,
  (unsigned long long)resident_eligible93,(unsigned long long)resident_draws93,(unsigned long long)resident_vertices93,
  (unsigned long long)resident_prepare93,(unsigned long long)b->version_checks,(unsigned long long)b->hits,
  (unsigned long long)b->comparisons,(unsigned long long)b->compared_bytes,(unsigned long long)b->invalidations,
  (unsigned long long)early101[0],(unsigned long long)early101[1],(unsigned long long)early101[2],(unsigned long long)early101[3]);fflush(resident_perf93);}
 if(resident_eligible93){
  resident_active93++;
  if(resident_active93<=2||resident_active93%32==0)fprintf(stderr,"PERF RESIDENT93 frame=%llu active=%u mode=%u eligible=%llu prims=%llu vertices=%llu prepare_ms=%.3f lookups=%llu invalidations=%llu GPU_static_bytes=%u\n",
   (unsigned long long)frame,resident_active93,resident_mode93,(unsigned long long)resident_eligible93,
   (unsigned long long)resident_draws93,(unsigned long long)resident_vertices93,resident_prepare93/1000.,
   (unsigned long long)b->probes,(unsigned long long)b->invalidations,(unsigned)b->bytes);
  if(resident_policy93==2&&resident_active93%32==0){resident_mode93^=1;sho_matrix104_on=resident_mode93;fprintf(stderr,"RESIDENT93 SWITCH next_mode=%u active=%u completed_frame=%llu\n",resident_mode93,resident_active93,(unsigned long long)frame);}
 }
 resident_eligible93=resident_draws93=resident_vertices93=resident_prepare93=0;
 b->probes=b->hits=b->version_checks=b->comparisons=b->compared_bytes=b->invalidations=0;
}
