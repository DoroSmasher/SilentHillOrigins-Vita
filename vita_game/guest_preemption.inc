/* Appended to the scheduler; its lock owns all ready-queue inspection.
 * A native completion requests service, never steals another host's CPU. */
#if defined(SHO_GUEST_PREEMPT) || defined(SHO_GUEST_PREEMPT_PROFILE)
unsigned psp_sched_probe_pending;
static PSP_THREAD_LOCAL unsigned guest_critical_depth;
unsigned guest_preempt_hold(void){unsigned previous=guest_critical_depth;guest_critical_depth++;return previous;}
void guest_preempt_release(unsigned *previous){guest_critical_depth=*previous;}
int guest_preempt_held(void){return guest_critical_depth!=0;}
#endif
#ifdef SHO_GUEST_PREEMPT
void psp_sched_probe_preempt(uint32_t pc){
 (void)pc;
 if(guest_critical_depth || !g_threading || !g_dispatch || psp_ktimer_in_handler() ||
    psp_interrupt_in_handler() || !psp_interrupt_enabled())return;
 psp_os_lock(&g_lock);
 const int me=g_running;
 int urgent=0;
 if(me>=0 && me==g_self && g_slot[me].state==PSP_SCHED_RUNNING){
  /* Strict priority here, regardless of the optional native fairness grant.
   * Querying the queue cannot itself consume or rotate a ready position. */
  int before=-1,best=-1;
  for(int i=0;i<g_slot_hi;i++)if(runnable(i)&&(before<0||ahead_of(i,before)))before=i;
  collect_external_locked();
  for(int i=0;i<g_slot_hi;i++)if(runnable(i)&&(best<0||ahead_of(i,best)))best=i;
  if(best>=0 && g_slot[best].priority<g_slot[me].priority){
   urgent=best!=before?PREEMPT_INTR:PREEMPT_THREAD;
   /* GUEST_PREEMPT_CLEAR_FAIR */
  }
  /* notify uses the same lock. A completion after this clear sets it again. */
  __atomic_store_n(&psp_sched_probe_pending,0,__ATOMIC_RELAXED);
 }
 psp_os_unlock(&g_lock);
 if(urgent){
#ifdef SHO_GUEST_PREEMPT_PROFILE
  guest_probe_switch(pc,(unsigned)urgent);
#endif
  yield_as(urgent);
 }
}
#endif
