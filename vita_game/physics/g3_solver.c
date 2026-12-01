/* Fable PX G3 (2026-11-01): the iterative constraint solve of the game's
 * physics engine, as Vita C.
 *
 *  089A8888 ProcessStreamBatchesThroughSharedContext: for each batch of an
 *    island, fills the shared solver context (word 089ED400) with the
 *    batch's stream pointers, counts and parameters and calls the solve
 *    callback (normally 089A84F0) on it; then advances the stream pointers.
 *  089A84F0 IterateSelectedQuadLanesWithSignDifferences: one batch: the
 *    sign-of-difference quads, then pivot (089A839C) / clamp-and-update
 *    (089A81FC) steps until no lane is violated or the iteration limit.
 *  089A81FC ClampMatrixCellAndApplyConstraintDelta: clamp one cell into its
 *    bounds, mark which bound it hit, propagate the delta (089A7D1C, group
 *    G2, guest) and apply it to the cell's accumulator.
 *
 * Exact semantics: lean-batch-035 (psp_body_089A8888/84F0/81FC). Guest
 * pointers that guest code receives (089A7D1C's descriptor and context
 * copies) live on the guest stack, in the original's frame. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g3.h"
#include "g2_api.h"
#include "g3_api.h"

void physics_reference_089A81FC(void), physics_reference_089A84F0(void), physics_reference_089A8888(void);

/* ---- 089A81FC ---------------------------------------------------------- */
/* i, c: the cell (row i, lane c); pv = the pivot's current value; lo, hi =
 * the bounds; a = the cell's base value; b, cc, d: the update weights.
 * desc = the {p, n, x} descriptor of the accumulator stream (its p is the
 * accumulator), *_cells = the base addresses of the value, low-flag and
 * high-flag streams, ctx = the 136-byte solve context (host copy). */
void g3_clamp_cell(int32_t i, int32_t c, float pv, float lo, float hi, float a, float b, float cc, float d,
                   const uint32_t desc[3], uint32_t x_cells, uint32_t lo_cells, uint32_t hi_cells, const void *ctx){
    const uint32_t cell = (uint32_t)i * 16u + (uint32_t)c * 4u;
    float x = phys_fsub(a, pv);
    if (x < lo) x = lo;
    if (!(x <= hi)) x = hi;
    phys_wf(x_cells + cell, x);
    phys_w32(lo_cells + cell, x == lo ? 0u : 0x3F800000u);
    phys_w32(hi_cells + cell, x == hi ? 0u : 0x3F800000u);
    const float delta = phys_fsub(x, a);
    /* 089A7D1C(f12 = delta, a0 = copy of desc, a1 = copy of ctx[0..136), a2 = 4i + c) */
    const uint32_t f = phys_stack_push(432);
    phys_w32(f + 12, desc[0]); phys_w32(f + 16, desc[1]); phys_w32(f + 20, desc[2]);
    {
        uint8_t *dst = phys_map(f + 232, 136);
        if (dst) { memcpy(dst, ctx, 136); phys_dirty(f + 232, 136); }
        else for (uint32_t k = 0; k < 136; k += 4) phys_w32(f + 232 + k, phys_ld32(ctx, k));
    }
    float ff[2] = { 0, PF(13) };
    g2_scatter_scaled_column(f + 12, f + 232, (uint32_t)i * 4u + (uint32_t)c, delta, ff);
    const uint32_t acc = phys_r32(f + 12) + cell;
    phys_stack_pop(432);
    const float w = phys_fadd(cc, phys_fmul(d, b));
    phys_wf(acc, phys_fadd(phys_rf(acc), phys_fmul(delta, w)));
}

/* a0 = &i, a1 = &c, a2 = desc, a3 -> lo-flag stream, t0 -> hi-flag stream,
 * t1 -> value stream, t2 = ctx; f12 pv, f13 lo, f14 hi, f15 a, f16 b,
 * f17 cc, f18 d (f19 unused). The MIPS leaves f0 = f17. */
PHYS_ENTRY(089A81FC){
    GUEST_PREEMPT_CHECK(0x089A81FCu);
    const uint32_t desc[3] = { phys_r32(PA2), phys_r32(PA2 + 4), phys_r32(PA2 + 8) };
    const float cc = PF(17);
    uint32_t ctx[34];
    for (uint32_t k = 0; k < 34; k++) ctx[k] = phys_r32(PT2 + 4u * k);
    g3_clamp_cell((int32_t)phys_r32(PA0), (int32_t)phys_r32(PA1), PF(12), PF(13), PF(14), PF(15), PF(16), cc, PF(18),
                  desc, phys_r32(PT1), phys_r32(PA3), phys_r32(PT0), ctx);
    PF(0) = cc;
}

/* ---- 089A84F0 ---------------------------------------------------------- */
/* Fields of the 268-byte batch context (a2; the MIPS copies it to its frame
 * first and reads the copy). Streams are {ptr, count, x} descriptors. */
#define G3C_LO 136u        /* {lo stream}: 3 words */
#define G3C_HI 148u        /* {hi stream} */
#define G3C_B 160u         /* b stream (pointer) */
#define G3C_SRC_P 172u     /* source quads for the pivot stream */
#define G3C_COUNT 176u     /* quads to initialise */
#define G3C_SRC_V 184u     /* source quads for the value stream */
#define G3C_CC 244u        /* float weights cc, d, and the pivot threshold */
#define G3C_D 248u
#define G3C_BEST 252u
#define G3C_LIMIT 260u     /* iteration limit */
#define G3_ITER_COUNTER 0x08D8D4ECu   /* global: iterations of the current batch */

static float g3_lane(uint32_t stream, int32_t i, int32_t c){ return phys_rf(stream + ((uint32_t)i << 4) + ((uint32_t)c << 2)); }

/* a = {value stream desc (3 words), pivot stream desc {p, n, x}};
 * b = {lo-flag desc, hi-flag desc}; ctx = the batch context. */
void g3_iterate_lanes(uint32_t a, uint32_t b, uint32_t ctx){
    phys_stack_push(688);   /* the MIPS's frame: guest callees below run where they always ran */
    uint32_t F[67];
    {
        const uint8_t *src = phys_map(ctx, 268);
        if (src) memcpy(F, src, 268);
        else for (int k = 0; k < 67; k++) F[k] = phys_r32(ctx + 4u * (uint32_t)k);
    }
    const uint32_t v_desc[3] = { phys_r32(a), phys_r32(a + 4), phys_r32(a + 8) };
    const uint32_t p_desc[3] = { phys_r32(a + 12), phys_r32(a + 16), phys_r32(a + 20) };
    const uint32_t lo_desc0 = F[G3C_LO / 4], hi_desc0 = F[G3C_HI / 4];
    const uint32_t lof = phys_r32(b), hif = phys_r32(b + 12);
    float fb; memcpy(&fb, &F[G3C_BEST / 4], 4);
    float fcc, fd; memcpy(&fcc, &F[G3C_CC / 4], 4); memcpy(&fd, &F[G3C_D / 4], 4);
    const uint32_t stream_b = F[G3C_B / 4];

    /* p[k] = src_p[k]; v[k] = src_v[k]; lo flag = sgn|v - lo|, hi flag = sgn|v - hi| */
    const uint32_t count = F[G3C_COUNT / 4];
    if (count) {
        g3_quad q4 = { { 0 } }, q5 = { { 0 } }, q6 = { { 0 } }, q7 = { { 0 } };
        /* the six streams mapped once (count < 2^24); else quad by quad */
        const uint32_t bytes = count * 16u;
        uint8_t *sp4 = NULL, *sp5 = NULL, *dp = NULL, *dv = NULL, *s6 = NULL, *s7 = NULL, *dl = NULL, *dh = NULL;
        if (count < 0x01000000u) {
            sp4 = phys_map(F[G3C_SRC_P / 4] & ~15u, bytes); sp5 = phys_map(F[G3C_SRC_V / 4] & ~15u, bytes);
            dp = phys_map(p_desc[0] & ~15u, bytes); dv = phys_map(v_desc[0] & ~15u, bytes);
            s6 = phys_map(lo_desc0 & ~15u, bytes); s7 = phys_map(hi_desc0 & ~15u, bytes);
            dl = phys_map(lof & ~15u, bytes); dh = phys_map(hif & ~15u, bytes);
        }
        const int mapped = sp4 && sp5 && dp && dv && s6 && s7 && dl && dh;
        uint32_t k = 0, off = 0;
        do {
            if (mapped) { memcpy(q4.v, sp4 + off, 16); memcpy(q5.v, sp5 + off, 16); memcpy(dp + off, q4.v, 16); memcpy(dv + off, q5.v, 16);
                          memcpy(q6.v, s6 + off, 16); memcpy(q7.v, s7 + off, 16); }
            else { q4 = g3_ldq(F[G3C_SRC_P / 4] + off); q5 = g3_ldq(F[G3C_SRC_V / 4] + off); g3_stq(p_desc[0] + off, &q4); g3_stq(v_desc[0] + off, &q5);
                   q6 = g3_ldq(lo_desc0 + off); q7 = g3_ldq(hi_desc0 + off); }
            for (int l = 0; l < 4; l++) {
                q4.v[l] = (phys_bits(phys_vsub(q5.v[l], q6.v[l])) & 0x7F800000u) ? 1.0f : 0.0f;
                q5.v[l] = (phys_bits(phys_vsub(q5.v[l], q7.v[l])) & 0x7F800000u) ? 1.0f : 0.0f;
            }
            if (mapped) { memcpy(dl + off, q4.v, 16); memcpy(dh + off, q5.v, 16); }
            else { g3_stq(lof + off, &q4); g3_stq(hif + off, &q5); }
            k++; off += 16;
        } while (k != count);
        if (mapped) { phys_dirty(p_desc[0] & ~15u, bytes); phys_dirty(v_desc[0] & ~15u, bytes); phys_dirty(lof & ~15u, bytes); phys_dirty(hif & ~15u, bytes); }
        g3_set_vquad(4, &q4); g3_set_vquad(5, &q5); g3_set_vquad(6, &q6); g3_set_vquad(7, &q7);
    }
    g3_pivot pv;
    g3_pivot_search(p_desc[0], p_desc[1], lof, hif, fb, &pv);
    phys_w32(G3_ITER_COUNTER, 0);
    int ran = 0;
    while (phys_r32(G3_ITER_COUNTER) < F[G3C_LIMIT / 4] && pv.i != -1) {
        const int32_t i = pv.i, c = pv.c;
        const float fp = g3_lane(p_desc[0], i, c), fv = g3_lane(v_desc[0], i, c);
        const float flo = g3_lane(lo_desc0, i, c), fhi = g3_lane(hi_desc0, i, c), fbv = g3_lane(stream_b, i, c);
        g3_clamp_cell(i, c, fp, flo, fhi, fv, fbv, fcc, fd, p_desc, v_desc[0], lof, hif, F);
        ran = 1;
        g3_pivot_search(p_desc[0], p_desc[1], lof, hif, fb, &pv);
        phys_w32(G3_ITER_COUNTER, phys_r32(G3_ITER_COUNTER) + 1u);
    }
    if (ran) PF(0) = fcc;
    phys_w32(a + 24, phys_r32(G3_ITER_COUNTER));
    phys_stack_pop(688);
}

PHYS_ENTRY(089A84F0){
    GUEST_PREEMPT_CHECK(0x089A84F0u);
    g3_iterate_lanes(PA0, PA1, PA2);
}

/* ---- 089A8888 ---------------------------------------------------------- */
/* The shared solver context: word 089ED400 points to it; the callback gets
 * (ctx+112, ctx+144, ctx+176). Offsets as the MIPS uses them. */
#define G3_SHARED_CTX 0x089ED400u
#define G3I_BATCHES 252u      /* island: batch count */
#define G3I_SIZES 208u        /* island: per-batch row counts */
#define G3I_ROWS 220u         /* island: per-batch byte sizes (>> 2 = rows) */
#define G3I_IDX 232u          /* island: per-batch index counts */
#define G3I_TOTAL 260u
#define G3I_SPLIT 264u

#define G3G_BYTES 448u
#define G3I_BYTES 268u
static void g3_copy3(g3_view d, uint32_t off, g3_view s, uint32_t soff){
    const uint32_t x = g3_l32(s, soff), y = g3_l32(s, soff + 4), z = g3_l32(s, soff + 8);
    g3_s32(d, off, x); g3_s32(d, off + 4, y); g3_s32(d, off + 8, z);
}
static void g3_put3(g3_view d, uint32_t off, const uint32_t v[3]){ g3_s32(d, off, v[0]); g3_s32(d, off + 4, v[1]); g3_s32(d, off + 8, v[2]); }
static void g3_add_field(g3_view d, uint32_t off, uint32_t add){ g3_s32(d, off, g3_l32(d, off) + add); }
static void g3_load3(uint32_t a, uint32_t v[3]){ const g3_view s = g3_v(a, 12); for (uint32_t k = 0; k < 3; k++) v[k] = g3_l32(s, 4u * k); }

/* a0 = vec a (3 words; word 1 is advanced), a1 = vec b (same), a2 = out
 * {ptr to per-batch results, count}, a3 = two vec3s, t0 = 136-byte solve
 * parameters, t2/t3 = vec3s; stack: +0/+4 vec3 pointers, +8 island, +12
 * params {f0, f1, .., +16 mode, +20 total, +24 fixed, +28 f, +32 f, +52 w},
 * +16 the solve callback. hi/lo and v0/v1 are written where the MIPS writes
 * them (it ends with the callback's, or its own when there are no batches).
 * The shared context (G3G_BYTES) and the island (G3I_BYTES) are mapped once;
 * the callback 089A84F0 (the usual one) is called as C. */
void g3_stream_batches(uint32_t va, uint32_t vb, uint32_t out, uint32_t pair3, uint32_t prm136,
                       uint32_t v2, uint32_t v3, uint32_t sp_in){
    const uint32_t frame = phys_stack_push(576);   /* = sp_in - 576, the MIPS's frame */
    uint32_t P[34];
    {
        const g3_view pv = g3_v(prm136, 136);
        for (uint32_t k = 0; k < 34; k++) P[k] = g3_l32(pv, 4u * k);
    }
    PV0 = P[32]; PV1 = frame + 128u;
    uint32_t c308[3], c332[3], c356[3], c380[3];
    g3_load3(v2, c308); g3_load3(v3, c332);
    const g3_view args = g3_v(sp_in, 20);
    const uint32_t isl = g3_l32(args, 8), Q = g3_l32(args, 12), cb = g3_l32(args, 16);
    g3_load3(g3_l32(args, 0), c356); g3_load3(g3_l32(args, 4), c380);
    const g3_view q = g3_v(Q, 56);
    const float q0 = g3_lf(q, 0), q1 = g3_lf(q, 4);
    const uint32_t mode = g3_l32(q, 16);
    uint32_t total = g3_l32(q, 20);
    const uint32_t fixed = g3_l32(q, 24);
    const float q28 = g3_lf(q, 28), q32 = g3_lf(q, 32);
    const uint32_t w52 = g3_l32(q, 52);
    const g3_view iv = g3_v(isl, G3I_BYTES);
    uint32_t left = g3_l32(iv, G3I_TOTAL);
    uint32_t g = phys_r32(G3_SHARED_CTX);
    g3_view gv = g3_v(g, G3G_BYTES);
    if (gv.p) memcpy(gv.p + 176, P, 136);
    else for (uint32_t k = 0; k < 34; k++) phys_w32(g + 176 + 4u * k, P[k]);
    g3_put3(gv, 312, c308);
    g3_put3(gv, 324, c332);
    const float inv = phys_fdiv(1.0f, q0);
    g3_copy3(gv, 336, iv, 100);
    g3_put3(gv, 348, c356);
    g3_sf(gv, 420, q1); g3_sf(gv, 424, inv); g3_sf(gv, 428, q28); g3_sf(gv, 432, q32);
    g3_put3(gv, 360, c380);
    { const g3_view p3 = g3_v(pair3, 24); g3_copy3(gv, 144, p3, 0); g3_copy3(gv, 156, p3, 12); }
    { const g3_view a = g3_v(va, 12); g3_copy3(gv, 112, a, 0); }
    { const g3_view b = g3_v(vb, 12); g3_copy3(gv, 124, b, 0); }
    g3_vdirty(gv, G3G_BYTES);

    /* per = min(total / batches, 3) rows a batch (divu/mult as the MIPS) */
    uint32_t nb = g3_l32(iv, G3I_BATCHES), per = 3;
    psp_divu(total, nb);
    if (psp_cpu.lo < 3u) { psp_divu(total, nb); per = psp_cpu.lo; }
    psp_mult(per, nb);
    if (nb) {
        total -= psp_cpu.lo;
        uint32_t k = 0, s0 = 0;
        do {
            g = phys_r32(G3_SHARED_CTX); gv = g3_v(g, G3G_BYTES);
            if (mode == 0) {
                total += per;
                uint32_t rows = 0;
                if (g3_l32(iv, G3I_SPLIT)) {
                    rows = total;
                    if (left) {
                        psp_mult(total - per, phys_r32(g3_l32(iv, G3I_SIZES) + s0));
                        psp_divu(psp_cpu.lo, left);
                        rows = per + psp_cpu.lo;
                    }
                }
                g3_s32(gv, 436, rows);
            } else if (mode == 1) {
                g3_s32(gv, 436, fixed);
            }
            const uint32_t rows4 = phys_r32(g3_l32(iv, G3I_ROWS) + s0) >> 2;
            g3_s32(gv, 316, rows4); g3_s32(gv, 328, rows4); g3_s32(gv, 340, rows4);
            g3_s32(gv, 352, rows4); g3_s32(gv, 364, rows4);
            g3_s32(gv, 300, phys_r32(g3_l32(iv, G3I_IDX) + s0));
            g3_s32(gv, 304, phys_r32(g3_l32(gv, 252) + s0));
            g3_s32(gv, 308, rows4);
            g3_s32(gv, 208, phys_r32(g3_l32(gv, 252) + s0));
            g3_s32(gv, 184, phys_r32(g3_l32(iv, G3I_IDX) + s0));
            g3_s32(gv, 148, rows4); g3_s32(gv, 160, rows4); g3_s32(gv, 116, rows4); g3_s32(gv, 128, rows4);
            g3_s32(gv, 440, w52);
            g3_vdirty(gv, G3G_BYTES);
            PA0 = g + 112; PA1 = g + 144; PA2 = g + 176; PA3 = cb;
            if (cb == 0x089A84F0u) {   /* the usual solve callback, as C */
                const uint32_t ra = psp_cpu.r[31]; psp_cpu.r[31] = 0x089A8D38u;
                g3_iterate_lanes(g + 112, g + 144, g + 176);
                psp_cpu.r[31] = ra;
            } else phys_call(cb, 0x089A8D38u);
            /* advance the streams past this batch */
            g = phys_r32(G3_SHARED_CTX); gv = g3_v(g, G3G_BYTES);
            total -= g3_l32(gv, 136);
            if ((int32_t)total < 0) total = 0;
            const uint32_t used = phys_r32(g3_l32(iv, G3I_SIZES) + s0);
            g3_add_field(gv, 176, phys_r32(g3_l32(gv, 252) + s0) * 96u);
            g3_add_field(gv, 204, phys_r32(g3_l32(gv, 252) + s0) << 2);
            const uint32_t r4 = phys_r32(g3_l32(iv, G3I_ROWS) + s0) >> 2;
            g3_add_field(gv, 288, r4 << 3);
            g3_add_field(gv, 276, r4 << 3);
            g3_add_field(gv, 180, phys_r32(g3_l32(iv, G3I_IDX) + s0) << 2);
            g3_add_field(gv, 312, r4 << 4); g3_add_field(gv, 324, r4 << 4); g3_add_field(gv, 336, r4 << 4);
            left -= used;
            g3_add_field(gv, 348, r4 << 4); g3_add_field(gv, 360, r4 << 4); g3_add_field(gv, 112, r4 << 4);
            g3_vdirty(gv, G3G_BYTES);
            phys_w32(va + 4, phys_r32(va + 4) + r4);
            phys_w32(vb + 4, phys_r32(vb + 4) + r4);
            phys_w32(phys_r32(out) + s0, g3_l32(gv, 136));
            nb = g3_l32(iv, G3I_BATCHES);
            k++; s0 += 4;
        } while (k != nb);
    }
    phys_w32(out + 4, nb);
    phys_stack_pop(576);
}

PHYS_ENTRY(089A8888){
    GUEST_PREEMPT_CHECK(0x089A8888u);
    g3_stream_batches(PA0, PA1, PA2, PA3, PT0, PT2, PT3, PSP_);
}
