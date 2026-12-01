/* Claude 88: native RwV3dTransformPoint (08995EEC) and its engine-table
 * wrapper (089962C8), about 700 calls/frame at the truck.
 *
 * 08995EEC computes out = in.x*M.right + in.y*M.up + in.z*M.at + M.pos
 * (a0 = out, a1 = in, a2 = RwMatrix) with 9 mul.s and 9 add.s in a fixed
 * order. The generated code does each load/store through the guest memory
 * helpers and each COP1 op through sho_fpu68; here the inputs are read once
 * (psp_mem_read_block), every op uses the same rule as fpu_fast68.h
 * ((float)((double)a op (double)b), kept only for a normal or exactly zero
 * result under RN with the I/U enables off), and the 12 output bytes are
 * written once (psp_mem_write_block, which keeps barriers and generations).
 * Anything else -- a result the fast rule would not keep, unaligned or
 * unmapped operands, the write gate closed, or an output overlapping the
 * matrix words read after the first store -- runs the generated function,
 * before any side effect. Registers end as the original leaves them
 * (f0-f3, f12-f19, v0). Every 64th native call is replayed through the
 * generated function and compared bit for bit (12 bytes, 12 FPU registers,
 * v0); a mismatch disables the native path for the session.
 *
 * prepare_claude_leaf.py renames the generated entries to sho_leaf_ref_*. */
#include <psprecomp/recomp_rt.h>
#include <psprecomp/mem.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fpu_fast68.h"

extern volatile uint32_t sho_prof_fn;
extern unsigned sho_probe_budget;
extern int sho_mem_write_ok;
extern uint32_t sho_leaf_on;
void sho_probe_slow(uint32_t pc);
void sho_leaf_ref_08995EEC(void);
void sho_leaf_ref_089962C8(void);
#define PROBE(a) do { if (__builtin_expect(--sho_probe_budget == 0u, 0)) sho_probe_slow(a); } while (0)
#define R(n) psp_cpu.r[n]
#define F(n) psp_cpu.f[n]

static uint32_t xform88_on = 1;
static uint64_t xform88_stats[8];   /* native, fallback, checks, mismatches, wrapper native, wrapper fallback */
/* 88b: fallback reasons (gate/fcr31, operand range, overlap, FPU rule) and
   sampled wall of the native and of the generated path (1 call in 256 each). */
static uint64_t xform88_why[4], xform88_ns[6], xform88_calls;   /* ns: native sum/count, ref sum/count, empty timer pair sum/count */
uint64_t psp_os_mono_ns(void);

int sho_fast_read_block(void *dst, uint32_t addr, uint32_t n);          /* claude_sp.inc (mem.c) */
int sho_fast_write_block(uint32_t addr, const void *src, uint32_t n);
static int xf_overlap(uint32_t a, unsigned n, uint32_t b, unsigned m) {
    a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK;
    return (uint64_t)a + n > b && (uint64_t)b + m > a;
}
/* sho_fpu68's keep rule, without the fallback: 0 when the old path is needed. */
static inline int xf_op(int op, float a, float b, float *out) {
    const double x = a, y = b, e = op ? x * y : x + y;
    const float r = (float)e;
    const uint32_t rb = psp_f32_to_bits(r), k = rb & 0x7F800000u;
    *out = r;
    return k - 0x00800000u < 0x7F000000u || (!(rb << 1) && e == 0.0);
}
#define ADD(d, a, b) ok &= xf_op(0, a, b, &d)
#define MUL(d, a, b) ok &= xf_op(1, a, b, &d)

typedef struct { float out[3], f[12]; } xf_result;   /* f: f0 f1 f2 f3 f12..f19 */

/* Compute without side effects; 0 when the generated function must run. */
static int xform_compute(uint32_t dst, uint32_t src, uint32_t mtx, xf_result *q) {
    if (!sho_mem_write_ok || (psp_cpu.fcr31 & SHO_FPU68_GUARD) || !sho_fpu68_on) { xform88_why[0]++; return 0; }
    if ((dst | src | mtx) & 3u) { xform88_why[1]++; return 0; }
    if (xf_overlap(dst, 12, mtx + 52, 8)) { xform88_why[2]++; return 0; }   /* m13/m14 are read after the first store */
    float v[3], m[15];
    if (sho_fast_read_block(v, src, 12) || sho_fast_read_block(m, mtx, 60)) { xform88_why[1]++; return 0; }
    const float x = v[0], y = v[1], z = v[2];
    float f0, f12, f13, f14, f15, f16, f17, X, Y, Z, t;
    int ok = 1;
    MUL(f13, x, m[0]);  MUL(f15, y, m[4]);  MUL(f16, x, m[1]);  MUL(f17, y, m[5]);
    ADD(t, f13, f15);   f13 = t;
    MUL(f0, z, m[8]);   MUL(f12, x, m[2]);
    ADD(t, f16, f17);   f16 = t;
    MUL(f15, z, m[9]);
    ADD(t, f13, f0);    f13 = t;
    MUL(f14, y, m[6]);
    ADD(t, f16, f15);   f15 = t;
    ADD(X, f13, m[12]);
    ADD(t, f12, f14);   f12 = t;
    MUL(f17, z, m[10]);
    ADD(t, f12, f17);   f12 = t;
    ADD(Y, f15, m[13]);
    ADD(Z, f12, m[14]);
    if (!ok) { xform88_why[3]++; return 0; }
    q->out[0] = X; q->out[1] = Y; q->out[2] = Z;
    /* Final registers of the original: f0 z*m8, f1 m9, f2 m6, f3 m10,
       f12 Z, f13 m14, f14 y*m6, f15 x*m1+y*m5+z*m9, f16 x*m1+y*m5,
       f17 z*m10, f18 m12, f19 z. */
    const float fr[12] = { f0, m[9], m[6], m[10], Z, m[14], f14, f15, f16, f17, m[12], z };
    memcpy(q->f, fr, sizeof fr);
    return 1;
}
/* 0 when nothing could be written (unmapped): the caller runs the original. */
static int xform_commit(uint32_t dst, const xf_result *q) {
    if (sho_fast_write_block(dst, q->out, 12)) return 0;
    F(0) = q->f[0]; F(1) = q->f[1]; F(2) = q->f[2]; F(3) = q->f[3];
    for (int i = 0; i < 8; i++) F(12 + i) = q->f[4 + i];
    psp_cpu.fcr31 &= ~PSP_FCR31_CAUSE;
    R(2) = dst;
    return 1;
}
static int xform_same(uint32_t dst, const xf_result *q) {
    float out[3]; sho_fast_read_block(out, dst, 12);
    if (memcmp(out, q->out, 12) || R(2) != dst) return 0;
    const float fr[12] = { F(0), F(1), F(2), F(3), F(12), F(13), F(14), F(15), F(16), F(17), F(18), F(19) };
    return !memcmp(fr, q->f, sizeof fr);
}
static void xform88_report(void) {
    static uint64_t last[8], lastwhy[4], lastns[6];
    uint64_t ns[6];
    for (int i = 0; i < 6; i++) { ns[i] = xform88_ns[i] - lastns[i]; lastns[i] = xform88_ns[i]; }
    fprintf(stderr, "PERF XFORM88 native=%llu fallback=%llu checks=%llu mismatches=%llu wrapper_native=%llu wrapper_fallback=%llu"
            " why_gate=%llu why_range=%llu why_overlap=%llu why_fpu=%llu native_ns=%.0f ref_ns=%.0f timer_ns=%.0f on=%u leaf=%u\n",
            (unsigned long long)(xform88_stats[0] - last[0]), (unsigned long long)(xform88_stats[1] - last[1]),
            (unsigned long long)(xform88_stats[2] - last[2]), (unsigned long long)(xform88_stats[3] - last[3]),
            (unsigned long long)(xform88_stats[4] - last[4]), (unsigned long long)(xform88_stats[5] - last[5]),
            (unsigned long long)(xform88_why[0] - lastwhy[0]), (unsigned long long)(xform88_why[1] - lastwhy[1]),
            (unsigned long long)(xform88_why[2] - lastwhy[2]), (unsigned long long)(xform88_why[3] - lastwhy[3]),
            ns[1] ? (double)ns[0] / ns[1] : 0.0, ns[3] ? (double)ns[2] / ns[3] : 0.0, ns[5] ? (double)ns[4] / ns[5] : 0.0, xform88_on, sho_leaf_on);
    memcpy(last, xform88_stats, sizeof last); memcpy(lastwhy, xform88_why, sizeof lastwhy);
}
/* The body shared by both entries; ra/pc are whatever the caller left. */
static void xform_entry(void) {
    const uint32_t dst = R(4), src = R(5), mtx = R(6);
    const uint64_t n = ++xform88_calls;
    if (__builtin_expect(!(n & 0xFFFFu), 0)) xform88_report();
    /* Timing samples: call n%256==1 times the native path, n%256==129 the
       generated one (us clock, averaged over many samples). */
    const int time_native = (n & 255u) == 1u, time_ref = (n & 255u) == 129u;
    if ((n & 255u) == 65u) { const uint64_t c = psp_os_mono_ns(); xform88_ns[4] += psp_os_mono_ns() - c; xform88_ns[5]++; }
    if (time_ref) {
        const uint64_t a = psp_os_mono_ns(); sho_leaf_ref_08995EEC();
        xform88_ns[2] += psp_os_mono_ns() - a; xform88_ns[3]++; xform88_stats[1]++; return;
    }
    const uint64_t a = time_native ? psp_os_mono_ns() : 0;
    xf_result q;
    if (!xform88_on || !xform_compute(dst, src, mtx, &q)) { xform88_stats[1]++; sho_leaf_ref_08995EEC(); return; }
    if (__builtin_expect(!(++xform88_stats[0] & 63u), 0)) {
        /* Sampled check: the generated function on the same state. */
        xform88_stats[2]++;
        sho_leaf_ref_08995EEC();
        if (!xform_same(dst, &q)) { xform88_stats[3]++; xform88_on = 0; fprintf(stderr, "XFORM88 MISMATCH dst=%08X src=%08X m=%08X; native path off\n", dst, src, mtx); }
        return;
    }
    if (!xform_commit(dst, &q)) { xform88_why[1]++; xform88_stats[1]++; sho_leaf_ref_08995EEC(); return; }
    if (time_native) { xform88_ns[0] += psp_os_mono_ns() - a; xform88_ns[1]++; }
}
void psp_func_08995EEC(void) {
    if (!sho_leaf_on) { sho_leaf_ref_08995EEC(); return; }
    sho_prof_fn = 0x08995EECu;
    PROBE(0x08995EECu);
    xform_entry();
}
/* 089962C8: s0 = a0; jalr *(*(0x08CF8634) + *(0x08D8AC0C) + 8) with a0 = s0,
   a1/a2 unchanged; returns v0 = s0. Native only when the table entry is
   08995EEC; the save/restore of s0/ra to the dead stack slots is not done. */
void psp_func_089962C8(void) {
    if (!sho_leaf_on || !xform88_on) { sho_leaf_ref_089962C8(); return; }
    const uint32_t engine = psp_read32(0x08CF8634u), offset = psp_read32(0x08D8AC0Cu);
    const uint32_t target = psp_read32(engine + offset + 8u);
    if (target != 0x08995EECu) { xform88_stats[5]++; sho_leaf_ref_089962C8(); return; }
    sho_prof_fn = 0x089962C8u;
    PROBE(0x089962C8u);
    xform88_stats[4]++;
    const uint32_t s0 = R(4), ra = R(31);
    R(7) = target; R(8) = offset; R(31) = 0x08996300u;
    sho_prof_fn = 0x08995EECu; PROBE(0x08995EECu);
    xform_entry();
    sho_prof_fn = 0x089962C8u;
    R(4) = s0; R(2) = s0; R(31) = ra;
}
