/* Positional CPU work only. Immutable owned bytes/matrices/viewport; local
 * screen memos, no global GE writes, memory translation or backend in workers.
 * Caller retains light/notes/bbox/cache, exact-check cadence and ordered clip.
 * Uses existing CPU0/1/2 workers; no third pool or asynchronous guest access. */
typedef struct {
 uint32_t vt;unsigned stride;int po,to,fog,clip_fast;
 float world[12],view[12];ge_sp wsp[4][4],su,sv,ou,ov;unsigned tw,th;
 int vp_set;float vp_xs,vp_xc,vp_ys,vp_yc,vp_zs,vp_zc,off_x,off_y;
} geo122_state;
typedef struct {
 float model[3],eye[3],clip[4],u,v,sx,sy,sz;int x,y,fast;
} geo122_result;
static geo122_state geo122_owned;
static unsigned char geo122_raw[256*GEO120_STRIDE];
static geo122_result geo122_results[256];
static int sho_geo122_enabled=1;
static struct {uint64_t calls,vertices,prepare_ns,caller_ns,join_ns,total_ns;
 uint64_t lane_ns[3],lane_vertices[3],core_masks[3];} geo122_stats;

/* PURE_SCREEN_HELPERS */

static void geo122_kernel(unsigned first,unsigned end){
 const geo122_state *s=&geo122_owned;
 ge_sp_memo memos[6]={0};
 for(unsigned i=first;i<end;i++){
  geo122_result *r=&geo122_results[i];const uint8_t *vp=geo122_raw+i*s->stride;
  geo120_read_pos_model_at(vp,0,s->vt,s->po,r->model);
  memset(r->eye,0,sizeof r->eye);
  if(s->fog){float world[3];mul_4x3(s->world,r->model,world);mul_4x3(s->view,world,r->eye);}
  r->fast=s->clip_fast&&sho_clip_fast66(s->wsp,r->model,r->clip);
  if(!r->fast)sho_ge_clip_reference66(s->wsp,r->model,r->clip);
  r->sx=r->sy=r->sz=0;r->x=r->y=0;
  if(r->clip[3]>1e-6f)geo122_screen(s,memos,r->clip,&r->sx,&r->sy,&r->sz,&r->x,&r->y);
  r->u=r->v=0;
  if(s->to>=0&&VT_TEX(s->vt)){
   float u,v;geo120_read_uv_raw_at(vp,0,s->vt,s->to,&u,&v);
   const ge_sp us=ge_sp_of(u),vs=ge_sp_of(v);
   const ge_term tu[2]={ge_mul_sp(&us,&s->su),ge_mul_sp(&s->ou,&GE_SP_ONE)};
   const ge_term tv[2]={ge_mul_sp(&vs,&s->sv),ge_mul_sp(&s->ov,&GE_SP_ONE)};
   r->u=(float)(ge_sum(tu,2)*(double)s->tw);r->v=(float)(ge_sum(tv,2)*(double)s->th);
  }
 }
}

static int geo122_prepare(unsigned first,unsigned n,int stride,int po,int to,const ge_sp wsp[4][4]){
 if(!sho_geo122_enabled||g_mv_src||g_vl.w_fmt||g_vl.morph_n!=1||n<96||n>256||
    stride<=0||stride>GEO120_STRIDE||!VT_POS(g_ge.vtype)||VT_INDEX(g_ge.vtype)>2||
    g_prof_on>0||sho_model_cpu_retry)return 0;
 const uint64_t at=psp_os_mono_ns();unsigned lo=UINT_MAX,hi=0,ix[256];
 const unsigned isz=VT_INDEX(g_ge.vtype);const uint8_t *ip=NULL;
 if(isz){
  const uint64_t ia=(uint64_t)(g_ge.iaddr&PSP_ADDR_MASK)+(uint64_t)first*isz;
  const unsigned bytes=n*isz;
  if(ia<PSP_RAM_BASE||ia>=PSP_RAM_BASE+PSP_RAM_SIZE||bytes>PSP_RAM_BASE+PSP_RAM_SIZE-ia)return 0;
  ip=psp_mem_read_ptr((uint32_t)ia,bytes);if(!ip)return 0;
 }
 for(unsigned i=0;i<n;i++){
  ix[i]=!isz?first+i:isz==1?ip[i]:(unsigned)ip[2*i]|((unsigned)ip[2*i+1]<<8);
  if(ix[i]<lo)lo=ix[i];if(ix[i]>hi)hi=ix[i];
 }
 const uint64_t va=(uint64_t)(g_ge.vaddr&PSP_ADDR_MASK)+(uint64_t)lo*(unsigned)stride;
 const uint64_t bytes=((uint64_t)hi-lo+1)*(unsigned)stride;
 if(va<PSP_RAM_BASE||va>=PSP_RAM_BASE+PSP_RAM_SIZE||bytes>PSP_RAM_BASE+PSP_RAM_SIZE-va)return 0;
 const uint8_t *src=psp_mem_read_ptr((uint32_t)va,(unsigned)bytes);if(!src)return 0;
 if(!geo120_started)geo120_started=geo120_start();if(geo120_started<0)return 0;
 if(!isz)memcpy(geo122_raw,src,n*(unsigned)stride);
 else for(unsigned i=0;i<n;i++)memcpy(geo122_raw+i*(unsigned)stride,src+(ix[i]-lo)*(unsigned)stride,(unsigned)stride);
 geo122_owned=(geo122_state){.vt=g_ge.vtype,.stride=(unsigned)stride,.po=po,.to=to,
  .fog=g_tl.fog_enable,.clip_fast=sho_clip66_enabled,.su=ge_sp_of(g_ge.tex_scale_u),.sv=ge_sp_of(g_ge.tex_scale_v),
  .ou=ge_sp_of(g_ge.tex_offset_u),.ov=ge_sp_of(g_ge.tex_offset_v),.tw=g_ge.tex_w,.th=g_ge.tex_h,
  .vp_set=g_tl.vp_set,.vp_xs=g_tl.vp_xs,.vp_xc=g_tl.vp_xc,.vp_ys=g_tl.vp_ys,.vp_yc=g_tl.vp_yc,
  .vp_zs=g_tl.vp_zs,.vp_zc=g_tl.vp_zc,.off_x=g_tl.off_x,.off_y=g_tl.off_y};
 memcpy(geo122_owned.world,g_tl.world,sizeof geo122_owned.world);
 memcpy(geo122_owned.view,g_tl.view,sizeof geo122_owned.view);memcpy(geo122_owned.wsp,wsp,sizeof geo122_owned.wsp);
#if defined(__vita__)
 SceUID self=sceKernelGetThreadId();int old=sceKernelGetThreadCpuAffinityMask(self);
 if(old<0)return 0;if(sceKernelChangeThreadCpuAffinityMask(self,SCE_KERNEL_CPU_MASK_USER_0)<0)return 0;
#endif
 const unsigned cuts[4]={0,n/3,2*n/3,n};geo122_task=1;
 for(unsigned i=0;i<2;i++){geo120_jobs[i].first=cuts[i+1];geo120_jobs[i].end=cuts[i+2];}
 const uint64_t dispatch=psp_os_mono_ns();
 for(unsigned i=0;i<2;i++)geo120_post(&geo120_jobs[i].go);
 unsigned core=geo120_core();uint64_t c0=psp_os_mono_ns();geo122_kernel(0,cuts[1]);
 uint64_t caller=psp_os_mono_ns()-c0;core|=geo120_core();const uint64_t wait=psp_os_mono_ns();
 for(unsigned i=0;i<2;i++)geo120_wait(&geo120_jobs[i].done);
 const uint64_t end=psp_os_mono_ns();
#if defined(__vita__)
 geo120_check(sceKernelChangeThreadCpuAffinityMask(self,old),"restore_cpu122_affinity");
#endif
 geo122_task=0;geo122_stats.calls++;geo122_stats.vertices+=n;
 geo122_stats.prepare_ns+=dispatch-at;geo122_stats.caller_ns+=caller;geo122_stats.join_ns+=end-wait;
 geo122_stats.total_ns+=psp_os_mono_ns()-at;geo122_stats.core_masks[0]|=core;
 geo122_stats.lane_ns[0]+=caller;geo122_stats.lane_vertices[0]+=cuts[1];
 for(unsigned i=0;i<2;i++){geo122_stats.core_masks[i+1]|=geo120_jobs[i].cores;
  geo122_stats.lane_ns[i+1]+=geo120_jobs[i].ns;geo122_stats.lane_vertices[i+1]+=cuts[i+2]-cuts[i+1];}
 return 1;
}

/* Match ge_clip_sp's logical counters and sampled disable check on caller.
 * If an earlier check disabled fast arithmetic, recalculate later outputs
 * on caller, including their screen coordinates, without trusting workers. */
static void geo122_accept(geo122_result *r,const ge_sp wsp[4][4]){
 int changed=0;
 if(sho_clip66_enabled&&r->fast){
  sho_clip66_fast++;
  if((sho_clip66_fast&1023u)==0){float reference[4];sho_ge_clip_reference66(wsp,r->model,reference);sho_clip66_checks++;
   if(memcmp(reference,r->clip,sizeof reference)){sho_clip66_errors++;sho_clip66_enabled=0;memcpy(r->clip,reference,sizeof reference);changed=1;}}
 }else{sho_clip66_fallback++;sho_ge_clip_reference66(wsp,r->model,r->clip);changed=1;}
 if(changed){r->sx=r->sy=r->sz=0;r->x=r->y=0;
  if(r->clip[3]>1e-6f)clip_to_screen(r->clip,&r->sx,&r->sy,&r->sz,&r->x,&r->y);}
}
void sho_ge_geo122_report(unsigned long long frame){
 fprintf(stderr,"PERF GEO122 frame=%llu calls=%llu vertices=%llu prepare_ms=%.3f caller_ms=%.3f join_residual_ms=%.3f total_ms=%.3f lane_vertices=%llu/%llu/%llu lane_ms=%.3f/%.3f/%.3f core_masks=%llx/%llx/%llx owned_inputs=1 synchronous=1 raw_hash=0\n",
 frame,(unsigned long long)geo122_stats.calls,(unsigned long long)geo122_stats.vertices,
 geo122_stats.prepare_ns/1e6,geo122_stats.caller_ns/1e6,geo122_stats.join_ns/1e6,geo122_stats.total_ns/1e6,
 (unsigned long long)geo122_stats.lane_vertices[0],(unsigned long long)geo122_stats.lane_vertices[1],(unsigned long long)geo122_stats.lane_vertices[2],
 geo122_stats.lane_ns[0]/1e6,geo122_stats.lane_ns[1]/1e6,geo122_stats.lane_ns[2]/1e6,
 (unsigned long long)geo122_stats.core_masks[0],(unsigned long long)geo122_stats.core_masks[1],(unsigned long long)geo122_stats.core_masks[2]);
 memset(&geo122_stats,0,sizeof geo122_stats);
}
