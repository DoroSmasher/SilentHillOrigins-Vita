"""P220 native completion waits, applied before the Vita scheduler adapter."""

def prepare(source):
    def replace(before,after):
        nonlocal source
        assert source.count(before)==1, before[:100]
        source=source.replace(before,after)
    source='#include "sas_scheduler.h"\n'+source
    replace("""
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* Threads alive at once, plus the main context. Dead slots are reused (see
 * psp_sched_spawn), so this bounds what is running, not what has run; the
 * thread manager's table is the same size. */
""", """
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#if !defined(_WIN32)
#include <time.h>
#endif

/* Threads alive at once, plus the main context. Dead slots are reused (see
 * psp_sched_spawn), so this bounds what is running, not what has run; the
 * thread manager's table is the same size. */
""")
    replace("""    int             priority;      /* PSP: lower number is more urgent */
    psp_sched_state state;
    const char     *waiting_on;    /* diagnostics only */
    uint64_t        wake_at;       /* guest microseconds; 0 when not sleeping */
    /* Set by psp_sched_wake, cleared when a wait begins. A deadline that
     * expires readies a slot without setting it, which is how a timed wait
     * tells "somebody signalled me" from "my time ran out" -- the two need
     * opposite answers and the token alone cannot distinguish them. */
""", """    int             priority;      /* PSP: lower number is more urgent */
    psp_sched_state state;
    const char     *waiting_on;    /* diagnostics only */
    uint64_t        wake_at;       /* guest microseconds; 0 when not sleeping */
    psp_sched_external_ready external_ready;
    void *external_context;
    uint64_t external_deadline, cpu_since, external_off_ns, external_off_start;
    int external_expired, external_active;
    /* Set by psp_sched_wake, cleared when a wait begins. A deadline that
     * expires readies a slot without setting it, which is how a timed wait
     * tells "somebody signalled me" from "my time ran out" -- the two need
     * opposite answers and the token alone cannot distinguish them. */
""")
    replace(""" *
 * MAIN_SLOT is 0, so the main context needs no initialisation. */
static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;

/* Research counters only. Token ownership and scheduling are unchanged.
 * Parked-thread wall time overlaps other threads and is never summed as CPU. */
static struct {
    FILE *file;
""", """ *
 * MAIN_SLOT is 0, so the main context needs no initialisation. */
static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;

static void ready_tail_locked(int i,uint64_t now);
static unsigned g_external_waiters;
static uint64_t g_external_cpu_ns;
static uint64_t thread_cpu_ns(void) {
#if defined(SHO_SAS_SCHED_CPU_PROFILE) && defined(_WIN32)
    FILETIME creation,exit,kernel,user;
    if (!GetThreadTimes(GetCurrentThread(),&creation,&exit,&kernel,&user)) return 0;
    ULARGE_INTEGER k,u;
    k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;
    u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;
    return (k.QuadPart+u.QuadPart)*100u;
#elif defined(SHO_SAS_SCHED_CPU_PROFILE) && defined(CLOCK_THREAD_CPUTIME_ID) && !defined(__vita__)
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
#else
    return 0; /* No invented conversion of Vita runClocks to nanoseconds. */
#endif
}
static int collect_external_locked(void) {
    if (!g_external_waiters) return 0;
    int pending=0;
    const uint64_t now=psp_os_mono_ns();
    for (int i=0;i<g_slot_hi;i++) {
        sched_slot *t=&g_slot[i];
        if (!t->used || t->state!=PSP_SCHED_BLOCKED || !t->external_ready) continue;
        int done=t->external_ready(t->external_context);
        if (done || now>=t->external_deadline) {
            t->external_expired=!done;
            t->external_ready=NULL;
            /* Same ready queue as ordinary signals; token stays with caller. */
            ready_tail_locked(i,psp_clock_peek());
        } else pending=1;
    }
    return pending;
}

/* Research counters only. Token ownership and scheduling are unchanged.
 * Parked-thread wall time overlaps other threads and is never summed as CPU. */
static struct {
    FILE *file;
""")
    replace("""/* The one place the token changes hands, so the one place run time is kept.
 * `stopped` is when the outgoing thread stopped running. */
static void give_token_locked(int to, uint64_t stopped) {
    if (to != g_running) {
        if (g_cpu_research.file) {
            g_cpu_research.changes++;
            g_cpu_research.grant_at = to >= 0 ? psp_os_mono_ns() : 0;
        }
""", """/* The one place the token changes hands, so the one place run time is kept.
 * `stopped` is when the outgoing thread stopped running. */
static void give_token_locked(int to, uint64_t stopped) {
    if (to != g_running) {
        if(g_running>=0 && g_slot[g_running].external_active && !g_slot[g_running].external_off_start)
            g_slot[g_running].external_off_start=psp_os_mono_ns();
        if (g_external_waiters && g_running>=0 && g_running==g_self) {
            uint64_t now=thread_cpu_ns();
            if (now>=g_slot[g_running].cpu_since)
                g_external_cpu_ns+=now-g_slot[g_running].cpu_since;
        }
        if (g_cpu_research.file) {
            g_cpu_research.changes++;
            g_cpu_research.grant_at = to >= 0 ? psp_os_mono_ns() : 0;
        }
""")
    replace("""    /* Anything whose delay has expired is runnable again. psp_sched_tick
     * notices most expiries at the firmware call where they fall due; this
     * catches the rest. */
    expire_locked(t0);
    int best = pick_locked();

    /* Nothing is runnable, but something may be sleeping on a deadline that has
     * not arrived. Waiting for it is not idling, it is hanging: the clock only
""", """    /* Anything whose delay has expired is runnable again. psp_sched_tick
     * notices most expiries at the firmware call where they fall due; this
     * catches the rest. */
    expire_locked(t0);
    collect_external_locked();
    int best = pick_locked();

    /* Nothing is runnable, but something may be sleeping on a deadline that has
     * not arrived. Waiting for it is not idling, it is hanging: the clock only
""")
    replace("""     * only stops a periodic handler that never readies anyone from spinning
     * guest time on for ever. */
    int timer_runs = 0, ge_runs = 0, intr_runs = 0;
    while (best < 0) {
        const uint64_t soonest = soonest_locked();
        const uint64_t timer = timer_runs < IDLE_TIMER_CAP && !psp_ktimer_in_handler()
                             ? psp_ktimer_next_due() : 0;
        /* The GE, likewise, goes on with what it was given while the CPU
""", """     * only stops a periodic handler that never readies anyone from spinning
     * guest time on for ever. */
    int timer_runs = 0, ge_runs = 0, intr_runs = 0;
    while (best < 0) {
        int external_pending=collect_external_locked();
        best=pick_locked();if(best>=0)break;
        if (external_pending) {
            /* Atomic completion and cond wait share g_lock via notify: no
             * lost wake and no guest-clock jump to an unrelated timeout. */
            uint64_t deadline=UINT64_MAX;
            for(int i=0;i<g_slot_hi;i++)
                if(g_slot[i].used && g_slot[i].state==PSP_SCHED_BLOCKED && g_slot[i].external_ready && g_slot[i].external_deadline<deadline)
                    deadline=g_slot[i].external_deadline;
            sched_slot *owner=&g_slot[g_self];
            int idle_pause=owner->external_active && !owner->external_off_start;
            if(idle_pause)owner->external_off_start=psp_os_mono_ns();
            psp_os_cond_wait_until(&g_turn,&g_lock,deadline);
            if(idle_pause){owner->external_off_ns+=psp_os_mono_ns()-owner->external_off_start;owner->external_off_start=0;}
            collect_external_locked();best=pick_locked();continue;
        }
        best=pick_locked();if(best>=0)break;
        const uint64_t soonest = soonest_locked();
        const uint64_t timer = timer_runs < IDLE_TIMER_CAP && !psp_ktimer_in_handler()
                             ? psp_ktimer_next_due() : 0;
        /* The GE, likewise, goes on with what it was given while the CPU
""")
    replace("""        g_cpu_research.grant_gap_ns+=gap;
        if (gap>g_cpu_research.grant_gap_max) g_cpu_research.grant_gap_max=gap;
        g_cpu_research.grant_at=0;
    }
    psp_cpu = g_slot[me].ctx;
    return 0;
}

""", """        g_cpu_research.grant_gap_ns+=gap;
        if (gap>g_cpu_research.grant_gap_max) g_cpu_research.grant_gap_max=gap;
        g_cpu_research.grant_at=0;
    }
    if(g_external_waiters)g_slot[me].cpu_since=thread_cpu_ns();
    if(g_slot[me].external_active && g_slot[me].external_off_start){
        g_slot[me].external_off_ns+=psp_os_mono_ns()-g_slot[me].external_off_start;
        g_slot[me].external_off_start=0;
    }
    psp_cpu = g_slot[me].ctx;
    return 0;
}

""")
    replace("""/* ---- the operations threadman drives -------------------------------------- */

int psp_sched_block(uint32_t uid, psp_sched_state why, const char *what) {
    return psp_sched_block_until(uid, why, what, 0);
}

int psp_sched_block_until(uint32_t uid, psp_sched_state why, const char *what,
                          uint64_t deadline_us) {
""", """/* ---- the operations threadman drives -------------------------------------- */

int psp_sched_block(uint32_t uid, psp_sched_state why, const char *what) {
    return psp_sched_block_until(uid, why, what, 0);
}

int psp_sched_external_can_wait(void) {
    return g_threading && psp_sched_can_wait() && !psp_ktimer_in_handler() &&
        g_running==g_self && g_slot[g_self].state==PSP_SCHED_RUNNING;
}

void psp_sched_external_notify(void) {
    psp_os_lock(&g_lock);
    psp_os_cond_broadcast(&g_turn);
    psp_os_unlock(&g_lock);
}

int psp_sched_wait_external(psp_sched_external_ready ready,void *context,
                            const char *what,uint64_t deadline,
                            psp_sched_external_stats *stats) {
    if(stats)memset(stats,0,sizeof *stats);
    if(!g_threading || !psp_sched_can_wait() || psp_ktimer_in_handler() || !ready)
        return PSP_SCHED_STRANDED;
    psp_os_lock(&g_lock);
    const int me=g_self;
    if(g_running!=me || g_slot[me].state!=PSP_SCHED_RUNNING){psp_os_unlock(&g_lock);return PSP_SCHED_STRANDED;}
    if(ready(context)){psp_os_unlock(&g_lock);return PSP_SCHED_WOKEN;}
    if(!deadline || deadline<=psp_os_mono_ns()){psp_os_unlock(&g_lock);return PSP_SCHED_EXPIRED;}
    sched_slot *t=&g_slot[me];
    uint64_t cpu=thread_cpu_ns();
    if(g_external_waiters && cpu>=t->cpu_since)g_external_cpu_ns+=cpu-t->cpu_since;
    uint64_t before=g_external_cpu_ns;t->cpu_since=cpu;g_external_waiters++;
    t->external_off_ns=t->external_off_start=0;t->external_active=1;
    t->ctx=psp_cpu;t->state=PSP_SCHED_BLOCKED;t->waiting_on=what;
    t->wake_at=0;t->external_ready=ready;t->external_context=context;
    t->external_deadline=deadline;t->external_expired=0;t->woken=0;t->releases++;
    if(handoff_locked()<0)abort(); /* Native deadline always supplies a future. */
    int killed=await_turn_locked(me)!=0;
    if(stats){stats->other_guest_cpu_ns=g_external_cpu_ns-before;stats->cpu_time_supported=cpu!=0;}
    if(stats)stats->off_token_ns=t->external_off_ns;
    t->external_active=0;t->external_ready=NULL;t->external_context=NULL;t->waiting_on=NULL;g_external_waiters--;
    int expired=t->external_expired;
    psp_os_unlock(&g_lock);
    if(killed){if(me!=MAIN_SLOT)psp_os_thread_exit();return PSP_SCHED_STRANDED;}
    /* ReleaseWaitThread or another guest wake cannot finish a native job.
     * The SAS barrier rechecks its own generation, rather than trusting this. */
    return expired?PSP_SCHED_EXPIRED:PSP_SCHED_WOKEN;
}

int psp_sched_block_until(uint32_t uid, psp_sched_state why, const char *what,
                          uint64_t deadline_us) {
""")
    replace("""    const int me = g_running;
    int urgent = 0;
    if (me >= 0 && me == g_self) {
        const int before = pick_locked();
        expire_locked(psp_clock_peek());
        const int best = pick_locked();
        if (best >= 0 && g_slot[best].priority < g_slot[me].priority)
            urgent = best != before ? PREEMPT_INTR : PREEMPT_THREAD;
""", """    const int me = g_running;
    int urgent = 0;
    if (me >= 0 && me == g_self) {
        const int before = pick_locked();
        collect_external_locked();
        expire_locked(psp_clock_peek());
        const int best = pick_locked();
        if (best >= 0 && g_slot[best].priority < g_slot[me].priority)
            urgent = best != before ? PREEMPT_INTR : PREEMPT_THREAD;
""")
    # The Vita adapter uses per-slot conditions. Native idle completion keeps
    # its own condition, so it cannot be mistaken for a guest-token wakeup.
    source=source.replace('static unsigned g_external_waiters;',
                          'static psp_os_cond g_external_event=PSP_OS_COND_INIT;\nstatic unsigned g_external_waiters;')
    source=source.replace('psp_os_cond_wait_until(&g_turn,&g_lock,deadline);',
                          'psp_os_cond_wait_until(&g_external_event,&g_lock,deadline);')
    source=source.replace('void psp_sched_external_notify(void) {\n    psp_os_lock(&g_lock);\n    psp_os_cond_broadcast(&g_turn);',
                          'void psp_sched_external_notify(void) {\n    psp_os_lock(&g_lock);\n    psp_os_cond_broadcast(&g_external_event);')
    source=source.replace('    psp_os_cond_use_monotonic(&g_turn);',
                          '    psp_os_cond_use_monotonic(&g_external_event);\n    psp_os_cond_use_monotonic(&g_turn);')
    source=source.replace('static uint64_t g_external_cpu_ns;',
                          'static uint64_t g_external_cpu_ns;\nstatic int g_external_cpu_supported;')
    source=source.replace('    ULARGE_INTEGER k,u;',
                          '    g_external_cpu_supported=1;\n    ULARGE_INTEGER k,u;')
    source=source.replace('    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;',
                          '    g_external_cpu_supported=1;\n    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;')
    source=source.replace('stats->cpu_time_supported=cpu!=0;',
                          'stats->cpu_time_supported=g_external_cpu_supported;')
    source=source.replace('''    if(!g_threading || !psp_sched_can_wait() || psp_ktimer_in_handler() || !ready)
        return PSP_SCHED_STRANDED;''', '''    int refusal=!g_threading?PSP_EXTERNAL_THREADING:!g_dispatch?PSP_EXTERNAL_DISPATCH:
        (!psp_sched_can_wait() || psp_ktimer_in_handler() || !ready)?PSP_EXTERNAL_CONTEXT:PSP_EXTERNAL_NONE;
    if(refusal){if(stats)stats->fallback_reason=refusal;return PSP_SCHED_STRANDED;}''')
    source=source.replace('if(g_running!=me || g_slot[me].state!=PSP_SCHED_RUNNING){psp_os_unlock(&g_lock);return PSP_SCHED_STRANDED;}',
                          'if(g_running!=me || g_slot[me].state!=PSP_SCHED_RUNNING){if(stats)stats->fallback_reason=PSP_EXTERNAL_OWNER;psp_os_unlock(&g_lock);return PSP_SCHED_STRANDED;}')
    source=source.replace('t->cpu_since=cpu;g_external_waiters++;',
                          't->cpu_since=cpu;g_external_waiters++;if(stats)stats->parked=1;')
    return source
