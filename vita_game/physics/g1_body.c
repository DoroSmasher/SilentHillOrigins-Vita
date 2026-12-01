/* Fable PX G1: per-body and per-instance glue of the physics world.
 *
 * A body reference is {world, index}: world+16 -> state arrays: +0 RwMatrix
 * per body (64 bytes), +8 velocities per body (32: linear 0..8, angular
 * 16..24), +16 quaternions (16), +32 / +40 mass records (48, mass at +12,
 * 1/sqrt(mass) at +12 of the second).
 *   0899DA6C ComputeIndexedPointVelocity(ref, p, out): v + w x (p - pos).
 *   0899D0D4 SetBodyMassAndInverseSquareRoot(ref, f12 = mass).
 *   0899DB40 SetBodyTransformAndQuaternion(ref, m): body matrix = m, then
 *            translated by -(the centre of mass at ref+8, pre-concat),
 *            quaternion from the matrix (08972B04).
 *   0899C0C0 SetShapeTreeScalar(shape, f12): shape+84 = f12, recursively
 *            through compound children (type 8; word shape+64 -> {ptr,
 *            count}, stride 96).
 * Instances (word inst+16 -> part {shape, ref, m}):
 *   08997954 CopyAndOffsetInstanceMatrix: m = body matrix, translated by
 *            -(the part's offset), type bits cleared.
 *   08997AC8 UpdateInstanceMatrixAndFrame: 08997954, then the frame's sync
 *            08976C2C when there is one (word inst+48).
 *   089978E0 SubmitInstanceStorageOperation(inst, out): 0899B6E0(shape, m,
 *            1, out); 0899790C: then 0899EFA4(word inst+36, inst, result);
 *            08997C40 forwards to 0899790C.
 *   0899F340 UpdateActivePhysicsInstancePartTransform(inst, part): when the
 *            instance is active in its world's set (bit u16 inst+32 of word
 *            world+96), 0899DB40 for part entry (12 bytes at word inst+16). */
#include "g1_common.h"
#if defined(SHO_BENCH_REC) && !defined(PHYS_SHADOW)
extern void (*sho_rec_kin_hook)(uint32_t kind, uint32_t inst, uint32_t a, uint32_t b);   /* rec1: sho_rec_sim.c */
#define REC_KIN(k, i, a, b) do { if (sho_rec_kin_hook) sho_rec_kin_hook((k), (i), (a), (b)); } while (0)
#else
#define REC_KIN(k, i, a, b) ((void)0)
#endif

void physics_reference_08997954(void), physics_reference_0899DA6C(void);
void psp_func_08976C2C(void);

/* ---- bodies ------------------------------------------------------------- */
static inline uint32_t g1_body_state(uint32_t ref) { return phys_r32(phys_r32(ref) + 16u); }

uint32_t g1_point_velocity(uint32_t ref, uint32_t pt, uint32_t out)
{
    const uint32_t i = phys_r32(ref + 4), st = g1_body_state(ref);
    const uint32_t m = phys_r32(st) + (i << 6), v = phys_r32(st + 8) + (i << 5);
    const uint8_t *mp = phys_map(m + 48, 12), *vp = phys_map(v, 32), *pp = phys_map(pt, 12);
    uint8_t *op = phys_map(out, 12);
    /* the MIPS re-walks ref -> state -> velocities after each store: equal
     * to the first walk unless out meets one of them */
    if (mp && vp && pp && op && g1_apart(out, 12, ref, 8) && g1_apart(out, 12, st + 8, 4) && g1_apart(out, 12, v, 32)
        && g1_apart(out, 12, pt, 12) && g1_apart(out, 12, m + 48, 12)) {
        const float ry = g1_sub(phys_ldf(pp, 4), phys_ldf(mp, 4)), rz = g1_sub(phys_ldf(pp, 8), phys_ldf(mp, 8));
        const float rx = g1_sub(phys_ldf(pp, 0), phys_ldf(mp, 0));
        const float wx = phys_ldf(vp, 16), wy = phys_ldf(vp, 20), wz = phys_ldf(vp, 24);
        phys_stf(op, 0, g1_add(phys_ldf(vp, 0), g1_sub(g1_mul(wy, rz), g1_mul(wz, ry))));
        phys_stf(op, 4, g1_add(phys_ldf(vp, 4), g1_sub(g1_mul(wz, rx), g1_mul(wx, rz))));
        phys_stf(op, 8, g1_add(phys_ldf(vp, 8), g1_sub(g1_mul(wx, ry), g1_mul(wy, rx))));
        phys_dirty(out, 12);
        return out;
    }
    const float ry = g1_sub(phys_rf(pt + 4), phys_rf(m + 52));
    const float rz = g1_sub(phys_rf(pt + 8), phys_rf(m + 56));
    const float rx = g1_sub(phys_rf(pt), phys_rf(m + 48));
    const float wx = phys_rf(v + 16), wy = phys_rf(v + 20), wz = phys_rf(v + 24);
    phys_wf(out, g1_add(phys_rf(v), g1_sub(g1_mul(wy, rz), g1_mul(wz, ry))));
    const float cy = g1_sub(g1_mul(wz, rx), g1_mul(wx, rz)), cz = g1_sub(g1_mul(wx, ry), g1_mul(wy, rx));
    phys_wf(out + 4, g1_add(phys_rf(phys_r32(g1_body_state(ref) + 8) + (phys_r32(ref + 4) << 5) + 4), cy));
    phys_wf(out + 8, g1_add(phys_rf(phys_r32(g1_body_state(ref) + 8) + (phys_r32(ref + 4) << 5) + 8), cz));
    return out;
}
PHYS_ENTRY(0899DA6C)
{
    const uint32_t ref = PA0;
    PV0 = g1_point_velocity(ref, PA1, PA2);
    /* the MIPS's last f0: linear velocity x */
    PF(0) = phys_rf(phys_r32(g1_body_state(ref) + 8) + (phys_r32(ref + 4) << 5));
}

PHYS_ENTRY(0899D0D4)
{
    const uint32_t ref = PA0;
    const float mass = PF(12), k = g1_div(g1_k(0x3F800000u), phys_fsqrt(mass));
    phys_wf(phys_r32(g1_body_state(ref) + 32) + phys_r32(ref + 4) * 48u + 12u, mass);
    phys_wf(phys_r32(g1_body_state(ref) + 40) + phys_r32(ref + 4) * 48u + 12u, k);
    PF(13) = k; PV0 = ref;
}

static uint32_t g1_body_set_transform(uint32_t ref, uint32_t src)
{
    phys_stack_push(16);
    const uint32_t m = phys_r32(g1_body_state(ref)) + (phys_r32(ref + 4) << 6);
    g1_matrix_transform(m, src, 0);
    g1_matrix_translate(phys_r32(g1_body_state(ref)) + (phys_r32(ref + 4) << 6), ref + 8u, 1);
    const uint32_t st = g1_body_state(ref), i = phys_r32(ref + 4);
    PF(0) = phys_rf(phys_r32(st) + (i << 6) + 24);   /* f0 as 0899324C mode 1 leaves it (the quaternion code may change it) */
    g1_matrix_to_quat(phys_r32(st + 16) + (i << 4), phys_r32(st) + (i << 6));
    phys_stack_pop(16);
    return ref;
}
PHYS_ENTRY(0899DB40) { PV0 = g1_body_set_transform(PA0, PA1); }

static void g1_shape_tree_scalar(uint32_t shape, float f)
{
    if (phys_r16(phys_r32(shape + 92)) == 8u) {
        phys_stack_push(32);
        for (uint32_t k = 0; k < phys_r32(phys_r32(shape + 64) + 4); k++)
            g1_shape_tree_scalar(phys_r32(phys_r32(shape + 64)) + 96u * k, f);
        phys_stack_pop(32);
    }
    phys_wf(shape + 84, f);
}
PHYS_ENTRY(0899C0C0) { g1_shape_tree_scalar(PA0, PF(12)); }

/* ---- instances ---------------------------------------------------------- */
static uint32_t g1_instance_copy_matrix(uint32_t inst)
{
    const uint32_t part = phys_r32(phys_r32(inst + 16) + 4);
    const uint32_t sp = phys_stack_push(32);
    for (int k = 0; k < 3; k++) phys_wf(sp + 4u * (uint32_t)k, phys_fneg(phys_rf(part + 8 + 4u * (uint32_t)k)));
    const uint32_t src = phys_r32(phys_r32(phys_r32(part) + 16)) + (phys_r32(part + 4) << 6);
    const uint32_t dst = phys_r32(phys_r32(inst + 16) + 8);
    uint8_t *d = phys_map(dst, 64); const uint8_t *s = phys_map(src, 64);
    if (!d || !s || (dst != src && !g1_apart(dst, 64, src, 64))) {
        phys_stack_pop(32); PA0 = inst; physics_reference_08997954(); return PV0;
    }
    if (dst != src) { memcpy(d, s, 64); phys_dirty(dst, 64); }
    g1_matrix_translate(dst, sp, 1);
    g1_matrix_update(dst);
    phys_stack_pop(32);
    return inst;
}
PHYS_ENTRY(08997954) { PV0 = g1_instance_copy_matrix(PA0); PF(0) = phys_rf(phys_r32(phys_r32(PV0 + 16) + 8) + 24); }   /* f0 of 0899324C mode 1 */

PHYS_ENTRY(08997AC8)
{
    const uint32_t inst = PA0;
    phys_stack_push(16);
    g1_instance_copy_matrix(inst);
    PF(0) = phys_rf(phys_r32(phys_r32(inst + 16) + 8) + 24);   /* f0 of 0899324C mode 1, before the frame sync */
    const uint32_t frame = phys_r32(inst + 48);
    if (frame) { PA0 = phys_r32(frame + 4); G1_CALL(08976C2C, 0x08997AF0u); }
    phys_stack_pop(16);
    PV0 = inst;
}

uint32_t g1_query_bounds(uint32_t shape, uint32_t mat, uint32_t a2, uint32_t a3);   /* g1_query.c 0899B6E0 */
uint32_t g1_broadphase_replace_bounds(uint32_t bp, uint32_t obj, uint32_t bounds); /* g1_world.c 0899EFA4 */

static uint32_t g1_instance_bounds(uint32_t inst, uint32_t out)
{
    phys_stack_push(16);
    const uint32_t part = phys_r32(inst + 16);
    const uint32_t r = g1_query_bounds(phys_r32(part), phys_r32(part + 8), 1, out);
    phys_stack_pop(16);
    return r;
}
PHYS_ENTRY(089978E0) { PV0 = g1_instance_bounds(PA0, PA1); }

static uint32_t g1_instance_submit(uint32_t inst)
{
    const uint32_t sp = phys_stack_push(48);
    const uint32_t bp = phys_r32(inst + 36);
    const uint32_t b = g1_instance_bounds(inst, sp);
    g1_broadphase_replace_bounds(bp, inst, b);
    phys_stack_pop(48);
    return inst;
}
PHYS_ENTRY(0899790C) { REC_KIN(3u, PA0, 0u, 0u); PV0 = g1_instance_submit(PA0); }
PHYS_ENTRY(08997C40) { REC_KIN(3u, PA0, 0u, 0u); phys_stack_push(16); PV0 = g1_instance_submit(PA0); phys_stack_pop(16); }

PHYS_ENTRY(0899F340)
{
    const uint32_t inst = PA0, part = PA1 & 0xFFFFu, world = phys_r32(inst + 36);
    if (!world) return;
    const uint32_t oi = phys_r16(inst + 32);
    if (!(phys_r32(phys_r32(world + 96) + (oi >> 5) * 4u) & (1u << (oi & 31u)))) return;
    const uint32_t e = phys_r32(inst + 16) + part * 12u;
    REC_KIN(1u, inst, part, 0u);
    phys_stack_push(16);
    PV0 = g1_body_set_transform(phys_r32(e + 4), phys_r32(e + 8));
    phys_stack_pop(16);
}
