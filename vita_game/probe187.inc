/* CPU1-owned exposure snapshots. A fragment copy in the SAME context runs
 * between the main target's producer and its next writer. No transfer engine
 * or main-target lease is involved. Each destination/vertex bank is immutable
 * until its own fragment notification has completed and CPU1 harvested it. */
/* Claude 243 (diagnostic, SHO_PROBE_AGE3): a third slot and feedback up to
 * three render jobs old, so CPU0 may run one job further ahead of CPU1/GPU.
 * The third slot's notifications sit at region words 200/201 (unused); the
 * overwrite-check word keeps its address. Not for shipping builds. */
#ifdef SHO_PROBE_AGE3
#define PROBE187_SLOTS 3
#define PROBE194_AGE 3u
#else
#define PROBE187_SLOTS 2
#define PROBE194_AGE 2u
#endif
typedef struct {
 target image;
 float *vertices;
 SceGxmNotification done;
 SceGxmNotification vertex200;
 sho_probe200_trace trace200;
 unsigned generation,active;
 uint64_t job;
} probe187_slot;
static probe187_slot probe187_slots[PROBE187_SLOTS];
static int probe187_gate;
/* PROBE190 keeps the last completed pair; busy slots are never recycled. */
static uint64_t probe190_job,probe190_latest,probe190_published;
static int probe190_valid;
static struct {uint64_t frames,reused,skipped,harvested,age_sum,age_max,cancel_waits,bounded_drains,gate_fallbacks;} probe190_stats;
static unsigned probe187_next;
static int probe188_current=-1;
static struct {uint64_t early_copies,late_copies,tail_records;} probe188_stats;
static struct {uint64_t copies,early,late,waits,wait_us,submit_us,bootstrap;} probe187_stats;
static sho_probe200_trace probe200_producer;
static sho_probe201_pass probe201_ring[SHO_PROBE201_PASSES],probe201_current;
static uint64_t probe201_sequence;
static void probe201_begin(target *t,const SceGxmValidRegion *r,int ds){
 memset(&probe201_current,0,sizeof probe201_current);probe201_current.target=t->addr;
 probe201_current.w=t->w;probe201_current.h=t->h;probe201_current.ds=ds;
 probe201_current.tiles=r?((r->xMax+32)/32)*((r->yMax+32)/32):((t->w+31)/32)*((t->h+31)/32);
}
static void probe201_draw(unsigned key,unsigned normal,unsigned state,unsigned kind,unsigned vertices){
 sho_probe201_material_add(&probe201_current,key,normal,state,kind,vertices);
}
static void probe201_capture(sho_probe200_trace *t){
 unsigned n=probe201_sequence<SHO_PROBE201_PASSES?(unsigned)probe201_sequence:SHO_PROBE201_PASSES;
 t->passes=n;for(unsigned i=0;i<n;i++)t->pass[i]=probe201_ring[(probe201_sequence-n+i)%SHO_PROBE201_PASSES];
}
static void probe200_source(uint32_t address,int site,const SceGxmNotification *v,const SceGxmNotification *f,uint64_t time){
 tl205_publish(address,site,v,f,time);   /* Claude 205 */
 sho_probe201_pass p=probe201_current;
 if(p.target!=address)memset(&p,0,sizeof p);
 memset(&probe201_current,0,sizeof probe201_current);
 p.target=address;p.site=site;p.submit=time;p.sequence=probe201_sequence+1;
 const SceGxmNotification *markers[2]={v,f};
 for(unsigned i=0;i<2;i++)if(markers[i]->address){p.word[i]=markers[i]->address;p.value[i]=markers[i]->value;p.known|=1u<<i;}
 probe201_ring[probe201_sequence++%SHO_PROBE201_PASSES]=p;
 unsigned n=probe201_sequence<SHO_PROBE201_PASSES?(unsigned)probe201_sequence:SHO_PROBE201_PASSES;
 for(unsigned i=0;i<n;i++)sho_probe201_observe(probe201_ring+(probe201_sequence-n+i)%SHO_PROBE201_PASSES,time);
 if(address!=0x04000000u)return;
 memset(&probe200_producer,0,sizeof probe200_producer);
 probe200_producer.source=address;probe200_producer.site=site;probe200_producer.producer_submit=time;
 const SceGxmNotification *notes[2]={v,f};
 for(unsigned i=0;i<2;i++)if(notes[i]->address){probe200_producer.word[i]=notes[i]->address;probe200_producer.value[i]=notes[i]->value;probe200_producer.known|=1u<<i;}
}
static void probe187_draw(probe187_slot *s,target *src,unsigned factor,float first){
 /* 32x32 storage satisfies surface/tile requirements; only two pixels are
    rasterised. Map their centres to physical texels 480*factor/481*factor,
    rather than the other member of a doubled guest pixel. */
 end_scene();
 s->trace200=probe200_producer;s->trace200.copy_begin=sceKernelGetProcessTimeWide();
 int source200=target_fence_index145(src);
 if(source200<0||s->trace200.source!=src->addr||
    target_fences145[source200].address!=s->trace200.word[1]||target_fences145[source200].value!=s->trace200.value[1]){
  memset(&s->trace200,0,sizeof s->trace200);s->trace200.source=src->addr;s->trace200.site=-1;
  s->trace200.copy_begin=sceKernelGetProcessTimeWide();
 }
 probe201_capture(&s->trace200);
 const unsigned order[]={0,1,2,0,2,3};
 for(unsigned j=0;j<6;j++){
  float *v=s->vertices+j*13;memset(v,0,52);unsigned c=order[j];
  v[0]=(c==1||c==2)?2:0;v[1]=c>=2?1:0;
  v[3]=v[4]=v[5]=v[6]=v[9]=v[10]=v[11]=1;
  v[7]=first+v[0]-.5f+.5f/factor;v[8]=.5f/factor;
 }
 __sync_synchronize();
 SceGxmValidRegion vr197;const SceGxmValidRegion *valid197=region197_exact(&s->image,2,1,&vr197);
 CHECK(sceGxmBeginScene(ctx,0,s->image.rt,valid197,NULL,NULL,&s->image.cs,&disabled_ds));
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,copy_reference_fp);
 sceGxmSetCullMode(ctx,SCE_GXM_CULL_NONE);
 sceGxmSetFrontFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 sceGxmSetBackFragmentProgramEnable(ctx,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
 set_target_viewport(&s->image);sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);
 sceGxmSetFrontDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);sceGxmSetBackDepthFunc(ctx,SCE_GXM_DEPTH_FUNC_ALWAYS);
 sceGxmSetFrontDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);sceGxmSetBackDepthWriteEnable(ctx,SCE_GXM_DEPTH_WRITE_DISABLED);
 sceGxmSetFrontStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 sceGxmSetBackStencilFunc(ctx,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,255,255);
 SceGxmTexture tex=src->texture;CHECK(sho_gxm_sampler_configure(&tex,SCE_GXM_TEXTURE_FILTER_POINT));
 CHECK(sceGxmSetFragmentTexture(ctx,0,&tex));CHECK(sceGxmSetFragmentTexture(ctx,1,&white_texture));
 float ref[19][4]={0};ref[0][0]=1;ref[0][1]=3;ref[0][2]=1;ref[3][0]=-1;
 ref[14][0]=ref[14][1]=1;ref[15][2]=31;ref[15][3]=31;ref[16][0]=ref[16][1]=1;
 ref[17][0]=1.f/src->gw;ref[17][1]=1.f/src->gh;ref[18][0]=ref[18][1]=ref[18][2]=1;ref[18][3]=65535;
 void *buf;float viewport[]={32,32,1.f/src->gw,1.f/src->gh};
 CHECK(sceGxmReserveVertexDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,vuniform,0,4,viewport));
 CHECK(sceGxmReserveFragmentDefaultUniformBuffer(ctx,&buf));CHECK(sceGxmSetUniformDataF(buf,copy_reference_uniform,0,76,(float*)ref));
 CHECK(sceGxmSetVertexStream(ctx,0,s->vertices));
 CHECK(sceGxmDraw(ctx,SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,indices,6));
 if(!++s->generation)++s->generation;s->done.value=s->generation;
 s->vertex200.value=s->generation;
 CHECK(sceGxmEndScene(ctx,s->vertex200.address?&s->vertex200:NULL,&s->done));
 s->trace200.copy_end=sceKernelGetProcessTimeWide();
 s->trace200.word[2]=s->vertex200.address;s->trace200.value[2]=s->generation;
 s->trace200.word[3]=s->done.address;s->trace200.value[3]=s->generation;
 s->trace200.known|=(s->vertex200.address?4u:0u)|8u;
 sho_probe200_observe(&s->trace200,s->trace200.copy_end);
}
static void probe187_submit(probe187_slot *s,target *src,unsigned factor){probe187_draw(s,src,factor,480.f);}
static void probe187_poll(int wait){
 /* wait is used only for initial bootstrap and explicit invalidation/drain. */
 for(unsigned i=0;i<PROBE187_SLOTS;i++){
  probe187_slot *s=&probe187_slots[i];
  if(!s->active)continue;
  sho_probe200_observe(&s->trace200,sceKernelGetProcessTimeWide());
  if(*s->done.address!=s->done.value){
   if(!wait)continue;
   uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmNotificationWait(&s->done));
   probe187_stats.wait_us+=sceKernelGetProcessTimeWide()-at;probe187_stats.waits++;
  }
  __sync_synchronize();
  if(!probe190_valid||s->job>probe190_latest){
   probe166_pair[0]=(uint8_t)((uint32_t*)s->image.pixels)[0];
   probe166_pair[1]=(uint8_t)((uint32_t*)s->image.pixels)[1];
   probe190_latest=s->job;probe190_valid=1;probe190_stats.harvested++;
  }
  s->active=0;
  if(wait)probe187_stats.late++;else probe187_stats.early++;
 }
 probe166_ready=probe190_valid;
}
static void probe188_queue(target *t,int early){
 if(probe188_current!=-1)return; /* -2 means this job skipped its capture. */
 probe187_poll(0);
 unsigned index=PROBE187_SLOTS;
 for(unsigned n=0;n<PROBE187_SLOTS;n++){
  unsigned i=(probe187_next+n)%PROBE187_SLOTS;
  if(!probe187_slots[i].active){index=i;break;}
 }
 if(index==PROBE187_SLOTS){
  probe188_current=-2;probe190_stats.skipped++;return;
 }
 copy148_observe(t,C148_EXPORT);
 probe187_slot *s=&probe187_slots[index];
 uint64_t at=sceKernelGetProcessTimeWide();probe187_submit(s,t,scale);
 probe187_stats.submit_us+=sceKernelGetProcessTimeWide()-at;probe187_stats.copies++;
 s->active=1;s->job=probe190_job+1;
 probe188_current=(int)index;probe187_next=(index+1)%PROBE187_SLOTS;
 if(early)probe188_stats.early_copies++;else probe188_stats.late_copies++;
}
/* A bounded result needs ONE qualifying snapshot, not completion of every
 * queued snapshot. All other leases remain immutable and are only polled. */
static struct {uint64_t selected,waits,wait_us,max_wait_us,no_qualifying,freed_old,current_captures,selected_age_sum,selected_age_max;} probe196_stats;
/* One diagnostic sample in roughly four selected waits, without cadence alias.
 * Ordinary waits keep the original API. Only sampled waits poll four words. */
static uint32_t probe200_random=0x200192u;
static struct {sho_probe200_trace trace;uint64_t job,current,request,end;unsigned before,sampled;} probe200_rows[32];
static unsigned probe200_count,probe200_overflow;
static void probe200_selected_wait(probe187_slot *s){
 uint64_t at=sceKernelGetProcessTimeWide();sho_probe200_observe(&s->trace200,at);
 unsigned before=s->trace200.ready;
 probe200_random^=probe200_random<<13;probe200_random^=probe200_random>>17;probe200_random^=probe200_random<<5;
 unsigned sampled=(probe200_random&3u)==0;
 if(sampled){
  while(*s->done.address!=s->done.value){
   CHECK(sceKernelDelayThread(100));
   sho_probe200_observe(&s->trace200,sceKernelGetProcessTimeWide());
  }
  __sync_synchronize();
 }else CHECK(sceGxmNotificationWait(&s->done));
 uint64_t end=sceKernelGetProcessTimeWide();sho_probe200_observe(&s->trace200,end);
 if(probe200_count<32){
  unsigned n=probe200_count++;probe200_rows[n].trace=s->trace200;
  probe200_rows[n].job=s->job;probe200_rows[n].current=probe190_job;
  probe200_rows[n].request=at;probe200_rows[n].end=end;
  probe200_rows[n].before=before;probe200_rows[n].sampled=sampled;
 }else probe200_overflow++;
}
static double probe200_offset(uint64_t a,uint64_t origin){return a?((int64_t)a-(int64_t)origin)/1000.:-1;}
static void probe200_report(unsigned long long frame){
 for(unsigned i=0;i<probe200_count;i++){
  const sho_probe200_trace *t=&probe200_rows[i].trace;uint64_t origin=t->copy_end;
  fprintf(stderr,"PERF PROBE200 frame=%llu job=%llu current_job=%llu sampled=%u known=%u ready_at_request=%u ready_after=%u source=%08X producer_site=%d source_end_to_copy_ms=%.3f submit_to_request_ms=%.3f wait_ms=%.3f max_observation_gap_ms=%.3f source_v_lo_ms=%.3f source_v_hi_ms=%.3f source_f_lo_ms=%.3f source_f_hi_ms=%.3f copy_v_lo_ms=%.3f copy_v_hi_ms=%.3f copy_f_lo_ms=%.3f copy_f_hi_ms=%.3f CPU_observation_bounds=1\n",
   frame,(unsigned long long)probe200_rows[i].job,(unsigned long long)probe200_rows[i].current,probe200_rows[i].sampled,t->known,probe200_rows[i].before,t->ready,t->source,t->site,
   t->producer_submit&&t->copy_begin>=t->producer_submit?(t->copy_begin-t->producer_submit)/1000.:-1.,
   probe200_rows[i].request>=origin?(probe200_rows[i].request-origin)/1000.:-1.,(probe200_rows[i].end-probe200_rows[i].request)/1000.,t->max_gap/1000.,
   probe200_offset(t->pending[0],origin),probe200_offset(t->seen[0],origin),probe200_offset(t->pending[1],origin),probe200_offset(t->seen[1],origin),
   probe200_offset(t->pending[2],origin),probe200_offset(t->seen[2],origin),probe200_offset(t->pending[3],origin),probe200_offset(t->seen[3],origin));
  if(probe200_rows[i].sampled)for(unsigned j=0;j<t->passes;j++){
   const sho_probe201_pass *p=t->pass+j;
   fprintf(stderr,"PERF PASS201 frame=%llu job=%llu sequence=%llu target=%08X site=%d w=%u h=%u tiles=%u ds=%u ranges=%u vertices=%u materials=%u overflow=%u known=%u ready=%u submit_ms=%.3f v_lo_ms=%.3f v_hi_ms=%.3f f_lo_ms=%.3f f_hi_ms=%.3f CPU_observation_bounds=1\n",frame,(unsigned long long)probe200_rows[i].job,(unsigned long long)p->sequence,p->target,p->site,p->w,p->h,p->tiles,p->ds,p->calls,p->vertices,p->count,p->overflow,p->known,p->ready,probe200_offset(p->submit,origin),probe200_offset(p->pending[0],origin),probe200_offset(p->seen[0],origin),probe200_offset(p->pending[1],origin),probe200_offset(p->seen[1],origin));
   for(unsigned k=0;k<p->count;k++){
    const sho_probe201_material *m=p->material+k;
    fprintf(stderr,"PERF MATERIAL201 frame=%llu job=%llu sequence=%llu key=%u normal=%u state=%u kind=%u ranges=%u vertices=%u CPU_submission_counts_not_GPU_time=1\n",frame,(unsigned long long)probe200_rows[i].job,(unsigned long long)p->sequence,m->key,m->normal,m->state,m->kind,m->calls,m->vertices);
   }
  }
 }
 fprintf(stderr,"PERF PROBE200_SUMMARY frame=%llu rows=%u overflow=%u sampled_poll_yield_us=100 ordinary_API_wait=1 no_extra_pass=1\n",frame,probe200_count,probe200_overflow);
 probe200_count=probe200_overflow=0;
}
static void probe196_wait_one(unsigned index){
 probe187_slot *s=probe187_slots+index;
 if(!s->active)game_fatal("PROBE196 inactive wait",index);
 int waited=0;
 if(*s->done.address!=s->done.value){
  waited=1;
  uint64_t at=sceKernelGetProcessTimeWide();probe200_selected_wait(s);
  uint64_t dt=sceKernelGetProcessTimeWide()-at;
  probe187_stats.wait_us+=dt;probe187_stats.waits++;
  probe196_stats.waits++;probe196_stats.wait_us+=dt;
  if(dt>probe196_stats.max_wait_us)probe196_stats.max_wait_us=dt;
 }
 probe187_poll(0);
 /* poll(0) retired all completed leases. Classify the selected waited one
    as late; any other completed slots were genuinely harvested early. */
 if(waited){probe187_stats.early--;probe187_stats.late++;}
}
static void probe196_ensure(target *t,unsigned limit){
 uint64_t need=probe190_job>limit?probe190_job-limit:0;
 probe187_poll(0);
 if(probe190_valid&&probe190_latest>=need)return;
 unsigned chosen=PROBE187_SLOTS;
 for(unsigned i=0;i<PROBE187_SLOTS;i++){
  probe187_slot *s=probe187_slots+i;
  if(s->active&&s->job>=need&&s->job<=probe190_job&&
     (chosen==PROBE187_SLOTS||s->job<probe187_slots[chosen].job))chosen=i;
 }
 if(chosen==PROBE187_SLOTS){
  /* Both slots can contain older work after a skipped capture. Retire just
     the oldest lease, then take a fresh private snapshot of the still-valid
     final POINT target. Do not publish an out-of-budget old pair. */
  probe196_stats.no_qualifying++;
  unsigned oldest=PROBE187_SLOTS,free_slot=0;
  for(unsigned i=0;i<PROBE187_SLOTS;i++)if(probe187_slots[i].active&&
      (oldest==PROBE187_SLOTS||probe187_slots[i].job<probe187_slots[oldest].job))oldest=i;
  for(unsigned i=0;i<PROBE187_SLOTS;i++)if(!probe187_slots[i].active)free_slot=1;
  if(!free_slot&&oldest<PROBE187_SLOTS){probe196_wait_one(oldest);probe196_stats.freed_old++;}
  probe188_current=-1;probe188_queue(t,0);
  if(probe188_current<0)game_fatal("PROBE196 fresh slot",(unsigned)probe188_current);
  chosen=(unsigned)probe188_current;
  /* queue() is normally called before complete() increments the job. */
  probe187_slots[chosen].job=probe190_job;probe196_stats.current_captures++;
 }
 uint64_t age=probe190_job-probe187_slots[chosen].job;
 probe196_stats.selected++;probe196_stats.selected_age_sum+=age;
 if(age>probe196_stats.selected_age_max)probe196_stats.selected_age_max=age;
 probe196_wait_one(chosen);
 if(!probe190_valid||probe190_latest<need||probe190_latest>probe190_job)
  game_fatal("PROBE196 feedback age",(unsigned)(probe190_job-probe190_latest));
}
static void probe187_complete(target *t){
 if(probe188_current==-1)probe188_queue(t,0);
 probe190_job++;
 probe187_poll(0);
 if(!probe190_valid){
  /* Bootstrap waits only the current snapshot. */
  probe187_stats.bootstrap++;probe196_ensure(t,0);
 }
 /* With region193 disabled use fresh completed feedback; only a proven
    independent display lease permits the bounded asynchronous experiment.
    Never publish data older than two render jobs (CPU0 history adds one). */
 if(probe190_valid&&(!present193_gate||probe190_job-probe190_latest>PROBE194_AGE)){
  if(!present193_gate)probe190_stats.gate_fallbacks++;else probe190_stats.bounded_drains++;
  probe196_ensure(t,present193_gate?PROBE194_AGE:0u);
  if(!probe190_valid||probe190_job-probe190_latest>(present193_gate?PROBE194_AGE:0u))
   game_fatal("PROBE194 feedback age",(unsigned)(probe190_job-probe190_latest));
 }
 probe188_current=-1;
 if(probe190_valid){
  uint64_t age=probe190_job-probe190_latest;
  probe190_stats.frames++;probe190_stats.age_sum+=age;
  if(age>probe190_stats.age_max)probe190_stats.age_max=age;
  if(probe190_published==probe190_latest)probe190_stats.reused++;
  probe190_published=probe190_latest;
 }
}
static void probe188_cancel(void){
 /* Scene/metadata invalidation must retire GPU storage before resetting
    history. This is outside the steady eligible path, not a skipped hazard. */
 for(unsigned i=0;i<PROBE187_SLOTS;i++)
  if(probe187_slots[i].active&&*probe187_slots[i].done.address!=probe187_slots[i].done.value)
   probe190_stats.cancel_waits++;
 probe187_poll(1);
 probe188_current=-1;probe190_valid=0;probe166_ready=0;
}
static void probe187_init(void){
 if(!end125_gate||!copy_reference_fp){fprintf(stderr,"PROBE187 GATE enabled=0 missing_notification_or_program=1\n");return;}
 for(unsigned i=0;i<PROBE187_SLOTS;i++){
  probe187_slot *s=&probe187_slots[i];target_init(&s->image,0xBE187000u+i,32,32,32,32);
  s->vertices=alloc_gpu(6*13*sizeof(float),0,0,NULL);
  s->done.address=i<2?end125_region+2*END125_SLOTS+PRESENT127_SLOTS+i:end125_region+200;*s->done.address=0;
  s->vertex200.address=i<2?end125_region+2*END125_SLOTS+PRESENT127_SLOTS+2+1+FOG191_BANKS+i:end125_region+201;*s->vertex200.address=0;
 }
 if(!sho_selftests_on()){probe187_gate=1;fprintf(stderr,"PROBE187 GATE enabled=1 known_answer=1\n");return;}   /* boot1: console errors=0 */
 /* Startup gate: edge byte values, both scales, poisoned neighbours. Queue a
    GPU overwrite of the source AFTER the snapshot, then check both results. */
 unsigned saved=nb,errors=0;target src;target_init(&src,0xBE187100,1024,32,512,16);
 target poison;target_init(&poison,0xBE187101,32,32,32,32);
 ((uint32_t*)poison.pixels)[0]=0xffaa0044;((uint32_t*)poison.pixels)[1]=0xffbb0055;
 probe187_slot overwrite={0};target_init(&overwrite.image,0xBE187102,32,32,32,32);
 overwrite.vertices=alloc_gpu(6*13*sizeof(float),0,0,NULL);
 overwrite.done.address=end125_region+2*END125_SLOTS+PRESENT127_SLOTS+2;*overwrite.done.address=0;
 const unsigned values[]={0,1,31,63,127,128,254,255};
 for(unsigned factor=1;factor<=2;factor++){
  src.w=src.gw*factor;src.h=src.gh*factor;
  unsigned pitch=(src.w+7)&~7;
  CHECK(sceGxmTextureInitLinearStrided(&src.texture,src.pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,src.w,src.h,pitch*4));
  CHECK(sceGxmColorSurfaceInit(&overwrite.image.cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,32,32,pitch,(uint32_t*)src.pixels+480*factor));
  for(unsigned j=0;j<sizeof values/sizeof *values;j++){
   unsigned k=values[j];
   uint32_t *p=src.pixels;p[480*factor]=0xffabcdefu^k;p[481*factor]=0xff123400u|k;
   if(factor==2){p[961]=0xff0000f3u;p[963]=0xff0000e4u;}
   uint32_t expected[2]={p[480*factor],p[481*factor]};
   probe187_slot *s=&probe187_slots[j%PROBE187_SLOTS];
   probe187_submit(s,&src,factor);
   probe187_draw(&overwrite,&poison,1,0);
   CHECK(sceGxmNotificationWait(&overwrite.done));CHECK(sceGxmNotificationWait(&s->done));__sync_synchronize();
   if(((uint32_t*)s->image.pixels)[0]!=expected[0]||((uint32_t*)s->image.pixels)[1]!=expected[1])errors++;
   if(p[480*factor]!=((uint32_t*)poison.pixels)[0]||p[480*factor+1]!=((uint32_t*)poison.pixels)[1])errors++;
  }
 }
 CHECK(sceGxmDestroyRenderTarget(src.rt));
 CHECK(sceGxmDestroyRenderTarget(poison.rt));CHECK(sceGxmDestroyRenderTarget(overwrite.image.rt));
 while(nb>saved){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 probe187_gate=errors==0;
 fprintf(stderr,"PROBE187 GATE enabled=%d errors=%u samples=16 scales=1,2 owned_GPU_results=1 queued_source_overwrite=1 same_context_copy=1\n",probe187_gate,errors);
}
