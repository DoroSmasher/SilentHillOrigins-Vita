/* FNPROF (2026-11-18, diagnostic, SHO_FNPROF=1): the cost of every game function.
 *
 * Every call made by the recompiled game code (build.py wraps each call statement
 * psp_func_X(); / psp_import_X(); after all other transforms) and every call through
 * psp_dispatch (indirect calls, and every call our native code makes into game code
 * through psp_call_guest) pushes the callee's address on a call stack kept per
 * guest thread and pops it on return. A native replacement is pushed under its game
 * address by its caller, so its time is its own and not its caller's.
 *
 * A sampler thread (fnprof.c) reads the running guest thread's stack 4000 times a
 * second and weights each sample by the real time since the previous one:
 *   inclusive = time with the function anywhere on the stack (it and what it calls),
 *   self      = time with it on top (its own code, and native code it runs without a
 *               further game call).
 * Calls are counted exactly (one counter a function). Totals per frame of the game
 * thread's iteration, apart for slow frames (>= 22 ms) and fast ones (< 17.5 ms).
 * Output: ux0:data/sho_native/fnprof.log every 10 s (scratch fnprof_read.py). */
#ifndef SHO_FNPROF_H
#define SHO_FNPROF_H
#include <stdint.h>

#define SHO_FP_DEPTH 128u
typedef struct { volatile uint32_t n; volatile uint32_t e[SHO_FP_DEPTH]; } sho_fp_stack;
extern sho_fp_stack sho_fp[32];
extern volatile int sho_prof_slot;
extern uint32_t *sho_fp_calls;   /* calls by (address - SHO_FP_LO) / 4 */
#define SHO_FP_LO 0x08800000u
#define SHO_FP_SPAN 0x00200000u   /* the game code: 08804000..089DAA98 */

static inline __attribute__((always_inline)) void SHO_FP_IN(uint32_t a) {
    sho_fp_stack *s = &sho_fp[(unsigned)sho_prof_slot & 31u];
    const uint32_t n = s->n;
    if (n < SHO_FP_DEPTH) s->e[n] = a;
    __asm__ volatile("" ::: "memory");   /* the entry before the depth (the sampler reads depth, then entries) */
    s->n = n + 1u;
    uint32_t *c = sho_fp_calls;
    if (c && a - SHO_FP_LO < SHO_FP_SPAN) c[(a - SHO_FP_LO) >> 2]++;
}
static inline __attribute__((always_inline)) void SHO_FP_OUT(void) {
    sho_fp_stack *s = &sho_fp[(unsigned)sho_prof_slot & 31u];
    const uint32_t n = s->n;
    if (n) s->n = n - 1u;
}
#endif
