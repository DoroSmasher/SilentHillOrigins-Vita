/* Fable PX group G2: segment queries against a static collision mesh
 * organised as a plane tree (BSP), as Vita C (README.md). Semantics: the
 * desktop reference's generated C (batch-027).
 *
 * Mesh m (offsets as used): +0 vertices (16 bytes, xyz; byte +12/+13 of
 * the record of a triangle index below m +24 are its material bytes),
 * +4 triangles (8 bytes: u16 vertex a, b, c, u16 plane index | flags in the
 * top 3 bits), +8 material byte pairs for triangle indices >= m +24, +12
 * planes (16 bytes: normal xyz, d), +16 tree nodes (8 bytes: u16 plane,
 * u8 front count, u8 back count, u16 front child, u16 back child -- a
 * nonzero count makes the child a triangle list: one triangle index for a
 * count of 1, else an index into the u16 list at m +20), +48 hit record
 * (point, triangle index, plane normal + d, two material bytes) or 0.
 * A segment is 6 floats: start p, end q. */
#include "g2_phys.h"

#define G2_ONE_POINT_ONE 0x3F8CCCCDu   /* 1.1: no hit yet (t <= 1) */
#define G2_NEAR_PLANE2   0x3C23D70Au   /* 0.01: squared distance "on the plane" */

/* 0892D318 uses f21..f31 (odd) as temporaries without saving them (only
 * the even f20..f30 are saved, as doubles); its guest callers never read
 * them, but they are part of the state the original leaves: the last
 * triangle loop's values are kept here and the guest entries put them back
 * (f27 = 0, f29/f31 = start z/y, f23/f21 = last normal x/y, f25 = last
 * end distance or end-minus-start distance). */
static struct { int set; float f21, f23, f25, f27, f29, f31; } g2_odd;

/* Records are read whole: one mapping per record instead of one checked
 * access per field (the queries only read the mesh). */
static inline void g2_get(void *dst, uint32_t a, uint32_t n)
{
    const void *p = phys_map(a, n);
    if (p) { memcpy(dst, p, n); return; }
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)dst)[i] = phys_r8(a + i);
}
static void g2_odd_begin(void) { g2_odd.set = 0; }
static void g2_odd_end(void)
{
    if (!g2_odd.set) return;
    PF(21) = g2_odd.f21; PF(23) = g2_odd.f23; PF(25) = g2_odd.f25;
    PF(27) = g2_odd.f27; PF(29) = g2_odd.f29; PF(31) = g2_odd.f31;
}

/* ---- 0892D318 FindNearestTriangleIntersectionAlongSegment -----------------
 * count == 0: an inner node (index 0: nothing) -> 0892D7E0. Else test the
 * `count` triangles (one triangle `index`, or the list at m +20 [index]):
 * a triangle is hit where the segment crosses its plane (or ends within
 * 0.1 of it) at t < best and the crossing point lies strictly inside all
 * three edges; the nearest hit is written to m's hit record. Returns 1/0. */

uint32_t g2_seg_tris(uint32_t m, uint32_t count, uint32_t index, const float seg[6])
{
    if (!count) return index ? g2_seg_tree(m, index, seg) : 0u;
    const uint32_t tris = phys_r32(m + 4u);
    uint32_t list = 0, tri;
    if (count == 1u) tri = tris + (index << 3);
    else {
        list = phys_r32(m + 20u) + index * 2u;
        index = phys_r16(list); list += 2u;
        tri = tris + (index << 3);
    }
    float best = phys_float(G2_ONE_POINT_ONE);
    uint32_t hit = 0, hit_index = 0xFFFFFFFFu;
    float hx = 0, hy = 0, hz = 0;
    if ((int32_t)count > 0) {
        const uint32_t planes = phys_r32(m + 12u);
        const float px = seg[0], py = seg[1], pz = seg[2], qx = seg[3], qy = seg[4], qz = seg[5];
        const float zero = phys_float(0), near2 = phys_float(G2_NEAR_PLANE2);
        int32_t left = (int32_t)count;
        g2_odd.set = 1; g2_odd.f27 = zero; g2_odd.f29 = pz; g2_odd.f31 = py;
        for (;;) {
            uint16_t tr[4]; float plane[4];
            g2_get(tr, tri, 8u);
            g2_get(plane, planes + ((tr[3] & 0x1FFFu) << 4), 16u);
            const float nx = plane[0], ny = plane[1], nz = plane[2], nd = plane[3];
            float a = phys_fadd(phys_fmul(nx, px), phys_fmul(ny, py));
            float b = phys_fadd(phys_fmul(nx, qx), phys_fmul(ny, qy));
            const float dp = phys_fadd(phys_fadd(a, phys_fmul(nz, pz)), nd);
            const float dq = phys_fadd(phys_fadd(b, phys_fmul(nz, qz)), nd);
            int test = 1;
            g2_odd.f23 = nx; g2_odd.f21 = ny; g2_odd.f25 = dq;
            /* crossing: the ends on opposite sides; else an end within 0.1 */
            if (!(dp < zero) && dq < zero) test = 1;
            else if (dp < zero && !(dq <= zero)) test = 1;
            else if (phys_fmul(dp, dp) < near2) test = 1;
            else test = phys_fmul(dq, dq) < near2;
            if (test) {
                const float dd = phys_fsub(dq, dp);
                g2_odd.f25 = dd;
                const float t = phys_fdiv(phys_fneg(dp), dd);
                if (!(best <= t)) {
                    const uint32_t verts = phys_r32(m);
                    float A[3], B[3];
                    g2_get(A, verts + ((uint32_t)tr[0] << 4), 12u);
                    g2_get(B, verts + ((uint32_t)tr[1] << 4), 12u);
                    const float ax = A[0], ay = A[1], az = A[2], bx = B[0], by = B[1], bz = B[2];
                    const float x9 = phys_fmul(phys_fsub(qx, px), t);
                    const float x8 = phys_fmul(phys_fsub(qy, py), t);
                    const uint32_t ic = tr[2];
                    const float dz = phys_fsub(qz, pz);
                    float ex = phys_fsub(bx, ax), ey = phys_fsub(by, ay), ez = phys_fsub(bz, az);
                    const float x7 = phys_fmul(dz, t);
                    const float ix = phys_fadd(x9, px), iy = phys_fadd(x8, py);
                    float c18 = phys_fmul(ez, ny), c16 = phys_fmul(ey, nz), c19 = phys_fmul(ex, nz);
                    const float iz = phys_fadd(x7, pz);
                    /* edge a->b */
                    float e = phys_fadd(phys_fadd(phys_fmul(phys_fsub(ix, ax), phys_fsub(c16, c18)),
                                                  phys_fmul(phys_fsub(iy, ay), phys_fsub(phys_fmul(ez, nx), c19))),
                                        phys_fmul(phys_fsub(iz, az), phys_fsub(phys_fmul(ex, ny), phys_fmul(ey, nx))));
                    if (!(e <= zero)) {
                        float C[3];
                        g2_get(C, verts + (ic << 4), 12u);
                        const float cx = C[0], cy = C[1], cz = C[2];
                        /* edge b->c */
                        ex = phys_fsub(cx, bx); ey = phys_fsub(cy, by); ez = phys_fsub(cz, bz);
                        const float k3 = phys_fmul(ex, nz);
                        c18 = phys_fsub(phys_fmul(ey, nz), phys_fmul(ez, ny));
                        const float c14 = phys_fsub(phys_fmul(ex, ny), phys_fmul(ey, nx));
                        const float c17 = phys_fsub(phys_fmul(ez, nx), k3);
                        e = phys_fadd(phys_fadd(phys_fmul(phys_fsub(ix, bx), c18), phys_fmul(phys_fsub(iy, by), c17)),
                                      phys_fmul(phys_fsub(iz, bz), c14));
                        if (!(e <= zero)) {
                            /* edge c->a */
                            ez = phys_fsub(az, cz); ex = phys_fsub(ax, cx); ey = phys_fsub(ay, cy);
                            const float j3 = phys_fmul(ez, ny);
                            const float j18 = phys_fsub(phys_fmul(ey, nz), j3);
                            const float j14 = phys_fsub(phys_fmul(ez, nx), phys_fmul(ex, nz));
                            const float j12 = phys_fsub(phys_fmul(ex, ny), phys_fmul(ey, nx));
                            e = phys_fadd(phys_fadd(phys_fmul(phys_fsub(ix, cx), j18), phys_fmul(phys_fsub(iy, cy), j14)),
                                          phys_fmul(phys_fsub(iz, cz), j12));
                            if (!(e <= zero) && !(phys_fmul(dd, dd) <= zero)) {
                                hx = ix; best = t; hy = iy; hit = tri; hit_index = index; hz = iz;
                            }
                        }
                    }
                }
            }
            if (--left == 0) break;
            index = phys_r16(list); list += 2u;
            tri = tris + (index << 3);
        }
    }
    if (!hit) return 0;
    const uint32_t out = phys_r32(m + 48u);
    if (!out) return 1;
    phys_wf(out, hx); phys_wf(out + 4u, hy); phys_wf(out + 8u, hz);
    phys_w32(phys_r32(m + 48u) + 12u, hit_index);
    const uint32_t pl = phys_r32(m + 12u) + ((phys_r16(hit + 6u) & 0x1FFFu) << 4);
    const uint32_t o2 = phys_r32(m + 48u) + 16u;
    phys_w32(o2, phys_r32(pl)); phys_w32(o2 + 4u, phys_r32(pl + 4u)); phys_w32(o2 + 8u, phys_r32(pl + 8u));
    phys_w32(phys_r32(m + 48u) + 28u, phys_r32(pl + 12u));
    const int32_t split = (int32_t)phys_r32(m + 24u);
    const uint32_t o3 = phys_r32(m + 48u);
    const uint32_t mat = (int32_t)hit_index < split ? phys_r32(m) + (hit_index << 4) + 12u
                                                    : phys_r32(m + 8u) + (hit_index - (uint32_t)split) * 2u;
    phys_w32(o3 + 32u, phys_r8(mat));
    phys_w32(phys_r32(m + 48u) + 36u, phys_r8(mat + 1u));
    return 1;
}
static void g2_load_seg(float seg[6], uint32_t a) { for (int i = 0; i < 6; i++) seg[i] = phys_rf(a + 4u * (uint32_t)i); }
uint32_t g2_seg_tris_at(uint32_t m, uint32_t count, uint32_t index, uint32_t seg)
{
    float v[6]; g2_load_seg(v, seg); return g2_seg_tris(m, count, index, v);
}
PHYS_ENTRY(0892D318)
{
    float seg[6]; g2_load_seg(seg, PA3);
    g2_odd_begin();
    PV0 = g2_seg_tris(PA0, PA1, PA2, seg);
    g2_odd_end();
}

/* ---- 0892D7E0 TraversePlaneTreeWithSegmentSplitting -----------------------
 * Descend from `node` while the segment lies on one side of the node's
 * plane (front: both distances > 0 or the start > 0 and the end == 0; back:
 * both <= 0); a triangle child (or child 0) is tested with 0892D318. A
 * segment crossing the plane is split at the crossing point and the half
 * on the start's side is tried first, then the other half. */
uint32_t g2_seg_tree(uint32_t m, uint32_t node, const float seg[6])
{
    const uint32_t nodes = phys_r32(m + 16u), planes = phys_r32(m + 12u);
    const float px = seg[0], py = seg[1], pz = seg[2], qx = seg[3], qy = seg[4], qz = seg[5];
    const float zero = phys_float(0);
    for (;;) {
        uint8_t nd[8]; float plane[4];
        g2_get(nd, nodes + (node << 3), 8u);
        g2_get(plane, planes + ((uint32_t)phys_ld16(nd, 0) << 4), 16u);
        const float nx = plane[0], ny = plane[1], nz = plane[2], d = plane[3];
        const float a = phys_fadd(phys_fadd(phys_fmul(nx, px), phys_fmul(ny, py)), phys_fmul(nz, pz));
        const float b = phys_fadd(phys_fadd(phys_fmul(nx, qx), phys_fmul(ny, qy)), phys_fmul(nz, qz));
        const float dp = phys_fadd(a, d), dq = phys_fadd(b, d);
        uint32_t next = node;
        if (!(dp <= zero)) {
            if (!(dq < zero)) {
                const uint32_t cnt = nd[2]; next = phys_ld16(nd, 4);
                if (cnt || !next) return g2_seg_tris(m, cnt, next, seg);
            }
        } else if (dq <= zero) {
            const uint32_t cnt = nd[3]; next = phys_ld16(nd, 6);
            if (cnt || !next) return g2_seg_tris(m, cnt, next, seg);
        }
        if (next != node) { node = next; continue; }
        /* split at the crossing */
        const float t = phys_fdiv(phys_fneg(dp), phys_fsub(dq, dp));
        const float mx = phys_fadd(phys_fmul(phys_fsub(qx, px), t), px);
        const float my = phys_fadd(phys_fmul(phys_fsub(qy, py), t), py);
        const float mz = phys_fadd(phys_fmul(phys_fsub(qz, pz), t), pz);
        const float first[6] = { px, py, pz, mx, my, mz }, second[6] = { mx, my, mz, qx, qy, qz };
        const int back_first = dp <= zero;
        const uint32_t c1 = nd[back_first ? 3 : 2], i1 = phys_ld16(nd, back_first ? 6u : 4u);
        if (g2_seg_tris(m, c1, i1, first)) return 1;
        const uint32_t c2 = nd[back_first ? 2 : 3], i2 = phys_ld16(nd, back_first ? 4u : 6u);
        return g2_seg_tris(m, c2, i2, second);
    }
}
uint32_t g2_seg_tree_at(uint32_t m, uint32_t node, uint32_t seg)
{
    float v[6]; g2_load_seg(v, seg); return g2_seg_tree(m, node, v);
}
PHYS_ENTRY(0892D7E0)
{
    float seg[6]; g2_load_seg(seg, PA2);
    g2_odd_begin();
    PV0 = g2_seg_tree(PA0, PA1, seg);
    g2_odd_end();
}

/* ---- 0892DA48 DispatchSegmentQueryThroughPlaneTree ------------------------
 * Query segment p..q of mesh m, hit record `out` (stored at m +48): the
 * segment's bounding sphere (midpoint, half length from 089961E8) descends
 * the tree from the root while it lies wholly on one side; a triangle
 * child is tested with 0892D318, a straddled node with 0892D7E0. */
uint32_t g2_seg_query(uint32_t m, uint32_t p, uint32_t q, uint32_t out)
{
    float seg[6];
    g2_load_seg(seg, p);
    for (int i = 0; i < 3; i++) seg[3 + i] = phys_rf(q + 4u * (uint32_t)i);
    phys_w32(m + 48u, out);
    const float half = phys_float(0x3F000000u);
    const float dx = phys_fsub(seg[3], seg[0]), dy = phys_fsub(seg[4], seg[1]), dz = phys_fsub(seg[5], seg[2]);
    const uint32_t v = g2_frame_enter(80u) + 24u;   /* the vector at frame +24 */
    phys_wf(v, dx); phys_wf(v + 4u, dy); phys_wf(v + 8u, dz);
    const float mx = phys_fadd(seg[0], phys_fmul(dx, half)), my = phys_fadd(seg[1], phys_fmul(dy, half)), mz = phys_fadd(seg[2], phys_fmul(dz, half));
    const float len = g1_v3d_length(v);
    g2_frame_leave(80u);
    const float r = phys_fmul(len, half), zero = phys_float(0);
    const uint32_t nodes = phys_r32(m + 16u), planes = phys_r32(m + 12u);
    uint32_t node = 0, cnt = 0, straddle = 0;
    for (;;) {
        uint8_t nd[8]; float plane[4];
        g2_get(nd, nodes + (node << 3), 8u);
        g2_get(plane, planes + ((uint32_t)phys_ld16(nd, 0) << 4), 16u);
        float dist = phys_fadd(phys_fadd(phys_fadd(phys_fmul(plane[0], mx), phys_fmul(plane[1], my)),
                                         phys_fmul(plane[2], mz)), plane[3]);
        uint32_t stop;
        if (!(dist <= zero)) {
            if (dist <= r) { straddle = 1; stop = 1; }
            else { node = phys_ld16(nd, 4); cnt = nd[2]; stop = cnt | straddle; }
        } else {
            dist = phys_fneg(dist);
            if (dist <= r) { straddle = 1; stop = 1; }
            else { node = phys_ld16(nd, 6); cnt = nd[3]; stop = cnt | straddle; }
        }
        if (stop || !node) break;
    }
    if (straddle) return g2_seg_tree(m, node, seg);
    return node ? g2_seg_tris(m, cnt, node, seg) : 0u;
}
PHYS_ENTRY(0892DA48) { g2_odd_begin(); PV0 = g2_seg_query(PA0, PA1, PA2, PA3); g2_odd_end(); }
