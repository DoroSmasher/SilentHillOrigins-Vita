/* Fable PX, group G4: merging the manifolds of one body pair's records
 * (STATUS_g4.md).
 *
 *  089B5D40 TestContactPlaneProximityAtBFiveDFourZero
 *  089B5E00 SuppressRedundantContactManifoldsAtBFiveEZeroZero
 *  089B62CC MergeAndReduceContactManifoldsAtBSixTwoCC
 *
 * Manifolds are 224 bytes: normal +0, points (40 bytes) from +12 with the
 * depth at +24 of the first, material words +44/+48 of the first point,
 * count +172, feature references +180/+184 (body, part index or FFFF),
 * feature kinds +204/+205 (0 vertex, 1 edge, 2 face), next-in-bucket +220. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_contact.h"

void physics_reference_089B5D40(void), physics_reference_089B5E00(void), physics_reference_089B62CC(void);

#define MF_COUNT 172u
#define MF_NEXT 220u

/* ---- 089B5D40 (tol f12, a, b) ----------------------------------------
 * 1 when b is empty or b's first point lies within tol/10 + max|depth|/2 of
 * a's plane (normal a+0 through a's first point). Leaves f0 = 0.1. */
uint32_t g4mg_near(float tol, uint32_t a, uint32_t b){
    const uint8_t *A = g4_map(a, 28, 0x089B5D40u), *B = g4_map(b, 176, 0x089B5D40u);
    if (!phys_ld32(B, MF_COUNT)) return 1;
    const float dx = g4_sub(phys_ldf(A, 12), phys_ldf(B, 12)), dy = g4_sub(phys_ldf(A, 16), phys_ldf(B, 16)),
                dz = g4_sub(phys_ldf(A, 20), phys_ldf(B, 20));
    float depth = phys_fabs(phys_ldf(A, 24));
    const float db = phys_fabs(phys_ldf(B, 24));
    if (depth < db) depth = db;
    const float tenth = phys_float(0x3DCCCCCDu);
    const float dist = phys_fabs(g4_add(g4_add(g4_mul(phys_ldf(A, 0), dx), g4_mul(phys_ldf(A, 4), dy)), g4_mul(phys_ldf(A, 8), dz)));
    const float lim = g4_add(g4_mul(tol, tenth), g4_mul(depth, 0.5f));
    psp_cpu.f[0] = tenth;
    return dist < lim;
}
PHYS_ENTRY(089B5D40){
    GUEST_PREEMPT_CHECK(0x089B5D40u);
    psp_cpu.r[2] = g4mg_near(psp_cpu.f[12], PA0, PA1);
}

/* The feature flag 4 ("may merge across parts") of a manifold's first
 * feature: its body's shape (+92 -> +64), or the part's (FFFF = whole). */
static uint32_t g4mg_flag4(uint32_t m){
    const uint32_t part = phys_ld16(g4_map(m + 184u, 2, 0x089B5E00u), 0), body = phys_r32(m + 180u);
    const uint32_t shape = part == 0xFFFFu ? body : phys_r32(phys_r32(body + 16u) + part * 12u);
    return phys_r32(phys_r32(shape + 92u) + 64u) & 4u;
}

/* One suppression pass over the bucket lists: within a list, a face
 * manifold (kind byte == 2) removes a vertex/edge one (< 2) of the same
 * materials (+48, and +44 or flag 4) that is shallower... (089B5D40 decides). */
static void g4mg_pass(float tol, uint32_t *heads, uint32_t nb, uint32_t kind){
    for (uint32_t b = 0; b < nb; b++) {
        uint32_t x = heads[b];
        while (x) {
            uint32_t y = phys_r32(x + MF_NEXT);
            int x_gone = 0;
            while (y) {
                uint32_t same44 = phys_r32(x + 44u) == phys_r32(y + 44u);
                const uint32_t same48 = phys_r32(x + 48u) == phys_r32(y + 48u);
                const int32_t kx = phys_ld8(g4_map(x + kind, 1, 0x089B5E00u), 0), ky = phys_ld8(g4_map(y + kind, 1, 0x089B5E00u), 0);
                if (g4mg_flag4(x)) same44 = 1;
                if (kx == 2 && ky < 2) {
                    if (same44 && same48 && phys_rf(x + 24u) < phys_rf(y + 24u) && g4mg_near(tol, x, y)) phys_w32(y + MF_COUNT, 0);
                } else if (ky == 2 && kx < 2 && same44 && same48 && !(phys_rf(x + 24u) <= phys_rf(y + 24u))) {
                    if (g4mg_near(tol, y, x)) { phys_w32(x + MF_COUNT, 0); x_gone = 1; break; }
                }
                y = phys_r32(y + MF_NEXT);
            }
            (void)x_gone;
            x = phys_r32(x + MF_NEXT);
        }
    }
}

/* ---- 089B5E00 (tol f12, list, n) -----------------------------------------
 * Drops redundant manifolds (count = 0) of a list of n (224 bytes each):
 * one bucket list (n < 5) or 16 buckets keyed by +44, pass on the B-side
 * kind (+205); then the list cleaned (one bucket) or rebuilt keyed by +48,
 * pass on the A-side kind (+204). Leaves s0, s1, s2, f20 as the MIPS does
 * (its caller saves them). */
uint32_t g4mg_suppress(float tol, uint32_t list, uint32_t n){
    uint32_t heads[16] = { 0 }, nb;
    if (n < 5u) {
        nb = 1; uint32_t live = 0;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t m = list + 224u * i;
            if (phys_r32(m + MF_COUNT)) { phys_w32(m + MF_NEXT, heads[0]); heads[0] = m; live++; }
        }
        if (live < 2u) goto out;
    } else {
        nb = 16;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t m = list + 224u * i;
            if (phys_r32(m + MF_COUNT)) { const uint32_t k = phys_r32(m + 44u) & 15u; phys_w32(m + MF_NEXT, heads[k]); heads[k] = m; }
        }
    }
    g4mg_pass(tol, heads, nb, 205u);
    if (nb == 1u) {
        /* unlink the dropped ones */
        uint32_t link = 0, x = heads[0];   /* link 0 = the head */
        while (x) {
            if (!phys_r32(x + MF_COUNT)) {
                x = phys_r32(x + MF_NEXT);
                if (link) phys_w32(link, x); else heads[0] = x;
            } else { link = x + MF_NEXT; x = phys_r32(link); }
        }
    } else {
        memset(heads, 0, sizeof heads);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t m = list + 224u * i;
            if (phys_r32(m + MF_COUNT)) { const uint32_t k = phys_r32(m + 48u) & 15u; phys_w32(m + MF_NEXT, heads[k]); heads[k] = m; }
        }
    }
    g4mg_pass(tol, heads, nb, 204u);
out:
    return nb;
}
PHYS_ENTRY(089B5E00){
    GUEST_PREEMPT_CHECK(0x089B5E00u);
    const float tol = psp_cpu.f[12]; const uint32_t list = PA0, n = PA1;
    const uint32_t nb = g4mg_suppress(tol, list, n);
    /* s0-s2, f20 as the MIPS leaves them (its caller saves them) */
    psp_cpu.r[16] = n < 5u ? list : list + 224u * n; psp_cpu.r[17] = n; psp_cpu.r[18] = nb; psp_cpu.f[20] = tol;
}

/* ---- 089B62CC (tol f12, list, n, suppress, out, cap) ---------------------
 * Merges a body pair's n manifolds into at most cap in out: optionally drops
 * redundant ones (089B5E00); groups the rest by normal (dot > 0.99) and
 * plane (|offset| < tol/100 along either normal); a group of one is copied;
 * a group of up to 4 points is the union of its points (closer than
 * tol/1000 in L1 dropped), with the count-weighted mean normal (089A4998,
 * g2); a bigger one keeps 4 points: the extremes along the direction from
 * the deepest point to the mean point and along its cross product with the
 * normal, the first from the manifold holding the farthest one. Feature
 * kinds (+204/+205) carry 2 bits per point. Returns the manifold count. */
#define MG_PT 12u
static void g4mg_copy_manifold(uint32_t dst, uint32_t src){
    uint8_t *D = g4_map(dst, 224, 0x089B62CCu); const uint8_t *S = g4_map(src, 224, 0x089B62CCu);
    const uint32_t keep = phys_ld32(D, 176);
    for (uint32_t k = 0; k < 224u; k += 4u) phys_st32(D, k, phys_ld32(S, k));
    phys_st32(D, 176, keep);
    g4_dirty(dst, 224);
}
/* the kinds of a copied manifold: (k | k << 2), count - 1 times */
static void g4mg_spread_kinds(uint32_t m){
    uint8_t *M = g4_map(m, 208, 0x089B62CCu);
    const uint32_t c = phys_ld32(M, MF_COUNT);
    uint8_t a = phys_ld8(M, 204), b = phys_ld8(M, 205);
    if (!(1u < c)) return;
    for (uint32_t k = 1; k < c; k++) { a = (uint8_t)(a | a << 2); b = (uint8_t)(b | b << 2); }
    phys_st8(M, 204, a); phys_st8(M, 205, b);
    g4_dirty(m + 204u, 2);
}
/* appends point i of manifold src (with src's kinds) to dst unless one of
 * dst's points is within tol (L1) */
static void g4mg_add_point(uint32_t dst, uint32_t src, uint32_t i, float tol){
    uint8_t *D = g4_map(dst, 224, 0x089B62CCu);
    const uint8_t *S = g4_map(src, 224, 0x089B62CCu);
    const uint32_t ka = phys_ld8(S, 204), kb = phys_ld8(S, 205);
    const uint8_t *p = S + MG_PT + 40u * i;
    const uint32_t c = phys_ld32(D, MF_COUNT);
    const float px = phys_ldf(p, 0), py = phys_ldf(p, 4), pz = phys_ldf(p, 8);
    for (uint32_t k = 0; k < c; k++) {
        const uint8_t *q = D + MG_PT + 40u * k;
        const float dz = phys_fabs(g4_sub(pz, phys_ldf(q, 8)));
        const float dx = phys_fabs(g4_sub(px, phys_ldf(q, 0)));
        const float dy = phys_fabs(g4_sub(py, phys_ldf(q, 4)));
        if (g4_add(g4_add(dx, dy), dz) < tol) return;
    }
    g4_copy_words(D, MG_PT + 40u * c, p, 0, 10);
    const uint32_t sh = (c + c) & 31u;
    phys_st8(D, 204, (uint8_t)(phys_ld8(D, 204) | ka << sh));
    phys_st8(D, 205, (uint8_t)(phys_ld8(D, 205) | kb << sh));
    phys_st32(D, MF_COUNT, phys_ld32(D, MF_COUNT) + 1u);
    g4_dirty(dst, 224);
}
static float g4mg_u2f(uint32_t n){
    float f = psp_cvt_s_w(n);
    if ((int32_t)n < 0) f = g4_add(f, phys_float(0x4F800000u));
    return f;
}
uint32_t g4_manifold_merge(float tol, uint32_t list, uint32_t n, uint32_t mode, uint32_t out, uint32_t cap){
    g4_saved keep; g4_save(&keep);
    uint32_t ret = 0, groups = 0;
    if (!n || !cap) goto done;
    if (n == 1u) {
        if (!phys_r32(list + MF_COUNT)) goto done;
        g4mg_copy_manifold(out, list); g4mg_spread_kinds(out);
        ret = 1; goto done;
    }
    uint32_t sup_nb = 0;
    if (mode) sup_nb = g4mg_suppress(tol, list, n);
    {
        uint32_t total = 0, last = 0;
        for (uint32_t i = 0; i < n; i++) { const uint32_t c = phys_r32(list + 224u * i + MF_COUNT); if (c) { total += c; last = i; } }
        if (!total) goto done;
        if (total == phys_r32(list + 224u * last + MF_COUNT)) {
            g4mg_copy_manifold(out, list + 224u * last); g4mg_spread_kinds(out);
            ret = 1; goto done;
        }
    }
    /* group by plane: out[g] + 216 = the group's first manifold, chained by +220 */
    {
        const float ptol = g4_mul(tol, phys_float(0x3C23D70Au)), cosmin = phys_float(0x3F7D70A4u);   /* 0.01, 0.99 */
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t m = list + 224u * i;
            if (!phys_r32(m + MF_COUNT)) continue;
            const uint8_t *M = g4_map(m, 224, 0x089B62CCu);
            const float nx = phys_ldf(M, 0), ny = phys_ldf(M, 4), nz = phys_ldf(M, 8);
            uint32_t g = 0;
            for (; g < groups; g++) {
                const uint32_t r = list + 224u * phys_r32(out + 224u * g + 216u);
                const uint8_t *R = g4_map(r, 224, 0x089B62CCu);
                const float rx = phys_ldf(R, 0), ry = phys_ldf(R, 4), rz = phys_ldf(R, 8);
                if (g4_add(g4_add(g4_mul(nx, rx), g4_mul(ny, ry)), g4_mul(nz, rz)) <= cosmin) continue;
                const float dx = g4_sub(phys_ldf(M, 12), phys_ldf(R, 12)), dy = g4_sub(phys_ldf(M, 16), phys_ldf(R, 16)),
                            dz = g4_sub(phys_ldf(M, 20), phys_ldf(R, 20));
                const int near_i = phys_fabs(g4_add(g4_add(g4_mul(nx, dx), g4_mul(ny, dy)), g4_mul(nz, dz))) < ptol;
                const int near_r = phys_fabs(g4_add(g4_add(g4_mul(rx, dx), g4_mul(ry, dy)), g4_mul(rz, dz))) < ptol;
                if (near_i | near_r) { phys_w32(m + MF_NEXT, phys_r32(r + MF_NEXT)); phys_w32(r + MF_NEXT, m); break; }
            }
            if (g == groups && g < cap) { phys_w32(out + 224u * g + 216u, i); phys_w32(m + MF_NEXT, 0); groups++; }
        }
    }
    ret = groups;
    if (!groups) goto done;
    {
        const float mtol = g4_mul(tol, phys_float(0x3A83126Fu));   /* 0.001 */
        /* state the MIPS keeps in registers across groups: the extreme picks
         * (s6/s4, 64(sp)/s3, fp/s2, s7/s1) and the deepest point (60(sp),
         * f30, f28; a big group leaves its side direction there) */
        uint32_t mx_m = 0, mx_i = n, mn_m = 0, mn_i = out, ex_m = 0, ex_i = mode ? sup_nb : keep.r[2], en_m = 0, en_i = mode ? n : keep.r[1];   /* s2/s1: as 089B5E00 left them */
        float deep_x = 0.0f, deep_y = psp_cpu.f[30], deep_z = psp_cpu.f[28];
        g4_frame f = g4_frame_open(16, 0x089B62CCu);   /* the weighted normal */
        for (uint32_t g = 0; g < groups; g++) {
            const uint32_t slot = out + 224u * g;
            const uint32_t rep = list + 224u * phys_r32(slot + 216u);
            if (!phys_r32(rep + MF_NEXT)) { g4mg_copy_manifold(slot, rep); g4mg_spread_kinds(slot); continue; }
            uint32_t s5 = 0;
            for (uint32_t m = rep; m; m = phys_r32(m + MF_NEXT)) s5 += phys_r32(m + MF_COUNT);
            float sx = 0.0f, sy = 0.0f, sz = 0.0f, dmin = G4_FLT_MAX;
            g4_fs(&f, 0, 0.0f); g4_fs(&f, 4, 0.0f); g4_fs(&f, 8, 0.0f);
            for (uint32_t m = rep; m; ) {
                const uint8_t *M = g4_map(m, 224, 0x089B62CCu);
                const uint32_t c = phys_ld32(M, MF_COUNT);
                for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, k, g4_add(g4_fl(&f, k), g4_mul(phys_ldf(M, k), g4mg_u2f(c))));
                const uint32_t next = phys_r32(m + MF_NEXT);
                for (uint32_t k = 0; k < c; k++) {
                    const uint8_t *p = M + MG_PT + 40u * k;
                    const float px = phys_ldf(p, 0), py = phys_ldf(p, 4), pz = phys_ldf(p, 8), d = phys_ldf(p, 12);
                    sx = g4_add(sx, px); sy = g4_add(sy, py);
                    if (d < dmin) { dmin = d; deep_x = px; deep_y = py; deep_z = pz; }
                    sz = g4_add(sz, pz);
                }
                m = next;
            }
            g2_normalize(f.addr, f.addr);
            sx = g4_mul(sx, g4_div(1.0f, g4mg_u2f(s5)));
            sy = g4_mul(sy, g4_div(1.0f, g4mg_u2f(s5)));
            sz = g4_mul(sz, g4_div(1.0f, g4mg_u2f(s5)));
            if (s5 < 5u) {
                g4mg_copy_manifold(slot, rep);
                for (uint32_t m = phys_r32(rep + MF_NEXT); m; m = phys_r32(m + MF_NEXT)) {
                    const uint32_t c = phys_r32(m + MF_COUNT);
                    for (uint32_t k = 0; k < c; k++) g4mg_add_point(slot, m, k, mtol);
                }
                g4_copy_words(g4_map(slot, 12, 0x089B62CCu), 0, f.p, 0, 3);
                g4_dirty(slot, 12);
                continue;
            }
            float dx = g4_sub(sx, deep_x);
            const float dy = g4_sub(sy, deep_y), dz = g4_sub(sz, deep_z);
            if (g4_add(g4_add(phys_fabs(dx), phys_fabs(dy)), phys_fabs(dz)) < phys_float(0x00800000u)) dx = 1.0f;
            const float ax = g4_fl(&f, 0), ay = g4_fl(&f, 4), az = g4_fl(&f, 8);
            const float ex = g4_sub(g4_mul(ay, dz), g4_mul(az, dy));
            const float ey = g4_sub(g4_mul(az, dx), g4_mul(ax, dz));
            const float ez = g4_sub(g4_mul(ax, dy), g4_mul(ay, dx));
            deep_x = ex; deep_y = ey; deep_z = ez;
            float dmax = phys_float(0xFF7FFFFFu), dlo = G4_FLT_MAX, emax = phys_float(0xFF7FFFFFu), elo = G4_FLT_MAX;
            for (uint32_t m = rep; m; m = phys_r32(m + MF_NEXT)) {
                const uint8_t *M = g4_map(m, 224, 0x089B62CCu);
                const uint32_t c = phys_ld32(M, MF_COUNT);
                for (uint32_t k = 0; k < c; k++) {
                    const uint8_t *p = M + MG_PT + 40u * k;
                    const float px = phys_ldf(p, 0), py = phys_ldf(p, 4), pz = phys_ldf(p, 8);
                    const float d = g4_add(g4_add(g4_mul(dx, px), g4_mul(dy, py)), g4_mul(dz, pz));
                    if (!(d <= dmax)) { mx_m = m; dmax = d; mx_i = k; }
                    if (d < dlo) { dlo = d; mn_m = m; mn_i = k; }
                    const float e = g4_add(g4_add(g4_mul(ex, px), g4_mul(ey, py)), g4_mul(ez, pz));
                    if (!(e <= emax)) { emax = e; ex_m = m; ex_i = k; }
                    if (e < elo) { elo = e; en_m = m; en_i = k; }
                }
            }
            g4mg_copy_manifold(slot, mx_m);
            uint8_t *S = g4_map(slot, 224, 0x089B62CCu);
            g4_copy_words(S, 0, f.p, 0, 3);
            g4_copy_words(S, MG_PT, g4_map(mx_m + MG_PT + 40u * mx_i, 40, 0x089B62CCu), 0, 10);
            phys_st32(S, MF_COUNT, 1);
            g4_dirty(slot, 224);
            if (!(ex_m == mx_m && ex_i == mx_i)) g4mg_add_point(slot, ex_m, ex_i, mtol);
            if (!(mn_m == mx_m && mn_i == mx_i) && !(mn_m == ex_m && mn_i == ex_i)) g4mg_add_point(slot, mn_m, mn_i, mtol);
            if (!(en_m == mx_m && en_i == mx_i) && !(en_m == ex_m && en_i == ex_i) && !(en_m == mn_m && en_i == mn_i))
                g4mg_add_point(slot, en_m, en_i, mtol);
        }
        g4_frame_close(&f);
    }
done:
    g4_restore(&keep, G4_S0_S7_FP, G4_F_EVEN);
    return ret;
}
PHYS_ENTRY(089B62CC){
    GUEST_PREEMPT_CHECK(0x089B62CCu);
    psp_cpu.r[2] = g4_manifold_merge(psp_cpu.f[12], PA0, PA1, PA2, PA3, PT0);
}
