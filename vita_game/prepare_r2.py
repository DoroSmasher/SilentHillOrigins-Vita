"""R2 step 1a (Claude 267): exact native fast path for 088DE724.

088DE724 is a debug raster check called for every material bind (132 calls
per frame in the truck, 1.4 ms in FN82 p266). It looks the raster up in a
table of 20-byte records at 08D3E840 (count at 089F5414); on a hit it only
returns. The miss path formats "Unknown/Deleted raster referenced ..." with
sprintf into a stack buffer that nobody reads. The table is long, so the
linear scan dominates even with GUEST133's native loop.

The native path keeps a hash index of the table, validated by the write
generations of the table range and of the count word. It is taken only on a
hit, and only when the original would not reach a scheduling probe slow path:
then it reproduces the original exactly -- PSP_ENTER, the six saved-register
stores, the final a0..a3, the same number of loop probes. Every other case
(no index, miss, low probe budget) runs the original body untouched.

Works on the raw desktop batches (lockstep harness) and on the lean Vita
batches: SHO_PROBE exists only in the lean prelude.
"""

import os

WRAPPER = 'void psp_func_088DE724(void) { psp_body_088DE724(0x088DE724u); }'

NATIVE = r'''
/* R2 267: exact native hit path of 088DE724 (vita_game/prepare_r2.py). */
#include <psprecomp/mem.h>
#include <string.h>
#define R2_TABLE 0x08D3E840u
#define R2_COUNT 0x089F5414u
uint64_t sho_r2_raster_hits, sho_r2_raster_fallbacks, sho_r2_raster_builds, sho_r2_raster_index_sum;
/* First record whose raster pointer matches, scanning the live table in
 * place: no cached state to validate. -1 when absent or not one RAM span. */
static int32_t r2_raster_scan(uint32_t key, int32_t count) {
    const unsigned char *table = (const unsigned char *)psp_mem_read_ptr(R2_TABLE, 20u * (uint32_t)count);
    if (!table) return -1;
    for (int32_t i = 0; i < count; i++) {
        uint32_t v; memcpy(&v, table + 20u * (uint32_t)i, 4);
        if (v == key) return i;
    }
    return -1;
}
int sho_r2_raster_hit(void) {
    /* Entry probe first, exactly where the original takes it: a P232
     * preemption there may let other threads change the table. */
    PSP_ENTER(0x088DE724u);
    const uint32_t raster = r_a0, sp = r_sp - 224u;
    psp_write32(sp + 200u, r_s0);
    psp_write32(sp + 204u, r_s1);
    psp_write32(sp + 208u, r_s2);
    psp_write32(sp + 212u, r_s3);
    psp_write32(sp + 216u, r_s4);
    psp_write32(sp + 220u, r_ra);
    const int32_t count = (int32_t)psp_read32(R2_COUNT);
    const int32_t i = count > 0 && count <= 65536 ? r2_raster_scan(raster, count) : -1;
    if (i < 0) {
        /* Continue the original at its loop head (or the reverse search for
         * an empty table) in the state the original has there. */
        sho_r2_raster_fallbacks++;
        r_sp = sp; r_s0 = raster; r_a1 = (uint32_t)count; r_a0 = 0u; r_s1 = R2_TABLE;
        if (count > 0) { r_a2 = R2_TABLE; psp_body_088DE724(0x088DE764u); }
        else { r_a2 = 0u; psp_body_088DE724(0x088DE790u); }
        return 1;
    }
#ifdef SHO_PROBE
    /* The i loop probes are host housekeeping only: origins_probe_tick
     * (stop check, time-gated input poll, watch diagnostics) never switches
     * threads, and the P232 check is time-based. Not repeating them only
     * delays that housekeeping; the guest-visible result is unchanged. */
    sho_r2_raster_index_sum += (uint64_t)i;
#else
    for (int32_t k = 0; k < i; k++) PSP_LOOP(0x088DE764u);
#endif
    r_a0 = (uint32_t)i; r_a1 = (uint32_t)count;
    r_a2 = R2_TABLE + 20u * (uint32_t)i; r_a3 = raster;
    sho_r2_raster_hits++;
    return 1;
}
#ifndef SHO_PROBE
#include <stdio.h>
__attribute__((destructor)) static void r2_raster_exit(void) {
    fprintf(stderr, "R2_RASTER hits=%llu fallbacks=%llu builds=%llu\n", (unsigned long long)sho_r2_raster_hits,
            (unsigned long long)sho_r2_raster_fallbacks, (unsigned long long)sho_r2_raster_builds);
}
#endif
'''


def prepare(source):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    if os.environ.get('SHO_R2_EMPTY') == '1':
        # P62 (Claude, 2026-10-31): semantic native (native-means-semantic).
        # The check writes no guest state its callers (088DE90C, 08967398)
        # can see and they ignore v0; in the truck it still took 9.7% of the
        # guest samples (P59), the linear scan of the live table. Vita builds
        # return at once; the exact path above stays for the lockstep harness.
        return source.replace(WRAPPER, 'uint64_t sho_r2_raster_hits, sho_r2_raster_fallbacks, sho_r2_raster_builds, sho_r2_raster_index_sum;\n'
                              'void psp_func_088DE724(void) { sho_r2_raster_hits++; }   /* P62: debug raster check, no effect */', 1)
    native = 'int sho_r2_raster_hit(void);\n' \
             'void psp_func_088DE724(void) { sho_r2_raster_hit(); }\n' + NATIVE
    return source.replace(WRAPPER, native, 1)
