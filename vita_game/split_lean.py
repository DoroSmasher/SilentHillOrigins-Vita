"""Split a prepared lean batch into several translation units for parallel
compilation (build time, not code: every function body is unchanged).

GCC's time on one batch grows faster than its size: batch-036 (30k guest
instructions) alone took ~11 of a 12-minute rebuild, while its three pieces
compiled in 100 s / 231 s / 88 s in parallel. Batches are cut at function
sections ("/* ---... * psp_func_XXXXXXXX  --  N instructions"), greedily up to
MAX_INSNS guest instructions per part; a single larger function gets its own
part. Every part keeps the full prelude and declares the psp_func_/psp_at_
symbols it references (bodies stay static to their own section). Whatever
follows the last section (e.g. psp_recomp_register) stays with it."""
import re

SEP = '/* ---------------------------------------------------------------\n * psp_func_'
HEADER = re.compile(r'^([0-9A-F]{8})  --  (\d+) instructions')
SYMBOLS = re.compile(r'\b(psp_(?:func|at)_[0-9A-F]{8})\b')
MAX_INSNS = 6000


def split(text, max_insns=MAX_INSNS):
    first = text.find(SEP)
    if first < 0:
        return [text]
    prelude, sections = text[:first], text[first:].split(SEP)[1:]
    sizes = []
    for s in sections:
        m = HEADER.match(s)
        sizes.append(int(m.group(2)) if m else 0)
    if sum(sizes) <= max_insns:
        return [text]
    groups, cur, cur_n = [], [], 0
    for s, n in zip(sections, sizes):
        if cur and cur_n + n > max_insns:
            groups.append(cur); cur, cur_n = [], 0
        cur.append(s); cur_n += n
    if cur:
        groups.append(cur)
    parts = []
    for g in groups:
        body = SEP + SEP.join(g)
        decl = ''.join('void %s(void);\n' % name for name in sorted(set(SYMBOLS.findall(body))))
        parts.append(prelude + '/* split_lean: part declarations */\n' + decl + body)
    return parts
