/* Claude 305: native cosf / sinf of the game (fdlibm float, REA R1 group
 * scalar-trigonometric-reduction + scalar-trig-kernels).
 *
 *   088F932C cosf, 088F9568 sinf; inside: 088FBE78 __ieee754_rem_pio2f
 *   (|x| <= 0x43490F80 only), 088F943C fabsf, 088FC42C __kernel_cosf,
 *   088FCD98 __kernel_sinf.
 *
 * Every COP1 operation is the generated code's, in its order, through the
 * same helper (lean: the c177 fast path with its sho_fpu68 fallback,
 * otherwise psp_fadd...), so the result bits and the final fcr31 are the
 * original's. Values stay in locals: the original's register temporaries
 * and its stack spills below sp (all dead at return) are not reproduced; f0
 * is the result, s0..s2, sp and ra are unchanged as in the original. A
 * larger |x| (the __kernel_rem_pio2f path) returns 0 so that the caller
 * runs the generated body. Probes and profiler attribution follow the
 * original's calls. Shadow proof: vita_game/tests/trig305_shadow_lockstep.py. */
#ifndef SHO_TRIG305
#define SHO_TRIG305
#ifdef psp_fadd   /* lean device batch: the same fast path as sho_f177 (lean177.c) */
static inline __attribute__((always_inline)) int t305_in(uint32_t x) {
    return (x & 0x7F800000u) - 0x00800000u < 0x7F000000u || !(x << 1);
}
static inline __attribute__((always_inline)) float t305_op(int op, float a, float b) {
    const uint32_t f = psp_cpu.fcr31;
    uint32_t ab, bb; memcpy(&ab, &a, 4); memcpy(&bb, &b, 4);
    if (__builtin_expect(!(f & SHO_FPU68_GUARD) && sho_fpu68_on && t305_in(ab) && t305_in(bb), 1)) {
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
    return sho_fpu68(op, a, b);
}
#define T305_ADD(a, b) t305_op(0, (a), (b))
#define T305_SUB(a, b) t305_op(1, (a), (b))
#define T305_MUL(a, b) t305_op(2, (a), (b))
#else
#define T305_ADD(a, b) psp_fadd((a), (b))
#define T305_SUB(a, b) psp_fsub((a), (b))
#define T305_MUL(a, b) psp_fmul((a), (b))
#endif
/* The generated code checks after each COP1 operation; enabled traps abort. */
#define T305_TRAP(pc) do { if (psp_fpu_trap_pending()) psp_unimplemented((pc), "FPU exception"); } while (0)
#define T305_K(b) psp_bits_to_f32(b)

#ifndef T305_ENTER
#define T305_ENTER(a) PSP_ENTER(a)
#endif
#ifdef psp_fadd
#define T305_PROF(a) (sho_prof_fn = (a))
#else
#define T305_PROF(a) ((void)0)
#endif

static float t305_kcos(float x, float y) {                 /* 088FC42C */
    T305_ENTER(0x088FC42Cu);
    const uint32_t ix = psp_f32_to_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x32000000u) {
        const uint32_t t = psp_f32_to_i32(x, PSP_RM_RZ); T305_TRAP(0x088FC45Cu);
        if (!t) return T305_K(0x3F800000u);
    }
    const float z = T305_MUL(x, x);
    float r = T305_MUL(z, T305_K(0xAD47D74Eu));
    r = T305_ADD(r, T305_K(0x310F74F6u));
    r = T305_MUL(z, r);
    r = T305_ADD(r, T305_K(0xB493F27Cu));
    r = T305_MUL(z, r);
    const float xy = T305_MUL(x, y);
    r = T305_ADD(r, T305_K(0x37D00D01u));
    r = T305_MUL(z, r);
    const float hz = T305_MUL(z, T305_K(0x3F000000u));
    r = T305_ADD(r, T305_K(0xBAB60B61u));
    r = T305_MUL(z, r);
    r = T305_ADD(r, T305_K(0x3D2AAAABu));
    r = T305_MUL(z, r);
    r = T305_MUL(r, z);
    r = T305_SUB(r, xy);
    T305_TRAP(0x088FC42Cu);
    float o;
    if (ix < 0x3E99999Au) {
        o = T305_SUB(T305_K(0x3F800000u), T305_SUB(hz, r));
    } else {
        const float qx = ix > 0x3F480000u ? T305_K(0x3E900000u) : T305_K(ix - 0x01000000u);
        const float h = T305_SUB(hz, qx);
        const float a = T305_SUB(T305_K(0x3F800000u), qx);
        o = T305_SUB(a, T305_SUB(h, r));
    }
    T305_TRAP(0x088FC42Cu);
    return o;
}

static float t305_ksin(float x, float y, int iy) {         /* 088FCD98 */
    T305_ENTER(0x088FCD98u);
    const uint32_t ix = psp_f32_to_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x32000000u) {
        const uint32_t t = psp_f32_to_i32(x, PSP_RM_RZ); T305_TRAP(0x088FCDC4u);
        if (!t) return x;
    }
    const float z = T305_MUL(x, x);
    float r = T305_MUL(z, T305_K(0x2F2EC9D3u));
    r = T305_ADD(r, T305_K(0xB2D72F34u));
    r = T305_MUL(z, r);
    r = T305_ADD(r, T305_K(0x3638EF1Bu));
    const float v = T305_MUL(x, z);
    r = T305_MUL(z, r);
    r = T305_ADD(r, T305_K(0xB9500D01u));
    r = T305_MUL(z, r);
    r = T305_ADD(r, T305_K(0x3C088889u));
    T305_TRAP(0x088FCD98u);
    float o;
    if (!iy) {
        float t = T305_MUL(r, z);
        t = T305_ADD(t, T305_K(0xBE2AAAABu));
        o = T305_ADD(x, T305_MUL(v, t));
    } else {
        float a = T305_MUL(r, v);
        const float hy = T305_MUL(y, T305_K(0x3F000000u));
        const float vs = T305_MUL(v, T305_K(0xBE2AAAABu));
        a = T305_SUB(hy, a);
        a = T305_MUL(z, a);
        a = T305_SUB(a, y);
        a = T305_SUB(a, vs);
        o = T305_SUB(x, a);
    }
    T305_TRAP(0x088FCD98u);
    return o;
}

/* 088FBE78 for |x| <= 0x43490F80; returns 0 for the __kernel_rem_pio2f range. */
static int t305_rem(float x, float y[2], int *nout) {
    const uint32_t hx = psp_f32_to_bits(x), ix = hx & 0x7FFFFFFFu;
    if (ix > 0x43490F80u) return 0;
    T305_ENTER(0x088FBE78u);
    if (ix < 0x3F490FD9u) { y[0] = x; y[1] = T305_K(0); *nout = 0; return 1; }
    if (ix < 0x4016CBE4u) {
        const int pos = (int32_t)hx > 0, near = (ix & 0xFFFFFFF0u) == 0x3FC90FD0u;
        float z = pos ? T305_SUB(x, T305_K(0x3FC90F80u)) : T305_ADD(x, T305_K(0x3FC90F80u));
        float t;
        if (near) {
            z = pos ? T305_SUB(z, T305_K(0x37354400u)) : T305_ADD(z, T305_K(0x37354400u));
            t = T305_K(0x2E85A308u);
        } else t = T305_K(0x37354443u);
        y[0] = pos ? T305_SUB(z, t) : T305_ADD(z, t);
        const float d = T305_SUB(z, y[0]);
        y[1] = pos ? T305_SUB(d, t) : T305_ADD(d, t);
        T305_TRAP(0x088FBE78u);
        *nout = pos ? 1 : -1;
        return 1;
    }
    T305_ENTER(0x088F943Cu);                                   /* fabsf */
    T305_PROF(0x088FBE78u);
    const float ax = T305_K(ix);
    float f12 = T305_MUL(ax, T305_K(0x3F22F984u));
    f12 = T305_ADD(f12, T305_K(0x3F000000u));
    const uint32_t n = psp_f32_to_i32(f12, PSP_RM_RZ); T305_TRAP(0x088FC064u);
    const float fn = psp_cvt_s_w(n); T305_TRAP(0x088FC074u);
    const float w1 = T305_MUL(fn, T305_K(0x3FC90F80u));
    float w = T305_MUL(fn, T305_K(0x37354443u));
    float r = T305_SUB(ax, w1);
    float y0 = T305_SUB(r, w);
    T305_TRAP(0x088FBE78u);
    int full = 1;
    if ((int32_t)n < 32) full = (ix & 0xFFFFFF00u) == psp_read32(0x089E4FE0u + (n << 2) - 4u);
    if (full) {
        const int32_t j = (int32_t)ix >> 23;
        if (j - (int32_t)((psp_f32_to_bits(y0) >> 23) & 0xFFu) >= 9) {
            float t = r;
            w = T305_MUL(fn, T305_K(0x37354400u));
            r = T305_SUB(t, w);
            const float w2 = T305_MUL(fn, T305_K(0x2E85A308u));
            t = T305_SUB(t, r);
            w = T305_SUB(t, w);
            w = T305_SUB(w2, w);
            y0 = T305_SUB(r, w);
            if (j - (int32_t)((psp_f32_to_bits(y0) >> 23) & 0xFFu) >= 26) {
                t = r;
                w = T305_MUL(fn, T305_K(0x2E85A300u));
                r = T305_SUB(r, w);
                const float w3 = T305_MUL(fn, T305_K(0x248D3132u));
                t = T305_SUB(t, r);
                w = T305_SUB(t, w);
                w = T305_SUB(w3, w);
                y0 = T305_SUB(r, w);
            }
            T305_TRAP(0x088FBE78u);
        }
    }
    float y1 = T305_SUB(r, y0);
    y1 = T305_SUB(y1, w);
    T305_TRAP(0x088FC180u);
    if ((int32_t)hx < 0) {
        y0 = psp_fneg_cop1(y0); y1 = psp_fneg_cop1(y1); T305_TRAP(0x088FC19Cu);
        *nout = -(int32_t)n;
    } else *nout = (int32_t)n;
    y[0] = y0; y[1] = y1;
    return 1;
}

static int t305_cos(float x, float *out) {                 /* 088F932C */
    const uint32_t ix = psp_f32_to_bits(x) & 0x7FFFFFFFu;
    float o;
    if (ix < 0x3F490FD9u) o = t305_kcos(x, T305_K(0));
    else if (ix >= 0x7F800000u) o = T305_K(0);
    else {
        float y[2]; int n;
        if (!t305_rem(x, y, &n)) return 0;
        T305_PROF(0x088F932Cu);
        switch (n & 3) {
        case 0: o = t305_kcos(y[0], y[1]); break;
        case 1: o = psp_fneg_cop1(t305_ksin(y[0], y[1], 1)); T305_TRAP(0x088F942Cu); break;
        case 2: o = psp_fneg_cop1(t305_kcos(y[0], y[1])); T305_TRAP(0x088F93F0u); break;
        default: o = t305_ksin(y[0], y[1], 1); break;
        }
    }
    T305_PROF(0x088F932Cu);
    *out = o;
    return 1;
}

static int t305_sin(float x, float *out) {                 /* 088F9568 */
    const uint32_t ix = psp_f32_to_bits(x) & 0x7FFFFFFFu;
    float o;
    if (ix < 0x3F490FD9u) o = t305_ksin(x, T305_K(0), 0);
    else if (ix >= 0x7F800000u) o = T305_K(0);
    else {
        float y[2]; int n;
        if (!t305_rem(x, y, &n)) return 0;
        T305_PROF(0x088F9568u);
        switch (n & 3) {
        case 0: o = t305_ksin(y[0], y[1], 1); break;
        case 1: o = t305_kcos(y[0], y[1]); break;
        case 2: o = psp_fneg_cop1(t305_ksin(y[0], y[1], 1)); T305_TRAP(0x088F9568u); break;
        default: o = psp_fneg_cop1(t305_kcos(y[0], y[1])); T305_TRAP(0x088F9568u); break;
        }
    }
    T305_PROF(0x088F9568u);
    *out = o;
    return 1;
}
#endif
