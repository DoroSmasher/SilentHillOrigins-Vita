"""P232: explicit generated safepoints, protected native/HLE descendants."""
from pathlib import Path
import re

HERE=Path(__file__).resolve().parent
NATIVE_GUEST_UNITS={'claude_leaf','matrix105','matrix106','matrix107','rw115',
    'rw189','early101','gu118','mesh117','guest134','memory_fast','inflate_fast',
    'geometry_stack63','model_geometry_native','static_model_native'}


def scheduler(source):
    assert 'collect_external_locked' in source
    source='#include "guest_preemption.h"\n'+source
    source=source.replace('    psp_os_cond_broadcast(&g_external_event);',
        '    __atomic_store_n(&psp_sched_probe_pending,1,__ATOMIC_RELAXED);\n    psp_os_cond_broadcast(&g_external_event);',1)
    assert '__atomic_store_n(&psp_sched_probe_pending,1' in source
    anchor='    g_slot[i].rq_seq  = ++g_rq_seq;'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'''
    if(g_running>=0 && i!=g_running && !g_slot[i].suspended &&
       g_slot[i].priority<g_slot[g_running].priority)
        __atomic_store_n(&psp_sched_probe_pending,1,__ATOMIC_RELAXED);''',1)
    source=source.replace('    g_rq_seq     = 0;',
        '    __atomic_store_n(&psp_sched_probe_pending,0,__ATOMIC_RELAXED);\n    g_rq_seq     = 0;',1)
    source=source.replace('    g_dispatch = on;',
        '    g_dispatch = on;\n    if(on)__atomic_store_n(&psp_sched_probe_pending,1,__ATOMIC_RELAXED);',1)
    source=source.replace('        g_slot[s].priority = priority;',
        '        g_slot[s].priority = priority;\n        __atomic_store_n(&psp_sched_probe_pending,1,__ATOMIC_RELAXED);',1)
    source=source.replace('g_slot[s].suspended = 0;',
        'g_slot[s].suspended = 0;\n        __atomic_store_n(&psp_sched_probe_pending,1,__ATOMIC_RELAXED);')
    tail=(HERE/'guest_preemption.inc').read_text()
    if 'sho_fair_next' in source:
        tail=tail.replace('/* GUEST_PREEMPT_CLEAR_FAIR */',
            'sho_fair_next=-1;sho_fair_running=-1;sho_fair_until_ns=0;')
        # Preserve a real higher-priority displacement at an HLE boundary too.
        source=source.replace('if(sho_fair_running==me &&', 'if(!urgent && sho_fair_running==me &&')
        source=source.replace('else if(aged>=0)', 'else if(!urgent && aged>=0)')
    if '#ifdef SHO_GUEST_PREEMPT_PROFILE' not in source:
        source=source.replace('    g_running = to;', '''#ifdef SHO_GUEST_PREEMPT_PROFILE
    guest_probe_token(to,to>=0?g_slot[to].uid:0);
#endif
    g_running = to;''',1)
    return source+'\n'+tail


def hle(source):
    anchor='void psp_hle_call(uint32_t nid) {'
    assert source.count(anchor)==1
    return '#include "guest_preemption.h"\n'+source.replace(anchor,anchor+'''\n    GUEST_PREEMPT_GUARD;
#ifdef SHO_GUEST_PREEMPT_PROFILE
    guest_probe_hle(nid);
#endif
''',1)


def batch(source, *, frozen=False):
    if frozen:
        # Raw reference macros are unchanged; append a complete-boundary hook.
        source=re.sub(r'\b(PSP_(?:ENTER|LOOP)\((0x[0-9A-F]+u)\);)',
            lambda m:m[1]+' GUEST_PROBE('+m[2]+');',source)
    else:
        old='#define SHO_PROBE(a) do { '
        assert source.count(old)==1,'Apply to the final lean batch before splitting'
        source=source.replace(old,old+'GUEST_PROBE(a); ',1)
    return '#include "guest_preemption.h"\n'+source


def native(source):
    # Guard whole exported entries, including generated fallbacks and any
    # descendant guest callbacks. Pure low-level math/memory units are excluded.
    pattern=r'^(?!static\b)((?:[\w*]+[ \t]+)+[\w]+\([^;{}]*\)\s*\{)'
    source,count=re.subn(pattern,lambda m:m[0]+'\n GUEST_PREEMPT_GUARD;',source,flags=re.M)
    assert count,'No exported native guest entry found'
    return '#include "guest_preemption.h"\n'+source
