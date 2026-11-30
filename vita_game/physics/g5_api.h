/* Fable PX group G5 (089BA000-089BFFFF): the C interface of the group.
 *
 * Every function a caller outside G5 reaches, and the G5 functions other G5
 * files call, as plain C: guest addresses of the game's structures as
 * arguments, results as return values. The last argument R, where present,
 * records the guest registers the original leaves for its caller (v0, v1,
 * f0, f1, hi/lo, the odd f21-f31); pass NULL from C. The guest-ABI entries
 * (PHYS_ENTRY) are thin wrappers that pass their own g5_regs and write it at
 * the end. */
#ifndef G5_API_H
#define G5_API_H
#include "g5_common.h"
#include "g5_rows.h"

/* broadphase (g5_broadphase.c) */
uint32_t g5_collect_partners(uint32_t arena, uint32_t obj, uint32_t out, uint32_t mask, uint32_t sort, g5_regs *R); /* 089BB410: count */
void g5_report_pairs(uint32_t T, uint32_t q, uint32_t obj, g5_regs *R);      /* 089BBB0C */
void g5_tree_update(uint32_t T, uint32_t obj, uint32_t box, g5_regs *R);     /* 089BC78C */
void g5_tree_box(uint32_t T, uint32_t obj, uint32_t out);                    /* 089BCA84 */
void g5_tree_remove(uint32_t T, uint32_t obj, g5_regs *R);                   /* 089BCAFC */
uint32_t g5_tree_group(uint32_t T, uint32_t obj);                            /* 089BCF60 */

/* constraint rows (g5_rows.c, g5_contact.c) */
void g5_inertia_square(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, g5_regs *R);           /* 089BCFB4 */
void g5_body_rows(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                  uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float dt, g5_regs *R);         /* 089BD53C */
void g5_ws_clear(uint32_t W);                                                                     /* 089BDDD8 */
void g5_ws_store(uint32_t W, uint32_t value);                                                     /* 089BDE44 */
void g5_ws_next_group(uint32_t W);                                                                /* 089BDE98 */
void g5_contact_rows(uint32_t W, uint32_t manifold, float dt, g5_regs *R);                        /* 089BEFE0 */

/* joints (g5_joint.c, g5_joint_limits.c) */
uint32_t g5_joint_row_count(uint32_t C, uint32_t all, g5_regs *R);                                /* 089BEF88 */
void g5_joint_rows(uint32_t W, uint32_t C, float k_scale, float h, g5_regs *R);                    /* 089BF828 */
/* 089BE460: the endpoint frame; q (x y z w), *t (the body matrix's
 * translation, a guest address), m: 4x4 floats (rows 0-2 rotation, word 3 =
 * 3, row 3 the anchor's translation; words 7, 11, 15 not written). v0. */
uint32_t g5_joint_endpoint(uint32_t J, uint32_t anchor, float q[4], uint32_t *t, float m[16], g5_regs *R);
/* 089BE238: r = conj(a) b, d its 4x3 half-product matrix. */
void g5_joint_relquat(const float a[4], const float b[4], float r[4], float d[12], g5_regs *R);
#endif
