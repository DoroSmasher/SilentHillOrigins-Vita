"""Claude 228 (R1): guest registers as C locals inside each recompiled body.

The generated code keeps every MIPS GPR (r_xx -> psp_cpu.r[n]) and FPR
(psp_cpu.f[n]) in the global CPU structure, so nearly every guest operation is
a load, the operation and a store, and the compiler cannot keep anything in an
ARM register across a helper call (any call might read or write psp_cpu).

Here, inside one psp_body_XXXXXXXX, the GPRs and FPRs it names live in locals.
The canonical psp_cpu copy is made current again (flush) exactly where
something else can observe or change it, and the locals are re-read (reload)
after that:

* any call that is not a value-only helper: guest functions and entries,
  dispatch, imports/HLE, natives, unknown host functions, psp_unimplemented;
* the probe slow path of a loop back-edge (sho_probe_slow may switch the
  guest thread, which swaps psp_cpu);
* every return and the end of the body.

The entry probe (PSP_ENTER, always the first statement) runs before the locals
are first read. Value-only
helpers (memory accessors, COP1/ALU/VFPU arithmetic) receive and return values
and touch only FCR31, hi/lo and the VFPU state, which stay in psp_cpu. A body
whose text does anything this transform does not understand is left alone
and counted by reason. $zero is never written by the generated code and
psp_cpu.r[0] is always 0, so r_zero becomes the constant 0.
"""
import re

GPR = ['zero', 'at', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3', 't4', 't5', 't6', 't7',
       's0', 's1', 's2', 's3', 's4', 's5', 's6', 's7', 't8', 't9', 'k0', 'k1', 'gp', 'sp', 'fp', 'ra']
GPR_INDEX = {n: i for i, n in enumerate(GPR)}

# Helpers that only take and return values (or touch FCR31/hi/lo/VFPU state,
# which stay in psp_cpu): no flush around them.
PURE = re.compile(r'^(psp_read(8|16|32|_f32)|psp_write(8|16|32|_f32)|'
                  r'sho_sp_r32|sho_sp_rf|sho_w177|sho_wf177|sho_r177|sho_rf177|sho_f177_\w+|'
                  r'sho_fadd68|sho_fsub68|sho_fmul68|sho_region136_\w+|'
                  r'psp_fpu_\w+|psp_f(add|sub|mul|div|cmp|neg_cop1|abs_cop1|sqrt_cop1|32_to_i32|32_to_bits|cr_write)|'
                  r'psp_bits_to_f32|psp_cvt_\w+|psp_s(ll|rl|ra|lt|ltu|eb|eh)|psp_(mult|multu|div|divu|madd|maddu|msub|msubu)|'
                  r'psp_(ext|ins|clz|clo|wsbh|bitrev|min|max)|psp_(lv|sv)_\w+|psp_(mfv|mtv|mfvc|mtvc)|psp_v\w+|'
                  r'memcpy|__builtin_expect|sizeof|'
                  # On the Vita psp_unimplemented is game_fatal (host.c): it never returns, so the
                  # locals need no reload; a fatal report may show stale GPRs (its pc is exact).
                  r'psp_unimplemented)$')
SYNTAX = {'if', 'switch', 'while', 'for', 'return', 'do', 'else', 'case', 'goto',
          'PSP_ENTER', 'PSP_SP_ENTER', 'PSP_SP_CHECK', 'PSP_SP_CALL', 'PSP_MARK', 'PSP_LOOP', 'R1_LOOP', 'R1_FLUSH', 'R1_RELOAD',
          'SHO_TAGV', 'SHO_TAG0', '__typeof__'}
# Bodies carrying other register-level transforms keep their own contracts.
SKIP_MARKS = ('&psp_cpu', 'SHO85_', 'sho_local85', 'psp_cpu.r[', 'local88', 'stack63')

SIG = re.compile(r'^static void psp_body_([0-9A-F]{8})\(uint32_t _entry\) \{\n', re.M)
CALL = re.compile(r'\b([A-Za-z_][A-Za-z0-9_]*)\s*\(')
GREG = re.compile(r'\br_(' + '|'.join(GPR) + r')\b')
FREG = re.compile(r'psp_cpu\.f\[(\d+)\]')

PRELUDE = '''
/* ---- Claude 228 (R1): guest registers in locals (prepare_regs228.py) ---- */
#define R1_LOOP(a) do { if (__builtin_expect(--sho_probe_budget == 0u, 0)) { R1_FLUSH(); sho_probe_slow(a); R1_RELOAD(); } } while (0)
'''


def _match_paren(s, i):
    """s[i] == '(' -> index after its matching ')'."""
    depth = 0
    n = len(s)
    j = i
    in_str = False
    while j < n:
        c = s[j]
        if in_str:
            if c == '\\':
                j += 2
                continue
            if c == '"':
                in_str = False
        elif c == '"':
            in_str = True
        elif c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    return -1


def _body_end(text, start):
    """start: index just after the body's opening '{'. Returns index of its closing '}'."""
    depth = 1
    i = start
    n = len(text)
    in_str = in_comment = False
    while i < n:
        c = text[i]
        if in_comment:
            if c == '*' and text[i + 1:i + 2] == '/':
                in_comment = False
                i += 2
                continue
        elif in_str:
            if c == '\\':
                i += 2
                continue
            if c == '"':
                in_str = False
        elif c == '/' and text[i + 1:i + 2] == '*':
            in_comment = True
            i += 2
            continue
        elif c == '"':
            in_str = True
        elif c == '{':
            depth += 1
        elif c == '}':
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def _strip_comments(code):
    return re.sub(r'/\*.*?\*/', lambda m: ' ' * len(m.group(0)), code, flags=re.S)


def transform_body(body, stats):
    """body: text strictly between the braces. Returns new text or None."""
    for mark in SKIP_MARKS:
        if mark in body:
            stats['skip_' + mark.strip('&[.')] = stats.get('skip_' + mark.strip('&[.'), 0) + 1
            return None
    code = _strip_comments(body)
    em = re.match(r'\s*PSP_ENTER\(0x[0-9A-F]{8}u\);', code)
    if not em:
        stats['skip_no_entry'] = stats.get('skip_no_entry', 0) + 1
        return None
    # Find boundary calls and check their form: a statement "NAME(...);".
    edits = []   # (start, end, kind)
    for m in CALL.finditer(code):
        name = m.group(1)
        if name in SYNTAX or PURE.match(name):
            continue
        if name == 'sho_probe_slow' or name.startswith('SHO_PROBE'):
            stats['skip_probe_inline'] = stats.get('skip_probe_inline', 0) + 1
            return None
        start = m.start()
        paren = code.index('(', m.end() - 1)
        end = _match_paren(code, paren)
        if end < 0:
            stats['skip_parse'] = stats.get('skip_parse', 0) + 1
            return None
        k = end
        while k < len(code) and code[k] in ' \t':
            k += 1
        p = start - 1
        while p >= 0 and code[p] in ' \t\n':
            p -= 1
        prev = code[p] if p >= 0 else '{'
        if code[max(0, p - 3):p + 1] == 'else' and (p < 4 or not (code[p - 4].isalnum() or code[p - 4] == '_')):
            prev = ';'
        if k < len(code) and code[k] == ';' and prev in ';{}:)':
            # "if (c) NAME(...);" has prev ')': fine as a compound statement.
            edits.append((start, k + 1, 'stmt'))
            continue
        # "LHS = NAME(...);" with LHS a register or simple lvalue
        lm = re.search(r'([A-Za-z_][A-Za-z0-9_.\[\]]*)\s*=\s*$', code[:start])
        if lm and k < len(code) and code[k] == ';':
            q = lm.start(1) - 1
            while q >= 0 and code[q] in ' \t\n':
                q -= 1
            if q < 0 or code[q] in ';{}:)':
                edits.append((lm.start(1), k + 1, 'assign:' + lm.group(1)))
                continue
        stats['skip_call_form'] = stats.get('skip_call_form', 0) + 1
        return None
    # Overlapping edits (a call inside another boundary call's arguments) are not expected.
    edits.sort()
    for a, b in zip(edits, edits[1:]):
        if a[1] > b[0]:
            stats['skip_nested'] = stats.get('skip_nested', 0) + 1
            return None
    out = []
    pos = 0
    for start, end, kind in edits:
        out.append(body[pos:start])
        stmt = body[start:end]
        if kind == 'stmt':
            out.append('{ R1_FLUSH(); ' + stmt + ' R1_RELOAD(); }')
        else:
            lhs = kind.split(':', 1)[1]
            rhs = stmt[stmt.index('=', len(lhs)) + 1:].rstrip()[:-1]
            out.append('{ R1_FLUSH(); __typeof__(' + lhs + ') r1_value = ' + rhs.strip() + '; R1_RELOAD(); ' + lhs + ' = r1_value; }')
        pos = end
    out.append(body[pos:])
    new = ''.join(out)
    new = re.sub(r'\breturn;', '{ R1_FLUSH(); return; }', new)
    new = re.sub(r'\bPSP_LOOP\(', 'R1_LOOP(', new)
    # registers -> locals
    used_g = sorted({m.group(1) for m in GREG.finditer(_strip_comments(new))} - {'zero'}, key=GPR_INDEX.get)
    used_f = sorted({int(m.group(1)) for m in FREG.finditer(_strip_comments(new))})
    if not used_g and not used_f:
        stats['skip_no_registers'] = stats.get('skip_no_registers', 0) + 1
        return None
    def code_sub(pattern, repl, s):
        # substitute outside comments only
        parts = re.split(r'(/\*.*?\*/)', s, flags=re.S)
        return ''.join(p if p.startswith('/*') else re.sub(pattern, repl, p) for p in parts)
    new = code_sub(r'\br_zero\b', '0u', new)
    new = code_sub(GREG, lambda m: 'R_' + m.group(1), new)
    new = code_sub(FREG, lambda m: 'F_' + m.group(1), new)
    plain = _strip_comments(new)
    assigned_g = [g for g in used_g if re.search(r'\bR_' + g + r'\s*([-+*/%&|^]|<<|>>)?=(?!=)', plain) or
                  re.search(r'(\+\+|--)\s*R_' + g + r'\b|\bR_' + g + r'\s*(\+\+|--)', plain)]
    assigned_f = [f for f in used_f if re.search(r'\bF_' + str(f) + r'\s*([-+*/]|)?=(?!=)', plain)]
    decl = []
    if used_g:
        decl.append('uint32_t ' + ', '.join('R_%s = psp_cpu.r[%d]' % (g, GPR_INDEX[g]) for g in used_g) + ';')
    if used_f:
        decl.append('float ' + ', '.join('F_%d = psp_cpu.f[%d]' % (f, f) for f in used_f) + ';')
    flush = ' '.join(['psp_cpu.r[%d] = R_%s;' % (GPR_INDEX[g], g) for g in assigned_g] +
                     ['psp_cpu.f[%d] = F_%d;' % (f, f) for f in assigned_f])
    reload = ' '.join(['R_%s = psp_cpu.r[%d];' % (g, GPR_INDEX[g]) for g in used_g] +
                      ['F_%d = psp_cpu.f[%d];' % (f, f) for f in used_f])
    entry = re.match(r'\s*PSP_ENTER\(0x[0-9A-F]{8}u\);', new).end()
    new = new[:entry] + '\n    ' + ' '.join(decl) + new[entry:]
    new = new.rstrip() + '\n    R1_FLUSH();\n'
    macros = ('#define R1_FLUSH() do { ' + flush + ' } while (0)\n'
              '#define R1_RELOAD() do { ' + reload + ' } while (0)\n')
    stats['transformed'] = stats.get('transformed', 0) + 1
    stats['boundary_calls'] = stats.get('boundary_calls', 0) + len(edits)
    return macros, new


def prepare(text):
    """Whole lean batch text -> (text, stats)."""
    stats = {}
    out = []
    pos = 0
    for m in SIG.finditer(text):
        if m.start() < pos:
            continue
        open_end = m.end()
        close = _body_end(text, open_end)
        if close < 0:
            stats['skip_unbalanced'] = stats.get('skip_unbalanced', 0) + 1
            continue
        body = text[open_end:close]
        res = transform_body(body, stats)
        out.append(text[pos:m.start()])
        if res is None:
            out.append(text[m.start():close + 1])
        else:
            macros, new = res
            out.append(macros + text[m.start():open_end] + new + '}\n#undef R1_FLUSH\n#undef R1_RELOAD')
        pos = close + 1
    out.append(text[pos:])
    s = ''.join(out)
    if stats.get('transformed'):
        # after the lean prelude (SHO_PROBE / sho_probe_budget are declared there)
        anchor = '#define PSP_LOOP(a)  SHO_PROBE(a)\n'
        if anchor in s:
            s = s.replace(anchor, anchor + PRELUDE, 1)
        else:
            s = PRELUDE + s
    return s, stats


if __name__ == '__main__':
    import sys, json
    src = open(sys.argv[1], encoding='utf-8').read()
    out, st = prepare(src)
    if len(sys.argv) > 2:
        open(sys.argv[2], 'w', encoding='utf-8').write(out)
    print(json.dumps(st))
