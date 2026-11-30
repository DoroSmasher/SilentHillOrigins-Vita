"""Claude (c8): word/float reads of the generated code through the RAM window
above the game module (claude_sp.inc; c7 did only `r_sp + N`). Every
`psp_read32(...)` / `psp_read_f32(...)` in the function bodies becomes
sho_sp_r32 / sho_sp_rf: subtract, compare, direct load; outside the window
(module data, VRAM, scratchpad, mirrors, unmapped) the plain runtime function
(no profiler tag on that slow call). The prelude macros are left alone.
Not applied to batch-032-geometry (Sol's local transforms own it)."""
import re

ANCHOR = '#define psp_write_f32(...) SHO_TAG0(22u, psp_write_f32, __VA_ARGS__)\n'
HELPERS = r'''/* Claude: RAM-window reads (claude_sp.inc) */
#include "write_granule.h"
#include "sas_async.h"
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;
static inline __attribute__((always_inline)) uint32_t sho_sp_r32(uint32_t a) {
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span && sas_async_fast_access(a,4), 1)) { uint32_t v; memcpy(&v, sho_spw.base + (a - PSP_RAM_BASE), 4); return v; }
    return (psp_read32)(a);
}
static inline __attribute__((always_inline)) float sho_sp_rf(uint32_t a) {
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span && sas_async_fast_access(a,4), 1)) { float v; memcpy(&v, sho_spw.base + (a - PSP_RAM_BASE), 4); return v; }
    return (psp_read_f32)(a);
}
/* Claude: stack-relative stores through the write window (claude_sp.inc):
 * same bytes, serial (skip 0) and first/last 256-byte granule stamps as the
 * runtime fast body. */
extern struct sho_spw_t sho_spww;
extern uint64_t g_write_serial;
extern uint64_t g_ram_write[];
static inline __attribute__((always_inline)) void sho_sp_w32(uint32_t a, uint32_t v) {
    if (__builtin_expect(sho_spww.span && a - sho_spww.lo <= sho_spww.span && sas_async_fast_access(a,4), 1)) {
        const uint32_t off = a - PSP_RAM_BASE;
        memcpy((uint8_t *)sho_spww.base + off, &v, 4);
        const uint64_t s = g_write_serial; g_write_pending = 1u;
        g_ram_write[off >> SHO_WRITE_GRANULE_SHIFT] = s; g_ram_write[(off + 3u) >> SHO_WRITE_GRANULE_SHIFT] = s;
        return;
    }
    (psp_write32)(a, v);
}
static inline __attribute__((always_inline)) void sho_sp_wf(uint32_t a, float v) {
    if (__builtin_expect(sho_spww.span && a - sho_spww.lo <= sho_spww.span && sas_async_fast_access(a,4), 1)) {
        const uint32_t off = a - PSP_RAM_BASE;
        memcpy((uint8_t *)sho_spww.base + off, &v, 4);
        const uint64_t s = g_write_serial; g_write_pending = 1u;
        g_ram_write[off >> SHO_WRITE_GRANULE_SHIFT] = s; g_ram_write[(off + 3u) >> SHO_WRITE_GRANULE_SHIFT] = s;
        return;
    }
    (psp_write_f32)(a, v);
}
'''
R32 = re.compile(r'\bpsp_read32\(')
RF = re.compile(r'\bpsp_read_f32\(')
READ_HELPERS = HELPERS.split('/* Claude: stack-relative stores', 1)[0]
W32 = re.compile(r'\bpsp_write32\((?=r_sp \+ -?\d+, )')     # stores: stack-relative only (first step)
WF = re.compile(r'\bpsp_write_f32\((?=r_sp \+ -?\d+, )')


def prepare(source, name='', *, stores=False):
    if name == 'batch-032-geometry.c' or ANCHOR not in source:
        return source
    cut = source.find('static void psp_body_')          # bodies only, never the prelude macros
    if cut < 0:
        return source
    head, body = source[:cut], source[cut:]
    body, n1 = R32.subn('sho_sp_r32(', body)
    body, n2 = RF.subn('sho_sp_rf(', body)
    n3 = n4 = 0
    if stores:  # c10 deferred: keep available for explicit research only.
        body, n3 = W32.subn('sho_sp_w32(', body)
        body, n4 = WF.subn('sho_sp_wf(', body)
    source = head + body
    if n1 or n2 or n3 or n4:
        source = source.replace(ANCHOR, ANCHOR + (HELPERS if stores else READ_HELPERS), 1)
    return source


def prepare_memory(source):
    # Refresh the windows at the END of sho_mem_refresh_inline: the write
    # window depends on sho_mem_write_ok, recomputed just before.
    anchor = ('    sho_mem_write_ok = ram && !g_access_profile && !g_access_barrier_enabled &&\n'
              '                       !g_write_observer && !(g_wwatch && g_warmed);\n}')
    assert source.count(anchor) == 1
    return 'extern void sho_sp_refresh(void);\n' + source.replace(anchor, anchor[:-1] + '    sho_sp_refresh();\n}', 1)
