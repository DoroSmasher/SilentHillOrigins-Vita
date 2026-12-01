"""Claude 230 (diagnostic, SHO_IC230=1 builds only): exact executed MIPS
instructions and entries of the hottest truck functions, each separately.

In each selected psp_body_X, after every instruction comment a per-function
counter is incremented; PSP_ENTER counts entries. Exclusive counts (callees
are counted in their own slot). The counting costs a load/add/store per
guest instruction of these functions only, so timing of this build is not
representative; counts are exact. Report: PERF IC230 (ic230.c)."""
import re

# s225on truck profile, 40 hottest generated functions (exclusive share order)
FUNCTIONS = (
    '08863AF0', '08951530', '0886432C', '08955BF0', '08991D30', '0886490C', '088DE724', '08982E6C',
    '0896AC54', '089671D0', '08995EEC', '0893E864', '0898A92C', '089962C8', '0896C8E4', '0899617C',
    '088F5B14', '088F5D1C', '0898A7E4', '0894A5E4', '0896586C', '089487AC', '088FBE78', '088E5FCC',
    '0896A2C0', '08980444', '0896CBE4', '08964C24', '0895AB4C', '089827B0', '0893CBB4', '0894AE10',
    '0897FA28', '08943324', '089CE784', '08967398', '0896AB84', '08969EE8', '088F5998', '08993874',
)
BODY = re.compile(r'static void psp_body_([0-9A-F]{8})\(uint32_t _entry\) \{\n(.*?)\n\}\n', re.S)
COMMENT = re.compile(r'^(\s+/\* [0-9A-F]{8}  \S+[^\n]*\*/)$', re.M)
ENTER = re.compile(r'(PSP_ENTER\(0x[0-9A-F]{8}u\);)')


def prepare(text, found):
    slots = {a: i for i, a in enumerate(FUNCTIONS)}
    hit = False

    def body(m):
        nonlocal hit
        a = m.group(1)
        if a not in slots:
            return m.group(0)
        s = slots[a]
        found.add(a); hit = True
        b = COMMENT.sub(lambda c: c.group(1) + ' sho230_c[%d]++;' % s, m.group(2))
        b = ENTER.sub(lambda e: e.group(1) + ' sho230_enter(%d);' % s, b, count=1)
        return 'static void psp_body_%s(uint32_t _entry) {\n%s\n}\n' % (a, b)

    text = BODY.sub(body, text)
    if hit:
        text = '#include "ic230.h"  /* report from any counted function */\n' + text
    return text
