"""Fable fab32: native string functions of the game's libc (libc_native.inc).
The .inc text is pasted into the batch (batch-025), so a change to it
rebuilds the batch. shadow=True (desktop proof) runs the original after the
native result and compares v0 and the written bytes."""
from pathlib import Path
FUNCS = ['088FDE68', '088FDC20', '088FDD6C', '088FDBA0', '088FE054', '088FDFB8']   # ln_call order
def prepare(source, shadow=False):
    wrappers = {a: 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (a, a, a) for a in FUNCS}
    hits = [a for a in FUNCS if wrappers[a] in source]
    if not hits:
        return source
    assert len(hits) == len(FUNCS), hits
    inc = (Path(__file__).resolve().parent / 'libc_native.inc').read_text(encoding='utf-8')
    if shadow:
        inc = '#define SHO_LIBC_NATIVE_SHADOW 1' + chr(10) + inc
    first = min(source.index(wrappers[a]) for a in hits)
    source = source[:first] + inc + chr(10) + source[first:]
    for k, a in enumerate(FUNCS):
        assert source.count(wrappers[a]) == 1
        if shadow:
            new = 'static void ln_orig_%s(void) { psp_body_%s(0x%su); }\nvoid psp_func_%s(void) { ln_shadow(%d, ln_orig_%s); }' % (a, a, a, a, k, a)
        else:
            new = 'void psp_func_%s(void) { if (ln_call(%d)) return; psp_body_%s(0x%su); }' % (a, k, a, a)
        source = source.replace(wrappers[a], new.replace(chr(92) + 'n', chr(10)))
    return source
