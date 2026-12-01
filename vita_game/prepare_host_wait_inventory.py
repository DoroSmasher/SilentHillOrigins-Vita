"""Observe native OS waits in the frozen PC route before changing GE ownership."""
import re


def prepare(name, source):
    if name == 'sched.c':
        source = source.replace('static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;',
            'static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;\nstatic PSP_THREAD_LOCAL int host_wait_guest_thread,host_wait_token_owned;')
        assert 'host_wait_guest_thread,host_wait_token_owned;' in source
        source = source.replace('    g_self = me;', '    g_self = me;host_wait_guest_thread=1;', 1)
        source, count = re.subn(r'(void psp_sched_init\([^{};]*\)\s*\{)',
            r'\1\n    host_wait_guest_thread=1;', source)
        assert count == 1
        source = source.replace('    g_running    = MAIN_SLOT;',
            '    g_running    = MAIN_SLOT;host_wait_token_owned=1;',1)
        source = source.replace('static int handoff_locked(void) {',
            'static int handoff_locked(void) {\n    host_wait_token_owned=0;',1)
        source = source.replace('    g_running = to;',
            '    g_running = to;host_wait_token_owned=(to==g_self);',1)
        source = source.replace('    psp_cpu = g_slot[me].ctx;',
            '    host_wait_token_owned=1;psp_cpu = g_slot[me].ctx;',1)
        source += '''
int host_wait_owns_token(void){
 /* Native workers inherit g_self's initializer, not a guest identity. Never
    mistake a renderer/SAS/card worker for MAIN_SLOT. No lock or OS calls:
    this predicate is also queried before taking the scheduler's own lock. */
 return host_wait_guest_thread && host_wait_token_owned;
}
'''
    elif name == 'hle.c':
        source = source.replace('void psp_hle_call(uint32_t nid) {',
            'void psp_hle_call(uint32_t nid) {\n    HOST_HLE_SCOPE(nid);host_hle_bind(&host_hle_scope_auto);', 1)
    elif name == 'ge.c':
        functions = {'draw_prim': 'software_draw', 'run_list_render': 'list_body',
            'hle_ListUpdateStallAddr': 'stall_handler', 'enqueue': 'enqueue_handler'}
        for function, label in functions.items():
            pattern = r'(static [^\n;{}]+\b'+function+r'\([^{};]*\)\s*\{)'
            source, count = re.subn(pattern,
                lambda m: m[0]+' HOST_FUNCTION_SCOPE("'+label+'");', source)
            assert count == 1, (function, count)
    elif name == 'os.c':
        functions = {'psp_os_lock': 'mutex', 'psp_os_cond_wait': 'condition',
            'psp_os_cond_wait_until': 'timed_condition',
            'psp_os_sleep_until_ns': 'sleep', 'psp_os_thread_join': 'thread_join'}
        for function, label in functions.items():
            pattern = r'((?:void|int) '+function+r'\([^{};]*\)\s*\{)'
            source, count = re.subn(pattern,
                lambda m: m[0]+' HOST_WAIT_SCOPE("'+label+'");', source)
            assert count == 2, (function, count)  # Windows and POSIX
    return '#include "host_wait_inventory.h"\n'+source
