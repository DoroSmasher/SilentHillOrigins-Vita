"""P237: preserve one recursive producer domain around the admitted GE wait."""
from pathlib import Path
import re
HERE=Path(__file__).resolve().parent


def scheduler(source):
    source=source.replace('static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;',
        'static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;\nstatic PSP_THREAD_LOCAL int token_guest_registered,token_guest_owned;')
    assert 'token_guest_registered,token_guest_owned;' in source
    source=source.replace('    g_self = me;','    g_self = me;token_guest_registered=1;',1)
    source,n=re.subn(r'(void psp_sched_init\([^{};]*\)\s*\{)',r'\1\n token_guest_registered=1;',source);assert n==1
    source=source.replace('    g_running    = MAIN_SLOT;','    g_running    = MAIN_SLOT;token_guest_owned=1;',1)
    source=source.replace('static int handoff_locked(void) {','static int handoff_locked(void) {token_guest_owned=0;',1)
    source=source.replace('    g_running = to;','    g_running = to;token_guest_owned=(to==g_self);',1)
    assert source.count('    psp_cpu = g_slot[me].ctx;')==2
    source=source.replace('    psp_cpu = g_slot[me].ctx;','    token_guest_owned=1;psp_cpu = g_slot[me].ctx;')
    return '#include "token_host_wait.h"\n'+source+'''
uint32_t psp_sched_host_uid(void){return token_guest_registered&&token_guest_owned?g_slot[g_self].uid:0;}
int psp_sched_host_owned(void){return token_guest_registered&&token_guest_owned;}
unsigned psp_sched_host_context(void){return (!g_dispatch?1u:0u)|(psp_interrupt_in_handler()?2u:0u)|(!psp_interrupt_enabled()?4u:0u)|(psp_ktimer_in_handler()?8u:0u)|(token_host_callback_active()?16u:0u);}
'''


def hle(source):
    anchor='void psp_hle_call(uint32_t nid) {';assert source.count(anchor)==1
    return '#include "token_host_wait.h"\n'+source.replace(anchor,anchor+' TOKEN_HOST_HLE(nid);',1)


def ge(source):
    # Service points must check ownership before even reading their GE globals.
    for fn,empty in [('psp_ge_tick',''),('psp_ge_idle_run','0'),('psp_ge_run_pending_callbacks','')]:
        pattern=r'((?:void|int) '+fn+r'\([^;{}]*\)\s*\{)';source,n=re.subn(pattern,
            lambda m:m[0]+' if(token_host_tick_defer())return '+empty+';',source);assert n==1,fn
    names=set(re.findall(r'^static void (hle_\w+)\(void\)',source,re.M))-{'hle_EdramGetAddr','hle_EdramGetSize'}
    # Expand the real implementation includes to cover native GU exports too.
    # The owned CPU1 executor is generated separately, without this transform.
    def expand(text,seen):
        def child(m):
            path=HERE/m[1]
            if not path.is_file():return m[0]
            if path in seen:raise AssertionError('recursive implementation include '+str(path))
            return expand(path.read_text(encoding='utf-8'),seen|{path})
        return re.sub(r'^#include "([^"\n]+\.inc)"',child,text,flags=re.M)
    source=expand(source,set())
    names.update(re.findall(r'^(?!static\b)[\w *]+\b((?:psp_ge_|sho_ge_)\w+)\([^;{}]*\)\s*\{',source,re.M))
    names.add('run_list_render')
    for fn in sorted(names):
        pattern=r'(^[^\n;{}]*\b'+fn+r'\([^;{}]*\)\s*\{)'
        source,n=re.subn(pattern,lambda m:m[0]+' TOKEN_HOST_DOMAIN();',source,flags=re.M);assert n==1,fn
    # Put service deferral ahead of the automatically inserted ownership scope.
    source=re.sub(r'TOKEN_HOST_DOMAIN\(\); if\(token_host_tick_defer\(\)\)return (0)?;',
                  lambda m:'if(token_host_tick_defer())return '+(m[1] or '')+'; TOKEN_HOST_DOMAIN();',source)
    return '#include "token_host_wait.h"\n'+source


def memory(source):
    anchor='static void *profile_ptr(uint32_t addr,uint32_t size,int kind){';assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n TOKEN_HOST_VRAM_RANGE(addr,size);',1)
    for anchor in ('void psp_mem_mark_write(uint32_t addr, uint32_t size) {',
                   'uint64_t psp_mem_range_generation(uint32_t addr, uint32_t size) {'):
        assert source.count(anchor)==1,anchor
        source=source.replace(anchor,anchor+' TOKEN_HOST_VRAM_RANGE(addr,size);',1)
    anchor='int sho_mem162_read8(uint32_t address,uint8_t *out){'
    if anchor in source:source=source.replace(anchor,anchor+' TOKEN_HOST_VRAM(address);',1)
    anchor='int sho_mem161_vram_mark(uint32_t address,uint32_t bytes,uint64_t stamp){'
    if anchor in source:source=source.replace(anchor,anchor+' TOKEN_HOST_VRAM_RANGE(address,bytes);',1)
    return '#include "token_host_wait.h"\n'+source


def native(source):
    # Whole public CPU0 front/renderer entries, before global recursion flags.
    # CPU1/2 workers have no registered guest-token ownership and skip scopes.
    pattern=r'^(?!static\b)((?:[\w*]+[ \t]+)+[\w]+\([^;{}]*\)\s*\{)'
    source,n=re.subn(pattern,lambda m:m[0]+' TOKEN_HOST_DOMAIN();',source,flags=re.M)
    assert n,'no public producer entry'
    for fn in ('access_memory',):
        pattern=r'(^static [^\n;{}]*\b'+fn+r'\([^;{}]*\)\s*\{)'
        source=re.sub(pattern,lambda m:m[0]+' TOKEN_HOST_DOMAIN();',source,flags=re.M)
    return '#include "token_host_wait.h"\n'+source


def callbacks(source):
    anchor='const uint32_t handler_result = psp_call_guest(func, args, 3);';assert source.count(anchor)==1
    return '#include "token_host_wait.h"\n'+source.replace(anchor,anchor.replace('psp_call_guest','token_host_call_callback'))
