/* 00.69: COP1 add/sub/mul/div fast path for generated game code.
 *
 * psp_fadd..psp_fdiv compute the exact answer in double and round it with
 * psp_round_mode, which under RN is exactly (float)exact; the rest of their
 * work is NaN/overflow/underflow classification and fcr31 flag bookkeeping.
 * This path does the same double arithmetic and keeps the result only when
 * it is a normal finite float or an exact zero: then the old path returns the
 * same bits and raises at most I (inexact). Everything else -- NaN, infinity,
 * overflow, divide by zero, tiny/denormal results -- takes the old function.
 *
 * Guard: RN rounding and the I and U trap enables off. O/Z/V enables (on at
 * reset, 0xE00) cannot fire on a kept result. The cause field is cleared,
 * so psp_fpu_trap_pending sees what it saw after the old path (I not
 * enabled). Sticky flags are not updated: the game never reads FCSR (no
 * `cfc1 $31` anywhere in the recompiled code; RESEARCH_GUEST_CODE_67.md).
 *
 * Every 4096th kept result is recomputed by the old function; a bit mismatch
 * returns the old result and disables the fast path for the session. */
#ifndef SHO_FPU_FAST68_H
#define SHO_FPU_FAST68_H
#include <psprecomp/recomp_rt.h>
#define SHO_FPU68_GUARD 0x00000183u   /* RM (bits 0-1), enable I (7), enable U (8) */
extern uint32_t sho_fpu68_on, sho_fpu68_fast;
extern uint64_t sho_fpu68_slow;
float sho_fpu68_check(int op, float a, float b, float r);
static inline __attribute__((always_inline)) float sho_fpu68(int op, float a, float b) {
    const uint32_t f = psp_cpu.fcr31;
    if (__builtin_expect(!(f & SHO_FPU68_GUARD) && sho_fpu68_on, 1)) {
        const double x = a, y = b;
        const double e = op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y;
        const float r = (float)e;
        const uint32_t rb = psp_f32_to_bits(r), k = rb & 0x7F800000u;
        /* Normal result, or a zero that is exact (the double comparison only
           for a zero result; an underflow to zero takes the old path). */
        if (__builtin_expect(k - 0x00800000u < 0x7F000000u, 1) || (!(rb << 1) && e == 0.0)) {
            psp_cpu.fcr31 = f & ~PSP_FCR31_CAUSE;
            if (__builtin_expect(!(++sho_fpu68_fast & 4095u), 0)) return sho_fpu68_check(op, a, b, r);
            return r;
        }
    }
    sho_fpu68_slow++;
    return op == 0 ? psp_fadd(a, b) : op == 1 ? psp_fsub(a, b) : op == 2 ? psp_fmul(a, b) : psp_fdiv(a, b);
}
/* Functions, not macros: the profiler wrapper calls them as (fn)(args). */
static inline __attribute__((always_inline)) float sho_fadd68(float a, float b) { return sho_fpu68(0, a, b); }
static inline __attribute__((always_inline)) float sho_fsub68(float a, float b) { return sho_fpu68(1, a, b); }
static inline __attribute__((always_inline)) float sho_fmul68(float a, float b) { return sho_fpu68(2, a, b); }
static inline __attribute__((always_inline)) float sho_fdiv68(float a, float b) { return sho_fpu68(3, a, b); }
#endif
