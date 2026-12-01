"""Claude 278 (D12 P1): native runs of the delta-morph accumulation in 089487AC.

089487AC applies morph-target deltas to a vertex array (truck p266 FN84:
2.1 calls/frame, 10.7 ms/frame, nearly all of it its own loops). A run table
of bytes (bit 7 set: the next byte&0x7F vertices carry deltas, clear: skip)
drives inner loops of the form, per vertex,
    dst.x = dst.x + w*src.x;  dst.y = ...;  dst.z = ...      (12-byte xyz)
for positions (loop 08948924) and normals (loop 08948A20). Each float went
through the emulated lwc1/swc1 with a write stamp per store.

The native path runs, at the fall-through entry of either loop, all but the
LAST vertex of the current run: same psp_fmul/psp_fadd in the same operand
order, the FPU trap test after each operation as the original does, direct
host pointers, one write mark over the span. The last vertex then runs
through the original loop body, which recomputes every register the loop
leaves behind (f12..f15, the reloaded run-table pointer and byte), so the
exit state is the original's by construction. Integer state advanced
natively: both pointers (+12 per vertex), the byte counter (&0xFF) and the
two element indices.

Declines (original path, untouched) when the write fast path is off
(observers, watches, profiling), a span is not one mapped piece, a pointer is
unaligned, the destination overlaps the source, the run byte or the run-table
pointer word, or the run has a single vertex.
"""

BODY = 'static void psp_body_089487AC(uint32_t _entry) {'

NATIVE = r'''
/* Claude 278: native delta-morph runs (vita_game/prepare_morph278.py). */
#include <psprecomp/mem.h>
#include <stdio.h>
extern int sho_mem_write_ok;
uint64_t sho_m278_runs, sho_m278_vertices, sho_m278_declined;
static int m278_overlaps(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) {
    /* R1-001 (Codex REA audit): psp_mem_ptr collapses mirrors with
     * addr & 0x3FFFFFFF, so 08810000 and 48810000 are the same bytes. */
    a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK;
    return (uint64_t)a < (uint64_t)b + bn && (uint64_t)b < (uint64_t)a + an;
}
/* Vertices handled natively: all but the last of the current run, or 0. */
static uint32_t m278_run(uint32_t dst, uint32_t src, uint32_t s0, uint32_t run, uint32_t ctr, float w) {
    if (!sho_mem_write_ok || ((dst | src) & 3u)) { sho_m278_declined++; return 0; }
    const uint32_t table = psp_read32(s0);
    const uint32_t cnt = psp_read8(table + run) & 0x7Fu;
    if (cnt <= ctr + 1u) return 0;
    const uint32_t k = cnt - ctr - 1u, bytes = 12u * k;
    if (m278_overlaps(dst, bytes, src, bytes) || m278_overlaps(dst, bytes, table + run, 1u) ||
        m278_overlaps(dst, bytes, s0, 4u)) { sho_m278_declined++; return 0; }
    float *d = (float *)psp_mem_ptr(dst, bytes);
    const float *s = (const float *)psp_mem_read_ptr(src, bytes);
    if (!d || !s) { sho_m278_declined++; return 0; }
    for (uint32_t i = 0; i < k; i++, d += 3, s += 3) {
        const float x = d[0], y = d[1], z = d[2];
        float p = psp_fmul(w, s[0]);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x0894892Cu, "FPU exception");
        d[0] = psp_fadd(x, p);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x08948938u, "FPU exception");
        p = psp_fmul(w, s[1]);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x08948944u, "FPU exception");
        d[1] = psp_fadd(y, p);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x0894894Cu, "FPU exception");
        p = psp_fmul(w, s[2]);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x08948960u, "FPU exception");
        d[2] = psp_fadd(z, p);
        if (psp_fpu_trap_pending()) psp_unimplemented(0x0894896Cu, "FPU exception");
    }
    psp_mem_mark_write(dst, bytes);
    sho_m278_vertices += k;
    if (!(++sho_m278_runs & 4095u))
        fprintf(stderr, "PERF MORPH278 runs=%llu vertices=%llu declined=%llu\n",
                (unsigned long long)sho_m278_runs, (unsigned long long)sho_m278_vertices,
                (unsigned long long)sho_m278_declined);
    return k;
}
'''

# Loop 08948924 (positions): dst a0, src a1, counter a2, indices t1/t0, run index t2.
LOOP1 = '\nL_08948924:'
CALL1 = ('    { const uint32_t k278 = m278_run(r_a0, r_a1, r_s0, r_t2, r_a2, psp_cpu.f[20]);\n'
         '      if (k278) { r_a0 += 12u * k278; r_a1 += 12u * k278; r_a2 = (r_a2 + k278) & 0xFFu;'
         ' r_t1 += k278; r_t0 += k278; } }')
# Loop 08948A20 (normals): dst a0, src t0, counter t1, indices a2/a1, run index a3.
LOOP2 = '\nL_08948A20:'
CALL2 = ('    { const uint32_t k278 = m278_run(r_a0, r_t0, r_s0, r_a3, r_t1, psp_cpu.f[20]);\n'
         '      if (k278) { r_a0 += 12u * k278; r_t0 += 12u * k278; r_t1 = (r_t1 + k278) & 0xFFu;'
         ' r_a2 += k278; r_a1 += k278; } }')


def prepare(source):
    """Lean (Vita) and raw (desktop lockstep) batches: the label line starts
    with the label in both; the call goes on the line before it."""
    if BODY not in source:
        return source
    assert source.count(BODY) == 1 and source.count(LOOP1) == 1 and source.count(LOOP2) == 1
    source = source.replace(BODY, NATIVE + BODY, 1)
    source = source.replace(LOOP1, '\n' + CALL1 + LOOP1, 1)
    return source.replace(LOOP2, '\n' + CALL2 + LOOP2, 1)
