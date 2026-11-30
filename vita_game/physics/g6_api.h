/* Fable PX G6: the C entry points of group 6, for direct calls (no guest
 * registers, no dispatcher). Addresses and guest names in STATUS_g6.md.
 *
 * Arguments are the guest's (guest addresses as uint32_t, floats as float),
 * in the guest argument order unless noted. What the guest entry leaves in
 * registers besides v0 (VFPU M0..M2 of 089CE744, s0..s5 of 089C5564 /
 * 089C531C) is not produced here. Functions that call guest code say so:
 * they run it with the current guest stack and registers, as the original
 * call would.
 *
 * A guest caller that a C caller replaces must not rely on anything the
 * native leaves in caller-saved registers. Two exceptions, where the C entry
 * reproduces register state on purpose: 089C20AC / 2644 / 296C / 23EC call
 * the game's sin/cos (group 1) through their guest entries, which also read
 * v0; the value v0 holds at that point is whatever the caller left, as in the
 * original. */
#ifndef G6_API_H
#define G6_API_H
#include <stdint.h>
#include "g6_narrow.h"   /* g6_box, g6_triangle_box (089D4058) */

/* collision world */
void     g6_world_query(uint32_t world, uint32_t box, uint32_t cb, uint32_t user);       /* 089CFEA4; calls cb (guest) */
uint32_t g6_world_dispatch(uint32_t world, uint32_t shape, uint32_t cb, uint32_t user);  /* 089CEF40 -> world; pushes its 48-byte frame */

/* solver rows: 0 when an array cannot be mapped (nothing written: run the guest entry instead) */
int g6_rows_normalize(float h, uint32_t J, uint32_t lo1, uint32_t hi1, uint32_t lo2, uint32_t hi2,
                      uint32_t W, uint32_t X, uint32_t Y, uint32_t n, uint32_t bodies);     /* 089C5C88, the arrays (not the guest's pointers to them) */

/* pose integration */
void g6_quat_axis_angle(uint32_t q, const float w[3], float dt);                         /* 089C20AC (w by value) */
void g6_quat_derivative(uint32_t q, const float w[3], float dt);                         /* 089C221C */
void g6_accumulate_pairs(uint32_t pD, uint32_t pSlist, float h);                         /* 089C2328 */
void g6_advance_body(uint32_t world, uint32_t i, float dt);                              /* 089C23EC */
void g6_integrate_indexed(uint32_t pM, uint32_t pQ, uint32_t pVlist, uint32_t pA, uint32_t pF, float dt);   /* 089C2644 */
void g6_integrate_selected(uint32_t pM, uint32_t pQ, uint32_t pV, uint32_t pAlist, uint32_t pF, float dt);  /* 089C296C */

/* islands and contact history */
uint32_t g6_rebuild_islands(uint32_t out, uint32_t ctx, uint32_t T, uint32_t nT, uint32_t bodies, uint32_t nbodies,
                            uint32_t cons, uint32_t ncons, uint32_t contacts, uint32_t ncontacts);    /* 089C5A08 -> v0 (island count) */
void     g6_init_quarter_descriptors(uint32_t a, uint32_t b, uint32_t n, uint32_t x);    /* 089C67A8 */
void     g6_clear_pair_state(uint32_t a, uint32_t b);                                    /* 089C6A18; calls 089BDDD8 */
uint32_t g6_hist_bucket(uint32_t h, uint32_t contact);                                   /* 089C774C */
void     g6_hist_capture(uint32_t h, uint32_t out);                                      /* 089C77C8 (v0 = h) */
void     g6_hist_restore(uint32_t h, uint32_t out);                                      /* 089C79C4 (v0 = h) */

/* constraint partitioning */
uint32_t g6_partition_islands(uint32_t world);                                           /* 089C35DC; pushes its 160-byte frame */
uint32_t g6_group_root(uint32_t node);                                                   /* 089C2C88 */
uint32_t g6_group_bins(uint32_t group);                                                  /* 089C2CC8 */
uint32_t g6_group_merge(uint32_t a, uint32_t b);                                         /* 089C2D9C */
uint32_t g6_reserve(uint32_t bins, uint32_t caps, uint32_t obj, uint32_t need);           /* 089C2ED0 (guest a1..t0) */
uint32_t g6_groups_fit(uint32_t a, uint32_t b);                                          /* 089C2FD0 (guest a2, a3) */
void     g6_keep_min_point(uint32_t contact);                                            /* 089C350C */

/* small helpers */
void     g6_mat_mul(uint32_t out, uint32_t a, uint32_t b);                               /* 089CE744 (no VFPU registers) */
uint32_t g6_zero_uv_ext(uint32_t obj);                                                   /* 089CA8CC */
uint32_t g6_cmp_int(uint32_t op, int32_t x, int32_t hi, int32_t y);                      /* 089D8F90 (guest t0, a1, a2, a3) */
uint32_t g6_cmp_float(uint32_t op, float x, float hi, float y);                          /* 089D9038 (guest a1; f12, f13, f14) */
uint32_t g6_skin_analyse(uint32_t m);                                                    /* 089CDF20; calls 08950F1C, 089CCEA8 */
#endif
