/* Fable PX G1 (2026-11-01): shared ground of group 1 (math, matrix helpers,
 * bounds queries and point-set transforms of the physics engine; the
 * RenderWare-style RwMatrix / RwV3d layer under 0889DD80).
 *
 * RwMatrix (64 bytes): right 0..8, flags 12, up 16..24, pad 28, at 32..40,
 * pad 44, pos 48..56, pad 60. A vector is 3 floats. Arithmetic: COP1 through
 * phys_fadd/fsub/fmul/fdiv/fsqrt/fneg in the MIPS's operand order.
 *
 * Every C entry takes guest addresses, maps them once and runs on host
 * pointers; when a span does not map, it runs the generated original
 * (physics_reference_X) with the arguments in the registers, so the C
 * functions can call each other freely. */
#ifndef G1_COMMON_H
#define G1_COMMON_H
#include "phys_common.h"
#ifndef PHYS_SHADOW
#include "../guest_preemption.h"
#define G1_PREEMPT(pc) GUEST_PREEMPT_CHECK(pc)
#else
#define G1_PREEMPT(pc) ((void)0)
#endif

/* Engine (RwEngineInstance at word 08CF8634) and module offsets */
#define G1_ENGINE 0x08CF8634u
#define G1_MOD_ERROR 0x08D8AB58u
#define G1_MOD_MATRIX 0x08D8AB60u
#define G1_MOD_EXT 0x08D8AC0Cu
static inline uint32_t g1_module(uint32_t off_addr) { return phys_r32(G1_ENGINE) + phys_r32(off_addr); }

/* RwMatrix fields */
#define G1_M_RIGHT 0u
#define G1_M_FLAGS 12u
#define G1_M_UP 16u
#define G1_M_AT 32u
#define G1_M_POS 48u
#define G1_M_BYTES 64u
/* rwMATRIXTYPEORTHONORMAL | rwMATRIXINTERNALIDENTITY */
#define G1_MF_ORTHO 3u
#define G1_MF_IDENTITY 0x00020000u

#define g1_add phys_fadd
#define g1_sub phys_fsub
#define g1_mul phys_fmul
#define g1_div phys_fdiv
static inline float g1_k(uint32_t bits) { return phys_float(bits); }
static inline float *g1_fp(void *p, uint32_t off) { return (float *)((uint8_t *)p + off); }
/* [a, a+an) and [b, b+bn) do not overlap */
static inline int g1_apart(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) { return a + an <= b || b + bn <= a; }

/* x' = ((x*m0 + y*m16) + z*m32) + m48 (bytes) etc.; all of the point is read
 * before the first store (o may be i); m must not overlap o. */
static inline float g1_affine(uint8_t *o, const uint8_t *i, const uint8_t *m)
{
    const float x = phys_ldf(i, 0), y = phys_ldf(i, 4), z = phys_ldf(i, 8);
    float r[3];
    for (int c = 0; c < 3; c++) {
        const uint32_t k = 4u * (uint32_t)c;
        r[c] = g1_add(g1_add(g1_mul(x, phys_ldf(m, k)), g1_mul(y, phys_ldf(m, 16 + k))), g1_mul(z, phys_ldf(m, 32 + k)));
    }
    /* the translation of y and z is read after the store of x (as the MIPS) */
    phys_stf(o, 0, g1_add(r[0], phys_ldf(m, 48)));
    phys_stf(o, 4, g1_add(r[1], phys_ldf(m, 52)));
    phys_stf(o, 8, g1_add(r[2], phys_ldf(m, 56)));
    return z;   /* the input z: the MIPS leaves f0 = z * m32, f1 = m36 */
}

/* A call into guest code at a fixed address (ported elsewhere or not): the
 * callee sees ra = the original call site's return address. */
#define G1_CALL(addr, ret) do { const uint32_t g1_ra_ = psp_cpu.r[31]; psp_cpu.r[31] = (ret); \
    PHYS_GUEST(addr)(); psp_cpu.r[31] = g1_ra_; } while (0)

/* ---- C entries: the public ones in g1_api.h, these internal ---------------- */
#include "g1_api.h"
void g1_arena_free(uint32_t p);                                     /* 08996524 */
uint32_t g1_error_set(uint32_t err);                                /* 089911E4 */
uint32_t g1_chunk_type_flag(uint32_t ptype);                        /* 08991088 */
uint32_t g1_stream_read(uint32_t s, uint32_t buf, uint32_t n);      /* 08994A18 */
/* shape callbacks reached through vtables: called directly when the vtable
 * entry is ours (axial 089ED214, mesh 089ED314) */
uint32_t g1_axial_sphere(uint32_t shape, uint32_t out);             /* 089996FC */
uint32_t g1_axial_bounds(uint32_t shape, uint32_t m, uint32_t box);  /* 089997E4 */
uint32_t g1_axial_support(uint32_t shape, const float dir[3], uint32_t out); /* 089998EC */
void g1_axial_extent(uint32_t shape, float dz, uint32_t lo, uint32_t hi); /* 08999AE4 */
uint32_t g1_mesh_bounds(uint32_t shape, uint32_t m, uint32_t box);  /* 0899AEC0 */
#endif
