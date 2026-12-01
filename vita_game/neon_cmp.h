/* Fable vmrs1: NEON float compares that stay one NEON instruction.
 *
 * GCC 15's arm_neon.h writes vcgtq_f32/vcgeq_f32/vcltq_f32/vcleq_f32 (and the
 * 64-bit vcgt_f32...) as plain vector operators, (__a > __b), with no builtin
 * behind them. Without -funsafe-math-optimizations GCC will not lower such an
 * operator to NEON's vcgt.f32 (NEON flushes denormals, so it is not IEEE) and
 * splits it per lane: vmov lane -> s reg, vcmpe.f32, vmrs APSR_nzcv, it/mov,
 * store, reload. Every vmrs waits until the NEON/VFP pipeline has drained on
 * the Cortex-A9, so one q compare costs ~4 pipeline drains instead of one
 * instruction. vceqq_f32, vcagtq_f32 (vacgt), vabsq_f32, vmaxq_f32 are real
 * builtins and are fine; they are wrapped here only so callers can use one
 * family.
 *
 * Semantics versus the IEEE operator: identical for normal numbers, zeros
 * (+0 == -0), infinities and NaN (every ordered compare is false with a NaN
 * lane, so lt/le are the swapped gt/ge). The only difference is denormal
 * operands: Advanced SIMD always runs with flush-to-zero, so a denormal input
 * compares as a zero of the same sign (e.g. 1e-40 > 0 is false here, true in
 * IEEE). vadd/vsub/vmul intrinsics already flush the same way, so values
 * produced by NEON arithmetic are never denormal.
 *
 * The asm is not volatile: GCC may still CSE, hoist or drop unused compares. */
#ifndef SHO_NEON_CMP_H
#define SHO_NEON_CMP_H
#if defined(__ARM_NEON)
#include <arm_neon.h>

#define SHO_NEON_CMPQ_(name, insn) \
    static inline __attribute__((always_inline)) uint32x4_t name(float32x4_t a, float32x4_t b) { \
        uint32x4_t r; __asm__(insn " %q0, %q1, %q2" : "=w"(r) : "w"(a), "w"(b)); return r; }
#define SHO_NEON_CMPD_(name, insn) \
    static inline __attribute__((always_inline)) uint32x2_t name(float32x2_t a, float32x2_t b) { \
        uint32x2_t r; __asm__(insn " %P0, %P1, %P2" : "=w"(r) : "w"(a), "w"(b)); return r; }

SHO_NEON_CMPQ_(sho_vcgtq_f32, "vcgt.f32")   /* a >  b */
SHO_NEON_CMPQ_(sho_vcgeq_f32, "vcge.f32")   /* a >= b */
SHO_NEON_CMPQ_(sho_vceqq_f32, "vceq.f32")   /* a == b */
SHO_NEON_CMPD_(sho_vcgt_f32, "vcgt.f32")
SHO_NEON_CMPD_(sho_vcge_f32, "vcge.f32")
SHO_NEON_CMPD_(sho_vceq_f32, "vceq.f32")
#undef SHO_NEON_CMPQ_
#undef SHO_NEON_CMPD_

static inline __attribute__((always_inline)) uint32x4_t sho_vcltq_f32(float32x4_t a, float32x4_t b) { return sho_vcgtq_f32(b, a); }   /* a <  b */
static inline __attribute__((always_inline)) uint32x4_t sho_vcleq_f32(float32x4_t a, float32x4_t b) { return sho_vcgeq_f32(b, a); }   /* a <= b */
static inline __attribute__((always_inline)) uint32x2_t sho_vclt_f32(float32x2_t a, float32x2_t b) { return sho_vcgt_f32(b, a); }
static inline __attribute__((always_inline)) uint32x2_t sho_vcle_f32(float32x2_t a, float32x2_t b) { return sho_vcge_f32(b, a); }
/* Already single instructions through builtins (vabs.f32, vacgt.f32, vacge.f32). */
static inline __attribute__((always_inline)) float32x4_t sho_vabsq_f32(float32x4_t a) { return vabsq_f32(a); }
static inline __attribute__((always_inline)) uint32x4_t sho_vcaltq_f32(float32x4_t a, float32x4_t b) { return vcaltq_f32(a, b); }   /* |a| <  |b| */
static inline __attribute__((always_inline)) uint32x4_t sho_vcaleq_f32(float32x4_t a, float32x4_t b) { return vcaleq_f32(a, b); }   /* |a| <= |b| */
static inline __attribute__((always_inline)) uint32x4_t sho_vcagtq_f32(float32x4_t a, float32x4_t b) { return vcagtq_f32(a, b); }   /* |a| >  |b| */
static inline __attribute__((always_inline)) uint32x4_t sho_vcageq_f32(float32x4_t a, float32x4_t b) { return vcageq_f32(a, b); }   /* |a| >= |b| */
#else
/* Desktop vector tests (SHO_A2_VECTOR_TEST, SHO_PARTICLE_VECTOR_TEST) bring
 * their own scalar models of the intrinsics; the wrappers are those. */
#define sho_vcgtq_f32 vcgtq_f32
#define sho_vcgeq_f32 vcgeq_f32
#define sho_vceqq_f32 vceqq_f32
#define sho_vcltq_f32 vcltq_f32
#define sho_vcleq_f32 vcleq_f32
#define sho_vabsq_f32 vabsq_f32
#define sho_vcaltq_f32 vcaltq_f32
#endif
#endif
