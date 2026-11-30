/* Fable PX G6: the triangle/box narrow phase of the collision world as Vita C.
 *
 *  089D4058 TestTriangleAgainstAxisAlignedBox(box, v0, v1, v2) -> v0 1/0
 *
 * Semantics follow the MIPS (generated batch-037); every multiply, subtract
 * and compare is the PSP's COP1 operation with the original operand order.
 * Compares keep the original's sense: "!(a <= b)" where the MIPS branches
 * on c.le, which differs from "b < a" for a NaN.
 *
 * Registers: the original leaves junk in the odd FPRs f21..f31 (scratch in
 * this ABI: every prologue saves only the even f20..f30, and no caller reads
 * an odd one after a call); the port leaves them alone. v0 is the result. */
#include "g6_common.h"
#include "g6_narrow.h"

void physics_reference_089D4058(void);


/* Outcode of a point, per axis k: bit 1<<2k unless p <= c0 (outside above),
 * then bit 2<<2k when p < c1 (outside below), else inside (0). */
static uint32_t g6_outcode(const g6_box *b, const float p[3]){
    uint32_t oc = 0;
    for (int k = 0; k < 3; k++) {
        uint32_t c = 1u << (2 * k);
        if (p[k] <= b->mn[k]) { c = 0; if (p[k] < b->mx[k]) c = 2u << (2 * k); }
        oc |= c;
    }
    return oc;
}

/* One face of the box against the segment p + t d: the face's plane offset
 * h = p_k - (min or max)_k, b = p - min and a = p - max on the other two axes
 * u, v ((y,z) for x, (z,x) for y, (x,y) for z). The segment crosses the face
 * inside the box's extent along u and v. */
static int g6_face_hit(int k, float h, const float d[3], const float b[3], const float a[3]){
    static const int U[3] = { 1, 2, 0 }, V[3] = { 2, 0, 1 };
    const int u = U[k], v = V[k];
    const float dk = d[k];
    const float s1 = phys_fmul(h, d[u]);
    float c = phys_fmul(b[u], dk);
    if (dk < 0.0f) {
        if (!(s1 < c)) return 0;
        c = phys_fmul(a[u], dk);
        if (s1 <= c) return 0;
        const float s2 = phys_fmul(h, d[v]);
        c = phys_fmul(b[v], dk);
        if (!(s2 < c)) return 0;
        c = phys_fmul(a[v], dk);
        return !(s2 <= c);
    }
    if (s1 <= c) return 0;
    c = phys_fmul(a[u], dk);
    if (!(s1 < c)) return 0;
    const float s2 = phys_fmul(h, d[v]);
    c = phys_fmul(b[v], dk);
    if (s2 <= c) return 0;
    c = phys_fmul(a[v], dk);
    return s2 < c;
}

/* The edge p->q against the faces it may cross (mask: the outcode bits in
 * which p and q differ), min face before max face, x, y, z. */
static int g6_edge_hits_box(const g6_box *bx, const float p[3], const float q[3], uint32_t mask){
    float d[3], a[3], b[3];
    for (int k = 0; k < 3; k++) {
        d[k] = phys_fsub(q[k], p[k]);
        a[k] = phys_fsub(p[k], bx->mx[k]);
        b[k] = phys_fsub(p[k], bx->mn[k]);
    }
    for (int k = 0; k < 3; k++) {
        if ((mask & (1u << (2 * k))) && g6_face_hit(k, b[k], d, b, a)) return 1;
        if ((mask & (2u << (2 * k))) && g6_face_hit(k, a[k], d, b, a)) return 1;
    }
    return 0;
}

/* The box against the triangle's plane and interior: n = e1 x e2 (e1 = v1-v0,
 * e2 = v2-v0); the box diagonal chosen by n's signs (x always min-max, y and z
 * flipped where their sign differs from x's) must straddle the plane, and the
 * diagonal's line must pass inside the triangle (two barycentric tests). */
static int g6_plane_hits_box(const g6_box *bx, const float v0[3], const float v1[3], const float v2[3]){
    const float e1x = phys_fsub(v1[0], v0[0]), e1y = phys_fsub(v1[1], v0[1]), e1z = phys_fsub(v1[2], v0[2]);
    const float e2x = phys_fsub(v2[0], v0[0]), e2y = phys_fsub(v2[1], v0[1]), e2z = phys_fsub(v2[2], v0[2]);
    const float xr = phys_fsub(bx->mn[0], bx->mx[0]);   /* x range (min - max) */
    const float xo = phys_fsub(bx->mx[0], v0[0]);       /* x offset of the start corner */
    const float nx = phys_fsub(phys_fmul(e1y, e2z), phys_fmul(e1z, e2y));
    const float ny = phys_fsub(phys_fmul(e1z, e2x), phys_fmul(e1x, e2z));
    const float nz = phys_fsub(phys_fmul(e1x, e2y), phys_fmul(e1y, e2x));
    const uint32_t sx = phys_bits(nx) >> 31;
    float yr, yo, zr, zo;
    if (sx != phys_bits(ny) >> 31) { yr = phys_fsub(bx->mx[1], bx->mn[1]); yo = phys_fsub(bx->mn[1], v0[1]); }
    else                           { yr = phys_fsub(bx->mn[1], bx->mx[1]); yo = phys_fsub(bx->mx[1], v0[1]); }
    if (sx != phys_bits(nz) >> 31) { zr = phys_fsub(bx->mx[2], bx->mn[2]); zo = phys_fsub(bx->mn[2], v0[2]); }
    else                           { zr = phys_fsub(bx->mn[2], bx->mx[2]); zo = phys_fsub(bx->mx[2], v0[2]); }
    /* D: the diagonal along n (negated), S: the start corner's side */
    const float D = phys_fneg(phys_fadd(phys_fadd(phys_fmul(xr, nx), phys_fmul(yr, ny)), phys_fmul(zr, nz)));
    const float S = phys_fadd(phys_fadd(phys_fmul(xo, nx), phys_fmul(yo, ny)), phys_fmul(zo, nz));
    /* m = offset x range: the diagonal's moment */
    const float mx = phys_fsub(phys_fmul(yo, zr), phys_fmul(zo, yr));
    const float my = phys_fsub(phys_fmul(zo, xr), phys_fmul(xo, zr));
    const float mz = phys_fsub(phys_fmul(xo, yr), phys_fmul(yo, xr));
    if (D < 0.0f) {
        if (!(S < 0.0f) || !(D < S)) return 0;
        const float b2 = phys_fadd(phys_fadd(phys_fmul(e2x, mx), phys_fmul(e2y, my)), phys_fmul(e2z, mz));
        if (!(b2 < 0.0f) || !(D < b2)) return 0;
        const float b1 = phys_fneg(phys_fadd(phys_fadd(phys_fmul(e1x, mx), phys_fmul(e1y, my)), phys_fmul(e1z, mz)));
        if (!(b1 < 0.0f)) return 0;
        return !(phys_fadd(b2, b1) <= D);
    }
    if (S <= 0.0f || D <= S) return 0;
    const float b2 = phys_fadd(phys_fadd(phys_fmul(e2x, mx), phys_fmul(e2y, my)), phys_fmul(e2z, mz));
    if (b2 <= 0.0f || D <= b2) return 0;
    const float b1 = phys_fneg(phys_fadd(phys_fadd(phys_fmul(e1x, mx), phys_fmul(e1y, my)), phys_fmul(e1z, mz)));
    if (b1 <= 0.0f) return 0;
    return phys_fadd(b2, b1) < D;
}

int g6_triangle_box(const g6_box *bx, const float v0[3], const float v1[3], const float v2[3]){
    const uint32_t o0 = g6_outcode(bx, v0);
    if (!o0) return 1;
    const uint32_t o1 = g6_outcode(bx, v1);
    if (!o1) return 1;
    const uint32_t o2 = g6_outcode(bx, v2);
    if (!o2) return 1;
    if (o0 & o1 & o2) return 0;   /* all outside one face */
    if (!(o0 & o1) && g6_edge_hits_box(bx, v0, v1, o0 ^ o1)) return 1;
    if (!(o0 & o2) && g6_edge_hits_box(bx, v0, v2, o0 ^ o2)) return 1;
    if (!(o1 & o2) && g6_edge_hits_box(bx, v1, v2, o1 ^ o2)) return 1;
    return g6_plane_hits_box(bx, v0, v1, v2);
}

PHYS_ENTRY(089D4058){
    const uint8_t *bp = phys_map(PA0, 24), *p0 = phys_map(PA1, 12), *p1 = phys_map(PA2, 12), *p2 = phys_map(PA3, 12);
    if (!bp || !p0 || !p1 || !p2) { physics_reference_089D4058(); return; }
    g6_box bx; float v0[3], v1[3], v2[3];
    memcpy(&bx, bp, 24); memcpy(v0, p0, 12); memcpy(v1, p1, 12); memcpy(v2, p2, 12);
    PV0 = (uint32_t)g6_triangle_box(&bx, v0, v1, v2);
}
