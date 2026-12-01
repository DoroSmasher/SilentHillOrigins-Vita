extern void sho_rw189_report(unsigned long long);
extern void sho_r2_report(unsigned long long);
static void f273_report(unsigned long long);
static struct {uint64_t batches,prims,vertices,worker_us;unsigned cores;} render161_stats;
static struct {uint64_t jobs,prims,vertices,exposure_reads,results,repeat_jobs;} render161_native_stats;
#include "probe_result162.h"
#include "probe_deferred166.h"
static sho_probe162 probe162;
static sho_probe165_history probe165_history;
static int probe255_on=1;static uint64_t probe255_hits;
static struct {uint64_t hits[2],fallbacks;} probe165_stats;
/* Claude 296: last valid exposure bytes. A history miss fell through to a
 * one-pixel READBACK164 GPU wait: device c293b 65-130 ms spikes at frames
 * 770/1113/1195/1238, each with PROBE165 fallback>0. The game only adapts
 * exposure from this byte, so an older frame's value (<=8 jobs) is served. */
#define PROBE296_AGE 8u
static struct {uint64_t ticket;unsigned valid;uint8_t bytes[2];} probe296_last;
static struct {uint64_t served,age_max,ineligible,chain,pending,nowriter,through;} probe296;
static struct {sho_probe166_sample sample;unsigned index;int valid;} probe166_pending;
static uint8_t probe166_pair[2];static int probe166_ready;
#include "gpu_timeline205.inc"   /* Claude 205 */
void sho_beam300_tick(unsigned long long);
#include "probe187.inc"
static struct {uint64_t polls,ready,misses,armed,bootstrap,us;} probe166_stats;
static struct {uint64_t early,late,busy,changed,metadata,lost,prewrite,sites[6];} probe167_stats;
static void probe167_poll(int late){
 uint64_t at=sceKernelGetProcessTimeWide();
 if(probe166_pending.valid){
  probe166_stats.polls++;unsigned i=probe166_pending.index;
  if(i>=nt||targets[i].addr!=0x04000000u||live_info[i].fmt!=3||live_info[i].stride!=512){
   probe167_stats.metadata++;probe166_pending.valid=0;
  }else{
   sho_target_fence145 *f=&target_fences145[i];
   const sho_probe166_sample *p=&probe166_pending.sample;
   if(p->pixels!=targets[i].pixels||p->word!=f->address||p->value!=f->value){
    probe167_stats.changed++;probe166_pending.valid=0;
   }else if(sho_probe166_try(p,targets[i].pixels,f->address,f->value,f->completed,probe166_pair)){
    probe166_ready=1;probe166_stats.ready++;probe166_pending.valid=0;
    if(late)probe167_stats.late++;else probe167_stats.early++;
   }else{probe167_stats.busy++;probe166_stats.misses++;}
  }
 }
 probe166_stats.us+=sceKernelGetProcessTimeWide()-at;
}
static void probe166_begin(void){
 if(probe187_gate){probe166_ready=0;probe187_poll(0);return;}
 probe166_ready=0;probe167_poll(0); /* Busy proof survives until actual overwrite. */
}
static void probe167_before_write(target *t,int site){
 if(probe187_gate)return; /* Owned copy survives every main-target overwrite. */
 if(!probe166_pending.valid||probe166_pending.index>=nt||t!=targets+probe166_pending.index)return;
 probe167_stats.prewrite++;if(site>0&&site<6)probe167_stats.sites[site]++;
 /* CPU0 legacy paths may run only after their existing owner join. They
    invalidate this lease, but must not sample CPU1's GPU state themselves. */
 if(render161_consumer)probe167_poll(1);
 if(probe166_pending.valid){probe167_stats.lost++;probe166_pending.valid=0;}
}
static void probe166_arm(target *t){
 unsigned i=target_index(t);sho_target_fence145 *f=&target_fences145[i];
 if(!end125_gate||!f->address||t->w<482u*scale)return;
 probe166_pending.sample=(sho_probe166_sample){t->pixels,f->address,f->value,scale,t->w};
 probe166_pending.index=i;probe166_pending.valid=1;probe166_stats.armed++;
}
static SceUID probe162_done=-1;
static struct {uint64_t reads,hits,misses,waits,wait_us,published,rejected;} probe162_stats;
static uint64_t probe_wait163;
static void probe162_wait(void){
 uint64_t at=sceKernelGetProcessTimeWide();probe162_stats.waits++;
 CHECK(sceKernelWaitSema(probe162_done,1,NULL));
 uint64_t waited=sceKernelGetProcessTimeWide()-at;probe162_stats.wait_us+=waited;probe_wait163+=waited;
}
static int probe162_read8(uint32_t address,uint8_t *value){
 if(render155_consumer)return 0;
 address=canonical(address);
#if SHO_NGX_DEBUG_FAST || SHO_NGX_CPU_BYPASS
 unsigned native_a,native_b;
 if(sho_prof_fn==0x088EBF08u&&(address==SHO_PROBE162_ADDRESS||address==SHO_PROBE162_ADDRESS+4)&&
    ngx_debug_exposure(&native_a,&native_b)){
  *value=(uint8_t)(address==SHO_PROBE162_ADDRESS?native_a:native_b);render161_native_stats.exposure_reads++;return 1;
 }
#endif
 uint64_t ticket=sho_prim161_front_result_ticket();
 if(sho_probe165_read(&probe165_history,ticket,address,sho_prof_fn,value)){
  probe165_stats.hits[(address-SHO_PROBE162_ADDRESS)/4]++;return 1;
 }
 /* 255: the exposure read (088EBF08) also comes while the front collects the
  * next records. With no publish since the snapshot, the history still holds
  * the last completed eligible job: the same <=2-frame latency as above. A
  * miss here was a READBACK164 GPU wait (~45 ms) once nothing else drained. */
 uint64_t collecting=probe255_on?sho_prim161_front_collecting_ticket():0;
 if(collecting&&sho_probe165_read(&probe165_history,collecting,address,sho_prof_fn,value)){
  probe255_hits++;probe165_stats.hits[(address-SHO_PROBE162_ADDRESS)/4]++;return 1;
 }
 if(probe296_last.valid&&ticket&&sho_prof_fn==0x088EBF08u&&(address==SHO_PROBE162_ADDRESS||address==SHO_PROBE162_ADDRESS+4)&&
    ticket>=probe296_last.ticket&&ticket-probe296_last.ticket<=PROBE296_AGE){
  const uint64_t age=ticket-probe296_last.ticket;if(age>probe296.age_max)probe296.age_max=age;probe296.served++;
  *value=probe296_last.bytes[(address-SHO_PROBE162_ADDRESS)/4];return 1;
 }
 if(address==SHO_PROBE162_ADDRESS||address==SHO_PROBE162_ADDRESS+4)probe296.through++;
 if(address==SHO_PROBE162_ADDRESS||address==SHO_PROBE162_ADDRESS+4)probe165_stats.fallbacks++;
 if(address!=SHO_PROBE162_ADDRESS||sho_prof_fn!=0x088EBF08u)return 0;
 probe162_stats.reads++;
 if(!sho_probe162_read(&probe162,ticket,value,probe162_wait)){probe162_stats.misses++;return 0;}
 probe162_stats.hits++;return 1;
}
static void probe188_at_writer(unsigned tail){
 if(!probe187_gate)return;
 for(unsigned i=0;i<nt;i++){
  target *t=targets+i;
  if(t->addr!=0x04000000u||live_info[i].fmt!=3||live_info[i].stride!=512||t->w<482u*scale)continue;
  /* probe187_submit closes the producer scene and submits pending packets
     before its copy scene. No CPU read or predecessor wait at this point. */
  probe188_queue(t,1);probe188_stats.tail_records+=tail;return;
 }
}
static uint64_t probe249_kept;
static void probe162_complete(int eligible){
 unsigned value=0,alt=0;int valid=0;
 if(eligible){
  /* Only CPU1 touches targets, dirty rectangles, notifications and GPU state.
     Publish a private pair from a ready predecessor; bootstrap exports current bytes. */
  target *t=NULL;
  for(unsigned i=0;i<nt;i++)if(targets[i].addr==0x04000000u){t=targets+i;break;}
  if(t&&t->addr==0x04000000u){
   target_info *info=&live_info[target_index(t)];
   if(info->fmt==3&&info->stride==512){
    end_scene();
    if(probe187_gate)probe187_complete(t);
    if(probe166_ready){value=probe166_pair[0];alt=probe166_pair[1];valid=1;}
    else{
     /* Bootstrap/missing proof keeps the exact current-result path. */
     probe166_stats.bootstrap++;access_memory(SHO_PROBE162_ADDRESS,5);
     const uint8_t *p=render161_vram_ptr(SHO_PROBE162_ADDRESS,5);
     if(p){value=p[0];alt=p[4];valid=1;}
    }
    if(!probe187_gate)probe166_arm(t);
   }
  }
 }
 if(!eligible||!valid){
  probe166_pending.valid=0;
  /* Claude 249: a job without the probe (no final PRESENT/POINT: with the
     flashlight on every frame adds one) neither advances nor invalidates the
     snapshot history, which holds private copies of earlier jobs. Cancelling
     here made each following frame bootstrap and wait ~65 ms for the GPU.
     Only an eligible job whose probe target metadata no longer matches
     resets it. */
  if(probe187_gate&&eligible)probe188_cancel();
  else if(probe187_gate)probe249_kept++;
 }
 if(valid)probe162_stats.published++;else probe162_stats.rejected++;
 sho_probe165_complete_pair(&probe162,valid,value,alt);
 CHECK(sceKernelSignalSema(probe162_done,1));
}
/* Compact statistics are read/reset only after the previous job joined.
   They never force a report-only fence and count every displayed interval. */
static struct {uint64_t frames,sum_us,min_us,max_us,bins[5],jobs,prims,vertices,worker_us,probe_us,probe_wait_us,joins_us,prim_ns,vertex_ns,backend_us,texture_us,alias_passes,alias_us,texture_decodes;} cadence163;
static void cadence163_frame(uint64_t us){
 cadence163.frames++;cadence163.sum_us+=us;
 if(!cadence163.min_us||us<cadence163.min_us)cadence163.min_us=us;
 if(us>cadence163.max_us)cadence163.max_us=us;
 cadence163.bins[us<150000?0:us<175000?1:us<200000?2:us<250000?3:4]++;
}
static void cadence163_report(void){
 static uint64_t last;
 uint64_t now=sceKernelGetProcessTimeWide();
 if(!cadence163.frames){memset(&gpu168,0,sizeof gpu168);memset(&submit123,0,sizeof submit123);memset(&finish144,0,sizeof finish144);memset(end124,0,sizeof end124);end124_count=0;present127_acquire_us=present127_writer_us=present127_barrier_us=0;present127_writer_waits=present127_barriers=present127_copy_calls=0;memset(&cadence163,0,sizeof cadence163);probe_wait163=render163_join_us=0;memset(&readback164,0,sizeof readback164);writer164_tracked=writer164_untracked=0;last=now;return;}
 if(!last){last=now;return;}
 if(now-last<1000000||!cadence163.frames)return;
 /* Called by publisher AFTER its existing lifetime join, before new work. */
 token_host_report((unsigned long long)frame_count);
 cadence163.probe_wait_us=probe_wait163;probe_wait163=0;
 cadence163.joins_us=render163_join_us;render163_join_us=0;
 frame_path_report(stderr,frame_count);shared_report(frame_count);tl205_report(frame_count);sho_beam300_tick(frame_count);nout06_report(frame_count);index16_report(frame_count);   /* existing owner joined: include native counters in async reports */
 fps=cadence163.frames*1000000./cadence163.sum_us;
 fprintf(stderr,"PERF CADENCE163 frame=%llu frames=%llu elapsed_us=%llu min_us=%llu max_us=%llu lt150=%llu b150_175=%llu b175_200=%llu b200_250=%llu ge250=%llu jobs=%llu prims=%llu vertices=%llu worker_ms=%.3f probe_export_ms=%.3f probe_wait_ms=%.3f join_ms=%.3f prim_ms=%.3f vertex_ms=%.3f backend_ms=%.3f texture_ms=%.3f alias_passes=%llu alias_ms=%.3f texture_decodes=%llu report_forced_join=0 all_async_intervals=1 nested_wall=1\n",
  (unsigned long long)frame_count,(unsigned long long)cadence163.frames,(unsigned long long)cadence163.sum_us,
  (unsigned long long)cadence163.min_us,(unsigned long long)cadence163.max_us,
  (unsigned long long)cadence163.bins[0],(unsigned long long)cadence163.bins[1],(unsigned long long)cadence163.bins[2],(unsigned long long)cadence163.bins[3],(unsigned long long)cadence163.bins[4],
  (unsigned long long)cadence163.jobs,(unsigned long long)cadence163.prims,(unsigned long long)cadence163.vertices,cadence163.worker_us/1000.,cadence163.probe_us/1000.,cadence163.probe_wait_us/1000.,cadence163.joins_us/1000.,cadence163.prim_ns/1000000.,cadence163.vertex_ns/1000000.,cadence163.backend_us/1000.,cadence163.texture_us/1000.,(unsigned long long)cadence163.alias_passes,cadence163.alias_us/1000.,(unsigned long long)cadence163.texture_decodes);
 fprintf(stderr,"PERF READBACK164 frame=%llu calls=%llu flush_ms=%.3f scoped_wait_ms=%.3f fallback_ms=%.3f copy_ms=%.3f rows=%llu pixels=%llu already_ready=%llu pending=%llu unknown=%llu direct_writers_tracked=%llu direct_writers_untracked=%llu extra_report_join=0 cpu_read_only=1 nested_wall=1\n",
  (unsigned long long)frame_count,(unsigned long long)readback164.calls,readback164.flush_us/1000.,readback164.scoped_us/1000.,readback164.fallback_us/1000.,readback164.copy_us/1000.,
  (unsigned long long)readback164.rows,(unsigned long long)readback164.pixels,(unsigned long long)readback164.ready,(unsigned long long)readback164.pending,(unsigned long long)readback164.unknown,
  (unsigned long long)writer164_tracked,(unsigned long long)writer164_untracked);
 memset(&readback164,0,sizeof readback164);writer164_tracked=writer164_untracked=0;
 fprintf(stderr,"PERF PROBE165 frame=%llu previous480=%llu previous481=%llu fallback=%llu collecting255=%llu previous_completed_job=1 current_result_dependency_elided=1 semantic_latency_frames_max=2\n",
  (unsigned long long)frame_count,(unsigned long long)probe165_stats.hits[0],(unsigned long long)probe165_stats.hits[1],(unsigned long long)probe165_stats.fallbacks,(unsigned long long)probe255_hits);probe255_hits=0;
 memset(&probe165_stats,0,sizeof probe165_stats);
 fprintf(stderr,"PERF PROBE296 frame=%llu served_last_valid=%llu age_max=%llu through_to_readback=%llu invalid_ineligible=%llu invalid_chain=%llu invalid_pending=%llu invalid_no_writer=%llu age_limit=%u\n",
  (unsigned long long)frame_count,(unsigned long long)probe296.served,(unsigned long long)probe296.age_max,(unsigned long long)probe296.through,
  (unsigned long long)probe296.ineligible,(unsigned long long)probe296.chain,(unsigned long long)probe296.pending,(unsigned long long)probe296.nowriter,PROBE296_AGE);
 memset(&probe296,0,sizeof probe296);
 fprintf(stderr,"PERF PROBE166 frame=%llu polls=%llu ready=%llu missed=%llu armed=%llu bootstrap=%llu sample_ms=%.3f no_poll_wait=1 GPU_storage_not_reused_before_sample=1 semantic_latency_frames_max=2\n",
  (unsigned long long)frame_count,(unsigned long long)probe166_stats.polls,(unsigned long long)probe166_stats.ready,(unsigned long long)probe166_stats.misses,(unsigned long long)probe166_stats.armed,(unsigned long long)probe166_stats.bootstrap,probe166_stats.us/1000.);
 memset(&probe166_stats,0,sizeof probe166_stats);
 fprintf(stderr,"PERF PROBE187 frame=%llu copies=%llu early=%llu late=%llu waits=%llu wait_ms=%.3f submit_ms=%.3f bootstrap=%llu owned_GPU_result=1 main_target_lease=0 latency_jobs_max=2\n",
  (unsigned long long)frame_count,(unsigned long long)probe187_stats.copies,(unsigned long long)probe187_stats.early,(unsigned long long)probe187_stats.late,(unsigned long long)probe187_stats.waits,probe187_stats.wait_us/1000.,probe187_stats.submit_us/1000.,(unsigned long long)probe187_stats.bootstrap);
 fprintf(stderr,"PERF PROBE194 frame=%llu frames=%llu reused=%llu skipped=%llu harvested=%llu age_jobs_sum=%llu age_jobs_max=%llu bounded_drains=%llu gate_fallbacks=%llu region193_enabled=%u age_limit_jobs=2 CPU0_history_extra_job=1 cancel_waits=%llu\n",
  (unsigned long long)frame_count,(unsigned long long)probe190_stats.frames,(unsigned long long)probe190_stats.reused,(unsigned long long)probe190_stats.skipped,(unsigned long long)probe190_stats.harvested,(unsigned long long)probe190_stats.age_sum,(unsigned long long)probe190_stats.age_max,(unsigned long long)probe190_stats.bounded_drains,(unsigned long long)probe190_stats.gate_fallbacks,present193_gate,(unsigned long long)probe190_stats.cancel_waits);
 fprintf(stderr,"PERF PROBE196 frame=%llu selected=%llu waits=%llu wait_ms=%.3f max_wait_ms=%.3f no_qualifying=%llu freed_old=%llu fresh_captures=%llu selected_age_sum=%llu selected_age_max=%llu wait_all_only_on_cancel=1 age_limit_jobs=2\n",(unsigned long long)frame_count,(unsigned long long)probe196_stats.selected,(unsigned long long)probe196_stats.waits,probe196_stats.wait_us/1000.,probe196_stats.max_wait_us/1000.,(unsigned long long)probe196_stats.no_qualifying,(unsigned long long)probe196_stats.freed_old,(unsigned long long)probe196_stats.current_captures,(unsigned long long)probe196_stats.selected_age_sum,(unsigned long long)probe196_stats.selected_age_max);
 probe200_report(frame_count);
 fprintf(stderr,"PERF DIAGNOSTIC202 frame=%llu ranges=%llu vertices=%llu target=0404C000 normal=2 state=4851A diagnostic_flat_fragment=0 alpha_coverage_preserved=1 flat_RGB_only=0 normal_RGB_fog_restored=1 geometry_retained=1\n",(unsigned long long)frame_count,(unsigned long long)diagnostic202_ranges,(unsigned long long)diagnostic202_vertices);
 diagnostic202_ranges=diagnostic202_vertices=0;
 fprintf(stderr,"PERF ALPHA203 frame=%llu float_ranges=%llu fallback_ranges=%llu overflow=%llu mask255_float_compare=1 coverage_preserved=1 greater128_no_floor=1\n",(unsigned long long)frame_count,(unsigned long long)alpha203_float,(unsigned long long)alpha203_fallback,(unsigned long long)alpha203_overflow);
 for(unsigned i=0;i<alpha203_count;i++)fprintf(stderr,"PERF ALPHA203_STATE frame=%llu func=%d ref=%d mask=%d ranges=%llu vertices=%llu\n",(unsigned long long)frame_count,alpha203_census[i].func,alpha203_census[i].ref,alpha203_census[i].mask,(unsigned long long)alpha203_census[i].ranges,(unsigned long long)alpha203_census[i].vertices);
 memset(alpha203_census,0,sizeof alpha203_census);alpha203_count=0;alpha203_float=alpha203_fallback=alpha203_overflow=0;

 memset(&probe196_stats,0,sizeof probe196_stats);
 memset(&probe190_stats,0,sizeof probe190_stats);
 memset(&probe187_stats,0,sizeof probe187_stats);
 fprintf(stderr,"PERF PROBE188 frame=%llu early_copies=%llu late_copies=%llu tail_records=%llu snapshot_at_final_POINT=1 bounded_ready_at_PRESENT=1 CPU1_age_limit_jobs=2 CPU0_history_extra_job=1\n",
  (unsigned long long)frame_count,(unsigned long long)probe188_stats.early_copies,(unsigned long long)probe188_stats.late_copies,(unsigned long long)probe188_stats.tail_records);
 memset(&probe188_stats,0,sizeof probe188_stats);
 fprintf(stderr,"PERF PROBE167 frame=%llu early_ready=%llu late_ready=%llu pending_checks=%llu writer_changed=%llu metadata_changed=%llu overwrite_lost=%llu prewrite=%llu scene=%llu CPU_import=%llu copy=%llu lazy_copy=%llu retire=%llu retry_before_actual_write=1 no_added_wait=1\n",
  (unsigned long long)frame_count,(unsigned long long)probe167_stats.early,(unsigned long long)probe167_stats.late,(unsigned long long)probe167_stats.busy,(unsigned long long)probe167_stats.changed,(unsigned long long)probe167_stats.metadata,(unsigned long long)probe167_stats.lost,(unsigned long long)probe167_stats.prewrite,
  (unsigned long long)probe167_stats.sites[1],(unsigned long long)probe167_stats.sites[2],(unsigned long long)probe167_stats.sites[3],(unsigned long long)probe167_stats.sites[4],(unsigned long long)probe167_stats.sites[5]);
 memset(&probe167_stats,0,sizeof probe167_stats);
 extern void sho_prim161_executor_report(unsigned long long);
 sho_prim161_executor_report(frame_count);
 gpu168_report(frame_count);
 present127_report(frame_count);
  for(unsigned i=0;i<end124_count;i++){
   end124_entry *e=&end124[i];if(!e->calls)continue;
   fprintf(stderr,"PERF END124 frame=%llu target=%08X site=%d ds=%d calls=%llu api_ms=%.3f max_call_ms=%.3f samples=%llu sample_api_ms=%.3f run_clocks_raw=%llu preemptions=%llu releases=%llu migrations=%llu info_fail=%llu info_ms=%.3f sample_period=16 raw_units=1 overflow=%llu\n",
    (unsigned long long)frame_count,e->target,e->site,e->ds,(unsigned long long)e->calls,e->us/1000.,e->max_us/1000.,
    (unsigned long long)e->samples,e->sample_us/1000.,(unsigned long long)e->raw_clocks,(unsigned long long)e->preempt,
    (unsigned long long)e->releases,(unsigned long long)e->migrations,(unsigned long long)e->info_fail,e->info_us/1000.,(unsigned long long)end124_overflow);
   fprintf(stderr,"PERF QUEUE125 frame=%llu target=%08X site=%d ds=%d gate=%u calls=%llu prior_busy=%llu prior_clear=%llu busy_api_ms=%.3f clear_api_ms=%.3f before_vertex_pending_sum=%llu before_fragment_pending_sum=%llu after_vertex_pending_sum=%llu after_fragment_pending_sum=%llu current_vertex_done=%llu current_fragment_done=%llu probe_ms=%.3f missed=%llu after_includes_current=1 tracked_live_only=1 nonblocking=1\n",
    (unsigned long long)frame_count,e->target,e->site,e->ds,end125_gate,(unsigned long long)e->calls,
    (unsigned long long)e->prior_busy,(unsigned long long)e->prior_clear,e->busy_us/1000.,e->clear_us/1000.,
    (unsigned long long)e->before_v,(unsigned long long)e->before_f,(unsigned long long)e->after_v,(unsigned long long)e->after_f,
    (unsigned long long)e->current_v,(unsigned long long)e->current_f,e->probe_us/1000.,(unsigned long long)end125_missed);
   *e=(end124_entry){.target=e->target,.site=e->site,.ds=e->ds,.sequence=e->sequence};
  }
  end124_overflow=0;
  fprintf(stderr,"PERF SUBMIT123 frame=%llu calls=%llu empty=%llu nested=%llu outer_ms=%.3f mixed_ms=%.3f batch_ms=%.3f packets_ms=%.3f final_end_ms=%.3f overhead_ms=%.3f begin_calls=%llu begin_inclusive_ms=%.3f ds_end_calls=%llu ds_end_inclusive_ms=%.3f final_end_calls=%llu stages_partition_outer=1 api_totals_overlap_stages=1\n",
   (unsigned long long)frame_count,(unsigned long long)submit123.calls,(unsigned long long)submit123.empty,(unsigned long long)submit123.nested,
   submit123.total/1000.,submit123.mixed/1000.,submit123.batch/1000.,submit123.submitted_packets/1000.,submit123.end/1000.,submit123.overhead/1000.,
   (unsigned long long)submit123.begin_calls,submit123.begin_us/1000.,(unsigned long long)submit123.ds_end_calls,submit123.ds_end_us/1000.,(unsigned long long)submit123.final_end_calls);
  memset(&submit123,0,sizeof submit123);
 fprintf(stderr,"PERF FINISH168 frame=%llu calls=%llu transfer_barrier_ms=%.3f gxm_ms=%.3f gxm_max_ms=%.3f direct_calls=%llu direct_ms=%.3f direct_max_ms=%.3f nested_worker=1\n",
  (unsigned long long)frame_count,(unsigned long long)finish144.calls,finish144.barrier_us/1000.,finish144.gxm_us/1000.,finish144.gxm_max/1000.,
  (unsigned long long)finish144.direct_calls,finish144.direct_us/1000.,finish144.direct_max/1000.);
 memset(&finish144,0,sizeof finish144);
 fprintf(stderr,"PERF TEX244 frame=%llu enabled=%d scene_reclaimed_pages=%llu scene_retired=%llu epoch_only_retired=%llu pressure_total=%llu wait_kept_total=%llu done_scene=%u\n",
  (unsigned long long)frame_count,texture_scene244_on,(unsigned long long)texture_scene_pages244,(unsigned long long)texture_scene_retired244,
  (unsigned long long)texture_epoch_retired244,(unsigned long long)texture_pressure110,(unsigned long long)texture_wait_kept,end125_fragment_done244);
 texture_scene_pages244=texture_scene_retired244=texture_epoch_retired244=0;
 vl248_report(frame_count);
 fprintf(stderr,"PERF BEAM250 frame=%llu enabled=%d beam_packets=%llu beam_vertices=%llu runs=%llu declined_vertices=",(unsigned long long)frame_count,beam250_on,
  (unsigned long long)beam250_packets,(unsigned long long)beam250_vertices,(unsigned long long)beam250_runs);
 for(unsigned i=0;i<8;i++)fprintf(stderr,"%s%llu",i?"/":"",(unsigned long long)beam250_declined_vertices[i]);
 fprintf(stderr," fields=model/state/blend/stencil/depth/colour/program/diag202\n");
 beam250_packets=beam250_vertices=beam250_runs=0;memset(beam250_declined,0,sizeof beam250_declined);memset(beam250_declined_vertices,0,sizeof beam250_declined_vertices);
 fprintf(stderr,"PERF SKIP261 frame=%llu enabled=%d skipped=%llu\n",(unsigned long long)frame_count,skip261_on,(unsigned long long)skip261_count);skip261_count=0;
 fprintf(stderr,"PERF LAZY_DEPTH259 frame=%llu enabled=%d live=%llu saved_bytes=%llu materialized=%llu late_failures=%llu gpu_bytes=%u\n",(unsigned long long)frame_count,lazy_depth_on259,(unsigned long long)lazy_depth_live259,(unsigned long long)lazy_depth_saved259,(unsigned long long)lazy_depth_materialized259,(unsigned long long)lazy_depth_late_fail259,gpu_bytes);
 fprintf(stderr,"PERF LIGHT253 frame=%llu enabled=%d forward=%d active=%d phase=%d shadow=%u frames=%llu restarts=%llu viewport_rejects=%llu skipped=%llu transfers=%llu beam_draws=%llu front_skips=%llu gpu_clears=%llu cpu_clears=%llu cookie=%d cookie_frames=%llu cookie_skips=%llu cookie_beam_draws=%llu confirmed=%d unconfirmed_frames=%llu\n",
  (unsigned long long)frame_count,light_plan.enabled,light_plan.forward,light_plan.active,light_plan.phase,light_plan.shadow_size,(unsigned long long)light_plan.frames,
  (unsigned long long)light_plan.restarts,(unsigned long long)light_plan.viewport_rejects,(unsigned long long)light_plan.skipped,(unsigned long long)light_plan.transfers,(unsigned long long)light_plan.beam_draws,
  (unsigned long long)light254_front_skips,(unsigned long long)light254_gpu_clears,(unsigned long long)light254_cpu_clears,
  light_plan.cookie_on,(unsigned long long)light_plan.cookie_frames,(unsigned long long)light_plan.cookie_skips,(unsigned long long)light_plan.cookie_beam_draws,light_plan.confirmed,(unsigned long long)light_plan.unconfirmed_frames);
 fprintf(stderr,"PERF COPY179 frame=%llu calls=%llu reused=%llu room_drains=%llu ordered_game_destination=1 GPU_transfer_notification=1 restore_pass=0\n",
  (unsigned long long)frame_count,(unsigned long long)copy179_calls,(unsigned long long)copy179_reused,(unsigned long long)copy179_room_drains);
 copy179_calls=copy179_reused=copy179_room_drains=0;
 resident181_report(frame_count);resident182_report(frame_count);worker182_report(frame_count);sho_rw184_report(frame_count);sho_rw189_report(frame_count);sho_r2_report(frame_count);f273_report(frame_count);sho_ge_cpu2_report185(frame_count);sho_ge_front_report185(frame_count);sho_prim161_report220(frame_count);sho_prim161_store_report186(frame_count);
 {extern void sho_particle_report(uint64_t);sho_particle_report(frame_count);}
 {extern void sho_palette_report(unsigned long long);sho_palette_report(frame_count);}
 {extern void sho_sprite_report(unsigned long long);sho_sprite_report(frame_count);}
 {extern void sho_guest134_report(unsigned long long);sho_guest134_report(frame_count);}
 shared_depth_report(frame_count);stencil_bridge_report(frame_count);
 sho_retire200_report(frame_count);report_core_idle_share(frame_count);
 a169_report(frame_count);vis284_report(frame_count,frame_count);skip285_report(frame_count);grain286_report(frame_count);light287_report(frame_count);light293_report(frame_count);   /* Claude 284/285/287 (diagnostic), 286 */
#ifdef SHO_ALIAS282
 alias171_report(frame_count);finish_sites_report(frame_count);a282_report(frame_count);
#endif
 fprintf(stderr,"PERF ROW_PROOF frame=%llu own_carried=%llu own_stale=%llu disjoint_carried=%llu overlap_rejected=%llu byte_envelope_conservative=1 RAM_write_invalidates=1\n",
  (unsigned long long)frame_count,(unsigned long long)prepared98_carried,(unsigned long long)prepared98_rejected,
  (unsigned long long)row_proof_disjoint_carried,(unsigned long long)row_proof_alias_rejected);
 prepared98_carried=prepared98_rejected=row_proof_disjoint_carried=row_proof_alias_rejected=0;
 fog191_report(frame_count);region197_report(frame_count);path174_report(frame_count);   /* Claude 174 (diagnostic) */
 memset(&cadence163,0,sizeof cadence163);last=now;
}
static void render161_consume(void){
 uint64_t at=sceKernelGetProcessTimeWide();
 frame_path_begin(render161_batch.ticket,render155_job.published,at);
 extern void sho_ge_cpu2_snapshot(uint64_t[6]);
 uint64_t helper_before[6],helper_after[6];sho_ge_cpu2_snapshot(helper_before);
 uint64_t p163=ge_prim_ns,v163=ge_vertex_ns,b163=live_draw_us,t163=texture_us;
 uint64_t alias163=alias171_passes,alias_time163=alias171_us,decodes163=tex173_decode_total;
 render161_consumer=1;render161_serial=render161_stamp_first-1;
 probe166_begin(); /* Before any current-job target write or notification reuse. */
 render161_stamp_end=render161_stamp_first+SHO_PRIM161_STAMPS-1;
 int core=sceKernelGetCpuId();if(core>=0&&core<3)render161_stats.cores|=1u<<core;
 if(backend.begin_list)backend.begin_list();int closed=0;
 /* The result may be published only after its last writer was executed.
    Require a single final PRESENT; malformed/intermediate display banks fall back. */
 int has_present=render161_batch.count&&render161_batch.records[render161_batch.count-1].primitive==SHO_PRIM161_PRESENT;
 for(unsigned k=0;k+1<render161_batch.count;k++)if(render161_batch.records[k].primitive==SHO_PRIM161_PRESENT)has_present=0;
 int native_mode=has_present?ngx_debug_native_only_ready():0;
 int native_only=native_mode!=0;
 if(native_only)for(unsigned k=0;k<render161_batch.count;k++){
  unsigned p=render161_batch.records[k].primitive;
  if(p>6&&p!=SHO_PRIM161_FINISH&&p!=SHO_PRIM161_LIGHT&&p!=SHO_PRIM161_PRESENT){native_only=0;break;}
 }
 if(!native_only){region197_prepare(&render161_batch);fog191_prepare(&render161_batch);}
 else {render161_native_stats.jobs++;render161_native_stats.repeat_jobs+=native_mode==2;}
 int probe_index=has_present?sho_ge_probe162_index(render161_batch.records,render161_batch.count):-1;
 int probe_done=0;
 if(probe_index<0){probe162_complete(0);probe_done=1;}
 sho_prim161_view view={.bank=render161_batch.bank,.backend=&backend,
  .serial_now=render161_serial_now,.vram_ptr=render161_vram_ptr,
  .vram_generation=render161_vram_generation,.vram_mark=render161_vram_mark};
 for(unsigned i=0;i<render161_batch.count;i++){
  const sho_prim161_record *r=render161_batch.records+i;if(!native_only)region198_record(i);
  if(r->primitive==SHO_PRIM161_FINISH){frame_path_enter(FRAME_FINISH);backend.finish();continue;}
  if(r->primitive==SHO_PRIM161_LIGHT){light293_record(r->state,r->state_bytes);continue;}   /* Claude 293 */
  if(r->primitive==SHO_PRIM161_PRESENT){
   frame_path_enter(FRAME_FINISH);light293_present();
   if(r->state_bytes!=sizeof render161_present)game_fatal("PRIM161 present ABI",r->state_bytes);
   memcpy(&render161_present,r->state,sizeof render161_present);
   view.record=r;sho_prim161_view_bind(&view);render161_pc=render161_present.pc;
   if(backend.end_list)backend.end_list();
   closed=1;
   /* FINISH and all independent tail targets have now been submitted.
      Wait for the probe only after feeding that GPU work, before display. */
   if(!probe_done&&!native_only){frame_path_enter(FRAME_FEEDBACK);uint64_t probe_at=sceKernelGetProcessTimeWide();probe162_complete(1);cadence163.probe_us+=sceKernelGetProcessTimeWide()-probe_at;probe_done=1;}
   frame_path_enter(FRAME_PRESENT);render161_presenting=1;
   ngx_debug_repeat_job=native_only&&native_mode==2;
   /* A worker ticket is not a new image. With no native input, the already
      displayed completed image stays on screen without another copy/fence/
      VBlank. Check again here so a late publication is still processed.
      FINISH, ticket completion and exposure feedback below remain ordered. */
   if(!ngx_debug_repeat_job||ngx_debug_native_only_ready()!=2)
    game_present_body(render161_present.address,render161_present.stride,render161_present.format);
   ngx_debug_repeat_job=0;
   render161_presenting=0;frame_path_current.display_frame=frame_count;
   if(!probe_done&&native_only){
    /* NGX has completed its existing final GPU fence. Publish its owned
       exposure bytes, then signal the same result channel exactly once. */
    unsigned a=0,b=0;int valid=ngx_debug_exposure(&a,&b);
    sho_probe165_complete_pair(&probe162,valid,a,b);CHECK(sceKernelSignalSema(probe162_done,1));
    render161_native_stats.results+=valid;probe_done=1;
   }
   continue;
  }
  frame_path_enter(FRAME_GEOMETRY);
  if(native_only){render161_native_stats.prims++;render161_native_stats.vertices+=r->count;continue;}
  render161_pc=r->pc;view.record=r;
  uint64_t record_at=sceKernelGetProcessTimeWide();
  if(!fog191_record(i)&&!sho_prim161_execute(&view))game_fatal("PRIM161 state ABI",r->state_bytes);
  frame_path_record(r->primitive,r->count,r->pc,r->rw184,sceKernelGetProcessTimeWide()-record_at);
  /* Deferred backend batches may use the last draw's state during FINISH. */
  sho_prim161_view_bind(&view);
  if((int)i==probe_index)probe188_at_writer(render161_batch.count-i-1);
  /* No blocking readback at POINT: submit the rest of the job first. */
  render161_stats.prims++;render161_stats.vertices+=r->count;
  cadence163.prims++;cadence163.vertices+=r->count;
 }
 frame_path_enter(FRAME_TAIL);
 if(!probe_done)probe162_complete(0);
 if(!closed&&backend.end_list)backend.end_list();
 sho_prim161_view_bind(NULL);render161_consumer=0;
 sho_ge_cpu2_snapshot(helper_after);
 for(unsigned k=0;k<6;k++)frame_path_current.helper[k]=helper_after[k]-helper_before[k];
 uint64_t done=sceKernelGetProcessTimeWide();frame_path_end(done);
 frame_path_current.prim_ns=ge_prim_ns-p163;frame_path_current.vertex_ns=ge_vertex_ns-v163;
 frame_path_current.backend_us=live_draw_us-b163;frame_path_current.texture_us=texture_us-t163;
 for(unsigned i=0;i<render161_batch.count;i++)if(render161_batch.records[i].primitive<=6){frame_path_current.prims++;frame_path_current.vertices+=render161_batch.records[i].count;}
 uint64_t elapsed=done-at;
 render161_stats.batches++;render161_stats.worker_us+=elapsed;
 cadence163.jobs++;cadence163.worker_us+=elapsed;
 cadence163.prim_ns+=ge_prim_ns-p163;cadence163.vertex_ns+=ge_vertex_ns-v163;
 cadence163.backend_us+=live_draw_us-b163;cadence163.texture_us+=texture_us-t163;
 cadence163.alias_passes+=alias171_passes-alias163;cadence163.alias_us+=alias171_us-alias_time163;
 cadence163.texture_decodes+=tex173_decode_total-decodes163;
 if(native_only&&frame_count%10==0)fprintf(stderr,"PERF NGX_CPU_BYPASS frame=%llu jobs=%llu prims=%llu vertices=%llu exposure_reads=%llu results=%llu repeat_jobs=%llu guest_GU_retained=1 GE_front_capture_retained=1 owner_fences_retained=1\n",
  (unsigned long long)frame_count,(unsigned long long)render161_native_stats.jobs,
  (unsigned long long)render161_native_stats.prims,(unsigned long long)render161_native_stats.vertices,
  (unsigned long long)render161_native_stats.exposure_reads,(unsigned long long)render161_native_stats.results,
  (unsigned long long)render161_native_stats.repeat_jobs);
}
static void render161_publish(sho_prim161_batch batch,uint64_t stamp){
 render155_join();
 int eligible=batch.count&&batch.records[batch.count-1].primitive==SHO_PRIM161_PRESENT;
 for(unsigned i=0;i+1<batch.count;i++)if(batch.records[i].primitive==SHO_PRIM161_PRESENT)eligible=0;
 if(eligible)eligible=sho_ge_probe162_index(batch.records,batch.count)>=0;
 sho_probe165_snapshot(&probe165_history,&probe162,batch.ticket,eligible);
 if(probe165_history.valid){probe296_last.ticket=probe165_history.ticket;probe296_last.valid=1;probe296_last.bytes[0]=probe165_history.bytes[0];probe296_last.bytes[1]=probe165_history.bytes[1];}
 else if(!eligible)probe296.ineligible++;
 else if(!probe162.ticket||batch.ticket!=probe162.ticket+1)probe296.chain++;
 else if(!atomic_load_explicit(&probe162.ready,memory_order_acquire))probe296.pending++;
 else probe296.nowriter++;
 cadence163_report();render161_batch=batch;render161_stamp_first=stamp;
 /* The previous job has joined: discard its optional unread signal before
    reusing this one-slot channel. No producer can consume a previous byte. */
 (void)sceKernelPollSema(probe162_done,1);
 sho_probe162_begin(&probe162,batch.ticket);
 render155_job.task=render161_consume;
 render155_publish(__LINE__,0,3);
}
static void render161_wait(void){render155_join();}
static void render161_init(void){
 if(!render155_started)return;
 extern int sho_ge_cpu2_ready161(void);
 if(!sho_ge_cpu2_ready161())game_fatal("PRIM161 CPU2 helper",0);
 CHECK(sceKernelChangeThreadCpuAffinityMask(render155_thread,SCE_KERNEL_CPU_MASK_USER_1));
 if(!sho_prim161_front_init(&backend,render161_publish,render161_wait))game_fatal("PRIM161 front initialization",0);
 probe162_done=sceKernelCreateSema("sho_probe162",0,0,1,NULL);CHECK(probe162_done);
 sho_mem162_set_read8(probe162_read8);
 fprintf(stderr,"PRIM161 CONSUMER READY cpu=1 guest_cpu=0 helper_cpu=2 owned_RAM=1 VRAM_stamp_reservation=1 same_GXM_owner=1\n");
}
static void render161_report(uint64_t frame){
 sho_prim161_front_report(frame);
 extern void sho_prim161_executor_report(unsigned long long);
 sho_prim161_executor_report(frame);
 fprintf(stderr,"PERF PRIM161_WORKER frame=%llu batches=%llu prims=%llu vertices=%llu worker_ms=%.3f cores=%u inclusive_not_guest_WALL=1\n",
  (unsigned long long)frame,(unsigned long long)render161_stats.batches,(unsigned long long)render161_stats.prims,
  (unsigned long long)render161_stats.vertices,render161_stats.worker_us/1000.,render161_stats.cores);
 memset(&render161_stats,0,sizeof render161_stats);
 fprintf(stderr,"PERF PROBE249 frame=%llu history_kept_jobs=%llu\n",(unsigned long long)frame,(unsigned long long)probe249_kept);probe249_kept=0;
 fprintf(stderr,"PERF PROBE162 frame=%llu reads=%llu hits=%llu misses=%llu waits=%llu wait_ms=%.3f published=%llu rejected=%llu exact_current_ticket=1 independent_job_completion=1\n",
  (unsigned long long)frame,(unsigned long long)probe162_stats.reads,
  (unsigned long long)probe162_stats.hits,(unsigned long long)probe162_stats.misses,
  (unsigned long long)probe162_stats.waits,probe162_stats.wait_us/1000.,
  (unsigned long long)probe162_stats.published,(unsigned long long)probe162_stats.rejected);
 memset(&probe162_stats,0,sizeof probe162_stats);
}
