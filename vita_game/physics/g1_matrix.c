/* Fable PX G1: the RwMatrix layer the physics uses (RenderWare-style matrix
 * module of the game, 08991xxx-08993xxx).
 *
 *   08991698 RwMatrixInvertOrthonormal: transpose of the rotation, pos =
 *            -(pos . rows); flags = 3. In place works as the MIPS does it.
 *   08992ACC RwMatrixInvertGeneric: adjugate / det (det == +0 bits: scale 1).
 *   08991E84 RwMatrixInvert: copy when the engine's identity bit and the
 *            matrix's say identity, else orthonormal or general inverse.
 *   08991F8C RwMatrixTransform: replace / pre-concat / post-concat (through
 *            the guest multiply 08991D30 into a stack temp).
 *   08992CF0 rotation R by unit axis, 1-cos and sin (mode 1: m = R * m,
 *            mode 2: m = m * R, in 08991D30's argument order); 08991DA0 RwMatrixRotate
 *            (degrees, any axis): normalise, sin/cos, 08992CF0.
 *   08992FF0 RwMatrixScale, 0899324C RwMatrixTranslate (0 replace,
 *            1 pre-concat, 2 post-concat), 08991D14 RwMatrixUpdate (clear
 *            the type bits), 089924E8 RwMatrixOrthoNormalize (08991D84
 *            forwards to it).
 * A combine mode outside 0..2 (an RwError, then a null dereference in the
 * original) runs the generated original. Temporaries that the original
 * builds on its stack and copies out (pads 28/44/60 included) are built on
 * the guest stack at the same place, so even the pad words come out equal. */
#include "g1_common.h"

void physics_reference_08991698(void), physics_reference_08992ACC(void), physics_reference_08991E84(void),
     physics_reference_08991F8C(void), physics_reference_08992CF0(void), physics_reference_08991DA0(void),
     physics_reference_08992FF0(void), physics_reference_0899324C(void), physics_reference_08991D14(void);
void psp_func_08991D30(void);


/* 08991698: in the MIPS's load/store order (dst may be src). */
uint32_t g1_matrix_invert_ortho(uint32_t dst, uint32_t src)
{
    uint8_t *d = phys_map(dst, G1_M_BYTES), *s = phys_map(src, G1_M_BYTES);
    if (!d || !s) { PA0 = dst; PA1 = src; physics_reference_08991698(); return PV0; }
    static const uint8_t from[9] = { 0, 16, 32, 4, 20, 36, 8, 24, 40 }, to[9] = { 0, 4, 8, 16, 20, 24, 32, 36, 40 };
    for (int i = 0; i < 9; i++) phys_st32(d, to[i], phys_ld32(s, from[i]));
    for (int r = 0; r < 3; r++) {   /* pos' = -(pos . column r) */
        const uint32_t c = 16u * (uint32_t)r;
        const float x = phys_ldf(s, 48), cx = phys_ldf(s, c), y = phys_ldf(s, 52), cy = phys_ldf(s, c + 4),
                    z = phys_ldf(s, 56), cz = phys_ldf(s, c + 8);
        const float v = phys_fneg(g1_add(g1_add(g1_mul(x, cx), g1_mul(y, cy)), g1_mul(z, cz)));
        if (r == 2) phys_st32(d, G1_M_FLAGS, G1_MF_ORTHO);
        phys_stf(d, 48 + 4u * (uint32_t)r, v);
    }
    phys_dirty(dst, G1_M_BYTES);
    return dst;
}
PHYS_ENTRY(08991698) { PV0 = g1_matrix_invert_ortho(PA0, PA1); PA1 = G1_MF_ORTHO; }

/* 08992ACC: general affine inverse (dst and src apart; else the original). */
uint32_t g1_matrix_invert_general(uint32_t dst, uint32_t src)
{
    uint8_t *d = phys_map(dst, G1_M_BYTES); const uint8_t *s = phys_map(src, G1_M_BYTES);
    if (!d || !s || !g1_apart(dst, G1_M_BYTES, src, G1_M_BYTES)) { PA0 = dst; PA1 = src; physics_reference_08992ACC(); return PV0; }
    float m[16];
    memcpy(m, s, 64);
    const float c0 = g1_sub(g1_mul(m[5], m[10]), g1_mul(m[6], m[9]));
    const float c1 = g1_sub(g1_mul(m[2], m[9]), g1_mul(m[1], m[10]));
    const float c2 = g1_sub(g1_mul(m[1], m[6]), g1_mul(m[2], m[5]));
    const float det = g1_add(g1_add(g1_mul(c0, m[0]), g1_mul(c1, m[4])), g1_mul(c2, m[8]));
    const float k = phys_bits(det) ? g1_div(g1_k(0x3F800000u), det) : g1_k(0x3F800000u);
    float r[12];
    r[0] = g1_mul(c0, k); r[1] = g1_mul(c1, k); r[2] = g1_mul(c2, k);
    r[4] = g1_mul(g1_sub(g1_mul(m[6], m[8]), g1_mul(m[4], m[10])), k);
    r[5] = g1_mul(g1_sub(g1_mul(m[0], m[10]), g1_mul(m[2], m[8])), k);
    r[6] = g1_mul(g1_sub(g1_mul(m[2], m[4]), g1_mul(m[0], m[6])), k);
    r[8] = g1_mul(g1_sub(g1_mul(m[4], m[9]), g1_mul(m[5], m[8])), k);
    r[9] = g1_mul(g1_sub(g1_mul(m[1], m[8]), g1_mul(m[0], m[9])), k);
    r[10] = g1_mul(g1_sub(g1_mul(m[0], m[5]), g1_mul(m[1], m[4])), k);
    for (int i = 0; i < 3; i++) {
        phys_stf(d, 4u * (uint32_t)i, r[i]); phys_stf(d, 16 + 4u * (uint32_t)i, r[4 + i]); phys_stf(d, 32 + 4u * (uint32_t)i, r[8 + i]);
    }
    for (int i = 0; i < 3; i++)
        phys_stf(d, 48 + 4u * (uint32_t)i, phys_fneg(g1_add(g1_add(g1_mul(m[12], r[i]), g1_mul(m[13], r[4 + i])), g1_mul(m[14], r[8 + i]))));
    phys_st32(d, G1_M_FLAGS, 0);
    phys_dirty(dst, G1_M_BYTES);
    return dst;
}
/* f0 = the inverse's m9 (dst+36), f1 = src m14, as the MIPS leaves them */
PHYS_ENTRY(08992ACC)
{
    const uint32_t dst = PA0, src = PA1;
    PV0 = g1_matrix_invert_general(dst, src);
    if (g1_apart(dst, 64, src, 64)) { PF(0) = phys_rf(dst + 36); PF(1) = phys_rf(src + 56); }
}

/* 64-byte copy as the MIPS's word loop does it (equal or apart spans). */
static int g1_copy64(uint32_t dst, uint32_t src)
{
    uint8_t *d = phys_map(dst, 64); const uint8_t *s = phys_map(src, 64);
    if (!d || !s || (dst != src && !g1_apart(dst, 64, src, 64))) return 0;
    if (dst != src) memcpy(d, s, 64);
    phys_dirty(dst, 64);
    return 1;
}

/* 08991E84 */
uint32_t g1_matrix_invert(uint32_t dst, uint32_t src)
{
    const uint32_t mod = phys_r32(phys_r32(0x08CF8634u) + phys_r32(0x08D8AB60u) + 4u);
    const uint32_t flags = phys_r32(src + G1_M_FLAGS);
    if (mod & G1_MF_IDENTITY & flags) {
        if (!g1_copy64(dst, src)) { PA0 = dst; PA1 = src; physics_reference_08991E84(); return PV0; }
    } else if ((flags & 3u) == G1_MF_ORTHO) g1_matrix_invert_ortho(dst, src);
    else g1_matrix_invert_general(dst, src);
    return dst;
}
PHYS_ENTRY(08991E84)
{
    const uint32_t dst = PA0, src = PA1;
    const uint32_t mod = phys_r32(phys_r32(0x08CF8634u) + phys_r32(0x08D8AB60u) + 4u), flags = phys_r32(src + G1_M_FLAGS);
    PV0 = g1_matrix_invert(dst, src);
    /* the general inverse leaves f0 = its m9, f1 = src m14 */
    if (!(mod & G1_MF_IDENTITY & flags) && (flags & 3u) != G1_MF_ORTHO && g1_apart(dst, 64, src, 64)) { PF(0) = phys_rf(dst + 36); PF(1) = phys_rf(src + 56); }
}

/* 08991F8C: mode 0 dst = src, 1 dst = src * dst, 2 dst = dst * src. */
uint32_t g1_matrix_transform(uint32_t dst, uint32_t src, int32_t mode)
{
    if (mode < 0 || mode > 2 || (mode == 0 && !g1_copy64(dst, src))) {
        PA0 = dst; PA1 = src; PA2 = (uint32_t)mode; physics_reference_08991F8C(); return PV0;
    }
    if (mode == 0) return dst;
    const uint32_t sp = phys_stack_push(144), tmp = mode == 1 ? sp : sp + 64u;
    if (mode == 1) { PA0 = tmp; PA1 = src; PA2 = dst; G1_CALL(08991D30, 0x08992060u); }
    else { PA0 = tmp; PA1 = dst; PA2 = src; G1_CALL(08991D30, 0x089920F4u); }
    uint8_t *d = phys_map(dst, 64); const uint8_t *t = phys_map(tmp, 64);
    if (d && t) { memmove(d, t, 64); phys_dirty(dst, 64); }
    else for (uint32_t i = 0; i < 64; i += 4) phys_w32(dst + i, phys_r32(tmp + i));
    phys_stack_pop(144);
    return dst;
}
PHYS_ENTRY(08991F8C) { PV0 = g1_matrix_transform(PA0, PA1, (int32_t)PA2); }

/* 08992CF0 (mode 0..2): the rotation matrix of unit axis a with omc =
 * 1 - cos and s = sin, built in a stack temp (as the original), combined. */
uint32_t g1_matrix_rotate_axis(uint32_t m, const float a[3], float omc, float s, int32_t mode)
{
    const float x = a[0], y = a[1], z = a[2], one = g1_k(0x3F800000u);
    const float xx = g1_mul(g1_sub(one, g1_mul(x, x)), omc);
    const float yy = g1_mul(g1_sub(one, g1_mul(y, y)), omc);
    const float zz = g1_mul(g1_sub(one, g1_mul(z, z)), omc);
    const float yz = g1_mul(g1_mul(y, z), omc), zx = g1_mul(g1_mul(z, x), omc), xy = g1_mul(g1_mul(x, y), omc);
    const float xs = g1_mul(x, s), ys = g1_mul(y, s), zs = g1_mul(z, s);
    const uint32_t sp = phys_stack_push(192);
    uint8_t *t = phys_map(sp, 128);
    if (!t) psp_unimplemented(0x08992CF0u, "g1: guest stack does not map");
    phys_stf(t, 0, g1_sub(one, xx)); phys_stf(t, 4, g1_add(xy, zs)); phys_stf(t, 8, g1_sub(zx, ys)); phys_st32(t, 12, G1_MF_ORTHO);
    phys_stf(t, 16, g1_sub(xy, zs)); phys_stf(t, 20, g1_sub(one, yy)); phys_stf(t, 24, g1_add(yz, xs));
    phys_stf(t, 32, g1_add(zx, ys)); phys_stf(t, 36, g1_sub(yz, xs)); phys_stf(t, 40, g1_sub(one, zz));
    phys_st32(t, 48, 0); phys_st32(t, 52, 0); phys_st32(t, 56, 0);
    uint32_t from = sp;
    PF(0) = zz; PF(1) = zx;
    if (mode == 1) { PA0 = sp + 64u; PA1 = sp; PA2 = m; G1_CALL(08991D30, 0x08992F2Cu); from = sp + 64u; }
    else if (mode == 2) { PA0 = sp + 64u; PA1 = m; PA2 = sp; G1_CALL(08991D30, 0x08992E98u); from = sp + 64u; }
    uint8_t *d = phys_map(m, 64); const uint8_t *f = phys_map(from, 64);
    if (d && f) { memmove(d, f, 64); phys_dirty(m, 64); }
    else for (uint32_t i = 0; i < 64; i += 4) phys_w32(m + i, phys_r32(from + i));
    phys_stack_pop(192);
    return m;
}
PHYS_ENTRY(08992CF0)
{
    const int32_t mode = (int32_t)PA2;
    if (mode < 0 || mode > 2) { physics_reference_08992CF0(); return; }
    const float a[3] = { phys_rf(PA1), phys_rf(PA1 + 4), phys_rf(PA1 + 8) };
    PV0 = g1_matrix_rotate_axis(PA0, a, PF(12), PF(13), mode);
}

/* 08991DA0: rotate by `degrees` about axis (normalised here; a zero axis
 * stays zero). The normalised axis is kept on the guest stack as the original
 * does (an out-of-range mode then runs the original rotation builder). */
uint32_t g1_matrix_rotate(uint32_t m, uint32_t axis, float degrees, int32_t mode)
{
    const float rad = g1_mul(degrees, g1_k(0x3C8EFA35u));
    const float x = phys_rf(axis), y = phys_rf(axis + 4), z = phys_rf(axis + 8);
    float len = phys_fsqrt(g1_add(g1_add(g1_mul(x, x), g1_mul(y, y)), g1_mul(z, z)));
    if (!(len <= 0.0f)) len = g1_div(g1_k(0x3F800000u), len);
    const float a[3] = { g1_mul(x, len), g1_mul(y, len), g1_mul(z, len) };
    const uint32_t sp = phys_stack_push(48);
    phys_wf(sp, a[0]); phys_wf(sp + 4, a[1]); phys_wf(sp + 8, a[2]);
    const float s = g1_sinf(rad);
    const float omc = g1_sub(g1_k(0x3F800000u), g1_cosf(rad));
    if (mode < 0 || mode > 2) {
        PA0 = m; PA1 = sp; PA2 = (uint32_t)mode; PF(12) = omc; PF(13) = s;
        const uint32_t ra = PR(31); PR(31) = 0x08991E60u; physics_reference_08992CF0(); PR(31) = ra;
    } else g1_matrix_rotate_axis(m, a, omc, s, mode);
    phys_stack_pop(48);
    return m;
}
PHYS_ENTRY(08991DA0) { PV0 = g1_matrix_rotate(PA0, PA1, PF(12), (int32_t)PA2); }

/* 08992FF0: 0 replace by scale(v), 1 m = scale * m (rows), 2 m = m * scale (columns, pos too). */
uint32_t g1_matrix_scale(uint32_t m, uint32_t v, int32_t mode)
{
    uint8_t *p = phys_map(m, 64); const uint8_t *q = phys_map(v, 12);
    if (mode < 0 || mode > 2 || !p || !q || !g1_apart(m, 64, v, 12)) {
        PA0 = m; PA1 = v; PA2 = (uint32_t)mode; physics_reference_08992FF0(); return PV0;
    }
    const float s[3] = { phys_ldf(q, 0), phys_ldf(q, 4), phys_ldf(q, 8) };
    if (mode == 0) {
        static const uint8_t zero[] = { 4, 8, 16, 24, 32, 36, 48, 52, 56 };
        for (unsigned i = 0; i < sizeof zero; i++) phys_st32(p, zero[i], 0);
        phys_stf(p, 0, s[0]); phys_stf(p, 20, s[1]); phys_stf(p, 40, s[2]);
    } else {
        const int rows = mode == 2 ? 4 : 3;   /* 1: rows 0..2 by s[r]; 2: every row by s[c], pos too */
        for (int r = 0; r < rows; r++)
            for (int c = 0; c < 3; c++) {
                const uint32_t o = 16u * (uint32_t)r + 4u * (uint32_t)c;
                phys_stf(p, o, g1_mul(phys_ldf(p, o), s[mode == 2 ? c : r]));
            }
    }
    phys_st32(p, G1_M_FLAGS, phys_ld32(p, G1_M_FLAGS) & 0xFFFDFFFCu);
    phys_dirty(m, 64);
    return m;
}
PHYS_ENTRY(08992FF0) { PV0 = g1_matrix_scale(PA0, PA1, (int32_t)PA2); }

/* 0899324C: 0 replace by translation(v), 1 pos += v * rotation, 2 pos += v. */
uint32_t g1_matrix_translate(uint32_t m, uint32_t v, int32_t mode)
{
    uint8_t *p = phys_map(m, 64); const uint8_t *q = phys_map(v, 12);
    if (mode < 0 || mode > 2 || !p || !q || !g1_apart(m, 64, v, 12)) {
        PA0 = m; PA1 = v; PA2 = (uint32_t)mode; physics_reference_0899324C(); return PV0;
    }
    const float t[3] = { phys_ldf(q, 0), phys_ldf(q, 4), phys_ldf(q, 8) };
    if (mode == 0) {
        static const uint8_t zero[] = { 4, 8, 16, 24, 32, 36 };
        for (unsigned i = 0; i < sizeof zero; i++) phys_st32(p, zero[i], 0);
        phys_st32(p, 0, 0x3F800000u); phys_st32(p, 20, 0x3F800000u); phys_st32(p, 40, 0x3F800000u);
        for (int c = 0; c < 3; c++) phys_stf(p, 48 + 4u * (uint32_t)c, t[c]);
    } else if (mode == 1) {
        for (int c = 0; c < 3; c++) {
            const uint32_t o = 4u * (uint32_t)c;
            const float r = g1_add(g1_add(g1_add(g1_mul(t[0], phys_ldf(p, o)), g1_mul(t[1], phys_ldf(p, 16 + o))),
                                          g1_mul(t[2], phys_ldf(p, 32 + o))), phys_ldf(p, 48 + o));
            phys_stf(p, 48 + o, r);
        }
    } else
        for (int c = 0; c < 3; c++) phys_stf(p, 48 + 4u * (uint32_t)c, g1_add(phys_ldf(p, 48 + 4u * (uint32_t)c), t[c]));
    /* mode 0 sets the identity bits first (| 0x20003), then clears 0x20000 */
    uint32_t fl = phys_ld32(p, G1_M_FLAGS);
    if (mode == 0) fl |= 0x00020003u;
    phys_st32(p, G1_M_FLAGS, fl & 0xFFFDFFFFu);
    phys_dirty(m, 64);
    return m;
}
PHYS_ENTRY(0899324C) { const int32_t mode = (int32_t)PA2; PV0 = g1_matrix_translate(PA0, PA1, mode); if (mode == 1) PF(0) = phys_rf(PV0 + 24); }

/* 08991D14 */
uint32_t g1_matrix_update(uint32_t m)
{
    uint8_t *p = phys_map(m + G1_M_FLAGS, 4);
    if (p) { phys_st32(p, 0, phys_ld32(p, 0) & 0xFFFDFFFCu); phys_dirty(m + G1_M_FLAGS, 4); }
    else phys_w32(m + G1_M_FLAGS, phys_r32(m + G1_M_FLAGS) & 0xFFFDFFFCu);
    return m;
}
PHYS_ENTRY(08991D14) { PV0 = g1_matrix_update(PA0); PA1 = phys_r32(PA0 + G1_M_FLAGS); PA2 = 0xFFFDFFFCu; }

/* 089924E8 RwMatrixOrthoNormalize(dst, src): normalise the three axes
 * (a degenerate axis keeps scale = its length, 0); if one axis was
 * degenerate, or else for the pair (A, B) with the smallest |A . B|, the
 * third axis C = A x B and then B = C x A, both renormalised; pos copied;
 * flags |= 3, identity bit cleared. Works on a copy (dst may be src). */
static float g1_norm_scale(float *v)
{
    float k = phys_fsqrt(g1_add(g1_add(g1_mul(v[0], v[0]), g1_mul(v[1], v[1])), g1_mul(v[2], v[2])));
    if (!(k <= 0.0f)) k = g1_div(g1_k(0x3F800000u), k);
    return k;
}
static void g1_cross_into(float *c, const float *a, const float *b)
{
    c[0] = g1_sub(g1_mul(a[1], b[2]), g1_mul(a[2], b[1]));
    c[1] = g1_sub(g1_mul(a[2], b[0]), g1_mul(a[0], b[2]));
    c[2] = g1_sub(g1_mul(a[0], b[1]), g1_mul(a[1], b[0]));
}
static float g1_absdot(const float *a, const float *b)
{
    const float d = g1_add(g1_add(g1_mul(a[0], b[0]), g1_mul(a[1], b[1])), g1_mul(a[2], b[2]));
    return d < 0.0f ? phys_fneg(d) : d;
}
static uint32_t g1_orthonormalize_f(uint32_t dst, uint32_t src, float f01[2])
{
    float v[3][3]; uint32_t pos[3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) v[r][c] = phys_rf(src + 16u * (uint32_t)r + 4u * (uint32_t)c);
    for (int c = 0; c < 3; c++) pos[c] = phys_r32(src + 48u + 4u * (uint32_t)c);
    float k[3];
    const float v1z2 = g1_mul(v[1][2], v[1][2]);   /* f1 as a degenerate path leaves it */
    for (int r = 0; r < 3; r++) {
        k[r] = g1_norm_scale(v[r]);
        for (int c = 0; c < 3; c++) v[r][c] = g1_mul(v[r][c], k[r]);
    }
    int a, b, c;   /* C = A x B, then B = C x A */
    f01[0] = k[1]; f01[1] = v1z2;
    if (k[0] <= 0.0f) { a = 1; b = 2; c = 0; }
    else if (k[1] <= 0.0f) { a = 2; b = 0; c = 1; }
    else if (k[2] <= 0.0f) { a = 0; b = 1; c = 2; }
    else {
        f01[0] = v[0][2]; f01[1] = v[0][0];
        const float e12 = g1_absdot(v[1], v[2]), e20 = g1_absdot(v[2], v[0]), e01 = g1_absdot(v[0], v[1]);
        if (e12 < e20) { if (e12 < e01) { a = 1; b = 2; c = 0; } else { a = 0; b = 1; c = 2; } }
        else { if (e20 < e01) { a = 2; b = 0; c = 1; } else { a = 0; b = 1; c = 2; } }
    }
    g1_cross_into(v[c], v[a], v[b]);
    float kc = g1_norm_scale(v[c]);
    for (int i = 0; i < 3; i++) v[c][i] = g1_mul(v[c][i], kc);
    g1_cross_into(v[b], v[c], v[a]);
    float kb = g1_norm_scale(v[b]);
    for (int i = 0; i < 3; i++) v[b][i] = g1_mul(v[b][i], kb);
    uint8_t *d = phys_map(dst, 64);
    if (d) {
        for (int r = 0; r < 3; r++) for (int i = 0; i < 3; i++) phys_stf(d, 16u * (uint32_t)r + 4u * (uint32_t)i, v[r][i]);
        for (int i = 0; i < 3; i++) phys_st32(d, 48u + 4u * (uint32_t)i, pos[i]);
        phys_st32(d, G1_M_FLAGS, (phys_ld32(d, G1_M_FLAGS) | 3u) & 0xFFFDFFFFu);
        phys_dirty(dst, 64);
    } else {
        for (int r = 0; r < 3; r++) for (int i = 0; i < 3; i++) phys_wf(dst + 16u * (uint32_t)r + 4u * (uint32_t)i, v[r][i]);
        for (int i = 0; i < 3; i++) phys_w32(dst + 48u + 4u * (uint32_t)i, pos[i]);
        phys_w32(dst + G1_M_FLAGS, (phys_r32(dst + G1_M_FLAGS) | 3u) & 0xFFFDFFFFu);
    }
    return dst;
}
uint32_t g1_matrix_orthonormalize(uint32_t dst, uint32_t src) { float f[2]; return g1_orthonormalize_f(dst, src, f); }
PHYS_ENTRY(089924E8) { float f[2]; PV0 = g1_orthonormalize_f(PA0, PA1, f); PF(0) = f[0]; PF(1) = f[1]; }

/* 08991D84: forwards to the orthonormaliser. */
PHYS_ENTRY(08991D84) { float f[2]; PV0 = g1_orthonormalize_f(PA0, PA1, f); PF(0) = f[0]; PF(1) = f[1]; }
