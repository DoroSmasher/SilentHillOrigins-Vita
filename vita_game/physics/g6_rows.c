/* Fable PX G6: row normalisation of the constraint solver as Vita C.
 *
 *  089C5B58 TransformIndexedVectorPair(&J, out, body, i, j, k)
 *  089C5C88 NormalizeFourRowLanesAndScaleParallelBounds(h; a0..t3, sp[0])
 *
 * J is the solver's Jacobian: per constraint i 256 bytes, four rows j of 64
 * bytes, each two halves k of 32 bytes (linear part xyz at 0..8, a body index
 * word at 12, angular part xyz at 16..24). A body record is 48 bytes: an
 * inverse mass at 12, the inverse inertia rows at 0/16/32 (x, y, z at +0..8;
 * 089C5B58 uses the linear factor at 12 and rows at 0, 16, 32 as the MIPS
 * does). Semantics follow the MIPS (generated batch-036); loads and stores
 * keep the original's order wherever two guest arrays could overlap, through
 * host pointers into the same RAM. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g6_common.h"

void physics_reference_089C5B58(void), physics_reference_089C5C88(void);

/* out[0..2] = src.lin * body[3]; out[4..6] = body rows (0..2, 4..6, 8..10)
 * dotted with src.ang, each ((a*b + c*d) + e*f). */
static void g6_jm_half(const uint8_t *src, const uint8_t *body, float out[6]){
    const float m3 = phys_ldf(body, 12);
    out[0] = phys_fmul(phys_ldf(src, 0), m3);
    out[1] = phys_fmul(phys_ldf(src, 4), m3);
    out[2] = phys_fmul(phys_ldf(src, 8), m3);
    for (int r = 0; r < 3; r++)
        out[3 + r] = phys_fadd(phys_fadd(phys_fmul(phys_ldf(src, 16), phys_ldf(body, 16 * r + 0)),
                                         phys_fmul(phys_ldf(src, 20), phys_ldf(body, 16 * r + 4))),
                               phys_fmul(phys_ldf(src, 24), phys_ldf(body, 16 * r + 8)));
}

/* 089C5B58 as the guest calls it: every load after the previous store, in
 * the MIPS order (out may overlap J's pointer word, the row or the body). */
PHYS_ENTRY(089C5B58){
    const uint32_t pj = PA0, out = PA1, body = PA2;
    const uint32_t off = (PA3 << 8) + (PT0 << 6) + (PT1 << 5);
    uint32_t src = phys_r32(pj) + off;
    phys_wf(out + 0, phys_fmul(phys_rf(src + 0), phys_rf(body + 12)));
    src = phys_r32(pj) + off;
    phys_wf(out + 4, phys_fmul(phys_rf(src + 4), phys_rf(body + 12)));
    src = phys_r32(pj) + off;
    phys_wf(out + 8, phys_fmul(phys_rf(src + 8), phys_rf(body + 12)));
    for (int r = 0; r < 3; r++) {
        src = phys_r32(pj) + off;
        const float a = phys_rf(src + 16), b = phys_rf(src + 20), c = phys_rf(src + 24);
        const uint32_t m = body + 16u * (uint32_t)r;
        const float p = phys_fmul(a, phys_rf(m + 0)), q = phys_fmul(b, phys_rf(m + 4)), s = phys_fmul(c, phys_rf(m + 8));
        phys_wf(out + 16 + 4u * (uint32_t)r, phys_fadd(phys_fadd(p, q), s));
    }
}

/* ((((a*a + b*b) + c*c) + d*d) + e*e) + f*f of the six products */
static float g6_sumsq6(const float t[6]){
    float s = phys_fadd(phys_fmul(t[0], t[0]), phys_fmul(t[1], t[1]));
    for (int k = 2; k < 6; k++) s = phys_fadd(s, phys_fmul(t[k], t[k]));
    return s;
}

/* Scale a 4-lane bound vector where it is not the "unbounded" value. */
static void g6_scale_bound(uint8_t *b, float unbounded, const float scl[4]){
    float v[4]; memcpy(v, b, 16);
    for (int j = 0; j < 4; j++) if (!(v[j] == unbounded)) phys_stf(b, 4u * (uint32_t)j, phys_fmul(v[j], scl[j]));
}

/* 089C5C88: for each constraint i < n (four rows each): the effective mass
 * diagonal of each row j, s_j = |J_ij M^-1|^2 over the bodies (k=0 body ia,
 * k=1 body ib, either -1 = static) + h * W[i].j; inv_j = 1/sqrt(s_j) (s_j
 * when 0), scl_j = s_j * inv_j. The rows are scaled by inv_j, the bounds lo /
 * hi (unbounded = -/+FLT_MAX) by scl_j, W by inv_j^2, X and Y by inv_j.
 * The guest arguments: a0 -> {J, ...}, a1/a3 -> lo arrays, a2/t0 -> hi
 * arrays, t1 -> W, t2 -> X, t3 -> {Y, n}, sp[0] -> body array; f12 = h.
 * Every array is mapped once up front (no write happens before that, so a
 * span that cannot be mapped still takes the reference: return 0); the
 * arrays may overlap, the loads and stores keep the original's order
 * through host pointers into the same RAM; one dirty mark per array. */
int g6_rows_normalize(float h, uint32_t J, uint32_t lo1, uint32_t hi1, uint32_t lo2, uint32_t hi2,
                      uint32_t W, uint32_t X, uint32_t Y, uint32_t n, uint32_t B){
    if (!n) return 1;
    if (n > 0x00100000u) return 0;
    uint8_t *jw = g6_window(J, n * 256u);
    const uint32_t base[7] = { lo1, hi1, lo2, hi2, W, X, Y };
    uint8_t *aw[7];
    if (!jw) return 0;
    for (int a = 0; a < 7; a++) if (!(aw[a] = g6_window(base[a], n * 16u))) return 0;
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 2; k++) {
            const int32_t b = phys_lds32(jw + 256u * i, k ? 44 : 12);
            if (b != -1 && !phys_map(B + (uint32_t)b * 48u, 48)) return 0;
        }
    static const uint8_t el[6] = { 0, 4, 8, 16, 20, 24 };
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *row = jw + 256u * i;
        uint8_t *lo1p = aw[0] + 16u * i, *hi1p = aw[1] + 16u * i, *lo2p = aw[2] + 16u * i, *hi2p = aw[3] + 16u * i;
        uint8_t *wp = aw[4] + 16u * i, *xp = aw[5] + 16u * i, *yp = aw[6] + 16u * i;
        float s[4] = { 0, 0, 0, 0 }, t[6];
        const int32_t ia = phys_lds32(row, 12), ib = phys_lds32(row, 44);
        for (int k = 0; k < 2; k++) {
            const int32_t b = k ? ib : ia;
            if (b == -1) continue;
            const uint8_t *body = g6_map(B + (uint32_t)b * 48u, 48, 0x089C5D94u);
            for (int j = 0; j < 4; j++) {
                g6_jm_half(row + 64 * j + 32 * k, body, t);
                s[j] = phys_fadd(g6_sumsq6(t), s[j]);
            }
        }
        float inv[4], scl[4];
        for (int j = 0; j < 4; j++) {
            s[j] = phys_fadd(s[j], phys_fmul(h, phys_ldf(wp, 4u * (uint32_t)j)));
            inv[j] = s[j]; scl[j] = 0.0f;
            if (!(s[j] == 0.0f)) { inv[j] = phys_fdiv(1.0f, phys_fsqrt(s[j])); scl[j] = phys_fmul(s[j], inv[j]); }
        }
        for (int k = 0; k < 2; k++)
            for (int j = 0; j < 4; j++) {
                uint8_t *r = row + 64 * j + 32 * k;
                for (int e = 0; e < 6; e++) phys_stf(r, el[e], phys_fmul(phys_ldf(r, el[e]), inv[j]));
            }
        g6_scale_bound(lo1p, phys_float(0xFF7FFFFFu), scl);
        g6_scale_bound(hi1p, phys_float(0x7F7FFFFFu), scl);
        g6_scale_bound(lo2p, phys_float(0xFF7FFFFFu), scl);
        g6_scale_bound(hi2p, phys_float(0x7F7FFFFFu), scl);
        float v[4]; memcpy(v, wp, 16);
        for (int j = 0; j < 4; j++) phys_stf(wp, 4u * (uint32_t)j, phys_fmul(phys_fmul(inv[j], inv[j]), v[j]));
        memcpy(v, xp, 16);
        for (int j = 0; j < 4; j++) phys_stf(xp, 4u * (uint32_t)j, phys_fmul(v[j], inv[j]));
        memcpy(v, yp, 16);
        for (int j = 0; j < 4; j++) phys_stf(yp, 4u * (uint32_t)j, phys_fmul(v[j], inv[j]));
    }
    phys_dirty(J, n * 256u);
    for (int a = 0; a < 7; a++) phys_dirty(base[a], n * 16u);
    return 1;
}

PHYS_ENTRY(089C5C88){
    const uint32_t J = phys_r32(PA0);
    const uint32_t lo1 = phys_r32(PA1), hi1 = phys_r32(PA2), lo2 = phys_r32(PA3), hi2 = phys_r32(PT0);
    const uint32_t W = phys_r32(PT1), X = phys_r32(PT2), Y = phys_r32(PT3), n = phys_r32(PT3 + 4);
    const uint32_t B = phys_r32(phys_r32(PSP_));
    if (!g6_rows_normalize(PF(12), J, lo1, hi1, lo2, hi2, W, X, Y, n, B)) physics_reference_089C5C88();
}
