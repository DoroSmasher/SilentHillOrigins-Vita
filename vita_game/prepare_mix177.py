"""Claude 177 (diagnostic, SHO_MIX177=1 builds only): executed MIPS
instructions of the generated game code by class.

After each instruction comment of the lean code a counter of its class is
incremented (the same insertion point as count_instructions, 00.92), and
PSP_ENTER counts function entries. Counters: sho_mix177[] in bench177.inc,
reported as PERF MIX177 per cadence window. The counting itself costs a few
ARM instructions per guest instruction: counts are exact, guest timing of
such a build is not representative."""
import re

COMMENT = re.compile(r'^(\s+/\* [0-9A-F]{8}  (\S+)([^\n]*)\*/)$', re.M)
NAMES = ['alu', 'nop', 'lw_sp', 'lw', 'sw_sp', 'sw', 'lwc1', 'swc1', 'load8_16', 'store8_16', 'branch', 'call', 'jr',
         'fpu_arith', 'fpu_other', 'vfpu', 'muldiv', 'other', 'entries']
BRANCH = {'beq', 'bne', 'beql', 'bnel', 'bltz', 'blez', 'bgez', 'bgtz', 'bltzl', 'blezl', 'bgezl', 'bgtzl',
          'bc1t', 'bc1f', 'bc1tl', 'bc1fl', 'bvt', 'bvf', 'bvtl', 'bvfl', 'j', 'bltzal', 'bgezal'}
FPU_ARITH = {'add.s', 'sub.s', 'mul.s', 'div.s', 'sqrt.s'}
MULDIV = {'mult', 'multu', 'div', 'divu', 'mflo', 'mfhi', 'mtlo', 'mthi', 'madd', 'maddu', 'msub', 'msubu'}
OTHER = {'.word', 'break', 'syscall', 'cache', 'sync', 'eret', 'halt'}


def klass(op, rest):
    sp = '($sp)' in rest
    if op == 'nop': return 1
    if op == 'lw': return 2 if sp else 3
    if op == 'sw': return 4 if sp else 5
    if op == 'lwc1': return 6
    if op == 'swc1': return 7
    if op in ('lb', 'lbu', 'lh', 'lhu', 'lwl', 'lwr'): return 8
    if op in ('sb', 'sh', 'swl', 'swr'): return 9
    if op in BRANCH: return 10
    if op in ('jal', 'jalr'): return 11
    if op == 'jr': return 12
    if op in FPU_ARITH: return 13
    if op.endswith(('.s', '.w')) or op in ('mtc1', 'mfc1', 'ctc1', 'cfc1'): return 14
    if op.startswith('v') or op in ('lv.q', 'sv.q', 'lv.s', 'sv.s', 'mtv', 'mfv', 'lvl.q', 'lvr.q', 'svl.q', 'svr.q'): return 15
    if op in MULDIV: return 16
    if op in OTHER: return 17
    return 0


ENTER = '#define PSP_ENTER(a) do { sho_prof_fn = (a); SHO_PROBE(a); } while (0)'


def prepare(text):
    text, n = COMMENT.subn(lambda m: m.group(1) + f' SHO_MIX177({klass(m.group(2), m.group(3))});', text)
    if ENTER in text:
        text = text.replace(ENTER, '#define PSP_ENTER(a) do { sho_mix177[18]++; sho_prof_fn = (a); SHO_PROBE(a); } while (0)', 1)
    return '#include <stdint.h>\nextern uint32_t sho_mix177[20];\n#define SHO_MIX177(k) (sho_mix177[k]++)\n' + text, n
