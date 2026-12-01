/* Fable PX group G5: constraint-row building blocks of the physics solver as
 * Vita C: the inertia sandwich and row helpers of the grouped constraint
 * solve (089BCFB4, 089BD268, 089BD300, 089BD53C) and the constraint
 * workspace bookkeeping (089BDB80 .. 089BE118). Names: sho-rea-decomp and
 * research/rea-native-migration/function-names.csv.
 *
 * Matrices are 3x3 in rows of 16 bytes (m[r][c] at r*16 + c*4); a "body row"
 * record is 48 bytes, with a scalar at +12. COP1 arithmetic, operand order of
 * the MIPS. The registers the originals leave (v0, v1, f0, f1, and the odd
 * f21-f31 that this compiler treats as scratch) are left the same. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_api.h"

void physics_reference_089BCFB4(void), physics_reference_089BD268(void), physics_reference_089BD300(void);
void physics_reference_089BD53C(void), physics_reference_089BDB80(void), physics_reference_089BDF6C(void);
void physics_reference_089BE118(void), physics_reference_089BDE98(void), physics_reference_089BDF08(void);

typedef float g5_m3[3][3];
static void g5r_m3_ld(const uint8_t *p, g5_m3 m) {
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) m[r][c] = phys_ldf(p, (uint32_t)(r * 16 + c * 4));
}
static void g5r_m3_st(uint8_t *p, const g5_m3 m) {
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) phys_stf(p, (uint32_t)(r * 16 + c * 4), m[r][c]);
}
static inline float g5r_dot3(float a0, float b0, float a1, float b1, float a2, float b2) {
    return g5_add(g5_add(g5_mul(a0, b0), g5_mul(a1, b1)), g5_mul(a2, b2));
}

/* 089BD268 TransformTripletThroughMatrixBasis(out, v, m): out = v^T m
 * (out_c = v0 m[0][c] + v1 m[1][c] + v2 m[2][c]). v0 = out. */
static void g5r_vxm(float out[3], const float v[3], const g5_m3 m) {
    for (int c = 0; c < 3; c++) out[c] = g5r_dot3(v[0], m[0][c], v[1], m[1][c], v[2], m[2][c]);
}

PHYS_ENTRY(089BD268) {
    const uint8_t *vp = phys_map(PA1, 12), *mp = phys_map(PA2, 44); uint8_t *op = phys_map(PA0, 12);
    if (!vp || !mp || !op) { physics_reference_089BD268(); return; }
    g5_m3 m; float v[3], o[3];
    g5r_m3_ld(mp, m); for (int i = 0; i < 3; i++) v[i] = phys_ldf(vp, 4u * (uint32_t)i);
    g5r_vxm(o, v, m);
    for (int i = 0; i < 3; i++) phys_stf(op, 4u * (uint32_t)i, o[i]);
    phys_dirty(PA0, 12);
    PV0 = PA0;
}

/* 089BD300 SandwichThreeByThreeMatrixWithBasis(out, a, b): out = b^T a b
 * (the inertia a expressed in basis b). Row i of out is c_i = (b^T a)_i
 * times b: c_ij = b0i a0j + b1i a1j + b2i a2j, out_ik = c_i0 b0k + c_i1 b1k
 * + c_i2 b2k. f0, f1 and the odd f21-f31 are left as the original leaves
 * them. */
static void g5r_sandwich(g5_m3 out, const g5_m3 a, const g5_m3 b, g5_regs *R) {
    float c[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) c[i][j] = g5r_dot3(b[0][i], a[0][j], b[1][i], a[1][j], b[2][i], a[2][j]);
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) out[i][k] = g5r_dot3(c[i][0], b[0][k], c[i][1], b[1][k], c[i][2], b[2][k]);
    if (R) {
        G5_F(R, 0, b[2][1]); G5_F(R, 1, b[2][2]);
        G5_F(R, 21, b[1][2]); G5_F(R, 23, b[2][2]);
        G5_F(R, 25, g5_mul(b[2][1], a[2][0])); G5_F(R, 27, g5_mul(b[2][1], a[2][1]));
        G5_F(R, 29, g5_mul(b[1][1], a[1][1])); G5_F(R, 31, g5_mul(c[0][2], b[2][1]));
    }
}

PHYS_ENTRY(089BD300) {
    const uint8_t *ap = phys_map(PA1, 44), *bp = phys_map(PA2, 44); uint8_t *op = phys_map(PA0, 44);
    if (!ap || !bp || !op) { physics_reference_089BD300(); return; }
    g5_m3 a, b, o; g5_regs R = G5_REGS_INIT;
    g5r_m3_ld(ap, a); g5r_m3_ld(bp, b);
    g5r_sandwich(o, a, b, &R);
    g5r_m3_st(op, o); phys_dirty(PA0, 44);
    g5_regs_flush(&R);
    PV0 = PA0;
}

/* r_sq = r r (row-major 3x3) with the products in the order the solver uses:
 * m_ij = r_0j r_i0 + r_1j r_i1 + r_2j r_i2. */
static void g5r_square(g5_m3 m, const g5_m3 r) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) m[i][j] = g5r_dot3(r[0][j], r[i][0], r[1][j], r[i][1], r[2][j], r[i][2]);
}
/* v^T m with the products v_k first (as 089BCFB4 / 089BD53C write them). */
static void g5r_vm(float out[3], const float v[3], const g5_m3 m) {
    for (int c = 0; c < 3; c++) out[c] = g5r_dot3(v[0], m[0][c], v[1], m[1][c], v[2], m[2][c]);
}

/* 089BCFB4 ApplySquaredInertiaToIndexedAndSequentialVectors(*out, *seq,
 * {*src, list}, *rows): for each listed body b (k-th in the list) with row
 * record R = rows[k] (3x3 r, scalar s at +12): out[b] = (src[b].lin * s^2,
 * src[b].ang^T (r r)) and seq[k] scaled the same way in place. The source is
 * re-read after each store, as in the original (out and src may be one). */
static void g5r_inertia_ref(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, g5_regs *R) {
    g5_regs_flush(R); PA0 = a0; PA1 = a1; PA2 = a2; PA3 = a3; physics_reference_089BCFB4();
}
void g5_inertia_square(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, g5_regs *Rg) {
    const uint32_t outv = phys_r32(a0), seq = phys_r32(a1), src = phys_r32(a2), list = phys_r32(a2 + 4u), rows = phys_r32(a3);
    const uint32_t n = phys_r32(list + 4u), idx = phys_r32(list);
    if (!n) return;
    const uint8_t *ip = phys_map(idx, 4u * n), *rp = phys_map(rows, 48u * n); uint8_t *sp = phys_map(seq, 32u * n);
    if (!ip || !rp || !sp || n > 0x100000u) { g5r_inertia_ref(a0, a1, a2, a3, Rg); return; }
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = phys_ld32(ip, 4u * k);
        if (!phys_map(outv + 32u * b, 28) || !phys_map(src + 32u * b, 28)) { g5r_inertia_ref(a0, a1, a2, a3, Rg); return; }
    }
    uint32_t v0 = 0, v1 = 0; float f0 = 0, f1 = 0;
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = phys_ld32(ip, 4u * k);
        uint8_t *O = phys_map(outv + 32u * b, 28), *Q = sp + 32u * k;
        const uint8_t *A = phys_map(src + 32u * b, 28), *R = rp + 48u * k;
        float V[8]; memcpy(V, Q, 32); v0 = phys_ld32(Q, 24); v1 = phys_ld32(Q, 28);
        g5_m3 r, m; g5r_m3_ld(R, r);
        const float s = phys_ldf(R, 12), s2 = g5_mul(s, s);
        g5r_square(m, r);
        for (uint32_t i = 0; i < 3; i++) phys_stf(O, 4u * i, g5_mul(phys_ldf(A, 4u * i), s2));
        for (int c = 0; c < 3; c++) {
            const float a[3] = { phys_ldf(A, 16), phys_ldf(A, 20), phys_ldf(A, 24) };
            f1 = a[2];
            phys_stf(O, 16u + 4u * (uint32_t)c, g5r_dot3(a[0], m[0][c], a[1], m[1][c], a[2], m[2][c]));
        }
        phys_dirty(outv + 32u * b, 28);
        for (int i = 0; i < 3; i++) phys_stf(Q, 4u * (uint32_t)i, g5_mul(V[i], s2));
        float w[3]; const float va[3] = { V[4], V[5], V[6] };
        g5r_vm(w, va, m);
        for (int i = 0; i < 3; i++) phys_stf(Q, 16u + 4u * (uint32_t)i, w[i]);
        f0 = m[0][2];
    }
    phys_dirty(seq, 32u * n);
    G5_V0(Rg, v0); G5_V1(Rg, v1); G5_F(Rg, 0, f0); G5_F(Rg, 1, f1);
}
PHYS_ENTRY(089BCFB4) {
    g5_regs R = G5_REGS_INIT;
    g5_inertia_square(PA0, PA1, PA2, PA3, &R);
    g5_regs_flush(&R);
}

/* 089BD53C PrepareBodyInertiaAndScaledVelocityRows(*vel_out, rows{*,n},
 * q{*,n}, *inertia2, list{*,n}... see below; f12 dt). For each listed body b
 * (k-th):
 *   rows[k] = basis b^T I1 b (flag bit 1 of the body) or the scalar inertia
 *   diag(I1[b].+44), rows[k].+12 = I1[b].+12;
 *   with flag bit 1: the gyroscopic term c = (w^T M) x w, M = basis b^T I2 b,
 *   w = the body's angular velocity; if |c|^2 > FLT_MIN and the energy
 *   e = |w|^2 |c| dt^2 / 4 > FLT_MIN, c is corrected by the energy-preserving
 *   scale (see below); vel_out[b].ang += c.
 * Then q[k] = (vel[b].lin / dt + vel_out[b].lin s^2, vel[b].ang / dt +
 * vel_out[b].ang^T (r r)) with r, s = rows[k]; rows.n = q.n = list.n.
 * Arguments: a0 *vel_out (32-byte records), a1 rows {*48-byte, n}, a2 q
 * {*32-byte, n}, a3 *inertia2 (48), t0 {*inertia1 (48), *list {*idx, n}},
 * t1 *basis (64), t2 *vel (32), t3 *flags (words), f12 dt. */
#define G5FLT_MIN_BITS 0x00800000u
static void g5r_body_ref(const uint32_t a[8], float dt, g5_regs *R) {
    g5_regs_flush(R);
    for (int i = 0; i < 8; i++) PR(4 + i) = a[i];
    PF(12) = dt; physics_reference_089BD53C();
}
void g5_body_rows(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float dt, g5_regs *Rg) {
    const uint32_t args[8] = { a0, a1, a2, a3, t0, t1, t2, t3 };
    const float one = 1.0f, zero = 0.0f;
    const float fmin = phys_float(G5FLT_MIN_BITS), quarter = 0.25f, half = 0.5f;
    const uint32_t outv = phys_r32(a0), rowsS = a1, qS = a2, in2 = phys_r32(a3);
    const uint32_t in1 = phys_r32(t0), list = phys_r32(t0 + 4u), basis = phys_r32(t1), vel = phys_r32(t2), flags = phys_r32(t3);
    const uint32_t entry_t3 = t3;
    const uint32_t n = phys_r32(list + 4u), idx = phys_r32(list);
    const uint32_t rows = phys_r32(rowsS), q = phys_r32(qS);
    const uint8_t *ip = n ? phys_map(idx, 4u * n) : NULL;
    uint8_t *rp = n ? phys_map(rows, 48u * n) : NULL, *qp = n ? phys_map(q, 32u * n) : NULL;
    if (n && (n > 0x100000u || !ip || !rp || !qp)) { g5r_body_ref(args, dt, Rg); return; }
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = phys_ld32(ip, 4u * k);
        if (!phys_map(flags + 4u * b, 4) || !phys_map(in1 + 48u * b, 48) || !phys_map(in2 + 48u * b, 44) ||
            !phys_map(basis + 64u * b, 44) || !phys_map(vel + 32u * b, 28) || !phys_map(outv + 32u * b, 28)) {
            g5r_body_ref(args, dt, Rg); return;
        }
    }
    /* pass 1: the rows and the gyroscopic correction */
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = phys_ld32(ip, 4u * k);
        const uint8_t *F = phys_map(flags + 4u * b, 4), *I1 = phys_map(in1 + 48u * b, 48);
        const uint8_t *B = phys_map(basis + 64u * b, 44);
        uint8_t *R = rp + 48u * k;
        if (phys_ld32(F, 0) & 2u) {
            g5_m3 i1, bs, o; g5r_m3_ld(I1, i1); g5r_m3_ld(B, bs);
            g5r_sandwich(o, i1, bs, Rg); g5r_m3_st(R, o);
        } else {
            const float v = phys_ldf(I1, 44);
            phys_stf(R, 0, v); phys_stf(R, 4, zero); phys_stf(R, 8, zero);
            phys_stf(R, 16, zero); phys_stf(R, 20, v); phys_stf(R, 24, zero);
            phys_stf(R, 32, zero); phys_stf(R, 36, zero); phys_stf(R, 40, v);
        }
        phys_stf(R, 12, phys_ldf(I1, 12));
        if (!(phys_ld32(F, 0) & 2u)) continue;
        const uint8_t *I2 = phys_map(in2 + 48u * b, 44), *W = phys_map(vel + 32u * b + 16u, 12);
        g5_m3 i2, bs, M; g5r_m3_ld(I2, i2); g5r_m3_ld(B, bs);
        g5r_sandwich(M, i2, bs, Rg);
        const float w[3] = { phys_ldf(W, 0), phys_ldf(W, 4), phys_ldf(W, 8) };
        float u[3]; g5r_vxm(u, w, M);
        float cx = g5_sub(g5_mul(u[1], w[2]), g5_mul(u[2], w[1]));
        float cy = g5_sub(g5_mul(u[2], w[0]), g5_mul(u[0], w[2]));
        float cz = g5_sub(g5_mul(u[0], w[1]), g5_mul(u[1], w[0]));
        const float c2 = g5_add(g5_add(g5_mul(cx, cx), g5_mul(cy, cy)), g5_mul(cz, cz));
        if (g5_le(c2, fmin)) continue;
        const float w2 = g5_add(g5_add(g5_mul(w[0], w[0]), g5_mul(w[1], w[1])), g5_mul(w[2], w[2]));
        const float e = g5_mul(g5_mul(g5_mul(g5_mul(w2, phys_fsqrt(c2)), dt), dt), quarter);
        if (!g5_le(e, fmin)) {
            const float h = g5_mul(g5r_dot3(u[0], w[0], u[1], w[1], u[2], w[2]), half);
            const float sq = phys_fsqrt(g5_div(g5_add(h, e), h));
            float v[3]; g5r_vxm(v, w, M);
            const float d = g5_div(g5_sub(one, sq), dt), inv = g5_div(one, sq);
            cx = g5_add(cx, g5_mul(v[0], d)); cy = g5_add(cy, g5_mul(v[1], d)); cz = g5_add(cz, g5_mul(v[2], d));
            cx = g5_mul(cx, inv); cy = g5_mul(cy, inv); cz = g5_mul(cz, inv);
        }
        uint8_t *O = phys_map(outv + 32u * b, 28);
        phys_stf(O, 16, g5_add(phys_ldf(O, 16), cx));
        phys_stf(O, 20, g5_add(phys_ldf(O, 20), cy));
        phys_stf(O, 24, g5_add(phys_ldf(O, 24), cz));
        phys_dirty(outv + 32u * b + 16u, 12);
    }
    if (n) phys_dirty(rows, 48u * n);
    const float rdt = g5_div(one, dt);
    phys_w32(rowsS + 4u, n);
    /* pass 2: the velocity rows */
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = phys_ld32(ip, 4u * k);
        const uint8_t *R = rp + 48u * k, *V = phys_map(vel + 32u * b, 28), *O = phys_map(outv + 32u * b, 28);
        uint8_t *Q = qp + 32u * k;
        g5_m3 r, m; g5r_m3_ld(R, r);
        const float s = phys_ldf(R, 12), s2 = g5_mul(s, s);
        g5r_square(m, r);
        for (uint32_t i = 0; i < 3; i++) phys_stf(Q, 4u * i, g5_add(g5_mul(rdt, phys_ldf(V, 4u * i)), g5_mul(phys_ldf(O, 4u * i), s2)));
        for (uint32_t i = 0; i < 3; i++) phys_stf(Q, 16u + 4u * i, g5_mul(rdt, phys_ldf(V, 16u + 4u * i)));
        for (uint32_t j = 0; j < 3; j++)
            for (uint32_t c = 0; c < 3; c++)
                phys_stf(Q, 16u + 4u * c, g5_add(phys_ldf(Q, 16u + 4u * c), g5_mul(phys_ldf(O, 16u + 4u * j), m[j][c])));
        G5_F(Rg, 0, r[2][1]); G5_F(Rg, 1, phys_ldf(O, 16));
    }
    if (n) phys_dirty(q, 32u * n);
    phys_w32(qS + 4u, n);
    G5_V0(Rg, n ? q : entry_t3); G5_V1(Rg, list);
}
PHYS_ENTRY(089BD53C) {
    g5_regs R = G5_REGS_INIT;
    g5_body_rows(PA0, PA1, PA2, PA3, PT0, PT1, PT2, PT3, PF(12), &R);
    g5_regs_flush(&R);
}


/* 089BDB80 AppendConstraintRowToQuadLaneStorage(W, row): row = 16-byte
 * vectors at 0, 16, 32, 48, nine lane scalars at 64..96, a word at 104. */
void g5r_append_row(uint8_t *W, uint32_t Wa, const uint8_t *row, g5_regs *R) {
    const uint32_t k = phys_ld32(W, G5W_PAIR);
    const uint32_t cntp = phys_ld32(W, G5W_PAIRCNT) + 4u * k, prp = phys_ld32(W, G5W_PAIRS) + 8u * k;
    uint8_t *cp = phys_map(cntp, 4); const uint8_t *pp = phys_map(prp, 8);
    const uint32_t cnt = cp ? phys_ld32(cp, 0) : phys_r32(cntp);
    const uint32_t pa = pp ? phys_ld32(pp, 0) : phys_r32(prp), pb = pp ? phys_ld32(pp, 4) : phys_r32(prp + 4u);
    const uint32_t at = phys_ld32(W, G5W_ROWBASE) + cnt;
    const uint32_t qd = (uint32_t)((int32_t)at >> 2), lane = at & 3u, lo = qd * 16u + lane * 4u;
    static const uint16_t lanes[9] = { G5W_LANE_C, G5W_LANE_B, G5W_LANE_H, G5W_LANE_A, G5W_LANE_D, G5W_LANE_E, G5W_LANE_F, G5W_LANE_G, G5W_LANE_I };
    for (uint32_t i = 0; i < 9; i++) phys_w32(phys_ld32(W, lanes[i]) + lo, phys_ld32(row, 64u + 4u * i));
    const uint32_t blk = phys_ld32(W, G5W_ROWBLK) + qd * 256u + lane * 64u;
    uint8_t *bp = phys_map(blk, 64);
    uint32_t words[16];
    for (uint32_t i = 0; i < 3; i++) { words[i] = phys_ld32(row, 4u * i); words[4 + i] = phys_ld32(row, 16u + 4u * i); }
    words[3] = pa; words[7] = phys_ld32(W, G5W_PAIR);
    for (uint32_t i = 0; i < 3; i++) { words[8 + i] = phys_ld32(row, 32u + 4u * i); words[12 + i] = phys_ld32(row, 48u + 4u * i); }
    words[11] = pb; words[15] = phys_ld32(W, G5W_PAIR);
    if (bp) { memcpy(bp, words, 64); phys_dirty(blk, 64); }
    else for (uint32_t i = 0; i < 16; i++) phys_w32(blk + 4u * i, words[i]);
    phys_w32(phys_ld32(W, G5W_LANE_J) + qd * 16u + lane * 4u, phys_ld32(row, 104));
    /* the count again (W[184], W[248] unchanged since; the lane stores are
     * single words in other arrays) */
    if (cp) { phys_st32(cp, 0, phys_ld32(cp, 0) + 1u); phys_dirty(cntp, 4); }
    else phys_w32(cntp, phys_r32(cntp) + 1u);
    (void)Wa;
    G5_V0(R, lane * 4u); G5_V1(R, phys_ld32(row, 56));
}

PHYS_ENTRY(089BDB80) {
    uint8_t *W = phys_map(PA0, G5W_SIZE); const uint8_t *row = phys_map(PA1, 108);
    if (!W || !row) { physics_reference_089BDB80(); return; }
    g5_regs R = G5_REGS_INIT;
    g5r_append_row(W, PA0, row, &R);
    g5_regs_flush(&R);
}

/* 089BDDD8 ClearConstraintWorkspaceCounts(W). */
void g5_ws_clear(uint32_t Wa) {
    static const uint16_t offs[] = { 4, 20, 32, 44, 56, 68, 80, 92, 104, 140, 176, 188, 236, 224, 212, 200, 164, 152, 120, 132, 244, 252, 248, 256, 260, 264 };
    uint8_t *W = phys_map(Wa, G5W_SIZE);
    for (unsigned i = 0; i < sizeof offs / sizeof offs[0]; i++) {
        if (W) phys_st32(W, offs[i], 0); else phys_w32(Wa + offs[i], 0);
    }
    if (W) phys_dirty(Wa + 4u, G5W_SIZE - 4u);
}
PHYS_ENTRY(089BDDD8) { g5_ws_clear(PA0); }

/* 089BDE44 StoreIndexedValueAndClearThreeSlots(W, value). */
void g5_ws_store(uint32_t Wa, uint32_t value) {
    const uint8_t *W = phys_map(Wa, G5W_SIZE);
    if (!W) {
        phys_w32(phys_r32(Wa + 232u) + 4u * phys_r32(Wa + 236u), value);
        phys_w32(phys_r32(Wa + 196u) + 4u * phys_r32(Wa + 200u), 0);
        phys_w32(phys_r32(Wa + 220u) + 4u * phys_r32(Wa + 224u), 0);
        phys_w32(phys_r32(Wa + 208u) + 4u * phys_r32(Wa + 224u), 0);
        return;
    }
    /* single words in four arrays; the original re-reads W after each store,
     * a store into W itself would change the next index: done in that order */
    phys_w32(phys_ld32(W, 232) + 4u * phys_ld32(W, 236), value);
    phys_w32(phys_ld32(W, 196) + 4u * phys_ld32(W, 200), 0);
    phys_w32(phys_ld32(W, 220) + 4u * phys_ld32(W, 224), 0);
    phys_w32(phys_ld32(W, 208) + 4u * phys_ld32(W, 224), 0);
}
PHYS_ENTRY(089BDE44) { g5_ws_store(PA0, PA1); }

/* 089BDE98 AlignConstraintCounterAndAdvanceGroupIndices(W). */
void g5_ws_next_group(uint32_t Wa) {
    uint8_t *W = phys_map(Wa, G5W_SIZE);
    if (!W) { PA0 = Wa; physics_reference_089BDE98(); return; }
    phys_st32(W, 256, (phys_ld32(W, 256) + 3u) & ~3u);
    const uint32_t g = phys_ld32(W, 252);
    phys_st32(W, 244, phys_ld32(W, 244) + phys_r32(phys_ld32(W, 232) + 4u * g));
    phys_st32(W, 236, phys_ld32(W, 236) + 1u);
    phys_st32(W, 200, phys_ld32(W, 200) + 1u);
    phys_st32(W, 224, phys_ld32(W, 224) + 1u);
    phys_st32(W, 212, phys_ld32(W, 212) + 1u);
    phys_st32(W, 252, g + 1u);
    phys_dirty(Wa + 200u, 60u);
}
PHYS_ENTRY(089BDE98) { g5_ws_next_group(PA0); }

/* 089BDF08 BeginConstraintPairRecord(W, body_a, body_b): the open pair's row
 * count starts at 0, its body indices are the bodies' +32 halfwords (-1 for
 * none). */
void g5r_begin_pair(uint8_t *W, uint32_t Wa, uint32_t a, uint32_t b) {
    phys_w32(phys_ld32(W, G5W_PAIRCNT) + 4u * phys_ld32(W, G5W_PAIR), 0);
    phys_st32(W, G5W_NPAIR, phys_ld32(W, G5W_NPAIR) + 1u); phys_dirty(Wa + G5W_NPAIR, 4);
    const uint32_t p = phys_ld32(W, G5W_PAIRS) + 8u * phys_ld32(W, G5W_PAIR);
    const uint32_t ia = a ? (uint32_t)(int32_t)(int16_t)phys_r16(a + 32u) : 0xFFFFFFFFu;
    const uint32_t ib = b ? (uint32_t)(int32_t)(int16_t)phys_r16(b + 32u) : 0xFFFFFFFFu;
    uint8_t *pp = phys_map(p, 8);
    if (pp) { phys_st32(pp, 0, ia); phys_st32(pp, 4, ib); phys_dirty(p, 8); }
    else { phys_w32(p, ia); phys_w32(p + 4u, ib); }
}

PHYS_ENTRY(089BDF08) {
    uint8_t *W = phys_map(PA0, G5W_SIZE);
    if (!W) { physics_reference_089BDF08(); return; }
    g5r_begin_pair(W, PA0, PA1, PA2);
}

/* 089BDF6C PadConstraintRowsAndAdvanceStreams(W): pad the open pair's rows
 * to a multiple of four with the empty row at 089ED7D8, advance every row
 * stream past them, close the pair. */
#define G5_EMPTY_ROW 0x089ED7D8u
void g5r_close_pair(uint8_t *W, uint32_t Wa, g5_regs *R) {
    const uint32_t cntp = phys_ld32(W, G5W_PAIRCNT) + 4u * phys_ld32(W, G5W_PAIR);
    const uint32_t n = phys_r32(cntp), pad = (n + 3u) & ~3u;
    if (pad != n) {
        const uint8_t *row = phys_map(G5_EMPTY_ROW, 108);
        uint32_t i = n;
        do {
            if (row) g5r_append_row(W, Wa, row, R);
            else { g5_regs_flush(R); PA0 = Wa; PA1 = G5_EMPTY_ROW; physics_reference_089BDB80(); }
            i++;
        } while (pad != i);
    }
    g5_add32(phys_ld32(W, G5W_PAIRCNT) + 4u * phys_ld32(W, G5W_PAIR), n - pad);
    phys_st32(W, 4, phys_ld32(W, 4) + pad);
    const uint32_t quads = (uint32_t)(((int32_t)pad + (int32_t)((uint32_t)((int32_t)pad >> 2) >> 30)) >> 2);
    static const uint16_t qs[] = { 20, 32, 44, 56, 68, 80, 92, 104, 140 };
    for (unsigned i = 0; i < sizeof qs / sizeof qs[0]; i++) phys_st32(W, qs[i], phys_ld32(W, qs[i]) + quads);
    phys_st32(W, 152, phys_ld32(W, 152) + pad);
    phys_st32(W, 176, phys_ld32(W, 176) + 1u);
    g5_add32(phys_ld32(W, 220) + 4u * phys_ld32(W, 224), pad);
    g5_add32(phys_ld32(W, 208) + 4u * phys_ld32(W, 212), n);
    g5_add32(phys_ld32(W, 196) + 4u * phys_ld32(W, 212), 1u);
    phys_st32(W, 256, phys_ld32(W, 256) + n);
    phys_st32(W, 260, phys_ld32(W, 260) + n);
    phys_st32(W, 264, phys_ld32(W, 264) + pad);
    phys_st32(W, G5W_PAIR, phys_ld32(W, G5W_PAIR) + 1u);
    phys_dirty(Wa + 4u, G5W_SIZE - 4u);
}

PHYS_ENTRY(089BDF6C) {
    uint8_t *W = phys_map(PA0, G5W_SIZE);
    if (!W) { physics_reference_089BDF6C(); return; }
    g5_regs R = G5_REGS_INIT;
    g5r_close_pair(W, PA0, &R);
    g5_regs_flush(&R);
}

/* 089BE118 WriteEnabledPairJacobianVectors(row, n, ra, rb, t0 a_on, t1
 * b_on): body a's part (n, ra x n) and body b's part (-n, n x rb). */
void g5r_pair_jacobian(uint8_t *o, const float n[3], const float ra[3], const float rb[3], int a_on, int b_on) {
    if (a_on) {
        for (int i = 0; i < 3; i++) phys_stf(o, 4u * (uint32_t)i, n[i]);
        phys_stf(o, 16, g5_sub(g5_mul(ra[1], n[2]), g5_mul(ra[2], n[1])));
        phys_stf(o, 20, g5_sub(g5_mul(ra[2], n[0]), g5_mul(ra[0], n[2])));
        phys_stf(o, 24, g5_sub(g5_mul(ra[0], n[1]), g5_mul(ra[1], n[0])));
    }
    if (b_on) {
        for (int i = 0; i < 3; i++) phys_stf(o, 32u + 4u * (uint32_t)i, g5_neg(n[i]));
        phys_stf(o, 48, g5_sub(g5_mul(n[1], rb[2]), g5_mul(n[2], rb[1])));
        phys_stf(o, 52, g5_sub(g5_mul(n[2], rb[0]), g5_mul(n[0], rb[2])));
        phys_stf(o, 56, g5_sub(g5_mul(n[0], rb[1]), g5_mul(n[1], rb[0])));
    }
}

PHYS_ENTRY(089BE118) {
    const int a_on = PT0 != 0, b_on = PT1 != 0;
    uint8_t *o = phys_map(PA0, 60);
    const uint8_t *np = phys_map(PA1, 12), *ap = a_on ? phys_map(PA2, 12) : NULL, *bp = b_on ? phys_map(PA3, 12) : NULL;
    if (!o || !np || (a_on && !ap) || (b_on && !bp)) { physics_reference_089BE118(); return; }
    float n[3], ra[3] = { 0, 0, 0 }, rb[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++) { n[i] = phys_ldf(np, 4u * (uint32_t)i); if (a_on) ra[i] = phys_ldf(ap, 4u * (uint32_t)i); if (b_on) rb[i] = phys_ldf(bp, 4u * (uint32_t)i); }
    g5r_pair_jacobian(o, n, ra, rb, a_on, b_on);
    phys_dirty(PA0, 60);
}
