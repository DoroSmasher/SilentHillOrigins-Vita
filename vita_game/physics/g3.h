/* Fable PX group G3 (2026-11-01): the rigid-body constraint solver (089A7C80..
 * 089A8F7C), contact pair batching (089AA488..089AAEFC) and the box/box axis
 * selection and contact-pair collection (089AEF84..089AFDB0) of the game's
 * physics engine, as Vita C. Shared declarations of the C functions behind the
 * PHYS_ENTRY points of the g3_*.c files, so that a ported caller calls a ported
 * callee directly (C arguments, C results).
 *
 * Conventions: guest addresses are uint32_t; structures are read with
 * phys_r32/phys_rf (scattered words) or through phys_map'ped pointers; every
 * float operation is the PSP's (phys_fadd etc., operand order as the MIPS).
 * All static names in g3_*.c start with g3 (the shadow build includes every
 * physics source into one translation unit).
 *
 * Stack: a ported function that calls guest code keeps the original's frame
 * size on the guest stack (phys_stack_push of the same byte count), so guest
 * callees run at the same sp and see the same stack bytes as under the
 * original -- AEF84 copies two bytes of stack padding into its records, see
 * g3_pairs.c. Nothing is spilled there: the frame holds only the buffers that
 * guest callees write. */
#ifndef G3_H
#define G3_H
#include "phys_common.h"
#ifndef PHYS_SHADOW
#include "../guest_preemption.h"
#endif
#ifndef GUEST_PREEMPT_CHECK
#define GUEST_PREEMPT_CHECK(pc) ((void)0)
#endif

/* The generated originals of the ported addresses (build.py / the shadow
 * transform rename psp_func_X to physics_reference_X). */
void physics_reference_089A7C80(void), physics_reference_089A7914(void), physics_reference_089A839C(void);

typedef struct { float v[4]; } g3_quad;

/* Callee-saved registers some of the axis helpers leave changed (they belong
 * to a family that uses s0-s7 and f20-f26 as scratch; their one caller,
 * 089B0428, saves them). A ported caller keeps these as C values and writes
 * them once on return. */
typedef struct { uint32_t s[8]; float f20, f22, f24, f26; } g3_saved;

/* ---- g3_p1_kernels.c ---------------------------------------------------- */
/* 089A839C: pivot search over n quads (see g3_p1_kernels.c). Returns the
 * record/lane chosen (-1/-1 if none beats best). It leaves v0, v1 and
 * the VFPU quads v4..v7 as the MIPS does (when n != 0). */
typedef struct { int32_t i, c; float best, f13; } g3_pivot;
void g3_pivot_search(uint32_t p, uint32_t n, uint32_t q, uint32_t s, float best, g3_pivot *out);
void g3_set_vquad(uint32_t vreg, const g3_quad *q);

/* ---- g3_solver.c -------------------------------------------------------- */
void g3_clamp_cell(int32_t i, int32_t c, float pv, float lo, float hi, float a, float b, float cc, float d,
                   const uint32_t desc[3], uint32_t x_cells, uint32_t lo_cells, uint32_t hi_cells, const void *ctx); /* 089A81FC */
void g3_iterate_lanes(uint32_t a, uint32_t b, uint32_t ctx);                                                      /* 089A84F0 */

/* ---- g3_pairs.c --------------------------------------------------------- */
uint32_t g3_batch_pairs(uint32_t s, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);   /* 089AA488 */
uint32_t g3_pair_support(uint32_t pair, uint32_t c);                                         /* 089AA878 */
uint32_t g3_append_pair(uint32_t s, uint32_t a1, uint32_t pair, float margin);              /* 089AA940 */
uint32_t g3_collect_overlaps(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);          /* 089AEF84 */
int32_t g3_filter_opposing(uint32_t recs, int32_t n);                                        /* 089AF320 */
uint32_t g3_island_contacts(uint32_t w, uint32_t island);                                    /* 089AF530 */

/* ---- g3_axes.c ---------------------------------------------------------- */
float g3_axis_pair(uint32_t pair, uint32_t axis, uint32_t out, g3_saved *r);                 /* 089AF840 */
float g3_axis_face_b(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist, g3_saved *r); /* 089AF8F4 */
float g3_axis_face_a(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist, g3_saved *r); /* 089AF9EC */
void g3_stable_tangent(uint32_t p, uint32_t q, uint32_t n, uint32_t out, g3_saved *r);       /* 089AFAE4 */
float g3_best_axis(uint32_t pair, uint32_t axis, uint32_t dist, g3_saved *r);                /* 089AFDB0 */

/* ---- small helpers ------------------------------------------------------- */
/* Quads through a mapped pointer when the 16 bytes are plain memory, else
 * the checked accessors (lv.q/sv.q ignore the low four address bits). */
static inline g3_quad g3_ldq(uint32_t addr) {
    g3_quad q; addr &= ~15u;
    const void *p = phys_map(addr, 16);
    if (p) memcpy(q.v, p, 16);
    else for (int i = 0; i < 4; i++) q.v[i] = phys_rf(addr + 4u * (uint32_t)i);
    return q;
}
static inline void g3_stq(uint32_t addr, const g3_quad *q) {
    addr &= ~15u;
    void *p = phys_map(addr, 16);
    if (p) { memcpy(p, q->v, 16); phys_dirty(addr, 16); }
    else for (int i = 0; i < 4; i++) phys_wf(addr + 4u * (uint32_t)i, q->v[i]);
}
/* Halfwords (phys_common.h has no checked 16-bit accessors). */
static inline uint32_t g3_r16(uint32_t a) { return phys_r16(a); }
static inline void g3_w16(uint32_t a, uint32_t v) { phys_w16(a, (uint16_t)v); }
/* ---- views: one mapping of a record, its fields through the pointer -------
 * A view maps [a, a+n) once; when that span is not plain memory (NULL) every
 * access falls back to the checked accessor. Writes through a mapped view
 * need one g3_vdirty before guest code runs or the function returns. Two
 * views of overlapping memory are the same host bytes, so program order is
 * all that matters, as in the MIPS. */
typedef struct { uint8_t *p; uint32_t a; } g3_view;
static inline g3_view g3_v(uint32_t a, uint32_t n) { g3_view v; v.p = (uint8_t *)phys_map(a, n); v.a = a; return v; }
static inline uint32_t g3_l32(g3_view v, uint32_t o) { return v.p ? phys_ld32(v.p, o) : phys_r32(v.a + o); }
static inline float g3_lf(g3_view v, uint32_t o) { return v.p ? phys_ldf(v.p, o) : phys_rf(v.a + o); }
static inline uint32_t g3_l16(g3_view v, uint32_t o) { return v.p ? phys_ld16(v.p, o) : phys_r16(v.a + o); }
static inline void g3_s32(g3_view v, uint32_t o, uint32_t x) { if (v.p) phys_st32(v.p, o, x); else phys_w32(v.a + o, x); }
static inline void g3_sf(g3_view v, uint32_t o, float x) { if (v.p) phys_stf(v.p, o, x); else phys_wf(v.a + o, x); }
static inline void g3_s16(g3_view v, uint32_t o, uint32_t x) { if (v.p) phys_st16(v.p, o, (uint16_t)x); else phys_w16(v.a + o, (uint16_t)x); }
static inline void g3_vdirty(g3_view v, uint32_t n) { if (v.p) phys_dirty(v.a, n); }
#endif
