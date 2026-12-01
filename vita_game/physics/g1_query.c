/* Fable PX G1: shape queries through the shape's vtable (word shape+92) with
 * an optional world transform; the shape starts with its own RwMatrix
 * (flags at +12).
 *
 *   0899B568 QueryAndTransformShapePoint(shape, m, a2): v0 = vt[8](shape,
 *            a2); a non-null point is mapped through m (affine) when m.
 *   0899B638 QueryShapePointWithCombinedTransform(shape, m, a2): unless the
 *            shape type is flagged (vt+64 bit 2) or the shape's matrix is
 *            identity (0x20000), m becomes shape * m (08991D30 into a stack
 *            temp; just the shape's matrix without m); then 0899B568.
 *   0899B6BC InvokeNestedDispatchSlot: tail call of vt[16] (a0..a3).
 *   0899B6E0 ComposeOptionalTransformBeforeBoundsUpdate(shape, m, a2, a3):
 *            m combined as in 0899B638, then 0899B6BC(shape, m, a2, a3).
 *   0899B774 QueryTransformedShapeSupport(shape, m, dir, a3): dir into the
 *            shape's frame when m (stack), v0 = vt[20](shape, d', a3), the
 *            returned point mapped through m when both. */
#include "g1_common.h"

void physics_reference_0899B568(void), physics_reference_0899B774(void);
void psp_func_08991D30(void);

#define G1_SHAPE_VTABLE 92u
#define G1_VT_FLAGS 64u
#define G1_AXIAL_SPHERE 0x089996FCu   /* our shapes' vtable entries (089ED214 axial, 089ED314 mesh) */
#define G1_AXIAL_BOUNDS 0x089997E4u
#define G1_MESH_BOUNDS 0x0899AEC0u

static inline uint32_t g1_vt(uint32_t shape, uint32_t slot) { return phys_r32(phys_r32(shape + G1_SHAPE_VTABLE) + slot); }

/* map the point at p through m in place (both non-null) */
static void g1_map_point(uint32_t p, uint32_t mat)
{
    uint8_t *q = phys_map(p, 12); const uint8_t *m = phys_map(mat, 64);
    if (q && m && g1_apart(p, 12, mat, 64)) {
        g1_affine(q, q, m); phys_dirty(p, 12);
        return;
    }
    /* scattered or aliased: the same sequence through single accesses */
    const float x = phys_rf(p), y = phys_rf(p + 4), z = phys_rf(p + 8);
    float r[3];
    for (int c = 0; c < 3; c++)
        r[c] = g1_add(g1_add(g1_mul(x, phys_rf(mat + 4u * (uint32_t)c)), g1_mul(y, phys_rf(mat + 16 + 4u * (uint32_t)c))),
                      g1_mul(z, phys_rf(mat + 32 + 4u * (uint32_t)c)));
    for (int c = 0; c < 3; c++) phys_wf(p + 4u * (uint32_t)c, g1_add(r[c], phys_rf(mat + 48 + 4u * (uint32_t)c)));
}
/* the f0/f1 the MIPS leaves after mapping a point (m36, m24) */
static void g1_map_point_regs(uint32_t res, uint32_t mat)
{
    if (res && mat) { PF(0) = phys_rf(mat + 36); PF(1) = phys_rf(mat + 24); }
}

uint32_t g1_query_point(uint32_t shape, uint32_t mat, uint32_t arg)
{
    const uint32_t fn = g1_vt(shape, 8);
    uint32_t res;
    if (fn == G1_AXIAL_SPHERE) res = g1_axial_sphere(shape, arg);
    else {
        phys_stack_push(32);
        PA0 = shape; PA1 = arg; PA3 = fn;
        phys_call(fn, 0x0899B588u);
        phys_stack_pop(32);
        res = PV0;
    }
    if (res && mat) g1_map_point(res, mat);
    return res;
}
PHYS_ENTRY(0899B568) { const uint32_t mat = PA1; PV0 = g1_query_point(PA0, mat, PA2); g1_map_point_regs(PV0, mat); }

/* The combined transform of 0899B638 / 0899B6E0 into the 80-byte frame
 * (pushed by the caller, temp at its sp+0). */
static uint32_t g1_combine(uint32_t shape, uint32_t mat, uint32_t sp, uint32_t ret)
{
    if ((phys_r32(phys_r32(shape + G1_SHAPE_VTABLE) + G1_VT_FLAGS) & 2u) || (phys_r32(shape + G1_M_FLAGS) & G1_MF_IDENTITY))
        return mat;
    if (!mat) return shape;
    PA0 = sp; PA1 = shape; PA2 = mat;
    G1_CALL(08991D30, ret);
    return PV0;
}

static uint32_t g1_query_point_combined_m(uint32_t shape, uint32_t mat, uint32_t arg, uint32_t *m_out)
{
    const uint32_t sp = phys_stack_push(80);
    const uint32_t m = g1_combine(shape, mat, sp, 0x0899B68Cu);
    const uint32_t r = g1_query_point(shape, m, arg);
    phys_stack_pop(80);
    if (m_out) *m_out = m;
    return r;
}
uint32_t g1_query_point_combined(uint32_t shape, uint32_t mat, uint32_t arg) { return g1_query_point_combined_m(shape, mat, arg, 0); }
PHYS_ENTRY(0899B638)
{
    uint32_t m;
    PV0 = g1_query_point_combined_m(PA0, PA1, PA2, &m);
    g1_map_point_regs(PV0, m);
}

uint32_t g1_shape_bounds_slot(uint32_t shape, uint32_t a1, uint32_t a2, uint32_t a3)
{
    const uint32_t fn = g1_vt(shape, 16);
    if (fn == G1_AXIAL_BOUNDS) return g1_axial_bounds(shape, a1, a3);
    if (fn == G1_MESH_BOUNDS) return g1_mesh_bounds(shape, a1, a3);
    phys_stack_push(16);
    PA0 = shape; PA1 = a1; PA2 = a2; PA3 = a3; PT0 = fn;
    phys_call(fn, 0x0899B6D4u);
    phys_stack_pop(16);
    return PV0;
}
PHYS_ENTRY(0899B6BC) { PV0 = g1_shape_bounds_slot(PA0, PA1, PA2, PA3); }

uint32_t g1_query_bounds(uint32_t shape, uint32_t mat, uint32_t a2, uint32_t a3)
{
    const uint32_t sp = phys_stack_push(80);
    const uint32_t m = g1_combine(shape, mat, sp, 0x0899B73Cu);
    const uint32_t r = g1_shape_bounds_slot(shape, m, a2, a3);
    phys_stack_pop(80);
    return r;
}
PHYS_ENTRY(0899B6E0) { PV0 = g1_query_bounds(PA0, PA1, PA2, PA3); }

uint32_t g1_query_support(uint32_t shape, uint32_t mat, uint32_t dir, uint32_t a3)
{
    const uint32_t sp = phys_stack_push(32);
    uint32_t q = dir;
    if (mat) {
        const uint8_t *m = phys_map(mat, 64), *d = phys_map(dir, 12);
        if (!m || !d) { phys_stack_pop(32); PA0 = shape; PA1 = mat; PA2 = dir; PA3 = a3; physics_reference_0899B774(); return PV0; }
        for (int r = 0; r < 3; r++) {
            const uint32_t k = 16u * (uint32_t)r;
            phys_wf(sp + 4u * (uint32_t)r, g1_add(g1_add(g1_mul(phys_ldf(d, 0), phys_ldf(m, k)), g1_mul(phys_ldf(d, 4), phys_ldf(m, k + 4))),
                                                  g1_mul(phys_ldf(d, 8), phys_ldf(m, k + 8))));
        }
        q = sp;
    }
    const uint32_t fn = g1_vt(shape, 20);
    PA0 = shape; PA1 = q; PA2 = a3; PA3 = fn;
    phys_call(fn, 0x0899B844u);
    phys_stack_pop(32);
    const uint32_t res = PV0;
    if (res && mat) g1_map_point(res, mat);
    return res;
}
PHYS_ENTRY(0899B774) { const uint32_t mat = PA1; PV0 = g1_query_support(PA0, mat, PA2, PA3); g1_map_point_regs(PV0, mat); }
