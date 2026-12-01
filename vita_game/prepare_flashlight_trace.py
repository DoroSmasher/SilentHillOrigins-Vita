"""Observe frozen GE state at PRIM/transfer; use its actual control flow."""
from pathlib import Path
HERE=Path(__file__).resolve().parent


def prepare(source, *, replay=False):
    # Declare hooks before draw/transfer; implementation follows all state/types.
    source='#include "flashlight_trace.h"\nstatic void flashlight_draw(unsigned,unsigned);\nstatic void flashlight_transfer(void);\nstatic unsigned flashlight_command_address,flashlight_list_address;\n'+source
    anchor='static void run_list_render(void *opaque) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n    unsigned flashlight_walk_scope __attribute__((cleanup(flashlight_trace_leave)))=0;flashlight_trace_enter();',1)
    old='        uint32_t cmd  = word >> 24;'
    assert source.count(old)==1
    source=source.replace(old,'        flashlight_command_address=q->list;flashlight_list_address=q->origin;\n'+old,1)
    old='static void draw_prim(uint32_t type, uint32_t count) {'
    assert source.count(old)==1
    source=source.replace(old,old+'\n    flashlight_draw(type,count);'+('return;' if replay else ''),1)
    old='static void do_block_transfer(void) {'
    assert source.count(old)==1
    source=source.replace(old,old+'\n    flashlight_transfer();'+('return;' if replay else ''),1)
    # BBOX and the actual interpreter still determine list control flow. Do not
    # pretend rasterization or transfer-produced texels are evaluated here.
    return source+'\n'+(HERE/'flashlight_trace.inc').read_text()


def memory(source):
    anchor='void psp_mem_mark_write(uint32_t addr, uint32_t size) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n    flashlight_trace_write(addr,size);',1)
    anchor='static void *profile_ptr(uint32_t addr,uint32_t size,int kind){'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n    flashlight_trace_access(addr,size,kind);',1)
    return '#include "flashlight_trace.h"\n'+source
