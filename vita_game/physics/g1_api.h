/* Fable PX G1: direct C entry points of group 1 (math, RwMatrix layer,
 * shape queries, body and world glue). Other groups call these instead of
 * the guest ABI (phys_call / PHYS_GUEST): no argument registers, no guest
 * frame. Pointers are guest addresses (the game's structures stay in guest
 * memory); results come back as C values. Each function does exactly what
 * the address in its comment does to memory (shadow / unit proven, see
 * STATUS_g1.md); register outputs the MIPS leaves (f0 ...) are only produced
 * by the guest entries (PHYS_ENTRY), which callers needing them still use.
 * Callbacks into guest code (shape vtables, broadphase) are made inside. */
#ifndef G1_API_H
#define G1_API_H
#include <stdint.h>

/* ---- math (g1_trig.c) ----------------------------------------------------- */
float g1_cosf(float x);                                             /* 088F932C */
float g1_sinf(float x);                                             /* 088F9568 */
float g1_scalbnf(float x, int32_t n);                               /* 088FD124 */
int32_t g1_kernel_rem_pio2(const float *x, float *y, int32_t e0, int32_t nx, int32_t prec,
                           uint32_t ipio2, float *f0_out);          /* 088FC574 (f0_out may be 0) */
uint32_t g1_rand(void);                                             /* 088FD98C */

/* ---- RwMatrix (g1_matrix.c, g1_rw.c, g1_quat.c) ---------------------------- */
uint32_t g1_matrix_invert_ortho(uint32_t dst, uint32_t src);        /* 08991698 */
uint32_t g1_matrix_invert_general(uint32_t dst, uint32_t src);      /* 08992ACC */
uint32_t g1_matrix_invert(uint32_t dst, uint32_t src);              /* 08991E84 */
uint32_t g1_matrix_transform(uint32_t dst, uint32_t src, int32_t mode);   /* 08991F8C (mode 0..2) */
uint32_t g1_matrix_rotate_axis(uint32_t m, const float axis[3], float omc, float s, int32_t mode); /* 08992CF0 */
uint32_t g1_matrix_rotate(uint32_t m, uint32_t axis, float degrees, int32_t mode);  /* 08991DA0 */
uint32_t g1_matrix_scale(uint32_t m, uint32_t v, int32_t mode);     /* 08992FF0 */
uint32_t g1_matrix_translate(uint32_t m, uint32_t v, int32_t mode); /* 0899324C */
uint32_t g1_matrix_update(uint32_t m);                              /* 08991D14 */
uint32_t g1_matrix_orthonormalize(uint32_t dst, uint32_t src);     /* 089924E8 */
float g1_matrix_ortho_error(uint32_t m);                            /* 08991844 */
float g1_matrix_normal_error(uint32_t m);                           /* 089918C4 */
float g1_matrix_identity_error(uint32_t m);                         /* 08991958 */
uint32_t g1_matrix_get_tolerance(uint32_t out);                     /* 08991B54 (returns 1) */
uint32_t g1_matrix_to_quat(uint32_t q, uint32_t m);                 /* 08972B04 (returns q && m) */

/* ---- vectors (g1_vector.c) ------------------------------------------------- */
float g1_v3d_length(uint32_t v);                                    /* 089961E8 */

/* ---- shape queries (g1_shape.c, g1_query.c, g1_axial.c, g1_mesh.c) --------- */
uint32_t g1_pointset_transform(uint32_t set, uint32_t m);           /* 0899B8F4 */
uint32_t g1_query_support_set(uint32_t shape, uint32_t m, uint32_t a2, uint32_t dir, uint32_t t0); /* 0899BAC0 */
uint32_t g1_projected_bounds(uint32_t shape, uint32_t m, uint32_t dir, uint32_t lo, uint32_t hi);  /* 0899BBC4: the callback's v0 */
uint32_t g1_query_point(uint32_t shape, uint32_t m, uint32_t arg);  /* 0899B568 */
uint32_t g1_query_point_combined(uint32_t shape, uint32_t m, uint32_t arg); /* 0899B638 */
uint32_t g1_shape_bounds_slot(uint32_t shape, uint32_t a1, uint32_t a2, uint32_t a3); /* 0899B6BC */
uint32_t g1_query_bounds(uint32_t shape, uint32_t m, uint32_t a2, uint32_t a3);       /* 0899B6E0 */
uint32_t g1_query_support(uint32_t shape, uint32_t m, uint32_t dir, uint32_t a3);    /* 0899B774 */
uint32_t g1_append_contact(uint32_t mat, uint32_t tri, uint32_t list);               /* 0899AA2C */

/* ---- bodies and world (g1_body.c, g1_world.c) ------------------------------- */
uint32_t g1_world_child(uint32_t w);                                /* 0899D008 */
uint32_t g1_point_velocity(uint32_t ref, uint32_t pt, uint32_t out); /* 0899DA6C */
uint32_t g1_set_membership(uint32_t world, uint32_t obj, uint32_t on); /* 0899E5BC */
uint32_t g1_deactivate_object(uint32_t world, uint32_t obj);        /* 0899E604 */
uint32_t g1_activate_object(uint32_t world, uint32_t obj);          /* 0899E780 */
uint32_t g1_collect_pairs(uint32_t world, uint32_t i, uint32_t out, uint32_t max, uint32_t buf, uint32_t seen); /* 0899EBC8 */
uint32_t g1_collect_broadphase_pairs(uint32_t world, uint32_t objs, uint32_t n, uint32_t out, uint32_t max, uint32_t mask); /* 0899ED58 */
uint32_t g1_broadphase_replace_bounds(uint32_t bp, uint32_t obj, uint32_t bounds); /* 0899EFA4 */
uint32_t g1_broadphase_payload(uint32_t bp, uint32_t obj, uint32_t x);  /* 0899F090 */
uint32_t g1_broadphase_operation(uint32_t bp, uint32_t obj);        /* 0899F0F0 (returns the callee's v0) */
#endif
