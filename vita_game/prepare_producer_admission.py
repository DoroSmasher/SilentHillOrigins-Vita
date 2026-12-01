"""P236 gate: count protected producer entries before implementing parking."""
import re


def prepare(name,source):
    if name=='sched.c':
        from prepare_host_wait_inventory import prepare as ownership
        source=ownership(name,source)
        source+='''
uint32_t producer_admission_context(void){
 return (!g_dispatch?1u:0u)|(psp_interrupt_in_handler()?2u:0u)|
        (!psp_interrupt_enabled()?4u:0u)|(psp_ktimer_in_handler()?8u:0u);
}
uint32_t producer_admission_uid(void){return g_slot[g_self].uid;}
'''
    elif name=='hle.c':
        anchor='void psp_hle_call(uint32_t nid) {';assert source.count(anchor)==1
        source=source.replace(anchor,anchor+'\n producer_admission_scope producer_hle_local __attribute__((cleanup(producer_admission_hle_leave)))=producer_admission_hle(nid);')
    elif name=='ge.c':
        # Public queue/control services and every firmware GE handler. Nested
        # entries are reported separately: the same owner can legitimately recurse.
        functions=set(re.findall(r'^static void (hle_\w+)\(void\)',source,re.M))
        functions.update(['psp_ge_tick','psp_ge_idle_run','psp_ge_drain_all','psp_ge_run_pending_callbacks',
                          'psp_ge_callbacks_pending','psp_ge_sync_backend','psp_ge_replay_list','run_list_render'])
        for fn in sorted(functions):
            pattern=r'(^[^\n;{}]*\b'+fn+r'\([^;{}]*\)\s*\{)'
            source,n=re.subn(pattern,lambda m:m[0]+' PRODUCER_ADMISSION_SCOPE("'+fn+'");',source,flags=re.M)
            assert n==1,(fn,n)
    elif name=='threadman.c':
        anchor='const uint32_t handler_result = psp_call_guest(func, args, 3);';assert source.count(anchor)==1
        source=source.replace(anchor,anchor.replace('psp_call_guest','producer_admission_callback'))
    elif name=='mem.c':
        anchor='static void *profile_ptr(uint32_t addr,uint32_t size,int kind){';assert source.count(anchor)==1
        source=source.replace(anchor,anchor+'producer_admission_memory(addr,size,kind);')
    else:raise ValueError(name)
    return '#include "producer_admission.h"\n'+source
