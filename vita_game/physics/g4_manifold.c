/* Fable PX, group G4: from a pair's contact polygon to its contact
 * manifold (STATUS_g4.md).
 *
 *  089B5AAC BuildAndPostprocessContactRecordBatch
 *  089B5784 BuildContactManifoldFromPairedSupportFeatures
 *  089B51E0 ClipAndReduceContactPolygonCandidates
 *  089B4D00 AppendDistinctContactPointAtBFourDZeroZero
 *  089B4E2C ComputeContactTriangleRemovalCostAtBFourETwoC
 *  089B4ED0 RemoveLeastCostPolygonVertexAtBFourEDZero
 *  089B5174 AppendBodyContactLinkIfCapacityAtBFiveOneSevenFour
 *
 * A pair record (288 bytes) holds both sides' features: side A at +0
 * (plane +0, flags +124/126), side B at +128 (plane +128, flags +252/254),
 * the axis at +256 and its plane offset at +268, the gap at +272. A manifold
 * (224 bytes) holds the normal at +0, up to 4 points of 40 bytes from +12
 * (position, depth, ...), the count at +172. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_contact.h"

void physics_reference_089B5AAC(void), physics_reference_089B5784(void), physics_reference_089B51E0(void);
void physics_reference_089B4D00(void), physics_reference_089B4E2C(void), physics_reference_089B4ED0(void);
void physics_reference_089B5174(void);

#define MF_COUNT 172u
#define MF_POINT 40u

/* ---- 089B4D00 (depth f12, tol f13, point, manifold) ----------------------
 * Appends point (depth) unless tol >= 0 and it is within tol (L1) of the
 * first or the last point. Returns 1 when appended. */
uint32_t g4mf_append(float depth, float tol, uint32_t pa, uint32_t ma){
    uint8_t *M = g4_map(ma, 176, 0x089B4D00u);
    const uint8_t *P = g4_map(pa, 12, 0x089B4D00u);
    const uint32_t n = phys_ld32(M, MF_COUNT);
    if (n && !(tol < 0.0f)) {
        const float px = phys_ldf(P, 0), py = phys_ldf(P, 4), pz = phys_ldf(P, 8);
        const float d0 = g4_add(g4_add(phys_fabs(g4_sub(phys_ldf(M, 12), px)), phys_fabs(g4_sub(phys_ldf(M, 16), py))),
                                phys_fabs(g4_sub(phys_ldf(M, 20), pz)));
        if (d0 <= tol) return 0;
        if (n >= 2) {
            const uint32_t l = 40u * (n - 1u);
            const uint8_t *L = g4_map(ma + l, 24, 0x089B4D00u);
            const float d1 = g4_add(g4_add(phys_fabs(g4_sub(phys_ldf(L, 12), px)), phys_fabs(g4_sub(phys_ldf(L, 16), py))),
                                    phys_fabs(g4_sub(phys_ldf(L, 20), pz)));
            if (d1 <= tol) return 0;
        }
    }
    const uint32_t e = ma + 40u * n;
    uint8_t *E = g4_map(e, 32, 0x089B4D00u);
    const uint32_t x = phys_ld32(P, 0), y = phys_ld32(P, 4), z = phys_ld32(P, 8);
    phys_st32(E, 12, x); phys_st32(E, 16, y); phys_st32(E, 20, z);
    phys_stf(E, 24, depth); phys_st32(E, 28, 0);
    g4_dirty(e + 12u, 20);
    phys_st32(M, MF_COUNT, phys_ld32(M, MF_COUNT) + 1u);
    g4_dirty(ma + MF_COUNT, 4);
    return 1;
}
PHYS_ENTRY(089B4D00){
    GUEST_PREEMPT_CHECK(0x089B4D00u);
    psp_cpu.r[2] = g4mf_append(psp_cpu.f[12], psp_cpu.f[13], PA0, PA1);
}

/* ---- 089B4E2C (prev, cur, next) -> f0 ----------------------------------
 * The cost of dropping cur from a polygon: |u x v|^2 / (|v|^4 + 1) with
 * u = cur - prev, v = next - prev (points of 12 bytes). */
float g4mf_cost(uint32_t pa, uint32_t ca, uint32_t na){
    const uint8_t *P = g4_map(pa, 12, 0x089B4E2Cu), *C = g4_map(ca, 12, 0x089B4E2Cu), *N = g4_map(na, 12, 0x089B4E2Cu);
    const float ux = g4_sub(phys_ldf(C, 0), phys_ldf(P, 0)), uy = g4_sub(phys_ldf(C, 4), phys_ldf(P, 4)),
                uz = g4_sub(phys_ldf(C, 8), phys_ldf(P, 8));
    const float vx = g4_sub(phys_ldf(N, 0), phys_ldf(P, 0)), vy = g4_sub(phys_ldf(N, 4), phys_ldf(P, 4)),
                vz = g4_sub(phys_ldf(N, 8), phys_ldf(P, 8));
    const float cx = g4_sub(g4_mul(uy, vz), g4_mul(uz, vy));
    const float cy = g4_sub(g4_mul(uz, vx), g4_mul(ux, vz));
    const float cz = g4_sub(g4_mul(ux, vy), g4_mul(uy, vx));
    const float v2 = g4_add(g4_add(g4_mul(vx, vx), g4_mul(vy, vy)), g4_mul(vz, vz));
    const float c2 = g4_add(g4_add(g4_mul(cx, cx), g4_mul(cy, cy)), g4_mul(cz, cz));
    return g4_div(c2, g4_add(g4_mul(v2, v2), 1.0f));
}
PHYS_ENTRY(089B4E2C){
    GUEST_PREEMPT_CHECK(0x089B4E2Cu);
    psp_cpu.f[0] = g4mf_cost(PA0, PA1, PA2);
}

/* ---- 089B4ED0 (points, costs, n) ------------------------------------------
 * Drops the cheapest remaining vertex (cost -1 = dropped) and recomputes the
 * costs of its two live neighbours. Returns 1, or 0 when none is left. */
uint32_t g4mf_drop(uint32_t pts, uint32_t costs, uint32_t n){
    float *C = (float *)g4_map(costs, n * 4u, 0x089B4ED0u);
    uint32_t best = n; float bc = G4_FLT_MAX;
    for (uint32_t i = 0; i < n; i++) {
        const float c = phys_ldf(C, 4u * i);
        if (c == -1.0f) continue;
        if (c < bc) { best = i; bc = c; }
    }
    if (best == n) return 0;
    phys_stf(C, 4u * best, -1.0f);
    uint32_t next1 = best, next2, prev1 = best, prev2;
    for (uint32_t k = 0; k < n; k++) { next1 = next1 + 1u < n ? next1 + 1u : 0u; if (!(phys_ldf(C, 4u * next1) == -1.0f)) break; }
    next2 = next1;
    for (uint32_t k = 0; k < n; k++) { next2 = next2 + 1u < n ? next2 + 1u : 0u; if (!(phys_ldf(C, 4u * next2) == -1.0f)) break; }
    for (uint32_t k = 0; k < n; k++) { prev1 = prev1 ? prev1 - 1u : n - 1u; if (!(phys_ldf(C, 4u * prev1) == -1.0f)) break; }
    prev2 = prev1;
    for (uint32_t k = 0; k < n; k++) { prev2 = prev2 ? prev2 - 1u : n - 1u; if (!(phys_ldf(C, 4u * prev2) == -1.0f)) break; }
    const float c1 = g4mf_cost(pts + 12u * prev2, pts + 12u * prev1, pts + 12u * next1);
    phys_stf(C, 4u * prev1, c1);
    const float c2 = g4mf_cost(pts + 12u * prev1, pts + 12u * next1, pts + 12u * next2);
    phys_stf(C, 4u * next1, c2);
    g4_dirty(costs, n * 4u);
    psp_cpu.f[0] = c2;
    return 1;
}
PHYS_ENTRY(089B4ED0){
    GUEST_PREEMPT_CHECK(0x089B4ED0u);
    psp_cpu.r[2] = g4mf_drop(PA0, PA1, PA2);
}

/* ---- 089B5174 (body, world, ref, manifold) --------------------------------
 * Links a contact to the body: a 20-byte entry from the world's pool
 * (+100 base, +104 used, +108 capacity): body, the 8-byte pair reference,
 * the manifold, the body's previous head (+44), which becomes the entry. */
void g4mf_link(uint32_t body, uint32_t world, uint32_t ref, uint32_t mf){
    const uint32_t used = phys_r32(world + 104u);
    if (!(used < phys_r32(world + 108u))) return;
    phys_w32(world + 104u, used + 1u);
    const uint32_t e = phys_r32(world + 100u) + 20u * used;
    phys_w32(e, body);
    const uint32_t r0 = phys_r32(ref), r1 = phys_r32(ref + 4u);
    phys_w32(e + 4u, r0); phys_w32(e + 8u, r1);
    phys_w32(e + 12u, mf);
    phys_w32(e + 16u, phys_r32(body + 44u));
    phys_w32(body + 44u, e);
}
PHYS_ENTRY(089B5174){
    GUEST_PREEMPT_CHECK(0x089B5174u);
    g4mf_link(PA0, PA1, PA2, PA3);
}

/* ---- 089B51E0 (threshold f12, radius f13, pair, polygon, n, manifold) ----
 * Depth of each polygon point between the two side planes (along the axis,
 * +256): (B . p - B.w)/(B . N) - (A . p - A.w)/(A . N) - threshold - radius.
 * One point: appended as it is. Else, when some point is inside (depth <= 0):
 * the polygon clipped to depth <= 0 (cut points at depth 0), reduced to at
 * most 4 points by dropping the vertices of least area (089B4ED0), appended
 * with a merge tolerance of 1% of the polygon's mean L1 extent. Returns 1
 * (one point: 089B4D00's result). Leaves f21, f23, f25 as the MIPS does. */
uint32_t g4_clip_polygon(float thr, float rad, uint32_t rec, uint32_t poly, uint32_t n, uint32_t mf){
    if (!n) return 1;
    const uint8_t *R = g4_map(rec, 268, 0x089B51E0u);
    const uint8_t *P = g4_map(poly, n * 16u, 0x089B51E0u);
    const float ax = phys_ldf(R, 0), ay = phys_ldf(R, 4), az = phys_ldf(R, 8), aw = phys_ldf(R, 12);
    const float bx = phys_ldf(R, 128), by = phys_ldf(R, 132), bz = phys_ldf(R, 136), bw = phys_ldf(R, 140);
    const float nx = phys_ldf(R, 256), ny = phys_ldf(R, 260), nz = phys_ldf(R, 264);
    if (n == 1) {
        const float px = phys_ldf(P, 0), py = phys_ldf(P, 4), pz = phys_ldf(P, 8);
        const float tb = g4_div(g4_sub(g4_add(g4_add(g4_mul(bx, px), g4_mul(by, py)), g4_mul(bz, pz)), bw),
                                g4_add(g4_add(g4_mul(bx, nx), g4_mul(by, ny)), g4_mul(bz, nz)));
        const float ta = g4_div(g4_sub(g4_add(g4_add(g4_mul(ax, px), g4_mul(ay, py)), g4_mul(az, pz)), aw),
                                g4_add(g4_add(g4_mul(ax, nx), g4_mul(ay, ny)), g4_mul(az, nz)));
        return g4mf_append(g4_sub(g4_sub(tb, ta), rad), 0.0f, poly, mf);
    }
    const float den_b = g4_add(g4_add(g4_mul(bx, nx), g4_mul(by, ny)), g4_mul(bz, nz));
    const float den_a = g4_add(g4_add(g4_mul(ax, nx), g4_mul(ay, ny)), g4_mul(az, nz));
    float d[16];                     /* the MIPS frame holds 16 */
    if (n > 15u) {   /* the MIPS frame overlaps itself here: nothing written yet, run the original */
        psp_cpu.f[12] = thr; psp_cpu.f[13] = rad; PA0 = rec; PA1 = poly; PA2 = n; PA3 = mf;
        const uint32_t ra = psp_cpu.r[31];
        physics_reference_089B51E0();
        psp_cpu.r[31] = ra;
        return psp_cpu.r[2];
    }
    uint32_t min_i = 0;
    float spread = 0.0f, f21 = psp_cpu.f[21], f23 = psp_cpu.f[23], f25 = psp_cpu.f[25];
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = P + 16u * i;
        const float px = phys_ldf(p, 0), py = phys_ldf(p, 4), pz = phys_ldf(p, 8);
        f21 = g4_mul(ay, py); f23 = g4_mul(bz, pz); f25 = g4_mul(az, pz);
        const float sb = g4_add(g4_add(g4_mul(bx, px), g4_mul(by, py)), f23);
        const float sa = g4_add(g4_add(g4_mul(ax, px), f21), f25);
        d[i] = g4_sub(g4_sub(g4_sub(g4_div(g4_sub(sb, bw), den_b), g4_div(g4_sub(sa, aw), den_a)), thr), rad);
        if (d[i] < d[min_i]) min_i = i;
        if (i) spread = g4_add(g4_add(g4_add(phys_fabs(g4_sub(phys_ldf(P, 0), px)), phys_fabs(g4_sub(phys_ldf(P, 4), py))),
                                      phys_fabs(g4_sub(phys_ldf(P, 8), pz))), spread);
    }
    psp_cpu.f[21] = f21; psp_cpu.f[23] = f23; psp_cpu.f[25] = f25;
    if (!(d[min_i] <= 0.0f)) return 1;
    float k = psp_cvt_s_w(n - 1u);
    if ((int32_t)(n - 1u) < 0) k = g4_add(k, phys_float(0x4F800000u));
    k = g4_div(phys_float(0x3C23D70Au), k);               /* 0.01 / (n - 1) */
    spread = g4_mul(spread, k);
    /* clip: the points (12 bytes) at +224, their depths at +128, costs at +64 */
    g4_frame f = g4_frame_open(512, 0x089B51E0u);
    uint32_t m = 0, best_out = 16, prev = n - 1u;
    for (uint32_t i = 0; i < n; i++) {
        const float di = d[i], dp = d[prev];
        const uint8_t *c = P + 16u * i, *q = P + 16u * prev;
        int cut = 0;
        if (di <= 0.0f) cut = !(dp <= 0.0f);
        else cut = dp <= 0.0f;
        if (cut) {
            const float t = g4_div(dp, g4_sub(dp, di));
            for (uint32_t k3 = 0; k3 < 12u; k3 += 4u)
                g4_fs(&f, 224u + 12u * m + k3, g4_add(phys_ldf(q, k3), g4_mul(t, g4_sub(phys_ldf(c, k3), phys_ldf(q, k3)))));
            g4_fs(&f, 128u + 4u * m, 0.0f);
            m++;
        }
        if (di <= 0.0f) {
            for (uint32_t k3 = 0; k3 < 12u; k3 += 4u) g4_ws(&f, 224u + 12u * m + k3, phys_ld32(c, k3));
            g4_fs(&f, 128u + 4u * m, di);
            if (min_i == i) best_out = m;
            m++;
        }
        prev = i;
    }
    if (m < 5u) {
        for (uint32_t j = 0; j < m; j++) g4mf_append(g4_add(g4_fl(&f, 128u + 4u * j), thr), spread, f.addr + 224u + 12u * j, mf);
    } else {
        uint32_t a = m - 2u, b = m - 1u;
        for (uint32_t j = 0; j < m; j++) {
            const float c = b == best_out ? G4_FLT_MAX : g4mf_cost(f.addr + 224u + 12u * a, f.addr + 224u + 12u * b, f.addr + 224u + 12u * j);
            g4_fs(&f, 64u + 4u * b, c);
            a = b; b = j;
        }
        for (uint32_t s = 4; s < m; s++) g4mf_drop(f.addr + 224u, f.addr + 64u, m);
        psp_cpu.f[0] = -1.0f;        /* the MIPS compares the costs with f0 = -1 */
        for (uint32_t j = 0; j < m; j++)
            if (!(g4_fl(&f, 64u + 4u * j) == -1.0f))
                g4mf_append(g4_add(g4_fl(&f, 128u + 4u * j), thr), spread, f.addr + 224u + 12u * j, mf);
    }
    g4_frame_close(&f);
    return 1;
}
PHYS_ENTRY(089B51E0){
    GUEST_PREEMPT_CHECK(0x089B51E0u);
    psp_cpu.r[2] = g4_clip_polygon(psp_cpu.f[12], psp_cpu.f[13], PA0, PA1, PA2, PA3);
}

/* ---- 089B5784 (threshold f12, pair, manifold) ---------------------------
 * The pair's contact polygon (089B0C3C, planes into the pair record), then,
 * when the gap is within the threshold, the manifold: normal, both features'
 * ids (+180/+188), the smaller friction/restitution (+196/+200), the feature
 * kinds (+204/+205), the points (089B51E0) with each point's material words;
 * a one-sided surface flag (+124/+252 bit 0x40) can replace the normal by a
 * side's own. Returns 1 when the manifold has points. */
#define PR_POLY_A 80u
#define PR_NA 84u
#define PR_POLY_B 208u
#define PR_NB 212u
#define PR_RAD_A 120u
#define PR_RAD_B 248u
#define PR_AXIS 256u
#define PR_OFFSET 268u
#define PR_GAP 272u
uint32_t g4_build_manifold(float thr, uint32_t rec, uint32_t mf){
    g4_saved keep; g4_save(&keep);
    const uint8_t *R = g4_map(rec, 288, 0x089B5784u);
    const float ra = phys_ldf(R, PR_RAD_A), rb = phys_ldf(R, PR_RAD_B);
    const float rad = g4_add(ra, rb);
    const uint32_t na = phys_ld16(R, PR_NA), nb = phys_ld16(R, PR_NB);
    g4_frame f = g4_frame_open(288, 0x089B5784u);   /* +16 polygon, +272/+276 feature kinds, +280 gap */
    g4_fs(&f, 280, g4_add(phys_ldf(R, PR_GAP), rad));
    g4_ws(&f, 272, na == 1u ? 0u : na == 2u ? 1u : 2u);
    g4_ws(&f, 276, nb == 1u ? 0u : nb == 2u ? 1u : 2u);
    const uint32_t cnt = g4_contact_polygon(g4_sub(rb, ra), phys_ldf(R, PR_OFFSET), phys_ld32(R, PR_POLY_A), na,
                                            phys_ld32(R, PR_POLY_B), nb, rec + PR_AXIS, f.addr + 280u, f.addr + 272u,
                                            f.addr + 276u, rec, f.addr + 16u);
    uint32_t ret = 0;
    if (!(thr < g4_sub(g4_fl(&f, 280), rad)) && cnt) {
        uint8_t *M = g4_map(mf, 224, 0x089B5784u);
        g4_copy_words(M, 0, R, PR_AXIS, 3);
        g4_copy_words(M, 180, R, 88, 2);
        g4_copy_words(M, 188, R, 216, 2);
        phys_stf(M, 196, phys_ldf(R, 112) <= phys_ldf(R, 240) ? phys_ldf(R, 112) : phys_ldf(R, 240));
        phys_stf(M, 200, phys_ldf(R, 116) <= phys_ldf(R, 244) ? phys_ldf(R, 116) : phys_ldf(R, 244));
        phys_st8(M, 204, (uint8_t)g4_wl(&f, 272)); phys_st8(M, 205, (uint8_t)g4_wl(&f, 276));
        phys_st16(M, 206, 0); phys_st32(M, MF_COUNT, 0);
        g4_dirty(mf, 224);
        g4_clip_polygon(thr, rad, rec, f.addr + 16u, cnt, mf);
        const uint32_t pts = phys_ld32(M, MF_COUNT);
        if (pts) {
            for (uint32_t i = 0; i < pts; i++) {
                const uint32_t e = 40u * i;
                phys_st32(M, e + 44u, phys_ld32(R, 108u));
                phys_stf(M, e + 40u, 0.0f);
                phys_st32(M, e + 48u, phys_ld32(R, 236u));
                phys_stf(M, e + 36u, 0.0f);
                phys_stf(M, e + 32u, 0.0f);
            }
            const uint32_t ka = g4_wl(&f, 272), kb = g4_wl(&f, 276);
            const uint16_t fa = phys_ld16(R, 124), fb = phys_ld16(R, 252);
            if ((fa & 0x40u) && phys_ld16(R, 126) != 0xEu) {
                const uint16_t sa = phys_ld16(R, 126);
                if ((phys_ld16(R, 86) & (uint16_t)~sa) || (ka == 2u && (sa & 1u))) {
                    phys_stf(M, 0, phys_fneg(phys_ldf(R, 96u)));
                    phys_stf(M, 4, phys_fneg(phys_ldf(R, 100u)));
                    phys_stf(M, 8, phys_fneg(phys_ldf(R, 104u)));
                }
            } else if ((fb & 0x40u) && phys_ld16(R, 254) != 0xEu) {
                const uint16_t sb = phys_ld16(R, 254);
                if ((phys_ld16(R, 214) & (uint16_t)~sb) || (kb == 2u && (sb & 1u))) {
                    phys_st32(M, 0, phys_ld32(R, 224u)); phys_st32(M, 4, phys_ld32(R, 228u)); phys_st32(M, 8, phys_ld32(R, 232u));
                }
            }
            ret = 1;
            g4_dirty(mf, 224);
        }
    }
    g4_frame_close(&f);
    g4_restore(&keep, 0xFu, 0x5u);   /* s0-s3, f20 f22 */
    return ret;
}
PHYS_ENTRY(089B5784){
    GUEST_PREEMPT_CHECK(0x089B5784u);
    psp_cpu.r[2] = g4_build_manifold(psp_cpu.f[12], PA0, PA1);
}

/* ---- 089B5AAC (world, pairs, n, out, cap) ----------------------------------
 * The manifolds of n pair records (288 bytes) into out + 224 ... (at most
 * cap - 1), then merged into out (089B62CC, when the global 08CF9068 is set)
 * or the last moved to out; bodies flagged 0x40 get a link to each manifold
 * (089B5174). A body flagged 0x20 (on either side) only gets a link.
 * Returns the number of manifolds. */
uint32_t g4_build_batch(uint32_t world, uint32_t pairs, uint32_t n, uint32_t out, uint32_t cap){
    if (!n) return 0;
    const uint32_t fa = phys_ld16(g4_map(pairs + 92u, 2, 0x089B5AACu), 0) != 0xFFFFu ? phys_r32(phys_r32(pairs + 88u) + 8u) : 0u;
    const uint32_t fb = phys_ld16(g4_map(pairs + 220u, 2, 0x089B5AACu), 0) != 0xFFFFu ? phys_r32(phys_r32(pairs + 216u) + 8u) : 0u;
    if ((fa & 0x20u) || (fb & 0x20u)) {
        if (fa & 0x40u) g4mf_link(phys_r32(pairs + 88u), world, pairs + 216u, 0);
        if (fb & 0x40u) g4mf_link(phys_r32(pairs + 216u), world, pairs + 88u, 0);
        return 0;
    }
    uint32_t count = 0, slot = out + 224u;
    for (uint32_t i = 0; i < n && count < cap - 1u; i++)
        if (g4_build_manifold(phys_rf(world + 112u), pairs + 288u * i, slot)) { count++; slot += 224u; }
    uint32_t r = 0;
    if (count) {
        if (phys_r32(0x08CF9068u)) {
            r = g4_manifold_merge(phys_rf(world + 116u), out + 224u, count, phys_r32(world + 124u), out, cap);
        } else {
            uint8_t *O = g4_map(out, 224u * (count + 1u), 0x089B5AACu);
            const uint32_t keep = phys_ld32(O, 176);
            memmove(O, O + 224u * count, 224);
            phys_st32(O, 176, keep);
            g4_dirty(out, 224);
            r = count;
        }
    }
    if (((fa | fb) & 0x40u) && r) {
        for (uint32_t k = 0; k < r; k++) {
            if (fa & 0x40u) g4mf_link(phys_r32(pairs + 88u), world, pairs + 216u, out + 224u * k);
            if (fb & 0x40u) g4mf_link(phys_r32(pairs + 216u), world, pairs + 88u, out + 224u * k);
        }
    }
    return r;
}
PHYS_ENTRY(089B5AAC){
    GUEST_PREEMPT_CHECK(0x089B5AACu);
    psp_cpu.r[2] = g4_build_batch(PA0, PA1, PA2, PA3, PT0);
}
