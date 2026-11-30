"""Lean generated-code transform for the Vita build (00.22).

Removes per-instruction and per-label diagnostics from recompiled game code
without changing guest semantics:

* label hooks `PSP_MARK(x); origins_probe_tick(x);` are dropped; the host probe
  (input poll, scheduler stop, heartbeat) is driven instead by an inline counter
  at function entries and loop back-edges, calling origins_probe_tick once per
  SHO_PROBE_PERIOD events;
* `psp_cpu.pc = X;` is kept only where the following instruction text calls
  something that is not a pure helper (guest functions, dispatch, imports/HLE,
  unknown host calls), so every such callee still observes the exact PC. The
  runtime reads psp_cpu.pc only for diagnostics;
* entry trace ring, label marks and stack-balance checks compile away.

The desktop build and the original generated sources are not modified.
"""
import os
import re

PROBE_PERIOD = 64

# Helpers that never read psp_cpu.pc for behaviour (some report it only in a
# fatal diagnostic). Anything not matched keeps its preceding PC store.
PURE = re.compile(r'^(psp_read(8|16|32|_f32)|psp_write(8|16|32|_f32)|psp_unimplemented|'
                  r'psp_fpu_\w+|psp_f(add|sub|mul|div|cmp|neg_cop1|abs_cop1|sqrt_cop1|32_to_i32|32_to_bits)|'
                  r'psp_bits_to_f32|psp_cvt_\w+|psp_s(ll|rl|ra|lt|ltu|eb|eh)|psp_(mult|multu|div|divu|madd|maddu|msub|msubu)|'
                  r'psp_(ext|ins|clz|clo|wsbh|bitrev|min|max)|psp_(lv|sv)_\w+|psp_(mfv|mtv|mfvc|mtvc)|psp_v\w+|'
                  r'PSP_\w+|sizeof)$')

PRELUDE = f'''
/* ---- 00.22 lean overrides (vita_game/prepare_lean.py) ---- */
#undef PSP_ENTER
#undef PSP_LOOP
#undef PSP_SP_ENTER
#undef PSP_SP_CHECK
#undef PSP_SP_CALL
#undef PSP_MARK
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t pc);
#define SHO_PROBE(a) do {{ if (__builtin_expect(--sho_probe_budget == 0u, 0)) sho_probe_slow(a); }} while (0)
extern volatile uint32_t sho_prof_fn;
#define PSP_ENTER(a) do {{ sho_prof_fn = (a); SHO_PROBE(a); }} while (0)
#define PSP_LOOP(a)  SHO_PROBE(a)
#define PSP_SP_ENTER()  ((void)0)
#define PSP_SP_CHECK(a) ((void)0)
#define PSP_SP_CALL(t,a,b) ((void)0)
#define PSP_MARK(a)  ((void)0)
#include "fpu_fast68.h"
#include "vfpu_c.h"
'''

# 00.68: guest-code profiler tags (00.51) and block counters (00.36) are
# switchable. On by default again in 00.69 (measured cost ~1%, the profile
# breakdown is worth more); SHO_GUEST_TAGS=0 at build time removes them.
GUEST_TAGS = os.environ.get('SHO_GUEST_TAGS', '1') == '1'
TAG_PRELUDE = f'''
/* ---- 00.51 profiler tags inside guest code: 20 COP1 emulation, 21 VFPU
 * emulation, 22 guest memory access. Diagnostic; same calls as before. */
extern volatile uint32_t sho_prof_ge;
#define SHO_TAGV(tag, fn, ...) ({{ const uint32_t sho_sg_ = sho_prof_ge; sho_prof_ge = (tag); __typeof__((fn)(__VA_ARGS__)) sho_sr_ = (fn)(__VA_ARGS__); sho_prof_ge = sho_sg_; sho_sr_; }})
#define SHO_TAG0(tag, fn, ...) do {{ const uint32_t sho_sg_ = sho_prof_ge; sho_prof_ge = (tag); (fn)(__VA_ARGS__); sho_prof_ge = sho_sg_; }} while (0)
#define psp_fadd(...) SHO_TAGV(20u, sho_fadd68, __VA_ARGS__)
#define psp_fsub(...) SHO_TAGV(20u, sho_fsub68, __VA_ARGS__)
#define psp_fmul(...) SHO_TAGV(20u, sho_fmul68, __VA_ARGS__)
#define psp_fdiv(...) SHO_TAGV(20u, sho_fdiv68, __VA_ARGS__)
#define psp_fcmp(...) SHO_TAGV(20u, psp_fcmp, __VA_ARGS__)
#define psp_f32_to_i32(...) SHO_TAGV(20u, psp_f32_to_i32, __VA_ARGS__)
#define psp_cvt_s_w(...) SHO_TAGV(20u, psp_cvt_s_w, __VA_ARGS__)
#define psp_fneg_cop1(...) SHO_TAGV(20u, psp_fneg_cop1, __VA_ARGS__)
#define psp_fsqrt_cop1(...) SHO_TAGV(20u, psp_fsqrt_cop1, __VA_ARGS__)
#define psp_fabs_cop1(...) SHO_TAGV(20u, psp_fabs_cop1, __VA_ARGS__)
#define psp_vdot(...) SHO_TAG0(21u, sho_vdot_c, __VA_ARGS__)
#define psp_vmul(...) SHO_TAG0(21u, sho_vmul_c, __VA_ARGS__)
#define psp_vfpu_set_prefix(...) SHO_TAG0(21u, psp_vfpu_set_prefix, __VA_ARGS__)
#define psp_vsub(...) SHO_TAG0(21u, sho_vsub_c, __VA_ARGS__)
#define psp_vadd(...) SHO_TAG0(21u, sho_vadd_c, __VA_ARGS__)
#define psp_vscl(...) SHO_TAG0(21u, sho_vscl_c, __VA_ARGS__)
#define psp_vunary(...) SHO_TAG0(21u, psp_vunary, __VA_ARGS__)
#define psp_vfad(...) SHO_TAG0(21u, psp_vfad, __VA_ARGS__)
#define psp_vcmp_val(...) SHO_TAG0(21u, psp_vcmp_val, __VA_ARGS__)
#define psp_vf2i(...) SHO_TAG0(21u, psp_vf2i, __VA_ARGS__)
#define psp_vidt(...) SHO_TAG0(21u, psp_vidt, __VA_ARGS__)
#define psp_vi2x(...) SHO_TAG0(21u, psp_vi2x, __VA_ARGS__)
#define psp_vtfm(...) SHO_TAG0(21u, psp_vtfm, __VA_ARGS__)
#define psp_vimm(...) SHO_TAG0(21u, psp_vimm, __VA_ARGS__)
#define psp_vmmul(...) SHO_TAG0(21u, sho_vmmul_c, __VA_ARGS__)
#define psp_vi2f(...) SHO_TAG0(21u, psp_vi2f, __VA_ARGS__)
#define psp_vmscl(...) SHO_TAG0(21u, psp_vmscl, __VA_ARGS__)
#define psp_vfpu9(...) SHO_TAG0(21u, psp_vfpu9, __VA_ARGS__)
#define psp_vcmp(...) SHO_TAG0(21u, psp_vcmp, __VA_ARGS__)
#define psp_vmax(...) SHO_TAG0(21u, sho_vmax_c, __VA_ARGS__)
#define psp_lv_q(...) SHO_TAG0(21u, psp_lv_q, __VA_ARGS__)
#define psp_sv_q(...) SHO_TAG0(21u, psp_sv_q, __VA_ARGS__)
#define psp_lv_s(...) SHO_TAG0(21u, psp_lv_s, __VA_ARGS__)
#define psp_sv_s(...) SHO_TAG0(21u, psp_sv_s, __VA_ARGS__)
#define psp_mtv(...) SHO_TAG0(21u, psp_mtv, __VA_ARGS__)
#define psp_mfv(...) SHO_TAGV(21u, psp_mfv, __VA_ARGS__)
#define psp_read8(...) SHO_TAGV(22u, psp_read8, __VA_ARGS__)
#define psp_read16(...) SHO_TAGV(22u, psp_read16, __VA_ARGS__)
#define psp_read32(...) SHO_TAGV(22u, psp_read32, __VA_ARGS__)
#define psp_read_f32(...) SHO_TAGV(22u, psp_read_f32, __VA_ARGS__)
#define psp_write8(...) SHO_TAG0(22u, psp_write8, __VA_ARGS__)
#define psp_write16(...) SHO_TAG0(22u, psp_write16, __VA_ARGS__)
#define psp_write32(...) SHO_TAG0(22u, psp_write32, __VA_ARGS__)
#define psp_write_f32(...) SHO_TAG0(22u, psp_write_f32, __VA_ARGS__)
'''

# fab31d: guest call stack for the sampler (SHO_CALL_STACK=1, diagnostic). A
# function's entry pops its stack down to the caller (the current sho_prof_fn,
# republished after every call) and pushes itself; the sampler reads the stack
# of the guest thread holding the token (sched.c sho_prof_slot) and cuts it at
# the topmost sho_prof_fn. The restore lines stay untouched (other transforms
# anchor on them).
CALL_STACK = os.environ.get('SHO_CALL_STACK') == '1'
CS_PRELUDE = '''
#undef PSP_ENTER
typedef struct { volatile unsigned n; volatile uint32_t e[96]; } sho_cs_stack;
extern sho_cs_stack sho_cs[32];
extern volatile int sho_prof_slot;
extern volatile unsigned sho_cs_atomics;   /* fab33d: RpAtomicRender (0895A32C) calls */
static inline __attribute__((always_inline)) void sho_cs_enter(uint32_t a) {
    if (a == 0x0895A32Cu) sho_cs_atomics++;
    sho_cs_stack *s = &sho_cs[(unsigned)sho_prof_slot & 31u];
    const uint32_t c = sho_prof_fn; unsigned n = s->n;
    if (n > 96u) n = 96u;
    while (n && s->e[n - 1u] != c) n--;
    if (!n) { s->e[0] = c; n = 1u; }
    if (n < 96u) s->e[n] = a;
    s->n = n + 1u;
}
#define PSP_ENTER(a) do { sho_cs_enter(a); sho_prof_fn = (a); SHO_PROBE(a); } while (0)
'''

LABEL = re.compile(r'^(L_[0-9A-F]{8}): PSP_MARK\(0x[0-9A-F]{8}u\); origins_probe_tick\(0x[0-9A-F]{8}u\);$')
PC = re.compile(r'^\s*psp_cpu\.pc = 0x[0-9A-F]{8}u;\s*$')
CALL = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
KEYWORDS = {'if', 'while', 'for', 'switch', 'return', 'sizeof'}
# 00.36: bodies whose basic blocks are published to the profiler.
# 00.69: without tags, COP1 add/sub/mul/div still go to the fast path.
FPU_PRELUDE = ''.join(f'#define psp_{op}(vd, vs, vt, size) sho_{op}_c(vd, vs, vt, size)'+chr(10) for op in ('vdot','vmul','vsub','vadd','vscl','vmmul')) + ''.join(f'#define psp_{op}(a, b) sho_{op}68(a, b)\n' for op in ('fadd', 'fsub', 'fmul', 'fdiv'))
BLOCK_PROFILE = {'08971324'} if GUEST_TAGS else set()
LABEL_ONLY = re.compile(r'^(L_([0-9A-F]{8})): ;$')
BODY = re.compile(r'^static void psp_body_([0-9A-F]{8})\(uint32_t _entry\) \{$')
# 00.23 profiler: after a call that can run another guest function or HLE,
# republish this body as the current function (one volatile store).
GUEST_CALL = re.compile(r'\b(?:psp_func_[0-9A-F]{8}|psp_at_[0-9A-F]{8}|psp_body_[0-9A-F]{8}|psp_import_[0-9A-F]{8}|psp_dispatch)\([^;()]*(?:\([^;()]*\)[^;()]*)*\);')


def _strip_comments(line):
    return re.sub(r'/\*.*?\*/', '', line)


def lean(text):
    lines = text.split('\n')
    out = []
    stats = {'labels': 0, 'pc_dropped': 0, 'pc_kept': 0}
    n = len(lines)
    current = None
    block = None
    stats['restores'] = 0
    for i, line in enumerate(lines):
        b = BODY.match(line)
        if b:
            current = b.group(1)
            block = None
            if current in BLOCK_PROFILE:
                out.append('extern uint32_t sho_block_count[64];')
        elif line.startswith('}'):
            current = None
        if current and 'else' not in line and GUEST_CALL.search(line):
            tag = block if current in BLOCK_PROFILE and block else current
            line, k = GUEST_CALL.subn(lambda m: m.group(0) + f' sho_prof_fn = 0x{tag}u;', line)
            stats['restores'] += k
        m = LABEL.match(line)
        if m:
            if current in BLOCK_PROFILE:
                block = m.group(1)[2:]
                index = stats.get('block_tags', 0)
                out.append(m.group(1) + ': sho_prof_fn = 0x%su; sho_block_count[%d]++;' % (block, index))
                stats['block_tags'] = index + 1
            else:
                out.append(m.group(1) + ': ;')
            stats['labels'] += 1
            continue
        if PC.match(line):
            keep = False
            j = i + 1
            while j < n:
                nxt = lines[j]
                if PC.match(nxt) or nxt.startswith('L_') or nxt.startswith('}') or nxt.startswith('static ') or nxt.startswith('void '):
                    break
                for name in CALL.findall(_strip_comments(nxt)):
                    if name in KEYWORDS or PURE.match(name):
                        continue
                    keep = True
                    break
                if keep:
                    break
                j += 1
            if keep:
                out.append(line)
                stats['pc_kept'] += 1
            else:
                stats['pc_dropped'] += 1
            continue
        out.append(line)
    result = '\n'.join(out)
    anchor = '#include "sho_funcs.h"\n'
    assert result.count(anchor) == 1, 'generated batch include anchor'
    # 00.35b embedded vita_game/mem_inline.h here (inline guest RAM access);
    # measured 7% slower on device from the doubled code size, so it is off.
    result = result.replace(anchor, anchor + PRELUDE + (CS_PRELUDE if CALL_STACK else '') + (TAG_PRELUDE if GUEST_TAGS else FPU_PRELUDE), 1)
    # Claude 130: the debug menu's command hook. debug-port.inc registered it
    # with psp_trace_watch(0x088DBFCC), which psp_trace_enter() inside PSP_ENTER
    # calls; the lean PSP_ENTER above has no entry trace, so since 00.22 the
    # hook never ran and teleport/heal/god-mode commands stayed pending. Call it
    # at the same point: that function's body entry, before anything else.
    hook = '    PSP_ENTER(0x088DBFCCu);\n'
    if hook in result:
        assert result.count(hook) == 1, 'debug frame hook entry'
        result = result.replace(hook, hook + '    { extern void origins_debug_frame(void); origins_debug_frame(); }\n', 1)
        stats['debug_hook'] = 1
    # Every label hook must have been rewritten; a leftover would mean the
    # emitter format changed and the transform no longer covers it.
    leftover = len(re.findall(r'^L_[0-9A-F]{8}: PSP_MARK', result, re.M))
    assert leftover == 0, f'{leftover} label hooks not rewritten'
    return result, stats


if __name__ == '__main__':
    import sys, json
    from pathlib import Path
    total = {}
    for p in sys.argv[1:]:
        _, s = lean(Path(p).read_text())
        for k, v in s.items():
            total[k] = total.get(k, 0) + v
    print(json.dumps(total))


# 00.92 (Claude): optional executed-instruction count for one diagnostic run.
# Each MIPS instruction comment line gets an increment; applied after every
# other transform (they anchor on exact lines). Counts, not timing: the
# instrumented build is slower and is not used for frame-time comparisons.
INSN_COMMENT = re.compile(r'^(\s+/\* [0-9A-F]{8}  [^\n]*\*/)$', re.M)
def count_instructions(text):
    counted, n = INSN_COMMENT.subn(r'\1 sho_insn_count++;', text)
    return '#include <stdint.h>\nextern uint64_t sho_insn_count;\n' + counted, n
