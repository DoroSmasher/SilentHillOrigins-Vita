/* Fable PX group G5: the constraint workspace helpers shared by
 * g5_rows.c, g5_contact.c and g5_joint_limits.c (defined in g5_rows.c). */
#ifndef G5_ROWS_H
#define G5_ROWS_H
#include "g5_common.h"

/* ---- the constraint workspace W (089BDDD8 clears it) ----------------------
 * Row streams in lanes of four: a row's quad q = (base + count) >> 2, lane
 * = (base + count) & 3. */
#define G5W_ROWBLK   0u     /* 256-byte quads, 64 bytes per lane: jacobian rows */
#define G5W_LANE_A   16u
#define G5W_LANE_B   28u
#define G5W_LANE_C   40u
#define G5W_LANE_D   52u
#define G5W_LANE_E   64u
#define G5W_LANE_F   76u
#define G5W_LANE_G   88u
#define G5W_LANE_H   100u
#define G5W_LANE_I   136u
#define G5W_LANE_J   148u
#define G5W_PAIRS    172u   /* [pair] two words: the two bodies' indices (-1: none) */
#define G5W_PAIRCNT  184u   /* [pair] rows so far */
#define G5W_NPAIR    188u
#define G5W_PAIR     248u   /* the open pair */
#define G5W_ROWBASE  264u
#define G5W_SIZE     268u

/* W mapped (G5W_SIZE) at Wa; R records the registers (NULL: none). */
void g5r_append_row(uint8_t *W, uint32_t Wa, const uint8_t *row, g5_regs *R);
void g5r_begin_pair(uint8_t *W, uint32_t Wa, uint32_t a, uint32_t b);
void g5r_close_pair(uint8_t *W, uint32_t Wa, g5_regs *R);
void g5r_pair_jacobian(uint8_t *o, const float n[3], const float ra[3], const float rb[3], int a_on, int b_on);
#endif
