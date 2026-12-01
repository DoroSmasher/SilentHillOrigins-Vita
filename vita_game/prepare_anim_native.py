"""Fable fab32: native 088E4CB4 (animation clip decompression) and 088FA2D0
(sqrtf); see anim_native.inc. The .inc text is pasted into the batch, so a
change to it rebuilds the batch. Applied to every batch: each wrapper occurs
once in the whole program, the helpers once per batch that has one."""
from pathlib import Path
WRAPPERS = {
    'void psp_func_088E4CB4(void) { psp_body_088E4CB4(0x088E4CB4u); }':
        'void psp_func_088E4CB4(void) { if (an_decode()) { an_count(0); return; } an_count(1); psp_body_088E4CB4(0x088E4CB4u); }',
    'void psp_func_088FA2D0(void) { psp_body_088FA2D0(0x088FA2D0u); }':
        'void psp_func_088FA2D0(void) { if (an_sqrtf()) return; psp_body_088FA2D0(0x088FA2D0u); }',
}
def prepare(source, shadow=False):
    hits = [w for w in WRAPPERS if w in source]
    if not hits:
        return source
    inc = (Path(__file__).resolve().parent / 'anim_native.inc').read_text(encoding='utf-8')
    first = min(source.index(w) for w in hits)
    if any('088E4CB4' in w for w in hits):
        inc = '#define SHO_ANIM_HAS_E4CB4 1' + chr(10) + inc
    if any('088FA2D0' in w for w in hits):
        inc = '#define SHO_ANIM_HAS_FA2D0 1' + chr(10) + inc
    if shadow:
        inc = '#define SHO_ANIM_NATIVE_SHADOW 1' + chr(10) + inc
    source = source[:first] + inc + '\n' + source[first:]
    for w in hits:
        assert source.count(w) == 1
        new = WRAPPERS[w]
        if shadow and '088E4CB4' in w:
            new = 'void psp_func_088E4CB4(void) { an_shadow_088E4CB4(); }'
        if shadow and '088FA2D0' in w:
            new = 'void psp_func_088FA2D0(void) { an_shadow_088FA2D0(); }'
        source = source.replace(w, new)
    return source
