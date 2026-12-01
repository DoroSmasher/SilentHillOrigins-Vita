"""Exact HLE bookkeeping reductions. Guest time and poll order are unchanged."""
def replace(source,before,after,count=1):
    assert source.count(before)==count,(before[:80],source.count(before))
    return source.replace(before,after)

def hle(source):
    start=source.index('void psp_hle_call(uint32_t nid) {')
    end=source.index('\nconst char *psp_str(',start)
    body=source[start:end].replace('g_call_depth','(*call_depth)')
    body=body.replace('void psp_hle_call(uint32_t nid) {','void psp_hle_call(uint32_t nid) {\n    unsigned *const call_depth = &g_call_depth;',1)
    return source[:start]+body+source[end:]

def scheduler(source):
    source=replace(source,'        const int before = pick_locked();',
        '        const int before = pick_locked();\n        const int64_t ready_sequence = g_rq_seq;')
    source=replace(source,'static void expire_locked(uint64_t now) {','static int expire_locked(uint64_t now) {\n    int changed = 0;')
    source=replace(source,'        t->state   = PSP_SCHED_READY;','        changed = 1;\n        t->state   = PSP_SCHED_READY;')
    start=source.index('static int expire_locked(');end=source.index('\n}',start)
    source=source[:end]+'\n    return changed;'+source[end:]
    return replace(source,'        expire_locked(psp_clock_peek());\n        const int best = pick_locked();',
        '        const int expired = expire_locked(psp_clock_peek());\n        const int best = expired || ready_sequence != g_rq_seq ? pick_locked() : before;')

def display(source):
    return replace(source,'    const uint64_t boundary = psp_clock_peek() / PSP_CLOCK_FRAME_US * PSP_CLOCK_FRAME_US;',
        '''    const uint64_t now = psp_clock_peek();
    /* g_irq_vblank_us is a frame boundary. Avoid division until the next
     * boundary, including clock reset/backward observations. */
    if (now <= g_irq_vblank_us || now - g_irq_vblank_us < PSP_CLOCK_FRAME_US) return;
    const uint64_t boundary = now / PSP_CLOCK_FRAME_US * PSP_CLOCK_FRAME_US;''')

def timer(source):
    source=replace(source,'static int g_firing;', '''static int g_firing;
static int timer_deadline_valid, timer_has_deadline;
static uint64_t timer_deadline, timer_clock_floor;
static int timer_poll_due(uint64_t now);''')
    source=replace(source,'void psp_ktimer_reset(void) {','void psp_ktimer_reset(void) {\n    timer_deadline_valid = 0;')
    # Every timer API is a conservative invalidation point, including reads.
    # Mutations made by alarm/vtimer callbacks also invalidate via fire_due.
    import re
    source=re.sub(r'(static void hle_\w+\(void\) \{)',r'\1\n    timer_deadline_valid = 0;',source)
    source=replace(source,'    const uint64_t now = psp_clock_peek();\n    int fired = 0;',
        '''    const uint64_t now = psp_clock_peek();
    if (!timer_poll_due(now)) return 0;
    timer_deadline_valid = 0; /* The scan can rearm, cancel or invoke guest APIs. */
    int fired = 0;''')
    source+='''
/* A valid cached deadline changes only when an API or a delivery changes
 * timer state. Keep presence separate: a running vtimer can be due at zero. */
static int timer_poll_due(uint64_t now) {
    if (!timer_deadline_valid) {
        timer_has_deadline = 0; timer_deadline = 0; timer_clock_floor = 0;
        for (int i=0;i<MAX_ALARMS;i++) if (g_alarm[i].alive) {
            uint64_t at=g_alarm[i].schedule;
            if (!timer_has_deadline || at<timer_deadline) timer_deadline=at;
            timer_has_deadline=1;
        }
        for (int i=0;i<g_vtimer_hi;i++) {
            const psp_vtimer *v=&g_vtimer[i];
            if (!v->alive || !v->active || !v->handler || !v->schedule) continue;
            if (v->since>timer_clock_floor) timer_clock_floor=v->since;
            uint64_t at=v->schedule>v->value ? v->since+(v->schedule-v->value) : v->since;
            /* On arithmetic wrap, conservatively keep polling. */
            if (v->schedule>v->value && at<v->since) at=0;
            if (!timer_has_deadline || at<timer_deadline) timer_deadline=at;
            timer_has_deadline=1;
        }
        timer_deadline_valid=1;
    }
    return timer_has_deadline && (now<timer_clock_floor || now>=timer_deadline);
}
'''
    return source
