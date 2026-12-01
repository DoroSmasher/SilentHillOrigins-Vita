/* Fable PX G1: the game's float cosine and sine (fdlibm cosf/sinf as the
 * PSP libm compiles them), used by the rotation builders of the matrix layer.
 *
 *   088F932C cosf, 088F9568 sinf: |x| <= pi/4 straight to a kernel, else
 *            reduce by pi/2 (088FBE78) and pick the kernel by quadrant;
 *            inf/NaN give +0 (this libm's choice).
 *   088FBE78 __ieee754_rem_pio2f (y[0], y[1] at a0, v0 = n); the huge-|x|
 *            path builds the three 24-bit limbs and calls the guest
 *            __kernel_rem_pio2f 088FC574 (not ported, never on the route).
 *   088F943C fabsf, 088FC42C __kernel_cosf, 088FCD98 __kernel_sinf.
 *
 * Adapted from Claude 305 (vita_game/trig305.inc, shadow-proved there), on the
 * phys_* COP1 helpers. Every operation in the MIPS's order and operand order;
 * the stack spills of the original (y[] of cos/sin) are not reproduced. */
#include "g1_common.h"

void physics_reference_088F932C(void), physics_reference_088F9568(void), physics_reference_088FBE78(void);
void psp_func_088F9454(void), physics_reference_088FC574(void);

/* 088FD2E0 copysignf */
static inline float g1_copysignf(float x, float y) { return phys_float((phys_bits(x) & 0x7FFFFFFFu) | (phys_bits(y) & 0x80000000u)); }

/* 088FD124 scalbnf(x, n) (fdlibm): x * 2^n by the exponent field, with the
 * MIPS's subnormal (* 2^25), overflow (huge * copysign(huge)) and underflow
 * (tiny * copysign(tiny)) branches. */
float g1_scalbnf(float x, int32_t n)
{
    uint32_t ix = phys_bits(x);
    int32_t k = (int32_t)((ix & 0x7F800000u) >> 23);
    float r = x;
    const float huge = g1_k(0x7149F2CAu), tiny = g1_k(0x0DA24260u);
    if (k == 0) {
        if (!(ix & 0x7FFFFFFFu)) return r;                         /* +-0 */
        r = g1_mul(r, g1_k(0x4C000000u));                          /* 2^25 */
        ix = phys_bits(r);
        k = (int32_t)((ix & 0x7F800000u) >> 23) - 25;
        if (n < -50000) return g1_mul(r, tiny);
    }
    if (k == 0xFF) return g1_add(r, r);                            /* inf or NaN */
    k += n;
    if (k >= 255) return g1_mul(g1_copysignf(huge, r), huge);
    if (k > 0) return phys_float((ix & 0x807FFFFFu) | ((uint32_t)k << 23));
    if (k < -24) return n > 50000 ? g1_mul(g1_copysignf(huge, r), huge) : g1_mul(g1_copysignf(tiny, r), tiny);
    return g1_mul(phys_float((ix & 0x807FFFFFu) | ((uint32_t)(k + 25) << 23)), g1_k(0x33000000u));
}

/* 088FC574 __kernel_rem_pio2f(x, y, e0, nx, prec, ipio2) (fdlibm float),
 * every operation in the MIPS's order. init_jk at 089E50B0, PIo2 at
 * 089E50BC; floorf is the guest's 088F9454 (not in this group). */
int32_t g1_kernel_rem_pio2(const float *x, float *y, int32_t e0, int32_t nx, int32_t prec, uint32_t ipio2, float *f0)
{
    const float zero = g1_k(0), one = g1_k(0x3F800000u), two8 = g1_k(0x43800000u), twon8 = g1_k(0x3B800000u);
    int32_t iq[20]; float f[20], q[20], fq[20];
    const int32_t jk = (int32_t)phys_r32(0x089E50B0u + 4u * (uint32_t)prec), jp = jk, jx = nx - 1;
    int32_t jv = (e0 - 3) / 8;   /* the MIPS divides toward zero (the sra/srl fix-up) */
    if (jv < 0) jv = 0;
    int32_t q0 = e0 - 8 * (jv + 1);
    const int32_t m = jx + jk;
    if (m >= 20 || jk >= 19) psp_unimplemented(0x088FC574u, "g1: rem_pio2 table overflow");
    for (int32_t i = 0, j = jv - jx; i <= m; i++, j++)
        f[i] = j < 0 ? zero : psp_cvt_s_w(phys_r32(ipio2 + 4u * (uint32_t)j));
    for (int32_t i = 0; i <= jk; i++) {
        float fw = zero;
        for (int32_t j = 0; j <= jx; j++) fw = g1_add(fw, g1_mul(x[j], f[jx + i - j]));
        q[i] = fw;
    }
    int32_t jz = jk, n, ih;
    float z;
    for (;;) {   /* recompute */
        z = q[jz];
        for (int32_t i = 0, j = jz; j > 0; i++, j--) {
            const float fw = psp_cvt_s_w((uint32_t)psp_f32_to_i32(g1_mul(z, twon8), PSP_RM_RZ));
            iq[i] = (int32_t)psp_f32_to_i32(g1_sub(z, g1_mul(fw, two8)), PSP_RM_RZ);
            z = g1_add(q[j - 1], fw);
        }
        z = g1_scalbnf(z, q0);
        PF(12) = g1_mul(z, g1_k(0x3E000000u));
        phys_stack_push(432);
        G1_CALL(088F9454, 0x088FC7A0u);   /* floorf */
        phys_stack_pop(432);
        z = g1_sub(z, g1_mul(PF(0), g1_k(0x41000000u)));
        n = (int32_t)psp_f32_to_i32(z, PSP_RM_RZ);
        z = g1_sub(z, psp_cvt_s_w((uint32_t)n));
        ih = 0;
        if (q0 > 0) {
            const int32_t i = iq[jz - 1] >> (8 - q0);
            n += i;
            iq[jz - 1] -= i << (8 - q0);
            ih = iq[jz - 1] >> (7 - q0);
        } else if (q0 == 0) ih = iq[jz - 1] >> 8;
        else if (!(z < g1_k(0x3F000000u))) ih = 2;
        if (ih > 0) {
            n += 1;
            int32_t carry = 0;
            for (int32_t i = 0; i < jz; i++) {
                const int32_t j = iq[i];
                if (!carry) { if (j) { carry = 1; iq[i] = 0x100 - j; } }
                else iq[i] = 0xFF - j;
            }
            if (q0 == 1) iq[jz - 1] &= 0x7F;
            else if (q0 == 2) iq[jz - 1] &= 0x3F;
            if (ih == 2) {
                z = g1_sub(one, z);
                if (carry) z = g1_sub(z, g1_scalbnf(one, q0));
            }
        }
        if (z == zero) {
            int32_t j = 0;
            for (int32_t i = jz - 1; i >= jk; i--) j |= iq[i];
            if (!j) {   /* need more terms */
                int32_t k = 1;
                while (iq[jk - k] == 0) k++;
                if (jz + k >= 20 || jx + jz + k >= 20) psp_unimplemented(0x088FC574u, "g1: rem_pio2 table overflow");
                for (int32_t i = jz + 1; i <= jz + k; i++) {
                    f[jx + i] = psp_cvt_s_w(phys_r32(ipio2 + 4u * (uint32_t)(jv + i)));
                    float fw = zero;
                    for (int32_t jj = 0; jj <= jx; jj++) fw = g1_add(fw, g1_mul(x[jj], f[jx + i - jj]));
                    q[i] = fw;
                }
                jz += k;
                continue;
            }
        }
        break;
    }
    if (z == zero) {
        jz -= 1; q0 -= 8;
        while (iq[jz] == 0) { jz--; q0 -= 8; }
    } else {
        z = g1_scalbnf(z, -q0);
        if (!(z < two8)) {
            const float fw = psp_cvt_s_w((uint32_t)psp_f32_to_i32(g1_mul(z, twon8), PSP_RM_RZ));
            iq[jz] = (int32_t)psp_f32_to_i32(g1_sub(z, g1_mul(fw, two8)), PSP_RM_RZ);
            jz += 1; q0 += 8;
            iq[jz] = (int32_t)psp_f32_to_i32(fw, PSP_RM_RZ);
        } else iq[jz] = (int32_t)psp_f32_to_i32(z, PSP_RM_RZ);
    }
    float fw = g1_scalbnf(one, q0);
    if (f0) *f0 = fw;   /* the MIPS's last f0 */
    for (int32_t i = jz; i >= 0; i--) { q[i] = g1_mul(fw, psp_cvt_s_w((uint32_t)iq[i])); fw = g1_mul(fw, twon8); }
    for (int32_t i = jz; i >= 0; i--) {
        float s = zero;
        for (int32_t k = 0; !(jp < k) && !(jz - i < k); k++) s = g1_add(s, g1_mul(phys_rf(0x089E50BCu + 4u * (uint32_t)k), q[i + k]));
        fq[jz - i] = s;
    }
    if (prec == 0) {
        float s = zero;
        for (int32_t i = jz; i >= 0; i--) s = g1_add(s, fq[i]);
        y[0] = ih ? phys_fneg(s) : s;
    } else if (prec == 1 || prec == 2) {
        float s = zero;
        for (int32_t i = jz; i >= 0; i--) s = g1_add(s, fq[i]);
        y[0] = ih ? phys_fneg(s) : s;
        s = g1_sub(fq[0], s);
        for (int32_t i = 1; i <= jz; i++) s = g1_add(s, fq[i]);
        y[1] = ih ? phys_fneg(s) : s;
    } else if (prec == 3) {
        for (int32_t i = jz; i > 0; i--) {
            const float fv = g1_add(fq[i - 1], fq[i]);
            fq[i] = g1_add(fq[i], g1_sub(fq[i - 1], fv)); fq[i - 1] = fv;
        }
        for (int32_t i = jz; i > 1; i--) {
            const float fv = g1_add(fq[i - 1], fq[i]);
            fq[i] = g1_add(fq[i], g1_sub(fq[i - 1], fv)); fq[i - 1] = fv;
        }
        float s = zero;
        for (int32_t i = jz; i >= 2; i--) s = g1_add(s, fq[i]);
        if (!ih) { y[0] = fq[0]; y[1] = fq[1]; y[2] = s; }
        else { y[0] = phys_fneg(fq[0]); y[1] = phys_fneg(fq[1]); y[2] = phys_fneg(s); }
    }
    return n & 7;
}

static float g1_kcos(float x, float y)                      /* 088FC42C */
{
    const uint32_t ix = phys_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x32000000u && !psp_f32_to_i32(x, PSP_RM_RZ)) return g1_k(0x3F800000u);
    const float z = g1_mul(x, x);
    float r = g1_mul(z, g1_k(0xAD47D74Eu));
    r = g1_add(r, g1_k(0x310F74F6u));
    r = g1_mul(z, r);
    r = g1_add(r, g1_k(0xB493F27Cu));
    r = g1_mul(z, r);
    const float xy = g1_mul(x, y);
    r = g1_add(r, g1_k(0x37D00D01u));
    r = g1_mul(z, r);
    const float hz = g1_mul(z, g1_k(0x3F000000u));
    r = g1_add(r, g1_k(0xBAB60B61u));
    r = g1_mul(z, r);
    r = g1_add(r, g1_k(0x3D2AAAABu));
    r = g1_mul(z, r);
    r = g1_mul(r, z);
    r = g1_sub(r, xy);
    if (ix < 0x3E99999Au) return g1_sub(g1_k(0x3F800000u), g1_sub(hz, r));
    const float qx = ix > 0x3F480000u ? g1_k(0x3E900000u) : g1_k(ix - 0x01000000u);
    const float h = g1_sub(hz, qx), a = g1_sub(g1_k(0x3F800000u), qx);
    return g1_sub(a, g1_sub(h, r));
}

static float g1_ksin(float x, float y, int iy)              /* 088FCD98 */
{
    const uint32_t ix = phys_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x32000000u && !psp_f32_to_i32(x, PSP_RM_RZ)) return x;
    const float z = g1_mul(x, x);
    float r = g1_mul(z, g1_k(0x2F2EC9D3u));
    r = g1_add(r, g1_k(0xB2D72F34u));
    r = g1_mul(z, r);
    r = g1_add(r, g1_k(0x3638EF1Bu));
    const float v = g1_mul(x, z);
    r = g1_mul(z, r);
    r = g1_add(r, g1_k(0xB9500D01u));
    r = g1_mul(z, r);
    r = g1_add(r, g1_k(0x3C088889u));
    if (!iy) return g1_add(x, g1_mul(v, g1_add(g1_mul(r, z), g1_k(0xBE2AAAABu))));
    float a = g1_mul(r, v);
    const float hy = g1_mul(y, g1_k(0x3F000000u)), vs = g1_mul(v, g1_k(0xBE2AAAABu));
    a = g1_sub(hy, a);
    a = g1_mul(z, a);
    a = g1_sub(a, y);
    a = g1_sub(a, vs);
    return g1_sub(x, a);
}

/* 088FBE78: x = n*pi/2 + y[0] + y[1]; y is guest memory (the caller's). The
 * small and medium ranges stay in C; returns n. */
static int32_t g1_rem_pio2(float x, float y[2], float *f0)
{
    const uint32_t hx = phys_bits(x), ix = hx & 0x7FFFFFFFu;
    if (ix < 0x3F490FD9u) { y[0] = x; y[1] = g1_k(0); return 0; }
    if (ix < 0x4016CBE4u) {                    /* |x| ~< 3pi/4: one step of pi/2 */
        const int pos = (int32_t)hx > 0, near = (ix & 0xFFFFFFF0u) == 0x3FC90FD0u;
        float z = pos ? g1_sub(x, g1_k(0x3FC90F80u)) : g1_add(x, g1_k(0x3FC90F80u));
        float t;
        if (near) { z = pos ? g1_sub(z, g1_k(0x37354400u)) : g1_add(z, g1_k(0x37354400u)); t = g1_k(0x2E85A308u); }
        else t = g1_k(0x37354443u);
        y[0] = pos ? g1_sub(z, t) : g1_add(z, t);
        const float d = g1_sub(z, y[0]);
        y[1] = pos ? g1_sub(d, t) : g1_add(d, t);
        return pos ? 1 : -1;
    }
    if (ix <= 0x43490F80u) {                   /* medium: n = rint(|x|*2/pi) */
        const float ax = g1_k(ix);
        if (f0) *f0 = ax;   /* fabsf's result */
        const float f = g1_add(g1_mul(ax, g1_k(0x3F22F984u)), g1_k(0x3F000000u));
        const int32_t n = psp_f32_to_i32(f, PSP_RM_RZ);
        const float fn = psp_cvt_s_w((uint32_t)n);
        const float w1 = g1_mul(fn, g1_k(0x3FC90F80u));
        float w = g1_mul(fn, g1_k(0x37354443u));
        float r = g1_sub(ax, w1);
        float y0 = g1_sub(r, w);
        const int full = n < 32 ? (ix & 0xFFFFFF00u) == phys_r32(0x089E4FE0u + ((uint32_t)n << 2) - 4u) : 1;
        if (full) {
            const int32_t j = (int32_t)ix >> 23;
            if (j - (int32_t)((phys_bits(y0) >> 23) & 0xFFu) >= 9) {     /* 2nd iteration */
                float t = r;
                w = g1_mul(fn, g1_k(0x37354400u));
                r = g1_sub(t, w);
                const float w2 = g1_mul(fn, g1_k(0x2E85A308u));
                t = g1_sub(t, r);
                w = g1_sub(w2, g1_sub(t, w));
                y0 = g1_sub(r, w);
                if (j - (int32_t)((phys_bits(y0) >> 23) & 0xFFu) >= 26) { /* 3rd iteration */
                    t = r;
                    w = g1_mul(fn, g1_k(0x2E85A300u));
                    r = g1_sub(r, w);
                    const float w3 = g1_mul(fn, g1_k(0x248D3132u));
                    t = g1_sub(t, r);
                    w = g1_sub(w3, g1_sub(t, w));
                    y0 = g1_sub(r, w);
                }
            }
        }
        const float y1 = g1_sub(g1_sub(r, y0), w);
        if ((int32_t)hx < 0) { y[0] = phys_fneg(y0); y[1] = phys_fneg(y1); return -n; }
        y[0] = y0; y[1] = y1; return n;
    }
    if (ix >= 0x7F800000u) { y[0] = y[1] = g1_k(0); return 0; }   /* inf or NaN */
    /* huge: three 24-bit limbs of |x|/2^e0 to __kernel_rem_pio2f */
    const int32_t e0 = ((int32_t)ix >> 23) - 134;
    float z = g1_k(ix - ((uint32_t)e0 << 23)), tx[3];
    for (int i = 0; i < 2; i++) {
        tx[i] = psp_cvt_s_w((uint32_t)psp_f32_to_i32(z, PSP_RM_RZ));
        z = g1_mul(g1_sub(z, tx[i]), g1_k(0x43800000u));
    }
    tx[2] = z;
    int32_t nx = 3;
    while (nx > 1 && tx[nx - 1] == 0.0f) nx--;
    int32_t n = g1_kernel_rem_pio2(tx, y, e0, nx, 2, 0x089E4CC8u, f0);
    if ((int32_t)hx < 0) { y[0] = phys_fneg(y[0]); y[1] = phys_fneg(y[1]); n = -n; }
    return n;
}

/* *n: the quadrant count when the argument was reduced (the MIPS leaves it in v0) */
static float g1_cosf_n(float x, int32_t *nq)
{
    const uint32_t ix = phys_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x3F490FD9u) return g1_kcos(x, g1_k(0));
    if (ix >= 0x7F800000u) return g1_k(0);
    float y[2];
    int32_t n;
    n = g1_rem_pio2(x, y, 0);
    *nq = n;
    switch (n & 3) {
    case 0: return g1_kcos(y[0], y[1]);
    case 1: return phys_fneg(g1_ksin(y[0], y[1], 1));
    case 2: return phys_fneg(g1_kcos(y[0], y[1]));
    default: return g1_ksin(y[0], y[1], 1);
    }
}

static float g1_sinf_n(float x, int32_t *nq)
{
    const uint32_t ix = phys_bits(x) & 0x7FFFFFFFu;
    if (ix < 0x3F490FD9u) return g1_ksin(x, g1_k(0), 0);
    if (ix >= 0x7F800000u) return g1_k(0);
    float y[2];
    int32_t n;
    n = g1_rem_pio2(x, y, 0);
    *nq = n;
    switch (n & 3) {
    case 0: return g1_ksin(y[0], y[1], 1);
    case 1: return g1_kcos(y[0], y[1]);
    case 2: return phys_fneg(g1_ksin(y[0], y[1], 1));
    default: return phys_fneg(g1_kcos(y[0], y[1]));
    }
}

float g1_cosf(float x) { int32_t n = 0; return g1_cosf_n(x, &n); }
float g1_sinf(float x) { int32_t n = 0; return g1_sinf_n(x, &n); }

/* Guest entries: f12 (f13, a0) in, f0 (and v0 as left) out. */
#ifndef PHYS_TRIG_ELSEWHERE   /* Vita: cosf/sinf belong to prepare_trig305 (P83) */
PHYS_ENTRY(088F932C) { int32_t n = (int32_t)PV0; PF(0) = g1_cosf_n(PF(12), &n); PV0 = (uint32_t)n; }
PHYS_ENTRY(088F9568) { int32_t n = (int32_t)PV0; PF(0) = g1_sinf_n(PF(12), &n); PV0 = (uint32_t)n; }
#endif
PHYS_ENTRY(088F943C) { PA0 = phys_bits(PF(12)) & 0x7FFFFFFFu; PA1 = 0x7FFFFFFFu; PF(0) = phys_float(PA0); }
PHYS_ENTRY(088FC42C) { PF(0) = g1_kcos(PF(12), PF(13)); }
PHYS_ENTRY(088FCD98) { PF(0) = g1_ksin(PF(12), PF(13), (int)PA0); }
PHYS_ENTRY(088FD124) { PF(0) = g1_scalbnf(PF(12), (int32_t)PA0); }
PHYS_ENTRY(088FC574)
{
    /* x: nx floats at a0, y: 1..3 floats at a1 (by prec); C on copies */
    const int32_t nx = (int32_t)PA3, prec = (int32_t)PT0;
    if (nx < 1 || nx > 10 || prec < 0 || prec > 2) { physics_reference_088FC574(); return; }   /* init_jk has 3 entries */
    const uint32_t xa = PA0, ya = PA1, e0 = PA2, ipio2 = PT1;
    float x[10], y[3];
    for (int32_t i = 0; i < nx; i++) x[i] = phys_rf(xa + 4u * (uint32_t)i);
    const int32_t n = g1_kernel_rem_pio2(x, y, (int32_t)e0, nx, prec, ipio2, &PF(0));
    const int cnt = prec == 0 ? 1 : prec == 3 ? 3 : 2;
    for (int i = 0; i < cnt; i++) phys_wf(ya + 4u * (uint32_t)i, y[i]);
    PV0 = (uint32_t)n;
}
PHYS_ENTRY(088FBE78)
{
    const uint32_t ya = PA0;
    float *yp = phys_map(ya, 8);
    if (!yp) { physics_reference_088FBE78(); return; }
    float y[2];
    const int32_t n = g1_rem_pio2(PF(12), y, &PF(0));
    phys_stf(yp, 0, y[0]); phys_stf(yp, 4, y[1]); phys_dirty(ya, 8);
    PV0 = (uint32_t)n;
}
