"""Matched Vita bookkeeping on the frozen P222 desktop runtime."""
from pathlib import Path
import importlib.util
ROOT=Path(__file__).resolve().parent
def old_wall():
    p=ROOT/'tests/hle_inputs/prepare_hle_wall.py'
    spec=importlib.util.spec_from_file_location('hle_wall_baseline',p);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
    return m.prepare
def prepare(name,source,native):
    import prepare_hle_overhead as fast
    if name=='hle.c':
        from prepare_hle157 import prepare_hle
        if native:
            from prepare_hle_wall import prepare as wall
        else:wall=old_wall()
        source=wall(prepare_hle(source))
        if native:source=fast.hle(source)
    elif name=='sched.c':
        from prepare_scheduler import prepare
        source=prepare(source)
        if native:source=fast.scheduler(source)
    elif name=='interrupt.c':
        from prepare_interrupt import prepare
        source=prepare(source)
    elif native and name=='display.c':source=fast.display(source)
    elif native and name=='ktimer.c':source=fast.timer(source)
    return instrument(name,source)
def instrument(name,source):
    def entry(signature,metric):
        nonlocal source
        assert source.count(signature)==1,(name,signature)
        source=source.replace(signature,signature+'\n    hle_profile_note('+metric+');',1)
    if name=='hle.c':
        signature='void psp_hle_call(uint32_t nid) {'
        source=source.replace(signature,signature+'\n    hle_profile_scope hle_sample __attribute__((cleanup(hle_profile_leave)));\n    hle_profile_enter(&hle_sample,nid);',1)
        anchor='static _Thread_local unsigned g_call_depth;'
        assert anchor in source
        source=source.replace(anchor,anchor+'\nstatic unsigned *hle_depth_address(void){hle_profile_note(HLE_TLS_DEPTH);return &g_call_depth;}\n#define g_call_depth (*hle_depth_address())',1)
        entry('static inline int h157_find(uint32_t nid) {','HLE_NID')
        source=source.replace('return h157_cache[h].idx1 - 1;', '{hle_profile_note(HLE_NID_HIT);return h157_cache[h].idx1 - 1;}')
        source=source.replace('if (g_entry[i].nid == nid) { h157_cache', 'if ((hle_profile_note(HLE_NID_SCAN),g_entry[i].nid == nid)) { h157_cache')
    elif name=='os.c':
        # Windows/POSIX alternatives both appear in the source, only one builds.
        source=source.replace('uint64_t psp_os_mono_ns(void) {','uint64_t psp_os_mono_ns(void) {\n    hle_profile_note(HLE_CLOCK);')
    elif name=='clock.c':
        entry('void psp_clock_tick(void) {','HLE_CLOCK_TICK');entry('uint64_t psp_clock_read(void) {','HLE_CLOCK_READ')
    elif name=='sched.c':
        anchor='static PSP_THREAD_LOCAL int g_self = MAIN_SLOT;'
        assert anchor in source
        source=source.replace(anchor,anchor+'\nstatic int *hle_self_address(void){hle_profile_note(HLE_TLS_SELF);return &g_self;}\n#define g_self (*hle_self_address())',1)
        entry('void psp_sched_tick(void) {','HLE_SCHED');entry('static int pick_locked(void) {','HLE_PICK')
        entry(('static int' if 'static int expire_locked' in source else 'static void')+' expire_locked(uint64_t now) {','HLE_EXPIRE')
    elif name=='ge.c':entry('void psp_ge_tick(void) {','HLE_GE')
    elif name=='display.c':
        entry('void psp_display_tick(void) {','HLE_DISPLAY')
        needle='    const uint64_t boundary = '
        start=source.index('void psp_display_tick(void) {');i=source.index(needle,start)
        source=source[:i]+'    hle_profile_note(HLE_DISPLAY_FULL);\n'+source[i:]
    elif name=='interrupt.c':entry('void psp_interrupt_run_pending(void) {','HLE_INTERRUPT')
    elif name=='ktimer.c':
        entry('void psp_ktimer_tick(void) {','HLE_TIMER')
        start=source.index('static int fire_due(void) {');i=source.index('    for (int i = 0; i < MAX_ALARMS; i++) {',start)
        source=source[:i]+'    hle_profile_note(HLE_TIMER_FULL);\n'+source[i:]
    return '#include "hle_profile.h"\n'+source
