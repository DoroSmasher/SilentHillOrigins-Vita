/* Fable PX G6: contact history (warm starting) and solver bookkeeping as Vita C.
 *
 *  089C67A8 InitializeQuarterCountWorkspaceDescriptors(a, b, n, x)
 *  089C6A18 ClearPairStateAroundObjectReset(a, b)
 *  089C774C GetContactHistoryHashBucket(h, contact) -> v0 bucket
 *  089C77C8 CaptureIslandContactHistory(h, out) -> v0 h
 *  089C79C4 RestoreContactHistoryMetrics(h, out) -> v0 h
 *
 * h = { buckets, nbuckets (a power of two), -, records } ; a record (40
 * bytes) keeps a contact's two body words and their u16 tags (as the contact
 * has them at 180..192), its normal (contact+0..8), the impulse it ended with
 * (>= 0) and the next record of its bucket (36). out is the exported island
 * list (089C531C): islands of 40 bytes at out[16], count at out[4]; an
 * island's contacts start at +4 and chain through contact+220; islands with
 * bit 0 or 1 of +24 set are skipped. A contact's body key is body.u16[32] *
 * 32 + its u16 tag, or 0x1FFFE0 + FFFF without a body.
 *
 * Semantics follow the MIPS (generated batch-036), store order kept. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g6_common.h"

void physics_reference_089C67A8(void), physics_reference_089C6A18(void), physics_reference_089C774C(void);
void physics_reference_089C77C8(void), physics_reference_089C79C4(void);




/* 089C774C, on a mapped contact record cp */
static uint32_t g6_hist_bucket_p(uint32_t h, const uint8_t *cp){
    uint32_t k0 = phys_ld16(cp, 184), k1 = phys_ld16(cp, 192);
    k0 += k0 != 0xFFFF ? (uint32_t)G6_R16(phys_ld32(cp, 180) + 32) << 5 : 0x001FFFE0u;
    k1 += k1 != 0xFFFF ? (uint32_t)G6_R16(phys_ld32(cp, 188) + 32) << 5 : 0x001FFFE0u;
    const uint32_t mix = (k0 - (k0 << 2)) + ((k0 << 2) << 12) + k1;   /* k0 * 16381 + k1 */
    return G6_R32(h) + ((mix & (G6_R32(h + 4) - 1u)) << 2);
}
uint32_t g6_hist_bucket(uint32_t h, uint32_t c){ return g6_hist_bucket_p(h, g6_map(c, 196, 0x089C774Cu)); }

/* Is the body awake (089C77C8's form: a body without a bit array is not)? */
static int g6_hist_awake(uint32_t body){
    const uint32_t arr = G6_R32(body + 36);
    if (!arr) return 0;
    const uint32_t bit = G6_R16(body + 32);
    return (G6_R32(G6_R32(arr + 96) + ((uint32_t)((int32_t)bit >> 5) << 2)) & (1u << (bit & 31))) != 0;
}

/* 089C77C8's record of one contact: pushed onto its bucket. The impulse
 * kept is the contact's normal against the first body's axis (awake first
 * body: +normal . axis A at a+0, else -(normal . axis B at a+32), a =
 * word(contact+176)), clamped at 0. */
static void g6_hist_record(uint32_t h, const uint8_t *cp, uint32_t *nrec){
    const uint32_t rec = G6_R32(h + 12) + 40u * (*nrec)++;
    const uint32_t b = g6_hist_bucket_p(h, cp);
    G6_W32(rec + 0, phys_ld32(cp, 180)); G6_W32(rec + 4, phys_ld32(cp, 184));
    G6_W32(rec + 8, phys_ld32(cp, 188)); G6_W32(rec + 12, phys_ld32(cp, 192));
    G6_W32(rec + 20, phys_ld32(cp, 0)); G6_W32(rec + 24, phys_ld32(cp, 4)); G6_W32(rec + 28, phys_ld32(cp, 8));
    const float nx = phys_ldf(cp, 0), ny = phys_ldf(cp, 4), nz = phys_ldf(cp, 8);
    const uint32_t a = phys_ld32(cp, 176);
    float d;
    if (phys_ld16(cp, 184) != 0xFFFF && g6_hist_awake(phys_ld32(cp, 180)))
        d = phys_fadd(phys_fadd(phys_fmul(nx, G6_RF(a + 0)), phys_fmul(ny, G6_RF(a + 4))), phys_fmul(nz, G6_RF(a + 8)));
    else
        d = phys_fneg(phys_fadd(phys_fadd(phys_fmul(nx, G6_RF(a + 32)), phys_fmul(ny, G6_RF(a + 36))), phys_fmul(nz, G6_RF(a + 40))));
    G6_WF(rec + 32, d);
    if (d < 0.0f) G6_WF(rec + 32, 0.0f);
    G6_W32(rec + 36, G6_R32(b));
    G6_W32(b, rec);
}

/* 089C79C4's match of one contact: the kept impulse (contact+208) of the
 * record of the same body pair (either order) whose normal agrees best
 * (largest dot product; 0 when none). */
static void g6_hist_match(uint32_t h, uint32_t c, uint8_t *cp){
    float best = phys_float(0xFF7FFFFFu);
    phys_stf(cp, 208, 0.0f);
    for (uint32_t r = G6_R32(g6_hist_bucket_p(h, cp)); r; r = G6_R32(r + 36)) {
        const uint32_t t0 = G6_R16(r + 4), t1 = G6_R16(r + 12);
        const uint32_t k0 = phys_ld16(cp, 184), k1 = phys_ld16(cp, 192);
        if (!((t0 == k0 && t1 == k1) || (t0 == k1 && t1 == k0))) continue;
        const float d = phys_fadd(phys_fadd(phys_fmul(phys_ldf(cp, 0), G6_RF(r + 20)), phys_fmul(phys_ldf(cp, 4), G6_RF(r + 24))),
                                  phys_fmul(phys_ldf(cp, 8), G6_RF(r + 28)));
        if (best < d) { phys_st32(cp, 208, G6_R32(r + 32)); best = d; }
    }
    phys_dirty(c + 208, 4);
}

/* The islands' contacts, as both loops visit them: each contact of each
 * island not skipped; the count is re-read after an island whose chain was
 * walked, as the MIPS does. capture: 089C77C8, else 089C79C4. Windows
 * (g6_common.h): the buckets, the export header and islands, the records
 * (sized by a first walk); each contact record is mapped once per visit. */
static void g6_hist_walk(uint32_t h, uint32_t out, int capture){
    uint32_t n = G6_R32(out + 4), nrec = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t isl = G6_R32(out + 16) + 40u * i;
        if (G6_R32(isl + 24) & 3u) continue;
        uint32_t c = G6_R32(isl + 4);
        if (!c) continue;
        do {
            uint8_t *cp = g6_map(c, 224, 0x089C785Cu);
            if (capture) g6_hist_record(h, cp, &nrec); else g6_hist_match(h, c, cp);
            c = phys_ld32(cp, 220);
        } while (c);
        n = G6_R32(out + 4);
    }
}
static void g6_hist_windows(uint32_t h, uint32_t out, int capture){
    const uint32_t n = phys_r32(out + 4), islands = phys_r32(out + 16), nb = phys_r32(h + 4);
    if (n >= 0x10000u || nb > 0x100000u) return;
    g6_win_open(out, 20u);
    g6_win_open(islands, 40u * n);
    g6_win_open(phys_r32(h), 4u * nb);
    g6_win_open(h, 16u);
    uint32_t count = 0;
    for (uint32_t i = 0; i < n && count < 0x10000u; i++) {
        const uint32_t isl = islands + 40u * i;
        if (G6_R32(isl + 24) & 3u) continue;
        for (uint32_t c = G6_R32(isl + 4); c && count < 0x10000u; c = phys_r32(c + 220)) count++;
    }
    (void)capture; g6_win_open(phys_r32(h + 12), 40u * count);   /* the records the buckets chain */
}
void g6_hist_capture(uint32_t h, uint32_t out){
    g6_hist_windows(h, out, 1);
    for (uint32_t i = 0; i < G6_R32(h + 4); i++) G6_W32(G6_R32(h) + 4u * i, 0);
    g6_hist_walk(h, out, 1);
    g6_win_close();
}
void g6_hist_restore(uint32_t h, uint32_t out){
    g6_hist_windows(h, out, 0);
    g6_hist_walk(h, out, 0);
    g6_win_close();
}

void g6_init_quarter_descriptors(uint32_t a, uint32_t b, uint32_t n, uint32_t x){
    static const uint8_t zero[9] = { 32, 44, 56, 20, 68, 8, 80, 116, 104 };
    uint8_t *bp = g6_map(b, 156, 0x089C67A8u), *ap = g6_map(a, 20, 0x089C67F4u);
    for (int k = 0; k < 9; k++) phys_st32(bp, zero[k], 0);
    const uint32_t q = (uint32_t)((int32_t)(n + (((uint32_t)((int32_t)n >> 2)) >> 30)) >> 2);   /* n / 4, toward 0 */
    phys_st32(bp, 140, q); phys_st32(bp, 152, q); phys_st32(bp, 124, x); phys_st32(bp, 128, q + q); phys_st32(bp, 132, q);
    phys_st32(ap, 4, q); phys_st32(ap, 16, q);
    phys_dirty(b, 156); phys_dirty(a, 20);
}
PHYS_ENTRY(089C67A8){ g6_init_quarter_descriptors(PA0, PA1, PA2, PA3); }
void g6_clear_pair_state(uint32_t a, uint32_t b){
    G6_W32(a + 284, 0); G6_W32(a + 272, 0);
    g5_ws_clear(a);   /* 089BDDD8 (group 5), a native leaf */
    uint8_t *bp = g6_map(b, 80, 0x089C6A34u);
    phys_st32(bp, 64, 0); phys_st32(bp, 76, 0); phys_st32(bp, 52, 0); phys_st32(bp, 4, 0); phys_st32(bp, 16, 0);
    phys_dirty(b, 80);
}
PHYS_ENTRY(089C6A18){ g6_clear_pair_state(PA0, PA1); }
PHYS_ENTRY(089C774C){ PV0 = g6_hist_bucket(PA0, PA1); }
PHYS_ENTRY(089C77C8){ const uint32_t h = PA0; g6_hist_capture(h, PA1); PV0 = h; }
PHYS_ENTRY(089C79C4){ const uint32_t h = PA0; g6_hist_restore(h, PA1); PV0 = h; }
