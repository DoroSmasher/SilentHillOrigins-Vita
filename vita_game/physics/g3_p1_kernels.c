/* Fable P1 (2026-11-01): three small kernels of the game's rigid-body solver
 * as Vita C (SHO_PHYSICS_NATIVE=1; build.py renames the generated psp_func_X
 * to physics_reference_X, kept for unmapped or aliased memory).
 *
 * fab17, scenes with enemies: 089A7C80 2.4%, 089A839C 1.7%, 089A7914 0.4% of
 * the samples, called thousands of times a frame; with the V1 fast path the
 * VFPU arithmetic is cheap, the cost is the checked guest quad loads/stores.
 *
 * Semantics follow the MIPS (lean-batch-035, fab17). Quads are 4 floats,
 * 16-aligned. "q.x" with a T prefix [x,x,x,x] is a broadcast of lane x.
 *  089A7C80 (acc, b, rows): acc += rows[0]*b[0].x + rows[1]*b[0].y +
 *     rows[2]*b[0].z + rows[3]*b[1].x + rows[4]*b[1].y + rows[5]*b[1].z, in
 *     that order (a 6x4 transposed matrix times a 6-vector).
 *  089A7914 (m, r): m[0..2] *= r[0].w; then m[3..5] = (m3 m4 m5) x (r0 r1 r2):
 *     m'[3+j] = m3*r[0].j + m4*r[1].j + m5*r[2].j for j = x, y, z.
 *  089A839C (out_i, out_c, {p, n}, t2 -> q, t3 -> s; f12): the solver's pivot
 *     search; see below.
 * The VFPU registers the originals leave are written as they leave them;
 * f12/f13 too. Fable PX: moved to physics/, PSP lane arithmetic (phys_common.h);
 * G3: g3-prefixed names, 089A839C split into g3_pivot_search (called as C by
 * 089A84F0) and its entry; v0/v1 as the MIPS leaves them. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g3.h"
#include "g3_api.h"

static g3_quad g3k_load(const uint8_t *p){ g3_quad q; memcpy(q.v, p, 16); return q; }
/* psp_cpu.v indices of the quad registers v0..v15 (psp_vfpu_regs once each). */
void g3_set_vquad(uint32_t vreg, const g3_quad *q){
    static int idx[16][4], have[16];
    int *r = idx[vreg & 15u];
    if (!have[vreg & 15u]) { psp_vfpu_regs(vreg, 4, r); have[vreg & 15u] = 1; }
    for (int i = 0; i < 4; i++) psp_cpu.v[r[i]] = q->v[i];
}
static g3_quad g3k_scale(g3_quad row, float s){ for (int i = 0; i < 4; i++) row.v[i] = phys_vmul(row.v[i], s); return row; }
static void g3k_addto(g3_quad *acc, g3_quad p){ for (int i = 0; i < 4; i++) acc->v[i] = phys_vadd(acc->v[i], p.v[i]); }
static int g3k_apart(uint32_t a, uint32_t an, uint32_t b, uint32_t bn){ return a + an <= b || b + bn <= a; }
static void g3k_prefix_identity(void){ psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u; }

void g3_acc_rows(uint32_t acc_a, uint32_t b, uint32_t rows){
    const uint32_t a0 = acc_a & ~15u, a1 = b & ~15u, a2 = rows & ~15u;
    uint8_t *acc_p = phys_map(a0, 16); const uint8_t *b_p = phys_map(a1, 32), *m_p = phys_map(a2, 96);
    if (!acc_p || !b_p || !m_p || !g3k_apart(a0, 16, a1, 32) || !g3k_apart(a0, 16, a2, 96)) { PA0 = acc_a; PA1 = b; PA2 = rows; physics_reference_089A7C80(); return; }
    const g3_quad b0 = g3k_load(b_p), b1 = g3k_load(b_p + 16);
    g3_quad acc = g3k_load(acc_p), prod = { { 0 } };
    for (int j = 0; j < 6; j++) {
        const float s = (j < 3 ? b0 : b1).v[j % 3];
        prod = g3k_scale(g3k_load(m_p + 16 * j), s);
        g3k_addto(&acc, prod);
    }
    memcpy(acc_p, acc.v, 16); phys_dirty(a0, 16);
    g3_set_vquad(2, &acc); g3_set_vquad(3, &prod); g3_set_vquad(4, &b1); g3k_prefix_identity();
}
PHYS_ENTRY(089A7C80){
    GUEST_PREEMPT_CHECK(0x089A7C80u);
    g3_acc_rows(PA0, PA1, PA2);
}

void g3_scale_rotate(uint32_t m_a, uint32_t r_a){
    const uint32_t a0 = m_a & ~15u, a1 = r_a & ~15u;
    uint8_t *m_p = phys_map(a0, 96); const uint8_t *r_p = phys_map(a1, 48);
    if (!m_p || !r_p || !g3k_apart(a0, 96, a1, 48)) { PA0 = m_a; PA1 = r_a; physics_reference_089A7914(); return; }
    const g3_quad r0 = g3k_load(r_p), r1 = g3k_load(r_p + 16), r2 = g3k_load(r_p + 32);
    g3_quad m[3];
    for (int k = 0; k < 3; k++) { m[k] = g3k_scale(g3k_load(m_p + 16 * k), r0.v[3]); memcpy(m_p + 16 * k, m[k].v, 16); }
    const g3_quad m3 = g3k_load(m_p + 48), m4 = g3k_load(m_p + 64), m5 = g3k_load(m_p + 80);
    g3_quad out[3], last[3];   /* last: the third product of each column (m5 * r2.j) */
    for (int j = 0; j < 3; j++) {
        out[j] = g3k_scale(m3, r0.v[j]);
        g3k_addto(&out[j], g3k_scale(m4, r1.v[j]));
        last[j] = g3k_scale(m5, r2.v[j]); g3k_addto(&out[j], last[j]);
    }
    for (int j = 0; j < 3; j++) memcpy(m_p + 48 + 16 * j, out[j].v, 16);
    phys_dirty(a0, 96);
    /* Registers as left: v2 = z column, v3 = v9 (y column), v4 = x column,
     * v5 m4, v6 r1, v7 m5, v8 r2, v9 y column, v10 = m5 * r2.y. */
    g3_set_vquad(2, &out[2]); g3_set_vquad(3, &out[1]); g3_set_vquad(4, &out[0]); g3_set_vquad(5, &m4); g3_set_vquad(6, &r1);
    g3_set_vquad(7, &m5); g3_set_vquad(8, &r2); g3_set_vquad(9, &out[1]); g3_set_vquad(10, &last[1]); g3k_prefix_identity();
}
PHYS_ENTRY(089A7914){
    GUEST_PREEMPT_CHECK(0x089A7914u);
    g3_scale_rotate(PA0, PA1);
}

/* 089A839C SelectQuadLaneFromSignedWeightedScores: p, n = the {p, n}
 * descriptor, q and s the weight streams; scratch S = word(089ED3F8).
 * best = f12, i = c = -1. For each k < n:
 *   x = p[k], m = max(q[k]*x, -(s[k]*x)) (vmax), S+80 = m, S+96 = |x|;
 *   for lane j = 0..3: if !(m.j <= best): i = k, best = |x|.j, c = j.
 * (The best becomes the abs lane, as the MIPS reloads f12 from S+96.)
 * Leaves v4 = |x|, v5 = q*x, v6 = -(s*x), v7 = m of the last record and
 * v1 = p + 16n, v0 = q + 16n (when n != 0); f12 = best, f13 = last m lane.
 * Unmapped or aliased spans: the generated original, on a guest frame. */
void g3_pivot_search(uint32_t p_raw, uint32_t n, uint32_t q_raw, uint32_t s_raw, float best, g3_pivot *o){
    const uint32_t p = p_raw & ~15u, q = q_raw & ~15u, s = s_raw & ~15u;
    const uint32_t S = phys_r32(0x089ED3F8u), Sq = (S + 80u) & ~15u, Sa = (S + 96u) & ~15u;
    const uint32_t bytes = n * 16u;
    const uint8_t *pp = n ? phys_map(p, bytes) : NULL, *qp = n ? phys_map(q, bytes) : NULL, *sp = n ? phys_map(s, bytes) : NULL;
    uint8_t *mp = phys_map(Sq, 16), *ap = phys_map(Sa, 16);
    if (n && (n > 0x00FFFFFFu || !pp || !qp || !sp || !mp || !ap || !g3k_apart(Sq, 16, 0x089ED3F8u, 4) || !g3k_apart(Sa, 16, 0x089ED3F8u, 4) ||
              !g3k_apart(Sq, 32, p, bytes) || !g3k_apart(Sq, 32, q, bytes) || !g3k_apart(Sq, 32, s, bytes) || Sa != Sq + 16u || (S & 15u))) {
        /* the original, with its descriptors and outputs on a guest frame */
        const uint32_t f = phys_stack_push(32);
        phys_w32(f, p_raw); phys_w32(f + 4, n); phys_w32(f + 8, q_raw); phys_w32(f + 12, s_raw);
        PA0 = f + 16; PA1 = f + 20; PA2 = f; PT2 = f + 8; PT3 = f + 12; PF(12) = best;
        physics_reference_089A839C();
        o->i = (int32_t)phys_r32(f + 16); o->c = (int32_t)phys_r32(f + 20); o->best = PF(12); o->f13 = PF(13);
        phys_stack_pop(32);
        return;
    }
    float f13 = 0.0f; int32_t bi = -1, bc = -1;
    g3_quad x = { { 0 } }, m = { { 0 } }, y = { { 0 } }, z = { { 0 } };
    for (uint32_t k = 0; k < n; k++) {
        x = g3k_load(pp + 16 * k); y = g3k_load(qp + 16 * k); z = g3k_load(sp + 16 * k);
        g3_quad ax;
        for (int i = 0; i < 4; i++) {
            y.v[i] = phys_vmul(y.v[i], x.v[i]);
            z.v[i] = phys_vneg(phys_vmul(z.v[i], x.v[i]));
            m.v[i] = phys_vmax(y.v[i], z.v[i]);
            ax.v[i] = phys_vabs(x.v[i]);
        }
        x = ax;
        for (int j = 0; j < 4; j++) {
            f13 = m.v[j];
            if (!(f13 <= best)) { bi = (int32_t)k; best = x.v[j]; bc = j; }
        }
    }
    if (n) {
        memcpy(mp, m.v, 16); memcpy(ap, x.v, 16); phys_dirty(Sq, 32);
        g3_set_vquad(4, &x); g3_set_vquad(5, &y); g3_set_vquad(6, &z); g3_set_vquad(7, &m);
        PV1 = p_raw + bytes; PV0 = q_raw + bytes;
    } else f13 = PF(13);
    o->i = bi; o->c = bc; o->best = best; o->f13 = f13;
}

PHYS_ENTRY(089A839C){
    const uint32_t a0 = PA0, a1 = PA1, a2 = PA2;
    GUEST_PREEMPT_CHECK(0x089A839Cu);
    g3_pivot r;
    g3_pivot_search(phys_r32(a2), phys_r32(a2 + 4), phys_r32(PT2), phys_r32(PT3), PF(12), &r);
    PF(12) = r.best; PF(13) = r.f13;
    phys_w32(a0, (uint32_t)r.i); phys_w32(a1, (uint32_t)r.c);
}
