/* Fable PX, group G4: the C interface of every ported G4 function (phase A).
 * Other groups call these directly instead of the guest-ABI entries.
 * Pointers are guest addresses (guest callees inside write through them);
 * floats and results as the MIPS passes them in f12../v0 or f0. The C path
 * keeps the memory effects and return values bit-exact; register side
 * effects the MIPS leaves for its own callers (5E00: s0-s2/f20, 2F18: s0-s3)
 * are made only by the guest entries. */
#ifndef G4_API_H
#define G4_API_H
#include <stdint.h>
/* contact polygon (g4_contact.c, g4_polygon.c) */
uint32_t g4_segment_pair(float lo1, float hi1, float lo2, float hi2, uint32_t p1, uint32_t d1,
                         uint32_t p2, uint32_t d2, uint32_t s_out, uint32_t t_out, uint32_t w_out);   /* 089B0808 */
uint32_t g4_point_polygon(uint32_t verts, uint32_t n, uint32_t normal, uint32_t point, uint32_t out,
                          uint32_t idx_out);                                                            /* 089B0560 */
uint32_t g4_pair_gap(float threshold, uint32_t pair, uint32_t n_out, uint32_t mid_out, uint32_t gap_out); /* 089B01D4 */
uint32_t g4_commit_primary(float threshold, uint32_t pair, uint32_t rec);                                /* 089B04DC */
uint32_t g4_contact_polygon(float offset_a, float d, uint32_t poly_a, uint32_t n_a, uint32_t poly_b,
                            uint32_t n_b, uint32_t normal, uint32_t gap, uint32_t flag_a, uint32_t flag_b,
                            uint32_t planes, uint32_t out);                                             /* 089B0C3C */
/* triangle callbacks (g4_bounds.c) */
uint32_t g4_triangle_bounds(uint32_t tri, uint32_t m, uint32_t out);                                    /* 089B9DFC */
uint32_t g4_triangle_extrema(uint32_t tri, uint32_t dir, uint32_t max_out, uint32_t min_out);           /* 089B9968 */
/* manifolds (g4_manifold.c, g4_merge.c) */
uint32_t g4mf_append(float depth, float tol, uint32_t point, uint32_t manifold);                        /* 089B4D00 */
float g4mf_cost(uint32_t prev, uint32_t cur, uint32_t next);                                            /* 089B4E2C */
uint32_t g4mf_drop(uint32_t points, uint32_t costs, uint32_t n);                                        /* 089B4ED0 */
void g4mf_link(uint32_t body, uint32_t world, uint32_t ref, uint32_t manifold);                         /* 089B5174 */
uint32_t g4_clip_polygon(float thr, float rad, uint32_t rec, uint32_t poly, uint32_t n, uint32_t mf);   /* 089B51E0 */
uint32_t g4_build_manifold(float thr, uint32_t rec, uint32_t mf);                                       /* 089B5784 */
uint32_t g4_build_batch(uint32_t world, uint32_t pairs, uint32_t n, uint32_t out, uint32_t cap);        /* 089B5AAC */
uint32_t g4mg_near(float tol, uint32_t a, uint32_t b);                                                  /* 089B5D40 */
uint32_t g4mg_suppress(float tol, uint32_t list, uint32_t n);   /* 089B5E00, returns its bucket count */
uint32_t g4_manifold_merge(float tol, uint32_t list, uint32_t n, uint32_t mode, uint32_t out, uint32_t cap); /* 089B62CC */
/* queries (g4_query.c) */
uint32_t g4_query_pairs(uint32_t q, uint32_t na, uint32_t nb, uint32_t mask_a, uint32_t mask_b);        /* 089B7150 */
uint32_t g4_query_triangles(uint32_t q, uint32_t ref, uint32_t part, uint32_t mat, uint32_t id, uint32_t mesh); /* 089B7418 */
uint32_t g4_query_expand(uint32_t q, uint32_t ref, uint32_t part, uint32_t shape, uint32_t mat, uint32_t id,
                         uint32_t rec, uint32_t box_in, uint32_t qbox, uint32_t user);                  /* 089B7704 */
uint32_t g4_query_collect(uint32_t q, uint32_t ref, uint32_t box_in, uint32_t box0, uint32_t qbox, uint32_t user); /* 089B7F44 */
/* motion (g4_motion.c, g4_toi.c) */
void g4_point_velocity(uint32_t body, uint32_t centre, uint32_t point, uint32_t out);                   /* 089B85BC */
uint32_t g4_embedded_axis(uint32_t shape);                                                              /* 089B9604 */
uint32_t g4_advance_pair(uint32_t world, uint32_t pair, uint32_t ta, uint32_t tb);                      /* 089B866C */
uint32_t g4_moving_pairs(uint32_t world, uint32_t pairs, uint32_t n, uint32_t slots, uint32_t boxes,
                         uint32_t times, uint32_t enabled);                                             /* 089B9308 */
/* GJK (g4_gjk.c) */
uint32_t g4gjk_average(uint32_t out, uint32_t mask, uint32_t which, uint32_t simplex);                  /* 089B219C */
uint32_t g4gjk_witness(uint32_t out, uint32_t mask, uint32_t which, uint32_t simplex);                  /* 089B2310 */
uint32_t g4gjk_free_slot(uint32_t simplex);                                                             /* 089B23D0 */
float g4gjk_support(uint32_t vertex, uint32_t dir, int32_t sign, uint32_t pair, uint32_t offset);       /* 089B2418 */
void g4gjk_gram(uint32_t simplex);                                                                      /* 089B2594 */
void g4gjk_determinants(uint32_t simplex);                                                              /* 089B2640 */
uint32_t g4gjk_iterate(float maxd, float tol, uint32_t pair, uint32_t offset, uint32_t simplex,
                       uint32_t n_out, uint32_t depth_out, uint32_t dist_out);                          /* 089B29D0 */
uint32_t g4gjk_axis(uint32_t pair, uint32_t axis, uint32_t best_axis, uint32_t best);                   /* 089B2F18 */
float g4gjk_initial_axis(uint32_t pair, uint32_t axis_out);                                             /* 089B304C */
uint32_t g4gjk_separation(float thr, float tol, uint32_t pair, uint32_t n_out, uint32_t mid, uint32_t gap); /* 089B3380 */
uint32_t g4gjk_commit(float thr, float tol, uint32_t pair, uint32_t rec);                               /* 089B3914 */
#endif
