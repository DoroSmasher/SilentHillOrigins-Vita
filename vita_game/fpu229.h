/* Claude 229 (M1): COP1 add/sub/mul of the lean generated code inline.
 *
 * The fast path is sho_f177 (lean177.c) word for word: same guard, same
 * input/result classes, same cause clearing. After it no FPU trap can be
 * pending: the cause field is zero, and E cannot be set on entry because
 * every previous operation either passed this check or stopped the game.
 * So the trap check that followed each call moves into the out-of-line slow
 * path, which is the old call followed by the old check. */
#ifndef SHO_FPU229_H
#define SHO_FPU229_H
#include <stdint.h>
#include <string.h>
#include <psprecomp/recomp_rt.h>
extern uint32_t sho_fpu68_on;
void psp_unimplemented(uint32_t, const char *);
float sho_f229_slow(int op, float a, float b, uint32_t pc);
static inline __attribute__((always_inline)) int sho_f229_in(uint32_t x) {   /* normal or zero */
    return (x & 0x7F800000u) - 0x00800000u < 0x7F000000u || !(x << 1);
}
static inline __attribute__((always_inline)) float sho_f229(int op, float a, float b, uint32_t pc) {
    const uint32_t f = psp_cpu.fcr31;
    uint32_t ab, bb; memcpy(&ab, &a, 4); memcpy(&bb, &b, 4);
    if (__builtin_expect(!(f & 0x00000183u) && sho_fpu68_on && sho_f229_in(ab) && sho_f229_in(bb), 1)) {
        const float r = op == 0 ? a + b : op == 1 ? a - b : a * b;
        uint32_t rb; memcpy(&rb, &r, 4);
        int keep = (rb & 0x7F800000u) - 0x00800000u < 0x7F000000u;
        if (!keep && !(rb << 1))
            keep = op == 0 ? a == -b : op == 1 ? a == b : (!(ab << 1) || !(bb << 1));
        if (__builtin_expect(keep, 1)) {
            if (__builtin_expect(f & PSP_FCR31_CAUSE, 0)) psp_cpu.fcr31 = f & ~PSP_FCR31_CAUSE;
            return r;
        }
    }
    return sho_f229_slow(op, a, b, pc);
}
#endif
