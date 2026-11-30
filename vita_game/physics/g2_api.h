/* Fable PX group G2: the C interface of the G2 physics functions (phase A,
 * 2026-11-01). Each function is the address's native port with natural C
 * arguments and results; other groups (and G2 itself) call these directly
 * instead of the guest entry. Arguments are guest addresses (uint32_t) and
 * floats as the original receives them. The C path produces only the
 * memory effects and the C result: the guest-register leftovers that some
 * originals have (s-registers, odd f-registers, VFPU registers, f0 for
 * 089A4998 is the C result) are produced by the PHYS_ENTRY wrappers only.
 * Guest callees still run inside some of them (phys_call), with the guest
 * frame of the original opened around them. */
#ifndef G2_API_H
#define G2_API_H
#include <stdint.h>

/* g2_q_small.c */
void g2_clear_stack_page_reload(uint32_t sp);                       /* 0889D95C */
void g2_clear_indexed_pairs_of_triplets(uint32_t a0);              /* 089A04AC */
uint32_t g2_run_optional_pass(uint32_t s);                          /* 089A09FC */
uint32_t g2_forward_solver_phase(uint32_t s);                       /* 089A0A38 */
void g2_gather_packed_matrix(uint32_t a0, uint32_t a1, uint32_t a2); /* 089A0A54 */
uint32_t g2_island_cache_pass(uint32_t s);                          /* 089A1F44 */
uint32_t g2_island_cache_alt_pass(uint32_t s);                      /* 089A1F74 */
void g2_vec_max(uint32_t out, uint32_t a, uint32_t b);              /* 089A3E10 */
void g2_vec_min(uint32_t out, uint32_t a, uint32_t b);              /* 089A3E80 */
void g2_merge_box(uint32_t out, uint32_t a, uint32_t b);            /* 089A4254 */
void g2_margin_segment_box(uint32_t out, uint32_t p, uint32_t q, float m); /* 089A4338 */
float g2_normalize(uint32_t out, uint32_t in);                      /* 089A4998 */
void g2_perpendicular(uint32_t out, uint32_t in);                   /* 089A4A1C */
void g2_transform_bounds(uint32_t out, uint32_t box, uint32_t m);   /* 089A4E1C */
void g2_add_two_triplets(uint32_t dst, uint32_t src);               /* 089A6DA4 */
void g2_accum_four_weighted_pairs(uint32_t out, uint32_t m, uint32_t w, uint32_t k); /* 089A6E08 */
void g2_gather_four_rows(uint32_t out, uint32_t m, uint32_t k);     /* 089A742C */
void g2_accum_six_weighted_quads(uint32_t acc, uint32_t rows, uint32_t b); /* 089A79E8 */
uint32_t g2_check_aligned_transform(uint32_t m);                    /* 089A3D58 */

/* g2_q_pairs.c */
void g2_collect_linked_constraints(uint32_t s, uint32_t obj);       /* 089A050C */
uint32_t g2_visit_object(uint32_t s, uint32_t c);                   /* 089A0680 */
uint32_t g2_self_pairs(uint32_t s);                                 /* 089A0808 */
uint32_t g2_rebuild_pairs(uint32_t s);                              /* 089A1FA4 */
uint32_t g2_build_islands(uint32_t s);                              /* 089A275C */
uint32_t g2_update_sleep_flags(uint32_t s);                         /* 089A343C */

/* g2_q_ray.c */
uint32_t g2_seg_tris(uint32_t m, uint32_t count, uint32_t index, const float seg[6]); /* 0892D318 */
uint32_t g2_seg_tree(uint32_t m, uint32_t node, const float seg[6]);                  /* 0892D7E0 */
uint32_t g2_seg_query(uint32_t m, uint32_t p, uint32_t q, uint32_t out);              /* 0892DA48 */

/* g2_r_solve.c */
void g2_build_constraint_rows(uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3, uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3,
                              float dt, float f13arg, uint32_t K0, uint32_t K1, uint32_t K2);         /* 089A0AF8 */
int g2_init_accum_constraint_vectors(uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3,
                                     uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3, uint32_t K); /* 089A6F98: 1 when f12 = 0 */
void g2_build_endpoint_adjacency(uint32_t T, uint32_t A1, uint32_t A2, uint32_t A3);                 /* 089A7510 */
void g2_accum_residual(uint32_t A0, uint32_t A1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, float f12, float out_f[2]); /* 089A7A60 (out_f may be NULL) */
void g2_scatter_scaled_column(uint32_t a0, uint32_t a1, uint32_t c, float f12, float f[2]);        /* 089A7D1C: f = {f12, f13} in/out */

/* g2_s_motion.c */
uint32_t g2_part_bounding_sphere(uint32_t o, uint32_t part, uint32_t out);  /* 089A1BEC */
uint32_t g2_instance_needs_sweep(uint32_t s, uint32_t o);                   /* 089A1D98 */
void g2_object_moved(uint32_t o);                                           /* the object's two update methods (089A2A18 step 2) */

/* g7_native.c: the movement world's character step as Vita C (pn_core.c) */
int g7_step(uint32_t s, float dt);          /* after the pair rebuild: 1 = this step is done natively */
void g7_engine_done(void);                  /* after an engine step (the periodic check) */
void g7_engine_integrated(void);            /* vrw160: the engine's step right after its integration, before the game's update methods */
int g7_ran(void);                           /* 1: the last step of world 0 was native */
uint32_t g2_fast_instances(uint32_t s);                                     /* 089A2A18 */

/* g2_t_batch.c */
void g2_solve_group(uint32_t D, uint32_t A1, uint32_t A2, uint32_t A3, uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3,
                    float F12, uint32_t s, uint32_t S1, uint32_t S2);                                 /* 089A1150 */
uint32_t g2_island_batches(uint32_t s);                                                             /* 089A193C */
/* 0892D318 / 0892D7E0 with a guest segment (6 floats at seg) */
uint32_t g2_seg_tris_at(uint32_t m, uint32_t count, uint32_t index, uint32_t seg);
uint32_t g2_seg_tree_at(uint32_t m, uint32_t node, uint32_t seg);

/* g2_pipeline.c */
void g2_run_three_updates(uint32_t sim, float dt);                  /* 0889DD80 */
#endif
