/* Fable PX G1: shape queries of the collision layer that wrap a shape's own
 * query (vtable at shape+92) with an optional transform.
 *
 *   0899B8F4 TransformPointSetAndRecomputePlaneOffset(set, m): the points
 *            (word set+80, count u16 set+84, stride 16) go through m; the
 *            normal at set+0 is rotated (n' = rows of m . n); set+12 = n' .
 *            point 0 (or n' . pos of m with no points). v0 = set.
 *   0899BAC0 TransformQueryDirectionAndMapReturnedPoint(shape, m, a2, dir,
 *            t0): dir into the shape's frame (d' = rows of m . d) when m,
 *            v0 = vtable[24](shape, a2, d', t0); a non-null result set is
 *            mapped by 0899B8F4 when m. v0 = the result.
 *   0899BBC4 QueryProjectedBoundsWithOptionalTransform(shape, m, dir, min,
 *            max): vtable[32](shape, d', min, max), then both += pos.d
 *            (d' and pos.d as above; 0 without m, still added).
 * The direction goes to the callee on the guest stack, where the original
 * keeps it (callee pointers must be guest memory). */
#include "g1_common.h"

void physics_reference_0899B8F4(void), physics_reference_0899BAC0(void), physics_reference_0899BBC4(void);

#define G1_SET_POINTS 80u
#define G1_SET_COUNT 84u
#define G1_SHAPE_VTABLE 92u

/* d' = (d . row0, d . row1, d . row2), row r = m[16r .. 16r+8] */
static inline void g1_dir_to_local(float o[3], const uint8_t *m, const float d[3])
{
    for (int r = 0; r < 3; r++) {
        const uint32_t k = 16u * (uint32_t)r;
        o[r] = g1_add(g1_add(g1_mul(d[0], phys_ldf(m, k)), g1_mul(d[1], phys_ldf(m, k + 4))), g1_mul(d[2], phys_ldf(m, k + 8)));
    }
}

uint32_t g1_pointset_transform(uint32_t set, uint32_t mat)
{
    uint8_t *s = phys_map(set, 88); const uint8_t *m = phys_map(mat, 64);
    const uint32_t n = s ? phys_ld16(s, G1_SET_COUNT) : 0, pa = s ? phys_ld32(s, G1_SET_POINTS) : 0;
    uint8_t *p = n ? phys_map(pa, 16u * n) : NULL;
    /* A5: the support sets keep their points inside the set (axial: set+80 =
     * set+16, 1-2 points), so the points may share the set's 88 bytes; only
     * the fields the loop must not touch are kept apart: the normal / offset
     * (0..15, read after the loop) and the point pointer / count (80..85).
     * fab41: the old whole-set test sent every such call to the generated
     * reference (the 0899B8F4 samples, ~9% of busy gameplay, were mostly the
     * native physics after that call, still published as 0899B8F4). */
    if (!s || !m || (n && (!p || !g1_apart(pa, 16u * n, mat, 64) || !g1_apart(pa, 16u * n, set, 16) || !g1_apart(pa, 16u * n, set + G1_SET_POINTS, 6))) || !g1_apart(set, 16, mat, 64)) {
        PA0 = set; PA1 = mat; physics_reference_0899B8F4(); return PV0;
    }
    float m0[3][3], t[3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) m0[r][c] = phys_ldf(m, 16u * (uint32_t)r + 4u * (uint32_t)c);
    for (int c = 0; c < 3; c++) t[c] = phys_ldf(m, 48 + 4u * (uint32_t)c);
    for (uint32_t i = 0; i < n; i++) {   /* x' = ((x*m0 + y*m16) + z*m32) + m48 */
        uint8_t *q = p + 16u * i;
        const float x = phys_ldf(q, 0), y = phys_ldf(q, 4), z = phys_ldf(q, 8);
        for (int c = 0; c < 3; c++)
            phys_stf(q, 4u * (uint32_t)c, g1_add(g1_add(g1_add(g1_mul(x, m0[0][c]), g1_mul(y, m0[1][c])), g1_mul(z, m0[2][c])), t[c]));
    }
    if (n) phys_dirty(pa, 16u * n);
    const float nx = phys_ldf(s, 0), ny = phys_ldf(s, 4), nz = phys_ldf(s, 8);
    float r[3];
    for (int c = 0; c < 3; c++) r[c] = g1_add(g1_add(g1_mul(nx, m0[0][c]), g1_mul(ny, m0[1][c])), g1_mul(nz, m0[2][c]));
    const float *o = t; float q0[3];
    if (n) { for (int c = 0; c < 3; c++) q0[c] = phys_ldf(p, 4u * (uint32_t)c); o = q0; }
    const float d = g1_add(g1_add(g1_mul(r[0], o[0]), g1_mul(r[1], o[1])), g1_mul(r[2], o[2]));
    phys_stf(s, 0, r[0]); phys_stf(s, 4, r[1]); phys_stf(s, 8, r[2]); phys_stf(s, 12, d);
    phys_dirty(set, 16);
    return set;
}
/* f0 = m40, f1 = m24: the original's last loads */
static void g1_pointset_regs(uint32_t m) { PF(0) = phys_rf(m + 40); PF(1) = phys_rf(m + 24); }
PHYS_ENTRY(0899B8F4) { const uint32_t m = PA1; PV0 = g1_pointset_transform(PA0, m); g1_pointset_regs(m); }

#define G1_AXIAL_SUPPORT 0x089998ECu   /* our axial shape's vtable entries */
#define G1_AXIAL_EXTENT 0x08999AE4u

/* 0899BAC0: the shape's support set for dir (in the shape's frame when m),
 * mapped back through m. The axial shape's callback is called directly. */
uint32_t g1_query_support_set(uint32_t shape, uint32_t mat, uint32_t arg, uint32_t dir, uint32_t extra)
{
    const uint8_t *m = mat ? phys_map(mat, 64) : NULL, *dp = phys_map(dir, 12);
    if ((mat && !m) || !dp) { PA0 = shape; PA1 = mat; PA2 = arg; PA3 = dir; PT0 = extra; physics_reference_0899BAC0(); return PV0; }
    float d[3] = { phys_ldf(dp, 0), phys_ldf(dp, 4), phys_ldf(dp, 8) };
    if (mat) { float l[3]; g1_dir_to_local(l, m, d); d[0] = l[0]; d[1] = l[1]; d[2] = l[2]; }
    const uint32_t fn = phys_r32(phys_r32(shape + G1_SHAPE_VTABLE) + 24u);
    uint32_t res;
    if (fn == G1_AXIAL_SUPPORT && phys_map(extra, 88) && g1_apart(extra, 88, shape + 64u, 4) && (mat || g1_apart(extra, 88, dir, 12))) res = g1_axial_support(shape, d, extra);
    else {
        const uint32_t sp = phys_stack_push(32);
        uint32_t qdir = dir;
        if (mat) { phys_wf(sp, d[0]); phys_wf(sp + 4, d[1]); phys_wf(sp + 8, d[2]); qdir = sp; }
        PA0 = shape; PA1 = arg; PA2 = qdir; PA3 = extra; PT0 = fn;
        phys_call(fn, 0x0899BB94u);
        res = PV0;
        phys_stack_pop(32);
    }
    if (res && mat) g1_pointset_transform(res, mat);
    return res;
}
PHYS_ENTRY(0899BAC0) { const uint32_t m = PA1; PV0 = g1_query_support_set(PA0, m, PA2, PA3, PT0); if (PV0 && m) g1_pointset_regs(m); }

/* 0899BBC4: the shape's extent [lo, hi] along dir, through m: the callback
 * gets dir in the shape's frame, then both ends move by pos . dir (+0 without
 * m, still added). Returns the callback's v0. */
static uint32_t g1_projected_bounds_v(uint32_t shape, uint32_t mat, uint32_t dir, uint32_t lo, uint32_t hi)
{
    const uint8_t *m = mat ? phys_map(mat, 64) : NULL, *dp = phys_map(dir, 12);
    if ((mat && !m) || !dp) { PA0 = shape; PA1 = mat; PA2 = dir; PA3 = lo; PT0 = hi; physics_reference_0899BBC4(); return PV0; }
    float d[3] = { phys_ldf(dp, 0), phys_ldf(dp, 4), phys_ldf(dp, 8) }, off = g1_k(0);
    if (mat) {
        float l[3];
        g1_dir_to_local(l, m, d);
        off = g1_add(g1_add(g1_mul(d[0], phys_ldf(m, 48)), g1_mul(d[1], phys_ldf(m, 52))), g1_mul(d[2], phys_ldf(m, 56)));
        d[0] = l[0]; d[1] = l[1]; d[2] = l[2];
    }
    const uint32_t fn = phys_r32(phys_r32(shape + G1_SHAPE_VTABLE) + 32u);
    uint32_t r;
    if (fn == G1_AXIAL_EXTENT) { g1_axial_extent(shape, d[2], lo, hi); r = 1; }
    else {
        const uint32_t sp = phys_stack_push(32);
        uint32_t qdir = dir;
        if (mat) { phys_wf(sp, d[0]); phys_wf(sp + 4, d[1]); phys_wf(sp + 8, d[2]); qdir = sp; }
        PA0 = shape; PA1 = qdir; PA2 = lo; PA3 = hi; PT0 = fn;
        phys_call(fn, 0x0899BCC4u);
        r = PV0;
        phys_stack_pop(32);
    }
    phys_wf(lo, g1_add(phys_rf(lo), off));
    phys_wf(hi, g1_add(phys_rf(hi), off));
    return r;
}
uint32_t g1_projected_bounds(uint32_t shape, uint32_t mat, uint32_t dir, uint32_t lo, uint32_t hi)
{
    return g1_projected_bounds_v(shape, mat, dir, lo, hi);
}
PHYS_ENTRY(0899BBC4)
{
    const uint32_t mat = PA1, hi = PT0;
    /* f0/f1 as the MIPS loads them before the callback (which may change them) */
    if (mat && phys_map(mat, 64)) { PF(0) = phys_rf(mat + 56); PF(1) = phys_rf(mat + 24); }
    PV0 = g1_projected_bounds_v(PA0, mat, PA2, PA3, hi);
    PF(12) = phys_rf(hi);
}
