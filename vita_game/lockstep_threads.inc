/* Included in the actual desktop scheduler: stable guest-visible fields only.
 * No host handles, locks, padding, native stack pointers or timing counters. */
uint64_t lockstep_threads(FILE *dump){
 uint64_t hash=0;psp_os_lock(&g_lock);
 for(int i=0;i<g_slot_hi;i++)if(g_slot[i].used){
  sched_slot *s=&g_slot[i];
  uint32_t header[]={s->uid,(uint32_t)s->state,(uint32_t)s->priority,(uint32_t)s->suspended};
  const psp_cpu_state *cpu=i==g_running?&psp_cpu:&s->ctx;
  hash=lockstep_hash(header,sizeof header,hash);hash=lockstep_hash(cpu,sizeof *cpu,hash);
  if(dump){fwrite(header,sizeof header,1,dump);fwrite(cpu,sizeof *cpu,1,dump);}
 }
 psp_os_unlock(&g_lock);return hash;
}
