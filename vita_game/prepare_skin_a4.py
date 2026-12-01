"""Fable A4: native skin palette 08951530 and skin vertex pack 08955BF0 (skin_a4.inc).

The .inc text goes into the batch prelude (before the first function section,
so every split_lean part has it). Each wrapper gets `if (a4_X()) return;` in
front of whatever it already does (08951530: the sk2 memo or the plain body;
08955BF0: guest134's private pack chain with skin238, or the plain body), so
those stay the fallback. Apply after prepare_palette_memo and prepare_guest134.
Env SHO_A4_PALETTE_NATIVE=0 / SHO_A4_PACK_NATIVE=0 compile a path out."""
import os
import re
from pathlib import Path

SEP = '/* ---------------------------------------------------------------\n * psp_func_'
NAMES = {'08951530': 'a4_08951530', '08955BF0': 'a4_08955BF0'}


def prepare(source):
    hits = 0
    for address, entry in NAMES.items():
        pattern = re.compile(r'^void psp_func_%s\(void\) \{' % address, re.M)
        found = pattern.findall(source)
        if not found:
            continue
        assert len(found) == 1, address
        source = pattern.sub(lambda m: m.group(0) + ' if (%s()) return;' % entry, source, count=1)
        hits += 1
    if not hits:
        return source
    head = ''
    for gate in ('SHO_A4_PALETTE_NATIVE', 'SHO_A4_PACK_NATIVE'):
        if os.environ.get(gate, '1') == '0':
            head += '#define %s 0\n' % gate
    inc = (Path(__file__).resolve().parent / 'skin_a4.inc').read_text(encoding='utf-8')
    first = source.find(SEP)
    assert first >= 0
    return source[:first] + head + inc + '\n' + source[first:]
