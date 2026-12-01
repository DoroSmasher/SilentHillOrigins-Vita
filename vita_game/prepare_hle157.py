"""Claude 157: exact speed-ups of the per-firmware-call bookkeeping (Vita build).

Device c56 (PERF HLE156, truck): ~23 us of bookkeeping around every firmware
call, ~2300 calls a second. Two fixed costs addressed here:

- hle.c: the handler lookup scanned the table linearly (428 entries, the hot
  ones at index ~187 on average: 3.4 us a call). Entries are only ever
  appended or replaced in place (psp_hle_register), never removed, so the
  first index holding a NID never changes once found. A direct-mapped cache
  of found NIDs returns that same index; a miss runs the original scan.
- clock.c: in real-time mode every tick/read computed
  (psp_os_mono_ns() - g_origin_ns) / 1000. On the Vita psp_os_mono_ns() is
  sceKernelGetProcessTimeWide() * 1000 and g_origin_ns is one of its values,
  so that is exactly sho_mono_us() - g_origin_ns / 1000, without the 64-bit
  division routine (Cortex-A9 has no divider). g_origin_us caches the
  quotient where g_origin_ns is set.
"""


def rep(s, old, new, count=1):
    assert s.count(old) == count, (old[:80], s.count(old))
    return s.replace(old, new)


def prepare_hle(s):
    s = rep(s, 'void psp_hle_call(uint32_t nid) {', '''/* Claude 157: NID -> first table index, for NIDs already found. */
static struct { uint32_t nid; int idx1; } h157_cache[1024];   /* idx1 = index + 1, 0 empty */
static inline int h157_find(uint32_t nid) {
    const unsigned h = (nid * 2654435761u) >> 22;
    if (h157_cache[h].idx1 && h157_cache[h].nid == nid) return h157_cache[h].idx1 - 1;
    for (int i = 0; i < g_count; i++)
        if (g_entry[i].nid == nid) { h157_cache[h].nid = nid; h157_cache[h].idx1 = i + 1; return i; }
    return -1;
}
void psp_hle_call(uint32_t nid) {''')
    s = rep(s, '    for (int i = 0; i < g_count; i++) {\n        if (g_entry[i].nid == nid) {\n',
            '    {   const int i = h157_find(nid);   /* Claude 157: same index as the scan */\n        if (i >= 0) {\n')
    return s


def prepare_clock(s):
    s = rep(s, 'static uint64_t g_origin_ns;\n', 'static uint64_t g_origin_ns, g_origin_us;   /* Claude 157: g_origin_ns / 1000 */\nuint64_t sho_mono_us(void);\n')
    s = rep(s, '    if (enable && !g_realtime) g_origin_ns = wall_ns();\n',
            '    if (enable && !g_realtime) { g_origin_ns = wall_ns(); g_origin_us = g_origin_ns / 1000u; }\n')
    s = rep(s, '    if (g_realtime) g_origin_ns = wall_ns();\n}\n',
            '    if (g_realtime) { g_origin_ns = wall_ns(); g_origin_us = g_origin_ns / 1000u; }\n}\n')
    s = rep(s, '(wall_ns() - g_origin_ns) / 1000u', '(sho_mono_us() - g_origin_us)', count=3)
    return s
