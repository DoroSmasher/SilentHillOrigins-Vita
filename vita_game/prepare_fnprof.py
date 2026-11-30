"""FNPROF (2026-11-18, diagnostic, SHO_FNPROF=1): every call statement of the generated
game code pushes its callee on the guest thread's call stack (fnprof.h).

Applied after every other transform of a lean batch (they anchor on exact call lines).
A call statement `psp_func_XXXXXXXX();` or `psp_import_XXXXXXXX();` becomes
`{ SHO_FP_IN(0xXXXXXXXXu); psp_func_XXXXXXXX(); SHO_FP_OUT(); }`: one statement again,
so it stays correct after `if (...)` / `else`. Definitions and declarations (`(void)`)
do not match. psp_dispatch is wrapped where it is defined (dispatch_source below), so its
call sites are not touched here.
"""
import re

CALL = re.compile(r'(?<![\w.>])(psp_(?:func|import)_([0-9A-F]{8})\(\);)')
HEADER = '#include "fnprof.h"\n'


def batch(text):
    out, n = CALL.subn(lambda m: '{ SHO_FP_IN(0x%su); %s SHO_FP_OUT(); }' % (m.group(2), m.group(1)), text)
    # the header before anything else (split_lean copies the text before the first body into every part)
    return HEADER + out, n


def dispatch_source(text):
    """runtime dispatch.c: psp_dispatch(addr) runs inside a push / pop of addr"""
    head = 'void psp_dispatch(uint32_t addr) {'
    assert text.count(head) == 1, 'psp_dispatch definition'
    text = text.replace(head, 'static void psp_dispatch_fp(uint32_t addr) {')
    return text + ('\n/* FNPROF (prepare_fnprof.py) */\n'
                   'void sho_fp_in_call(uint32_t a);\nvoid sho_fp_out_call(void);\n'
                   'void psp_dispatch(uint32_t addr) { sho_fp_in_call(addr); psp_dispatch_fp(addr); sho_fp_out_call(); }\n')


if __name__ == '__main__':
    # self-check on the shapes the generated code has (bringup/vita-game/<label>/generated)
    sample = '\n'.join([
        '    { uint32_t _spc = r_sp; psp_func_088FDFB8(); sho_prof_fn = 0x088D8BF0u; PSP_SP_CALL(0x088FDFB8u, _spc, r_sp); }',
        '    { uint32_t _spc = r_sp; if(!sho_flash293_skip(0x08880008u))psp_func_08880008(); sho_prof_fn = 0x08880834u; }',
        '    if (on) psp_func_0896B728(); else psp_func_08952074();',
        '    psp_import_089DA698(); sho_prof_fn = 0x088D9500u;',
        'void psp_func_088D8BF0(void) { psp_body_088D8BF0(0x088D8BF0u); }',
        'void psp_func_088D8BF0(void);',
        '    psp_dispatch(_target); sho_prof_fn = 0x088D96B0u; }',
    ])
    out, n = batch(sample)
    print(out)
    assert n == 5, n
    assert 'if(!sho_flash293_skip(0x08880008u)){ SHO_FP_IN(0x08880008u); psp_func_08880008(); SHO_FP_OUT(); }' in out
    assert 'if (on) { SHO_FP_IN(0x0896B728u); psp_func_0896B728(); SHO_FP_OUT(); } else { SHO_FP_IN(0x08952074u)' in out
    assert 'void psp_func_088D8BF0(void) { psp_body_088D8BF0(0x088D8BF0u); }' in out
    print('PREPARE_FNPROF SELFTEST PASS')
