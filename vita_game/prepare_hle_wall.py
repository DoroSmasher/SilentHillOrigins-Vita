"""One nestable HLE wall scope; reuse phase clocks for handler timing."""

def prepare_legacy(source):
    pairs=[('void psp_hle_call(uint32_t nid) {',
            'void psp_hle_call(uint32_t nid) {\n    WALL44_SCOPE(W44_HLE_PRE,nid);'),
           ('            g_fn[i]();',
            '            {WALL44_SCOPE(W44_HLE_HANDLER,nid);g_fn[i]();}\n            wall44_scope wall_post __attribute__((cleanup(wall44_leave)))=wall44_enter(W44_HLE_POST,nid);')]
    for before,after in pairs:
        assert source.count(before)==1,before
        source=source.replace(before,after)
    return '#include "wall44.h"\n'+source
def prepare(source):
    pairs=[('void psp_hle_call(uint32_t nid) {',
            'void psp_hle_call(uint32_t nid) {\n    wall44_scope wall_call __attribute__((cleanup(wall44_leave)))=wall44_hle_enter(nid);'),
           ('            const uint64_t work_begin = g_host_work && g_call_depth == 1 ? psp_os_mono_ns() : 0;',
            '            const int measure_work = g_host_work && g_call_depth == 1;'),
           ('            g_fn[i]();',
            '''            const uint64_t handler_begin = wall44_hle_phase(&wall_call,W44_HLE_HANDLER,nid);
            const uint64_t work_begin = measure_work ? (handler_begin ? handler_begin : psp_os_mono_ns()) : 0;
            g_fn[i]();
            const uint64_t handler_end = wall44_hle_phase(&wall_call,W44_HLE_POST,nid);'''),
           ('                g_host_work(nid, psp_os_mono_ns() - work_begin);',
            '                g_host_work(nid, (handler_end ? handler_end : psp_os_mono_ns()) - work_begin);')]
    for before,after in pairs:
        assert source.count(before)==1,before
        source=source.replace(before,after)
    return '#include "wall44.h"\n'+source
