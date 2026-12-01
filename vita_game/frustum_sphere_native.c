/* Fable A5 (2026-11-02): the camera's sphere-in-frustum test 08974364 as Vita C
 * (SHO_FRUSTUM_SPHERE_NATIVE, default on; build.py renames the generated
 * psp_func_08974364 to native_reference_08974364, kept for unmapped spans).
 *
 * Gameplay share in run_fab41: 1.2% of all samples (1.3% of busy gameplay
 * windows); called per object by the visibility walks 089622D4 / 089654B0
 * (RW camera frustum test of an object's world bounding sphere, the sphere
 * coming from 0895AB4C). Both callers read v0 only.
 *
 *   08974364 (camera, sphere) -> v0
 *     planes: 6 x { normal xyz, distance, pad } at camera+0x94, stride 20
 *     sphere: centre xyz, radius at sphere+0
 *     d_i = dot(centre, n_i) - dist_i
 *     d_i > r (or NaN)   -> outside: ++culled (08CF8610), v0 = 0
 *     d_i > -r (or NaN)  -> crosses a plane: result 1 (else 2, fully inside)
 *     then, with d_1 (the second plane, the near/far one) below -1:
 *       r / -d_1 < threshold (float 08CF8608) -> too small on screen:
 *       ++small (08CF8614), v0 = 0
 *     otherwise ++visible (08CF860C), v0 = 1 or 2.
 * The comparisons keep the MIPS's c.le / c.lt sense (a NaN distance culls,
 * a NaN ratio is not small). The 32-byte stack array of the original holds
 * only the distances for the d_1 test; nothing reads it after the return. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdint.h>
#include <string.h>

#define FS_PLANES 0x94u
#define FS_PLANE_STRIDE 20u
#define FS_NPLANES 6u
#define FS_STATS 0x08CF8608u   /* float threshold, then the visible / culled / small counters */

void native_reference_08974364(void);

static inline float fs_ldf(const uint8_t *p, uint32_t off) { float v; memcpy(&v, p + off, 4); return v; }
static inline void fs_inc(uint8_t *p, uint32_t off) { uint32_t v; memcpy(&v, p + off, 4); v++; memcpy(p + off, &v, 4); }

/* the test on host pointers; stats = the 16 bytes at FS_STATS */
static uint32_t frustum_sphere_test(const uint8_t *planes, const uint8_t *sphere, uint8_t *stats)
{
    const float cx = fs_ldf(sphere, 0), cy = fs_ldf(sphere, 4), cz = fs_ldf(sphere, 8), r = fs_ldf(sphere, 12);
    uint32_t result = 2;
    float d1 = 0.0f;
    for (uint32_t i = 0; i < FS_NPLANES; i++) {
        const uint8_t *pl = planes + FS_PLANE_STRIDE * i;
        const float d = cx * fs_ldf(pl, 0) + cy * fs_ldf(pl, 4) + cz * fs_ldf(pl, 8) - fs_ldf(pl, 12);
        if (!(d <= r)) { fs_inc(stats, 8); return 0; }
        if (!(d <= -r)) result = 1;
        if (i == 1) d1 = d;
    }
    if (d1 < -1.0f && r / -d1 < fs_ldf(stats, 0)) { fs_inc(stats, 12); return 0; }
    fs_inc(stats, 4);
    return result;
}

void psp_func_08974364(void)
{
    const uint32_t cam = psp_cpu.r[4], sph = psp_cpu.r[5];
    const uint8_t *planes = psp_mem_ptr(cam + FS_PLANES, FS_PLANE_STRIDE * FS_NPLANES);
    const uint8_t *sphere = psp_mem_ptr(sph, 16);
    uint8_t *stats = psp_mem_ptr(FS_STATS, 16);
    if (!planes || !sphere || !stats) { native_reference_08974364(); return; }
    psp_cpu.r[2] = frustum_sphere_test(planes, sphere, stats);
    psp_mem_mark_write(FS_STATS + 4, 12);
}
