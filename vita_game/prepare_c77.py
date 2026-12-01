"""Claude 177: leaner generated game code (all lean units except
batch-032-geometry, whose local transforms are Sol's).

Measured on the device (BENCH177, 01.67-c77d) and counted (MIX177): a guest
word store cost 121 ns, a COP1 add/sub/mul/div 80-85 ns, a word load 21 ns,
an ALU op 4.7 ns; at the truck the generated code executes about 69k stores
and 55k COP1 arithmetic ops per frame. 01.67-c77b inlined two-range stores
and loads at every site: 64 MB of code, guest 60 -> 72 ms/frame at the truck
(and slower even cache-hot). So here every replacement is a compact call:

1. Profiler tags (00.51) around memory/COP1/VFPU helpers are dropped: two
   volatile stores per operation. The function-level profiler stays.
2. Word and float stores call sho_w177 / sho_wf177 (claude_sp.inc, in the
   memory runtime): the runtime fast body for 4 bytes -- module buffer or RAM,
   the bytes, ++g_write_serial (skipping 0) through its low word, the first
   and last granule stamps -- else psp_write32 / psp_write_f32.
3. Loads keep the c8 RAM window inline; outside it (the module buffer: the
   game's globals) sho_r177 / sho_rf177 read the module directly, else the
   runtime function.
4. COP1 add/sub/mul/div call sho_f177_add.. (lean177.c): single precision
   when both inputs are normal or zero and the result is normal or an exact
   zero -- then exactly the 00.69 result -- else the 00.69 function.

tests/c77_test.c compares every helper with the runtime path (COP1 also
under SSE FTZ/DAZ)."""
import re

TAGV = re.compile(r'^#define SHO_TAGV\(tag, fn, \.\.\.\) .*$', re.M)
TAG0 = re.compile(r'^#define SHO_TAG0\(tag, fn, \.\.\.\) .*$', re.M)
FPU = {op: f'#define psp_{op}(...) SHO_TAGV(20u, sho_{op}68, __VA_ARGS__)' for op in ('fadd', 'fsub', 'fmul', 'fdiv')}
READ_FALLBACKS = [('    return (psp_read32)(a);\n}\nstatic inline __attribute__((always_inline)) float sho_sp_rf(uint32_t a) {',
                   '    return sho_r177(a);\n}\nstatic inline __attribute__((always_inline)) float sho_sp_rf(uint32_t a) {'),
                  ('    return (psp_read_f32)(a);\n}\n', '    return sho_rf177(a);\n}\n')]

DECLS = r'''/* ---- Claude 177 lean calls (vita_game/prepare_c77.py) ---- */
uint32_t sho_r177(uint32_t a);
float sho_rf177(uint32_t a);
void sho_w177(uint32_t a, uint32_t v);
void sho_wf177(uint32_t a, float v);
float sho_f177_add(float a, float b), sho_f177_sub(float a, float b), sho_f177_mul(float a, float b), sho_f177_div(float a, float b);
#define psp_fadd(a, b) sho_f177_add((a), (b))
#define psp_fsub(a, b) sho_f177_sub((a), (b))
#define psp_fmul(a, b) sho_f177_mul((a), (b))
#define psp_fdiv(a, b) sho_f177_div((a), (b))
'''

W32 = re.compile(r'\bpsp_write32\(')
WF = re.compile(r'\bpsp_write_f32\(')
ANCHOR = '/* Claude: RAM-window reads (claude_sp.inc) */\n'


def prepare(source, name=''):
    if name == 'batch-032-geometry.c':
        return source, {}
    cut = source.find('static void psp_body_')
    if cut < 0 or not TAGV.search(source):
        return source, {}
    head, body = source[:cut], source[cut:]
    assert len(TAGV.findall(head)) == 1 and len(TAG0.findall(head)) == 1
    head = TAGV.sub('#define SHO_TAGV(tag, fn, ...) ((fn)(__VA_ARGS__))', head)
    head = TAG0.sub('#define SHO_TAG0(tag, fn, ...) ((fn)(__VA_ARGS__))', head)
    for line in FPU.values():
        assert head.count(line) == 1, line
        head = head.replace(line + '\n', '')
    assert head.count(ANCHOR) == 1
    head = head.replace(ANCHOR, DECLS + ANCHOR, 1)
    for old, new in READ_FALLBACKS:
        assert head.count(old) == 1, old[:40]
        head = head.replace(old, new, 1)
    body, w = W32.subn('sho_w177(', body)
    body, wf = WF.subn('sho_wf177(', body)
    return head + body, {'c77_stores': w, 'c77_float_stores': wf}
