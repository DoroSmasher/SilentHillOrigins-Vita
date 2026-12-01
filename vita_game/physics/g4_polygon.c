/* Fable PX, group G4: 089B0C3C BuildProjectedContactPolygonAndPairedPlanes,
 * the contact polygon of two convex faces A (n_a vertices) and B (n_b)
 * touching along the normal N, and the two side planes of the contact
 * (STATUS_g4.md). The hottest physics function on the device.
 *
 *  - one face empty: the other face's vertices projected on the contact
 *    plane (N . x = d) are the polygon;
 *  - a point against a face/segment: the closest point of the face
 *    (089B0560) or segment (089AF70C, g3);
 *  - two segments: their closest points (089B0808);
 *  - two polygons: a rotating walk over the edges of both (the "chase"
 *    of convex polygon intersection), each step the closest points of the
 *    current two edges and the sign of three triple products: edge crossings
 *    and vertices inside the other polygon are appended (089AFBEC, g3, adds
 *    a point projected on the plane unless it repeats the last one). No
 *    crossing at all: one polygon inside the other, or the closest edge pair.
 * Then the contact normal and plane are refined from the closest pair
 * (unless the gap is negative or a body is flagged 0x20), the closest pair
 * is added, and planes[0..3] / planes[32..35] get the two separating side
 * planes (edge x N x edge when the feature is an edge, else N).
 * Arguments: f12 offset_a, f13 d, a0 A, a1 n_a, a2 B, a3 n_b, t0 N, t1 gap,
 * t2 flag_a, t3 flag_b, stack +0 planes, +4 out (the polygon, 16-byte
 * points, at most n_a + n_b). Returns the number of points. Leaves f21 = d,
 * and the walk's f23, f29, f31 as the MIPS does (unsaved registers). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_contact.h"

void physics_reference_089B0C3C(void);

/* The guest frame (offsets as in the MIPS frame): */
#define CP_COUNT 0u     /* polygon size, 089AFBEC's counter */
#define CP_EDGE_A 4u    /* the closest feature's edges */
#define CP_EDGE_B 16u
#define CP_PT_A 28u     /* the closest points */
#define CP_PT_B 40u
#define CP_OVERLAP 64u  /* parallel overlap length of the closest edges */
#define CP_IDX_B 68u
#define CP_IDX_A 72u
#define CP_S_A 76u
#define CP_S_B 80u
#define CP_WEDGE_A 84u  /* the walk's current edges */
#define CP_WEDGE_B 96u
#define CP_WS_A 168u
#define CP_WS_B 172u
#define CP_WOVERLAP 176u
#define CP_HIT 192u
#define CP_FRAME 208u
#define CP_PLANE_B 128u
#define CP_FLAGS_A 124u /* halfwords next to the planes: 0x20 = keep the normal */
#define CP_FLAGS_B 252u

/* out[i] = P[i] + N * (d - P[i] . N), lane by lane as the MIPS reloads. */
static void g4cp_project(uint32_t pa, uint32_t count, uint32_t na, uint32_t outa, float d){
    if (!count) return;
    const uint8_t *P = g4_map(pa, count * 16u, 0x089B0C3Cu), *N = g4_map(na, 12, 0x089B0C3Cu);
    uint8_t *O = g4_map(outa, count * 16u, 0x089B0C3Cu);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = P + 16u * i; uint8_t *o = O + 16u * i;
        const float t = g4_sub(d, g4_add(g4_add(g4_mul(phys_ldf(p, 0), phys_ldf(N, 0)), g4_mul(phys_ldf(p, 4), phys_ldf(N, 4))),
                                         g4_mul(phys_ldf(p, 8), phys_ldf(N, 8))));
        for (uint32_t k = 0; k < 12u; k += 4u) phys_stf(o, k, g4_add(phys_ldf(p, k), g4_mul(phys_ldf(N, k), t)));
    }
    g4_dirty(outa, count * 16u);
}

/* 089AFBEC (g3): append point (projected on the plane) to out unless it
 * repeats; returns nonzero when it refused (duplicate / closed). */
static uint32_t g4cp_append(float d, const g4_frame *f, uint32_t outa, uint32_t pointa, uint32_t na, uint32_t return_pc){
    float pf0 = psp_cpu.f[0], pf1 = psp_cpu.f[1];   /* the MIPS's f0/f1 are not read after this */
    (void)return_pc;
    return g3_append_point(f->addr + CP_COUNT, outa, pointa, na, d, &pf0, &pf1);
}

/* frame[off] = P[j] - P[i] */
static void g4cp_edge(g4_frame *f, uint32_t off, const uint8_t *P, uint32_t i, uint32_t j){
    const uint8_t *a = P + 16u * i, *b = P + 16u * j;
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(f, off + k, g4_sub(phys_ldf(b, k), phys_ldf(a, k)));
}
/* frame[off] = P + frame[e] * s */
static void g4cp_point_on(g4_frame *f, uint32_t off, const uint8_t *p, uint32_t e, float s){
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(f, off + k, g4_add(phys_ldf(p, k), g4_mul(g4_fl(f, e + k), s)));
}
static void g4cp_copy3(uint8_t *dst, uint32_t doff, const uint8_t *src, uint32_t soff){
    for (uint32_t k = 0; k < 12u; k += 4u) phys_st32(dst, doff + k, phys_ld32(src, soff + k));
}

/* A side plane's direction: (E x N) x E for the feature edge E (frame off),
 * normalised by 089A4998 (g2); written to planes + poff. */
static void g4cp_side(g4_frame *f, uint32_t eoff, const uint8_t *N, uint8_t *PL, uint32_t planes, uint32_t poff, uint32_t return_pc){
    const float ex = g4_fl(f, eoff), ey = g4_fl(f, eoff + 4u), ez = g4_fl(f, eoff + 8u);
    const float nx = phys_ldf(N, 0), ny = phys_ldf(N, 4), nz = phys_ldf(N, 8);
    const float cy = g4_sub(g4_mul(ez, nx), g4_mul(ex, nz));
    const float cz = g4_sub(g4_mul(ex, ny), g4_mul(ey, nx));
    const float cx = g4_sub(g4_mul(ey, nz), g4_mul(ez, ny));
    phys_stf(PL, poff, g4_sub(g4_mul(cy, ez), g4_mul(cz, ey)));
    phys_stf(PL, poff + 4u, g4_sub(g4_mul(cz, g4_fl(f, eoff)), g4_mul(cx, g4_fl(f, eoff + 8u))));
    phys_stf(PL, poff + 8u, g4_sub(g4_mul(cx, g4_fl(f, eoff + 4u)), g4_mul(cy, g4_fl(f, eoff))));
    g4_dirty(planes + poff, 12);
    (void)return_pc;
    g2_normalize(planes + poff, planes + poff);
}

uint32_t g4_contact_polygon(float offset_a, float d, uint32_t A, uint32_t n_a, uint32_t B, uint32_t n_b,
                            uint32_t na, uint32_t gapa, uint32_t flag_a, uint32_t flag_b,
                            uint32_t planes, uint32_t outa){
    psp_cpu.f[21] = d;
    if (!n_a) { g4cp_project(B, n_b, na, outa, d); return n_b; }
    if (!n_b) { g4cp_project(A, n_a, na, outa, d); return n_a; }
    const uint32_t total = n_a + n_b;
    const uint8_t *PA = g4_map(A, n_a * 16u, 0x089B0C3Cu), *PB = g4_map(B, n_b * 16u, 0x089B0C3Cu);
    uint8_t *N = g4_map(na, 12, 0x089B0C3Cu);
    uint8_t *FA = g4_map(flag_a, 4, 0x089B0C3Cu), *FB = g4_map(flag_b, 4, 0x089B0C3Cu), *GAP = g4_map(gapa, 4, 0x089B0C3Cu);
    g4_frame f = g4_frame_open(CP_FRAME, 0x089B0C3Cu);
    g4_ws(&f, CP_COUNT, 0);
    uint32_t ret;
    float dx, dy, dz, dist2;          /* the closest pair's difference A - B (f30 f28 f26), its square (f11) */
#define CP_RETURN(v) do { ret = (v); goto done; } while (0)
    if (n_a == 1) {
        phys_st32(FA, 0, 0);
        if (n_b == 1) {
            g4cp_copy3(f.p, CP_PT_B, PB, 0);
            phys_st32(FB, 0, 0);
        } else if (n_b == 2) {
            g4cp_edge(&f, CP_EDGE_B, PB, 0, 1);
            float pf0, pf1;
            phys_st32(FB, 0, g3_project_on_segment(0.0f, 1.0f, B, f.addr + CP_EDGE_B, A, f.addr + CP_PT_B, &pf0, &pf1));
        } else {
            const uint32_t r = g4_point_polygon(B, n_b, na, A, f.addr + CP_PT_B, f.addr + CP_IDX_B);
            phys_st32(FB, 0, r);
            if (r == 2) {
                if (g4_wl(&f, CP_COUNT) < total) g4cp_append(d, &f, outa, f.addr + CP_PT_B, na, 0x089B0EF0u);
                CP_RETURN(g4_wl(&f, CP_COUNT));
            }
            if (phys_ld32(FB, 0) == 1) { const uint32_t i = g4_wl(&f, CP_IDX_B); g4cp_edge(&f, CP_EDGE_B, PB, i, g4_next(i, n_b)); }
        }
        g4_fs(&f, CP_OVERLAP, 0.0f);
        dx = g4_sub(phys_ldf(PA, 0), g4_fl(&f, CP_PT_B)); dy = g4_sub(phys_ldf(PA, 4), g4_fl(&f, CP_PT_B + 4u));
        dz = g4_sub(phys_ldf(PA, 8), g4_fl(&f, CP_PT_B + 8u));
        g4cp_copy3(f.p, CP_PT_A, PA, 0);
    } else if (n_b == 1) {
        phys_st32(FB, 0, 0);
        if (n_a == 2) {
            g4cp_edge(&f, CP_EDGE_A, PA, 0, 1);
            float pf0, pf1;
            phys_st32(FA, 0, g3_project_on_segment(0.0f, 1.0f, A, f.addr + CP_EDGE_A, B, f.addr + CP_PT_A, &pf0, &pf1));
        } else {
            const uint32_t r = g4_point_polygon(A, n_a, na, B, f.addr + CP_PT_A, f.addr + CP_IDX_A);
            phys_st32(FA, 0, r);
            if (r == 2) {
                if (g4_wl(&f, CP_COUNT) < total) g4cp_append(d, &f, outa, f.addr + CP_PT_A, na, 0x089B107Cu);
                CP_RETURN(g4_wl(&f, CP_COUNT));
            }
            if (phys_ld32(FA, 0) == 1) { const uint32_t i = g4_wl(&f, CP_IDX_A); g4cp_edge(&f, CP_EDGE_A, PA, i, g4_next(i, n_a)); }
        }
        dx = g4_sub(g4_fl(&f, CP_PT_A), phys_ldf(PB, 0)); dy = g4_sub(g4_fl(&f, CP_PT_A + 4u), phys_ldf(PB, 4));
        dz = g4_sub(g4_fl(&f, CP_PT_A + 8u), phys_ldf(PB, 8));
        g4_fs(&f, CP_OVERLAP, 0.0f);
        g4cp_copy3(f.p, CP_PT_B, PB, 0);
    } else if (total < 5u) {          /* two segments */
        g4cp_edge(&f, CP_EDGE_A, PA, 0, 1);
        g4cp_edge(&f, CP_EDGE_B, PB, 0, 1);
        g4_segment_pair(0.0f, 1.0f, 0.0f, 1.0f, B, f.addr + CP_EDGE_B, A, f.addr + CP_EDGE_A,
                        f.addr + CP_S_B, f.addr + CP_S_A, f.addr + CP_OVERLAP);
        const float sa = g4_fl(&f, CP_S_A), sb = g4_fl(&f, CP_S_B);
        g4cp_point_on(&f, CP_PT_A, PA, CP_EDGE_A, sa);
        g4cp_point_on(&f, CP_PT_B, PB, CP_EDGE_B, sb);
        dx = g4_sub(g4_fl(&f, CP_PT_A), g4_fl(&f, CP_PT_B)); dy = g4_sub(g4_fl(&f, CP_PT_A + 4u), g4_fl(&f, CP_PT_B + 4u));
        dz = g4_sub(g4_fl(&f, CP_PT_A + 8u), g4_fl(&f, CP_PT_B + 8u));
        phys_st32(FA, 0, !(g4_mul(sa, sa) == sa));    /* strictly inside the edge */
        phys_st32(FB, 0, !(g4_mul(sb, sb) == sb));
    } else {                          /* two polygons: the walk */
        uint32_t cur_a = 0, cur_b = 0, next_a = 1, next_b = 1, best_a = 0, best_b = 0;
        uint32_t any_a = 0, any_b = 0, best_flag_a = 0, best_flag_b = 0;
        int mode = 0, cross = 0;      /* t3: which edge advances; s6: which polygon is inside after a crossing */
        float best = G4_FLT_MAX, prev_c1 = 0.0f, prev_c2 = 0.0f, best_sa = 0.0f, best_sb = 0.0f;
        dx = dy = dz = 0.0f;          /* set with best (the walk's first step always improves on FLT_MAX) */
        g4_fs(&f, CP_OVERLAP, 0.0f);
        psp_cpu.f[29] = 0.0f;
        int found = 0;
        for (uint32_t counter = 2u * total;; counter--) {
            if (mode != 2) g4cp_edge(&f, CP_WEDGE_A, PA, cur_a, next_a);
            if (mode != 1) g4cp_edge(&f, CP_WEDGE_B, PB, cur_b, next_b);
            g4_segment_pair(0.0f, 1.0f, 0.0f, 1.0f, B + 16u * cur_b, f.addr + CP_WEDGE_B, A + 16u * cur_a, f.addr + CP_WEDGE_A,
                            f.addr + CP_WS_B, f.addr + CP_WS_A, f.addr + CP_WOVERLAP);
            const uint8_t *va = PA + 16u * cur_a, *vb = PB + 16u * cur_b;
            {
                const float sa = g4_fl(&f, CP_WS_A), sb = g4_fl(&f, CP_WS_B);
                const float px = g4_add(phys_ldf(va, 0), g4_mul(g4_fl(&f, CP_WEDGE_A), sa));
                const float py = g4_add(phys_ldf(va, 4), g4_mul(g4_fl(&f, CP_WEDGE_A + 4u), sa));
                const float pz = g4_add(phys_ldf(va, 8), g4_mul(g4_fl(&f, CP_WEDGE_A + 8u), sa));
                const float qx = g4_add(phys_ldf(vb, 0), g4_mul(g4_fl(&f, CP_WEDGE_B), sb));
                const float qy = g4_add(phys_ldf(vb, 4), g4_mul(g4_fl(&f, CP_WEDGE_B + 4u), sb));
                const float qz = g4_add(phys_ldf(vb, 8), g4_mul(g4_fl(&f, CP_WEDGE_B + 8u), sb));
                const float ex = g4_sub(px, qx), ey = g4_sub(py, qy), ez = g4_sub(pz, qz);
                const float e2 = g4_add(g4_add(g4_mul(ex, ex), g4_mul(ey, ey)), g4_mul(ez, ez));
                if (e2 < g4_add(best, G4_EPS)) {
                    /* a closer pair; among parallel ones keep an overlapping one */
                    if (g4_fl(&f, CP_OVERLAP) == 0.0f || !(g4_fl(&f, CP_WOVERLAP) == 0.0f)) {
                        best_flag_a = !(g4_mul(sa, sa) == sa);
                        best_flag_b = !(g4_mul(sb, sb) == sb);
                        best_a = cur_a; best_b = cur_b;
                        dx = ex; dy = ey; dz = ez;
                        best_sa = sa; best_sb = sb;
                        g4_fs(&f, CP_OVERLAP, g4_fl(&f, CP_WOVERLAP));
                        best = e2;
                    }
                }
            }
            /* c0 = eA . (eB x N); c1 = eA . ((B[next] - A[cur]) x N); c2 = eB . ((A[next] - B[cur]) x N) */
            const uint8_t *nb = PB + 16u * next_b, *nxa = PA + 16u * next_a;
            const float ux = g4_sub(phys_ldf(nb, 0), phys_ldf(va, 0)), uy = g4_sub(phys_ldf(nb, 4), phys_ldf(va, 4)),
                        uz = g4_sub(phys_ldf(nb, 8), phys_ldf(va, 8));
            const float wx = g4_sub(phys_ldf(nxa, 0), phys_ldf(vb, 0)), wy = g4_sub(phys_ldf(nxa, 4), phys_ldf(vb, 4)),
                        wz = g4_sub(phys_ldf(nxa, 8), phys_ldf(vb, 8));
            const float nx = phys_ldf(N, 0), ny = phys_ldf(N, 4), nz = phys_ldf(N, 8);
            const float eax = g4_fl(&f, CP_WEDGE_A), eay = g4_fl(&f, CP_WEDGE_A + 4u), eaz = g4_fl(&f, CP_WEDGE_A + 8u);
            const float ebx = g4_fl(&f, CP_WEDGE_B), eby = g4_fl(&f, CP_WEDGE_B + 4u), ebz = g4_fl(&f, CP_WEDGE_B + 8u);
            const float c0 = g4_add(g4_add(g4_mul(eax, g4_sub(g4_mul(eby, nz), g4_mul(ebz, ny))),
                                           g4_mul(eay, g4_sub(g4_mul(ebz, nx), g4_mul(ebx, nz)))),
                                    g4_mul(eaz, g4_sub(g4_mul(ebx, ny), g4_mul(eby, nx))));
            const float uz_ny = g4_mul(uz, ny);
            const float c1 = g4_add(g4_add(g4_mul(eax, g4_sub(g4_mul(uy, nz), uz_ny)),
                                           g4_mul(eay, g4_sub(g4_mul(uz, nx), g4_mul(ux, nz)))),
                                    g4_mul(eaz, g4_sub(g4_mul(ux, ny), g4_mul(uy, nx))));
            const float c2 = g4_add(g4_add(g4_mul(ebx, g4_sub(g4_mul(wy, nz), g4_mul(wz, ny))),
                                           g4_mul(eby, g4_sub(g4_mul(wz, nx), g4_mul(wx, nz)))),
                                    g4_mul(ebz, g4_sub(g4_mul(wx, ny), g4_mul(wy, nx))));
            psp_cpu.f[23] = uz_ny; psp_cpu.f[31] = c2;
            if (mode != 0 && (g4_mul(prev_c1, c1) <= 0.0f || g4_mul(prev_c2, c2) <= 0.0f) && !(phys_fabs(c0) < G4_EPS)) {
                /* the edges cross: where, along both */
                const float inv = g4_div(1.0f, c0);
                const float vx = g4_sub(phys_ldf(va, 0), phys_ldf(vb, 0)), vy = g4_sub(phys_ldf(va, 4), phys_ldf(vb, 4)),
                            vz = g4_sub(phys_ldf(va, 8), phys_ldf(vb, 8));
                const float m0 = g4_sub(g4_mul(vy, nz), g4_mul(vz, ny));
                const float m1 = g4_sub(g4_mul(vz, nx), g4_mul(vx, nz));
                const float m2 = g4_sub(g4_mul(vx, ny), g4_mul(vy, nx));
                const float kb = g4_add(g4_add(g4_mul(ebx, m0), g4_mul(eby, m1)), g4_mul(ebz, m2));
                const float ka = g4_add(g4_add(g4_mul(eax, m0), g4_mul(eay, m1)), g4_mul(eaz, m2));
                const float ta = g4_mul(kb, inv), tb = g4_mul(ka, inv);
                const float lo = phys_float(0xB58637BDu), hi = phys_float(0x3F800008u);   /* -1e-6, 1.000001 */
                if (!(ta <= lo) && ta < hi && !(tb <= lo) && tb < hi) {
                    g4cp_point_on(&f, CP_HIT, va, CP_WEDGE_A, ta);
                    if (!(g4_wl(&f, CP_COUNT) < total)) CP_RETURN(g4_wl(&f, CP_COUNT));
                    if (g4cp_append(d, &f, outa, f.addr + CP_HIT, na, 0x089B190Cu)) CP_RETURN(g4_wl(&f, CP_COUNT));
                    cross = c0 < 0.0f ? 1 : 2;
                }
            }
            if (cross == 1 && c2 < 0.0f && !(c1 <= 0.0f)) cross = 2;
            if (cross == 2 && c1 < 0.0f && !(c2 <= 0.0f)) cross = 1;
            if (cross != 0 && c1 < 0.0f && c2 < 0.0f) cross = 0;
            if (c0 <= 0.0f) mode = c2 <= 0.0f ? 1 : 2;
            else mode = c1 <= 0.0f ? 2 : 1;
            if (c1 == 0.0f && c2 == 0.0f) mode = cross == 1 ? 2 : 1;
            if (mode == 1) {          /* advance on A; a vertex of A inside B */
                cur_a = next_a; next_a = g4_next(cur_a, n_a);
                if (cross == 1) {
                    if (!(g4_wl(&f, CP_COUNT) < total)) CP_RETURN(g4_wl(&f, CP_COUNT));
                    if (g4cp_append(d, &f, outa, A + 16u * cur_a, na, 0x089B1AD0u)) CP_RETURN(g4_wl(&f, CP_COUNT));
                }
            } else {                  /* advance on B */
                cur_b = next_b; next_b = g4_next(cur_b, n_b);
                if (cross == mode) {
                    if (!(g4_wl(&f, CP_COUNT) < total)) CP_RETURN(g4_wl(&f, CP_COUNT));
                    if (g4cp_append(d, &f, outa, B + 16u * cur_b, na, 0x089B1B60u)) CP_RETURN(g4_wl(&f, CP_COUNT));
                }
            }
            prev_c1 = c1; prev_c2 = c2; psp_cpu.f[29] = c1;
            any_a |= c1 <= 0.0f; any_b |= c2 <= 0.0f;
            if (g4_wl(&f, CP_COUNT) == 0 && counter < total) {
                /* a full turn without a crossing */
                if (any_b == 0 && any_a != 0) { g4_ws(&f, CP_COUNT, n_a); g4cp_project(A, n_a, na, outa, d); CP_RETURN(n_a); }
                if (any_a == 0 && any_b != 0) { g4_ws(&f, CP_COUNT, n_b); g4cp_project(B, n_b, na, outa, d); CP_RETURN(n_b); }
                if (!(best < G4_FLT_MAX)) CP_RETURN(0);
                g4cp_edge(&f, CP_EDGE_A, PA, best_a, g4_next(best_a, n_a));
                g4cp_edge(&f, CP_EDGE_B, PB, best_b, g4_next(best_b, n_b));
                g4cp_point_on(&f, CP_PT_A, PA + 16u * best_a, CP_EDGE_A, best_sa);
                g4cp_point_on(&f, CP_PT_B, PB + 16u * best_b, CP_EDGE_B, best_sb);
                phys_st32(FA, 0, best_flag_a);
                phys_st32(FB, 0, best_flag_b);
                found = 1;
                break;
            }
            if (!counter) break;
        }
        (void)found;                  /* the walk always ends in the block above with count 0 */
        if (g4_wl(&f, CP_COUNT)) CP_RETURN(g4_wl(&f, CP_COUNT));
        dist2 = best;
        goto refine;
    }
    dist2 = g4_add(g4_add(g4_mul(dx, dx), g4_mul(dy, dy)), g4_mul(dz, dz));
refine:;
    /* the normal and plane from the closest pair */
    uint8_t *PL = g4_map(planes, 256, 0x089B0C3Cu);
    if (!(phys_ldf(GAP, 0) < 0.0f) && !(dist2 <= G4_EPS) && !(phys_ld16(PL, CP_FLAGS_A) & 0x20u) && !(phys_ld16(PL, CP_FLAGS_B) & 0x20u)) {
        const float inv = g4_div(1.0f, phys_fsqrt(dist2));
        phys_stf(GAP, 0, g4_mul(dist2, inv));
        phys_stf(N, 0, g4_mul(dx, inv));
        phys_stf(N, 4, g4_mul(dy, inv));
        phys_stf(N, 8, g4_mul(dz, inv));
        const float dot = g4_add(g4_add(g4_mul(phys_ldf(N, 0), g4_fl(&f, CP_PT_B)), g4_mul(phys_ldf(N, 4), g4_fl(&f, CP_PT_B + 4u))),
                                 g4_mul(phys_ldf(N, 8), g4_fl(&f, CP_PT_B + 8u)));
        d = g4_add(dot, g4_mul(g4_add(offset_a, phys_ldf(GAP, 0)), 0.5f));
        psp_cpu.f[21] = d;
    }
    if (g4_wl(&f, CP_COUNT) < total) g4cp_append(d, &f, outa, f.addr + CP_PT_B, na, 0x089B1EDCu);
    const float ov = g4_fl(&f, CP_OVERLAP);
    if (!(ov <= 0.0f) && g4_wl(&f, CP_COUNT) < total) {
        /* parallel edges: the far end of the overlap too */
        for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, CP_PT_B + k, g4_add(g4_fl(&f, CP_PT_B + k), g4_mul(g4_fl(&f, CP_EDGE_B + k), ov)));
        g4cp_append(d, &f, outa, f.addr + CP_PT_B, na, 0x089B1F5Cu);
        phys_st32(FB, 0, 1);
        phys_st32(FA, 0, 1);
    }
    if (phys_ld32(FA, 0)) g4cp_side(&f, CP_EDGE_A, N, PL, planes, 0, 0x089B2020u);
    else { g4cp_copy3(PL, 0, N, 0); g4_dirty(planes, 12); }
    {
        const float px = phys_fneg(phys_ldf(PL, 0)), py = phys_fneg(phys_ldf(PL, 4)), pz = phys_fneg(phys_ldf(PL, 8));
        phys_stf(PL, 0, px); phys_stf(PL, 4, py); phys_stf(PL, 8, pz);
        phys_stf(PL, 12, g4_add(g4_add(g4_mul(px, g4_fl(&f, CP_PT_A)), g4_mul(py, g4_fl(&f, CP_PT_A + 4u))), g4_mul(pz, g4_fl(&f, CP_PT_A + 8u))));
        g4_dirty(planes, 16);
    }
    if (phys_ld32(FB, 0)) g4cp_side(&f, CP_EDGE_B, N, PL, planes, CP_PLANE_B, 0x089B2124u);
    else { g4cp_copy3(PL, CP_PLANE_B, N, 0); g4_dirty(planes + CP_PLANE_B, 12); }
    phys_stf(PL, CP_PLANE_B + 12u, g4_add(g4_add(g4_mul(phys_ldf(PL, CP_PLANE_B), g4_fl(&f, CP_PT_B)),
                                                 g4_mul(phys_ldf(PL, CP_PLANE_B + 4u), g4_fl(&f, CP_PT_B + 4u))),
                                          g4_mul(phys_ldf(PL, CP_PLANE_B + 8u), g4_fl(&f, CP_PT_B + 8u))));
    g4_dirty(planes + CP_PLANE_B + 12u, 4);
    ret = g4_wl(&f, CP_COUNT);
done:
#undef CP_RETURN
    g4_dirty(flag_a, 4); g4_dirty(flag_b, 4); g4_dirty(gapa, 4); g4_dirty(na, 12);
    g4_frame_close(&f);
    return ret;
}

PHYS_ENTRY(089B0C3C){
    GUEST_PREEMPT_CHECK(0x089B0C3Cu);
    const uint32_t planes = phys_r32(PSP_), out = phys_r32(PSP_ + 4u);
    psp_cpu.r[2] = g4_contact_polygon(psp_cpu.f[12], psp_cpu.f[13], PA0, PA1, PA2, PA3, PT0, PT1, PT2, PT3, planes, out);
}
