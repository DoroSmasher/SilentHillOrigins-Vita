/* Claude 177: COP1 add/sub/mul/div of the lean generated code
 * (prepare_c77.py), as compact calls; floats arrive in VFP registers.
 *
 * Both inputs normal or zero and the single-precision result normal: that
 * is the correctly rounded result, i.e. exactly (float)(double op), which the
 * 00.69 path (fpu_fast68.h) keeps; double rounding is innocuous for + - * /
 * since 53 >= 2*24+2. A zero result is kept only when exact from the inputs
 * (x+(-x), x-x, a zero factor, a zero dividend). Neither denormals nor a
 * flush-to-zero FPSCR can reach a kept result. Everything else, and any
 * fcr31 with RM != RN or the I/U enables, goes to sho_fpu68. The cause field
 * is cleared only when set: the same final fcr31 as 00.69. */
#include "fpu_fast68.h"
#include <string.h>

static inline __attribute__((always_inline)) int sho_f177_in(uint32_t x) {   /* normal or zero */
    return (x & 0x7F800000u) - 0x00800000u < 0x7F000000u || !(x << 1);
}
static inline __attribute__((always_inline)) float sho_f177(int op, float a, float b) {
    const uint32_t f = psp_cpu.fcr31;
    uint32_t ab, bb; memcpy(&ab, &a, 4); memcpy(&bb, &b, 4);
    if (__builtin_expect(!(f & SHO_FPU68_GUARD) && sho_fpu68_on && sho_f177_in(ab) && sho_f177_in(bb), 1)) {
        const float r = op == 0 ? a + b : op == 1 ? a - b : op == 2 ? a * b : a / b;
        uint32_t rb; memcpy(&rb, &r, 4);
        int keep = (rb & 0x7F800000u) - 0x00800000u < 0x7F000000u;
        if (!keep && !(rb << 1))
            keep = op == 0 ? a == -b : op == 1 ? a == b : op == 2 ? (!(ab << 1) || !(bb << 1)) : (!(ab << 1) && (bb << 1));
        if (__builtin_expect(keep, 1)) {
            if (__builtin_expect(f & PSP_FCR31_CAUSE, 0)) psp_cpu.fcr31 = f & ~PSP_FCR31_CAUSE;
            return r;
        }
    }
    return sho_fpu68(op, a, b);
}
float sho_f177_add(float a, float b) { return sho_f177(0, a, b); }
float sho_f177_sub(float a, float b) { return sho_f177(1, a, b); }
float sho_f177_mul(float a, float b) { return sho_f177(2, a, b); }
float sho_f177_div(float a, float b) { return sho_f177(3, a, b); }

/* Claude 229 (M1): the slow half of fpu229.h -- the old call, then the old
 * trap check of the generated code. */
#include "fpu229.h"
float sho_f229_slow(int op, float a, float b, uint32_t pc) {
    const float r = op == 0 ? sho_f177_add(a, b) : op == 1 ? sho_f177_sub(a, b) : sho_f177_mul(a, b);
    if (psp_fpu_trap_pending()) psp_unimplemented(pc, "FPU exception");
    return r;
}
