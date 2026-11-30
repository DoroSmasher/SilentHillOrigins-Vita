/* Fable PX G3 (2026-11-01): the C entry points of the G3 functions that other
 * groups call, so a ported caller calls them directly instead of through the
 * guest ABI (phys_call / PHYS_GUEST). Arguments are what the MIPS gets in
 * a0-a3, t0-t3 and f12-f15, in that order; guest pointers are uint32_t.
 * Results are the MIPS's v0 / f0. The C forms leave the guest registers that
 * no direct caller reads (the s0-s7 / f20-f26 the axis family changes for
 * 089B0428, f0/f1 of the polygon leaves) alone; the PHYS_ENTRY points still
 * produce them for guest callers. Everything else (memory, v0/v1, hi/lo,
 * VFPU registers where the MIPS leaves them) is as the entries do it. */
#ifndef G3_API_H
#define G3_API_H
#include "phys_common.h"

/* solver kernels (G2's 089A7D1C / 089A7A60) */
void g3_acc_rows(uint32_t acc, uint32_t b, uint32_t rows);                      /* 089A7C80 */
void g3_scale_rotate(uint32_t m, uint32_t r);                                   /* 089A7914 */
void g3_iterate_lanes(uint32_t a, uint32_t b, uint32_t ctx);                    /* 089A84F0 */
/* pairs and contacts (G2's 089A0944 / 089A2420 / 089A0A1C / 089A3328, G4) */
uint32_t g3_batch_pairs(uint32_t w, uint32_t pairs, uint32_t npairs, uint32_t out, uint32_t room);   /* 089AA488 */
uint32_t g3_pair_support(uint32_t pair, uint32_t c);                            /* 089AA878 */
uint32_t g3_append_pair(uint32_t s, uint32_t w, uint32_t pair, float margin);   /* 089AA940 */
uint32_t g3_selected_entry(uint32_t a0);                                        /* 089AAEC4 */
uint32_t g3_island_pass(uint32_t w);                                            /* 089AF68C */
uint32_t g3_collect_and_process(uint32_t w, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2); /* 089AF28C */
/* axis selection and polygon leaves (G4) */
float g3_axis_face_b_c(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist);   /* 089AF8F4 */
float g3_axis_face_a_c(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist);   /* 089AF9EC */
float g3_best_axis_c(uint32_t pair, uint32_t axis, uint32_t dist);                    /* 089AFDB0 */
uint32_t g3_project_on_segment(float tmin, float tmax, uint32_t p, uint32_t d, uint32_t q, uint32_t out, float *f0, float *f1); /* 089AF70C */
uint32_t g3_violated_endpoint(uint32_t out, float v, float s, float lo, float hi);    /* 089AF7F0 */
/* 089AFBEC: *cnt points of 16 bytes at pts; d = the plane offset (f12).
 * f0/f1: the MIPS's f0/f1 (pass PF(0)/PF(1) in to keep them when no
 * distance test runs, or any scratch when the caller does not need them). */
uint32_t g3_append_point(uint32_t cnt, uint32_t pts, uint32_t pt, uint32_t nrm, float d, float *f0, float *f1);
#endif
