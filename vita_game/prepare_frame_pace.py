"""fab44: 08982FCC shows a waiting frame at once instead of waiting for the
display thread's vblank (frame_pace.inc). Gate SHO_FRAME_PACE (default 1).
SHO_FIX_PACE_WAKE: the hook runs after the body and the display thread 089830B8
records its uid, so the game thread can end its vblank wait."""
from pathlib import Path
FUNC = '08982FCC'
WRAPPER = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (FUNC, FUNC, FUNC)
DISPLAY = 'void psp_func_089830B8(void) { psp_body_089830B8(0x089830B8u); }'


def prepare(source):
    if DISPLAY in source:
        assert source.count(DISPLAY) == 1
        source = source.replace(DISPLAY, 'extern volatile uint32_t sho_pace_display_uid;\nuint32_t psp_sched_current(void);\n'
                                'void psp_func_089830B8(void) { sho_pace_display_uid = psp_sched_current(); psp_body_089830B8(0x089830B8u); }')
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    inc = (Path(__file__).resolve().parent / 'frame_pace.inc').read_text(encoding='utf-8')
    new = 'void psp_func_%s(void) { sho_pace_before_08982FCC(); psp_body_%s(0x%su); sho_pace_after_08982FCC(); }' % (FUNC, FUNC, FUNC)
    at = source.index(WRAPPER)
    return source[:at] + inc + '\n' + new + source[at + len(WRAPPER):]
