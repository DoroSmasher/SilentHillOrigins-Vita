"""Generate the Vita-only scheduler: original single-token runtime plus
observations and an explicit native-port anti-starvation policy.

This intentionally differs from strict PSP priority scheduling. It never
runs guest contexts in parallel or transfers ownership inside a native draw.
The shared scheduler and the desktop's original policy are untouched.
"""
def prepare(source):
    def replace(before,after,count=1):
        nonlocal source
        assert source.count(before)==count,(before,source.count(before))
        source=source.replace(before,after)
    replace('    g_running = to;', '    wall44_token(to,to>=0?g_slot[to].uid:0);\n    g_running = to;')
    replace('    psp_cpu = g_slot[me].ctx;\n    return 0;',
            '    psp_cpu = g_slot[me].ctx;\n    wall44_resume(me);\n    return 0;',2)
    replace('void psp_sched_tick(void) {','void psp_sched_tick(void) {\n    WALL44_SCOPE(W44_SCHED,0);')
    replace('static sched_slot      g_slot[MAX_SCHED_THREADS];', '''static sched_slot      g_slot[MAX_SCHED_THREADS];
static uint64_t sho_ready_ns[MAX_SCHED_THREADS],sho_grant_count[MAX_SCHED_THREADS],
    sho_grant_ns[MAX_SCHED_THREADS],sho_grant_max_ns[MAX_SCHED_THREADS],
    sho_wake_late_us[MAX_SCHED_THREADS];
static uint64_t sho_fair_max_ready_ns,sho_fair_turns,sho_fair_wait_max_ns;
static uint32_t sho_fair_last_uid;
static int sho_fair_next=-1,sho_fair_running=-1;
static uint64_t sho_fair_until_ns;
#define SHO_NATIVE_FAIR_BUDGET_NS 2000000ull''')
    replace('    memset(g_slot, 0, sizeof g_slot);', '''    memset(g_slot, 0, sizeof g_slot);
    memset(sho_ready_ns,0,sizeof sho_ready_ns);
    memset(sho_grant_count,0,sizeof sho_grant_count);
    memset(sho_grant_ns,0,sizeof sho_grant_ns);
    memset(sho_grant_max_ns,0,sizeof sho_grant_max_ns);
    memset(sho_wake_late_us,0,sizeof sho_wake_late_us);
    sho_fair_max_ready_ns=sho_fair_turns=sho_fair_wait_max_ns=0;
    sho_fair_last_uid=0;sho_fair_next=sho_fair_running=-1;sho_fair_until_ns=0;''')
    replace('    g_slot[i].state   = PSP_SCHED_READY;',
            '    g_slot[i].state   = PSP_SCHED_READY;\n    sho_ready_ns[i]=psp_os_mono_ns();',2)
    replace('        t->state   = PSP_SCHED_READY;', '''        t->state   = PSP_SCHED_READY;
        sho_ready_ns[i]=psp_os_mono_ns();
        uint64_t late=now-t->wake_at;
        if(late>sho_wake_late_us[i])sho_wake_late_us[i]=late;''')
    replace('static void give_token_locked(int to, uint64_t stopped) {', '''static void give_token_locked(int to, uint64_t stopped) {
    if(to>=0&&sho_ready_ns[to]) {
        uint64_t waited=psp_os_mono_ns()-sho_ready_ns[to];
        sho_grant_count[to]++;sho_grant_ns[to]+=waited;
        if(waited>sho_grant_max_ns[to])sho_grant_max_ns[to]=waited;
        sho_ready_ns[to]=0;
    }''')
    replace('    g_running = to;', '''    g_running = to;
    unsigned watch_counts[5]={0};
    for(int w=0;w<g_slot_hi;++w)
        if(g_slot[w].used&&(unsigned)g_slot[w].state<5)watch_counts[g_slot[w].state]++;
    game_watch_token(to,to>=0?g_slot[to].uid:0,watch_counts[0],watch_counts[1],watch_counts[2],watch_counts[3]);''')
    replace('/* Whether slot a runs before slot b: priority first, then queue position. */', '''/* Explicit native-port policy. Zero restores strict PSP ordering. READY
 * age is wall time, not a invented guest timeout. A candidate must have an
 * older waiting stamp and lower urgency than the running thread. Sleeping,
 * blocked and suspended threads never receive a turn early. */
void game_scheduler_policy(uint32_t max_ready_us) {
    psp_os_lock(&g_lock);
    sho_fair_max_ready_ns=(uint64_t)max_ready_us*1000u;
    sho_fair_next=sho_fair_running=-1;sho_fair_until_ns=0;
    psp_os_unlock(&g_lock);
}
static int sho_aged_ready_locked(int me) {
    if(!sho_fair_max_ready_ns || !psp_clock_is_realtime())return -1;
    uint64_t now=psp_os_mono_ns();
    int oldest=-1;
    for(int i=0;i<g_slot_hi;i++) {
        if(!runnable(i) || g_slot[i].priority<=g_slot[me].priority || !sho_ready_ns[i])continue;
        if(now-sho_ready_ns[i]<sho_fair_max_ready_ns)continue;
        if(oldest<0 || sho_ready_ns[i]<sho_ready_ns[oldest])oldest=i;
    }
    return oldest;
}

/* Whether slot a runs before slot b: priority first, then queue position. */''')
    # Only the actual handoff consumes a requested turn. Querying pick_locked
    # in normal priority checks must never change the next scheduling decision.
    replace('    int best = pick_locked();\n\n    /* Nothing is runnable', '''    sho_fair_running=-1;sho_fair_until_ns=0;
    int best = pick_locked();
    if(sho_fair_next>=0) {
        int candidate=sho_fair_next;sho_fair_next=-1;
        if(runnable(candidate)) {
            uint64_t waited=psp_os_mono_ns()-sho_ready_ns[candidate];
            sho_fair_turns++;sho_fair_last_uid=g_slot[candidate].uid;
            if(waited>sho_fair_wait_max_ns)sho_fair_wait_max_ns=waited;
            best=candidate;
            sho_fair_running=candidate;
            sho_fair_until_ns=psp_os_mono_ns()+SHO_NATIVE_FAIR_BUDGET_NS;
        }
    }

    /* Nothing is runnable''')
    replace('            urgent = best != before ? PREEMPT_INTR : PREEMPT_THREAD;', '''            urgent = best != before ? PREEMPT_INTR : PREEMPT_THREAD;
        /* Reached only at the existing HLE scheduling boundary, outside
         * dispatch/interrupt/timer protected sections. One normal guest
         * turn, not a parallel invocation. It gets at most 2ms before normal
         * HLE-boundary preemption resumes, or less if it blocks. This is
         * cooperative: native calls between boundaries can overrun 2ms. */
        int aged=sho_aged_ready_locked(me);
        if(sho_fair_running==me && psp_os_mono_ns()<sho_fair_until_ns)urgent=0;
        else if(aged>=0) {sho_fair_next=aged;urgent=PREEMPT_THREAD;}''')
    # 00.25: targeted token handoff. The shared scheduler wakes every parked
    # host thread on each handoff (one condition, broadcast); each re-takes the
    # lock, finds the token is not its own and sleeps again. On Vita that costs
    # ~75 us per handoff (TOKEN SELFTEST) and ~13% of a heavy frame. Each slot
    # now waits on its own condition, including the main context's drain; a
    # handoff wakes only the new owner. Paths that must reach everyone (stop,
    # terminate, slot reuse, nobody runnable) wake every slot. Token ownership,
    # selection and the lock protocol are unchanged.
    replace('static psp_os_cond  g_turn = PSP_OS_COND_INIT;', '''static psp_os_cond  g_turn = PSP_OS_COND_INIT;
static psp_os_cond  sho_slot_turn[MAX_SCHED_THREADS];
static void sho_wake_all_locked(void) {
    for (int i = 0; i < MAX_SCHED_THREADS; i++) psp_os_cond_broadcast(&sho_slot_turn[i]);
    /* No waiter remains on g_turn; kept for safety. */ psp_os_cond_broadcast(&g_turn); }''')
    replace('    psp_os_cond_use_monotonic(&g_turn);\n', '''    psp_os_cond_use_monotonic(&g_turn);
    for (int i = 0; i < MAX_SCHED_THREADS; i++) psp_os_cond_use_monotonic(&sho_slot_turn[i]);
''')
    replace('''        give_token_locked(-1, t0);
        psp_os_cond_broadcast(&g_turn);''', '''        give_token_locked(-1, t0);
        sho_wake_all_locked();''')
    replace('''    give_token_locked(best, t0);
    psp_os_cond_broadcast(&g_turn);''', '''    give_token_locked(best, t0);
    psp_os_cond_broadcast(&sho_slot_turn[best]);''')
    replace('        psp_os_cond_wait(&g_turn, &g_lock);', '        psp_os_cond_wait(&sho_slot_turn[me], &g_lock);')
    replace('        if (psp_os_cond_wait_until(&g_turn, &g_lock, deadline_ns) &&',
            '        if (psp_os_cond_wait_until(&sho_slot_turn[me], &g_lock, deadline_ns) &&')
    replace('            psp_os_cond_broadcast(&g_turn);', '            sho_wake_all_locked();')
    replace('    psp_os_cond_broadcast(&g_turn);', '    sho_wake_all_locked();', 2)
    assert source.count('psp_os_cond_broadcast(&g_turn)')==1 and source.count('cond_wait(&g_turn')==0 and source.count('cond_wait_until(&g_turn')==0
    from pathlib import Path
    profile=Path(__file__).with_name('scheduler_profile.inc').read_text(encoding='utf-8')
    return '#include "watch.h"\n#include "wall44.h"\n'+source+'\n'+profile+'\nint game_wall_slot(void){return g_self;}\n'
