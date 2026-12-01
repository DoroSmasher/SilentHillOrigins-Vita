"""Claude 229 (M1): inline COP1 add/sub/mul fast path (fpu229.h).

Rewrites exactly the generated pair
    X = psp_fadd(A, B);
    if (psp_fpu_trap_pending()) psp_unimplemented(PC, "FPU exception");
into X = sho_f229(0, A, B, PC); (sub 1, mul 2). Any other form, including
the region136 forms whose trap check publishes locals first, is left alone.
"""
import re

OPS = {'psp_fadd': 0, 'psp_fsub': 1, 'psp_fmul': 2}
PAIR = re.compile(
    r'^(?P<ind>[ \t]*)(?P<dst>[A-Za-z_][\w.\[\]]*) = (?P<op>psp_fadd|psp_fsub|psp_fmul)\('
    r'(?P<a>[A-Za-z_][\w.\[\]]*), (?P<b>[A-Za-z_][\w.\[\]]*)\);\n'
    r'[ \t]*if \(psp_fpu_trap_pending\(\)\) psp_unimplemented\((?P<pc>0x[0-9A-Fa-f]+u), "FPU exception"\);\n',
    re.M)


def prepare(text):
    n = 0

    def sub(m):
        nonlocal n
        n += 1
        return '%s%s = sho_f229(%d, %s, %s, %s);\n' % (
            m['ind'], m['dst'], OPS[m['op']], m['a'], m['b'], m['pc'])

    text = PAIR.sub(sub, text)
    if n:
        text = '#include "fpu229.h"\n' + text
    return text, {'fpu229_inline': n}
