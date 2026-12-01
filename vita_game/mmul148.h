/* Claude 148: the matrix chain (08991D30 and the palette loop of 08951530)
 * on NEON, with the VFPU file read and written as plain rows.
 *
 * Bank b of the VFPU file holds a 4x4 matrix as rows: row x is the 4 floats
 * at v[b*4 + x*32 .. +3], which is the quad lv.q loads from address + 16*x.
 * For the operands used here (vmmul v32,v4,v40 in 08991D30; vmmul v32,v12,v40
 * then v40,v0,v36 in the palette loop) the instruction computes D = S x T on
 * those rows: D[r][c] = dot(S row r, T column c), q = 0..3 in order. vidt v39
 * and v43 set column 3 of bank 1 and bank 2 to (0,0,0,1).
 *
 * Each product is rounded to float and summed from +0 in order (VMLA, not
 * fused): a few float ulps, inside the 2^-20 of sum|s*t| that
 * sho_vfpu_c_dot_check accepts. The data never leaves the NEON registers
 * between load and store; one mask decides at the end. The fast result is
 * refused, with nothing written, when an input is denormal, inf or NaN, when
 * an element is inf/NaN, or when an element is zero while sum|s*t| is not (a
 * cancellation, or an underflow that NEON flushed): the caller then runs the
 * original instructions. Every 256th product all 16 dots are checked against
 * psp_vfpu_dot; a failed check disables the fast dot and refuses.
 *
 * A one-shot benchmark on the device (c47) measured 8.3 us for sho_vmmul_c
 * and 2.2 us for a table-gathered NEON product: the gathers and NEON->ARM
 * transfers on the Cortex-A9 cost more than the arithmetic. */
#ifndef SHO_MMUL148_H
#define SHO_MMUL148_H
#include "vfpu_c.h"
#ifdef SHO_MATRIX_VECTOR_TEST
#include "tests/particle_vector_test.h"
#else
#include <arm_neon.h>
#endif

extern uint64_t sho_mm148_stats[4];   /* products, refusals, checks, check refusals */

typedef struct { float32x4_t r[4]; } m148;

/* Fixed matrix kernels may force the arithmetic into their span loop. Other
 * users retain the compiler's normal inlining policy. */
#ifndef SHO_MATRIX_ARITHMETIC
#define SHO_MATRIX_ARITHMETIC static inline
#define SHO_MATRIX_ARITHMETIC_LOCAL
#endif
SHO_MATRIX_ARITHMETIC m148 m148_load(const float *p) {
    m148 m;
        _Pragma("GCC unroll 4") for (int i = 0; i < 4; i++) m.r[i] = vld1q_f32(p + 4 * i); return m;
}
SHO_MATRIX_ARITHMETIC m148 m148_bank(const float *v, int b) {
    m148 m;
        _Pragma("GCC unroll 4") for (int i = 0; i < 4; i++) m.r[i] = vld1q_f32(v + b * 4 + i * 32); return m;
}
SHO_MATRIX_ARITHMETIC void m148_store(float *p, const m148 *m) {
    _Pragma("GCC unroll 4") for (int i = 0; i < 4; i++) vst1q_f32(p + 4 * i, m->r[i]);
}
SHO_MATRIX_ARITHMETIC void m148_store_bank(float *v, int b, const m148 *m) {
    _Pragma("GCC unroll 4") for (int i = 0; i < 4; i++) vst1q_f32(v + b * 4 + i * 32, m->r[i]);
}
/* vidt on column 3: rows 0..2 get 0, row 3 gets 1 in lane 3. */
SHO_MATRIX_ARITHMETIC m148 m148_idt(m148 m) {
    const uint32x4_t lane3 = vsetq_lane_u32(~0u, vdupq_n_u32(0), 3);
    _Pragma("GCC unroll 4") for (int i = 0; i < 3; i++) m.r[i] = vbslq_f32(lane3, vdupq_n_f32(0.0f), m.r[i]);
    m.r[3] = vbslq_f32(lane3, vdupq_n_f32(1.0f), m.r[3]);
    return m;
}
SHO_MATRIX_ARITHMETIC uint32x4_t m148_odd(const m148 *m) {     /* denormal, inf or NaN */
    uint32x4_t bad = vdupq_n_u32(0);
    _Pragma("GCC unroll 4") for (int i = 0; i < 4; i++) {
        const uint32x4_t u = vreinterpretq_u32_f32(m->r[i]), e = vandq_u32(u, vdupq_n_u32(0x7F800000u));
        bad = vorrq_u32(bad, vceqq_u32(e, vdupq_n_u32(0x7F800000u)));
        bad = vorrq_u32(bad, vandq_u32(vceqq_u32(e, vdupq_n_u32(0)), vtstq_u32(u, vdupq_n_u32(0x7FFFFFFFu))));
    }
    return bad;
}
/* D = S x T; flags in *bad the elements the fast sum may not give. */
SHO_MATRIX_ARITHMETIC m148 m148_mul(const m148 *s, const m148 *t, uint32x4_t *bad) {
    m148 d; float32x4_t ta[4];
    _Pragma("GCC unroll 4") for (int q = 0; q < 4; q++) ta[q] = vabsq_f32(t->r[q]);
    _Pragma("GCC unroll 4") for (int r = 0; r < 4; r++) {
        const float32x2_t lo = vget_low_f32(s->r[r]), hi = vget_high_f32(s->r[r]);
        const float32x4_t sa = vabsq_f32(s->r[r]);
        const float32x2_t alo = vget_low_f32(sa), ahi = vget_high_f32(sa);
        float32x4_t acc = vdupq_n_f32(0.0f), mag = vdupq_n_f32(0.0f);
        acc = vmlaq_lane_f32(acc, t->r[0], lo, 0); mag = vmlaq_lane_f32(mag, ta[0], alo, 0);
        acc = vmlaq_lane_f32(acc, t->r[1], lo, 1); mag = vmlaq_lane_f32(mag, ta[1], alo, 1);
        acc = vmlaq_lane_f32(acc, t->r[2], hi, 0); mag = vmlaq_lane_f32(mag, ta[2], ahi, 0);
        acc = vmlaq_lane_f32(acc, t->r[3], hi, 1); mag = vmlaq_lane_f32(mag, ta[3], ahi, 1);
        const uint32x4_t e = vandq_u32(vreinterpretq_u32_f32(acc), vdupq_n_u32(0x7F800000u));
        *bad = vorrq_u32(*bad, vceqq_u32(e, vdupq_n_u32(0x7F800000u)));
        *bad = vorrq_u32(*bad, vandq_u32(vceqq_f32(acc, vdupq_n_f32(0.0f)), vmvnq_u32(vceqq_f32(mag, vdupq_n_f32(0.0f)))));
        d.r[r] = acc;
    }
    return d;
}
SHO_MATRIX_ARITHMETIC int m148_any(uint32x4_t m) {
    const uint32x2_t h = vorr_u32(vget_low_u32(m), vget_high_u32(m));
    return (vget_lane_u32(h, 0) | vget_lane_u32(h, 1)) != 0;
}
#ifdef SHO_MATRIX_ARITHMETIC_LOCAL
#undef SHO_MATRIX_ARITHMETIC
#undef SHO_MATRIX_ARITHMETIC_LOCAL
#endif
/* The sampled check of one product: all 16 dots against psp_vfpu_dot. */
static inline int m148_check(const m148 *s, const m148 *t, const m148 *d) {
    float S[16], T[16], D[16];
    m148_store(S, s); m148_store(T, t); m148_store(D, d);
    sho_mm148_stats[2]++;
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
        const float y[4] = { T[c], T[4 + c], T[8 + c], T[12 + c] };
        sho_vfpu_c_dot_check(S + 4 * r, y, D[4 * r + c]);
    }
    if (!sho_vfpu_c_dot_ok) { sho_mm148_stats[3]++; return 0; }
    return 1;
}
static inline int m148_sample(void) { return !(++sho_mm148_stats[0] & 255u); }
static inline void m148_prefixes(void) {
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u;
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
}
#endif
