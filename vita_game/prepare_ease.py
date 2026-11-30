"""The game's entry into the native ease curve (vita_game/native/ease.c). BOUNDARY, not native.

0886BE24 is replaced by native_ease; the game's body is not run (no fallback). This wrapper is
the only PSP-facing part: the guest caller (08813B64) passes t, in, out in the MIPS FPU
registers f12, f13, f14 and reads the result from f0. It goes away when 08813B64 and its callers
are ported and call native_ease directly.

prepare(source) -> source for build.py (the lean batch text)."""
ADDR = '0886BE24'
OLD = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (ADDR, ADDR, ADDR)
NEW = ('#include <stdio.h>\n#include "native/ease.h"\n'
       'void psp_func_%s(void) {\n'
       '    static int tested;\n'
       '    if (!tested) { tested = 1; (void)native_ease_selftest(); }\n'
       '    psp_cpu.f[0] = native_ease(psp_cpu.f[12], psp_cpu.f[13], psp_cpu.f[14]);\n'
       '    if ((++native_ease_calls & (native_ease_calls - 1)) == 0) fprintf(stderr, "NATIVE EASE calls=%%llu\\n", native_ease_calls);\n'
       '}' % ADDR)


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1, ADDR
    return source.replace(OLD, NEW)
