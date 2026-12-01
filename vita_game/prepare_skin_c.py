"""Fable fab34 group C: native skinned-atomic render callback 0896E108, the
matrix-stack flush 0898A534 and push/pop 0898A1E8/0898A8EC, the render-state
flush 0897E100, per-atomic lighting 0896E3E0 / 08969EE8 / 0896A2C0, MatFX
render 0894DF94 and the skin getters 08950E10 / 08950CD4 (skin_c.inc).

Each wrapper `void psp_func_X(void) {[prefix] psp_body_X(0xXu); }` (a prefix
such as ngu's MatFX header hook is kept) becomes the native body with the
original as fallback. The .inc text is pasted into the batch, so a change to
it rebuilds the batch. Shadow mode (desktop proof): see skin_c.inc."""
import re
from pathlib import Path
# address -> (index in skin_c.inc, returns v0)
TARGETS = {
    '0896E108': ('SCN_E108', 1), '0898A534': ('SCN_A534', 0), '0897E100': ('SCN_E100', 0),
    '0896E3E0': ('SCN_E3E0', 0), '08969EE8': ('SCN_9EE8', 1), '0894DF94': ('SCN_DF94', 0),
    '0898A1E8': ('SCN_A1E8', 0), '0898A8EC': ('SCN_A8EC', 0), '08950E10': ('SCN_0E10', 1),
    '08950CD4': ('SCN_0CD4', 1), '0896A2C0': ('SCN_A2C0', 1),
}
OWNER = '0898A534'
# 0894DF94 (MatFX) never ran in the route or zone 199 shadow runs: live only with SHO_SKIN_C_DF94=1.
import os
UNPROVEN = {'0894DF94'}
def prepare(source, shadow=False, skip=0):
    hits = []
    for a, (idx, value) in TARGETS.items():
        if not shadow and a in UNPROVEN and os.environ.get('SHO_SKIN_C_DF94') != '1':
            continue
        pattern = re.compile(r'void psp_func_%s\(void\) \{([^\n{}]*?) psp_body_%s\(0x%su\);([^\n{}]*?)\}' % (a, a, a))
        found = list(pattern.finditer(source))
        assert len(found) <= 1, a
        if found:
            hits.append((found[0].start(), a, idx, value, found[0]))
    if not hits:
        return source
    hits.sort()
    inc = (Path(__file__).resolve().parent / 'skin_c.inc').read_text(encoding='utf-8')
    head = ''
    if shadow:
        head += '#define SHO_FIX_SCN_DEAD_GE 0\n#define SHO_FIX_SCN_HOST 0\n'   # street-fix: the proof compares GE words
        head += '#define SHO_SKIN_C_SHADOW 1\n#define SCN_SHADOW_SKIP %uu\n' % skip
    if any(h[1] == OWNER for h in hits):
        head += '#define SCN_OWNER 1\n'
    out, at = [], 0
    for start, a, idx, value, m in hits:
        out.append(source[at:start])
        new = ('static void scn_orig_%s(void) { psp_body_%s(0x%su); }\n'
               'void psp_func_%s(void) {%s SCN_WRAP(%s, scn_%s, scn_orig_%s, %d);%s}') % (a, a, a, a, m.group(1), idx, a, a, value, m.group(2) or ' ')
        out.append(new)
        at = m.end()
    out.append(source[at:])
    text = ''.join(out)
    # into the batch prelude, before the first function section, so every
    # split_lean part of the batch has the (static) helpers
    first = text.find('/* ---------------------------------------------------------------\n * psp_func_')
    assert first >= 0
    return text[:first] + head + inc + '\n' + text[first:]
