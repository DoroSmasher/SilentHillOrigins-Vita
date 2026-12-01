"""Claude 305: route 088F932C (cosf) and 088F9568 (sinf) to the native
vita_game/trig305.inc. A declined call (|x| > 0x43490F80) runs the
generated body. Proof: vita_game/tests/trig305_shadow_lockstep.py."""
from pathlib import Path

NATIVE = {
    '088F932C': ('cos', 't305_cos'),
    '088F9568': ('sin', 't305_sin'),
}
WRAP = r'''
uint64_t sho_trig305_{name}[2];
void psp_func_{a}(void) {{
    PSP_ENTER(0x{a}u);
    float r;
    if ({fn}(psp_cpu.f[12], &r)) {{ psp_cpu.f[0] = r; sho_trig305_{name}[0]++; }}
    else {{ sho_trig305_{name}[1]++; psp_body_{a}(0x{a}u); }}
}}
'''


# P83 (Claude, 2026-10-31): cosf/sinf as C (newlib), f12 -> f0. The game
# reads only the result; fcr31 cause bits and the generated temporaries are
# not outputs of these leaves. SHO_TRIG_SEMANTIC=1.
SEMANTIC = r'''
float cosf(float), sinf(float);
uint64_t sho_trig305_{name}[2];
void psp_func_{a}(void) {{ psp_cpu.f[0] = {libm}(psp_cpu.f[12]); sho_trig305_{name}[0]++; }}   /* P83 */
'''


def prepare(source, wrap=WRAP, prefix=''):
    import os
    if os.environ.get('SHO_TRIG_SEMANTIC') == '1' and wrap is WRAP:
        for a, (name, fn) in NATIVE.items():
            w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
            if w in source:
                assert source.count(w) == 1, a
                source = source.replace(w, SEMANTIC.format(a=a, name=name, libm=name + 'f'))
        return source
    inc = (Path(__file__).resolve().parent / 'trig305.inc').read_text()
    for a, (name, fn) in NATIVE.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if w in source:
            assert source.count(w) == 1, a
            # In place of the wrapper: the batch splitter keeps it beside the static body.
            source = source.replace(w, '\n' + prefix + inc + wrap.format(a=a, name=name, fn=fn))
    return source
