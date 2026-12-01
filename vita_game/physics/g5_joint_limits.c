/* Fable PX group G5: 089BF828 BuildJointLimitAndDriveConstraintRows as Vita C.
 *
 * The solver rows of one joint (a configurable 6-dof joint between two body
 * parts A and B): the locked axes, the linear limit, the linear and angular
 * drives (motors / springs), the twist limit and the elliptic swing limit.
 * Each row is a 108-byte record started from the empty row at 089ED7D8 and
 * appended to the constraint workspace W (089BDB80); the rows of the joint form
 * one pair record (089BDF08 opens it, 089BDF6C pads and closes it). A joint
 * with no row gets one free row so the pair is never empty.
 *
 * Inputs: a0 W, a1 the joint record C, f12 / f13 two step scalars (f13 = h,
 * the step; f12 * f13 = k is the stiffness clamp of the soft rows).
 * The two endpoint frames (089BE460), the relative quaternion of the frames
 * and its derivative matrix (089BE238) and 089BDB80 / 089BDF08 / 089BDF6C
 * are direct C calls (g5_api.h); their results go into the original's frame
 * layout on the guest stack, which the normalised anchor separation
 * (089A4998, group G2, a C call since phase B) reads and writes.
 *
 * COP1 arithmetic in the MIPS operand order; compares as the MIPS does them
 * (c.le / c.lt false with a NaN: "!(x <= 0)" is "violated"). The registers the
 * original leaves for its caller are left the same: f0 (the swing-limit
 * temporaries), f1 = h, the odd f21-f31 of the angular drive section (scratch
 * for this compiler, compared by the shadow proof), v0 / v1 of the last row
 * append. Names: sho-rea-decomp, research/rea-native-migration. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_api.h"

void physics_reference_089BF828(void);
void psp_func_089A4998(void);

/* ---- the joint record C and its description P = C+76 ----------------------- */
#define G5L_C_DESC        76u    /* P */
#define G5L_C_END_A       80u    /* endpoint references (089BE460) */
#define G5L_C_END_B       88u
#define G5L_C_DRIVE_Q     96u    /* angular drive target orientation x y z w */
#define G5L_C_DRIVE_POS  112u    /* linear drive target position [3] */
#define G5L_C_DRIVE_VEL  124u    /* linear drive target velocity [3] */
#define G5L_C_DRIVE_W    140u    /* angular drive target velocity [3] */
#define G5L_C_SIZE       152u
#define G5L_P_ANCHOR_A     4u
#define G5L_P_ANCHOR_B    32u
#define G5L_P_LOCKED      60u    /* bits 3-5 linear x y z, bit 0 twist, bits 1-2 swing */
#define G5L_P_LIM_A       64u    /* limit flags of side A (0x38 linear, 1 twist, 6 swing) */
#define G5L_P_LIN_A       68u    /* linear limit distance A */
#define G5L_P_TWIST_A     72u    /* twist limit (half-angle sine) A */
#define G5L_P_SWING_A2    76u    /* swing cone cosines A (second, first axis) */
#define G5L_P_SWING_A1    80u
#define G5L_P_LIM_B       84u
#define G5L_P_LIN_B       88u
#define G5L_P_TWIST_B     92u
#define G5L_P_SWING_B2    96u
#define G5L_P_SWING_B1   100u
#define G5L_P_LIN_SPRING 104u    /* linear limit spring, damper (FLT_MAX: rigid) */
#define G5L_P_LIN_DAMP   108u
#define G5L_P_TWL_SPRING 116u
#define G5L_P_TWL_DAMP   120u
#define G5L_P_SWL_SPRING 128u
#define G5L_P_SWL_DAMP   132u
#define G5L_P_DRIVES     140u    /* drive flags, see g5l_build */
#define G5L_P_LDR_SPRING 144u
#define G5L_P_LDR_DAMP   148u
#define G5L_P_LDR_FMAX   152u
#define G5L_P_TDR_SPRING 156u
#define G5L_P_TDR_DAMP   160u
#define G5L_P_TDR_FMAX   164u
#define G5L_P_SDR_SPRING 168u
#define G5L_P_SDR_DAMP   172u
#define G5L_P_SDR_FMAX   176u
#define G5L_P_SIZE       180u

/* ---- a row (089BDB80's input) ----------------------------------------------- */
#define G5L_ROW_LIN_A    0u     /* jacobian: A linear, A angular, B linear, B angular */
#define G5L_ROW_ANG_A   16u
#define G5L_ROW_LIN_B   32u
#define G5L_ROW_ANG_B   48u
#define G5L_ROW_BIAS    64u     /* position error term */
#define G5L_ROW_VEL     68u     /* target velocity */
#define G5L_ROW_CFM     72u     /* soft-row terms */
#define G5L_ROW_ERP     76u
#define G5L_ROW_LO      80u     /* impulse bounds */
#define G5L_ROW_HI      84u
#define G5L_ROW_FLO     88u     /* force bounds */
#define G5L_ROW_FHI     92u
#define G5L_ROW_RELAX   96u
#define G5L_ROW_BYTES  108u
#define G5L_EMPTY_ROW  0x089ED7D8u
#define G5L_SWING_JT   0x089ED8A0u  /* jump table on the locked swing bits */

/* ---- the original's stack frame (results of the guest callees) -------------- */
#define G5L_FRAME      1120u
#define G5L_F_MAT_A     336u    /* endpoint matrices: rows of 16 bytes, translation at +48 */
#define G5L_F_MAT_B     400u
#define G5L_F_QUAT_A    528u
#define G5L_F_QUAT_B    544u
#define G5L_F_REL_Q     560u    /* relative quaternion x y z w */
#define G5L_F_REL_D     576u    /* its 4x3 derivative matrix */
#define G5L_F_TRANS_A   624u    /* pointers to the bodies' translations */
#define G5L_F_TRANS_B   628u
#define G5L_F_SEP       632u    /* anchor separation */
#define G5L_F_SEP_DIR   680u    /* its direction (089A4998) */

#define G5L_FLT_MAX   0x7F7FFFFFu
#define G5L_FLT_NMAX  0xFF7FFFFFu

typedef struct {
    uint8_t *W; uint32_t Wa;
    g5_span C, P;
    const uint8_t *tmpl;
    float h, k;              /* f13, f12 * f13 */
    uint32_t part_a, part_b; /* the endpoints' part records (0: body side absent) */
    float ra[3], rb[3];      /* anchor A relative to body A / body B */
    unsigned rows;
    g5_regs *R;              /* the registers left for the caller (NULL: none) */
} g5l_joint;

static void g5l_row_init(const g5l_joint *j, uint8_t *row) {
    if (j->tmpl) memcpy(row, j->tmpl, G5L_ROW_BYTES);
    else for (uint32_t i = 0; i < G5L_ROW_BYTES; i += 4) phys_st32(row, i, phys_r32(G5L_EMPTY_ROW + i));
}
static void g5l_append(g5l_joint *j, const uint8_t *row) { g5r_append_row(j->W, j->Wa, row, j->R); j->rows++; }
static inline void g5l_st3(uint8_t *row, uint32_t off, const float v[3]) { for (uint32_t i = 0; i < 3; i++) phys_stf(row, off + 4u * i, v[i]); }
static inline void g5l_st3neg(uint8_t *row, uint32_t off, const float v[3]) { for (uint32_t i = 0; i < 3; i++) phys_stf(row, off + 4u * i, g5_neg(v[i])); }
static inline void g5l_bounds(uint8_t *row, uint32_t lo, uint32_t hi, uint32_t flo, uint32_t fhi) {
    phys_st32(row, G5L_ROW_LO, lo); phys_st32(row, G5L_ROW_HI, hi); phys_st32(row, G5L_ROW_FLO, flo); phys_st32(row, G5L_ROW_FHI, fhi);
}
/* a lock: unbounded both ways, rigid */
static void g5l_rigid(uint8_t *row) {
    g5l_bounds(row, G5L_FLT_NMAX, G5L_FLT_MAX, G5L_FLT_NMAX, G5L_FLT_MAX);
    phys_stf(row, G5L_ROW_CFM, 0.0f); phys_stf(row, G5L_ROW_ERP, 0.0f); phys_st32(row, G5L_ROW_RELAX, 0x3F4CCCCDu);
}
/* a force bound of a drive: [-fmax, fmax] when its flag is set */
static void g5l_force_bound(const g5l_joint *j, uint8_t *row, int on, uint32_t fmax_off) {
    if (on) { const float f = g5_sldf(&j->P, fmax_off); phys_stf(row, G5L_ROW_FLO, g5_neg(f)); phys_stf(row, G5L_ROW_FHI, f); }
    else { phys_st32(row, G5L_ROW_FLO, G5L_FLT_NMAX); phys_st32(row, G5L_ROW_FHI, G5L_FLT_MAX); }
}

static inline void g5l_cross(const float a[3], const float b[3], float c[3]) {
    c[0] = g5_sub(g5_mul(a[1], b[2]), g5_mul(a[2], b[1]));
    c[1] = g5_sub(g5_mul(a[2], b[0]), g5_mul(a[0], b[2]));
    c[2] = g5_sub(g5_mul(a[0], b[1]), g5_mul(a[1], b[0]));
}
/* The rotation matrix of quaternion q (x y z w), rows as the solver stores them. */
static void g5l_quat_matrix(const float q[4], float m[3][3]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3], two = 2.0f, one = 1.0f;
    const float xx = g5_mul(x, x), yy = g5_mul(y, y), zz = g5_mul(z, z);
    const float yz = g5_mul(y, z), xz = g5_mul(x, z), xy = g5_mul(x, y);
    const float wz = g5_mul(w, z), wy = g5_mul(w, y), wx = g5_mul(w, x);
    m[0][0] = g5_sub(one, g5_mul(g5_add(yy, zz), two));
    m[0][1] = g5_mul(g5_add(xy, wz), two);
    m[0][2] = g5_mul(g5_sub(xz, wy), two);
    m[1][0] = g5_mul(g5_sub(xy, wz), two);
    m[1][1] = g5_sub(one, g5_mul(g5_add(xx, zz), two));
    m[1][2] = g5_mul(g5_add(yz, wx), two);
    m[2][0] = g5_mul(g5_add(xz, wy), two);
    m[2][1] = g5_mul(g5_sub(yz, wx), two);
    m[2][2] = g5_sub(one, g5_mul(g5_add(xx, yy), two));
}

/* The soft-row terms of a spring (stiffness at spring_off, damping after it):
 * d = h * spring + damping; none (no row) when d <= 0; else cfm = 1/d - k,
 * clamped to -0.9 k below 0.1 k, erp = h * spring / d. */
static int g5l_soft(const g5l_joint *j, uint8_t *row, uint32_t spring_off) {
    const float d = g5_add(g5_mul(j->h, g5_sldf(&j->P, spring_off)), g5_sldf(&j->P, spring_off + 4u));
    if (g5_le(d, 0.0f)) return 0;
    const float inv = g5_div(1.0f, d);
    const float cfm = g5_lt(inv, g5_mul(j->k, phys_float(0x3DCCCCCDu))) ? g5_mul(j->k, phys_float(0xBF666666u)) : g5_sub(inv, j->k);
    phys_stf(row, G5L_ROW_CFM, cfm);
    phys_stf(row, G5L_ROW_ERP, g5_mul(g5_mul(inv, j->h), g5_sldf(&j->P, spring_off)));
    phys_st32(row, G5L_ROW_RELAX, 0x3F4CCCCDu);
    return 1;
}

/* A linear row along n through the anchor: A (-n, n x ra), B (n, rb x n). */
static void g5l_linear_jacobian(const g5l_joint *j, uint8_t *row, const float n[3]) {
    float c[3];
    if (j->part_a) { g5l_st3neg(row, G5L_ROW_LIN_A, n); g5l_cross(n, j->ra, c); g5l_st3(row, G5L_ROW_ANG_A, c); }
    if (j->part_b) { g5l_st3(row, G5L_ROW_LIN_B, n); g5l_cross(j->rb, n, c); g5l_st3(row, G5L_ROW_ANG_B, c); }
}
/* An angular row: A (0, a), B (0, -a). */
static void g5l_angular_jacobian(const g5l_joint *j, uint8_t *row, const float a[3]) {
    if (j->part_a) g5l_st3(row, G5L_ROW_ANG_A, a);
    if (j->part_b) g5l_st3neg(row, G5L_ROW_ANG_B, a);
}

/* The odd f21-f31 the angular drive section leaves: f27 / f31 whenever it
 * runs (set 1), all six after the 3-axis drive or the swing drives (set 2). */
typedef struct { int set; float f21, f23, f25, f27, f29, f31; } g5l_odd;

static void g5l_build(g5l_joint *j, uint32_t sp, uint8_t *F, float *f0_out) {
    const float zero = 0.0f, one = 1.0f, two = 2.0f, half = 0.5f;
    uint8_t row[3][G5L_ROW_BYTES];
    float MA[4][3], MB[4][3];
    for (uint32_t r = 0; r < 4; r++) for (uint32_t c = 0; c < 3; c++) {
        MA[r][c] = phys_ldf(F, G5L_F_MAT_A + 16u * r + 4u * c);
        MB[r][c] = phys_ldf(F, G5L_F_MAT_B + 16u * r + 4u * c);
    }
    const float rq[4] = { phys_ldf(F, G5L_F_REL_Q), phys_ldf(F, G5L_F_REL_Q + 4u), phys_ldf(F, G5L_F_REL_Q + 8u), phys_ldf(F, G5L_F_REL_Q + 12u) };
    float D[4][3];   /* the derivative matrix: rows x, y, z, w-ish */
    for (uint32_t r = 0; r < 4; r++) for (uint32_t c = 0; c < 3; c++) D[r][c] = phys_ldf(F, G5L_F_REL_D + 12u * r + 4u * c);
    float R[3][3];   /* the relative rotation of B against A */
    g5l_quat_matrix(rq, R);
    /* the anchor separation in B's frame */
    const float sep[3] = { phys_ldf(F, G5L_F_SEP), phys_ldf(F, G5L_F_SEP + 4u), phys_ldf(F, G5L_F_SEP + 8u) };
    float err[3];
    for (uint32_t i = 0; i < 3; i++) err[i] = g5r3(sep[0], MB[i][0], sep[1], MB[i][1], sep[2], MB[i][2]);

    /* 1. locked linear axes (B's axes) */
    for (uint32_t t = 0, b = 8; t < 3; t++, b <<= 1) {
        if (!(g5_sld32(&j->P, G5L_P_LOCKED) & b)) continue;
        uint8_t *o = row[0];
        g5l_row_init(j, o);
        phys_stf(o, G5L_ROW_BIAS, g5_neg(err[t]));
        g5l_linear_jacobian(j, o, MB[t]);
        g5l_rigid(o);
        g5l_append(j, o);
    }
    /* 2. locked twist */
    if (g5_sld32(&j->P, G5L_P_LOCKED) & 1u) {
        uint8_t *o = row[0];
        g5l_row_init(j, o);
        phys_stf(o, G5L_ROW_BIAS, g5_neg(rq[0]));
        g5l_angular_jacobian(j, o, D[1]);
        g5l_rigid(o);
        g5l_append(j, o);
    }
    /* 3. locked swing axes (the original's jump table on bits 1-2) */
    {
        const uint32_t sel = g5_sld32(&j->P, G5L_P_LOCKED) & 6u;
        const uint32_t target = phys_r32(G5L_SWING_JT + sel * 4u);
        switch (target) {
        case 0x089BFDD0u: case 0x089C01DCu: break;
        case 0x089BFDD8u: case 0x089BFEF0u: {   /* one swing axis: A's x against B's y or z */
            const int y = target == 0x089BFDD8u;
            uint8_t *o = row[0]; float c[3];
            g5l_row_init(j, o);
            phys_stf(o, G5L_ROW_BIAS, y ? R[1][0] : R[2][0]);
            g5l_cross(MA[0], y ? MB[1] : MB[2], c);
            g5l_angular_jacobian(j, o, c);
            g5l_rigid(o);
            g5l_append(j, o);
            break;
        }
        case 0x089C0008u:                        /* both swing axes */
            for (uint32_t k = 0; k < 2; k++) {
                g5l_row_init(j, row[k]);
                phys_stf(row[k], G5L_ROW_BIAS, g5_neg(rq[1 + k]));
                g5l_angular_jacobian(j, row[k], D[2 + k]);
                g5l_rigid(row[k]);
            }
            g5l_append(j, row[0]); g5l_append(j, row[1]);
            break;
        default: psp_unimplemented(0x089BFDC8u, "phys g5: unexpected swing lock jump table target"); break;
        }
    }
    /* 4. linear limit: the anchors' distance past the limit of side A (2) or B (1) */
    const float dist = g2_normalize(sp + G5L_F_SEP_DIR, sp + G5L_F_SEP);   /* 089A4998; its guest entry's f0 */
    G5_F(j->R, 0, dist);
    {
        int side = 0; float over = zero;
        if (g5_sld32(&j->P, G5L_P_LIM_A) & 0x38u) {
            over = g5_sub(dist, g5_sldf(&j->P, G5L_P_LIN_A));
            if (!g5_le(over, zero)) side = 2;
        }
        if (!side && (g5_sld32(&j->P, G5L_P_LIM_B) & 0x38u)) {
            over = g5_sub(dist, g5_sldf(&j->P, G5L_P_LIN_B));
            if (!g5_le(over, zero)) side = 1;
        }
        if (side) {
            uint8_t *o = row[0];
            const float dir[3] = { phys_ldf(F, G5L_F_SEP_DIR), phys_ldf(F, G5L_F_SEP_DIR + 4u), phys_ldf(F, G5L_F_SEP_DIR + 8u) };
            float ca[3], cb[3];
            g5l_row_init(j, o);
            phys_stf(o, G5L_ROW_BIAS, g5_neg(over));
            g5l_cross(j->ra, dir, ca); g5l_cross(j->rb, dir, cb);
            if (j->part_a) { g5l_st3neg(o, G5L_ROW_LIN_A, dir); g5l_st3neg(o, G5L_ROW_ANG_A, ca); }
            if (j->part_b) { g5l_st3(o, G5L_ROW_LIN_B, dir); g5l_st3(o, G5L_ROW_ANG_B, cb); }
            /* past A's limit and also B's: a rebound of spring * (A - B) unless rigid */
            float flo = zero;
            if (side == 2 && (g5_sld32(&j->P, G5L_P_LIM_B) & 0x38u) && !g5_le(g5_sub(dist, g5_sldf(&j->P, G5L_P_LIN_B)), zero) &&
                !(g5_sldf(&j->P, G5L_P_LIN_SPRING) == phys_float(G5L_FLT_MAX)))
                flo = g5_mul(g5_sldf(&j->P, G5L_P_LIN_SPRING), g5_sub(g5_sldf(&j->P, G5L_P_LIN_A), g5_sldf(&j->P, G5L_P_LIN_B)));
            phys_stf(o, G5L_ROW_FLO, flo); phys_stf(o, G5L_ROW_LO, zero);
            phys_st32(o, G5L_ROW_FHI, G5L_FLT_MAX); phys_st32(o, G5L_ROW_HI, G5L_FLT_MAX);
            if (side == 1) { if (g5l_soft(j, o, G5L_P_LIN_SPRING)) g5l_append(j, o); }
            else { phys_st32(o, G5L_ROW_RELAX, 0x3F4CCCCDu); g5l_append(j, o); }
        }
    }
    /* 5. linear drives on the free axes: flags b (position), b << 8 (velocity),
     * b << 16 (force bound) of P+140, b = 8 << axis */
    for (uint32_t t = 0, b = 8; t < 3; t++, b <<= 1) {
        if (g5_sld32(&j->P, G5L_P_LOCKED) & b) continue;
        const uint32_t en = g5_sld32(&j->P, G5L_P_DRIVES);
        if (!(en & (b + (b << 8)))) continue;
        uint8_t *o = row[0];
        g5l_row_init(j, o);
        if (en & b) phys_stf(o, G5L_ROW_BIAS, g5_sub(g5_sldf(&j->C, G5L_C_DRIVE_POS + 4u * t), err[t]));
        if (en & (b << 8)) phys_stf(o, G5L_ROW_VEL, g5_neg(g5_sldf(&j->C, G5L_C_DRIVE_VEL + 4u * t)));
        g5l_force_bound(j, o, (en & (b << 16)) != 0, G5L_P_LDR_FMAX);
        g5l_linear_jacobian(j, o, MB[t]);
        if (g5l_soft(j, o, G5L_P_LDR_SPRING)) g5l_append(j, o);
    }
    /* 6. angular drives: flags 1 / 2 / 4 (orientation twist, swing y, z),
     * 0x100 / 0x200 / 0x400 (angular velocity), 0x10000 << i (force bound),
     * 0x07000000 (a 3-axis drive when no angle is locked). */
    g5l_odd odd = { 0, 0, 0, 0, 0, 0, 0 };
    if (g5_sld32(&j->P, G5L_P_DRIVES) & 0x707u) {
        const float qx = g5_sldf(&j->C, G5L_C_DRIVE_Q), qy = g5_sldf(&j->C, G5L_C_DRIVE_Q + 4u);
        const float qz = g5_sldf(&j->C, G5L_C_DRIVE_Q + 8u), qw = g5_sldf(&j->C, G5L_C_DRIVE_Q + 12u);
        const float w0 = g5_sldf(&j->C, G5L_C_DRIVE_W), w1 = g5_sldf(&j->C, G5L_C_DRIVE_W + 4u), w2 = g5_sldf(&j->C, G5L_C_DRIVE_W + 8u);
        /* dq = q (x) (w, 0) / 2: the target orientation's rate */
        const float dqw = g5_mul(g5_sub(g5_sub(g5_neg(g5_mul(qx, w0)), g5_mul(qy, w1)), g5_mul(qz, w2)), half);
        const float dqx = g5_mul(g5_sub(g5_add(g5_mul(qw, w0), g5_mul(qz, w1)), g5_mul(qy, w2)), half);
        const float dqy = g5_mul(g5_add(g5_sub(g5_mul(qw, w1), g5_mul(qz, w0)), g5_mul(qx, w2)), half);
        const float dqz = g5_mul(g5_add(g5_sub(g5_mul(qy, w0), g5_mul(qx, w1)), g5_mul(qw, w2)), half);
        odd.set = 1; odd.f27 = dqw; odd.f31 = dqx;
        const float r0 = rq[0], r1 = rq[1], r2 = rq[2], r3 = rq[3];
        if (!(g5_sld32(&j->P, G5L_P_LOCKED) & 7u) && (g5_sld32(&j->P, G5L_P_DRIVES) & 0x07000000u)) {
            /* the 3-axis drive: rows x, y, z of q^-1 r and its rate */
            float J[3][3];
            for (uint32_t k = 0; k < 3; k++) {
                J[0][k] = g5_sub(g5_add(g5_add(g5_mul(qx, D[0][k]), g5_mul(qw, D[1][k])), g5_mul(qz, D[2][k])), g5_mul(qy, D[3][k]));
                J[1][k] = g5_add(g5_add(g5_sub(g5_mul(qy, D[0][k]), g5_mul(qz, D[1][k])), g5_mul(qw, D[2][k])), g5_mul(qx, D[3][k]));
                J[2][k] = g5_add(g5_sub(g5_add(g5_mul(qz, D[0][k]), g5_mul(qy, D[1][k])), g5_mul(qx, D[2][k])), g5_mul(qw, D[3][k]));
            }
            const float ez_part = g5_add(g5_sub(g5_mul(r0, qy), g5_mul(r1, qx)), g5_mul(qz, r3));
            const float de_part = g5_add(g5_sub(g5_mul(r0, dqy), g5_mul(r1, dqx)), g5_mul(dqz, r3));
            const float e[3] = { g5_add(g5_add(g5_sub(g5_mul(r1, qz), g5_mul(r2, qy)), g5_mul(qx, r3)), g5_mul(r0, qw)),
                                 g5_add(g5_add(g5_sub(g5_mul(r2, qx), g5_mul(r0, qz)), g5_mul(qy, r3)), g5_mul(r1, qw)),
                                 g5_add(ez_part, g5_mul(r2, qw)) };
            const float de[3] = { g5_add(g5_add(g5_sub(g5_mul(r1, dqz), g5_mul(r2, dqy)), g5_mul(dqx, r3)), g5_mul(r0, dqw)),
                                  g5_add(g5_add(g5_sub(g5_mul(r2, dqx), g5_mul(r0, dqz)), g5_mul(dqy, r3)), g5_mul(r1, dqw)),
                                  g5_add(de_part, g5_mul(r2, dqw)) };
            odd.set = 2; odd.f21 = ez_part; odd.f23 = de_part; odd.f25 = e[0]; odd.f27 = de[2]; odd.f29 = de[1]; odd.f31 = de[0];
            const uint32_t en = g5_sld32(&j->P, G5L_P_DRIVES);
            for (uint32_t k = 0; k < 3; k++) {
                uint8_t *o = row[k];
                g5l_row_init(j, o);
                if (en & 7u) phys_stf(o, G5L_ROW_BIAS, g5_neg(e[k]));
                if (en & 0x700u) phys_stf(o, G5L_ROW_VEL, de[k]);
                g5l_force_bound(j, o, (en & 0x70000u) != 0, G5L_P_SDR_FMAX);
                phys_stf(o, G5L_ROW_LO, zero); phys_stf(o, G5L_ROW_HI, zero);
                g5l_angular_jacobian(j, o, J[k]);
            }
            if (g5l_soft(j, row[0], G5L_P_SDR_SPRING)) {
                for (uint32_t k = 1; k < 3; k++) {
                    phys_st32(row[k], G5L_ROW_CFM, phys_ld32(row[0], G5L_ROW_CFM));
                    phys_st32(row[k], G5L_ROW_ERP, phys_ld32(row[0], G5L_ROW_ERP));
                    phys_st32(row[k], G5L_ROW_RELAX, 0x3F4CCCCDu);
                }
                g5l_append(j, row[0]); g5l_append(j, row[1]); g5l_append(j, row[2]);
            }
        } else {
            /* twist drive (about A's x) */
            if (!(g5_sld32(&j->P, G5L_P_LOCKED) & 1u) && (g5_sld32(&j->P, G5L_P_DRIVES) & 0x101u)) {
                const float a = g5_div(one, phys_fsqrt(g5_mul(g5_add(R[0][0], one), half)));
                const float b = g5_div(one, phys_fsqrt(g5_add(g5_mul(qw, qw), g5_mul(qx, qx))));
                const float ab = g5_mul(b, a);
                const float c = g5_mul(ab, g5_sub(g5_mul(qw, r3), g5_mul(qx, r0)));
                uint8_t *o = row[0];
                g5l_row_init(j, o);
                if (g5_sld32(&j->P, G5L_P_DRIVES) & 1u)
                    phys_stf(o, G5L_ROW_BIAS, g5_mul(ab, g5_add(g5_mul(qx, r3), g5_mul(qw, r0))));
                if (g5_sld32(&j->P, G5L_P_DRIVES) & 0x100u)
                    phys_stf(o, G5L_ROW_VEL, g5_neg(g5_mul(g5_mul(b, c), g5_sub(g5_mul(qw, dqx), g5_mul(qx, dqw)))));
                g5l_force_bound(j, o, (g5_sld32(&j->P, G5L_P_DRIVES) & 0x10000u) != 0, G5L_P_TDR_FMAX);
                const float ac = g5_mul(a, c), u = g5_mul(ac, r0), v = g5_mul(ac, r3);
                float jac[3];
                for (uint32_t k = 0; k < 3; k++) jac[k] = g5_add(g5_mul(u, D[0][k]), g5_neg(g5_mul(v, D[1][k])));
                phys_stf(o, G5L_ROW_LO, zero); phys_stf(o, G5L_ROW_HI, zero);
                g5l_angular_jacobian(j, o, jac);
                if (g5l_soft(j, o, G5L_P_TDR_SPRING)) g5l_append(j, o);
            }
            /* swing drives (about B's y and z), on the swing axes not locked */
            const uint32_t free_axes = ~g5_sld32(&j->P, G5L_P_LOCKED) | 0xFFFFFFF9u;
            if (free_axes && (g5_sld32(&j->P, G5L_P_DRIVES) & 0x606u)) {
                const float a1 = g5_add(R[0][0], one), g4 = g5_mul(g5_add(g5_mul(qw, qw), g5_mul(qx, qx)), 4.0f);
                const float c = g5_mul(a1, two), r3_ = g5_add(R[0][0], 3.0f), h2 = g5_mul(g4, half);
                const float sc = phys_fsqrt(c), sg = phys_fsqrt(g4);
                const float den_a = g5_mul(a1, g5_add(g5_mul(c, two), g5_mul(r3_, sc)));
                const float den_g = g5_mul(h2, g5_add(g5_mul(g4, two), g5_mul(g5_add(h2, two), sg)));
                const float ia = g5_div(one, g5_add(a1, sc));          /* f10 */
                float ig = g5_div(one, g5_add(h2, sg));                /* f29 */
                const float ka = g5_div(g5_add(sc, one), den_a);       /* f28 */
                const float kg = g5_div(g5_add(sg, one), den_g);       /* f20 */
                const float qt[4] = { qx, qy, qz, qw };
                float T[3][3]; g5l_quat_matrix(qt, T);
                const float wt[3] = { w0, w1, w2 };
                float wxt[3], X0[3], X1[3], X2[3];
                g5l_cross(wt, T[0], wxt);
                g5l_cross(MA[0], MB[0], X0); g5l_cross(MA[0], MB[1], X1); g5l_cross(MA[0], MB[2], X2);
                odd.set = 2; odd.f27 = c; odd.f31 = wxt[0]; odd.f29 = ig; odd.f25 = X2[0]; odd.f23 = X2[1]; odd.f21 = X2[2];
                const float eps = phys_float(0x3C23D70Au);   /* 0.01 */
                for (uint32_t ax = 1; ax < 3; ax++) {        /* 1: y, 2: z */
                    if (!(free_axes & (1u << ax)) || g5_le(c, eps)) continue;
                    const uint32_t en_pos = 1u << ax, en_vel = 0x100u << ax, en_f = 0x10000u << ax;
                    uint8_t *o = row[0];
                    g5l_row_init(j, o);
                    if (g5_sld32(&j->P, G5L_P_DRIVES) & en_pos)
                        phys_stf(o, G5L_ROW_BIAS, g5_sub(g5_mul(R[ax][0], ia), g5_mul(T[0][ax], ig)));
                    const float wcomp = ax == 1 ? wxt[1] : wxt[2];
                    const float vel = g5_sub(g5_mul(wcomp, ig), g5_mul(g5_mul(wxt[0], T[0][ax]), kg));
                    if (ax == 2) odd.f29 = vel;
                    if (g5_sld32(&j->P, G5L_P_DRIVES) & en_vel) phys_stf(o, G5L_ROW_VEL, vel);
                    const float s = g5_mul(R[ax][0], ka);
                    const float *X = ax == 1 ? X1 : X2;
                    float jac[3];
                    for (uint32_t k = 0; k < 3; k++) jac[k] = g5_add(g5_mul(X[k], ia), g5_mul(s, X0[k]));
                    if (ax == 2) { odd.f25 = jac[0]; odd.f23 = jac[1]; odd.f21 = jac[2]; }
                    g5l_angular_jacobian(j, o, jac);
                    g5l_force_bound(j, o, (g5_sld32(&j->P, G5L_P_DRIVES) & en_f) != 0, G5L_P_SDR_FMAX);
                    phys_stf(o, G5L_ROW_LO, zero); phys_stf(o, G5L_ROW_HI, zero);
                    if (g5l_soft(j, o, G5L_P_SDR_SPRING)) g5l_append(j, o);
                }
            }
        }
    }
    /* 7. twist limit: past the cone of side A (2) or B (1) */
    {
        const float sa = g5_mul(g5_sldf(&j->P, G5L_P_TWIST_A), g5_sldf(&j->P, G5L_P_TWIST_A));
        const float sb = g5_mul(g5_sldf(&j->P, G5L_P_TWIST_B), g5_sldf(&j->P, G5L_P_TWIST_B));
        int side = 0; float over = zero;
        if (g5_sld32(&j->P, G5L_P_LIM_A) & 1u) {
            over = g5_sub(g5_mul(g5_mul(sa, rq[0]), rq[0]), g5_mul(g5_mul(g5_sub(one, sa), rq[3]), rq[3]));
            if (!g5_le(over, zero)) side = 2;
        }
        if (!side && (g5_sld32(&j->P, G5L_P_LIM_B) & 1u)) {
            over = g5_sub(g5_mul(g5_mul(sb, rq[0]), rq[0]), g5_mul(g5_mul(g5_sub(one, sb), rq[3]), rq[3]));
            if (!g5_le(over, zero)) side = 1;
        }
        if (side) {
            const float s2 = side == 2 ? sa : sb;
            const float k1 = g5_mul(g5_mul(g5_sub(one, s2), two), rq[3]), k2 = g5_mul(g5_mul(s2, -2.0f), rq[0]);
            float jac[3];
            for (uint32_t k = 0; k < 3; k++) jac[k] = g5_add(g5_mul(k1, D[0][k]), g5_mul(k2, D[1][k]));
            uint8_t *o = row[0];
            g5l_row_init(j, o);
            phys_stf(o, G5L_ROW_BIAS, over);
            g5l_angular_jacobian(j, o, jac);
            phys_stf(o, G5L_ROW_FHI, zero); phys_st32(o, G5L_ROW_FLO, G5L_FLT_NMAX);
            if (side == 1) {
                if (g5l_soft(j, o, G5L_P_TWL_SPRING)) { phys_stf(o, G5L_ROW_LO, zero); phys_stf(o, G5L_ROW_HI, zero); g5l_append(j, o); }
            } else {
                phys_stf(o, G5L_ROW_HI, zero); phys_st32(o, G5L_ROW_LO, G5L_FLT_NMAX); phys_st32(o, G5L_ROW_RELAX, 0x3F4CCCCDu);
                g5l_append(j, o);
            }
        }
    }
    /* 8. swing limit: the elliptic cone of side A (2) or B (1) (cone cosines
     * capped below 1, as 089BEA94 counts it) */
    {
        const float cap = phys_float(0x3F7FFFEFu);
        float cb2 = g5_sldf(&j->P, G5L_P_SWING_B2), cb1 = g5_sldf(&j->P, G5L_P_SWING_B1);
        float ca2 = g5_sldf(&j->P, G5L_P_SWING_A2), ca1 = g5_sldf(&j->P, G5L_P_SWING_A1);
        if (!g5_lt(cb2, cap)) cb2 = cap;
        if (!g5_lt(cb1, cap)) cb1 = cap;
        if (!g5_lt(ca2, cap)) ca2 = cap;
        if (!g5_lt(ca1, cap)) ca1 = cap;
        const float sy = R[1][0], sz = R[2][0];
        const float ea2 = g5_div(g5_mul(sy, g5_add(ca2, one)), g5_sub(one, ca2));
        const float ea1 = g5_div(g5_mul(sz, g5_add(ca1, one)), g5_sub(one, ca1));
        const float eb1 = g5_div(g5_mul(sz, g5_add(cb1, one)), g5_sub(one, cb1));
        const float eb2 = g5_div(g5_mul(sy, g5_add(cb2, one)), g5_sub(one, cb2));
        const float s = phys_fsqrt(g5_add(g5_mul(rq[3], rq[3]), g5_mul(rq[0], rq[0])));
        const float q = phys_fsqrt(g5_add(g5_mul(rq[1], rq[1]), g5_mul(rq[2], rq[2])));
        const float inv1 = g5_div(one, g5_add(s, one));
        const float kk = g5_mul(g5_mul(s, two), g5_add(s, one)), k2 = g5_mul(kk, kk);
        const float qq = g5_mul(g5_mul(q, two), s);
        const float lim_a = g5_add(g5_mul(sy, ea2), g5_mul(sz, ea1));
        const float lim_b = g5_add(g5_mul(sy, eb2), g5_mul(sz, eb1));
        int side = 0; float ilim = zero, sq = zero, over = zero;
        if ((g5_sld32(&j->P, G5L_P_LIM_A) & 6u) && g5_lt(k2, lim_a)) {
            side = 2; ilim = g5_div(one, lim_a); sq = phys_fsqrt(ilim);
            over = g5_sub(g5_mul(inv1, q), g5_mul(qq, sq));
        } else if ((g5_sld32(&j->P, G5L_P_LIM_B) & 6u) && g5_lt(k2, lim_b)) {
            side = 1; ilim = g5_div(one, lim_b); sq = phys_fsqrt(ilim);
            over = g5_sub(g5_mul(inv1, q), g5_mul(qq, sq));
        }
        *f0_out = lim_a;
        if (side) {
            const float ey = side == 2 ? ea2 : eb2, ez = side == 2 ? ea1 : eb1;
            const float t = g5_div(g5_sub(g5_mul(R[0][0], sq), g5_mul(inv1, half)), qq);
            const float u = g5_mul(g5_mul(ilim, qq), sq), a = g5_mul(ey, u), b = g5_mul(ez, u);
            float V[3], jac[3];
            for (uint32_t k = 0; k < 3; k++) V[k] = g5_add(g5_add(g5_mul(MB[0][k], t), g5_mul(a, MB[1][k])), g5_mul(b, MB[2][k]));
            g5l_cross(V, MA[0], jac);
            *f0_out = g5_mul(V[2], MA[0][1]);
            uint8_t *o = row[0];
            g5l_row_init(j, o);
            phys_stf(o, G5L_ROW_BIAS, g5_neg(over));
            g5l_angular_jacobian(j, o, jac);
            phys_stf(o, G5L_ROW_FLO, zero); phys_st32(o, G5L_ROW_FHI, G5L_FLT_MAX);
            if (side == 1) {
                if (g5l_soft(j, o, G5L_P_SWL_SPRING)) { phys_stf(o, G5L_ROW_LO, zero); phys_stf(o, G5L_ROW_HI, zero); g5l_append(j, o); }
            } else {
                phys_stf(o, G5L_ROW_LO, zero); phys_st32(o, G5L_ROW_HI, G5L_FLT_MAX); phys_st32(o, G5L_ROW_RELAX, 0x3F4CCCCDu);
                g5l_append(j, o);
            }
        }
    }
    /* 9. a joint with no row: one free row */
    if (!j->rows) {
        uint8_t *o = row[0];
        g5l_row_init(j, o);
        g5l_bounds(o, 0u, 0u, G5L_FLT_NMAX, G5L_FLT_MAX);
        phys_st32(o, G5L_ROW_RELAX, 0u);
        g5r_append_row(j->W, j->Wa, o, j->R);
    }
    g5r_close_pair(j->W, j->Wa, j->R);
    if (odd.set) { G5_F(j->R, 27, odd.f27); G5_F(j->R, 31, odd.f31); }
    if (odd.set == 2) { G5_F(j->R, 21, odd.f21); G5_F(j->R, 23, odd.f23); G5_F(j->R, 25, odd.f25); G5_F(j->R, 29, odd.f29); }
}

/* 089BE460's outputs where the original's frame holds them */
static void g5l_put_endpoint(uint8_t *F, uint32_t fq, uint32_t ft, uint32_t fm, const float q[4], uint32_t t, const float m[16]) {
    for (uint32_t i = 0; i < 4; i++) phys_stf(F, fq + 4u * i, q[i]);
    phys_st32(F, ft, t);
    for (uint32_t i = 0; i < 15; i++) if (i != 7 && i != 11) phys_stf(F, fm + 4u * i, m[i]);
}

void g5_joint_rows(uint32_t Wa, uint32_t C, float k_scale, float h, g5_regs *R) {
    g5l_joint j;
    memset(&j, 0, sizeof j);
    j.R = R;
    j.W = phys_map(Wa, G5W_SIZE); j.Wa = Wa;
    const uint32_t sp = PSP_ - G5L_FRAME;
    uint8_t *F = phys_map(sp, G5L_FRAME);
    if (!j.W || !F || !g5_span_map(&j.C, C, G5L_C_SIZE)) {
        g5_regs_flush(R); PA0 = Wa; PA1 = C; PF(12) = k_scale; PF(13) = h; physics_reference_089BF828(); return;
    }
    phys_stack_push(G5L_FRAME);
    j.h = h; j.k = g5_mul(k_scale, h);
    j.tmpl = phys_map(G5L_EMPTY_ROW, G5L_ROW_BYTES);
    /* the endpoint frames (089BE460): quaternion, body translation pointer, matrix */
    {
        float q[4], m[16]; uint32_t t;
        j.part_a = g5_joint_endpoint(C + G5L_C_END_A, g5_sld32(&j.C, G5L_C_DESC) + G5L_P_ANCHOR_A, q, &t, m, R);
        g5l_put_endpoint(F, G5L_F_QUAT_A, G5L_F_TRANS_A, G5L_F_MAT_A, q, t, m);
        j.part_b = g5_joint_endpoint(C + G5L_C_END_B, g5_sld32(&j.C, G5L_C_DESC) + G5L_P_ANCHOR_B, q, &t, m, R);
        g5l_put_endpoint(F, G5L_F_QUAT_B, G5L_F_TRANS_B, G5L_F_MAT_B, q, t, m);
    }
    /* the anchor (A's frame origin) against both bodies and against B's frame */
    const uint32_t ta = phys_ld32(F, G5L_F_TRANS_A), tb = phys_ld32(F, G5L_F_TRANS_B);
    const float px = phys_ldf(F, G5L_F_MAT_A + 48u), py = phys_ldf(F, G5L_F_MAT_A + 52u), pz = phys_ldf(F, G5L_F_MAT_A + 56u);
    j.ra[0] = g5_sub(px, phys_rf(ta)); j.ra[1] = g5_sub(py, phys_rf(ta + 4u)); j.ra[2] = g5_sub(pz, phys_rf(ta + 8u));
    j.rb[0] = g5_sub(px, phys_rf(tb)); j.rb[1] = g5_sub(py, phys_rf(tb + 4u)); j.rb[2] = g5_sub(pz, phys_rf(tb + 8u));
    phys_stf(F, G5L_F_SEP, g5_sub(px, phys_ldf(F, G5L_F_MAT_B + 48u)));
    phys_stf(F, G5L_F_SEP + 4u, g5_sub(py, phys_ldf(F, G5L_F_MAT_B + 52u)));
    phys_stf(F, G5L_F_SEP + 8u, g5_sub(pz, phys_ldf(F, G5L_F_MAT_B + 56u)));
    phys_dirty(sp + G5L_F_SEP, 12);
    g5r_begin_pair(j.W, Wa, j.part_a, j.part_b);
    /* the relative orientation (089BE238) */
    {
        float a[4], b[4], r[4], d[12];
        for (uint32_t i = 0; i < 4; i++) { a[i] = phys_ldf(F, G5L_F_QUAT_A + 4u * i); b[i] = phys_ldf(F, G5L_F_QUAT_B + 4u * i); }
        g5_joint_relquat(a, b, r, d, R);
        for (uint32_t i = 0; i < 4; i++) phys_stf(F, G5L_F_REL_Q + 4u * i, r[i]);
        for (uint32_t i = 0; i < 12; i++) phys_stf(F, G5L_F_REL_D + 4u * i, d[i]);
    }
    if (!g5_span_map(&j.P, g5_sld32(&j.C, G5L_C_DESC), G5L_P_SIZE)) { j.P.base = g5_sld32(&j.C, G5L_C_DESC); j.P.size = 0; }
    float f0 = 0.0f;
    g5l_build(&j, sp, F, &f0);
    G5_F(R, 0, f0); G5_F(R, 1, h);
    phys_stack_pop(G5L_FRAME);
}

PHYS_ENTRY(089BF828) {
    g5_regs R = G5_REGS_INIT;
    g5_joint_rows(PA0, PA1, PF(12), PF(13), &R);
    g5_regs_flush(&R);
}
