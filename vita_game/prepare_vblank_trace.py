"""Read-only deadline/caller tracing in a private generated display.c copy."""
BEGIN='    const uint64_t target = psp_clock_next_frame();'
AFTER='    psp_clock_advance_to(target);'
HOOK='    sho82_vblank_scope vblank_trace=sho82_vblank_enter(psp_cpu.pc,target,psp_clock_peek());'
END='    sho82_vblank_leave(&vblank_trace,psp_clock_peek());'

def prepare(source):
 assert source.count(BEGIN)==source.count(AFTER)==1
 return '#include "fn82.h"\n'+source.replace(BEGIN,BEGIN+'\n'+HOOK,1).replace(AFTER,AFTER+'\n'+END,1)

def strip(source):
 return source.removeprefix('#include "fn82.h"\n').replace('\n'+HOOK,'').replace('\n'+END,'')
