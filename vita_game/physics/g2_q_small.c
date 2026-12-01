/* Fable PX group G2: small leaves of the physics pipeline as Vita C
 * (vita_game/physics/README.md). Semantics from the desktop reference's
 * generated C (batch-015/035); names from function-names.csv.
 *
 * Several of these leaves are called by guest code that keeps values in
 * temporary registers across the call (the compiler knew the leaf does not
 * touch them): a native entry writes only the registers the original writes
 * and a caller reads (noted per function). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g2_phys.h"

/* ---- 0889D95C ClearScratchPageAndReloadIndexedWord ------------------------
 * Zeroes the 4 KB below the caller's sp (the original's own frame), then
 * word(089EF860) = frame[word(089EF860)] -- 0 for an index in 0..1023. */
#define G2_STACKPAGE_INDEX 0x089EF860u
void g2_clear_stack_page_reload(uint32_t sp)
{
    const uint32_t base = sp - 4096u;
    uint8_t *p = phys_map(base, 4096u);
    if (p) { memset(p, 0, 4096u); phys_dirty(base, 4096u); }
    else for (uint32_t i = 0; i < 1024u; i++) phys_w32(base + 4u * i, 0);
    const uint32_t idx = phys_r32(G2_STACKPAGE_INDEX);
    phys_w32(G2_STACKPAGE_INDEX, phys_r32(base + (idx << 2)));
}
PHYS_ENTRY(0889D95C)
{
    g2_clear_stack_page_reload(PSP_);
    /* registers as the original leaves them (no caller reads them) */
    PA0 = 0x089F0000u; PA1 = phys_r32(G2_STACKPAGE_INDEX); PA2 = 0;
}

/* ---- 089A0458 / 089A0494 / 089A04A0: solver setters, return the solver --- */
PHYS_ENTRY(089A0458) { phys_wf(PA0, PF(12)); PV0 = PA0; }
PHYS_ENTRY(089A0494) { phys_w32(PA0 + 8u, PA1); PV0 = PA0; }
PHYS_ENTRY(089A04A0) { phys_w32(PA0 + 4u, PA1); PV0 = PA0; }

/* ---- 089A04AC ClearIndexedPairsOfTriplets ---------------------------------
 * a0 -> { vec base, list }; list = { u32 *idx, u32 n }: for each idx zero
 * the two triplets (+0..8, +16..24) of the 32-byte record base + 32*idx. */
void g2_clear_indexed_pairs_of_triplets(uint32_t a0)
{
    const uint32_t list = phys_r32(a0 + 4u), base = phys_r32(a0);
    if (!phys_r32(list + 4u)) return;
    const g2_win L = g2_open(list, 8u);
    const g2_win IX = g2_open(g2_l32(&L, list), (g2_l32(&L, list + 4u) & 0xFFFFu) * 4u);
    uint32_t i = 0;
    do {
        const uint32_t rec = base + (g2_l32(&IX, g2_l32(&L, list) + 4u * i) << 5);
        g2_win R = g2_open(rec, 28u);
        g2_s32(&R, rec + 8u, 0); g2_s32(&R, rec + 4u, 0); g2_s32(&R, rec + 0u, 0);
        g2_s32(&R, rec + 24u, 0); g2_s32(&R, rec + 20u, 0); g2_s32(&R, rec + 16u, 0);
        g2_flush(&R);
        i++;
    } while (i != g2_l32(&L, list + 4u));
}
PHYS_ENTRY(089A04AC)
{
    const uint32_t a0 = PA0;
    const int any = phys_r32(phys_r32(a0 + 4u) + 4u) != 0;
    g2_clear_indexed_pairs_of_triplets(a0);
    if (any) PF(12) = phys_float(0);
}

/* ---- 089A09FC RunSolverOptionalPassIfConfigured --------------------------- */
uint32_t g2_run_optional_pass(uint32_t s)
{
    if (phys_r32(phys_r32(s + 112u) + 12u)) {
        g2_frame_enter(16u); g3_island_pass(s); g2_frame_leave(16u);
    }
    return s;
}
PHYS_ENTRY(089A09FC) { PV0 = g2_run_optional_pass(PA0); }

/* ---- 089A0A38 ForwardSolverPhaseOperation: 089C35DC(a0..) ----------------- */
uint32_t g2_forward_solver_phase(uint32_t s)
{
    g2_frame_enter(16u); const uint32_t r = g6_partition_islands(s); g2_frame_leave(16u);
    return r;
}
PHYS_ENTRY(089A0A38) { PV0 = g2_forward_solver_phase(PA0); }

/* ---- 089A1F44 / 089A1F74 island cache passes: f(word(s+192), s+196) ------ */
uint32_t g2_island_cache_pass(uint32_t s)
{
    g2_frame_enter(16u); g6_hist_restore(phys_r32(s + 192u), s + 196u); g2_frame_leave(16u);
    return s;
}
uint32_t g2_island_cache_alt_pass(uint32_t s)
{
    g2_frame_enter(16u); g6_hist_capture(phys_r32(s + 192u), s + 196u); g2_frame_leave(16u);
    return s;
}
PHYS_ENTRY(089A1F44) { PV0 = g2_island_cache_pass(PA0); }
PHYS_ENTRY(089A1F74) { PV0 = g2_island_cache_alt_pass(PA0); }

/* ---- 089A0A54 GatherPackedMatrixComponentsByIndex -------------------------
 * a0 -> { quad *out, n }, a1 -> { quad *src }, a2 -> { u32 *idx, n }:
 * for each k: j = idx[k] >> 2; out[k] = (src[j].x, src[j].w, src[j+1].z,
 * src[j+2].y); finally out.n = idx.n. */
void g2_gather_packed_matrix(uint32_t a0, uint32_t a1, uint32_t a2)
{
    const uint32_t src = phys_r32(a1);
    uint32_t n = phys_r32(a2 + 4u);
    g2_win A0 = g2_open(a0, 8u);
    if (n) {
        const g2_win A2 = g2_open(a2, 8u);
        const g2_win IX = g2_open(g2_l32(&A2, a2), (n & 0xFFFFu) * 4u);
        g2_win O = g2_open(g2_l32(&A0, a0), (n & 0xFFFFu) * 16u);
        uint32_t k = 0;
        do {
            const uint32_t j = g2_l32(&IX, g2_l32(&A2, a2) + 4u * k) >> 2;
            const uint32_t s0 = src + (j << 4);
            const g2_win S = g2_open(s0, 40u);
            g2_sf(&O, g2_l32(&A0, a0) + 16u * k + 0u, g2_lf(&S, s0 + 0u));
            g2_sf(&O, g2_l32(&A0, a0) + 16u * k + 4u, g2_lf(&S, s0 + 12u));
            g2_sf(&O, g2_l32(&A0, a0) + 16u * k + 8u, g2_lf(&S, src + ((j + 1u) << 4) + 8u));
            g2_sf(&O, g2_l32(&A0, a0) + 16u * k + 12u, g2_lf(&S, src + ((j + 2u) << 4) + 4u));
            n = g2_l32(&A2, a2 + 4u);
            k++;
        } while (k != n);
        g2_flush(&O);
    }
    g2_s32(&A0, a0 + 4u, n);
    g2_flush(&A0);
}
PHYS_ENTRY(089A0A54) { g2_gather_packed_matrix(PA0, PA1, PA2); }

/* ---- 089A3E10 / 089A3E80 componentwise max / min of two triplets ---------
 * max: out.i = a.i < b.i ? b.i : a.i;  min: out.i = a.i <= b.i ? a.i : b.i.
 * (Ordered compares: a NaN in a picks b for max, a NaN anywhere picks b
 * for min, as the MIPS does.) Leaves f12/f13 like the original; callers
 * keep a3, t0, t1 across the call (untouched here). */
static void g2_minmax(uint32_t out, uint32_t a, uint32_t b, int is_max, float f[2])
{
    g2_wins W_ = { { g2_open(out, 12u), g2_open(a, 12u), g2_open(b, 12u) }, 3 };
    float x = 0, y = 0;
    for (uint32_t i = 0; i < 12u; i += 4u) {
        x = g2_mlf(&W_, a + i); y = g2_mlf(&W_, b + i);
        const float r = is_max ? (x < y ? y : x) : (x <= y ? x : y);
        g2_msf(&W_, out + i, r);
        y = r;
    }
    g2_mflush(&W_);
    if (f) { f[0] = y; f[1] = x; }
}
void g2_vec_max(uint32_t out, uint32_t a, uint32_t b) { g2_minmax(out, a, b, 1, NULL); }
void g2_vec_min(uint32_t out, uint32_t a, uint32_t b) { g2_minmax(out, a, b, 0, NULL); }
PHYS_ENTRY(089A3E10) { float f[2]; g2_minmax(PA0, PA1, PA2, 1, f); PF(12) = f[0]; PF(13) = f[1]; }
PHYS_ENTRY(089A3E80) { float f[2]; g2_minmax(PA0, PA1, PA2, 0, f); PF(12) = f[0]; PF(13) = f[1]; }

/* ---- 089A4254 MergeBoxEndpointRanges: out.max = max, out.min = min ------- */
void g2_merge_box(uint32_t out, uint32_t a, uint32_t b)
{
    g2_vec_min(out + 16u, a + 16u, b + 16u);
    g2_vec_max(out, a, b);
}
PHYS_ENTRY(089A4254)
{
    const uint32_t a0 = PA0, a1 = PA1, a2 = PA2;
    float f[2];
    g2_minmax(a0 + 16u, a1 + 16u, a2 + 16u, 0, NULL);
    g2_minmax(a0, a1, a2, 1, f);
    PF(12) = f[0]; PF(13) = f[1];
    PA0 = a0; PA1 = a1; PA2 = a2; PA3 = a2; PT0 = a1; PT1 = a0;
}

/* ---- 089A4338 BuildMarginExpandedSegmentBox -------------------------------
 * Box {max at +0, min at +16} of the segment p..q grown by f12. */
void g2_margin_segment_box(uint32_t out, uint32_t p, uint32_t q, float m)
{
    g2_wins W_ = { { g2_open(out, 28u), g2_open(p, 12u), g2_open(q, 12u) }, 3 };
    for (uint32_t i = 0; i < 12u; i += 4u) {
        const float a = g2_mlf(&W_, p + i), b = g2_mlf(&W_, q + i);
        if (a < b) {
            g2_msf(&W_, out + 16u + i, phys_fsub(a, m));
            g2_msf(&W_, out + i, phys_fadd(g2_mlf(&W_, q + i), m));
        } else {
            g2_msf(&W_, out + 16u + i, phys_fsub(b, m));
            g2_msf(&W_, out + i, phys_fadd(g2_mlf(&W_, p + i), m));
        }
    }
    g2_mflush(&W_);
}
PHYS_ENTRY(089A4338) { g2_margin_segment_box(PA0, PA1, PA2, PF(12)); }

/* ---- 089A4998 NormalizeVectorOrUsePositiveZAndReturnLength ----------------
 * d = x*x + y*y + z*z; if d <= 2^-126: out = (0, 0, 1), return d;
 * else r = 1/sqrt(d), out = in * r, return r * d. */
float g2_normalize(uint32_t out, uint32_t in)
{
    g2_wins W_ = { { g2_open(out, 12u), g2_open(in, 12u) }, 2 };
    const float x = g2_mlf(&W_, in), y = g2_mlf(&W_, in + 4u), z = g2_mlf(&W_, in + 8u);
    const float d = phys_fadd(phys_fadd(phys_fmul(x, x), phys_fmul(y, y)), phys_fmul(z, z));
    if (d <= phys_float(0x00800000u)) {
        g2_msf(&W_, out + 8u, phys_float(0x3F800000u));
        g2_ms32(&W_, out + 0u, 0); g2_ms32(&W_, out + 4u, 0);
        g2_mflush(&W_);
    return d;
    }
    const float r = phys_fdiv(phys_float(0x3F800000u), phys_fsqrt(d));
    const float len = phys_fmul(r, d);
    g2_msf(&W_, out, phys_fmul(x, r));
    g2_msf(&W_, out + 4u, phys_fmul(g2_mlf(&W_, in + 4u), r));
    g2_msf(&W_, out + 8u, phys_fmul(g2_mlf(&W_, in + 8u), r));
    g2_mflush(&W_);
    return len;
    g2_mflush(&W_);
}
PHYS_ENTRY(089A4998) { PF(0) = g2_normalize(PA0, PA1); }

/* ---- 089A4A1C ConstructPerpendicularVectorByAxisSelection -----------------
 * out = |in| (componentwise), then the smallest-magnitude axis i is zeroed
 * and the other two get (in[k], -in[j]) -- a vector perpendicular to in.
 * The axis order comes from the bit table 0x21312300. */
void g2_perpendicular(uint32_t out, uint32_t in)
{
    g2_wins W_ = { { g2_open(out, 12u), g2_open(in, 12u) }, 2 };
    const float ax = phys_fabs(g2_mlf(&W_, in)); g2_msf(&W_, out, ax);
    const float ay = phys_fabs(g2_mlf(&W_, in + 4u)); g2_msf(&W_, out + 4u, ay);
    const float az = phys_fabs(g2_mlf(&W_, in + 8u)); g2_msf(&W_, out + 8u, az);
    const uint32_t c = ((ax <= ay) ? 0u : 16u) | ((ax <= az) ? 0u : 8u) | ((ay <= az) ? 0u : 4u);
    const uint32_t i = (0x21312300u >> c) & 3u;
    const uint32_t j = (1u << i) & 3u;
    const uint32_t k = (1u << j) & 3u;
    g2_ms32(&W_, out + 4u * i, 0);
    g2_msf(&W_, out + 4u * j, g2_mlf(&W_, in + 4u * k));
    g2_msf(&W_, out + 4u * k, phys_fneg(g2_mlf(&W_, in + 4u * j)));
    g2_mflush(&W_);
}
PHYS_ENTRY(089A4A1C) { g2_perpendicular(PA0, PA1); }

/* ---- 089A4E1C TransformBoundsByTransposedTranslatedBasis ------------------
 * box {max +0, min +16} -> centre c and half extent e; m = 3 rows (+0, +16,
 * +32) and a translation (+48): e' = |rows| e, c' = (c - t) . rows;
 * out = {c' + e', c' - e'}. */
void g2_transform_bounds(uint32_t out, uint32_t box, uint32_t m)
{
    g2_wins W_ = { { g2_open(m, 60u), g2_open(box, 28u), g2_open(out, 28u) }, 3 };
    const float half = phys_float(0x3F000000u);
    const float hx = g2_mlf(&W_, box), lx = g2_mlf(&W_, box + 16u), hy = g2_mlf(&W_, box + 4u), ly = g2_mlf(&W_, box + 20u);
    const float hz = g2_mlf(&W_, box + 8u), lz = g2_mlf(&W_, box + 24u);
    const float ex = phys_fmul(phys_fsub(hx, lx), half), ey = phys_fmul(phys_fsub(hy, ly), half), ez = phys_fmul(phys_fsub(hz, lz), half);
    float cx = phys_fmul(phys_fadd(hx, lx), half), cy = phys_fmul(phys_fadd(hy, ly), half), cz = phys_fmul(phys_fadd(hz, lz), half);
    float r[12];
    static const uint32_t off[12] = { 0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56 };
    for (int i = 0; i < 12; i++) r[i] = g2_mlf(&W_, m + off[i]);
    float e0 = phys_fadd(phys_fadd(phys_fmul(ex, phys_fabs(r[0])), phys_fmul(ey, phys_fabs(r[1]))), phys_fmul(ez, phys_fabs(r[2])));
    float e1 = phys_fadd(phys_fadd(phys_fmul(ex, phys_fabs(r[3])), phys_fmul(ey, phys_fabs(r[4]))), phys_fmul(ez, phys_fabs(r[5])));
    float e2 = phys_fadd(phys_fadd(phys_fmul(ex, phys_fabs(r[6])), phys_fmul(ey, phys_fabs(r[7]))), phys_fmul(ez, phys_fabs(r[8])));
    cx = phys_fsub(cx, r[9]); cy = phys_fsub(cy, r[10]); cz = phys_fsub(cz, r[11]);
    const float c0 = phys_fadd(phys_fadd(phys_fmul(cx, r[0]), phys_fmul(cy, r[1])), phys_fmul(cz, r[2]));
    const float c1 = phys_fadd(phys_fadd(phys_fmul(cx, r[3]), phys_fmul(cy, r[4])), phys_fmul(cz, r[5]));
    const float c2 = phys_fadd(phys_fadd(phys_fmul(cx, r[6]), phys_fmul(cy, r[7])), phys_fmul(cz, r[8]));
    g2_msf(&W_, out + 16u, phys_fsub(c0, e0)); g2_msf(&W_, out + 20u, phys_fsub(c1, e1)); g2_msf(&W_, out + 24u, phys_fsub(c2, e2));
    g2_msf(&W_, out + 0u, phys_fadd(c0, e0)); g2_msf(&W_, out + 4u, phys_fadd(c1, e1)); g2_msf(&W_, out + 8u, phys_fadd(c2, e2));
    g2_mflush(&W_);
}
PHYS_ENTRY(089A4E1C) { g2_transform_bounds(PA0, PA1, PA2); }

/* ---- 089A6DA4 AddTwoThreeComponentBlocksInPlace: dst.{0..2,4..6} += src --
 * Callers keep a2-t9, v0, v1 across the call: no GPR is touched. */
void g2_add_two_triplets(uint32_t dst, uint32_t src)
{
    g2_wins W_ = { { g2_open(dst, 28u), g2_open(src, 28u) }, 2 };
    float s[6], d[6];
    static const uint32_t off[6] = { 0, 4, 8, 16, 20, 24 };
    for (int i = 0; i < 6; i++) s[i] = g2_mlf(&W_, src + off[i]);
    for (int i = 0; i < 6; i++) d[i] = g2_mlf(&W_, dst + off[i]);
    for (int i = 0; i < 6; i++) g2_msf(&W_, dst + off[i], phys_fadd(d[i], s[i]));
    g2_mflush(&W_);
}
PHYS_ENTRY(089A6DA4) { g2_add_two_triplets(PA0, PA1); }

/* ---- 089A6E08 AccumulateFourWeightedVectorPairs ---------------------------
 * o = out + 32k, a = m + 32k: for each of the 6 lanes l (0,4,8,16,20,24):
 * o[l] += a[l]*w0 + a[64+l]*w1 + a[128+l]*w2 + a[192+l]*w3, summed left to
 * right. Kept as the MIPS schedules it (loads and stores interleave, so an
 * aliased o/a/w behaves the same); f-names are the original's registers.
 * Leaves a0 = o, a1 = a, a3 = 32k. */
void g2_accum_four_weighted_pairs(uint32_t out, uint32_t m, uint32_t w, uint32_t k)
{
    g2_wins W_ = { { g2_open(m + (k << 5), 220u), g2_open(out + (k << 5), 28u), g2_open(w, 16u) }, 3 };
    const uint32_t a0 = out + (k << 5), a1 = m + (k << 5), a2 = w;
    float f0, f1, f2, f3, f4, f5, f12, f13, f14, f15, f16, f17, f18, f19;
    f12 = g2_mlf(&W_, a0 + 0u); f13 = g2_mlf(&W_, a1 + 0u); f14 = g2_mlf(&W_, a2 + 0u); f15 = g2_mlf(&W_, a0 + 4u);
    f13 = phys_fmul(f13, f14); f16 = g2_mlf(&W_, a1 + 64u); f17 = g2_mlf(&W_, a2 + 4u); f18 = g2_mlf(&W_, a1 + 4u);
    f16 = phys_fmul(f16, f17); f19 = g2_mlf(&W_, a0 + 8u); f12 = phys_fadd(f12, f13); f0 = g2_mlf(&W_, a1 + 128u);
    f18 = phys_fmul(f18, f14); f2 = g2_mlf(&W_, a2 + 8u); f0 = phys_fmul(f0, f2); f12 = phys_fadd(f12, f16);
    f13 = g2_mlf(&W_, a1 + 8u); f15 = phys_fadd(f15, f18); f1 = g2_mlf(&W_, a1 + 68u); f3 = g2_mlf(&W_, a1 + 72u);
    f13 = phys_fmul(f13, f14); f16 = g2_mlf(&W_, a1 + 192u); f12 = phys_fadd(f12, f0); f18 = g2_mlf(&W_, a2 + 12u);
    f1 = phys_fmul(f1, f17); f4 = g2_mlf(&W_, a1 + 132u); f16 = phys_fmul(f16, f18); f14 = g2_mlf(&W_, a1 + 136u);
    f4 = phys_fmul(f4, f2); f15 = phys_fadd(f15, f1); f12 = phys_fadd(f12, f16); f13 = phys_fadd(f19, f13);
    f15 = phys_fadd(f15, f4); f17 = phys_fmul(f3, f17); g2_msf(&W_, a0 + 0u, f12); f12 = g2_mlf(&W_, a1 + 196u);
    f18 = g2_mlf(&W_, a2 + 12u); f14 = phys_fmul(f14, f2); f13 = phys_fadd(f13, f17); f12 = phys_fmul(f12, f18);
    f16 = g2_mlf(&W_, a0 + 16u); f12 = phys_fadd(f15, f12); f13 = phys_fadd(f13, f14); g2_msf(&W_, a0 + 4u, f12);
    f12 = g2_mlf(&W_, a1 + 200u); f17 = g2_mlf(&W_, a2 + 12u); f12 = phys_fmul(f12, f17); f14 = g2_mlf(&W_, a0 + 20u);
    f12 = phys_fadd(f13, f12); g2_msf(&W_, a0 + 8u, f12); f12 = g2_mlf(&W_, a1 + 16u); f15 = g2_mlf(&W_, a2 + 0u);
    f18 = g2_mlf(&W_, a1 + 80u); f12 = phys_fmul(f12, f15); f17 = g2_mlf(&W_, a2 + 4u); f19 = g2_mlf(&W_, a1 + 20u);
    f13 = phys_fmul(f18, f17); f0 = g2_mlf(&W_, a0 + 24u); f19 = phys_fmul(f19, f15); f2 = g2_mlf(&W_, a1 + 144u);
    f12 = phys_fadd(f16, f12); f1 = g2_mlf(&W_, a2 + 8u); f2 = phys_fmul(f2, f1); f14 = phys_fadd(f14, f19);
    f12 = phys_fadd(f12, f13); f16 = g2_mlf(&W_, a1 + 24u); f18 = g2_mlf(&W_, a1 + 84u); f3 = g2_mlf(&W_, a1 + 88u);
    f19 = g2_mlf(&W_, a1 + 208u); f18 = phys_fmul(f18, f17); f13 = phys_fmul(f16, f15); f4 = g2_mlf(&W_, a2 + 12u);
    f12 = phys_fadd(f12, f2); f5 = g2_mlf(&W_, a1 + 148u); f14 = phys_fadd(f14, f18); f16 = phys_fmul(f19, f4);
    f15 = g2_mlf(&W_, a1 + 152u); f2 = phys_fmul(f5, f1); f13 = phys_fadd(f0, f13); f12 = phys_fadd(f12, f16);
    f14 = phys_fadd(f14, f2); f17 = phys_fmul(f3, f17); g2_msf(&W_, a0 + 16u, f12); f12 = g2_mlf(&W_, a1 + 212u);
    f18 = g2_mlf(&W_, a2 + 12u); f13 = phys_fadd(f13, f17); f12 = phys_fmul(f12, f18); f15 = phys_fmul(f15, f1);
    f12 = phys_fadd(f14, f12); f13 = phys_fadd(f13, f15); g2_msf(&W_, a0 + 20u, f12); f12 = g2_mlf(&W_, a1 + 216u);
    f16 = g2_mlf(&W_, a2 + 12u); f12 = phys_fmul(f12, f16); f12 = phys_fadd(f13, f12); g2_msf(&W_, a0 + 24u, f12);
    g2_mflush(&W_);
}
PHYS_ENTRY(089A6E08)
{
    const uint32_t k = PA3 << 5;
    g2_accum_four_weighted_pairs(PA0, PA1, PA2, PA3);
    PA0 += k; PA1 += k; PA3 = k;
}

/* ---- 089A742C GatherFourRowsOfPairedTriplets -------------------------------
 * out[4*c + r] = m[64*r + 32k + lane c] for lanes c = 0,4,8,16,20,24 and
 * rows r = 0..3 (a 6x4 transpose). Leaves a1..t1 as the original. */
void g2_gather_four_rows(uint32_t out, uint32_t m, uint32_t k)
{
    g2_wins W_ = { { g2_open(m + (k << 5), 220u), g2_open(out, 96u) }, 2 };
    static const uint32_t lane[6] = { 0, 4, 8, 16, 20, 24 };
    const uint32_t b = m + (k << 5);
    for (int c = 0; c < 6; c++)
        for (uint32_t r = 0; r < 4u; r++)
            g2_msf(&W_, out + 16u * (uint32_t)c + 4u * r, g2_mlf(&W_, b + 64u * r + lane[c]));
    g2_mflush(&W_);
}
PHYS_ENTRY(089A742C)
{
    const uint32_t m = PA1, k = PA2 << 5;
    g2_gather_four_rows(PA0, PA1, PA2);
    PA2 = k; PA3 = m + k; PT0 = m + 64u + k; PT1 = m + 128u + k; PA1 = m + 192u + k;
    PF(12) = phys_rf(PA1 + 24u);
}

/* ---- 089A79E8 AccumulateSixWeightedQuadVectors ----------------------------
 * acc += sum_j rows[j] * b[j] (b = 2 quads, lanes x,y,z of each; a 6x4
 * transposed matrix times a 6-vector), VFPU lane arithmetic; the sum is
 * built first and added to acc last (unlike 089A7C80). Leaves v2..v4. */
static void g2_setq(uint32_t vreg, const float q[4]) { int r[4]; psp_vfpu_regs(vreg, 4, r); for (int i = 0; i < 4; i++) psp_cpu.v[r[i]] = q[i]; }
static void g2_six_quads(uint32_t acc, uint32_t rows, uint32_t b, float *vs, float *va, float *vb1)
{
    g2_wins W_ = { { g2_open(rows & ~15u, 96u), g2_open(b & ~15u, 32u), g2_open(acc & ~15u, 16u) }, 3 };
    float b0[4], b1[4], s[4], p[4], row[4], a[4];
    for (int i = 0; i < 4; i++) { b0[i] = g2_mlf(&W_, (b & ~15u) + 4u * i); b1[i] = g2_mlf(&W_, ((b + 16u) & ~15u) + 4u * i); }
    for (int j = 0; j < 6; j++) {
        const float w = (j < 3 ? b0 : b1)[j % 3];
        for (int i = 0; i < 4; i++) row[i] = g2_mlf(&W_, ((rows + 16u * (uint32_t)j) & ~15u) + 4u * i);
        for (int i = 0; i < 4; i++) p[i] = phys_vmul(row[i], w);
        if (j == 0) memcpy(s, p, 16);
        else for (int i = 0; i < 4; i++) s[i] = phys_vadd(s[i], p[i]);
    }
    for (int i = 0; i < 4; i++) a[i] = g2_mlf(&W_, (acc & ~15u) + 4u * i);
    for (int i = 0; i < 4; i++) s[i] = phys_vadd(a[i], s[i]);
    for (int i = 0; i < 4; i++) g2_msf(&W_, (acc & ~15u) + 4u * i, s[i]);
    g2_mflush(&W_);
    if (vs) { memcpy(vs, s, 16); memcpy(va, a, 16); memcpy(vb1, b1, 16); }
}
void g2_accum_six_weighted_quads(uint32_t acc, uint32_t rows, uint32_t b) { g2_six_quads(acc, rows, b, NULL, NULL, NULL); }
PHYS_ENTRY(089A79E8)
{
    /* VFPU registers as the original leaves them: v2 = result, v3 = acc in,
     * v4 = b[1]; prefixes consumed. */
    float v2[4], v3[4], v4[4];
    g2_six_quads(PA0, PA1, PA2, v2, v3, v4);
    g2_setq(2, v2); g2_setq(3, v3); g2_setq(4, v4);
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u;
}

/* ---- 089A3D58 CheckAlignedTransformAgainstTwoTolerances -------------------
 * m == 0 -> 0. Tolerances t[2] from 08991B54(t) (or 1e-6 twice when it
 * fails); result 1 when m is 16-aligned and both checks 089918C4(m) and
 * 08991844(m) (f0) are <= their tolerance. */
uint32_t g2_check_aligned_transform(uint32_t m)
{
    if (!m) return 0;
    const uint32_t t = g2_frame_enter(32u);   /* tolerances at frame +0 */
    if (!g1_matrix_get_tolerance(t)) { phys_w32(t + 4u, 0x358637BDu); phys_w32(t, 0x358637BDu); }
    uint32_t ok = (m & 15u) ? 0u : 1u;
    float tol = phys_rf(t);
    if (tol < g1_matrix_normal_error(m)) ok = 0;
    tol = phys_rf(t + 4u);
    if (tol < g1_matrix_ortho_error(m)) ok = 0;
    g2_frame_leave(32u);
    return ok;
}
PHYS_ENTRY(089A3D58) { PV0 = g2_check_aligned_transform(PA0); }
