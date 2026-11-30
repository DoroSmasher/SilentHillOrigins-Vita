/* 00.91-c2 (Claude): inline VFPU fast paths for generated game code.
 *
 * The generated code calls psp_vdot(20, 4, 4, 3) and the like with constant
 * register numbers. psp_* in vfpu.c are out-of-line: each call decodes the
 * registers, walks the prefix state and, for vdot, emulates the PSP dot
 * product bit by bit in integers. Here the register decode is the same
 * function made inline, so a constant call site folds to fixed lane indices.
 *
 * Fast path only with identity prefixes (the overwhelmingly common case);
 * anything else calls the original. Results:
 *  - vadd/vsub/vmul/vscl: the same lane formulas as vfpu.c (vin/vout), so
 *    bit-identical to the original.
 *  - vdot: products and sum in double, rounded once to float -- not the PSP's
 *    own accumulation, within a unit or two of the last bit. Denormal/inf/NaN
 *    inputs and non-normal results take the original. Every 256th fast dot is
 *    recomputed by psp_vfpu_dot; a difference beyond 2^-20 of sum|s*t| (the
 *    scale of the PSP's own accumulation error) returns the exact result and
 *    disables the fast dot for the session.
 * sho_vfpu_c_on selects fast (1) or original (0) for a same-build A/B. */
#ifndef SHO_VFPU_C_H
#define SHO_VFPU_C_H
#include <psprecomp/vfpu.h>
#include <psprecomp/recomp_rt.h>
#include <stdint.h>

extern uint32_t sho_vfpu_c_on, sho_vfpu_c_dot_ok;
extern uint32_t sho_vfpu_c_fast, sho_vfpu_c_slow, sho_vfpu_c_dot_fast;
float sho_vfpu_c_dot_check(const float s[4], const float t[4], float fast);
extern uint32_t sho_matrix104_on;
int sho_matrix104_get(int size,const float a[4][4],const float b[4][4],float out[4][4]);
void sho_matrix104_put(int size,const float a[4][4],const float b[4][4],const float out[4][4]);
int sho_matrix104_peek(int size,const float a[4][4],const float b[4][4],float out[4][4]);

#define SHO_VC_INLINE static inline __attribute__((always_inline))

SHO_VC_INLINE int sho_vc_regs(uint32_t vreg, int size, int out[4]) {
    const int mtx = (vreg >> 2) & 7, col = vreg & 3;
    int transpose = (vreg >> 5) & 1, row = 0, len = 1;
    switch (size) {
    case 1: row = (vreg >> 5) & 3; transpose = 0; len = 1; break;
    case 2: row = (vreg >> 5) & 2; len = 2; break;
    case 3: row = (vreg >> 6) & 1; len = 3; break;
    default: row = (vreg >> 5) & 2; len = 4; break;
    }
    for (int i = 0; i < len; i++) {
        const int step = (row + i) & 3;
        out[i] = transpose ? mtx * 4 + step * 32 + col : mtx * 4 + col * 32 + step;
    }
    return len;
}
/* Identity prefixes: PFXS/PFXT 0xE4, PFXD 0. */
SHO_VC_INLINE int sho_vc_plain(void) {
    return psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] == 0xE4u && psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] == 0xE4u &&
           psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] == 0u;
}
SHO_VC_INLINE float sho_vc_in(float f) {
    const uint32_t b = psp_f32_to_bits(f);
    return (b & 0x7F800000u) ? f : psp_bits_to_f32(b & 0x80000000u);
}
SHO_VC_INLINE float sho_vc_out(float r, uint32_t nan_sign) {
    const uint32_t b = psp_f32_to_bits(r), e = b & 0x7F800000u;
    if (e == 0x7F800000u) return (b & 0x007FFFFFu) ? psp_bits_to_f32(0x7F800001u | nan_sign) : r;
    return e ? r : psp_bits_to_f32(b & 0x80000000u);
}
SHO_VC_INLINE uint32_t sho_vc_sign(float f) { return psp_f32_to_bits(f) & 0x80000000u; }

/* Fable V1 (2026-11-01): swizzle-only S/T prefixes (lane selects, no abs,
 * constant or negate bits) with no D prefix take the fast path as well: the
 * physics solver's broadcasts (vpfxt [x,x,x,x] .. [w,w,w,w] before vmul) sent
 * every such op to the out-of-line vfpu.c path (089A7C80 alone 1.5 ms a frame
 * in fights, fab14). Same as vfpu.c read_src: the whole operand is read first,
 * lanes past the size read 0, then the lane formula, then the prefixes are
 * consumed (eat_prefixes). */
SHO_VC_INLINE int sho_vc_swizzle_only(void) {
    return !(psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] & ~0xFFu) && !(psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] & ~0xFFu) &&
           psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] == 0u;
}
SHO_VC_INLINE void sho_vc_eat(void) {
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
}
#define SHO_VC_BINOP(name, expr)                                                         \
    SHO_VC_INLINE void sho_##name##_c(uint32_t vd, uint32_t vs, uint32_t vt, int size) { \
        if (!sho_vfpu_c_on) { sho_vfpu_c_slow++; psp_##name(vd, vs, vt, size); return; } \
        int rs[4], rt[4], rd[4];                                                         \
        float out[4];                                                                    \
        if (sho_vc_plain()) {                                                            \
            const int n = sho_vc_regs(vs, size, rs); sho_vc_regs(vt, size, rt); sho_vc_regs(vd, size, rd); \
            for (int i = 0; i < n; i++) { const float a = psp_cpu.v[rs[i]], b = psp_cpu.v[rt[i]]; out[i] = (expr); } \
            for (int i = 0; i < n; i++) psp_cpu.v[rd[i]] = out[i];                       \
        } else if (sho_vc_swizzle_only()) {                                              \
            const uint32_t ps = psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS], pt = psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT]; \
            const int n = sho_vc_regs(vs, size, rs); sho_vc_regs(vt, size, rt); sho_vc_regs(vd, size, rd); \
            float si[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, ti[4] = { 0.0f, 0.0f, 0.0f, 0.0f };  \
            for (int i = 0; i < n; i++) { si[i] = psp_cpu.v[rs[i]]; ti[i] = psp_cpu.v[rt[i]]; } \
            for (int i = 0; i < n; i++) { const float a = si[ps >> (i * 2) & 3u], b = ti[pt >> (i * 2) & 3u]; out[i] = (expr); } \
            for (int i = 0; i < n; i++) psp_cpu.v[rd[i]] = out[i];                       \
            sho_vc_eat();                                                                \
        } else { sho_vfpu_c_slow++; psp_##name(vd, vs, vt, size); return; }              \
        sho_vfpu_c_fast++;                                                               \
    }
SHO_VC_BINOP(vadd, sho_vc_out(sho_vc_in(a) + sho_vc_in(b), 0))
SHO_VC_BINOP(vsub, sho_vc_out(sho_vc_in(a) - sho_vc_in(b), 0))
SHO_VC_BINOP(vmul, sho_vc_out(sho_vc_in(a) * sho_vc_in(b), sho_vc_sign(a) ^ sho_vc_sign(b)))
/* Fable V1: vmin/vmax in vfpu.c's order (vkey: sign-magnitude bits, an
 * exponent of 0 as zero); ties give t, the bits move untouched. */
SHO_VC_INLINE int32_t sho_vc_key(float f) {
    const uint32_t b = psp_f32_to_bits(f);
    if (!(b & 0x7F800000u)) return 0;
    const int32_t m = (int32_t)(b & 0x7FFFFFFFu);
    return (b >> 31) ? -m : m;
}
SHO_VC_BINOP(vmin, sho_vc_key(a) < sho_vc_key(b) ? a : b)
SHO_VC_BINOP(vmax, sho_vc_key(a) > sho_vc_key(b) ? a : b)

SHO_VC_INLINE void sho_vscl_c(uint32_t vd, uint32_t vs, uint32_t vt, int size) {
    if (!sho_vfpu_c_on || !sho_vc_plain()) { sho_vfpu_c_slow++; psp_vscl(vd, vs, vt, size); return; }
    int rs[4], rt[4], rd[4];
    const int n = sho_vc_regs(vs, size, rs); sho_vc_regs(vt, 1, rt); sho_vc_regs(vd, size, rd);
    const float k = psp_cpu.v[rt[0]];
    float out[4];
    for (int i = 0; i < n; i++) {
        const float a = psp_cpu.v[rs[i]];
        out[i] = sho_vc_out(sho_vc_in(a) * sho_vc_in(k), sho_vc_sign(a) ^ sho_vc_sign(k));
    }
    for (int i = 0; i < n; i++) psp_cpu.v[rd[i]] = out[i];
    sho_vfpu_c_fast++;
}

SHO_VC_INLINE void sho_vdot_c(uint32_t vd, uint32_t vs, uint32_t vt, int size) {
    if (!sho_vfpu_c_on || !sho_vfpu_c_dot_ok || !sho_vc_plain()) { sho_vfpu_c_slow++; psp_vdot(vd, vs, vt, size); return; }
    int rs[4], rt[4], rd[4];
    const int n = sho_vc_regs(vs, size, rs); sho_vc_regs(vt, size, rt); sho_vc_regs(vd, 1, rd);
    float s[4] = {0, 0, 0, 0}, t[4] = {0, 0, 0, 0};
    uint32_t odd = 0;
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        s[i] = psp_cpu.v[rs[i]]; t[i] = psp_cpu.v[rt[i]];
        const uint32_t es = psp_f32_to_bits(s[i]) & 0x7F800000u, et = psp_f32_to_bits(t[i]) & 0x7F800000u;
        /* zero is fine; denormal, inf or NaN go to the exact path */
        odd |= (es == 0x7F800000u) | (et == 0x7F800000u) |
               (!es && (psp_f32_to_bits(s[i]) << 1)) | (!et && (psp_f32_to_bits(t[i]) << 1));
        sum += (double)s[i] * (double)t[i];
    }
    float r = (float)sum;
    const uint32_t er = psp_f32_to_bits(r) & 0x7F800000u;
    /* A zero result keeps the exact path too: the PSP's sign of zero is its own. */
    if (odd || er == 0x7F800000u || !er) { sho_vfpu_c_slow++; psp_vdot(vd, vs, vt, size); return; }
    if (__builtin_expect(!(++sho_vfpu_c_dot_fast & 255u), 0)) r = sho_vfpu_c_dot_check(s, t, r);
    psp_cpu.v[rd[0]] = r;
    sho_vfpu_c_fast++;
}

/* 00.91-c4: vmmul. Same element formula and matrix layout as vfpu.c (sixteen
 * psp_vfpu_dot calls on a 4x4); here each element is a double sum rounded once,
 * with the vdot rules: denormal/inf/NaN inputs or a non-normal nonzero result
 * take psp_vfpu_dot for that element; an all-zero-product element is +0, as the
 * PSP unit gives; every 256th fast element is checked against psp_vfpu_dot.
 * vmmul ignores prefixes and consumes them, so the fast path does not depend on
 * them. Gated by sho_vfpu_c_on/sho_vfpu_c_dot_ok like vdot. */
SHO_VC_INLINE void sho_vc_mcols(uint32_t vd, int size, int cols[4][4]) {
    const int mtx = (vd >> 2) & 7, col = vd & 3, transpose = (vd >> 5) & 1;
    const int row = size == 3 ? (vd >> 6) & 1 : (vd >> 5) & 2;
    for (int c = 0; c < size; c++)
        for (int r = 0; r < size; r++) {
            const int cc = (col + c) & 3, rr = (row + r) & 3;
            cols[c][r] = transpose ? mtx * 4 + rr * 32 + cc : mtx * 4 + cc * 32 + rr;
        }
}
SHO_VC_INLINE int sho_vc_odd(float f) {        /* denormal, inf or NaN */
    const uint32_t b = psp_f32_to_bits(f), e = b & 0x7F800000u;
    return e == 0x7F800000u || (!e && (b << 1));
}
SHO_VC_INLINE void sho_vmmul_c(uint32_t vd, uint32_t vs, uint32_t vt, int size) {
    if (!sho_vfpu_c_on || !sho_vfpu_c_dot_ok) { sho_vfpu_c_slow++; psp_vmmul(vd, vs, vt, size); return; }
    int cs[4][4], ct[4][4], cd[4][4];
    sho_vc_mcols(vs, size, cs); sho_vc_mcols(vt, size, ct); sho_vc_mcols(vd, size, cd);
    float a[4][4]={0}, b[4][4]={0}, out[4][4]={0};
    for (int c = 0; c < size; c++)
        for (int r = 0; r < size; r++) { a[c][r] = psp_cpu.v[cs[c][r]]; b[c][r] = psp_cpu.v[ct[c][r]]; }
    int memo104=sho_matrix104_on && sho_vc_plain();
    if(memo104 && sho_matrix104_get(size,a,b,out))goto matrix104_write;
    for (int c = 0; c < size; c++)
        for (int r = 0; r < size; r++) {
            float x[4] = {0, 0, 0, 0}, y[4] = {0, 0, 0, 0};
            uint32_t odd = 0;
            double sum = 0.0, mag = 0.0;
            for (int k = 0; k < size; k++) {
                x[k] = a[r][k]; y[k] = b[c][k];
                odd |= sho_vc_odd(x[k]) | sho_vc_odd(y[k]);
                const double p = (double)x[k] * (double)y[k];
                sum += p; mag += p < 0 ? -p : p;
            }
            float v = (float)sum;
            const uint32_t ev = psp_f32_to_bits(v) & 0x7F800000u;
            if (odd || ev == 0x7F800000u || (!ev && mag != 0.0)) v = psp_vfpu_dot(x, y);
            else if (!ev) v = 0.0f;                                  /* every product zero: +0 */
            else if (__builtin_expect(!(++sho_vfpu_c_dot_fast & 255u), 0)) v = sho_vfpu_c_dot_check(x, y, v);
            out[c][r] = v;
        }
    /* No destination was written yet. On a sampled mismatch redo the entire
     * instruction from the unchanged register file, including aliased inputs. */
    if (__builtin_expect(!sho_vfpu_c_dot_ok, 0)) {
        sho_vfpu_c_slow++; psp_vmmul(vd, vs, vt, size); return;
    }
    if(memo104)sho_matrix104_put(size,a,b,out);
matrix104_write:
    for (int c = 0; c < size; c++)
        for (int r = 0; r < size; r++) psp_cpu.v[cd[c][r]] = out[c][r];
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u;
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
    sho_vfpu_c_fast++;
}
#endif
