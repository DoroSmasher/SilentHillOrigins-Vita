/* Fable PX group G2: pieces of the grouped constraint solve (the batch
 * solver 089A1150 runs them) as Vita C (README.md). Semantics: the desktop
 * reference's generated C (lean batch-035). Straight-line float blocks are
 * kept in the MIPS order of loads, operations and stores (the f-names are
 * the original's registers), so aliased records behave as on the PSP. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g2_phys.h"

/* ---- 089A0AF8 AccumulateGroupVelocitiesAndBuildConstraintRows -------------
 * For each active island record R of the batch (K1: { .., +4 count, +16
 * records of 40 bytes }; skipped when R +24 & 3):
 *  - each part of each body gets its row index (u16 at part +32 = rows so
 *    far, list A3) and its velocity record V (32 bytes, base at *T0) gets
 *    gravity K2 * inverse mass (M +12, mass records of 48 bytes at *T1)
 *    minus the damping terms of the part (+20 linear, +24 angular) times
 *    the state X (32 bytes at *T3); the angular half uses the inertia
 *    matrix (64 bytes at *T2) when the flag word (*K0)[k] has bit 1;
 *  - 089BDE44(A0, R +20) begins the island; its joints and the bodies'
 *    contact items get their rows (list A1) and 089BF828(A0, item, 0, dt);
 *  - its touching contacts (+4 chain, +172 set) get rows in A2 and A1 and
 *    089BEFE0(A0, contact, f13 argument); 089BDE98(A0) ends the island.
 * Like 089A050C it does not save the s registers and f20/f22/f24 it uses;
 * the guest entry leaves them as the original does. */
typedef struct { uint32_t s6; int any, full, s6_set; } g2_rows_regs;
static void g2_rows(uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3, uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3,
                    float dt, float f13arg, uint32_t K0, uint32_t K1, uint32_t K2, g2_rows_regs *out)
{
    phys_w32(A3 + 4u, 0);
    phys_w32(A2 + 4u, 0);
    if (!phys_r32(K1 + 4u)) return;
    if (out) out->any = 1;
    g2_frame_enter(112u);
    const float zero = phys_float(0);
    uint32_t i = 0, roff = 0;
    do {
        const uint32_t R = phys_r32(K1 + 16u) + roff;
        if (phys_r32(R + 24u) & 3u) continue;
        for (uint32_t t8 = 0; t8 < phys_r32(R + 12u); t8++) {
            const uint32_t B = phys_r32(phys_r32(R) + 4u * t8);
            for (uint32_t t2 = 0; t2 < phys_r16(B + 12u); t2++) {
                const uint32_t a2 = phys_r32(phys_r32(B + 16u) + 12u * t2 + 4u);
                const uint32_t vb = phys_r32(T0), k = phys_r32(a2 + 4u), xb = phys_r32(T3), mb = phys_r32(T1);
                phys_w16(a2 + 32u, (uint16_t)phys_r32(A3 + 4u));
                const uint32_t a1 = mb + k * 48u;
                const uint32_t n = phys_r32(A3 + 4u), list = phys_r32(A3);
                phys_w32(A3 + 4u, n + 1u);
                phys_w32(list + 4u * n, k);
                const uint32_t a0 = vb + (k << 5), a3 = xb + (k << 5), s7 = K2;
                g2_win w_a0 = g2_open(a0, 32u), w_a1 = g2_open(a1, 48u), w_a2 = g2_open(a2, 28u), w_a3 = g2_open(a3, 32u);
                const g2_win w_s7 = g2_open(s7, 12u);
                float f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19;
                f12 = g2_lf(&w_s7, s7 + 0u); f13 = g2_lf(&w_a1, a1 + 12u); f12 = phys_fmul(f12, f13);
                f14 = g2_lf(&w_a0, a0 + 0u); f15 = g2_lf(&w_a0, a0 + 4u); f16 = g2_lf(&w_a0, a0 + 8u); f12 = phys_fadd(f14, f12); g2_sf(&w_a0, a0 + 0u, f12);
                f12 = g2_lf(&w_s7, s7 + 4u); f17 = g2_lf(&w_a1, a1 + 12u); f12 = phys_fmul(f12, f17); f13 = g2_lf(&w_a0, a0 + 0u);
                f12 = phys_fadd(f15, f12); g2_sf(&w_a0, a0 + 4u, f12);
                f12 = g2_lf(&w_s7, s7 + 8u); f14 = g2_lf(&w_a1, a1 + 12u); f12 = phys_fmul(f12, f14); f12 = phys_fadd(f16, f12); g2_sf(&w_a0, a0 + 8u, f12);
                f12 = g2_lf(&w_a1, a1 + 12u); f15 = g2_lf(&w_a2, a2 + 20u); f17 = g2_lf(&w_a3, a3 + 0u); f12 = phys_fmul(f12, f15);
                f18 = g2_lf(&w_a0, a0 + 4u); f12 = phys_fmul(f12, f17); f12 = phys_fneg(f12); f12 = phys_fadd(f13, f12); g2_sf(&w_a0, a0 + 0u, f12);
                f12 = g2_lf(&w_a1, a1 + 12u); f14 = g2_lf(&w_a2, a2 + 20u); f15 = g2_lf(&w_a3, a3 + 4u); f12 = phys_fmul(f12, f14);
                f16 = g2_lf(&w_a0, a0 + 8u); f12 = phys_fmul(f12, f15); f12 = phys_fneg(f12); f12 = phys_fadd(f18, f12); g2_sf(&w_a0, a0 + 4u, f12);
                f12 = g2_lf(&w_a1, a1 + 12u); f13 = g2_lf(&w_a2, a2 + 20u); f14 = g2_lf(&w_a3, a3 + 8u); f12 = phys_fmul(f12, f13);
                f12 = phys_fmul(f12, f14); f13 = g2_lf(&w_a0, a0 + 16u); f12 = phys_fneg(f12); f12 = phys_fadd(f16, f12); g2_sf(&w_a0, a0 + 8u, f12);
                const uint32_t flag = phys_r32(phys_r32(K0) + 4u * k) & 2u;
                f12 = g2_lf(&w_a3, a3 + 16u); f14 = g2_lf(&w_a2, a2 + 24u);
                if (flag) {
                    const uint32_t t0 = phys_r32(T2) + (k << 6);
                    const g2_win w_t0 = g2_open(t0, 44u);
                    f15 = g2_lf(&w_t0, t0 + 0u); f16 = g2_lf(&w_a3, a3 + 20u); f17 = g2_lf(&w_t0, t0 + 4u); f18 = phys_fmul(f12, f15);
                    f19 = g2_lf(&w_t0, t0 + 16u); f0 = phys_fmul(f16, f17); f2 = g2_lf(&w_a3, a3 + 24u); f1 = g2_lf(&w_t0, t0 + 20u);
                    f3 = phys_fmul(f12, f19); f4 = g2_lf(&w_t0, t0 + 8u); f5 = phys_fmul(f16, f1); f6 = g2_lf(&w_t0, t0 + 24u);
                    f18 = phys_fadd(f18, f0); f8 = g2_lf(&w_t0, t0 + 32u); f9 = g2_lf(&w_t0, t0 + 36u); f7 = phys_fmul(f2, f4);
                    f12 = phys_fmul(f12, f8); f10 = g2_lf(&w_t0, t0 + 40u); f16 = phys_fmul(f16, f9); f0 = phys_fmul(f2, f6);
                    f3 = phys_fadd(f3, f5); f18 = phys_fadd(f18, f7); f12 = phys_fadd(f12, f16); f2 = phys_fmul(f2, f10);
                    f0 = phys_fadd(f3, f0); f5 = g2_lf(&w_a1, a1 + 0u); f7 = g2_lf(&w_a1, a1 + 4u); f16 = g2_lf(&w_a1, a1 + 16u);
                    f5 = phys_fmul(f5, f18); f12 = phys_fadd(f12, f2); f7 = phys_fmul(f7, f18); f3 = g2_lf(&w_a1, a1 + 8u);
                    f16 = phys_fmul(f16, f0); f2 = g2_lf(&w_a1, a1 + 20u); f18 = phys_fmul(f3, f18); f11 = g2_lf(&w_a1, a1 + 24u);
                    f2 = phys_fmul(f2, f0); f16 = phys_fadd(f5, f16); f3 = g2_lf(&w_a1, a1 + 32u); f2 = phys_fadd(f7, f2);
                    f5 = g2_lf(&w_a1, a1 + 36u); f0 = phys_fmul(f11, f0); f3 = phys_fmul(f3, f12); f5 = phys_fmul(f5, f12);
                    f7 = g2_lf(&w_a1, a1 + 40u); f18 = phys_fadd(f18, f0); f16 = phys_fadd(f16, f3); f12 = phys_fmul(f7, f12);
                    f2 = phys_fadd(f2, f5); f15 = phys_fmul(f16, f15); f12 = phys_fadd(f18, f12); f19 = phys_fmul(f2, f19);
                    f17 = phys_fmul(f16, f17); f0 = phys_fmul(f12, f8); f15 = phys_fadd(f15, f19); f1 = phys_fmul(f2, f1);
                    f3 = phys_fmul(f12, f9); f15 = phys_fadd(f15, f0); f19 = g2_lf(&w_a0, a0 + 20u); f17 = phys_fadd(f17, f1);
                    f16 = phys_fmul(f16, f4); f14 = phys_fmul(f15, f14); f17 = phys_fadd(f17, f3); f18 = phys_fmul(f2, f6);
                    f14 = phys_fneg(f14); f13 = phys_fadd(f13, f14); f15 = phys_fadd(f16, f18); f12 = phys_fmul(f12, f10);
                    g2_sf(&w_a0, a0 + 16u, f13); f13 = g2_lf(&w_a2, a2 + 24u); f13 = phys_fmul(f17, f13); f14 = g2_lf(&w_a0, a0 + 24u);
                    f12 = phys_fadd(f15, f12); f13 = phys_fneg(f13); f13 = phys_fadd(f19, f13); g2_sf(&w_a0, a0 + 20u, f13);
                    f13 = g2_lf(&w_a2, a2 + 24u); f12 = phys_fmul(f12, f13); f12 = phys_fneg(f12); f12 = phys_fadd(f14, f12);
                    g2_sf(&w_a0, a0 + 24u, f12);
                } else {
                    f15 = g2_lf(&w_a1, a1 + 44u); f14 = phys_fmul(f15, f14); f16 = g2_lf(&w_a0, a0 + 20u); f12 = phys_fmul(f14, f12);
                    f12 = phys_fneg(f12); f12 = phys_fadd(f13, f12); g2_sf(&w_a0, a0 + 16u, f12);
                    f12 = g2_lf(&w_a1, a1 + 44u); f17 = g2_lf(&w_a2, a2 + 24u); f15 = g2_lf(&w_a3, a3 + 20u); f12 = phys_fmul(f12, f17);
                    f14 = g2_lf(&w_a0, a0 + 24u); f12 = phys_fmul(f12, f15); f12 = phys_fneg(f12); f12 = phys_fadd(f16, f12);
                    g2_sf(&w_a0, a0 + 20u, f12);
                    f12 = g2_lf(&w_a1, a1 + 44u); f13 = g2_lf(&w_a2, a2 + 24u); f17 = g2_lf(&w_a3, a3 + 24u); f12 = phys_fmul(f12, f13);
                    f12 = phys_fmul(f12, f17); f12 = phys_fneg(f12); f12 = phys_fadd(f14, f12); g2_sf(&w_a0, a0 + 24u, f12);
                }
                g2_flush(&w_a0);
                (void)f0; (void)f1; (void)f2; (void)f3; (void)f4; (void)f5; (void)f6; (void)f7; (void)f8; (void)f9; (void)f10; (void)f11;
            }
        }
        g5_ws_store(A0, phys_r32(R + 20u));
        for (uint32_t s1 = 0; s1 < phys_r32(R + 16u); s1++) {
            const uint32_t j = phys_r32(phys_r32(R + 8u) + 4u * s1);
            const uint32_t n = phys_r32(A1 + 4u), list = phys_r32(A1);
            phys_w32(A1 + 4u, n + 1u);
            phys_w32(list + 4u * n, j + 12u);
            g5_joint_rows(A0, phys_r32(phys_r32(R + 8u) + 4u * s1), zero, dt, NULL);
        }
        for (uint32_t b = 0; b < phys_r32(R + 12u); b++) {
            const uint32_t B = phys_r32(phys_r32(R) + 4u * b);
            if (out) { out->s6 = B; out->s6_set = 1; }
            for (uint32_t e = 0; e < phys_r16(B + 20u); e++) {
                const uint32_t E = phys_r32(phys_r32(B + 24u) + 4u * e);
                const uint32_t n = phys_r32(A1 + 4u), list = phys_r32(A1);
                phys_w32(A1 + 4u, n + 1u);
                phys_w32(list + 4u * n, E + 12u);
                g5_joint_rows(A0, phys_r32(phys_r32(B + 24u) + 4u * e), zero, dt, NULL);
            }
        }
        for (uint32_t C = phys_r32(R + 4u); C; C = phys_r32(C + 220u)) {
            if (!phys_r32(C + 172u)) continue;
            uint32_t n = phys_r32(A2 + 4u), list = phys_r32(A2);
            uint32_t v = phys_r32(A0 + 264u);
            phys_w32(A2 + 4u, n + 1u);
            phys_w32(list + 4u * n, v);
            n = phys_r32(A1 + 4u); list = phys_r32(A1); v = phys_r32(C + 176u);
            phys_w32(A1 + 4u, n + 1u);
            phys_w32(list + 4u * n, v);
            g5_contact_rows(A0, C, f13arg, NULL);
        }
        g5_ws_next_group(A0);
        if (out) out->full = 1;
    } while (roff += 40u, ++i != phys_r32(K1 + 4u));
    g2_frame_leave(112u);
}
void g2_build_constraint_rows(uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3, uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3,
                              float dt, float f13arg, uint32_t K0, uint32_t K1, uint32_t K2)
{
    g2_rows(A0, A1, A2, A3, T0, T1, T2, T3, dt, f13arg, K0, K1, K2, NULL);
}
PHYS_ENTRY(089A0AF8)
{
    const uint32_t sp = PSP_, A0 = PA0, A1 = PA1, A2 = PA2;
    const uint32_t K0 = phys_r32(sp), K1 = phys_r32(sp + 4u), K2 = phys_r32(sp + 8u);
    const float dt = PF(12), f13 = PF(13);
    g2_rows_regs r = { 0 };
    g2_rows(A0, A1, A2, PA3, PT0, PT1, PT2, PT3, dt, f13, K0, K1, K2, &r);
    /* the registers the original leaves (it does not restore them) */
    PR(23) = K2; PF(20) = dt;
    if (r.any) PF(24) = phys_float(0);
    if (r.full) {
        PR(16) = 0; PR(17) = A0; PR(18) = A1 + 4u; PR(19) = A1; PR(20) = A2 + 4u; PR(21) = A2; PF(22) = f13;
    }
    if (r.s6_set) PR(22) = r.s6;
}

/* ---- 089A6F98 InitializeAndAccumulateIndexedConstraintVectors -------------
 * Zero the per-row vector pairs of the two row tables (A2: pointers, A3:
 * 64-byte rows) for the n constraints of T2 and set their counts; add each
 * constraint block's weighted pairs (089A6E08) into the rows of its two
 * bodies; copy the bodies' velocity pairs (*T0 by index list) to the
 * output (*A0, with zero w) and zero A1's pairs; finally scatter the rows
 * back to the bodies (089A6DA4). */
int g2_init_accum_constraint_vectors(uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3,
                                     uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3, uint32_t K)
{
    static const uint32_t lanes[12] = { 0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56 };
    const uint32_t idxl = phys_r32(T0 + 4u), out = phys_r32(A0), vel = phys_r32(T0);
    const uint32_t idx = phys_r32(idxl), blocks = phys_r32(T1), nblk = phys_r32(T1 + 4u) >> 2;
    const uint32_t pairs = phys_r32(T2), n = phys_r32(T2 + 4u);
    const uint32_t wk = phys_r32(K), wt = phys_r32(T3), nidx = phys_r32(idxl + 4u);
    g2_win wA2 = g2_open(A2, 8u), wA3 = g2_open(A3, 8u), wA1 = g2_open(A1, 8u);
    const g2_win LP = g2_open(g2_l32(&wA2, A2), (n & 0xFFFFu) * 4u);
    g2_win RA3 = g2_open(g2_l32(&wA3, A3), (n & 0xFFFFu) * 64u);
    g2_win RA1 = g2_open(g2_l32(&wA1, A1), (nidx & 0xFFFFu) * 32u);
    for (uint32_t c = 0; c < n; c++) {
        g2_win R = g2_open(g2_l32(&LP, g2_l32(&wA2, A2) + 4u * c), 60u);
        for (int l = 0; l < 12; l++) g2_s32(&R, g2_l32(&LP, g2_l32(&wA2, A2) + 4u * c) + lanes[l], 0);
        g2_flush(&R);
        for (int l = 0; l < 12; l++) g2_s32(&RA3, g2_l32(&wA3, A3) + 64u * c + lanes[l], 0);
    }
    g2_s32(&wA2, A2 + 4u, n);
    g2_s32(&wA3, A3 + 4u, n);
    g2_flush(&RA3); g2_flush(&wA2); g2_flush(&wA3);
    for (uint32_t b = 0; b < nblk; b++) {
        const uint32_t blk = blocks + 256u * b, w1 = wt + 16u * b, w2 = wk + 16u * b;
        const g2_win B = g2_open(blk, 64u);
        const int32_t ia = (int32_t)g2_l32(&B, blk + 12u), ib = (int32_t)g2_l32(&B, blk + 44u);
        const uint32_t ra = g2_l32(&B, blk + 28u), rb = g2_l32(&B, blk + 60u);
        if (ia != -1) {
            g2_accum_four_weighted_pairs(g2_l32(&LP, g2_l32(&wA2, A2) + 4u * ra), blk, w1, 0);
            g2_accum_four_weighted_pairs(g2_l32(&wA3, A3) + 64u * ra, blk, w2, 0);
        }
        if (ib != -1) {
            g2_accum_four_weighted_pairs(g2_l32(&LP, g2_l32(&wA2, A2) + 4u * rb), blk, w1, 1);
            g2_accum_four_weighted_pairs(g2_l32(&wA3, A3) + 64u * rb, blk, w2, 1);
        }
    }
    const g2_win IX = g2_open(idx, (nidx & 0xFFFFu) * 4u);
    for (uint32_t j = 0; j < nidx; j++) {
        const uint32_t k = g2_l32(&IX, idx + 4u * j) << 5;
        const uint32_t src = vel + k, dst = out + k;
        const g2_win S = g2_open(src, 28u);
        g2_win D = g2_open(dst, 32u);
        g2_s32(&D, dst + 0u, g2_l32(&S, src + 0u)); g2_s32(&D, dst + 4u, g2_l32(&S, src + 4u));
        uint32_t c = g2_l32(&S, src + 8u); g2_s32(&D, dst + 12u, 0); g2_s32(&D, dst + 8u, c);
        g2_s32(&D, dst + 16u, g2_l32(&S, src + 16u)); g2_s32(&D, dst + 20u, g2_l32(&S, src + 20u));
        c = g2_l32(&S, src + 24u); g2_s32(&D, dst + 28u, 0); g2_s32(&D, dst + 24u, c);
        g2_flush(&D);
        for (uint32_t l = 0; l < 32u; l += 4u) g2_s32(&RA1, g2_l32(&wA1, A1) + 32u * j + l, 0);
    }
    g2_s32(&wA1, A1 + 4u, nidx);
    g2_flush(&RA1); g2_flush(&wA1);
    const g2_win PR_ = g2_open(pairs, (n & 0xFFFFu) * 8u);
    for (uint32_t c = 0; c < n; c++) {
        const int32_t pa = (int32_t)g2_l32(&PR_, pairs + 8u * c), pb = (int32_t)g2_l32(&PR_, pairs + 8u * c + 4u);
        if (pa != -1) {
            g2_add_two_triplets(out + (g2_l32(&IX, idx + 4u * (uint32_t)pa) << 5), g2_l32(&LP, g2_l32(&wA2, A2) + 4u * c));
            g2_add_two_triplets(g2_l32(&wA1, A1) + ((uint32_t)pa << 5), g2_l32(&wA3, A3) + 64u * c);
        }
        if (pb != -1) {
            g2_add_two_triplets(out + (g2_l32(&IX, idx + 4u * (uint32_t)pb) << 5), g2_l32(&LP, g2_l32(&wA2, A2) + 4u * c) + 32u);
            g2_add_two_triplets(g2_l32(&wA1, A1) + ((uint32_t)pb << 5), g2_l32(&wA3, A3) + 64u * c + 32u);
        }
    }
    return n || nidx;   /* the original then leaves f12 = 0 */
}
PHYS_ENTRY(089A6F98)
{
    if (g2_init_accum_constraint_vectors(PA0, PA1, PA2, PA3, PT0, PT1, PT2, PT3, phys_r32(PSP_))) PF(12) = phys_float(0);
}

/* ---- 089A7510 BuildGroupedConstraintEndpointAdjacency ---------------------
 * Solver tables T (offsets as used) from the constraint blocks of A1 (256
 * bytes each; body indices at +12 / +44, -1 for none), the group block
 * counts (*A2, n groups) and the per-body-group sizes (*A3): per-body
 * constraint counts (+64 / +4), per-body row offsets (+52 / +16), then
 * every constraint's two body rows gathered (089A742C) in group order with
 * the row maps (+112 relative row, +40 block, +28 local index, +100 body
 * pair, +76 per-group row count, +32 / +80 totals). */
void g2_build_endpoint_adjacency(uint32_t T, uint32_t A1, uint32_t A2, uint32_t A3)
{
    const uint32_t blocks = phys_r32(A1), nblk = phys_r32(A1 + 4u) >> 2, nb = phys_r32(A1 + 8u);
    uint32_t gcount = phys_r32(A2);
    const uint32_t ngroups = phys_r32(A2 + 4u);
    uint32_t sizes = phys_r32(A3);
    const uint32_t nsizes = phys_r32(A3 + 4u), w2 = phys_r32(A3 + 8u);
    g2_win wT = g2_open(T, 136u);
    const uint32_t mb = nb & 0xFFFFu, mk = nblk & 0xFFFFu;
    g2_win T64 = g2_open(g2_l32(&wT, T + 64u), mb * 4u), T4 = g2_open(g2_l32(&wT, T + 4u), mb * 4u);
    g2_win T52 = g2_open(g2_l32(&wT, T + 52u), mb * 4u), T16 = g2_open(g2_l32(&wT, T + 16u), mb * 4u);
    g2_win T100 = g2_open(g2_l32(&wT, T + 100u), mk * 8u), T112 = g2_open(g2_l32(&wT, T + 112u), mk * 8u);
    g2_win T40 = g2_open(g2_l32(&wT, T + 40u), mk * 8u), T28 = g2_open(g2_l32(&wT, T + 28u), mk * 8u);
    g2_win T76 = g2_open(g2_l32(&wT, T + 76u), (ngroups & 0xFFFFu) * 4u);
    const g2_win BL = g2_open(blocks, mk * 256u), GC = g2_open(gcount, (ngroups & 0xFFFFu) * 4u), SZ = g2_open(sizes, (nsizes & 0xFFFFu) * 4u);
    g2_s32(&wT, T + 88u, sizes); g2_s32(&wT, T + 92u, nsizes); g2_s32(&wT, T + 96u, w2);
    for (uint32_t i = 0; i < nb; i++) { g2_s32(&T64, g2_l32(&wT, T + 64u) + 4u * i, 0); g2_s32(&T4, g2_l32(&wT, T + 4u) + 4u * i, 0); }
    g2_s32(&wT, T + 68u, nb); g2_s32(&wT, T + 8u, nb);
    for (uint32_t b = 0; b < nblk; b++) {
        const uint32_t blk = blocks + 256u * b;
        const int32_t ia = (int32_t)g2_l32(&BL, blk + 12u), ib = (int32_t)g2_l32(&BL, blk + 44u);
        if (ia != -1) {
            uint32_t a = g2_l32(&wT, T + 64u) + 4u * (uint32_t)ia; g2_s32(&T64, a, g2_l32(&T64, a) + 1u);
            a = g2_l32(&wT, T + 4u) + 4u * (uint32_t)ia; g2_s32(&T4, a, g2_l32(&T4, a) + 1u);
        }
        if (ib != -1) {
            uint32_t a = g2_l32(&wT, T + 64u) + 4u * (uint32_t)ib; g2_s32(&T64, a, g2_l32(&T64, a) + 1u);
            a = g2_l32(&wT, T + 4u) + 4u * (uint32_t)ib; g2_s32(&T4, a, g2_l32(&T4, a) + 1u);
        }
    }
    uint32_t total = 0, flat = 0;
    for (uint32_t g = 0; g < nsizes; g++, sizes += 4u) {
        uint32_t local = 0;
        if (!g2_l32(&SZ, sizes)) continue;
        for (uint32_t j = 0; j != g2_l32(&SZ, sizes); j++, flat++) {
            g2_s32(&T52, g2_l32(&wT, T + 52u) + 4u * flat, total);
            g2_s32(&T16, g2_l32(&wT, T + 16u) + 4u * flat, local);
            const uint32_t c = g2_l32(&T64, g2_l32(&wT, T + 64u) + 4u * flat);
            total += c; local += c;
        }
    }
    g2_s32(&wT, T + 56u, nb); g2_s32(&wT, T + 20u, nb); g2_s32(&wT, T + 128u, total); g2_s32(&wT, T + 124u, nb); g2_s32(&wT, T + 132u, nblk);
    for (uint32_t i = 0; i < nb; i++) g2_s32(&T64, g2_l32(&wT, T + 64u) + 4u * i, 0);
    {
        const uint32_t t128 = g2_l32(&wT, T + 128u), t132 = g2_l32(&wT, T + 132u);
        g2_s32(&wT, T + 44u, t128); g2_s32(&wT, T + 116u, t132); g2_s32(&wT, T + 104u, t132);
    }
    /* the rows and the row maps grow to `total` entries */
    T40 = g2_open(g2_l32(&wT, T + 40u), (total & 0xFFFFu) * 4u); T28 = g2_open(g2_l32(&wT, T + 28u), (total & 0xFFFFu) * 4u);
    uint32_t blk_i = 0, base = 0;
    for (uint32_t g = 0; g < ngroups; g++, gcount += 4u) {
        g2_s32(&T76, g2_l32(&wT, T + 76u) + 4u * g, 0);
        uint32_t local = 0;
        for (uint32_t v = 0; v < (g2_l32(&GC, gcount) >> 2); v++, blk_i++, local++) {
            const uint32_t blk = blocks + 256u * blk_i, s3 = 8u * blk_i;
            const int32_t ia = (int32_t)g2_l32(&BL, blk + 12u), ib = (int32_t)g2_l32(&BL, blk + 44u);
            g2_s32(&T100, g2_l32(&wT, T + 100u) + s3, (uint32_t)ia);
            g2_s32(&T100, g2_l32(&wT, T + 100u) + s3 + 4u, (uint32_t)ib);
            for (int end = 0; end < 2; end++) {
                const int32_t body = end ? ib : ia;
                if (body == -1) continue;
                const uint32_t bo = 4u * (uint32_t)body;
                const uint32_t row = g2_l32(&T52, g2_l32(&wT, T + 52u) + bo) + g2_l32(&T64, g2_l32(&wT, T + 64u) + bo);

                g2_gather_four_rows(g2_l32(&wT, T) + row * 96u, blk, (uint32_t)end);
                g2_s32(&T112, g2_l32(&wT, T + 112u) + s3 + 4u * (uint32_t)end, row - base);
                uint32_t a = g2_l32(&wT, T + 64u) + bo; g2_s32(&T64, a, g2_l32(&T64, a) + 1u);
                g2_s32(&T40, g2_l32(&wT, T + 40u) + 4u * row, blk_i);
                g2_s32(&T28, g2_l32(&wT, T + 28u) + 4u * row, local);
                a = g2_l32(&wT, T + 76u) + 4u * g; g2_s32(&T76, a, g2_l32(&T76, a) + 1u);
                g2_s32(&wT, T + 32u, g2_l32(&wT, T + 32u) + 1u);
            }
        }
        g2_s32(&wT, T + 80u, g2_l32(&wT, T + 80u) + 1u);
        base += g2_l32(&T76, g2_l32(&wT, T + 76u) + 4u * g);
    }
    g2_flush(&wT); g2_flush(&T64); g2_flush(&T4); g2_flush(&T52); g2_flush(&T16); g2_flush(&T100);
    g2_flush(&T112); g2_flush(&T40); g2_flush(&T28); g2_flush(&T76);
}
PHYS_ENTRY(089A7510) { g2_build_endpoint_adjacency(PA0, PA1, PA2, PA3); }

/* ---- 089A7A60 AccumulateSolverResidualVector ------------------------------
 * out (A0: quads, n) = 0; for each group g (A1 +64 sizes, +124 groups) and
 * each block of it: out[idx] += block rows * w (089A79E8) and the block is
 * scaled into place (089A7914, group G3); then for every quad i:
 * out[i] -= (P3[i] - P2[i] * P0[i] / f12) / f12, lane by lane, counting
 * the iterations in word 08CF9018. */
void g2_accum_residual(uint32_t A0, uint32_t A1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, float f12in, float out_f[2])
{
    uint32_t pa = phys_r32(a2), pb = phys_r32(a3), pc = phys_r32(t0);
    const uint32_t pd = phys_r32(t1), pe = phys_r32(t2);
    uint32_t out = phys_r32(A0);
    const uint32_t n = phys_r32(A0 + 4u);
    const uint32_t blocks = phys_r32(A1), groups = phys_r32(A1 + 64u), ng = phys_r32(A1 + 124u);
    uint32_t idx = phys_r32(A1 + 40u);
    const float f12 = phys_fdiv(phys_float(0x3F800000u), f12in);
    {
        g2_win O = g2_open(out, (n & 0xFFFFu) * 16u);
        for (uint32_t i = 0; i < n; i++) for (uint32_t l = 0; l < 16u; l += 4u) g2_s32(&O, out + 16u * i + l, 0);
        g2_flush(&O);
    }
    uint32_t blk_i = 0;
    g2_frame_enter(432u);
    for (uint32_t g = 0; g < ng; g++) {
        const uint32_t ga = groups + 4u * g, w = pe + 32u * g, q = pd + 48u * g;
        uint32_t cnt = phys_r32(ga);
        if (cnt) {
            uint32_t s0 = idx, s1 = blocks + 96u * blk_i;
            for (uint32_t s2 = 0; s2 != phys_r32(ga); s2++, s0 += 4u, s1 += 96u, blk_i++) {
                g2_accum_six_weighted_quads(out + (phys_r32(s0) << 4), s1, w);
                g3_scale_rotate(s1, q);
            }
            cnt = phys_r32(ga);
        }
        idx += cnt << 2;
    }
    g2_frame_leave(432u);
    float f13 = phys_float(0x3F800000u), f14, f15, f16, f17 = 0, f18;
    for (uint32_t i = 0; i < n; i++) {
        phys_w32(0x08CF9018u, phys_r32(0x08CF9018u) + 1u);
        const uint32_t a3q = out, t2q = pa, v0q = pc, t3q = pb;
        g2_win w_a3q = g2_open(a3q, 16u);
        const g2_win w_t2q = g2_open(t2q, 16u), w_v0q = g2_open(v0q, 16u), w_t3q = g2_open(t3q, 16u);
        f13 = g2_lf(&w_t2q, t2q + 0u); f14 = g2_lf(&w_v0q, v0q + 0u); f15 = g2_lf(&w_t3q, t3q + 0u); f13 = phys_fmul(f13, f14);
        f16 = g2_lf(&w_a3q, a3q + 0u); f17 = g2_lf(&w_a3q, a3q + 4u); f13 = phys_fmul(f13, f12); f13 = phys_fsub(f15, f13);
        f13 = phys_fmul(f13, f12); f13 = phys_fsub(f16, f13); g2_sf(&w_a3q, a3q + 0u, f13);
        f13 = g2_lf(&w_t2q, t2q + 4u); f14 = g2_lf(&w_v0q, v0q + 4u); f18 = g2_lf(&w_t3q, t3q + 4u); f13 = phys_fmul(f13, f14);
        f15 = g2_lf(&w_a3q, a3q + 8u); f13 = phys_fmul(f13, f12); f13 = phys_fsub(f18, f13); f13 = phys_fmul(f13, f12);
        f13 = phys_fsub(f17, f13); g2_sf(&w_a3q, a3q + 4u, f13);
        f13 = g2_lf(&w_t2q, t2q + 8u); f14 = g2_lf(&w_v0q, v0q + 8u); f16 = g2_lf(&w_t3q, t3q + 8u); f13 = phys_fmul(f13, f14);
        f17 = g2_lf(&w_a3q, a3q + 12u); f13 = phys_fmul(f13, f12); f13 = phys_fsub(f16, f13); f13 = phys_fmul(f13, f12);
        f13 = phys_fsub(f15, f13); g2_sf(&w_a3q, a3q + 8u, f13);
        f13 = g2_lf(&w_t2q, t2q + 12u); f14 = g2_lf(&w_v0q, v0q + 12u); f18 = g2_lf(&w_t3q, t3q + 12u); f13 = phys_fmul(f13, f14);
        f13 = phys_fmul(f13, f12); f13 = phys_fsub(f18, f13); f13 = phys_fmul(f13, f12); f13 = phys_fsub(f17, f13);
        g2_sf(&w_a3q, a3q + 12u, f13);
        g2_flush(&w_a3q);
        out += 16u; pa += 16u; pb += 16u; pc += 16u;
    }
    if (out_f) { out_f[0] = f12; out_f[1] = f13; }
}
PHYS_ENTRY(089A7A60) { float f[2]; g2_accum_residual(PA0, PA1, PA2, PA3, PT0, PT1, PT2, PF(12), f); PF(12) = f[0]; PF(13) = f[1]; }

/* ---- 089A7D1C ScatterScaledConstraintColumnToAdjacentRows -----------------
 * Column c (a2) of constraint block b = c / 4 (lane c % 4, C remainder):
 * the six lane values of the block's rows for body A (and B) times f12 go
 * to the scratch quads S +16.. (S +48..) (S = word 089ED3F8), and every
 * row of A's (B's) adjacency gets them added (089A7C80, group G3).
 * Callers keep f14..f17 across the call (not touched here). */
#define G2_SCRATCH_PTR 0x089ED3F8u
void g2_scatter_scaled_column(uint32_t a0, uint32_t a1, uint32_t c, float f12, float f[2])
{
    const g2_win A = g2_open(a1, 116u);
    const uint32_t a3 = phys_r32(a0), t0 = g2_l32(&A, a1), t1 = g2_l32(&A, a1 + 16u), pairs = g2_l32(&A, a1 + 100u);
    const uint32_t t2 = g2_l32(&A, a1 + 28u), t3 = g2_l32(&A, a1 + 64u), rows = g2_l32(&A, a1 + 112u);
    const int32_t ci = (int32_t)c, b = ci / 4, lane = ci % 4;
    const uint32_t po = (uint32_t)b << 3;
    const int32_t ea = (int32_t)phys_r32(pairs + po), eb = (int32_t)phys_r32(pairs + po + 4u);
    static const uint32_t rowoff[6] = { 0, 16, 32, 48, 64, 80 }, outoff[6] = { 16, 20, 24, 32, 36, 40 };
    float f13 = f[1];
    g2_win S = g2_open(phys_r32(G2_SCRATCH_PTR), 76u);
    if (ea != -1) {
        const uint32_t r = t0 + phys_r32(rows + po) * 96u;
        const g2_win R = g2_open(r, 96u);
        for (int j = 0; j < 6; j++) {
            f13 = phys_fmul(g2_lf(&R, r + rowoff[j] + (uint32_t)(lane * 4)), f12);
            g2_sf(&S, phys_r32(G2_SCRATCH_PTR) + outoff[j], f13);
        }
    }
    if (eb != -1) {
        const uint32_t r = t0 + phys_r32(rows + po + 4u) * 96u;
        const g2_win R = g2_open(r, 96u);
        for (int j = 0; j < 6; j++) {
            const float v = g2_lf(&R, r + rowoff[j] + (uint32_t)(lane * 4));
            if (j == 5) { f12 = phys_fmul(v, f12); f13 = v; g2_sf(&S, phys_r32(G2_SCRATCH_PTR) + 72u, f12); }
            else { f13 = phys_fmul(v, f12); g2_sf(&S, phys_r32(G2_SCRATCH_PTR) + 48u + outoff[j] - 16u, f13); }
        }
    }
    g2_flush(&S);
    g2_frame_enter(320u);
    for (int end = 0; end < 2; end++) {
        const int32_t e = end ? eb : ea;
        if (e == -1) continue;
        const uint32_t cnt_a = t3 + 4u * (uint32_t)e;
        if (!phys_r32(cnt_a)) continue;
        const uint32_t first = t1 + 4u * (uint32_t)e;
        for (uint32_t k = 0; k != phys_r32(cnt_a); k++) {
            const uint32_t r = phys_r32(first) + k;
            g3_acc_rows(a3 + (phys_r32(t2 + 4u * r) << 4), phys_r32(G2_SCRATCH_PTR) + (end ? 48u : 16u), t0 + r * 96u);
        }
    }
    g2_frame_leave(320u);
    f[0] = f12; f[1] = f13;
}
PHYS_ENTRY(089A7D1C) { float f[2] = { 0, PF(13) }; g2_scatter_scaled_column(PA0, PA1, PA2, PF(12), f); PF(12) = f[0]; PF(13) = f[1]; }
