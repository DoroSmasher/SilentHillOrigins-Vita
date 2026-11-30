/* Fable PX G6: the helpers of the constraint partitioner (089C35DC, not
 * ported: see STATUS_g6.md) as Vita C.
 *
 *  089C2C88 CompressParentChainToRoot(node) -> v0 root
 *  089C2CC8 PartitionLinkedBodiesIntoThreeCapacityBins(group) -> v0 1 / 0 (overflow)
 *  089C2D9C MergeIslandListsByUnsignedAddress(a, b) -> v0 the survivor
 *  089C2ED0 ReserveCapacityAcrossThreeLinkedBins(-, bins, caps, obj, need) -> v0
 *  089C2FD0 CheckWhetherTwoIslandPartitionsFit(-, -, a, b) -> v0
 *  089C350C KeepMinimumWeightedContactRecord(contact)
 *
 * A group: parent at +4 (0: root), three bins at +8 + 8k { last body,
 * capacity left }, member list at +40 (a body: next at 0, prev at 4, object
 * at 8; object.u16[40] = its rows, [34] its bin, [36] its index), current
 * bin +44, sums at +48..+68 (+56 rows, +68 the rows' cost). The bin size
 * is u16 word(08D8AC40).
 *
 * Semantics follow the MIPS (generated batch-036), loads and stores in the
 * original's order. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g6_common.h"

void physics_reference_089C2C88(void), physics_reference_089C2CC8(void), physics_reference_089C2D9C(void);
void physics_reference_089C2ED0(void), physics_reference_089C2FD0(void), physics_reference_089C350C(void);



#define G6_BIN_SIZE 0x08D8AC40u

/* 089C2C88 */
uint32_t g6_group_root(uint32_t n){
    uint32_t r = n;
    for (uint32_t p = G6_R32(r + 4); p; p = G6_R32(r + 4)) r = p;
    if (n != r) for (uint32_t a = n, nx; ; a = nx) { nx = G6_R32(a + 4); G6_W32(a + 4, r); if (nx == r) break; }
    return r;
}

/* 089C2CC8: deal the members into the bins in list order; a bin that cannot
 * take the next member's rows is closed (at most three; past the third the
 * result is 0 and the last bin overfills). */
uint32_t g6_group_bins(uint32_t g){
    uint32_t m = G6_R32(g + 40), ok = 1, bin = 0, idx = 0;
    for (uint32_t k = 0; k < 3; k++) { G6_W32(g + 8 + 8 * k, 0); G6_W32(g + 12 + 8 * k, G6_R16(G6_BIN_SIZE)); }
    G6_W32(g + 56, 0); G6_W32(g + 44, 0);
    if (!m) return ok;
    uint32_t b = g;   /* the current bin is b + 8 / b + 12 */
    do {
        if (G6_R32(b + 12) < G6_R16(G6_R32(m + 8) + 40)) {
            if (bin < 2) { bin++; b += 8; G6_W32(g + 44, bin); }
            else ok = 0;
        }
        const uint32_t cap = G6_R32(b + 12), need = G6_R16(G6_R32(m + 8) + 40), sum = G6_R32(g + 56);
        G6_W32(b + 12, cap - need);
        G6_W32(g + 56, sum + G6_R16(G6_R32(m + 8) + 40));
        G6_W16(G6_R32(m + 8) + 34, bin);
        G6_W16(G6_R32(m + 8) + 36, idx);
        G6_W32(b + 8, m);
        m = G6_R32(m);
        idx++;
    } while (m);
    return ok;
}

/* 089C2D9C: the higher-addressed group joins the lower one: parent link,
 * sums, member list (after the survivor's current bin's last member), the
 * current bin's last member. In the original's load/store order. */
uint32_t g6_group_merge(uint32_t a, uint32_t b){
    const uint32_t ab = a + 8 * G6_R32(a + 44), bb = b + 8 * G6_R32(b + 44);
    const int lower = a < b;
    const uint32_t k = lower ? a : b, g = lower ? b : a, kb = lower ? ab : bb, gb = lower ? bb : ab;
    G6_W32(g + 4, k);
    uint32_t t0 = G6_R32(k + 60), t1 = G6_R32(g + 60), t2 = G6_R32(k + 64);
    G6_W32(k + 60, t0 + t1);
    t0 = G6_R32(g + 64); t1 = G6_R32(k + 56); G6_W32(k + 64, t2 + t0);
    t0 = G6_R32(g + 56); t2 = G6_R32(k + 68); G6_W32(k + 56, t1 + t0);
    t0 = G6_R32(g + 68); t1 = G6_R32(kb + 8); G6_W32(k + 68, t2 + t0);
    t0 = G6_R32(g + 40); G6_W32(t1, t0);              /* keep's last member -> gone's first */
    t1 = G6_R32(kb + 8); G6_W32(t0 + 4, t1);
    const uint32_t x = G6_R32(gb + 8); t0 = G6_R32(k + 48); G6_W32(kb + 8, x);
    const uint32_t y = G6_R32(g + 48), z = G6_R32(k + 52); G6_W32(k + 48, t0 + y);
    G6_W32(k + 52, z + G6_R32(g + 52));
    return k;
}

/* 089C2ED0 */
uint32_t g6_reserve(uint32_t bins, uint32_t caps, uint32_t obj, uint32_t need){
    uint32_t k = G6_R16(obj + 34);
    if (k >= 3) return 0;
    uint32_t last = 0;
    bins += 4 * k; caps += 4 * k;
    for (;;) {
        const uint32_t v = G6_R32(bins);
        uint32_t cap = G6_R32(caps);
        if (v) last = v;
        uint32_t node = last, carried = 0;
        if (!node) psp_unimplemented(0x089C2F04u, "g6: the original loops forever on an empty bin");
        for (;;) {
            if (!(cap < need)) {
                G6_W32(bins, node);
                G6_W32(caps, cap - need);
                if (!carried) return 1;
                if (k >= 2) return 0;
                k++; need = carried; caps += 4; bins += 4;
                break;
            }
            G6_W32(bins, node);
            if (k == 2) return 0;
            const uint32_t o = G6_R32(node + 8);
            if (obj == o) {
                k++;
                G6_W32(caps, cap + G6_R16(obj + 40));
                const uint32_t t = carried + G6_R16(obj + 40);
                const uint32_t nx = G6_R32(node + 4);
                need = t + need;
                G6_W32(bins, nx);
                caps += 4; bins += 4;
                break;
            }
            const uint32_t r = G6_R16(o + 40);
            node = G6_R32(node + 4);
            cap += r; carried += r;
            if (!node) break;
        }
    }
}

/* 089C2FD0: would the two groups' members fit three bins together (a dry
 * run on a copy of the survivor's bins)? */
uint32_t g6_groups_fit(uint32_t a, uint32_t b){
    if (!(G6_R32(a + 68) + G6_R32(b + 68) < 341)) return 0;
    uint32_t list, tgt;
    if (a < b) { list = G6_R32(b + 40); tgt = a; } else { list = G6_R32(a + 40); tgt = b; }
    uint32_t cur = G6_R32(tgt + 44);
    uint32_t cap[3] = { 0, 0, 0 };
    if (cur >= 3 && list) psp_unimplemented(0x089C3068u, "g6: current bin past the third (the original reads its stack)");
    for (uint32_t k = cur; k < 3; k++) cap[k] = G6_R32(tgt + 12 + 8 * k);
    for (uint32_t m = list; m; m = G6_R32(m)) {
        const uint32_t need = G6_R16(G6_R32(m + 8) + 40);
        if (cap[cur] < need) {
            if (cur < 2) cur++;
            else return 0;
        }
        cap[cur] -= need;
    }
    return 1;
}

/* 089C350C: of a contact's points (40 bytes from +12, depth at +24 of
 * each), keep the one with the smallest depth as the only point. */
void g6_keep_min_point(uint32_t c){
    const uint32_t n = G6_R32(c + 172);
    if (n < 2) return;
    uint32_t best = 0;
    float d = G6_RF(c + 24);
    for (uint32_t i = 1; i < n; i++) {
        const float e = G6_RF(c + 40 * i + 24);
        if (!(d <= e)) { best = i; d = e; }
    }
    if (best) for (uint32_t k = 0; k < 40; k += 4) G6_W32(c + 12 + k, G6_R32(c + 12 + 40 * best + k));
    G6_W32(c + 172, 1);
}

PHYS_ENTRY(089C2C88){ PV0 = g6_group_root(PA0); }
PHYS_ENTRY(089C2CC8){ PV0 = g6_group_bins(PA0); }
PHYS_ENTRY(089C2D9C){ PV0 = g6_group_merge(PA0, PA1); }
PHYS_ENTRY(089C2ED0){ PV0 = g6_reserve(PA1, PA2, PA3, PT0); }
PHYS_ENTRY(089C2FD0){ PV0 = g6_groups_fit(PA2, PA3); }
PHYS_ENTRY(089C350C){ g6_keep_min_point(PA0); }
