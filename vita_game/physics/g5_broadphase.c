/* Fable PX group G5: the broadphase of the physics engine as Vita C.
 *
 * An eight-way bounds tree over at most 1023 objects (the "tree", T below)
 * finds the object pairs whose boxes overlap and records them in a paired
 * adjacency arena (089BB1E0 links a pair, 089BB2F8 unlinks every pair of an
 * object, 089BB410 lists an object's partners). Names: sho-rea-decomp and
 * research/rea-native-migration/function-names.csv.
 *
 * Boxes are 32 bytes: the upper corner xyz at +0, the lower corner xyz at
 * +16 (words +12 and +28 unused by the arithmetic).
 *
 * Arithmetic and comparisons are the PSP's COP1 (phys_fmul/fadd/fsub,
 * ordered compares), operand order as in the MIPS. The C functions take C
 * arguments (g5_api.h); the guest registers an original leaves for its
 * caller (v0, v1, f0, f1, hi/lo and, for 089BC14C, which the compiler let
 * clobber s0-s7, those too) are recorded in a g5_regs and written by the
 * guest entries only. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_api.h"

void physics_reference_089BB1E0(void), physics_reference_089BB2F8(void), physics_reference_089BB410(void);
void physics_reference_089BBB0C(void), physics_reference_089BC14C(void), physics_reference_089BC4CC(void);
void physics_reference_089BC78C(void), physics_reference_089BCA84(void), physics_reference_089BCAFC(void);
void physics_reference_089BB7CC(void), physics_reference_089BCF60(void);
void psp_func_088FD98C(void);

/* ---- the tree ------------------------------------------------------------ */
#define G5T_BOX        0x0000u  /* [obj] 32-byte box */
#define G5T_ROOT       0x7FE0u  /* the root's box */
#define G5T_OBJLOC     0x8020u  /* u16 [obj]: node << 6 | slot (0x3F: the node's own list) */
#define G5T_LINK       0x881Eu  /* [link] 4 bytes: u16 obj (0x8000 = straddles the split), u16 next */
#define G5T_LINKFREE   0x981Au  /* u16 head of the free links */
#define G5T_NODE       0x981Cu  /* [node] 20 bytes: u32 own list | parent << 10 | slot << 20, u16 slot[8] */
#define G5T_GROUP      0xB810u  /* u16 [obj] collision group */
#define G5T_NODEFREE   0xC00Eu  /* u16 head of the free nodes */
#define G5T_ADJ        0xC010u  /* the paired adjacency arena */
#define G5T_MARGIN     0xC014u  /* float box margin */
#define G5T_FILTER     0xC018u  /* group-pair filter: +4 stride, +12 bit words */
#define G5T_SIZE       0xC01Cu
#define G5NIL          0x3FFu
#define G5SLOT_LEAF    0x8000u  /* a slot that holds a list (not a child node) */
#define G5LINK_NEXT(l) (G5T_LINK + (uint32_t)(l) * 4u + 2u)
#define G5LINK_OBJ(l)  (G5T_LINK + (uint32_t)(l) * 4u)
#define G5NODE_W0(n)   (G5T_NODE + (uint32_t)(n) * 20u)
#define G5NODE_SLOT(n, s) (G5T_NODE + (uint32_t)(n) * 20u + 4u + 2u * (uint32_t)(s))

#define G5_SCRATCH_PTR 0x089ED7C8u  /* word: the broadphase scratch G */
#define G5G_SPLIT   0u      /* box: the 0.6/0.4 split point of the node being walked */
#define G5G_QUERY   32u     /* box: the expanded box of the object being inserted */
#define G5G_BOXES   64u     /* box stack of the walk */
#define G5G_NODES   10304u  /* u16 node stack of the walk */
#define G5G_MAP     (G5G_NODES + 0x400u)
#define G5BP_VISITS 0x08CF9074u
#define G5BP_PAIRS  0x08CF9078u
#define G5F06 0x3F19999Au   /* 0.6f */
#define G5F04 0x3ECCCCCCu   /* 0.4f (0.39999998) */

typedef float g5_box[8];
static void g5b_box_ld(const g5_span *s, uint32_t off, g5_box b) {
    for (int i = 0; i < 8; i++) b[i] = g5_sldf(s, off + 4u * (uint32_t)i);
}
static int g5b_box_ld_guest(uint32_t a, g5_box b) {
    const uint8_t *p = phys_map(a, 32);
    if (!p) return 0;
    memcpy(b, p, 32); return 1;
}

/* ---- the paired adjacency arena: header {n, m, nodes, u16 free}, nodes of 8
 * bytes {u16 prev, u16 next, u16 partner, u16 twin}, n + 2m of them ------- */
#define G5ADJ_PREV 0u
#define G5ADJ_NEXT 2u
#define G5ADJ_OTHER 4u
#define G5ADJ_TWIN 6u
typedef struct { g5_span hdr, node; int ok; } g5_adj;
static int g5b_adj_open(g5_adj *a, uint32_t ctx) {
    a->ok = 0;
    if (!g5_span_map(&a->hdr, ctx, 16)) return 0;
    const uint32_t n = phys_ld32(a->hdr.h, 0), m = phys_ld32(a->hdr.h, 4), base = phys_ld32(a->hdr.h, 8);
    uint64_t count = (uint64_t)n + 2u * (uint64_t)m;
    if (count > 0x10000u) count = 0x10000u;
    if (!count || !g5_span_map(&a->node, base, (uint32_t)count * 8u)) g5_span_none(&a->node, base);
    a->ok = 1; return 1;
}
static void g5b_adj_close(g5_adj *a) { if (a->ok) { g5_span_flush(&a->hdr); g5_span_flush(&a->node); } }
static inline uint32_t g5b_adj_get(const g5_adj *a, uint32_t i, uint32_t f) { return g5_sld16(&a->node, i * 8u + f); }
static inline void g5b_adj_set(g5_adj *a, uint32_t i, uint32_t f, uint32_t v) { g5_sst16(&a->node, i * 8u + f, (uint16_t)v); }

/* 089BB1E0 LinkTwoFreeIndexNodesIntoPairLists: take two free nodes, make them
 * the twin entries "a sees b" and "b sees a", insert them at the head of a's
 * and b's lists. No free node: nothing. v0 = first node * 8 when linked. */
static void g5b_link_pair(g5_adj *A, uint32_t a, uint32_t b, g5_regs *R) {
    const uint32_t n1 = g5_sld16(&A->hdr, 12);
    if (n1 == 0xFFFFu) return;
    const uint32_t n2 = g5b_adj_get(A, n1, G5ADJ_NEXT);
    g5_sst16(&A->hdr, 12, (uint16_t)n2);
    g5_sst16(&A->hdr, 12, (uint16_t)g5b_adj_get(A, n2, G5ADJ_NEXT));
    g5b_adj_set(A, n1, G5ADJ_OTHER, b); g5b_adj_set(A, n1, G5ADJ_TWIN, n2);
    g5b_adj_set(A, n2, G5ADJ_OTHER, a); g5b_adj_set(A, n2, G5ADJ_TWIN, n1);
    a &= 0xFFFFu;
    const uint32_t an = g5b_adj_get(A, a, G5ADJ_NEXT);
    g5b_adj_set(A, n1, G5ADJ_NEXT, an); g5b_adj_set(A, n1, G5ADJ_PREV, a);
    g5b_adj_set(A, an, G5ADJ_PREV, n1); g5b_adj_set(A, a, G5ADJ_NEXT, n1);
    b &= 0xFFFFu;
    const uint32_t bn = g5b_adj_get(A, b, G5ADJ_NEXT);
    g5b_adj_set(A, n2, G5ADJ_NEXT, bn); g5b_adj_set(A, n2, G5ADJ_PREV, b);
    g5b_adj_set(A, bn, G5ADJ_PREV, n2); g5b_adj_set(A, b, G5ADJ_NEXT, n2);
    G5_V0(R, n1 << 3);
}

PHYS_ENTRY(089BB1E0) {
    g5_adj A; g5_regs R = G5_REGS_INIT;
    if (!g5b_adj_open(&A, PA0)) { physics_reference_089BB1E0(); return; }
    g5b_link_pair(&A, PA1, PA2, &R);
    g5b_adj_close(&A);
    g5_regs_flush(&R);
}

/* 089BB2F8 RemoveAllPairedIndexAdjacencies: unlink every pair entry of obj
 * (and its twin from the partner's list), both back to the free list. */
static void g5b_unlink_all(g5_adj *A, uint32_t obj) {
    obj &= 0xFFFFu;
    for (;;) {
        const uint32_t e = g5b_adj_get(A, obj, G5ADJ_NEXT);
        if (e == obj) break;
        const uint32_t tw = g5b_adj_get(A, e, G5ADJ_TWIN), en = g5b_adj_get(A, e, G5ADJ_NEXT), ep = g5b_adj_get(A, e, G5ADJ_PREV);
        g5b_adj_set(A, en, G5ADJ_PREV, ep); g5b_adj_set(A, ep, G5ADJ_NEXT, en);
        const uint32_t tn = g5b_adj_get(A, tw, G5ADJ_NEXT), tp = g5b_adj_get(A, tw, G5ADJ_PREV);
        g5b_adj_set(A, tn, G5ADJ_PREV, tp); g5b_adj_set(A, tp, G5ADJ_NEXT, tn);
        g5b_adj_set(A, e, G5ADJ_NEXT, g5_sld16(&A->hdr, 12)); g5_sst16(&A->hdr, 12, (uint16_t)e);
        g5b_adj_set(A, tw, G5ADJ_NEXT, g5_sld16(&A->hdr, 12)); g5_sst16(&A->hdr, 12, (uint16_t)tw);
    }
}

PHYS_ENTRY(089BB2F8) {
    g5_adj A;
    if (!g5b_adj_open(&A, PA0)) { physics_reference_089BB2F8(); return; }
    g5b_unlink_all(&A, PA1);
    g5b_adj_close(&A);
}

/* 089BB410 CollectUnmaskedAdjacencyIndices(arena, obj, out u16[], mask bits,
 * t0 sort): the partners of obj whose bit in mask is clear, into out, in
 * list order, then (t0 != 0) bubble-sorted ascending. v0 = count. */
#define G5_COLLECT_MAX 4096
static void g5b_collect_ref(uint32_t arena, uint32_t obj, uint32_t out, uint32_t mask, uint32_t sort, g5_regs *R) {
    g5_regs_flush(R);
    PA0 = arena; PA1 = obj; PA2 = out; PA3 = mask; PT0 = sort;
    physics_reference_089BB410();
}
uint32_t g5_collect_partners(uint32_t arena, uint32_t obj_, uint32_t out, uint32_t mask, uint32_t sort, g5_regs *R) {
    const uint32_t obj = obj_ & 0xFFFFu;
    g5_adj A; g5_span M;
    if (!g5b_adj_open(&A, arena)) { g5b_collect_ref(arena, obj_, out, mask, sort, R); return PV0; }
    if (!g5_span_map(&M, mask, 128)) g5_span_none(&M, mask);   /* objects < 1024: 32 words */
    static uint16_t list[G5_COLLECT_MAX];
    uint32_t n = 0, v1 = 0; int v1set = 0;
    for (uint32_t e = g5b_adj_get(&A, obj, G5ADJ_NEXT); e != obj; e = g5b_adj_get(&A, e, G5ADJ_NEXT)) {
        const uint32_t o = g5b_adj_get(&A, e, G5ADJ_OTHER);
        v1 = g5_sld32(&M, (o >> 5) * 4u) & (1u << (o & 31u)); v1set = 1;
        if (!v1) {
            if (n == G5_COLLECT_MAX) { g5b_collect_ref(arena, obj_, out, mask, sort, R); return PV0; }   /* nothing written yet */
            v1 = out + 2u * n;
            list[n++] = (uint16_t)o;
        }
    }
    if (sort && n >= 2) {
        uint32_t k = n;
        do {
            k--;
            for (uint32_t i = 0; i < k; i++)
                if ((int32_t)list[i + 1] < (int32_t)list[i]) { const uint16_t t = list[i]; list[i] = list[i + 1]; list[i + 1] = t; }
        } while (k >= 2);
    }
    if (n) {
        uint8_t *p = phys_map(out, 2u * n);
        if (p) { memcpy(p, list, 2u * n); phys_dirty(out, 2u * n); }
        else for (uint32_t i = 0; i < n; i++) phys_w16(out + 2u * i, list[i]);
    }
    G5_V0(R, n); if (v1set) G5_V1(R, v1);
    return n;
}
PHYS_ENTRY(089BB410) {
    g5_regs R = G5_REGS_INIT;
    g5_collect_partners(PA0, PA1, PA2, PA3, PT0, &R);
    g5_regs_flush(&R);
}

/* 089BB510 TestBoundsAgainstWeightedInterior(a, b): 1 when a lies strictly
 * inside b's core, the box between the points 0.4 and 0.6 of the way through
 * b in every axis (such an object fits either half of every split). */
static uint32_t g5b_inside_core(const g5_box a, const g5_box b, g5_regs *R) {
    const float w6 = phys_float(G5F06), w4 = phys_float(G5F04);
    const float ly = g5_add(g5_mul(b[5], w6), g5_mul(b[1], w4));
    const float lx = g5_add(g5_mul(b[4], w6), g5_mul(b[0], w4));
    const float lz = g5_add(g5_mul(b[6], w6), g5_mul(b[2], w4));
    const float hx = g5_add(g5_mul(b[0], w6), g5_mul(b[4], w4));
    const float hy = g5_add(g5_mul(b[1], w6), g5_mul(b[5], w4));
    const float hz = g5_add(g5_mul(b[2], w6), g5_mul(b[6], w4));
    const uint32_t lo = (uint32_t)!g5_le(a[5], ly) * 2u + (uint32_t)!g5_le(a[4], lx) + (uint32_t)!g5_le(a[6], lz) * 4u;
    const uint32_t hi = (uint32_t)!g5_le(hy, a[1]) * 2u + (uint32_t)!g5_le(hx, a[0]) + (uint32_t)!g5_le(hz, a[2]) * 4u;
    G5_F(R, 0, g5_mul(b[1], w6)); G5_F(R, 1, g5_mul(b[0], w4));
    const uint32_t v = (lo | hi) == 7u;
    G5_V0(R, v);
    return v;
}

PHYS_ENTRY(089BB510) {
    g5_box a, b;
    if (!g5b_box_ld_guest(PA0, a) || !g5b_box_ld_guest(PA1, b)) {
        /* straddling or unmapped: element-wise checked loads */
        for (int i = 0; i < 8; i++) { a[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA0 + 4u * (uint32_t)i); b[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA1 + 4u * (uint32_t)i); }
    }
    g5_regs R = G5_REGS_INIT;
    g5b_inside_core(a, b, &R);
    g5_regs_flush(&R);
}

/* 089BB648 CombineBoundsComponentsByCornerMask(out, a, b, mask): per axis k
 * (bit k of mask = s), out = a * (1 - s) + b * s for the upper corner and
 * b * (1 - s) + a * s for the lower one: the octant of a split at b. Writes
 * the six coordinates; f0 = a.upper.x as the original leaves it. */
static void g5b_octant(float out[6], const g5_box a, const g5_box b, uint32_t mask, g5_regs *R) {
    const float one = 1.0f;
    const float sx = psp_cvt_s_w(mask & 1u), sy = psp_cvt_s_w((mask & 2u) >> 1), sz = psp_cvt_s_w((mask & 4u) >> 2);
    const float tx = g5_sub(one, sx), ty = g5_sub(one, sy), tz = g5_sub(one, sz);
    out[3] = g5_add(g5_mul(a[4], tx), g5_mul(b[4], sx));
    out[4] = g5_add(g5_mul(a[5], ty), g5_mul(b[5], sy));
    out[5] = g5_add(g5_mul(a[6], tz), g5_mul(b[6], sz));
    out[0] = g5_add(g5_mul(b[0], tx), g5_mul(a[0], sx));
    out[1] = g5_add(g5_mul(b[1], ty), g5_mul(a[1], sy));
    out[2] = g5_add(g5_mul(b[2], tz), g5_mul(a[2], sz));
    G5_F(R, 0, a[0]);
}
static void g5b_octant_store(g5_span *s, uint32_t off, const float o[6]) {
    g5_sstf(s, off + 16u, o[3]); g5_sstf(s, off + 20u, o[4]); g5_sstf(s, off + 24u, o[5]);
    g5_sstf(s, off + 0u, o[0]); g5_sstf(s, off + 4u, o[1]); g5_sstf(s, off + 8u, o[2]);
}
static void g5b_octant_host(g5_box dst, const float o[6]) {
    dst[0] = o[0]; dst[1] = o[1]; dst[2] = o[2]; dst[4] = o[3]; dst[5] = o[4]; dst[6] = o[5];
}

PHYS_ENTRY(089BB648) {
    g5_box a, b; float o[6];
    for (int i = 0; i < 8; i++) { a[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA1 + 4u * (uint32_t)i); b[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA2 + 4u * (uint32_t)i); }
    g5_regs R = G5_REGS_INIT;
    g5b_octant(o, a, b, PA3, &R);
    g5_span s; if (!g5_span_map(&s, PA0, 28)) g5_span_none(&s, PA0);
    g5b_octant_store(&s, 0, o); g5_span_flush(&s);
    g5_regs_flush(&R);
}

/* 089BB71C ComputeBoundsCornerOverlapMask(q, split): bit k of the result is
 * set when q reaches octant k of the box split at split (x picks 0x55/0xAA,
 * y 0x33/0xCC, z 0x0F/0xF0). */
static uint32_t g5b_octant_mask(const g5_box q, const g5_box s, g5_regs *R) {
    uint32_t v = g5_le(q[4], s[0]) ? 0xFFu : 0xAAu;
    if (g5_lt(q[0], s[4])) v &= 0x55u;
    if (!g5_le(q[5], s[1])) v &= 0xCCu;
    if (g5_lt(q[1], s[5])) v &= 0x33u;
    if (!g5_le(q[6], s[2])) v &= 0xF0u;
    if (g5_lt(q[2], s[6])) v &= 0x0Fu;
    G5_V0(R, v);
    return v;
}

PHYS_ENTRY(089BB71C) {
    g5_box q, s;
    for (int i = 0; i < 8; i++) { q[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA0 + 4u * (uint32_t)i); s[i] = (i & 3) == 3 ? 0.0f : phys_rf(PA1 + 4u * (uint32_t)i); }
    g5_regs R = G5_REGS_INIT;
    g5b_octant_mask(q, s, &R);
    g5_regs_flush(&R);
}

/* 089BB7CC ChooseBlendedBoundsCornerWithRandomTieBreak(out, q, box): the
 * octant of box (split 0.6 / 0.4 of the way through it) that holds q
 * entirely, axes where q fits either half decided by a random bit; writes
 * that octant to out and returns it, 0xFFFF when q fits no octant. The random
 * draw (088FD98C) comes first, as in the original. */
static uint32_t g5b_choose_octant(g5_box out, const g5_box q, const g5_box b, g5_regs *R) {
    if (R) {   /* the rand entry also leaves hi/lo (old * 41C64E6D) and v0 */
        const uint64_t prod = (uint64_t)((int64_t)(int32_t)phys_r32(phys_r32(0x089F5D54u) + 88) * (int64_t)(int32_t)0x41C64E6Du);
        g5_rhilo(R, (uint32_t)(prod >> 32), (uint32_t)prod);
    }
    const uint32_t r = g1_rand();
    G5_V0(R, r);
    const float w6 = phys_float(G5F06), w4 = phys_float(G5F04);
    g5_box l;
    l[4] = g5_add(g5_mul(b[4], w6), g5_mul(b[0], w4));
    l[5] = g5_add(g5_mul(b[5], w6), g5_mul(b[1], w4));
    l[6] = g5_add(g5_mul(b[6], w6), g5_mul(b[2], w4));
    l[0] = g5_add(g5_mul(b[0], w6), g5_mul(b[4], w4));
    const float f1 = g5_mul(b[1], w6);
    l[1] = g5_add(f1, g5_mul(b[5], w4));
    l[2] = g5_add(g5_mul(b[2], w6), g5_mul(b[6], w4));
    l[3] = l[7] = 0.0f;
    G5_F(R, 0, w4); G5_F(R, 1, f1);
    const uint32_t lo = ((uint32_t)!g5_le(q[5], l[5]) * 2u + (uint32_t)!g5_le(q[4], l[4]) + (uint32_t)!g5_le(q[6], l[6]) * 4u) & 0xFFFFu;
    const uint32_t hi = ((uint32_t)!g5_le(l[1], q[1]) * 2u + (uint32_t)!g5_le(l[0], q[0]) + (uint32_t)!g5_le(l[2], q[2]) * 4u) & 0xFFFFu;
    const uint32_t both = lo & hi;
    if ((lo | hi) != 7u) { G5_V0(R, 0xFFFFu); return 0xFFFFu; }
    const uint32_t oct = ((lo & ~both) | (r & both)) & 0xFFFFu;
    float o[6]; g5b_octant(o, b, l, oct, R); g5b_octant_host(out, o);
    G5_V0(R, oct);
    return oct;
}

PHYS_ENTRY(089BB7CC) {
    const uint32_t out = PA0;
    g5_box q, b, o;
    if (!g5b_box_ld_guest(PA1, q) || !g5b_box_ld_guest(PA2, b)) { physics_reference_089BB7CC(); return; }
    memcpy(o, q, sizeof o);
    g5_regs R = G5_REGS_INIT;
    if (g5b_choose_octant(o, q, b, &R) != 0xFFFFu) {
        g5_span s; if (!g5_span_map(&s, out, 28)) g5_span_none(&s, out);
        const float w[6] = { o[0], o[1], o[2], o[4], o[5], o[6] };
        g5b_octant_store(&s, 0, w); g5_span_flush(&s);
    }
    g5_regs_flush(&R);
}

/* ---- the walk ------------------------------------------------------------
 * T is mapped whole (G5T_SIZE); offsets that a 10-bit index bounds (object
 * boxes, links, an object's group) are read in place, node offsets (16-bit
 * indices) through the span. */
typedef struct {
    g5_span T, G;
    g5_adj A; int adj_open;
    g5_span F, Fbits; int filt_open; uint32_t stride;
    uint32_t nv, np;
    g5_regs *R;
    int split; uint32_t s[8];   /* 089BC14C ran: the s0-s7 it leaves (see g5b_split) */
} g5_walk;

static inline float g5b_tf(const g5_walk *w, uint32_t off) { return phys_ldf(w->T.h, off); }   /* off < G5T_SIZE */
static inline uint32_t g5b_t16(const g5_walk *w, uint32_t off) { return phys_ld16(w->T.h, off); }

/* The group-pair filter: header {?, stride, ?} and its bit words; bit
 * g * stride + h for the groups g, h of the pair. */
static void g5b_filter_open(g5_walk *w, uint32_t F) {
    w->filt_open = 1;
    if (!g5_span_map(&w->F, F, 12)) g5_span_none(&w->F, F);
    w->stride = g5_sld32(&w->F, 4);
    uint64_t bits = (uint64_t)w->stride * w->stride;
    if (bits > 0x40000u) bits = 0x40000u;
    if (!g5_span_map(&w->Fbits, F + 12u, (uint32_t)((bits + 31u) >> 5) * 4u + 4u)) g5_span_none(&w->Fbits, F + 12u);
}

static void g5b_walk_list(g5_walk *w, uint32_t link, const g5_box q, uint32_t obj) {
    while (link != G5NIL) {
        const uint32_t o = g5b_t16(w, G5LINK_OBJ(link)) & G5NIL;
        w->nv++;
        const uint32_t b = G5T_BOX + o * 32u;
        if (g5_le(g5b_tf(w, b + 16), q[0]) && g5_le(q[4], g5b_tf(w, b + 0)) &&
            g5_le(g5b_tf(w, b + 20), q[1]) && g5_le(q[5], g5b_tf(w, b + 4)) &&
            g5_le(g5b_tf(w, b + 24), q[2]) && g5_le(q[6], g5b_tf(w, b + 8))) {
            const uint32_t F = phys_ld32(w->T.h, G5T_FILTER);
            int skip = 0;
            if (F) {
                if (!w->filt_open || w->F.base != F) g5b_filter_open(w, F);
                const uint32_t g = g5_sld16(&w->T, G5T_GROUP + 2u * obj);
                const int64_t p = (int64_t)(int32_t)g * (int64_t)(int32_t)w->stride;
                g5_rhilo(w->R, (uint32_t)((uint64_t)p >> 32), (uint32_t)p);   /* mult */
                const uint32_t bit = (uint32_t)p + g5b_t16(w, G5T_GROUP + 2u * o);
                skip = (g5_sld32(&w->Fbits, (bit >> 5) * 4u) & (1u << (bit & 31u))) != 0;
            }
            if (!skip) {
                w->np++;
                if (!w->adj_open) { g5b_adj_open(&w->A, phys_ld32(w->T.h, G5T_ADJ)); w->adj_open = 1; }
                if (w->A.ok) g5b_link_pair(&w->A, obj, o, w->R);
                else {   /* unmapped arena header: the guest function, exactly */
                    const uint32_t s4 = PA0, s5 = PA1, s6 = PA2;
                    g5_regs_flush(w->R);
                    PA0 = phys_ld32(w->T.h, G5T_ADJ); PA1 = obj; PA2 = o; physics_reference_089BB1E0();
                    G5_V0(w->R, PV0); PA0 = s4; PA1 = s5; PA2 = s6;
                }
            }
        }
        link = g5b_t16(w, G5LINK_NEXT(link));
    }
}

/* 089BBB0C TraverseEightWayBoundsAndReportFilteredPairs(T, q, obj): walk the
 * tree depth first from the root; every object listed at a node, or in an
 * octant slot q reaches, whose box overlaps q (closed intervals) and whose
 * group pair the filter allows, is linked with obj in the adjacency arena.
 * Child boxes are the octants of the parent split 0.6 / 0.4. */
static void g5b_report_pairs(g5_walk *w, const g5_box q, uint32_t obj) {
    g5_span *T = &w->T, *G = &w->G;
    g5_box cur, split;
    for (uint32_t k = 0; k < 32u; k += 4) g5_sst32(G, G5G_BOXES + k, phys_ld32(T->h, G5T_ROOT + k));
    g5_sst16(G, G5G_NODES, 0);
    const float w6 = phys_float(G5F06), w4 = phys_float(G5F04);
    int32_t count = 1; uint32_t soff = 2;
    do {
        count--; soff -= 2;
        g5b_box_ld(G, G5G_BOXES + (uint32_t)count * 32u, cur);
        const uint32_t node = g5_sld16(G, G5G_NODES + soff);
        const uint32_t rec = G5NODE_W0(node);
        g5b_walk_list(w, g5_sld32(T, rec) & G5NIL, q, obj);
        split[4] = g5_add(g5_mul(cur[4], w6), g5_mul(cur[0], w4));
        split[5] = g5_add(g5_mul(cur[5], w6), g5_mul(cur[1], w4));
        split[6] = g5_add(g5_mul(cur[6], w6), g5_mul(cur[2], w4));
        split[0] = g5_add(g5_mul(cur[0], w6), g5_mul(cur[4], w4));
        split[1] = g5_add(g5_mul(cur[1], w6), g5_mul(cur[5], w4));
        split[2] = g5_add(g5_mul(cur[2], w6), g5_mul(cur[6], w4));
        for (int i = 0; i < 3; i++) { g5_sstf(G, G5G_SPLIT + 4u * (uint32_t)i, split[i]); g5_sstf(G, G5G_SPLIT + 16u + 4u * (uint32_t)i, split[4 + i]); }
        split[3] = g5_sldf(G, G5G_SPLIT + 12u); split[7] = g5_sldf(G, G5G_SPLIT + 28u);
        const uint32_t mask = g5b_octant_mask(q, split, w->R);
        for (uint32_t s = 0; s < 8; s++) {
            if (!(mask & (1u << s))) continue;
            const uint32_t c = g5_sld16(T, rec + 4u + 2u * s);
            if (!(c & G5SLOT_LEAF)) {
                g5_sst16(G, G5G_NODES + soff, (uint16_t)c);
                float o[6]; g5b_octant(o, cur, split, s, w->R);
                g5b_octant_store(G, G5G_BOXES + (uint32_t)count * 32u, o);
                count++; soff += 2;
            } else {
                g5b_walk_list(w, c & G5NIL, q, obj);
            }
        }
    } while (count > 0);
    G5_F(w->R, 1, w4); G5_V1(w->R, G5NIL);
}

static int g5b_walk_open(g5_walk *w, uint32_t T, g5_regs *R) {
    memset(w, 0, sizeof *w);
    w->R = R;
    if (!g5_span_map(&w->T, T, G5T_SIZE)) return 0;
    const uint32_t G = phys_r32(G5_SCRATCH_PTR);
    if (!g5_span_map(&w->G, G, G5G_MAP)) g5_span_none(&w->G, G);
    return 1;
}
static void g5b_walk_close(g5_walk *w) {
    if (w->nv || w->np) {
        uint8_t *c = phys_map(G5BP_VISITS, 8);
        if (c) {
            phys_st32(c, 0, phys_ld32(c, 0) + w->nv); phys_st32(c, 4, phys_ld32(c, 4) + w->np);
            phys_dirty(G5BP_VISITS, 8);
        } else {
            if (w->nv) phys_w32(G5BP_VISITS, phys_r32(G5BP_VISITS) + w->nv);
            if (w->np) phys_w32(G5BP_PAIRS, phys_r32(G5BP_PAIRS) + w->np);
        }
    }
    if (w->adj_open) g5b_adj_close(&w->A);
    g5_span_flush(&w->T); g5_span_flush(&w->G);
}

/* q is read once: it must not lie in the scratch the walk writes */
static int g5b_query_ok(uint32_t q, uint32_t G) { return q == G + G5G_QUERY || q + 32u <= G || q >= G + G5G_MAP; }

void g5_report_pairs(uint32_t T, uint32_t q, uint32_t obj, g5_regs *R) {
    const uint32_t G = phys_r32(G5_SCRATCH_PTR);
    g5_box qb; g5_walk w;
    if (!g5b_query_ok(q, G) || !g5b_box_ld_guest(q, qb) || !g5b_walk_open(&w, T, R)) {
        g5_regs_flush(R); PA0 = T; PA1 = q; PA2 = obj; physics_reference_089BBB0C(); return;
    }
    g5b_report_pairs(&w, qb, obj & 0xFFFFu);
    g5b_walk_close(&w);
}
PHYS_ENTRY(089BBB0C) {
    g5_regs R = G5_REGS_INIT;
    g5_report_pairs(PA0, PA1, PA2, &R);
    g5_regs_flush(&R);
}

/* 089BC14C SplitBroadphaseOctantNode(T, node, slot, box): slot of node (a
 * list grown too long) becomes a new child node; each listed object moves to
 * the child's octant that holds it (a random-tie choice, 089BB7CC), keeps
 * its straddle flag only if it still lies inside the child's core (089BB510),
 * or to the child's own list when it holds no octant. */
static void g5b_split(g5_walk *w, uint32_t node, uint32_t slot, const g5_box box) {
    g5_span *T = &w->T;
    node &= 0xFFFFu; slot &= 0xFFFFu;
    const uint32_t nn = g5_sld16(T, G5T_NODEFREE);
    const uint32_t c = g5_sld16(T, G5NODE_SLOT(node, slot));
    g5_sst16(T, G5T_NODEFREE, (uint16_t)g5_sld32(T, G5NODE_W0(nn)));
    g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)nn);
    g5_sst32(T, G5NODE_W0(nn), (slot << 20) | (node << 10) | G5NIL);
    for (uint32_t i = 0; i < 8; i++) g5_sst16(T, G5NODE_SLOT(nn, i), 0x83FFu);
    uint32_t l = c & G5NIL, s0 = 0; int looped = 0;
    while (l != G5NIL) {
        looped = 1;
        const uint32_t next = g5_sld16(T, G5LINK_NEXT(l));
        const uint32_t ow = g5_sld16(T, G5LINK_OBJ(l)), obj = ow & G5NIL;
        s0 = obj;
        if (ow & 0x8000u) {
            g5_box ob, oct; g5b_box_ld(T, G5T_BOX + obj * 32u, ob);
            /* A flagged object lies inside the slot box's core, so it always
             * gets an octant; the original would read its uninitialised
             * stack box if 089BB7CC returned 0xFFFF here. */
            for (int i = 0; i < 8; i++) oct[i] = 0.0f;
            const uint32_t o = g5b_choose_octant(oct, ob, box, w->R) & 0xFFFFu;
            s0 = o;
            g5_sst16(T, G5LINK_NEXT(l), (uint16_t)(g5_sld16(T, G5NODE_SLOT(nn, o)) & G5NIL));
            g5_sst16(T, G5NODE_SLOT(nn, o), (uint16_t)((g5_sld16(T, G5NODE_SLOT(nn, o)) & 0xFC00u) | l));
            g5_sst16(T, G5T_OBJLOC + 2u * obj, (uint16_t)((nn << 6) | (o & 0x3Fu)));
            if (g5b_inside_core(ob, oct, w->R)) {
                s0 = T->base + nn * 20u + 2u * o + 0x10000u;   /* the original leaves this address in s0 */
                const uint32_t ch = g5_sld16(T, G5NODE_SLOT(nn, o));
                if ((ch & 0x7C00u) != 0x7C00u) g5_sst16(T, G5NODE_SLOT(nn, o), (uint16_t)(ch + 1024u));
            } else {
                g5_sst16(T, G5LINK_OBJ(l), (uint16_t)(g5_sld16(T, G5LINK_OBJ(l)) & 0x7FFFu));
            }
        } else {
            g5_sst16(T, G5LINK_NEXT(l), (uint16_t)(g5_sld32(T, G5NODE_W0(nn)) & G5NIL));
            g5_sst32(T, G5NODE_W0(nn), (g5_sld32(T, G5NODE_W0(nn)) & 0xFFFFFC00u) | l);
            g5_sst16(T, G5T_OBJLOC + 2u * obj, (uint16_t)((nn << 6) | 0x3Fu));
        }
        l = next;
    }
    /* The original uses s0-s7 without saving them (its only caller chain,
     * 089BC4CC from 089BC78C, saves them in 089BC78C): the guest-ABI entries
     * of 089BC14C and 089BC4CC leave these values, 089BC78C does not. */
    w->split = 1;
    for (int i = 0; i < 8; i++) w->s[i] = PR(16 + i);
    w->s[1] = T->base; w->s[3] = nn; w->s[5] = 0x10000u; w->s[2] = G5NIL;
    if (looped) { w->s[4] = 0x10000u; w->s[7] = 0x10000u; w->s[6] = G5NIL; w->s[0] = s0; }
}

/* 089BC4CC InsertPackedIndexAndUpdateBucketOccupancy(T, obj, node, slot, t0
 * box): put obj into node's own list (slot 0xFFFF) or into the octant slot;
 * an object inside the slot box's core counts towards the slot's occupancy
 * (bits 10-14), and four of them split the slot. */
static void g5b_insert(g5_walk *w, uint32_t obj, uint32_t node, uint32_t slot, const g5_box box) {
    g5_span *T = &w->T;
    node &= 0xFFFFu; slot &= 0xFFFFu; obj &= 0xFFFFu;
    const uint32_t l = g5_sld16(T, G5T_LINKFREE);
    if (slot == 0xFFFFu) {
        g5_sst16(T, G5T_LINKFREE, g5_sld16(T, G5LINK_NEXT(l)));
        g5_sst16(T, G5LINK_OBJ(l), (uint16_t)((g5_sld16(T, G5LINK_OBJ(l)) & 0xFC00u) | obj));
        g5_sst16(T, G5LINK_NEXT(l), (uint16_t)(g5_sld32(T, G5NODE_W0(node)) & G5NIL));
        g5_sst32(T, G5NODE_W0(node), (g5_sld32(T, G5NODE_W0(node)) & 0xFFFFFC00u) | l);
        g5_sst16(T, G5T_OBJLOC + 2u * obj, (uint16_t)((node << 6) | 0x3Fu));
        G5_V0(w->R, 0x10000u); G5_V1(w->R, l << 2);
        return;
    }
    g5_sst16(T, G5T_LINKFREE, g5_sld16(T, G5LINK_NEXT(l)));
    g5_sst16(T, G5LINK_OBJ(l), (uint16_t)obj);
    g5_sst16(T, G5LINK_NEXT(l), (uint16_t)(g5_sld16(T, G5NODE_SLOT(node, slot)) & G5NIL));
    g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)((g5_sld16(T, G5NODE_SLOT(node, slot)) & 0xFC00u) | l));
    g5_sst16(T, G5T_OBJLOC + 2u * obj, (uint16_t)((node << 6) | (slot & 0x3Fu)));
    G5_V1(w->R, l);
    g5_box ob; g5b_box_ld(T, G5T_BOX + obj * 32u, ob);
    if (!g5b_inside_core(ob, box, w->R)) return;
    g5_sst16(T, G5LINK_OBJ(l), (uint16_t)(g5_sld16(T, G5LINK_OBJ(l)) | 0x8000u));
    const uint32_t c = g5_sld16(T, G5NODE_SLOT(node, slot));
    if ((c & 0x7C00u) != 0x7C00u) g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)(c + 1024u));
    if (((g5_sld16(T, G5NODE_SLOT(node, slot)) >> 10) & 0x1Fu) < 4u) return;
    if (g5_sld16(T, G5T_NODEFREE) == G5NIL) return;
    g5b_split(w, node, slot, box);
}

static void g5b_box_args(uint32_t a, g5_box b) {
    if (g5b_box_ld_guest(a, b)) return;
    for (int i = 0; i < 8; i++) b[i] = (i & 3) == 3 ? 0.0f : phys_rf(a + 4u * (uint32_t)i);
}

PHYS_ENTRY(089BC14C) {
    g5_walk w; g5_box box; g5_regs R = G5_REGS_INIT;
    if (!g5b_walk_open(&w, PA0, &R)) { physics_reference_089BC14C(); return; }
    g5b_box_args(PA3, box);
    g5b_split(&w, PA1, PA2, box);
    g5b_walk_close(&w);
    g5_regs_flush(&R);
    for (int i = 0; i < 8; i++) PR(16 + i) = w.s[i];
}

PHYS_ENTRY(089BC4CC) {
    g5_walk w; g5_box box; g5_regs R = G5_REGS_INIT;
    if (!g5b_walk_open(&w, PA0, &R)) { physics_reference_089BC4CC(); return; }
    g5b_box_args(PT0, box);
    g5b_insert(&w, PA1, PA2, PA3, box);
    g5b_walk_close(&w);
    g5_regs_flush(&R);
    if (w.split) for (int i = 0; i < 8; i++) PR(16 + i) = w.s[i];
}

/* 089BC78C UpdateExpandedBoundsAndDescendEightWayTree(T, obj, box): store
 * obj's box grown by the margin, link obj with every object it now overlaps
 * (089BBB0C), then descend from the root through the octants that hold the
 * grown box and insert obj there (089BC4CC). v0 = T. */
void g5_tree_update(uint32_t Ta, uint32_t obj_, uint32_t ba, g5_regs *R) {
    const uint32_t obj = obj_ & 0xFFFFu;
    g5_walk w;
    if (!g5b_walk_open(&w, Ta, R)) { g5_regs_flush(R); PA0 = Ta; PA1 = obj_; PA2 = ba; physics_reference_089BC78C(); return; }
    g5_span *T = &w.T, *G = &w.G;
    g5_box in, gq, loc;
    g5b_box_args(ba, in);
    const float m = phys_ldf(T->h, G5T_MARGIN);
    gq[4] = g5_sub(in[4], m); gq[5] = g5_sub(in[5], m); gq[6] = g5_sub(in[6], m);
    gq[0] = g5_add(in[0], m); gq[1] = g5_add(in[1], m); gq[2] = g5_add(in[2], m);
    for (int i = 0; i < 3; i++) { g5_sstf(G, G5G_QUERY + 16u + 4u * (uint32_t)i, gq[4 + i]); }
    for (int i = 0; i < 3; i++) { g5_sstf(G, G5G_QUERY + 4u * (uint32_t)i, gq[i]); }
    gq[3] = g5_sldf(G, G5G_QUERY + 12u); gq[7] = g5_sldf(G, G5G_QUERY + 28u);
    for (uint32_t k = 0; k < 32u; k += 4) g5_sst32(T, G5T_BOX + obj * 32u + k, g5_sld32(G, G5G_QUERY + k));
    g5b_report_pairs(&w, gq, obj);
    g5b_box_ld(T, G5T_ROOT, loc);
    uint32_t node = 0, slot = 0xFFFFu;
    if (!g5_lt(gq[4], loc[4]) && g5_le(gq[0], loc[0]) && !g5_lt(gq[5], loc[5]) && g5_le(gq[1], loc[1]) &&
        !g5_lt(gq[6], loc[6]) && g5_le(gq[2], loc[2])) {
        for (;;) {
            g5_box nxt; memcpy(nxt, loc, sizeof nxt);
            slot = g5b_choose_octant(nxt, gq, loc, R);
            if ((slot & 0xFFFFu) == 0xFFFFu) break;
            memcpy(loc, nxt, sizeof loc);
            const uint32_t c = g5_sld16(T, G5T_NODE + node * 20u + 4u + 2u * slot);
            if (c & G5SLOT_LEAF) break;
            node = c;
        }
    }
    g5b_insert(&w, obj, node, slot, loc);
    g5b_walk_close(&w);
    G5_V0(R, Ta);
}
PHYS_ENTRY(089BC78C) {
    g5_regs R = G5_REGS_INIT;
    g5_tree_update(PA0, PA1, PA2, &R);
    g5_regs_flush(&R);
}

/* 089BCA84 CopyExpandedBroadphaseObjectBounds(T, obj, out): obj's stored
 * box with the margin taken off again. */
void g5_tree_box(uint32_t Ta, uint32_t obj, uint32_t out) {
    g5_span T, O;
    if (!g5_span_map(&T, Ta, G5T_SIZE)) { PA0 = Ta; PA1 = obj; PA2 = out; physics_reference_089BCA84(); return; }
    if (!g5_span_map(&O, out, 28)) g5_span_none(&O, out);
    const uint32_t b = G5T_BOX + (obj & 0xFFFFu) * 32u;
    for (uint32_t k = 16; k < 28u; k += 4) g5_sstf(&O, k, g5_add(g5_sldf(&T, b + k), g5_sldf(&T, G5T_MARGIN)));
    for (uint32_t k = 0; k < 12u; k += 4) g5_sstf(&O, k, g5_sub(g5_sldf(&T, b + k), g5_sldf(&T, G5T_MARGIN)));
    g5_span_flush(&O);
}
PHYS_ENTRY(089BCA84) { g5_tree_box(PA0, PA1, PA2); }

/* 089BCAFC RemoveBroadphaseObjectAndAdjacencies(T, obj): drop obj's pairs,
 * unlink it from its list (fixing the slot's straddle count, recounting a
 * saturated one), free the link, and give back a node left with nothing.
 * v0 = T. */
void g5_tree_remove(uint32_t Ta, uint32_t obj_, g5_regs *R) {
    const uint32_t obj = obj_ & 0xFFFFu;
    g5_walk w;
    if (!g5b_walk_open(&w, Ta, R)) { g5_regs_flush(R); PA0 = Ta; PA1 = obj_; physics_reference_089BCAFC(); return; }
    g5_span *T = &w.T;
    {
        g5_adj A;
        const uint32_t ctx = phys_ld32(T->h, G5T_ADJ);
        if (g5b_adj_open(&A, ctx)) { g5b_unlink_all(&A, obj); g5b_adj_close(&A); }
        else { g5_regs_flush(R); PA0 = ctx; PA1 = obj; physics_reference_089BB2F8(); }
    }
    const uint32_t loc = g5_sld16(T, G5T_OBJLOC + 2u * obj);
    const uint32_t node = (loc >> 6) & 0xFFFFu, any = phys_r32(0x089ED7CCu);
    const uint32_t o = loc & any & 0xFFFFu;
    const uint32_t slot = o != any ? o : 0xFFFFu;
    /* find the link of obj: p is the slot that points at it (0: the head) */
    uint32_t head, p = 0, cur;
    head = slot == 0xFFFFu ? (g5_sld32(T, G5NODE_W0(node)) & G5NIL) : (g5_sld16(T, G5NODE_SLOT(node, slot)) & G5NIL);
    cur = head;
    while ((g5_sld16(T, G5LINK_OBJ(cur)) & G5NIL) != obj && cur != G5NIL) { p = G5LINK_NEXT(cur); cur = g5_sld16(T, p); }
    const uint32_t l = cur;
    if (slot == 0xFFFFu) {
        if (!p) g5_sst32(T, G5NODE_W0(node), (g5_sld32(T, G5NODE_W0(node)) & 0xFFFFFC00u) | g5_sld16(T, G5LINK_NEXT(l)));
        else g5_sst16(T, p, g5_sld16(T, G5LINK_NEXT(l)));
    } else {
        if (!p) g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)((g5_sld16(T, G5NODE_SLOT(node, slot)) & 0xFC00u) | g5_sld16(T, G5LINK_NEXT(l))));
        else g5_sst16(T, p, g5_sld16(T, G5LINK_NEXT(l)));
        if (g5_sld16(T, G5LINK_OBJ(l)) & 0x8000u) {
            const uint32_t c = g5_sld16(T, G5NODE_SLOT(node, slot));
            if ((c & 0x7C00u) != 0x7C00u) g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)(c - 1024u));
            else {
                uint32_t n = 0;
                for (uint32_t k = c & G5NIL; k != G5NIL && n < 31u; k = g5_sld16(T, G5LINK_NEXT(k)))
                    if (g5_sld16(T, G5LINK_OBJ(k)) & 0x8000u) n++;
                g5_sst16(T, G5NODE_SLOT(node, slot), (uint16_t)((c & 0x83FFu) | (n << 10)));
            }
        }
    }
    g5_sst16(T, G5LINK_NEXT(l), g5_sld16(T, G5T_LINKFREE));
    g5_sst16(T, G5T_LINKFREE, (uint16_t)l);
    G5_V1(R, Ta + l * 4u + 0x10000u);
    if (node && (g5_sld32(T, G5NODE_W0(node)) & G5NIL) == G5NIL) {
        uint32_t i = 0;
        for (; i < 8; i++) {
            const uint32_t s = g5_sld16(T, G5NODE_SLOT(node, i));
            if (!(s & G5SLOT_LEAF)) break;
            G5_V1(R, 2u * i);
            if ((s & G5NIL) != G5NIL) break;
        }
        if (i == 8) {
            const uint32_t w0 = g5_sld32(T, G5NODE_W0(node));
            const uint32_t parent = (w0 >> 10) & G5NIL, ps = (w0 >> 20) & 7u;
            g5_sst16(T, G5NODE_SLOT(parent, ps), 0x83FFu);
            g5_sst32(T, G5NODE_W0(node), g5_sld16(T, G5T_NODEFREE));
            g5_sst16(T, G5T_NODEFREE, (uint16_t)node);
        }
    }
    g5b_walk_close(&w);
    G5_V0(R, Ta);
}
PHYS_ENTRY(089BCAFC) {
    g5_regs R = G5_REGS_INIT;
    g5_tree_remove(PA0, PA1, &R);
    g5_regs_flush(&R);
}

/* 089BCF60 GetBroadphaseObjectHalfwordState(T, obj): obj's group. */
uint32_t g5_tree_group(uint32_t T, uint32_t obj) { return phys_r16(T + 0xB810u + 2u * (obj & 0xFFFFu)); }
PHYS_ENTRY(089BCF60) { PV0 = g5_tree_group(PA0, PA1); }
