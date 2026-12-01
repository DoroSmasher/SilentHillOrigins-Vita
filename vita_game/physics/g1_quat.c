/* Fable PX G1: rotation matrix -> quaternion (RtQuatConvertFromMatrix).
 *
 *   08972B04 SelectMatrixQuaternionConversion(q, m): v0 = (q && m); with a
 *            positive trace (m0 + m20) + m40 the trace form 08972928,
 *            otherwise the form of the largest diagonal element (guest
 *            08972990 / 08972A0C / 08972A88, not in this group).
 *   08972928 QuaternionFromPositiveMatrixTrace(q, m, f12 = trace):
 *            s = sqrt(trace + 1); q.w = s/2; k = 0.5/s; q.x = (m24 - m36) k,
 *            q.y = (m32 - m8) k, q.z = (m4 - m16) k (byte offsets). */
#include "g1_common.h"

void psp_func_08972990(void), psp_func_08972A0C(void), psp_func_08972A88(void);

static uint32_t g1_quat_from_trace(uint32_t q, uint32_t m, float trace)
{
    const float s = phys_fsqrt(g1_add(trace, g1_k(0x3F800000u)));
    const float half = g1_k(0x3F000000u), k = g1_div(half, s);
    phys_wf(q + 12, g1_mul(s, half));
    /* the MIPS reads each pair after the previous store (q may meet m) */
    phys_wf(q + 0, g1_mul(g1_sub(phys_rf(m + 24), phys_rf(m + 36)), k));
    phys_wf(q + 4, g1_mul(g1_sub(phys_rf(m + 32), phys_rf(m + 8)), k));
    const float z = g1_mul(g1_sub(phys_rf(m + 4), phys_rf(m + 16)), k);
    phys_wf(q + 8, z);
    return q;
}
PHYS_ENTRY(08972928) { PV0 = g1_quat_from_trace(PA0, PA1, PF(12)); PF(12) = phys_rf(PV0 + 8); }

uint32_t g1_matrix_to_quat(uint32_t q, uint32_t m)
{
    const uint32_t ok = (q != 0) & (m != 0);
    if (ok) {
        const float d0 = phys_rf(m), d1 = phys_rf(m + 20), d2 = phys_rf(m + 40);
        const float trace = g1_add(g1_add(d0, d1), d2);
        phys_stack_push(16);
        if (!(trace <= 0.0f)) g1_quat_from_trace(q, m, trace);
        else {
            PA0 = q; PA1 = m; PA3 = m;
            if (d0 <= d1) { if (d1 <= d2) G1_CALL(08972A88, 0x08972BD0u); else G1_CALL(08972A0C, 0x08972BD0u); }
            else { if (d0 <= d2) G1_CALL(08972A88, 0x08972BD0u); else G1_CALL(08972990, 0x08972BD0u); }
        }
        phys_stack_pop(16);
    }
    return ok;
}
PHYS_ENTRY(08972B04) { PV0 = g1_matrix_to_quat(PA0, PA1); }
