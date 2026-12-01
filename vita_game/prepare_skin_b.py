"""Fable fab34 group B: native MatFX skinned-atomic render body (skin_b.inc).

08951FFC, 08952074, 0894E588, 0894D7FC, 0894D6C0, 089675A4, 089675C0,
08967684, 08967398, 089671D0, 08982578. The .inc text goes into the batch
prelude (before the first function section, so every split_lean part has
it); in each of these wrappers the call of the original body becomes
`if (!skb_X()) psp_body_X(..);`, whatever else the wrapper already does
(ngu's ngu_rw_material / ngu_rw_mesh_header prefixes stay first). Native code
calls everything through psp_func_ wrappers, so group C's 089675A4 call gets
this port through the wrapper. Apply after prepare_ngu. shadow=True (desktop
proof, tests/skin_b_shadow_lockstep.py) runs native and original on the same
state and compares (skin_b.inc, SHO_SKIN_B_SHADOW)."""
import os
import re
from pathlib import Path

FUNCS = ['08951FFC', '08952074', '0894E588', '0894D7FC', '0894D6C0', '089675A4',
         '089675C0', '08967684', '08967398', '089671D0', '08982578']
SHADOW_ID = {a: 'SKB_F_' + n for a, n in zip(FUNCS, ['FFC', '074', '588', '7FC', '6C0', '5A4', '5C0', '684', '398', '1D0', '578'])}
SEP = '/* ---------------------------------------------------------------\n * psp_func_'
E6C = '08982E6C'
# Fable street-fix: 0894DF94 is part of the native MatFX atomic (skin_b.inc,
# SHO_FIX_SKB_ATOMIC; with it 0 skb_0894DF94 declines and the original runs).
# ngu's header prefix stays first. Not in the shadow build: no proof exists.
PLAIN = '0894DF94'
# The proofs compare GE words and the old call order.
SHADOW_OFF = ('SHO_FIX_SKB_TAGS', 'SHO_FIX_SKB_DEAD_GE', 'SHO_FIX_SKB_HOST', 'SHO_FIX_SKB_ATOMIC')


def _wrapper(source, a):
    m = re.search(r'^void psp_func_%s\(void\) \{.*\}$' % a, source, re.M)
    if not m:
        return None
    line = m.group(0)
    call = 'psp_body_%s(0x%su);' % (a, a)
    return (m, line) if line.count(call) == 1 else None


def prepare(source, shadow=False):
    hits = [a for a in FUNCS + ([] if shadow else [PLAIN]) if _wrapper(source, a)]
    e6c = shadow and _wrapper(source, E6C) is not None
    if not hits and not e6c:
        return source
    for a in hits + ([E6C] if e6c else []):
        m, line = _wrapper(source, a)
        call = 'psp_body_%s(0x%su);' % (a, a)
        if a == E6C:
            new = line.replace(call, 'if (skb_mode == 1) { skb_e6c_native(); return; } '
                               '{ const int skb_on = skb_e6c_pre(); const int skb_cond = !skb_r32(0x08D8BA40u) && !skb_r32(0x08D8BAD4u); '
                               'const uint32_t skb_q = skb_r32(0x08D8BA4Cu); %s skb_e6c_post(skb_on, skb_cond, skb_q); }' % call)
            source = source[:m.start()] + new + source[m.end():]
        elif shadow:
            thunk = 'static void skb_orig_%s(void) { %s }\n' % (a, call)
            new = line.replace(call, 'if (skb_mode == 1) { if (!skb_%s()) %s } else if (skb_mode == 2) %s else skb_check(%s, skb_%s, skb_orig_%s);'
                               % (a, call, call, SHADOW_ID[a], a, a))
            source = source[:m.start()] + thunk + new + source[m.end():]
        else:
            source = source[:m.start()] + line.replace(call, 'if (!skb_%s()) %s' % (a, call)) + source[m.end():]
    inc = (Path(__file__).resolve().parent / 'skin_b.inc').read_text(encoding='utf-8')
    head = '#define SKB_TU "%s"\n' % (hits[0] if hits else E6C)
    if shadow or os.environ.get('SHO_SKIN_B_UNPROVEN') == '1':
        head += '#define SKB_UNPROVEN 1\n'   # paths the proof never reached (skin_b.inc)
    if os.environ.get('SHO_A4_MATFX_NATIVE', '1') == '0':
        head += '#define SKB_MATFX_MATERIAL 0\n'   # Fable A4: 08952074's material branch back to the original
    if shadow:
        head += ''.join('#define %s 0\n' % m for m in SHADOW_OFF)
        head += '#define SHO_SKIN_B_SHADOW 1\n'
        if '08952074' in hits:
            head += '#define SKB_HOME 1\n'
    first = source.find(SEP)
    assert first >= 0
    return source[:first] + head + inc + '\n#undef SKB_TU\n' + source[first:]
