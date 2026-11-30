"""Fable fab38: native name lookup 0897A790 / 0897AF1C (name_lookup_native.inc).
The .inc text is pasted into the batch before the first wrapper; the wrappers
call it through the non-static sho_nl_call, so a later split of the batch keeps
working. shadow=True (desktop proof) runs the original after the native result
and compares v0."""
from pathlib import Path
FUNCS = ['0897A790', '0897AF1C']   # sho_nl_call order
def prepare(source, shadow=False):
    wrappers = {a: 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (a, a, a) for a in FUNCS}
    hits = [a for a in FUNCS if wrappers[a] in source]
    if not hits:
        return source
    assert len(hits) == len(FUNCS), hits
    inc = (Path(__file__).resolve().parent / 'name_lookup_native.inc').read_text(encoding='utf-8')
    if shadow:
        inc = '#define SHO_NAME_LOOKUP_SHADOW 1' + chr(10) + inc
    first = min(source.index(wrappers[a]) for a in hits)
    source = source[:first] + inc + chr(10) + source[first:]
    for k, a in enumerate(FUNCS):
        assert source.count(wrappers[a]) == 1
        if shadow:
            new = ('void sho_nl_shadow(unsigned, void (*)(void));' + chr(10) +
                   'static void nl_orig_%s(void) { psp_body_%s(0x%su); }' % (a, a, a) + chr(10) +
                   'void psp_func_%s(void) { sho_nl_shadow(%d, nl_orig_%s); }' % (a, k, a))
        else:
            new = 'int sho_nl_call(unsigned);' + chr(10) + 'void psp_func_%s(void) { if (sho_nl_call(%d)) return; psp_body_%s(0x%su); }' % (a, k, a, a)
        source = source.replace(wrappers[a], new)
    return source
