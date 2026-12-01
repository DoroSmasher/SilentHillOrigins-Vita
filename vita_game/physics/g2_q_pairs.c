/* Fable PX group G2: object-pair management of the physics engine as Vita C
 * (vita_game/physics/README.md): the per-step rebuild of the masked object
 * pairs, the constraint-graph walk that wakes linked objects, self pairs of
 * multi-part instances, island marking and the sleeping-flag update.
 * Semantics: the desktop reference's generated C (lean batch-035).
 *
 * Data (offsets as the MIPS uses them; names describe what the code does):
 *   solver s:  +112 -> { world W }, +116/+120 woken-object list/count,
 *              +124 capacity, +128/+132/+136 pair array (20-byte records)
 *              /count/capacity, +140/+144/+148 contacts (224 bytes)/count/
 *              capacity, +180/+184/+188 constraint list/count/capacity,
 *              +196.. island cache, +200/+212 instance records (40 bytes),
 *              +992/+996 transient list (20-byte records, word +0 -> obj).
 *   world W:   +4 words in the object bit sets, +80 object table, +92/+96
 *              object bit sets (present / awake), +112/+116 per-word bit
 *              sets (scratch / visited), +120/+124 queue of u16 object
 *              indices / count, +128 pair-generation parameter.
 *   object o:  +8 flags, +32 u16 index, +36 owning world/group (bit sets at
 *              +92/+96/+100 of it), +28 pair parameter.
 *   constraint c: +80/+84 object A / u16 slot, +88/+92 object B / u16 slot.
 *   contact k: +180 object A, +188 object B, +184/+192 u16 slots, +220 next.
 *
 * Phase A (speed): the solver, its world and their arrays are windows
 * (g2_phys.h) opened once per call; objects, constraints and chain nodes
 * are scattered records and stay on the checked accessors. Every access
 * keeps the original's address and order, so the logic is unchanged. */
/* street-fix: 0899E5BC, 0899EBC8 and 089AA488 are ported, so they are called as
 * C. 0 restores the call through the dispatcher. Shadow and unit builds keep
 * the guest call: their stubs answer it, and they may not link the callee. */
#define SHO_FIX_PHYS_DIRECT_CALLS 1
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g2_phys.h"
#if SHO_FIX_PHYS_DIRECT_CALLS && !defined(PHYS_SHADOW)
#define G2_DIRECT 1
#include "../guest_preemption.h"
#else
#define G2_DIRECT 0
#endif

/* bit `idx` of the bit set whose words start at `words` */
static inline uint32_t g2_bitword(uint32_t words, uint32_t idx) { return words + ((idx >> 5) << 2); }
static inline uint32_t g2_bit(uint32_t idx) { return 1u << (idx & 31u); }
static inline uint32_t g2_lhu(uint32_t a) { return phys_r16(a); }

typedef struct {
    g2_win S, W, WL, CL, PA, CT, RC, OT, Q, B92, B96, B100, B112, B116;
    uint32_t s, w;
} g2_pctx;
static void g2_pctx_open(g2_pctx *c, uint32_t s)
{
    c->s = s;
    c->S = g2_open(s, 1040u);
    c->w = phys_r32(g2_l32(&c->S, s + 112u));
    const uint32_t w = c->w;
    c->W = g2_open(w, 132u);
    const uint32_t nw = g2_l32(&c->W, w + 4u) & 0xFFFFu;
    c->B92 = g2_open(g2_l32(&c->W, w + 92u), nw * 4u);
    c->B96 = g2_open(g2_l32(&c->W, w + 96u), nw * 4u);
    c->B100 = g2_open(g2_l32(&c->W, w + 100u), nw * 4u);
    c->B112 = g2_open(g2_l32(&c->W, w + 112u), nw * 4u);
    c->B116 = g2_open(g2_l32(&c->W, w + 116u), nw * 4u);
    c->OT = g2_open(g2_l32(&c->W, w + 80u), nw * 128u);
    c->Q = g2_open(g2_l32(&c->W, w + 120u), nw * 64u);
    c->WL = g2_open(g2_l32(&c->S, s + 116u), (g2_l32(&c->S, s + 124u) & 0xFFFFu) * 4u);
    c->CL = g2_open(g2_l32(&c->S, s + 180u), (g2_l32(&c->S, s + 188u) & 0xFFFFu) * 4u);
    c->PA = g2_open(g2_l32(&c->S, s + 128u), (g2_l32(&c->S, s + 136u) & 0xFFFFu) * 20u);
    c->CT = g2_open(g2_l32(&c->S, s + 140u), (g2_l32(&c->S, s + 148u) & 0xFFFFu) * 224u);
    c->RC = g2_open(g2_l32(&c->S, s + 212u), (g2_l32(&c->S, s + 200u) & 0xFFFFu) * 40u);
}
/* stamp what was written, before guest code runs and at the end */
static void g2_pflush(g2_pctx *c)
{
    g2_flush(&c->S); g2_flush(&c->W); g2_flush(&c->WL); g2_flush(&c->CL); g2_flush(&c->PA); g2_flush(&c->CT);
    g2_flush(&c->RC); g2_flush(&c->OT); g2_flush(&c->Q); g2_flush(&c->B92); g2_flush(&c->B96); g2_flush(&c->B100);
    g2_flush(&c->B112); g2_flush(&c->B116);
}
static void g2_pcall(g2_pctx *c, uint32_t target, uint32_t ret) { g2_pflush(c); phys_call(target, ret); }
/* The three hot callees. The membership leaf runs no guest code and reaches the
 * same memory the windows do, so nothing has to be stamped before it. */
static inline void g2_membership(g2_pctx *c, uint32_t world, uint32_t obj, uint32_t on, uint32_t ret)
{
#if G2_DIRECT
    (void)c; (void)ret;
    g1_set_membership(world, obj, on);
#else
    PA0 = world; PA1 = obj; PA2 = on; g2_pcall(c, 0x0899E5BCu, ret);
#endif
}
static inline uint32_t g2_object_pairs(g2_pctx *c, uint32_t world, uint32_t i, uint32_t out, uint32_t max, uint32_t buf, uint32_t seen, uint32_t ret)
{
#if G2_DIRECT
    (void)ret;
    g2_pflush(c);
    return g1_collect_pairs(world, i, out, max, buf, seen);
#else
    PA0 = world; PA1 = i; PA2 = out; PA3 = max; PT0 = buf; PT1 = seen;
    g2_pcall(c, 0x0899EBC8u, ret);
    return PV0;
#endif
}
static inline uint32_t g2_pair_contacts(g2_pctx *c, uint32_t s, uint32_t pairs, uint32_t n, uint32_t out, uint32_t room, uint32_t ret)
{
#if G2_DIRECT
    (void)ret;
    g2_pflush(c);
    GUEST_PREEMPT_CHECK(0x089AA488u);   /* the guest entry's check */
    return g3_batch_pairs(s, pairs, n, out, room);
#else
    PA0 = s; PA1 = pairs; PA2 = n; PA3 = out; PT0 = room;
    g2_pcall(c, 0x089AA488u, ret);
    return PV0;
#endif
}
/* a bit-set word: through the matching window when the set is the world's */
static inline uint32_t g2_bits(g2_pctx *c, uint32_t words, uint32_t idx)
{
    const uint32_t a = g2_bitword(words, idx);
    if (words == c->B100.a) return g2_l32(&c->B100, a);
    if (words == c->B96.a) return g2_l32(&c->B96, a);
    if (words == c->B92.a) return g2_l32(&c->B92, a);
    if (words == c->B116.a) return g2_l32(&c->B116, a);
    return phys_r32(a);
}
static inline int g2_ptest(g2_pctx *c, uint32_t words, uint32_t idx) { return (g2_bits(c, words, idx) & g2_bit(idx)) != 0; }

/* ---- 089A050C CollectLinkedConstraintsAndVisitOppositeObjects -------------
 * For each constraint c on obj's list (obj->group +32 [obj slot] -> chain of
 * { c, next }): the object at the other end of c is `other` (A/B slots of
 * 0xFFFF mean none). If other is awake in its group (+100 bit set), c is
 * appended to s's constraint list (when there is room) and, if other is not
 * yet visited in this world (W +116) and the woken list has room, other is
 * visited (089A0680). Else c is appended when there is room.
 *
 * This function does not save s0-s6: it leaves s0 = s, s1 = obj, s2 =
 * group, s3 = final node (0 after the walk), s4 = 0xFFFF, s5 = 1, s6 =
 * s + 184, which its guest entry reproduces. */
typedef struct { uint32_t s[7]; int n; } g2_saved;
static uint32_t g2_visit(g2_pctx *x, uint32_t c);
static void g2_collect_in(g2_pctx *x, uint32_t obj, g2_saved *out)
{
    const uint32_t s = x->s;
    const uint32_t grp = phys_r32(obj + 36u);
    uint32_t node = g2_l32(&x->W, grp + 32u);
    if (out) { out->s[0] = s; out->s[1] = obj; out->s[2] = grp; out->s[3] = node; out->n = 4; }
    if (!node) return;
    node = phys_r32(node + (g2_lhu(obj + 32u) << 2));
    if (out) { out->s[3] = node; out->s[4] = 0xFFFFu; out->n = 5; }
    if (!node) return;
    if (out) { out->s[5] = 1; out->s[6] = s + 184u; out->n = 7; }
    do {
        const uint32_t c = phys_r32(node);
        const int room = g2_l32(&x->S, s + 184u) < g2_l32(&x->S, s + 188u);
        const uint32_t a = g2_lhu(c + 84u) != 0xFFFFu ? phys_r32(c + 80u) : 0u;
        const uint32_t b = g2_lhu(c + 92u) != 0xFFFFu ? phys_r32(c + 88u) : 0u;
        const uint32_t other = a == obj ? b : (b == obj ? a : 0u);
        const uint32_t og = other ? phys_r32(other + 36u) : 0u;
        int linked = 0;
        if (og) {
            const uint32_t idx = g2_lhu(other + 32u);
            linked = g2_ptest(x, g2_l32(&x->W, og + 100u), idx);
            if (linked) {
                if (room && g2_l32(&x->S, s + 120u) < g2_l32(&x->S, s + 124u) && !g2_ptest(x, g2_l32(&x->W, grp + 116u), idx)) {
                    const uint32_t n = g2_l32(&x->S, s + 184u), list = g2_l32(&x->S, s + 180u);
                    g2_s32(&x->S, s + 184u, n + 1u);
                    g2_s32(&x->CL, list + (n << 2), c);
                    g2_visit(x, other);
                }
            }
        }
        if (!linked && room) {
            const uint32_t n = g2_l32(&x->S, s + 184u), list = g2_l32(&x->S, s + 180u);
            g2_s32(&x->S, s + 184u, n + 1u);
            g2_s32(&x->CL, list + (n << 2), c);
        }
        node = phys_r32(node + 4u);
    } while (node);
    if (out) out->s[3] = 0;
}
static void g2_collect(g2_pctx *x, uint32_t obj, g2_saved *out) { g2_frame_enter(16u); g2_collect_in(x, obj, out); g2_frame_leave(16u); }
void g2_collect_linked_constraints(uint32_t s, uint32_t obj) { g2_pctx x; g2_pctx_open(&x, s); g2_collect(&x, obj, NULL); g2_pflush(&x); }
PHYS_ENTRY(089A050C)
{
    g2_saved sv; g2_pctx x; g2_pctx_open(&x, PA0);
    g2_collect(&x, PA1, &sv);
    g2_pflush(&x);
    for (int i = 0; i < sv.n; i++) PR(16 + i) = sv.s[i];
}

/* ---- 089A0680 VisitIndexedObjectAndCollectItsConstraints ------------------
 * Wake object c (index +32) of world W = c +36 when the woken list of s has
 * room and c is not visited yet: unless it is already awake (+96 bit) the
 * world is asked first (0899E780); a refusal puts it to sleep (0899E5BC
 * with 0) and returns 0. Otherwise it is woken (0899E5BC with 1), appended
 * to s's woken list and W's queue, marked visited and its constraints are
 * collected (089A050C); returns 1. */
static uint32_t g2_visit_in(g2_pctx *x, uint32_t c)
{
    const uint32_t s = x->s;
    const uint32_t w = phys_r32(c + 36u);
    if (!(g2_l32(&x->S, s + 120u) < g2_l32(&x->W, w + 68u))) return 0;
    uint32_t idx = g2_lhu(c + 32u);
    if (g2_bits(x, g2_l32(&x->W, w + 116u), idx) & g2_bit(idx)) return 0;
    uint32_t a0 = w;
    if (!(w && (g2_bits(x, g2_l32(&x->W, w + 96u), idx) & g2_bit(idx)))) {
#if G2_DIRECT
        g2_pflush(x);
        const uint32_t woke = g1_activate_object(w, c);   /* mc round 2: 0899E780 as C */
#else
        PA0 = w; PA1 = c; g2_pcall(x, 0x0899E780u, 0x089A0728u);
        const uint32_t woke = PV0;
#endif
        a0 = phys_r32(c + 36u);
        if (!woke) {
            g2_membership(x, a0, c, 0, 0x089A073Cu);
            return 0;
        }
    }
    g2_membership(x, a0, c, 1, 0x089A0750u);
    const uint32_t n = g2_l32(&x->S, s + 120u), list = g2_l32(&x->S, s + 116u);
    g2_s32(&x->S, s + 120u, n + 1u);
    g2_s32(&x->WL, list + (n << 2), c);
    const uint32_t q = g2_l32(&x->W, w + 120u), qn = g2_l32(&x->W, w + 124u);
    idx = g2_lhu(c + 32u);
    g2_s32(&x->W, w + 124u, qn + 1u);
    g2_s16(&x->Q, q + (qn << 1), idx);
    idx = g2_lhu(c + 32u);
    const uint32_t vw = g2_bitword(g2_l32(&x->W, w + 116u), idx);
    g2_s32(&x->B116, vw, g2_l32(&x->B116, vw) | g2_bit(idx));
    g2_collect(x, c, NULL);
    return 1;
}
static uint32_t g2_visit(g2_pctx *x, uint32_t c) { g2_frame_enter(48u); const uint32_t r = g2_visit_in(x, c); g2_frame_leave(48u); return r; }
uint32_t g2_visit_object(uint32_t s, uint32_t c) { g2_pctx x; g2_pctx_open(&x, s); const uint32_t r = g2_visit(&x, c); g2_pflush(&x); return r; }
PHYS_ENTRY(089A0680) { PV0 = g2_visit_object(PA0, PA1); }

/* ---- 089A0808 GenerateSolverSelfPairsAndContacts --------------------------
 * For each instance record r (40 bytes at s +212, s +200 of them) not
 * flagged (+24 bit 0): every member body with >= 2 parts (+12) and flag
 * 0x10 gets a self pair {body, 0x8000, body, 0x8000, body +28} while the
 * pair array has room; then the contact generator 089AA488 runs on the new
 * pairs and its contacts are pushed on r's contact list (+4, linked by
 * contact +220). */
uint32_t g2_self_pairs(uint32_t s)
{
    g2_frame_enter(32u);
    g2_pctx x; g2_pctx_open(&x, s);
    for (uint32_t i = 0, ro = 0; i < g2_l32(&x.S, s + 200u); i++, ro += 40u) {
        const uint32_t r = g2_l32(&x.S, s + 212u) + ro;
        if (g2_l32(&x.RC, r + 24u) & 1u) continue;
        uint32_t cnt = g2_l32(&x.S, s + 132u);
        const uint32_t first = cnt;
        uint32_t pairs = g2_l32(&x.S, s + 128u);
        for (uint32_t j = 0; j < g2_l32(&x.RC, r + 12u); j++) {
            const uint32_t b = phys_r32(g2_l32(&x.RC, r) + (j << 2));
            if ((int32_t)g2_lhu(b + 12u) < 2) continue;
            if (!(phys_r32(b + 8u) & 0x10u)) continue;
            if (!(cnt < g2_l32(&x.S, s + 136u))) continue;
            const uint32_t n = g2_l32(&x.S, s + 132u);
            g2_s32(&x.S, s + 132u, n + 1u);
            const uint32_t p = pairs + n * 20u;
            g2_s16(&x.PA, p + 4u, 0x8000u); g2_s32(&x.PA, p, b); g2_s16(&x.PA, p + 12u, 0x8000u); g2_s32(&x.PA, p + 8u, b);
            g2_s32(&x.PA, p + 16u, phys_r32(b + 28u));
            cnt = g2_l32(&x.S, s + 132u); pairs = g2_l32(&x.S, s + 128u);
        }
        const uint32_t k0 = g2_l32(&x.S, s + 144u);
        const uint32_t made = g2_pair_contacts(&x, s, pairs + first * 20u, cnt - first, g2_l32(&x.S, s + 140u) + k0 * 224u,
                                               g2_l32(&x.S, s + 148u) - k0, 0x089A094Cu);
        if (!made) continue;
        for (uint32_t k = 0; k < made; k++) {
            const uint32_t head = g2_l32(&x.RC, r + 4u);
            g2_s32(&x.CT, g2_l32(&x.S, s + 140u) + (g2_l32(&x.S, s + 144u) + k) * 224u + 220u, head);
            g2_s32(&x.RC, r + 4u, g2_l32(&x.S, s + 140u) + (g2_l32(&x.S, s + 144u) + k) * 224u);
        }
        g2_s32(&x.S, s + 144u, g2_l32(&x.S, s + 144u) + made);
    }
    g2_pflush(&x);
    g2_frame_leave(32u);
    return s;
}
PHYS_ENTRY(089A0808) { PV0 = g2_self_pairs(PA0); }

/* ---- 089A1FA4 RebuildMaskedObjectPairsAndCompactActiveLists ---------------
 * The broad phase of a step:
 *  1. clear the transient list's back pointers, the solver's lists, W's
 *     queue and W's per-word scratch/visited sets;
 *  2. walk W's present objects (+92): an unvisited object that is awake in
 *     its group but not in the world (+100 set, +96 clear) is put to sleep
 *     (0899E5BC, 0); otherwise awake ones join the woken list, every one
 *     joins the queue, is marked visited and its constraints are collected;
 *  3. for each queued object: generate its pairs (0899EBC8), drop the pairs
 *     where neither side is awake (swap with the last), make contacts
 *     (089AA488) and visit the awake objects of each new contact (089A0680);
 *  4. objects present but not awake (+96 & ~+92) with flag 2: 0899E604;
 *  5. compact the woken list and the constraint list to the entries with an
 *     awake (+96) object (swap with the last). */
uint32_t g2_rebuild_pairs(uint32_t s)
{
    g2_frame_enter(80u);
    g2_pctx x; g2_pctx_open(&x, s);
    const uint32_t W = x.w;
    {
        const g2_win T = g2_open(g2_l32(&x.S, s + 992u), (g2_l32(&x.S, s + 996u) & 0xFFFFu) * 20u);
        for (uint32_t i = 0; i < g2_l32(&x.S, s + 996u); i++) {
            const uint32_t e = g2_l32(&T, g2_l32(&x.S, s + 992u) + 20u * i);
            if (e) phys_w32(e + 44u, 0);
        }
    }
    g2_s32(&x.S, s + 996u, 0); g2_s32(&x.S, s + 144u, 0); g2_s32(&x.S, s + 120u, 0); g2_s32(&x.S, s + 132u, 0); g2_s32(&x.S, s + 184u, 0);
    g2_s32(&x.W, W + 124u, 0);
    for (uint32_t k = 0; k < g2_l32(&x.W, W + 4u); k++) {
        g2_s32(&x.B116, g2_l32(&x.W, W + 116u) + (k << 2), 0);
        g2_s32(&x.B112, g2_l32(&x.W, W + 112u) + (k << 2), 0);
    }
    /* 2. present objects */
    for (uint32_t wi = 0; wi < g2_l32(&x.W, W + 4u); wi++) {
        if (!g2_l32(&x.B92, g2_l32(&x.W, W + 92u) + (wi << 2))) continue;
        for (uint32_t bit = 0, mask = 1; bit < 32u; bit++, mask <<= 1) {
            if (!(g2_l32(&x.B92, g2_l32(&x.W, W + 92u) + (wi << 2)) & mask)) continue;
            const uint32_t q = (wi * 32u + bit) & 0xFFFFu;
            const uint32_t vword = (q >> 5) << 2, qbit = g2_bit(q);
            if (g2_l32(&x.B116, g2_l32(&x.W, W + 116u) + vword) & qbit) continue;
            const uint32_t o = g2_l32(&x.OT, g2_l32(&x.W, W + 80u) + (q << 2));
            const uint32_t g = phys_r32(o + 36u);
            if (g) {
                const uint32_t oi = g2_lhu(o + 32u);
                if ((g2_bits(&x, g2_l32(&x.W, g + 100u), oi) & g2_bit(oi)) &&
                    !(g2_bits(&x, g2_l32(&x.W, g + 96u), oi) & g2_bit(oi))) {
                    g2_membership(&x, g, o, 0, 0x089A2198u);
                    continue;
                }
                const uint32_t oi2 = g2_lhu(o + 32u);
                if (g2_bits(&x, g2_l32(&x.W, g + 96u), oi2) & g2_bit(oi2)) {
                    const uint32_t n = g2_l32(&x.S, s + 120u), list = g2_l32(&x.S, s + 116u);
                    g2_s32(&x.S, s + 120u, n + 1u);
                    g2_s32(&x.WL, list + (n << 2), o);
                }
            }
            const uint32_t qn = g2_l32(&x.W, W + 124u), qa = g2_l32(&x.W, W + 120u);
            g2_s32(&x.W, W + 124u, qn + 1u);
            g2_s16(&x.Q, qa + (qn << 1), q);
            const uint32_t vw = g2_l32(&x.W, W + 116u) + vword;
            g2_s32(&x.B116, vw, g2_l32(&x.B116, vw) | qbit);
            g2_collect(&x, g2_l32(&x.OT, g2_l32(&x.W, W + 80u) + (q << 2)), NULL);
        }
    }
    /* 3. pairs and contacts of each queued object */
    for (uint32_t qi = 0; qi < g2_l32(&x.W, W + 124u); qi++) {
        const uint32_t p0 = g2_l32(&x.S, s + 132u), k0 = g2_l32(&x.S, s + 144u);
        const uint32_t found = g2_object_pairs(&x, W, g2_l16(&x.Q, g2_l32(&x.W, W + 120u) + 2u * qi),
                                               g2_l32(&x.S, s + 128u) + p0 * 20u, g2_l32(&x.S, s + 136u) - p0,
                                               g2_l32(&x.W, W + 128u), g2_l32(&x.W, W + 112u), 0x089A22ECu);
        uint32_t n = g2_l32(&x.S, s + 132u) + found;
        g2_s32(&x.S, s + 132u, n);
        uint32_t arr = g2_l32(&x.S, s + 128u);
        for (uint32_t k = p0; k < n;) {
            const uint32_t p = arr + k * 20u;
            const uint32_t b = g2_l32(&x.PA, p + 8u), a = g2_l32(&x.PA, p);
            const uint32_t ga = phys_r32(a + 36u);
            if (ga && g2_ptest(&x, g2_l32(&x.W, ga + 100u), g2_lhu(a + 32u))) { k++; continue; }
            const uint32_t gb = phys_r32(b + 36u);
            if (gb && g2_ptest(&x, g2_l32(&x.W, gb + 100u), g2_lhu(b + 32u))) { k++; continue; }
            n--;
            g2_s32(&x.S, s + 132u, n);
            const uint32_t src = arr + n * 20u;
            for (uint32_t w = 0; w < 20u; w += 4u) g2_s32(&x.PA, p + w, g2_l32(&x.PA, src + w));
            n = g2_l32(&x.S, s + 132u); arr = g2_l32(&x.S, s + 128u);
        }
        const uint32_t kc = g2_l32(&x.S, s + 144u);
        const uint32_t made = g2_pair_contacts(&x, s, arr + p0 * 20u, n - p0, g2_l32(&x.S, s + 140u) + kc * 224u,
                                               g2_l32(&x.S, s + 148u) - k0, 0x089A2428u);
        const uint32_t kn = g2_l32(&x.S, s + 144u) + made;
        g2_s32(&x.S, s + 144u, kn);
        for (uint32_t k = k0; k < g2_l32(&x.S, s + 144u); k++) {
            const uint32_t ct = g2_l32(&x.S, s + 140u) + k * 224u;
            const uint32_t a = g2_l32(&x.CT, ct + 180u), ga = phys_r32(a + 36u);
            if (ga && g2_ptest(&x, g2_l32(&x.W, ga + 100u), g2_lhu(a + 32u))) g2_visit(&x, a);
            const uint32_t b = g2_l32(&x.CT, ct + 188u), gb = phys_r32(b + 36u);
            if (gb && g2_ptest(&x, g2_l32(&x.W, gb + 100u), g2_lhu(b + 32u))) g2_visit(&x, b);
        }
    }
    /* 4. present-but-asleep objects with flag 2 */
    for (uint32_t wi = 0; wi < g2_l32(&x.W, W + 4u); wi++) {
        const uint32_t bits = g2_l32(&x.B96, g2_l32(&x.W, W + 96u) + (wi << 2)) & ~g2_l32(&x.B92, g2_l32(&x.W, W + 92u) + (wi << 2));
        if (!bits) continue;
        for (uint32_t bit = 0; bit < 32u; bit++) {
            if (!(bits & (1u << bit))) continue;
            const uint32_t o = g2_l32(&x.OT, g2_l32(&x.W, W + 80u) + (((wi * 32u + bit) & 0xFFFFu) << 2));
#if G2_DIRECT
            if (phys_r32(o + 8u) & 2u) { g2_pflush(&x); g1_deactivate_object(W, o); }   /* mc round 2: 0899E604 as C */
#else
            if (phys_r32(o + 8u) & 2u) { PA0 = W; PA1 = o; g2_pcall(&x, 0x0899E604u, 0x089A2598u); }
#endif
        }
    }
    /* 5. compact the woken list and the constraint list */
    for (uint32_t i = 0, n = g2_l32(&x.S, s + 120u); i < n;) {
        const uint32_t list = g2_l32(&x.S, s + 116u), slot = list + (i << 2);
        const uint32_t o = g2_l32(&x.WL, slot), g = phys_r32(o + 36u);
        if (g && g2_ptest(&x, g2_l32(&x.W, g + 96u), g2_lhu(o + 32u))) { i++; continue; }
        n--;
        g2_s32(&x.S, s + 120u, n);
        g2_s32(&x.WL, slot, g2_l32(&x.WL, list + (n << 2)));
        n = g2_l32(&x.S, s + 120u);
    }
    for (uint32_t i = 0, n = g2_l32(&x.S, s + 184u); i < n;) {
        const uint32_t list = g2_l32(&x.S, s + 180u), slot = list + (i << 2);
        const uint32_t c = g2_l32(&x.CL, slot);
        const uint32_t a = phys_r32(c + 80u), ga = phys_r32(a + 36u);
        if (ga && g2_ptest(&x, g2_l32(&x.W, ga + 96u), g2_lhu(a + 32u))) { i++; continue; }
        const uint32_t b = phys_r32(c + 88u), gb = phys_r32(b + 36u);
        if (gb && g2_ptest(&x, g2_l32(&x.W, gb + 96u), g2_lhu(b + 32u))) { i++; continue; }
        n--;
        g2_s32(&x.S, s + 184u, n);
        g2_s32(&x.CL, slot, g2_l32(&x.CL, list + (n << 2)));
        n = g2_l32(&x.S, s + 184u);
    }
    g2_pflush(&x);
    g2_frame_leave(80u);
    return s;
}
PHYS_ENTRY(089A1FA4) { PV0 = g2_rebuild_pairs(PA0); }

/* ---- 089A275C BuildSolverIslandsAndMarkInactiveGroups ---------------------
 * Island build (089C5A08 on the woken objects, constraints and contacts),
 * then every instance record is marked inactive (+24 bit 0) unless one of
 * its bodies, contacts (+4 chain) or joints (+8/+16) touches an object that
 * is in the island set of its world (+92 bit). */
static int g2_awake92(g2_pctx *x, uint32_t o) { const uint32_t g = phys_r32(o + 36u); return g && g2_ptest(x, g2_l32(&x->W, g + 92u), g2_lhu(o + 32u)); }
uint32_t g2_build_islands(uint32_t s)
{
    g2_pctx x; g2_pctx_open(&x, s);
    phys_w32(g2_l32(&x.S, s + 216u), g2_l32(&x.S, s + 124u));
    phys_w32(g2_l32(&x.S, s + 216u) + 4u, 0);
    const uint32_t frame = g2_frame_enter(32u);   /* stack arguments at +0, +4 */
    phys_w32(frame + 0u, g2_l32(&x.S, s + 140u));
    phys_w32(frame + 4u, g2_l32(&x.S, s + 144u));
#if G2_DIRECT
    /* mc round 2: 089C5A08 as C (g6_islands.c) */
    g2_pflush(&x);
    g6_rebuild_islands(s + 196u, g2_l32(&x.S, s + 216u), g2_l32(&x.S, s + 220u), g2_l32(&x.S, s + 224u),
                       g2_l32(&x.S, s + 116u), g2_l32(&x.S, s + 120u), g2_l32(&x.S, s + 180u), g2_l32(&x.S, s + 184u),
                       g2_l32(&x.S, s + 140u), g2_l32(&x.S, s + 144u));
    (void)frame;
#else
    PA0 = s + 196u; PA1 = g2_l32(&x.S, s + 216u); PA2 = g2_l32(&x.S, s + 220u); PA3 = g2_l32(&x.S, s + 224u);
    PT0 = g2_l32(&x.S, s + 116u); PT1 = g2_l32(&x.S, s + 120u); PT2 = g2_l32(&x.S, s + 180u); PT3 = g2_l32(&x.S, s + 184u);
    g2_pcall(&x, 0x089C5A08u, 0x089A27B4u);
#endif
    for (uint32_t i = 0; i < g2_l32(&x.S, s + 200u); i++) {
        uint32_t r = g2_l32(&x.S, s + 212u) + 40u * i;
        g2_s32(&x.RC, r + 24u, g2_l32(&x.RC, r + 24u) & ~1u);
        r = g2_l32(&x.S, s + 212u) + 40u * i;
        int active = 0;
        const uint32_t nb = g2_l32(&x.RC, r + 12u), bl = g2_l32(&x.RC, r);
        for (uint32_t j = 0; j < nb && !active; j++) active = g2_awake92(&x, phys_r32(bl + 4u * j));
        for (uint32_t k = g2_l32(&x.RC, r + 4u); k && !active; k = g2_l32(&x.CT, k + 220u)) {
            const int ha = g2_l16(&x.CT, k + 184u) != 0xFFFFu, hb = g2_l16(&x.CT, k + 192u) != 0xFFFFu;
            active = (ha && g2_awake92(&x, g2_l32(&x.CT, k + 180u))) || (hb && g2_awake92(&x, g2_l32(&x.CT, k + 188u)));
        }
        const uint32_t nj = g2_l32(&x.RC, r + 16u), jl = g2_l32(&x.RC, r + 8u);
        for (uint32_t j = 0; j < nj && !active; j++) {
            const uint32_t c = phys_r32(jl + 4u * j);
            const int ha = g2_lhu(c + 84u) != 0xFFFFu, hb = g2_lhu(c + 92u) != 0xFFFFu;
            active = (ha && g2_awake92(&x, phys_r32(c + 80u))) || (hb && g2_awake92(&x, phys_r32(c + 88u)));
        }
        if (!active) g2_s32(&x.RC, r + 24u, g2_l32(&x.RC, r + 24u) | 1u);
    }
    g2_pflush(&x);
    g2_frame_leave(32u);
    return s;
}
PHYS_ENTRY(089A275C) { PV0 = g2_build_islands(PA0); }

/* ---- 089A343C UpdatePhysicsSleepingFlagsFromThresholds --------------------
 * Thresholds t0..t3 = (s +12..+24)^2. For each active instance record
 * (+24 & 3 clear) and each member body b: b goes to sleep (0899E5BC with
 * 0) when it may sleep (+8 bit 0) and every part's two vector pairs (a
 * 32-byte record in each of two tables) have squared lengths <= the
 * thresholds; else it is kept awake (1). */
static float g2_len2(const float *v)
{
    const float x = v[0], y = v[1];
    const float xx = phys_fmul(x, x);
    const float z = v[2];
    return phys_fadd(phys_fadd(xx, phys_fmul(y, y)), phys_fmul(z, z));
}
/* a 32-byte vector pair record, read whole (the loop only reads) */
static inline void g2_get32b(float *d, uint32_t a)
{
    const void *p = phys_map(a, 32u);
    if (p) memcpy(d, p, 32u);
    else for (uint32_t i = 0; i < 8u; i++) d[i] = phys_rf(a + 4u * i);
}
uint32_t g2_update_sleep_flags(uint32_t s)
{
    g2_frame_enter(48u);
    g2_pctx x; g2_pctx_open(&x, s);
    const float t0 = phys_fmul(g2_lf(&x.S, s + 12u), g2_lf(&x.S, s + 12u)), t1 = phys_fmul(g2_lf(&x.S, s + 16u), g2_lf(&x.S, s + 16u));
    const float t2 = phys_fmul(g2_lf(&x.S, s + 20u), g2_lf(&x.S, s + 20u)), t3 = phys_fmul(g2_lf(&x.S, s + 24u), g2_lf(&x.S, s + 24u));
    for (uint32_t i = 0; i < g2_l32(&x.S, s + 200u); i++) {
        const uint32_t r = g2_l32(&x.S, s + 212u) + 40u * i;
        if (g2_l32(&x.RC, r + 24u) & 3u) continue;
        for (uint32_t j = 0; j < g2_l32(&x.RC, r + 12u); j++) {
            const uint32_t b = phys_r32(g2_l32(&x.RC, r) + 4u * j);
            const uint32_t g = phys_r32(b + 36u);
            uint32_t still = phys_r32(b + 8u) & 1u;
            if (still) {
                const uint32_t np = g2_lhu(b + 12u);
                uint32_t part = phys_r32(b + 16u);
                for (uint32_t k = 0; k < np; k++, part += 12u) {
                    const uint32_t e = phys_r32(part + 4u);
                    const uint32_t tab = phys_r32(phys_r32(e) + 16u), off = phys_r32(e + 4u) << 5;
                    float v[8];
                    g2_get32b(v, phys_r32(tab + 8u) + off);
                    if (!(g2_len2(v) <= t0) || !(g2_len2(v + 4) <= t1)) { still = 0; break; }
                    g2_get32b(v, phys_r32(tab + 64u) + off);
                    if (!(g2_len2(v) <= t2) || !(g2_len2(v + 4) <= t3)) { still = 0; break; }
                }
            }
            g2_membership(&x, g, b, still ? 0u : 1u, 0x089A361Cu);
        }
    }
    g2_pflush(&x);
    g2_frame_leave(48u);
    return s;
}
PHYS_ENTRY(089A343C) { PV0 = g2_update_sleep_flags(PA0); }
