"""Fable A1: native perspective frustum 08974798 (camera_frustum_native.inc).
The .inc text is pasted into the batch before the wrapper; the wrapper calls
it through the non-static sho_camera_frustum_call and runs the generated body
when the camera is not mappable. Interior entries (psp_at_*) are unchanged."""
from pathlib import Path
FUNC = '08974798'
WRAPPER = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (FUNC, FUNC, FUNC)


def prepare(source):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    inc = (Path(__file__).resolve().parent / 'camera_frustum_native.inc').read_text(encoding='utf-8')
    new = ('int sho_camera_frustum_call(uint32_t);\n'
           'void psp_func_%s(void) { PSP_ENTER(0x%su); if (sho_camera_frustum_call(r_a0)) return; '
           'psp_body_%s(0x%su); }' % (FUNC, FUNC, FUNC, FUNC))
    at = source.index(WRAPPER)
    return source[:at] + inc + '\n' + new + source[at + len(WRAPPER):]
