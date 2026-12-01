"""Fable fab34 group A: native 08952724 (skinned atomic: palette or CPU
vertex skinning), its two branches 08953410 / 08952FFC and the one-bone
vertex skinner 089529E4; see skin_a.inc. The .inc text is pasted into the
batch (batch-030) right before the 08952724 wrapper, so a change to it
rebuilds the batch. shadow=True (desktop proof) runs the native first, undoes
its writes, runs the original over the same state and compares v0 and every
written byte. The vertex branch is native only with SHO_SKIN_A_VERTEX=1
(always in the shadow)."""
import os
from pathlib import Path
WRAPPER = 'void psp_func_08952724(void) { psp_body_08952724(0x08952724u); }'
def prepare(source, shadow=False, vertex=None):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    inc = (Path(__file__).resolve().parent / 'skin_a.inc').read_text(encoding='utf-8')
    if vertex is None:
        vertex = shadow or os.environ.get('SHO_SKIN_A_VERTEX') == '1'
    if vertex:
        inc = '#define SHO_SKIN_A_VERTEX 1' + chr(10) + inc
    leaf = not shadow and os.environ.get('SHO_SKIN_A_LEAF') == '1'
    LEAF = 'void psp_func_089529E4(void) { psp_body_089529E4(0x089529E4u); }'
    if leaf:
        assert source.count(LEAF) == 1
        inc = '#define SHO_SKIN_A_LEAF 1' + chr(10) + inc
        source = source.replace(LEAF, 'int ska_leaf_entry(void);' + chr(10) + 'void psp_func_089529E4(void) { if (ska_leaf_entry()) return; psp_body_089529E4(0x089529E4u); }', 1)
    if shadow:
        inc = '#define SHO_SKIN_A_SHADOW 1' + chr(10) + inc
        new = 'void psp_func_08952724(void) { ska_shadow_08952724(); }'
        # the original bodies replay the native run's hook call (skin_a.inc)
        for addr in ('08953410', '08952FFC'):
            head = 'static void psp_body_%s(uint32_t _entry) {' % addr
            assert source.count(head) == 1
            a = source.index(head); b = source.index(chr(10) + '}' + chr(10), a)
            body = source[a:b]
            assert body.count('psp_dispatch(_target);') == 1
            source = source[:a] + body.replace('psp_dispatch(_target);', 'ska_hook_replay(_target);') + source[b:]
    else:
        new = 'void psp_func_08952724(void) { if (ska_entry()) return; ska_count(SKA_ORIGINAL); psp_body_08952724(0x08952724u); }'
    return source.replace(WRAPPER, inc + chr(10) + new, 1)
