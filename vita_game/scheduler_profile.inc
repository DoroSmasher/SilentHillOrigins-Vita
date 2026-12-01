/* Vita-only diagnostics; snapshot under the existing scheduler lock and
   print after unlocking. READY waiting is not exclusive CPU execution. */
#include "game.h"
void game_scheduler_report(void) {
    struct observation {uint32_t uid,entry;int state,priority,running;
        uint64_t ready_age_ns,grants,grant_ns,max_ns,wake_late_us;} observations[32];
    unsigned n=0;
    psp_os_lock(&g_lock);
    uint64_t at=psp_os_mono_ns();
    uint64_t fair_threshold=sho_fair_max_ready_ns,fair_turns=sho_fair_turns,
        fair_wait=sho_fair_wait_max_ns;
    uint32_t fair_uid=sho_fair_last_uid;
    sho_fair_turns=sho_fair_wait_max_ns=0;
    for(int i=0;i<g_slot_hi&&n<32;i++)if(g_slot[i].used&&g_slot[i].state!=PSP_SCHED_DEAD) {
        observations[n++]=(struct observation){g_slot[i].uid,g_slot[i].entry,
            g_slot[i].state,g_slot[i].priority,i==g_running,
            g_slot[i].state==PSP_SCHED_READY&&sho_ready_ns[i]?at-sho_ready_ns[i]:0,
            sho_grant_count[i],sho_grant_ns[i],sho_grant_max_ns[i],sho_wake_late_us[i]};
        sho_grant_count[i]=sho_grant_ns[i]=sho_grant_max_ns[i]=0;
        sho_wake_late_us[i]=0;
    }
    psp_os_unlock(&g_lock);
    fprintf(stderr,"SCHED POLICY native_aged_turn=%d threshold_ms=%.3f grants=%llu max_ready_ms=%.3f last_uid=%08X budget_us=2000 HLE_boundaries_only=1 parallel_guest=0\n",
        fair_threshold!=0,fair_threshold/1000000.,(unsigned long long)fair_turns,
        fair_wait/1000000.,fair_uid);
    for(unsigned i=0;i<n;i++) {
        struct observation *p=&observations[i];
        fprintf(stderr,"SCHED INTERVAL uid=%08X entry=%08X state=%d priority=%d running=%d ready_age_ms=%.3f grants=%llu ready_to_grant_ms=%.3f max_ready_to_grant_ms=%.3f max_guest_deadline_late_us=%llu READY_only=1\n",
            p->uid,p->entry,p->state,p->priority,p->running,p->ready_age_ns/1000000.,
            (unsigned long long)p->grants,p->grant_ns/1000000.,p->max_ns/1000000.,(unsigned long long)p->wake_late_us);
    }
}
