/* Fable PX, group G4: moving bodies -- point velocity and shape accessors
 * (STATUS_g4.md).
 *
 *  089B85BC EvaluatePointLinearAngularVelocityAtBEightFiveBC
 *  089B9604 GetShapeEmbeddedAxisAtBNineSixZeroFour */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_api.h"

void physics_reference_089B85BC(void), physics_reference_089B9604(void);

/* 089B85BC (body, centre, point, out): out = v + w x (point - centre) with
 * the body's linear velocity v at +0 and angular velocity w at +16; no body:
 * out = 0. (Leaves f0 = w.x as the MIPS does.) */
void g4_point_velocity(uint32_t body, uint32_t c, uint32_t p, uint32_t out){
    if (!body) { phys_wf(out + 8u, 0.0f); phys_wf(out + 4u, 0.0f); phys_wf(out, 0.0f); return; }
    const float ry = g4_sub(phys_rf(p + 4u), phys_rf(c + 4u));
    const float rz = g4_sub(phys_rf(p + 8u), phys_rf(c + 8u));
    const float wy = phys_rf(body + 20u), wz = phys_rf(body + 24u);
    const float rx = g4_sub(phys_rf(p), phys_rf(c));
    const float ox = g4_sub(g4_mul(wy, rz), g4_mul(wz, ry));
    phys_wf(out, ox);
    const float wz2 = phys_rf(body + 24u), wx = phys_rf(body + 16u);
    const float oy = g4_sub(g4_mul(wz2, rx), g4_mul(wx, rz));
    phys_wf(out + 4u, oy);
    const float wx2 = phys_rf(body + 16u), wy2 = phys_rf(body + 20u);
    const float oz = g4_sub(g4_mul(wx2, ry), g4_mul(wy2, rx));
    phys_wf(out + 8u, oz);
    phys_wf(out, g4_add(ox, phys_rf(body)));
    phys_wf(out + 4u, g4_add(oy, phys_rf(body + 4u)));
    phys_wf(out + 8u, g4_add(oz, phys_rf(body + 8u)));
    psp_cpu.f[0] = wx;
}
PHYS_ENTRY(089B85BC){
    GUEST_PREEMPT_CHECK(0x089B85BCu);
    g4_point_velocity(PA0, PA1, PA2, PA3);
}

/* 089B9604 (shape): the address of its embedded axis, shape + 48. */
uint32_t g4_embedded_axis(uint32_t shape){ return shape + 48u; }
PHYS_ENTRY(089B9604){
    psp_cpu.r[2] = g4_embedded_axis(PA0);
}
