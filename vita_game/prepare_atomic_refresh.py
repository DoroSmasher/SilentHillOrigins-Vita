"""Fable A3: native 0896C14C, the standard atomic pipeline's pre-light step
(reinstance when the geometry was locked, morph-target interpolation), in
atomic_refresh_native.inc. The .inc text is pasted into the batch just before
the wrapper, which calls the non-static sho_ar_0896C14C, so a later split of
the batch keeps working; when it declines (an unmapped object) the original
body runs."""
import os
from pathlib import Path
ADDR = '0896C14C'
WRAPPER = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (ADDR, ADDR, ADDR)
def prepare(source):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    inc = (Path(__file__).resolve().parent / 'atomic_refresh_native.inc').read_text(encoding='utf-8')
    new = (inc + '\n' + 'void psp_func_%s(void) { if (sho_ar_%s()) return; psp_body_%s(0x%su); }' % (ADDR, ADDR, ADDR, ADDR))
    if os.environ.get('SHO_VRW') == '1':
        # vrw27 (VRW24 audit 2.1): the Vita RenderWare driver is told the entry
        # where this step actually wrote it: after the reinstance callback and after the morph
        # interpolation ran (SHO_AR_WROTE in atomic_refresh_native.inc). Nothing predicts the step's
        # branches any more (vrw20's vrw_game_refresh_dirty is gone). When the native step declines
        # and the original body runs, the entry is reported after it unconditionally (a spare
        # report costs one hash check of its meshes). prepare_vrw.py counts that call.
        new = ('#include <stdint.h>\nint vrw_game_res_changed(uint32_t entry);\n#define SHO_AR_WROTE(entry) ((void)vrw_game_res_changed(entry))\n' + inc + '\n'
               'void psp_func_%s(void) { const uint32_t vrw_entry = r_a1;'
               ' if (!sho_ar_%s()) { psp_body_%s(0x%su); (void)vrw_game_res_changed(vrw_entry); } }' % (ADDR, ADDR, ADDR, ADDR))
    return source.replace(WRAPPER, new)
