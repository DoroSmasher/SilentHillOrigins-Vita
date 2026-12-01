/* Fable PX G3 (2026-11-01): contact-pair collection and batching of the
 * game's physics engine, as Vita C.
 *
 *  089AF68C GenerateContactsForActiveIslands: 089AF530 for every island
 *    whose flag bit 0 is clear.
 *  089AF530 GenerateFilteredIslandContacts: overlap pairs of one island
 *    (089AEF84), contacts for them (089AA488), drop opposing duplicates
 *    (089AF320), link the new contact records into the island's list.
 *  089AF28C CollectAndProcessFilteredOverlapPairs: 089AEF84, then 089B9308
 *    (group G4, guest) on the pairs.
 *  089AEF84 CollectFilteredBoundsOverlapPairs: for each object of list A
 *    and each of list B, filtered by a bit matrix, append a 20-byte pair
 *    record when their bounds overlap within the context's margin.
 *  089AF320 FilterOpposingContactRecords: removes one of two 224-byte
 *    contact records of the same body whose normals oppose (dot < -0.7) and
 *    overlap; the last record moves into the hole; repeats until stable.
 *  089AA488 BatchObjectPairsAndCoalesceEndpointRuns: per pair record, the
 *    two bodies' bounds (0899F090 / 0899B6E0, G1), the narrow phase (089B7F44,
 *    089B7150, G4) and the contact append (089AA940); runs of contacts with
 *    equal endpoints go to 089B5AAC (G4) together.
 *  089AA940 AppendAcceptedPairAndOrientFeatureDirections: append one
 *    contact (089B3914 or 089B04DC, G4), fill both bodies' feature blocks
 *    and orient their face normals against the other body (0899BBC4, G1).
 *  089AA878 BuildPairContactSupportFeatures: support features of both
 *    bodies along the contact normal (0899BAC0, G1).
 *  089AAEC4 ReadSelectedEntryWordOrZero.
 *
 * Exact semantics: lean-batch-035/036. Guest frames: the original's sizes,
 * holding only the bounds buffers guest callees fill. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g3.h"
#include "g1_api.h"
#include "g4_api.h"
#include "g3_api.h"

void physics_reference_089AF68C(void), physics_reference_089AF530(void), physics_reference_089AF28C(void),
     physics_reference_089AEF84(void), physics_reference_089AF320(void), physics_reference_089AA488(void),
     physics_reference_089AA940(void), physics_reference_089AA878(void), physics_reference_089AAEC4(void);

/* word(word(x)) + 0xC014 / 0xC018: the world's overlap margin and contact
 * limit, reached through the world pointer chain the MIPS uses. */
static uint32_t g3_world_base(uint32_t w0) { return phys_r32(w0) + 0x10000u; }

/* ---- 089AAEC4 ---------------------------------------------------------- */
/* word(a0 + word(08CF9020)), or 0 when the base is -1. (The 4-instruction
 * leaf 089AAEB4 it calls, a0 + word(08CF9020), is folded in; it leaves
 * a1 = 08D00000.) */
#define G3_ENTRY_BASE 0x08CF9020u
uint32_t g3_selected_entry(uint32_t a0){
    const uint32_t base = phys_r32(G3_ENTRY_BASE);
    if (base == 0xFFFFFFFFu) return 0;
    return phys_r32(a0 + phys_r32(G3_ENTRY_BASE));
}
PHYS_ENTRY(089AAEC4){
    GUEST_PREEMPT_CHECK(0x089AAEC4u);
    const uint32_t base = phys_r32(G3_ENTRY_BASE);
    PA2 = base; PA1 = base == 0xFFFFFFFFu ? 0xFFFFFFFFu : 0x08D00000u;
    PV0 = g3_selected_entry(PA0);
}

/* ---- 089AA878 ---------------------------------------------------------- */
/* pair = {obj0, obj1}, c = the contact: obj0's support along -normal into
 * c, obj1's along the normal into c+128 (0899BAC0, mode 0 / 1). */
#define G3K_NORMAL 256u
uint32_t g3_pair_support(uint32_t pair, uint32_t c){
    const float n0 = phys_rf(c + G3K_NORMAL), n1 = phys_rf(c + G3K_NORMAL + 4), n2 = phys_rf(c + G3K_NORMAL + 8);
    const uint32_t keep = phys_r32(c + 80);
    const uint32_t f = phys_stack_push(32);
    phys_wf(f, phys_fneg(n0)); phys_wf(f + 4, phys_fneg(n1)); phys_wf(f + 8, phys_fneg(n2));
    uint32_t o = phys_r32(pair);
    uint32_t r = g1_query_support_set(phys_r32(o + 8), phys_r32(o + 16), 0, f, c) != 0;
    if (r) {
        phys_w32(c + 208, keep);
        const uint32_t k = g3_r16(c + 84);
        if (!((int32_t)k < 5)) phys_w32(c + 208, phys_r32(c + 208) + (k << 4));
        o = phys_r32(pair + 4);
        r = g1_query_support_set(phys_r32(o + 8), phys_r32(o + 16), 1, c + G3K_NORMAL, c + 128) != 0;
    }
    phys_stack_pop(32);
    return r;
}
PHYS_ENTRY(089AA878){
    GUEST_PREEMPT_CHECK(0x089AA878u);
    PV0 = g3_pair_support(PA0, PA1);
}

/* ---- 089AA940 ---------------------------------------------------------- */
/* The batching state s (089AA488's w + 892): */
#define G3S_CONTACTS 0u       /* contact candidates (8 bytes each) */
#define G3S_RECS 44u          /* 288-byte contact records */
#define G3S_NREC 48u
#define G3S_CAPREC 52u
#define G3S_FEATS 56u         /* 16-byte feature slots */
#define G3S_NFEAT 60u
#define G3S_CAPFEAT 64u
#define G3S_MARGIN 112u
#define G3S_TOL 116u
#define G3S_FULL 120u
#define G3S_BYTES 124u
/* A body's feature block in a contact record (+88 for body 0, +216 for 1). */
static void g3_feature_block(g3_view rec, uint32_t base, uint32_t obj, uint32_t *flags){
    const g3_view o = g3_v(obj, 16);
    g3_s32(rec, base, g3_l32(o, 0)); g3_s32(rec, base + 4, g3_l32(o, 4));
    g3_s32(rec, base + 20, g3_l32(o, 12));
    const g3_view sh = g3_v(g3_l32(o, 8), 96);
    const uint32_t fl = phys_r32(g3_l32(sh, 92) + 64);
    g3_s16(rec, base + 36, fl);
    g3_sf(rec, base + 32, g3_lf(sh, 76));
    g3_sf(rec, base + 24, g3_lf(sh, 84));
    const float f80 = g3_lf(sh, 80);
    g3_s16(rec, base + 38, 0);
    g3_sf(rec, base + 28, f80);
    *flags = fl;
}
/* Face normal n = R(xf) * axis of the shape (shape+48..56), then flipped so
 * that it points from `self` to `other` along their bounds: returns 1 when
 * the 0899BBC4 call ran (f0 then holds the MIPS's last lwc1 f0). */
static float g3_rot_row(g3_view sh, g3_view xf, uint32_t col){
    return phys_fadd(phys_fadd(phys_fmul(g3_lf(sh, 48), g3_lf(xf, col)), phys_fmul(g3_lf(sh, 52), g3_lf(xf, col + 16))), phys_fmul(g3_lf(sh, 56), g3_lf(xf, col + 32)));
}
static int g3_orient_face(g3_view rec, uint32_t nb, uint32_t self, uint32_t other, g3_view fr, uint32_t buf, uint32_t ret, float *f0){
    const g3_view sh = g3_v(phys_r32(self + 8), 76);
    g3_s16(rec, nb + 30, g3_l32(sh, 72));     /* +126 / +254: the face kind */
    if (g3_l16(rec, nb + 30) == 14u) return 0;
    const g3_view xf = g3_v(phys_r32(self + 16), 64);
    g3_sf(rec, nb, g3_rot_row(sh, xf, 0));
    const float n1 = g3_rot_row(sh, xf, 4);
    const uint32_t odd = g3_l16(rec, nb + 30) & 1u;
    g3_sf(rec, nb + 4, n1);
    g3_sf(rec, nb + 8, g3_rot_row(sh, xf, 8));
    if (odd) return 0;
    g3_vdirty(rec, 288);
    (void)ret;
    g1_projected_bounds(phys_r32(other + 8), phys_r32(other + 16), rec.a + nb, fr.a + buf, fr.a + buf + 4);
    const g3_view x2 = g3_v(phys_r32(self + 16), 64);
    const float r0 = g3_lf(rec, nb), r1 = g3_lf(rec, nb + 4), r2 = g3_lf(rec, nb + 8);
    float d = phys_fadd(phys_fmul(g3_lf(x2, 48), r0), phys_fmul(g3_lf(x2, 52), r1));
    const float c = phys_fadd(phys_fadd(phys_fmul(g3_lf(sh, 16), g3_lf(sh, 48)), phys_fmul(g3_lf(sh, 20), g3_lf(sh, 52))), phys_fmul(g3_lf(sh, 24), g3_lf(sh, 56)));
    d = phys_fadd(d, phys_fmul(g3_lf(x2, 56), r2));
    d = phys_fadd(c, d);
    const float hi = g3_lf(fr, buf + 4), lo = g3_lf(fr, buf);
    *f0 = lo;
    if (phys_fsub(hi, d) < phys_fsub(d, lo)) {
        const float q1 = g3_lf(rec, nb + 4), q2 = g3_lf(rec, nb + 8);
        g3_sf(rec, nb, phys_fneg(r0)); g3_sf(rec, nb + 4, phys_fneg(q1)); g3_sf(rec, nb + 8, phys_fneg(q2));
    }
    return 1;
}
static uint32_t g3_append_pair_in(uint32_t s_addr, uint32_t w, uint32_t pair, float margin, uint32_t frame){
    const g3_view s = g3_v(s_addr, G3S_BYTES);
    const uint32_t nf = g3_l32(s, G3S_NFEAT);
    if (g3_l32(s, G3S_CAPFEAT) < nf + 16u || !(g3_l32(s, G3S_NREC) < g3_l32(s, G3S_CAPREC))) { g3_s32(s, G3S_FULL, 1); g3_vdirty(s, G3S_BYTES); return 0; }
    const g3_view rec = g3_v(g3_l32(s, G3S_RECS) + g3_l32(s, G3S_NREC) * 288u, 288);
    g3_s32(rec, 80, g3_l32(s, G3S_FEATS) + (nf << 4));
    g3_vdirty(rec, 288);
    const uint32_t o0 = phys_r32(pair), o1 = phys_r32(pair + 4);
    const uint32_t sh0 = phys_r32(o0 + 8), d0 = phys_r32(sh0 + 92), sh1 = phys_r32(o1 + 8);
    const float tol = g3_lf(s, G3S_TOL);
    const uint32_t mixed = (phys_r32(d0 + 64) | phys_r32(phys_r32(sh1 + 92) + 64)) & 0x10u;
    const uint32_t committed = mixed ? g4gjk_commit(margin, tol, pair, rec.a) : g4_commit_primary(margin, pair, rec.a);
    if (!(committed != 0 && g3_lf(rec, 272) <= margin)) return 0;
    const uint32_t n = g3_l32(s, G3S_NREC) + 1u;
    g3_s32(s, G3S_NREC, n);
    if (!(n < g3_l32(s, G3S_CAPREC))) g3_s32(s, G3S_FULL, 1);
    uint32_t k = g3_l16(rec, 84);
    if (!((int32_t)k < 5)) g3_s32(s, G3S_NFEAT, g3_l32(s, G3S_NFEAT) + k);
    k = g3_l16(rec, 212);
    if (!((int32_t)k < 5)) g3_s32(s, G3S_NFEAT, g3_l32(s, G3S_NFEAT) + k);
    g3_vdirty(s, G3S_BYTES);
    const g3_view fr = g3_v(frame, 16);
    float f0 = 0; int set = 0; uint32_t fl;
    g3_feature_block(rec, 88, phys_r32(pair), &fl);
    if (fl & 0x40u) set |= g3_orient_face(rec, 96, phys_r32(pair), phys_r32(pair + 4), fr, 0, 0x089AAC08u, &f0);
    g3_feature_block(rec, 216, phys_r32(pair + 4), &fl);
    if (fl & 0x40u) set |= g3_orient_face(rec, 224, phys_r32(pair + 4), phys_r32(pair), fr, 8, 0x089AADECu, &f0);
    g3_vdirty(rec, 288);
    if (set) PF(0) = f0;
    return 1;
}
uint32_t g3_append_pair(uint32_t s, uint32_t w, uint32_t pair, float margin){
    const uint32_t frame = phys_stack_push(48);
    const uint32_t r = g3_append_pair_in(s, w, pair, margin, frame);
    phys_stack_pop(48);
    return r;
}
PHYS_ENTRY(089AA940){
    GUEST_PREEMPT_CHECK(0x089AA940u);
    PV0 = g3_append_pair(PA0, PA1, PA2, PF(12));
}

/* ---- 089AA488 ---------------------------------------------------------- */
/* Bounds of one pair endpoint {obj, kind} into buf: 0899F090(world, obj,
 * buf) for a sub-part (kind != FFFF), else 0899B6E0(obj, 0, 0, buf). */
static void g3_endpoint_bounds(g3_view rp, uint32_t ep, uint32_t w0, uint32_t buf, uint32_t ret_part, uint32_t ret_whole){
    (void)ret_part; (void)ret_whole;
    if (g3_l16(rp, ep + 4) != 0xFFFFu) g1_broadphase_payload(w0, g3_l32(rp, ep), buf);
    else g1_query_bounds(g3_l32(rp, ep), 0, 0, buf);
}
/* Contact records a and b (288 bytes, offsets in the view) touch the same
 * two endpoints: body {+88 word, +92 half} and {+216, +220}, FFFF = whole. */
static int g3_same_endpoints(g3_view R, uint32_t a, uint32_t b, uint32_t a92){
    if (!(a92 == 0xFFFFu && g3_l16(R, b + 92) == 0xFFFFu)) {
        if (g3_l32(R, a + 88) != g3_l32(R, b + 88) || a92 != g3_l16(R, b + 92)) return 0;
    }
    const uint32_t a220 = g3_l16(R, a + 220);
    if (a220 == 0xFFFFu && g3_l16(R, b + 220) == 0xFFFFu) return 1;
    return g3_l32(R, a + 216) == g3_l32(R, b + 216) && a220 == g3_l16(R, b + 220);
}
/* w = the world's pair context, pairs = 20-byte pair records {ep0 (8), ep1
 * (8), w}, out = 224-byte contact slots, room = their count. Returns the
 * contacts written. */
uint32_t g3_batch_pairs(uint32_t w, uint32_t pairs, uint32_t npairs, uint32_t out, uint32_t room){
    if (!npairs || !room) return 0;
    const uint32_t frame = phys_stack_push(160);
    const uint32_t w0 = phys_r32(phys_r32(w + 112));
    /* The MIPS keeps w0 in its frame at +84; 089AEF84 later copies the upper
     * half of that slot into its records' padding: leave it the same. */
    phys_w32(frame + 84, w0);
    const uint32_t S = w + 892u;
    const g3_view s = g3_v(S, G3S_BYTES);
    const uint32_t wb = g3_world_base(w0);
    g3_sf(s, G3S_MARGIN, phys_rf(wb - 16364u));
    g3_sf(s, G3S_TOL, phys_rf(w0 + 12));
    const uint32_t lim = phys_r32(wb - 16360u);
    uint32_t idx = 0, outc = 0, more = 1;
    while (more && outc < room) {
        g3_s32(s, G3S_NREC, 0); g3_s32(s, G3S_NFEAT, 0); g3_s32(s, G3S_FULL, 0);
        const uint32_t start = idx;
        uint32_t rpa = pairs + idx * 20u;
        for (;;) {
            if (!more || g3_l32(s, G3S_FULL)) break;
            const uint32_t k = idx;
            const g3_view rp = g3_v(rpa, 20);
            g3_vdirty(s, G3S_BYTES);
            g3_endpoint_bounds(rp, 0, w0, frame, 0x089AA5E4u, 0x089AA5D0u);
            g3_endpoint_bounds(rp, 8, w0, frame + 32, 0x089AA618u, 0x089AA604u);
            g3_s32(s, 4, 0); g3_s32(s, 28, 0); g3_s32(s, 16, 0); g3_s32(s, 92, 0);
            g3_vdirty(s, G3S_BYTES);
            const uint32_t n1 = g4_query_collect(S, rpa, 0, frame, frame + 32, rpa + 8);
            uint32_t n2 = 0;
            if (n1) n2 = g4_query_collect(S, rpa + 8, 0, frame + 32, frame, rpa);
            if (n2) {
                const uint32_t n = g4_query_pairs(S, n1, n2, g3_l32(rp, 16), lim);
                if (g3_l32(s, G3S_FULL) && start < k) break;
                for (uint32_t j = 0; j < n; j++) g3_append_pair(S, w, g3_l32(s, G3S_CONTACTS) + 8u * j, g3_lf(s, G3S_MARGIN));
            }
            rpa += 20; idx = k + 1u; more = idx < npairs;
        }
        /* hand runs of contacts with the same endpoints to 089B5AAC */
        uint32_t nrec = g3_l32(s, G3S_NREC), rec = g3_l32(s, G3S_RECS), m = 0;
        while (m < nrec && outc < room) {
            uint32_t len = 1, nx = 288u;
            const uint32_t rem = nrec - m;
            if (1u < rem) {
                const g3_view R = g3_v(rec, rem * 288u);
                const uint32_t a92 = g3_l16(R, 92);
                while (g3_same_endpoints(R, 0, nx, a92)) { len++; nx += 288u; if (!(len < rem)) break; }
            }
            g3_vdirty(s, G3S_BYTES);
            outc = g4_build_batch(S, rec, len, out + 224u * outc, room - outc) + outc;
            nrec = g3_l32(s, G3S_NREC);
            m += len; rec += nx;
        }
    }
    g3_vdirty(s, G3S_BYTES);
    phys_stack_pop(160);
    return outc;
}
PHYS_ENTRY(089AA488){
    GUEST_PREEMPT_CHECK(0x089AA488u);
    PV0 = g3_batch_pairs(PA0, PA1, PA2, PA3, PT0);
}

/* ---- 089AEF84 ---------------------------------------------------------- */
/* ctx = {world, island, list A, count A}; listB/nB the second object list;
 * filter = an optional {.., stride, bits..} matrix (bit i*stride + j set:
 * skip). Island: +128 pair records (20 bytes), +132 count, +136 room. */
uint32_t g3_collect_overlaps(uint32_t ctx, uint32_t listB, uint32_t nB, uint32_t filter){
    const g3_view cx = g3_v(ctx, 16);
    const uint32_t isl = g3_l32(cx, 4);
    const g3_view is = g3_v(isl + 128, 12);      /* +128 records, +132 count, +136 room */
    const uint32_t count0 = g3_l32(is, 4);
    if (!(count0 < g3_l32(is, 8))) return 0;
    if (!(0u < g3_l32(cx, 12))) return g3_l32(is, 4) - count0;
    const uint32_t frame = phys_stack_push(144);
    const g3_view fr = g3_v(frame, 72);
    /* The record +4 word is the MIPS {u16 FFFF at sp+68, two bytes of stack
     * it never writes at sp+70}: copied as they are. */
    const uint32_t pad = (g3_l32(fr, 68) & 0xFFFF0000u) | 0xFFFFu;
    const g3_view fv = filter ? g3_v(filter, 12) : fr;
    uint32_t pa = g3_l32(cx, 8), r;
    for (uint32_t j = 0; ; ) {
        const uint32_t a = phys_r32(pa);
        if (a != 0) {
            g1_query_bounds(a, 0, 0, frame);
            const g3_view lb = g3_v(listB, nB * 4u);
            for (uint32_t k = 0; k < nB; k++) {
                const uint32_t b = g3_l32(lb, 4u * k);
                if (filter) {
                    psp_mult(g1_broadphase_operation(phys_r32(b + 36), b), g3_l32(fv, 4));
                    const uint32_t bit = psp_cpu.lo + phys_r16(phys_r32(pa) + 90);
                    if (phys_r32(filter + 12 + ((bit >> 5) << 2)) & (1u << (bit & 31u))) continue;
                }
                if (g1_broadphase_payload(phys_r32(b + 36), b, frame + 32) == 0) continue;
                const float m = phys_rf(g3_world_base(g3_l32(cx, 0)) - 16364u);
                if (!(phys_fsub(g3_lf(fr, 16), g3_lf(fr, 32)) <= m)) continue;
                if (!(phys_fsub(g3_lf(fr, 48), g3_lf(fr, 0)) <= m)) continue;
                if (!(phys_fsub(g3_lf(fr, 20), g3_lf(fr, 36)) <= m)) continue;
                if (!(phys_fsub(g3_lf(fr, 52), g3_lf(fr, 4)) <= m)) continue;
                if (!(phys_fsub(g3_lf(fr, 24), g3_lf(fr, 40)) <= m)) continue;
                if (!(phys_fsub(g3_lf(fr, 56), g3_lf(fr, 8)) <= m)) continue;
                const uint32_t n = g3_l32(is, 4);
                g3_s32(is, 4, n + 1u);
                const g3_view rec = g3_v(g3_l32(is, 0) + n * 20u, 20);
                g3_s32(rec, 0, a); g3_s32(rec, 4, pad);
                g3_s16(rec, 12, 0x8000u);
                g3_s32(rec, 16, 0); g3_s32(rec, 8, g3_l32(lb, 4u * k));
                g3_vdirty(rec, 20); g3_vdirty(is, 12);
                if (g3_l32(is, 4) == g3_l32(is, 8)) { r = g3_l32(is, 4) - count0; goto done; }
            }
        }
        j++;
        if (!(j < g3_l32(cx, 12))) break;
        pa += 4;
    }
    r = g3_l32(is, 4) - count0;
done:
    phys_stack_pop(144);
    return r;
}
PHYS_ENTRY(089AEF84){
    GUEST_PREEMPT_CHECK(0x089AEF84u);
    PV0 = g3_collect_overlaps(PA0, PA1, PA2, PA3);
}

/* ---- 089AF320 ---------------------------------------------------------- */
/* The MIPS recurses (tail call with n - 1) after each removal: a loop. */
#define G3R_BYTES 224u
/* Record fields through the mapped array (R), or checked when unmapped. */
static inline uint32_t g3_rec32(const uint8_t *R, uint32_t recs, uint32_t off) { return R ? phys_ld32(R, off) : phys_r32(recs + off); }
static inline float g3_recf(const uint8_t *R, uint32_t recs, uint32_t off) { return R ? phys_ldf(R, off) : phys_rf(recs + off); }
int32_t g3_filter_opposing(uint32_t recs, int32_t n){
    for (;;) {
        if (n < 2) return n;
        uint8_t *R = phys_map(recs, (uint32_t)n * G3R_BYTES);
        int32_t victim = -1;
        for (int32_t i = 0; i < n && victim < 0; i++) {
            const uint32_t ri = (uint32_t)i * G3R_BYTES;
            for (int32_t j = i + 1; j < n; j++) {
                const uint32_t rj = (uint32_t)j * G3R_BYTES;
                if (g3_rec32(R, recs, ri + 188) != g3_rec32(R, recs, rj + 188)) continue;
                const float n0 = g3_recf(R, recs, ri), n1 = g3_recf(R, recs, ri + 4), n2 = g3_recf(R, recs, ri + 8);
                float d = phys_fadd(phys_fadd(phys_fmul(n0, g3_recf(R, recs, rj)), phys_fmul(n1, g3_recf(R, recs, rj + 4))),
                                    phys_fmul(n2, g3_recf(R, recs, rj + 8)));
                if (!(d < phys_float(0xBF333333u))) continue;
                const float e0 = phys_fsub(g3_recf(R, recs, rj + 12), g3_recf(R, recs, ri + 12));
                const float e1 = phys_fsub(g3_recf(R, recs, rj + 16), g3_recf(R, recs, ri + 16));
                const float e2 = phys_fsub(g3_recf(R, recs, rj + 20), g3_recf(R, recs, ri + 20));
                d = phys_fadd(phys_fadd(phys_fmul(n0, e0), phys_fmul(n1, e1)), phys_fmul(n2, e2));
                if (d <= 0.0f) continue;
                if ((g3_rec32(R, recs, ri + 192) & 0xFFFFu) == 0xFFFFu) continue;
                /* the body's feature: its plane normal decides which record goes */
                const uint32_t f = phys_r32(phys_r32(g3_rec32(R, recs, ri + 188) + 16) + 4);
                if (f == 0) continue;
                const uint32_t v = phys_r32(phys_r32(phys_r32(f) + 16) + 8) + (phys_r32(f + 4) << 5);
                d = phys_fadd(phys_fadd(phys_fmul(phys_rf(v), n0), phys_fmul(phys_rf(v + 4), n1)), phys_fmul(phys_rf(v + 8), n2));
                victim = (d <= 0.0f) ? i : j;
                break;
            }
        }
        if (victim < 0) return n;
        if (victim != n - 1) {   /* the last record moves into the hole */
            const uint32_t dst = (uint32_t)victim * G3R_BYTES, src = (uint32_t)(n - 1) * G3R_BYTES;
            if (R) { memcpy(R + dst, R + src, G3R_BYTES); phys_dirty(recs + dst, G3R_BYTES); }
            else for (uint32_t k = 0; k < G3R_BYTES; k += 4) phys_w32(recs + dst + k, phys_r32(recs + src + k));
        }
        n = n - 1;
    }
}
PHYS_ENTRY(089AF320){
    GUEST_PREEMPT_CHECK(0x089AF320u);
    PV0 = (uint32_t)g3_filter_opposing(PA0, (int32_t)PA1);
}

/* ---- 089AF530 / 089AF68C / 089AF28C -------------------------------------- */
/* w = {.., island ctx at +4}; island ctx: +112 world, +128/+132 pairs,
 * +140 contact records (224 bytes), +144 used, +148 room, +212 islands
 * (40 bytes: +0 list, +4 contact list head, +12 count, +24 flags). */
uint32_t g3_island_contacts(uint32_t w, uint32_t island){
    const g3_view c = g3_v(phys_r32(w + 4), 216);
    g3_s32(c, 132, 0); g3_vdirty(c, 216);
    if (!(g3_l32(c, 144) < g3_l32(c, 148))) return 0;
    phys_stack_push(16);
    const g3_view isl = g3_v(g3_l32(c, 212) + island * 40u, 16);
    const uint32_t lim = phys_r32(g3_world_base(phys_r32(g3_l32(c, 112))) - 16360u);
    g3_collect_overlaps(w, g3_l32(isl, 0), g3_l32(isl, 12), lim);
    const uint32_t used = g3_l32(c, 144);
    const uint32_t made = g3_batch_pairs(c.a, g3_l32(c, 128), g3_l32(c, 132), g3_l32(c, 140) + used * 224u, g3_l32(c, 148) - used);
    const int32_t n = g3_filter_opposing(g3_l32(c, 140) + g3_l32(c, 144) * 224u, (int32_t)made);
    if (n) {
        const uint32_t base = g3_l32(c, 140) + g3_l32(c, 144) * 224u;
        const g3_view R = g3_v(base, (uint32_t)n * 224u);
        for (uint32_t k = 0; k < (uint32_t)n; k++) {
            g3_s32(R, k * 224u + 220, g3_l32(isl, 4));
            g3_s32(isl, 4, base + k * 224u);
        }
        g3_vdirty(R, (uint32_t)n * 224u); g3_vdirty(isl, 16);
        g3_s32(c, 144, g3_l32(c, 144) + (uint32_t)n); g3_vdirty(c, 216);
    }
    phys_stack_pop(16);
    return n != 0;
}
PHYS_ENTRY(089AF530){
    GUEST_PREEMPT_CHECK(0x089AF530u);
    PV0 = g3_island_contacts(PA0, PA1);
}

uint32_t g3_island_pass(uint32_t w){
    phys_stack_push(16);
    const g3_view wv = g3_v(w, 216);
    for (uint32_t k = 0; k < g3_l32(wv, 200); k++)
        if (!(phys_r32(g3_l32(wv, 212) + k * 40u + 24) & 1u)) g3_island_contacts(g3_l32(wv, 112), k);
    phys_stack_pop(16);
    return w;
}
PHYS_ENTRY(089AF68C){
    GUEST_PREEMPT_CHECK(0x089AF68Cu);
    PV0 = g3_island_pass(PA0);
}

uint32_t g3_collect_and_process(uint32_t w, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2){
    phys_stack_push(32);
    phys_w32(w + 132, 0);
    const uint32_t lim = phys_r32(g3_world_base(phys_r32(phys_r32(w + 112))) - 16360u);
    g3_collect_overlaps(phys_r32(w + 112), a1, a2, lim);
    g4_moving_pairs(w, phys_r32(w + 128), phys_r32(w + 132), a3, t0, t1, t2);
    phys_stack_pop(32);
    return 1;
}
PHYS_ENTRY(089AF28C){
    GUEST_PREEMPT_CHECK(0x089AF28Cu);
    PV0 = g3_collect_and_process(PA0, PA1, PA2, PA3, PT0, PT1, PT2);
}
