"""P62 (Claude, 2026-10-31): native 088E5FCC, the animation keyframe blend.

The truck's guest sampler (P59): 1.1% of the guest samples. REA pseudocode
(sho-rea-decomp/functions/0x88e5fcc.c) and the disassembly: out (a0) = blend
of key a (a1) and key b (a2) at t (f12). Words 2..5 are a rotation
quaternion: when dot(a, b) < 0 the quaternion of b is negated in place (a
write the game sees), then slerp (acosf 088F9710, sinf 088F9568) when the
dot is below 0.999, otherwise a linear blend. Words 6..11 are blended
linearly. Semantic port (native-means-semantic): the same outputs with the
host's acosf/sinf. A key outside one RAM span runs the generated body.
Applied to batch-023 (build.py)."""

NATIVE = r'''
/* P62 (Claude, 2026-10-31): native 088E5FCC, see prepare_slerp.py. */
#include <math.h>
uint64_t sho_slerp_calls, sho_slerp_fallback;
void psp_func_088E5FCC(void){
    float *o = (float *)psp_mem_ptr(r_a0, 48u), *a = (float *)psp_mem_ptr(r_a1, 48u), *b = (float *)psp_mem_ptr(r_a2, 48u);
    if (!o || !a || !b || ((r_a0 | r_a1 | r_a2) & 3u)) { sho_slerp_fallback++; sho_slerp_ref(); return; }
    const float t = psp_cpu.f[12];
    float d = a[2] * b[2] + a[3] * b[3] + a[4] * b[4] + a[5] * b[5];
    if (d < 0.0f) { b[2] = -b[2]; b[3] = -b[3]; b[4] = -b[4]; b[5] = -b[5]; d = -d; psp_mem_mark_write(r_a2 + 8u, 16u); }
    float wa = 1.0f - t, wb = t;
    if (d < 0.999f) {
        const float th = acosf(d), k = 1.0f / sinf(th);
        wa = k * sinf(wa * th); wb = k * sinf(t * th);
    }
    for (int i = 2; i < 6; i++) o[i] = wa * a[i] + wb * b[i];
    for (int i = 6; i < 12; i++) o[i] = a[i] + t * (b[i] - a[i]);
    psp_mem_mark_write(r_a0 + 8u, 40u);
    sho_slerp_calls++;
}
'''

OLD = 'void psp_func_088E5FCC(void) { psp_body_088E5FCC(0x088E5FCCu); }'


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    return source.replace(OLD, 'void sho_slerp_ref(void) { psp_body_088E5FCC(0x088E5FCCu); }\n' + NATIVE)
