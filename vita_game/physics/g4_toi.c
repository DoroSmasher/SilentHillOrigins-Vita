/* Fable PX, group G4: continuous contact -- advancing moving shape pairs to
 * their time of impact (STATUS_g4.md).
 *
 *  089B9308 ProcessMovingCandidatePairsAtBNineThreeZeroEight
 *  089B866C AdvanceMovingShapePairToContactAtBEightSixSixC
 *
 * A moving part has a simulation record (part list +4 of the body's parts:
 * {set, index}); the set holds positions (+0, 64-byte frames, position at
 * +48), quaternions (+16, 16 bytes), velocities (+8 of the set's +16: linear
 * +0, angular +16, 32 bytes). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_contact.h"

void physics_reference_089B9308(void), physics_reference_089B866C(void);

/* The frame of 089B866C (offsets as in the MIPS frame). */
#define TF_DIR 16u      /* normalised centre difference */
#define TF_DIFF 28u     /* centre difference */
#define TF_GAP 40u
#define TF_SPHERE_A 68u /* bounding sphere: centre, radius */
#define TF_SPHERE_B 84u
#define TF_FLAG_A 100u
#define TF_FLAG_B 104u
#define TF_POLY 108u
#define TF_VEL_A 364u
#define TF_VEL_B 376u
#define TF_NEG_A 416u
#define TF_NEG_B 504u
#define TF_FRAME 528u

/* The body frame of a moving part at its pose advanced by t (089C23EC, g6),
 * then the part's pose restored: rotation from the quaternion, the position,
 * the part's offset (0899324C, g1) and the shape's own matrix (08991F8C, g1).
 * sphere_off receives the advanced position. */
static void g4toi_pose(uint32_t obj, uint32_t rec, float t, g4_frame *f, uint32_t sphere_off, uint32_t neg_off,
                       uint32_t ret_adv, uint32_t ret_off, uint32_t ret_mat){
    const uint32_t set = phys_r32(phys_r32(rec) + 16u), idx = phys_r32(rec + 4u);
    const uint32_t xf = phys_r32(obj + 16u);
    const uint32_t qa = phys_r32(set + 16u) + 16u * idx, pa = phys_r32(set) + 64u * idx + 48u;
    uint32_t qs[4], ps[3];
    for (int k = 0; k < 4; k++) qs[k] = phys_r32(qa + 4u * k);
    for (int k = 0; k < 3; k++) ps[k] = phys_r32(pa + 4u * k);
    if (!(t <= 0.0f)) {
        (void)ret_adv;
        g6_advance_body(set, idx, t);
    }
    for (uint32_t k = 0; k < 12u; k += 4u) g4_ws(f, sphere_off + k, phys_r32(pa + k));
    const float x = phys_rf(qa), y = phys_rf(qa + 4u), z = phys_rf(qa + 8u), w = phys_rf(qa + 12u);
    const float s = g4_div(2.0f, g4_add(g4_add(g4_add(g4_mul(x, x), g4_mul(y, y)), g4_mul(z, z)), g4_mul(w, w)));
    const float xs = g4_mul(x, s), ys = g4_mul(y, s), zs = g4_mul(z, s);
    const float xsw = g4_mul(xs, w), ysw = g4_mul(ys, w), zsw = g4_mul(zs, w);
    const float yys = g4_mul(y, ys), zzs = g4_mul(z, zs), xxs = g4_mul(x, xs), yzs = g4_mul(y, zs), xys = g4_mul(x, ys), zxs = g4_mul(z, xs);
    uint8_t *M = g4_map(xf, 64, 0x089B866Cu);
    phys_stf(M, 0, g4_sub(1.0f, g4_add(yys, zzs)));
    phys_stf(M, 20, g4_sub(1.0f, g4_add(xxs, zzs)));
    phys_stf(M, 4, g4_add(xys, zsw));
    phys_stf(M, 16, g4_sub(xys, zsw));
    phys_stf(M, 8, g4_sub(zxs, ysw));
    phys_stf(M, 32, g4_add(zxs, ysw));
    phys_stf(M, 24, g4_add(yzs, xsw));
    phys_stf(M, 36, g4_sub(yzs, xsw));
    phys_stf(M, 40, g4_sub(1.0f, g4_add(xxs, yys)));
    phys_stf(M, 48, 0.0f); phys_stf(M, 52, 0.0f); phys_stf(M, 56, 0.0f);
    phys_st32(M, 12, 3);
    for (uint32_t k = 0; k < 12u; k += 4u) phys_st32(M, 48u + k, phys_r32(pa + k));
    g4_dirty(xf, 64);
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(f, neg_off + k, phys_fneg(phys_rf(rec + 8u + k)));
    (void)ret_off; (void)ret_mat;
    g1_matrix_translate(xf, f->addr + neg_off, 1);
    const uint32_t shape = phys_r32(obj + 8u);
    if (!(phys_r32(phys_r32(shape + 92u) + 64u) & 2u)) {
        g1_matrix_transform(xf, shape, 1);
    }
    for (int k = 0; k < 4; k++) phys_w32(qa + 4u * k, qs[k]);
    for (int k = 0; k < 3; k++) phys_w32(pa + 4u * k, ps[k]);
}

/* the simulation record and the velocity record of a moving part */
static uint32_t g4toi_rec(uint32_t obj){
    const uint32_t body = phys_r32(obj), part = phys_ld16(g4_map(obj + 4u, 2, 0x089B866Cu), 0);
    return phys_r32(phys_r32(body + 16u) + 12u * part + 4u);
}
static uint32_t g4toi_vel(uint32_t rec){ return phys_r32(phys_r32(phys_r32(rec) + 16u) + 8u) + 32u * phys_r32(rec + 4u); }
static float g4toi_len(uint32_t v){
    const float x = phys_rf(v), y = phys_rf(v + 4u), z = phys_rf(v + 8u);
    return phys_fsqrt(g4_add(g4_add(g4_mul(x, x), g4_mul(y, y)), g4_mul(z, z)));
}

/* ---- 089B866C (world, pair {A, B}, tA, tB) -----------------------------------
 * Conservative advancement of a pair of which at least one moves (tA/tB:
 * that part's remaining time, or null for a static one): from the bounding
 * spheres the first time they can touch, then up to 5 steps: both poses at t,
 * the pair's features (089AA940, g3) and contact polygon (089B0C3C), the
 * closing speed at each point (089B85BC) giving the next step, bounded by the
 * rotation limit pi/4 / (|wA| + |wB|). On contact within the remaining time,
 * stores t into tA/tB where smaller and returns 1. Leaves f21 = the A-plane's
 * z (+8 of the record) when it tested a closing point. */
uint32_t g4_advance_pair(uint32_t world, uint32_t pair, uint32_t ta, uint32_t tb){
    g4_saved keep; g4_save(&keep);
    uint32_t ret = 0;
    const uint32_t objA = phys_r32(pair), shA = phys_r32(objA + 8u);
    PA0 = shA; g4_indirect(phys_r32(phys_r32(shA + 92u) + 36u), 0x089B86DCu);
    const float ext = g4_add(psp_cpu.f[0], g4_mul(phys_rf(shA + 76u), 2.0f));
    const uint32_t shB = phys_r32(phys_r32(pair + 4u) + 8u);
    PA0 = shB; g4_indirect(phys_r32(phys_r32(shB + 92u) + 36u), 0x089B870Cu);
    const float tot = g4_add(g4_add(psp_cpu.f[0], g4_mul(phys_rf(phys_r32(phys_r32(pair + 4u) + 8u) + 76u), 2.0f)), ext);
    const float tmin = g4_mul(phys_rf(world + 36u), phys_rf(world));
    const uint32_t q = world + 892u;
    const float margin = g4_mul(tot, phys_rf(world + 40u));
    g4_frame f = g4_frame_open(TF_FRAME, 0x089B866Cu);
    uint32_t recA = 0, velA = 0, recB = 0, velB = 0;
    float tmax = 0.0f, wA = 0.0f, wB = 0.0f, vx, vy, vz, vv;
    if (!ta) {
        g1_query_point(phys_r32(objA + 8u), phys_r32(objA + 16u), f.addr + TF_SPHERE_A);
        tmax = phys_rf(tb);
    } else {
        recA = g4toi_rec(objA); velA = g4toi_vel(recA);
        wA = g4toi_len(velA + 16u);
        g2_part_bounding_sphere(phys_r32(objA), phys_ld16(g4_map(objA + 4u, 2, 0x089B866Cu), 0), f.addr + TF_SPHERE_A);
    }
    const uint32_t objB = phys_r32(pair + 4u);
    if (!tb) {
        g1_query_point(phys_r32(objB + 8u), phys_r32(objB + 16u), f.addr + TF_SPHERE_B);
        vx = phys_rf(velA); vy = phys_rf(velA + 4u); vz = phys_rf(velA + 8u);
        tmax = phys_rf(ta);
        vv = g4_add(g4_add(g4_mul(vx, vx), g4_mul(vy, vy)), g4_mul(vz, vz));
    } else {
        recB = g4toi_rec(objB); velB = g4toi_vel(recB);
        wB = g4toi_len(velB + 16u);
        g2_part_bounding_sphere(phys_r32(objB), phys_ld16(g4_map(objB + 4u, 2, 0x089B866Cu), 0), f.addr + TF_SPHERE_B);
        const float bx = phys_rf(velB), by = phys_rf(velB + 4u), bz = phys_rf(velB + 8u);
        if (!ta) {
            vx = phys_fneg(bx); vy = phys_fneg(by); vz = phys_fneg(bz);
        } else {
            const float a = phys_rf(ta), b = phys_rf(tb);
            tmax = a <= b ? a : b;
            vx = g4_sub(phys_rf(velA), bx); vy = g4_sub(phys_rf(velA + 4u), by); vz = g4_sub(phys_rf(velA + 8u), bz);
        }
        vv = g4_add(g4_add(g4_mul(vx, vx), g4_mul(vy, vy)), g4_mul(vz, vz));
    }
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, TF_DIFF + k, g4_sub(g4_fl(&f, TF_SPHERE_A + k), g4_fl(&f, TF_SPHERE_B + k)));
    const float r0 = g4_add(g4_fl(&f, TF_SPHERE_A + 12u), g4_fl(&f, TF_SPHERE_B + 12u));
    const float dist = g2_normalize(f.addr + TF_DIR, f.addr + TF_DIFF);
    const float R = g4_add(r0, g4_mul(margin, 2.0f));
    const float speed = phys_fsqrt(vv);
    float t = 0.0f;
    if (!(dist <= R)) {
        /* the spheres meet at the smaller root of |d + v t| = R */
        const float b = g4_add(g4_add(g4_mul(g4_fl(&f, TF_DIFF), vx), g4_mul(g4_fl(&f, TF_DIFF + 4u), vy)), g4_mul(g4_fl(&f, TF_DIFF + 8u), vz));
        const float c0 = g4_mul(g4_add(dist, R), g4_sub(dist, R));
        if (!(b <= phys_float(0xB58637BDu))) goto out;
        const float c = g4_mul(vv, c0), b2 = g4_mul(b, b);
        if (!(c <= b2)) goto out;
        t = g4_div(g4_sub(phys_fneg(b), phys_fsqrt(g4_sub(b2, c))), vv);
    }
    if (!(tmin <= t)) t = tmin;
    const float wsum = g4_add(wA, wB);
    const float step_max = wsum <= phys_float(0x00800000u) ? G4_FLT_MAX : g4_div(phys_float(0x3F490FDBu), wsum);
    if (tmax <= t) goto out;
    const float lin = g4_add(speed, g4_add(g4_mul(g4_fl(&f, TF_SPHERE_A + 12u), wA), g4_mul(g4_fl(&f, TF_SPHERE_B + 12u), wB)));
    const float rsA = phys_rf(phys_r32(phys_r32(pair) + 8u) + 76u), rsB = phys_rf(phys_r32(phys_r32(pair + 4u) + 8u) + 76u);
    const float dr = g4_sub(rsB, rsA), rsum = g4_add(rsB, rsA);
    const float back = g4_mul(margin, -2.0f);
    for (uint32_t iter = 0;; ) {
        if (recA) g4toi_pose(phys_r32(pair), recA, t, &f, TF_SPHERE_A, TF_NEG_A, 0x089B8BF4u, 0x089B8D50u, 0x089B8D74u);
        if (recB) g4toi_pose(phys_r32(pair + 4u), recB, t, &f, TF_SPHERE_B, TF_NEG_B, 0x089B8E24u, 0x089B8F80u, 0x089B8FA4u);
        phys_w32(q + 48u, 0); phys_w32(q + 60u, 0);
        if (!g3_append_pair(q, world, pair, g4_mul(g4_sub(tmax, t), lin))) goto out;
        const uint32_t rec = phys_r32(q + 44u);
        g4_fs(&f, TF_GAP, g4_add(phys_rf(rec + 272u), rsum));
        const uint32_t cnt = g4_contact_polygon(dr, phys_rf(rec + 268u), phys_r32(rec + 80u), phys_ld16(g4_map(rec + 84u, 2, 0x089B866Cu), 0),
                                                phys_r32(rec + 208u), phys_ld16(g4_map(rec + 212u, 2, 0x089B866Cu), 0), rec + 256u,
                                                f.addr + TF_GAP, f.addr + TF_FLAG_A, f.addr + TF_FLAG_B, rec, f.addr + TF_POLY);
        const float gap = g4_sub(g4_fl(&f, TF_GAP), rsum);
        float step = tmax;
        const uint8_t *R2 = g4_map(rec, 268, 0x089B866Cu);
        for (uint32_t i = 0; i < cnt; i++) {
            const uint32_t pt = f.addr + TF_POLY + 16u * i;
            g4_point_velocity(velA, f.addr + TF_SPHERE_A, pt, f.addr + TF_VEL_A);
            g4_point_velocity(velB, f.addr + TF_SPHERE_B, pt, f.addr + TF_VEL_B);
            const float rx = g4_sub(g4_fl(&f, TF_VEL_A), g4_fl(&f, TF_VEL_B));
            const float ry = g4_sub(g4_fl(&f, TF_VEL_A + 4u), g4_fl(&f, TF_VEL_B + 4u));
            const float rz = g4_sub(g4_fl(&f, TF_VEL_A + 8u), g4_fl(&f, TF_VEL_B + 8u));
            const float nx = phys_ldf(R2, 256), ny = phys_ldf(R2, 260), nz = phys_ldf(R2, 264);
            const float vn = g4_add(g4_add(g4_mul(rx, nx), g4_mul(ry, ny)), g4_mul(rz, nz));
            if (!(vn < 0.0f)) continue;
            const uint8_t *P = g4_map(pt, 12, 0x089B866Cu);
            const float px = phys_ldf(P, 0), py = phys_ldf(P, 4), pz = phys_ldf(P, 8);
            const float bx = phys_ldf(R2, 128), by = phys_ldf(R2, 132), bz = phys_ldf(R2, 136), bw = phys_ldf(R2, 140);
            const float ax = phys_ldf(R2, 0), ay = phys_ldf(R2, 4), az = phys_ldf(R2, 8), aw = phys_ldf(R2, 12);
            psp_cpu.f[21] = az;
            const float tb2 = g4_div(g4_sub(g4_add(g4_add(g4_mul(bx, px), g4_mul(by, py)), g4_mul(bz, pz)), bw),
                                     g4_add(g4_add(g4_mul(bx, nx), g4_mul(by, ny)), g4_mul(bz, nz)));
            const float ta2 = g4_div(g4_sub(g4_add(g4_add(g4_mul(ax, px), g4_mul(ay, py)), g4_mul(az, pz)), aw),
                                     g4_add(g4_add(g4_mul(ax, nx), g4_mul(ay, ny)), g4_mul(az, nz)));
            float sep = g4_sub(g4_sub(tb2, ta2), rsum);
            g4_fs(&f, TF_GAP, sep);
            if (!(gap <= sep)) { g4_fs(&f, TF_GAP, gap); sep = gap; }
            if (sep <= margin) { step = -1.0f; break; }
            const float s2 = g4_add(sep, back);
            const float x = g4_div(phys_fneg(s2), vn);
            g4_fs(&f, TF_GAP, s2);
            if (!(step <= x)) step = x;
        }
        if (step <= 0.0f) break;
        if (!(step <= step_max)) step = step_max;
        t = g4_add(step, t);
        if (tmax < t) goto out;
        if (++iter >= 5u) break;
    }
    ret = 1;
    if (ta && !(phys_rf(ta) <= t)) phys_wf(ta, t);
    if (tb && !(phys_rf(tb) <= t)) phys_wf(tb, t);
out:
    g4_frame_close(&f);
    g4_restore(&keep, G4_S0_S7_FP, G4_F_EVEN);
    return ret;
}
PHYS_ENTRY(089B866C){
    GUEST_PREEMPT_CHECK(0x089B866Cu);
    psp_cpu.r[2] = g4_advance_pair(PA0, PA1, PA2, PA3);
}

/* ---- 089B9308 (world, pairs, n, slots, times_a, times_b, enabled) --------
 * For each candidate pair (20 bytes: ref A +0, ref B +8 (body, part or
 * FFFF), mask +16) while the query has not overflowed: each side's moving
 * slot (slots[body+32] != 0: its box in times_a (32 bytes), its time in
 * times_b), both bodies' boxes (0899B6E0 whole / 0899F090 part, g1), the
 * records of both within each other's box (089B7F44), their pairs (089B7150)
 * advanced to contact (089B866C). Returns the number of contacts. */
uint32_t g4_moving_pairs(uint32_t world, uint32_t pairs, uint32_t n, uint32_t slots, uint32_t boxes_a, uint32_t times_b, uint32_t enabled){
    g4_saved keep; g4_save(&keep);
    uint32_t hits = 0;
    if (!n || !enabled) goto done;
    const uint32_t q = world + 892u;
    const uint32_t scene = phys_r32(phys_r32(world + 112u));
    phys_wf(q + 112u, phys_rf(phys_r32(scene) + 0xC014u));
    phys_wf(q + 116u, phys_rf(scene + 12u));
    const uint32_t mask = phys_r32(phys_r32(scene) + 0xC018u);
    g4_frame f = g4_frame_open(64, 0x089B9308u);   /* +0 box A, +32 box B */
    for (uint32_t i = 0; i < n && !phys_r32(q + 120u); i++) {
        const uint32_t e = pairs + 20u * i, ra = e, rb = e + 8u;
        uint32_t box_a = 0, time_a = 0, box_b = 0, time_b = 0;
        if (phys_ld16(g4_map(ra + 4u, 2, 0x089B9308u), 0) != 0xFFFFu) {
            const uint32_t s = phys_ld16(g4_map(slots + 2u * phys_ld16(g4_map(phys_r32(ra) + 32u, 2, 0x089B9308u), 0), 2, 0x089B9308u), 0);
            if (s) { box_a = boxes_a + 32u * s; time_a = times_b + 4u * s; }
        }
        if (phys_ld16(g4_map(rb + 4u, 2, 0x089B9308u), 0) != 0xFFFFu) {
            const uint32_t s = phys_ld16(g4_map(slots + 2u * phys_ld16(g4_map(phys_r32(rb) + 32u, 2, 0x089B9308u), 0), 2, 0x089B9308u), 0);
            if (s) { box_b = boxes_a + 32u * s; time_b = times_b + 4u * s; }
        }
        if (phys_ld16(g4_map(e + 4u, 2, 0x089B9308u), 0) == 0xFFFFu) {
            g1_query_bounds(phys_r32(e), 0, 0, f.addr);
        } else {
            g1_broadphase_payload(scene, phys_r32(e), f.addr);
        }
        if (phys_ld16(g4_map(e + 12u, 2, 0x089B9308u), 0) == 0xFFFFu) {
            g1_query_bounds(phys_r32(e + 8u), 0, 0, f.addr + 32u);
        } else {
            g1_broadphase_payload(scene, phys_r32(e + 8u), f.addr + 32u);
        }
        phys_w32(q + 4u, 0); phys_w32(q + 28u, 0); phys_w32(q + 16u, 0); phys_w32(q + 92u, 0);
        const uint32_t na = g4_query_collect(q, ra, box_a, f.addr, f.addr + 32u, rb);
        const uint32_t nb = na ? g4_query_collect(q, rb, box_b, f.addr + 32u, f.addr, ra) : 0;
        if (!nb) continue;
        const uint32_t np = g4_query_pairs(q, na, nb, phys_r32(e + 16u), mask);
        for (uint32_t k = 0; k < np; k++) hits += g4_advance_pair(world, phys_r32(q) + 8u * k, time_a, time_b);
    }
    g4_frame_close(&f);
    /* the loop test reloads a1-a3 from the frame: they leave as the MIPS's */
    PA1 = times_b; PA2 = boxes_a; PA3 = slots;
done:
    g4_restore(&keep, G4_S0_S7_FP, 0);
    return hits;
}
PHYS_ENTRY(089B9308){
    GUEST_PREEMPT_CHECK(0x089B9308u);
    psp_cpu.r[2] = g4_moving_pairs(PA0, PA1, PA2, PA3, PT0, PT1, PT2);
}
