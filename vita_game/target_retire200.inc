/* Claude 200: targets that must not be retired (renderer.c retire200_victim).
 * Included after present127.inc and fog191.inc, whose state it reads.
 * A protected target is still referenced by work that outlives the current
 * draw: the shadow map, the active scene target, the fog mask, a present
 * slot's source, a pending GPU copy (copy150, lazy148), queued alias resolves
 * and an open model batch. Everything else is complete after complete(),
 * which retire_target() runs before releasing memory. */
static int target_protected200(target *t){
 if(t->addr==SG_SHADOW||t==active_target||t==fog192_target)return 1;
 for(unsigned i=0;i<PRESENT127_SLOTS;i++)if(present127_slots[i].source==t)return 1;
 if(copy150.valid&&copy150.dst==t)return 1;
 if(lazy148.phase&&(lazy148.dst==t||lazy148.src==t))return 1;
 if(mixed.active&&mixed.t==t)return 1;
 for(unsigned i=0;i<alias171_njobs;i++)if(alias171_jobs[i].t==t||alias171_jobs[i].k==t)return 1;
 return 0;
}
void sho_retire200_report(uint64_t frame){
 fprintf(stderr,"PERF RETIRE200 frame=%llu retired=%llu freed_cdram=%llu freed_user=%llu none_eligible=%llu targets=%u min_age=%u margin=%u\n",
  (unsigned long long)frame,(unsigned long long)retire200_count,(unsigned long long)retire200_cdram,(unsigned long long)retire200_user,
  (unsigned long long)retire200_none,nt,RETIRE200_MIN_AGE,RETIRE200_MARGIN);
 unsigned rows=0;for(unsigned i=0;i<nt;i++)if(targets[i].addr!=SG_SHADOW)rows+=targets[i].gh;
 fprintf(stderr,"PERF EXTENT204 frame=%llu grows=%llu grown_rows=%llu reader_fallbacks=%llu live_rows=%u gpu_bytes=%u view_switches=%llu switch_export_ms=%.3f switch_retire_ms=%.3f switch_init_ms=%.3f parks=%llu unparks=%llu gpu_transfers=%llu transfer_rows=%llu transfer_ms=%.3f reject_gate=%u texel_size=%u pitch=%u dest_dirty=%u protected=%u rows=%u stale_row=%u other_owner=%u\n",
  (unsigned long long)frame,(unsigned long long)grow204_count,(unsigned long long)grow204_rows,(unsigned long long)want204_fallbacks,rows,gpu_bytes,
  (unsigned long long)view_switch_count,view_switch_export_us/1000.,view_switch_retire_us/1000.,view_switch_init_us/1000.,
  (unsigned long long)view_park_count,(unsigned long long)view_unpark_count,(unsigned long long)view_transfer_count,(unsigned long long)view_transfer_rows,view_transfer_us/1000.,view_transfer_reject[0],view_transfer_reject[1],view_transfer_reject[2],view_transfer_reject[3],view_transfer_reject[4],view_transfer_reject[5],view_transfer_reject[6],view_transfer_reject[7]);
}
