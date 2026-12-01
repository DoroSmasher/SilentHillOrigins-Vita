/* Fable PX G6: the constraint partitioner as Vita C.
 *
 *  089C35DC PartitionConstraintIslandsToBoundedRowGroups(world) -> v0 world / 0
 *  089C30C0 SplitContactRecordByEndpointCapacity(world, island, contact) -> v0 copy / 0
 *
 * What it does, per solver island (world+212, 40 bytes each): count the
 * solver rows every rigid part needs (joints through 089BEF88, contacts
 * (3 points + 3) / 4); if one part has more contact rows than a bin holds,
 * drop contacts on it (more than a bin's worth: the contact goes, else it
 * keeps its deepest point). If the island still fits the row budget
 * (world+68), the cost limit (340) and three bins of 40 rows, it is left
 * alone. Otherwise it is cut: every body gets a group slot (world+228, 76
 * bytes), joints union the groups (089C2C88 root / 089C2D9C merge), each
 * group deals its parts into three bins (089C2CC8) and gets a point budget
 * per contact, contacts reserve bin room in their groups (089C2ED0) and
 * merge groups when both fit (089C2FD0) or are split in two one-sided
 * contacts (089C30C0); each group becomes an island of its own (the first
 * keeps the record, the others are appended), joints and contacts are
 * dealt to their islands. Last, every island's per-bin row counts are
 * recomputed.
 *
 * Semantics follow the MIPS (generated batch-036), loads and stores in the
 * original's order where they could alias. Two things of the original are
 * kept on purpose:
 *  - its 160-byte guest frame: the island check's first bin starts from
 *    the frame word sp+0, which the original never initialises (it holds
 *    what earlier code left there, or the previous island's last value),
 *    and the bin scratch (sp+12..sp+56) is passed to 089C2ED0;
 *  - its hi/lo (divu of the point budget, mult of the bin rows).
 * The helpers are direct C calls (g6_partition.c, g6_api.h) that set v0 as
 * their guest entries do; 089BEF88 (G5) and 0899DA6C (G1) are called through
 * their guest entries without the dispatcher.
 * Not reproduced: v1 at return (no caller reads it; 0889DA18 -> 089A0A38
 * ignores even v0). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g6_common.h"


#define G6P_R32(a) phys_r32(a)
#define G6P_W32(a, v) phys_w32((a), (v))
#define G6P_R16(a) ((uint32_t)phys_r16(a))
#define G6P_W16(a, v) phys_w16((a), (uint16_t)(v))

#define G6P_BIN_SIZE 0x08D8AC40u     /* u16: rows per bin, set to 40 here */
#define G6P_DROPPED  0x08CF9080u     /* word: set to 1 when a contact got no room */
#define G6P_NO_PART 0xFFFFu
#define G6P_COST_LIMIT 340u

/* world */
#define W_ROW_BUDGET 68u
#define W_POOL 140u                  /* spare contact records (224 bytes) */
#define W_POOL_USED 144u
#define W_POOL_CAP 148u
#define W_NISLANDS 200u
#define W_ISLANDS 212u               /* 40-byte island records */
#define W_SLOTS 228u                 /* 76-byte group slots, one per body of the island at work */
#define W_SLOT_OF 232u               /* body index -> its slot */
#define W_NODES 236u                 /* 16-byte member nodes */
#define W_JOINT_TMP 240u
/* island */
#define I_BODIES 0u
#define I_CONTACTS 4u                /* list through C_NEXT */
#define I_JOINTS 8u
#define I_NBODIES 12u
#define I_NJOINTS 16u
#define I_NPARTS 20u
#define I_FLAGS 24u                  /* bit 0: asleep, skip */
#define I_ROWS 28u
#define I_BIN_ROWS 32u               /* u16 x3 */
/* body (an object of rigid parts) */
#define B_FLAGS 8u                   /* 0x40: B_CONTACT_REFS is valid */
#define B_NPARTS 12u                 /* u16 */
#define B_PARTS 16u                  /* 12-byte entries, the part at +4 */
#define B_NJOINTS 20u                /* u16, internal joints */
#define B_JOINTS 24u
#define B_INDEX 32u                  /* u16 */
#define B_OWNER 36u                  /* owner+96: bitset of the simulated body indices */
#define B_CONTACT_REFS 44u           /* list { +12 contact, +16 next } */
/* part (a rigid body), u16 fields */
#define P_BIN 34u
#define P_BASE_ROWS 38u
#define P_ROWS 40u
#define P_COST 42u
#define P_ORDER 36u
/* joint */
#define J_GROUP 8u
#define J_BODY_A 80u
#define J_PART_A 84u                 /* u16 */
#define J_BODY_B 88u
#define J_PART_B 92u
/* contact (224 bytes) */
#define C_POINTS 12u                 /* 40 bytes each: position +0, depth +12, velocity +20 */
#define C_NPOINTS 172u
#define C_KEEP 176u                  /* belongs to the record, not copied */
#define C_BODY_A 180u
#define C_PART_A 184u                /* u16 */
#define C_BODY_B 188u
#define C_PART_B 192u
#define C_GROUP 212u
#define C_NEXT 220u
#define C_SIZE 224u
/* group slot (the layout of g6_partition.c) */
#define S_BODY 0u
#define S_PARENT 4u
#define S_BINS 8u                    /* { last node, room } x3 */
#define S_MEMBERS 40u
#define S_CUR 44u                    /* current bin */
#define S_NCONTACTS 48u
#define S_POINTS 52u                 /* contact rows, then the points allowed per contact */
#define S_ROWS 56u
#define S_NJOINTS 60u
#define S_NBODIES 64u
#define S_COST 68u
#define S_ISLAND 72u
#define S_SIZE 76u
/* member node */
#define N_NEXT 0u
#define N_PREV 4u
#define N_PART 8u
#define N_BODY 12u

/* the original's frame: the bin scratch it passes to 089C2ED0 lives in it */
#define G6P_FRAME 160u
#define L_FIRST 0u                   /* rows per bin of the island check (3 words) */
#define L_ROOM_A 12u
#define L_ROOM_B 24u
#define L_LAST_A 36u
#define L_LAST_B 48u

/* ---- helpers (g6_partition.c), direct C calls; v0 is left as the guest
 * entries leave it, so the registers a later guest callee sees are the
 * same as before ----------------------------------------------------------- */
static uint32_t g6p_root(uint32_t slot){ return PV0 = g6_group_root(slot); }
static uint32_t g6p_deal(uint32_t g){ return PV0 = g6_group_bins(g); }
static uint32_t g6p_merge(uint32_t a, uint32_t b){ return PV0 = g6_group_merge(a, b); }
static uint32_t g6p_reserve(uint32_t g, uint32_t last, uint32_t room, uint32_t part, uint32_t need){
    (void)g; return PV0 = g6_reserve(last, room, part, need);
}
static uint32_t g6p_fits(uint32_t w, uint32_t isl, uint32_t a, uint32_t b){ (void)w; (void)isl; return PV0 = g6_groups_fit(a, b); }
static void g6p_keep_deepest(uint32_t c){ g6_keep_min_point(c); }
/* 089BEF88 (G5): the rows a joint needs */
static uint32_t g6p_joint_rows(uint32_t jt, uint32_t ret){ (void)ret; const uint32_t n = g5_joint_row_count(jt, 1, NULL); PV0 = n; return n; }

static uint32_t g6p_part(uint32_t body, uint32_t k){ return G6P_R32(G6P_R32(body + B_PARTS) + 12u * k + 4u); }
/* is the body simulated (its bit in its owner's set)? */
static int g6p_live(uint32_t body){
    const uint32_t owner = G6P_R32(body + B_OWNER);
    if (!owner) return 0;
    const uint32_t i = G6P_R16(body + B_INDEX);
    return (G6P_R32(G6P_R32(owner + 96u) + (i >> 5) * 4u) & (1u << (i & 31u))) != 0;
}
/* a side of a joint / contact: part index not FFFF and the body simulated */
static int g6p_side(uint32_t rec, uint32_t body_off, uint32_t part_off){
    return G6P_R16(rec + part_off) != G6P_NO_PART && g6p_live(G6P_R32(rec + body_off));
}
static uint32_t g6p_slot(uint32_t table, uint32_t body){ return G6P_R32(table + 4u * G6P_R16(body + B_INDEX)); }
static uint32_t g6p_rows_of(uint32_t points){ return (3u * points + 3u) >> 2; }
static uint32_t g6p_cost_of(uint32_t points){ return (3u * points + 3u) & ~3u; }
static void g6p_add_rows(uint32_t part, uint32_t rows, uint32_t cost){
    G6P_W16(part + P_ROWS, G6P_R16(part + P_ROWS) + rows);
    G6P_W16(part + P_COST, G6P_R16(part + P_COST) + cost);
}

/* ---- 089C30C0: split a contact between two groups that do not fit together:
 * a free pool record becomes a copy that keeps side B, the original keeps
 * side A (point velocities of the side that stays, depths halved). With no
 * free record, side B is dropped and its rows given back to B's slot. */
static uint32_t g6p_split(uint32_t w, uint32_t isl, uint32_t c){
    phys_stack_push(80u);   /* the original's frame (0899DA6C runs below it) */
    const uint32_t table = G6P_R32(w + W_SLOT_OF);
    uint32_t copy = 0;
    if (G6P_R32(w + W_POOL_USED) < G6P_R32(w + W_POOL_CAP)) {
        const uint32_t used = G6P_R32(w + W_POOL_USED);
        const uint32_t pool = G6P_R32(w + W_POOL);
        G6P_W32(w + W_POOL_USED, used + 1u);
        copy = pool + C_SIZE * used;
        const uint32_t keep = G6P_R32(copy + C_KEEP);
        for (uint32_t o = 0; o < C_SIZE; o += 8u) {
            const uint32_t x = G6P_R32(c + o), y = G6P_R32(c + o + 4u);
            G6P_W32(copy + o, x); G6P_W32(copy + o + 4u, y);
        }
        G6P_W32(copy + C_KEEP, keep);
        G6P_W32(copy + C_NEXT, G6P_R32(isl + I_CONTACTS));
        G6P_W32(isl + I_CONTACTS, copy);
    }
    const uint32_t body_a = G6P_R32(c + C_BODY_A), body_b = G6P_R32(c + C_BODY_B);
    const uint32_t ia = G6P_R16(c + C_PART_A), ib = G6P_R16(c + C_PART_B);
    uint32_t n = G6P_R32(c + C_NPOINTS);
    const uint32_t part_a = ia != G6P_NO_PART ? g6p_part(body_a, ia) : 0;
    const uint32_t part_b = ib != G6P_NO_PART ? g6p_part(body_b, ib) : 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = c + C_POINTS + 40u * i, q = copy + C_POINTS + 40u * i;
        /* (the original tests one side's part and passes the other's) */
        if (part_a) PV0 = g1_point_velocity(part_b, p, p + 20u);
        else { G6P_W32(p + 20u, 0); G6P_W32(p + 24u, 0); G6P_W32(p + 28u, 0); }
        if (copy) {
            if (part_b) PV0 = g1_point_velocity(part_a, p, q + 20u);
            else { G6P_W32(q + 20u, 0); G6P_W32(q + 24u, 0); G6P_W32(q + 28u, 0); }
            const float half = phys_fmul(phys_rf(p + 12u), 0.5f);
            phys_wf(p + 12u, half); phys_wf(q + 12u, half);
            /* body B's reference to the contact now names the copy */
            uint32_t ref = (G6P_R32(body_b + B_FLAGS) & 0x40u) ? G6P_R32(body_b + B_CONTACT_REFS) : 0;
            for (; ref; ref = G6P_R32(ref + 16u))
                if (G6P_R32(ref + 12u) == c) { G6P_W32(ref + 12u, copy); break; }
        }
        n = G6P_R32(c + C_NPOINTS);
    }
    G6P_W16(c + C_PART_B, G6P_NO_PART);
    G6P_W32(c + C_BODY_B, 0);
    G6P_W32(c + C_GROUP, g6p_slot(table, body_a));
    if (copy) {
        G6P_W16(copy + C_PART_A, G6P_NO_PART);
        G6P_W32(copy + C_BODY_A, 0);
        G6P_W32(copy + C_GROUP, g6p_slot(table, body_b));
    } else {
        const uint32_t g = g6p_slot(table, body_b);
        const uint32_t rows = g6p_rows_of(n), cost = g6p_cost_of(n);
        G6P_W32(g + S_ROWS, G6P_R32(g + S_ROWS) - rows);
        G6P_W16(part_b + P_ROWS, G6P_R16(part_b + P_ROWS) - rows);
        G6P_W32(g + S_COST, G6P_R32(g + S_COST) - cost);
        G6P_W16(part_b + P_COST, G6P_R16(part_b + P_COST) - cost);
        g6p_deal(g);
    }
    phys_stack_pop(80u);
    return copy;
}

/* ---- 089C35DC, per island --------------------------------------------- */

/* Count the rows: zero the parts, joints inside bodies, island joints,
 * contacts (their count and rows also per slot). Returns the total; *over
 * says a part has more rows than a bin. */
static uint32_t g6p_count_rows(uint32_t isl, uint32_t slots, uint32_t table, int *over){
    uint32_t total = 0;
    for (uint32_t k = 0; k < G6P_R32(isl + I_NBODIES); k++) {
        const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k), slot = slots + S_SIZE * k;
        G6P_W32(slot + S_NCONTACTS, 0); G6P_W32(slot + S_POINTS, 0);
        G6P_W32(table + 4u * G6P_R16(body + B_INDEX), slot);
        for (uint32_t j = 0; j < G6P_R16(body + B_NPARTS); j++) {
            const uint32_t p = g6p_part(body, j);
            if (p) { G6P_W16(p + P_BASE_ROWS, 0); G6P_W16(p + P_ROWS, 0); G6P_W16(p + P_COST, 0); }
        }
        for (uint32_t j = 0; j < G6P_R16(body + B_NJOINTS); j++) {
            const uint32_t jt = G6P_R32(G6P_R32(body + B_JOINTS) + 4u * j);
            const uint32_t rows = (g6p_joint_rows(jt, 0x089C3778u) + 3u) >> 2;
            const uint32_t cost = g6p_joint_rows(jt, 0x089C378Cu);
            for (uint32_t side = 0; side < 2; side++) {
                const uint32_t p = g6p_part(body, G6P_R16(jt + (side ? J_PART_B : J_PART_A)));
                if (!p) continue;
                G6P_W16(p + P_BASE_ROWS, G6P_R16(p + P_BASE_ROWS) + rows);
                g6p_add_rows(p, rows, cost);
                total += rows;
            }
        }
    }
    for (uint32_t k = 0; k < G6P_R32(isl + I_NJOINTS); k++) {
        const uint32_t jt = G6P_R32(G6P_R32(isl + I_JOINTS) + 4u * k);
        const uint32_t rows = (g6p_joint_rows(jt, 0x089C38B0u) + 3u) >> 2;
        const uint32_t cost = g6p_joint_rows(jt, 0x089C38C4u);
        for (uint32_t side = 0; side < 2; side++) {
            const uint32_t bo = side ? J_BODY_B : J_BODY_A, po = side ? J_PART_B : J_PART_A;
            if (!g6p_side(jt, bo, po)) continue;
            const uint32_t p = g6p_part(G6P_R32(jt + bo), G6P_R16(jt + po));
            G6P_W16(p + P_BASE_ROWS, G6P_R16(p + P_BASE_ROWS) + rows);
            g6p_add_rows(p, rows, cost);
            total += rows;
        }
    }
    *over = 0;
    for (uint32_t c = G6P_R32(isl + I_CONTACTS); c; c = G6P_R32(c + C_NEXT)) {
        for (uint32_t side = 0; side < 2; side++) {
            const uint32_t bo = side ? C_BODY_B : C_BODY_A, po = side ? C_PART_B : C_PART_A;
            if (!g6p_side(c, bo, po)) continue;
            const uint32_t body = G6P_R32(c + bo), p = g6p_part(body, G6P_R16(c + po));
            const uint32_t rows = g6p_rows_of(G6P_R32(c + C_NPOINTS));
            G6P_W16(p + P_ROWS, G6P_R16(p + P_ROWS) + rows);
            G6P_W16(p + P_COST, G6P_R16(p + P_COST) + g6p_cost_of(G6P_R32(c + C_NPOINTS)));
            uint32_t slot = g6p_slot(table, body);
            G6P_W32(slot + S_NCONTACTS, G6P_R32(slot + S_NCONTACTS) + 1u);
            total += rows;
            slot = g6p_slot(table, body);
            G6P_W32(slot + S_POINTS, G6P_R32(slot + S_POINTS) + rows);
            if ((int32_t)G6P_R16(G6P_BIN_SIZE) < (int32_t)G6P_R16(p + P_ROWS)) *over = 1;
        }
    }
    return total;
}

/* A part has more contact rows than a bin: walk its contacts; past a bin's
 * worth of them a contact is dropped (no points), before that it keeps its
 * deepest point only. The rows of both sides follow. */
static uint32_t g6p_thin_contacts(uint32_t isl, uint32_t total){
    uint32_t nbodies = G6P_R32(isl + I_NBODIES);
    for (uint32_t k = 0; k < nbodies; k++) {
        const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k);
        uint32_t nparts = G6P_R16(body + B_NPARTS);
        if (!nparts) continue;
        for (uint32_t j = 0; j < nparts; j++) {
            const uint32_t p = g6p_part(body, j);
            if (!p || !((int32_t)G6P_R16(G6P_BIN_SIZE) < (int32_t)G6P_R16(p + P_ROWS))) continue;
            uint32_t c = G6P_R32(isl + I_CONTACTS);
            if (!c) continue;
            uint32_t seen = 0;
            for (; c; c = G6P_R32(c + C_NEXT)) {
                const uint32_t n = G6P_R32(c + C_NPOINTS);
                if (!n) continue;
                uint32_t ob, op;   /* the other side */
                if (G6P_R32(c + C_BODY_A) == body) {
                    if (p != g6p_part(body, G6P_R16(c + C_PART_A))) continue;
                    ob = C_BODY_B; op = C_PART_B;
                } else if (G6P_R32(c + C_BODY_B) == body) {
                    if (p != g6p_part(body, G6P_R16(c + C_PART_B))) continue;
                    ob = C_BODY_A; op = C_PART_A;
                } else continue;
                const uint32_t rows = g6p_rows_of(n), cost = g6p_cost_of(n);
                {
                    const uint32_t r = G6P_R16(p + P_ROWS), s = G6P_R16(p + P_COST);
                    G6P_W16(p + P_ROWS, r - rows); G6P_W16(p + P_COST, s - cost);
                }
                total -= rows;
                seen++;
                uint32_t other = 0;
                if (g6p_side(c, ob, op)) {
                    other = g6p_part(G6P_R32(c + ob), G6P_R16(c + op));
                    total -= rows;
                    G6P_W16(other + P_ROWS, G6P_R16(other + P_ROWS) - rows);
                    G6P_W16(other + P_COST, G6P_R16(other + P_COST) - cost);
                }
                if (G6P_R16(G6P_BIN_SIZE) < seen) { G6P_W32(c + C_NPOINTS, 0); continue; }
                g6p_keep_deepest(c);
                const uint32_t kept = g6p_cost_of(G6P_R32(c + C_NPOINTS));
                {
                    const uint32_t r = G6P_R16(p + P_ROWS), s = G6P_R16(p + P_COST);
                    G6P_W16(p + P_ROWS, r + 1u); G6P_W16(p + P_COST, s + kept);
                }
                total += 1u;
                if (other) {
                    const uint32_t r = G6P_R16(other + P_ROWS), s = G6P_R16(other + P_COST);
                    G6P_W16(other + P_ROWS, r + 1u); G6P_W16(other + P_COST, s + kept);
                    total += 1u;
                }
            }
            nparts = G6P_R16(body + B_NPARTS);
        }
        nbodies = G6P_R32(isl + I_NBODIES);
    }
    return total;
}

/* Does the island fit as it is: cost under 341 and its parts, in order, in
 * three bins? The first bin starts from the frame word (see the top). */
static int g6p_island_overflows(uint32_t isl, uint32_t frame){
    const uint32_t size = G6P_R16(G6P_BIN_SIZE);
    uint32_t bin = 0, cost = 0;
    int over = 0;
    for (uint32_t k = 0, nb = G6P_R32(isl + I_NBODIES); k < nb && !over; k++, nb = G6P_R32(isl + I_NBODIES)) {
        const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k);
        for (uint32_t j = 0, np = G6P_R16(body + B_NPARTS); j < np && !over; j++, np = G6P_R16(body + B_NPARTS)) {
            const uint32_t p = g6p_part(body, j);
            cost += G6P_R16(p + P_COST);
            uint32_t sum = G6P_R32(frame + L_FIRST + 4u * bin) + G6P_R16(p + P_ROWS);
            if (!(cost < G6P_COST_LIMIT + 1u)) over = 1;
            if (size < sum) {
                bin++;
                if (!(bin < 3u)) { over = 1; break; }
                G6P_W32(frame + L_FIRST + 4u * bin, 0);
                sum = G6P_R16(p + P_ROWS);
            }
            G6P_W32(frame + L_FIRST + 4u * bin, sum);
        }
    }
    return over;
}

/* Give every body a group slot and its parts member nodes; returns the
 * number of slots. */
static uint32_t g6p_make_slots(uint32_t w, uint32_t isl, uint32_t slots){
    uint32_t node = G6P_R32(w + W_NODES), used = 0;
    G6P_W32(node + N_PREV, 0); G6P_W32(node + N_PART, 0); G6P_W32(node + N_NEXT, 0);
    uint32_t nb = G6P_R32(isl + I_NBODIES);
    for (uint32_t k = 0; k < nb; k++, nb = G6P_R32(isl + I_NBODIES)) {
        const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k), slot = slots + S_SIZE * k;
        G6P_W32(slot + S_BODY, body); G6P_W32(slot + S_ROWS, 0);
        G6P_W32(slot + S_MEMBERS, node); G6P_W32(slot + S_CUR, 0);
        G6P_W32(node + N_PREV, 0); G6P_W32(slot + S_COST, 0);
        uint32_t prev = 0;
        for (uint32_t j = 0; j < G6P_R16(body + B_NPARTS); j++) {
            G6P_W32(slot + S_BINS, node);
            G6P_W32(node + N_PREV, prev);
            const uint32_t part = g6p_part(body, j);
            G6P_W32(node + N_BODY, body); G6P_W32(node + N_PART, part); G6P_W32(node + N_NEXT, 0);
            if (prev) G6P_W32(G6P_R32(node + N_PREV) + N_NEXT, node);
            const uint32_t pool = G6P_R32(w + W_NODES);
            uint32_t p = g6p_part(body, j);
            G6P_W16(p + P_ROWS, G6P_R16(p + P_BASE_ROWS));
            const uint32_t cost = G6P_R32(slot + S_COST);
            p = g6p_part(body, j);
            G6P_W32(slot + S_COST, cost + 4u * G6P_R16(p + P_BASE_ROWS));
            prev = node; used++;
            node = pool + 16u * used;
        }
        G6P_W32(slot + S_PARENT, 0); G6P_W32(slot + S_ISLAND, 0);
        G6P_W32(slot + S_NBODIES, 1u); G6P_W32(slot + S_NJOINTS, 0);
    }
    return nb;
}

/* The group of a joint / contact: both sides' groups merged, or the one
 * live side's (side B's when A is not live). */
static uint32_t g6p_root_of_side(uint32_t table, uint32_t rec, uint32_t body_off){
    return g6p_root(g6p_slot(table, G6P_R32(rec + body_off)));
}

/* Contacts reserve bin room in their groups: points per contact capped by
 * the groups' allowance and their cost room; a contact that finds no room
 * loses its points. */
static void g6p_reserve_contacts(uint32_t isl, uint32_t table, uint32_t frame){
    for (uint32_t c = G6P_R32(isl + I_CONTACTS); c; c = G6P_R32(c + C_NEXT)) {
        uint32_t cap_a = 4, cap_b = 4, ga = 0, gb = 0;
        if (g6p_side(c, C_BODY_A, C_PART_A)) { ga = g6p_root_of_side(table, c, C_BODY_A); cap_a = G6P_R32(ga + S_POINTS); }
        if (g6p_side(c, C_BODY_B, C_PART_B)) { gb = g6p_root_of_side(table, c, C_BODY_B); cap_b = G6P_R32(gb + S_POINTS); }
        const uint32_t cap = cap_b < cap_a ? cap_b : cap_a;
        if (cap < G6P_R32(c + C_NPOINTS)) G6P_W32(c + C_NPOINTS, cap);
        for (uint32_t k = 0; k < 3u; k++) {
            if (ga) { G6P_W32(frame + L_LAST_A + 4u * k, G6P_R32(ga + S_BINS + 8u * k)); G6P_W32(frame + L_ROOM_A + 4u * k, G6P_R32(ga + S_BINS + 4u + 8u * k)); }
            if (gb) { G6P_W32(frame + L_LAST_B + 4u * k, G6P_R32(gb + S_BINS + 8u * k)); G6P_W32(frame + L_ROOM_B + 4u * k, G6P_R32(gb + S_BINS + 4u + 8u * k)); }
        }
        uint32_t n = G6P_R32(c + C_NPOINTS), t = 3u * n + 3u;
        uint32_t cost = t & ~3u;
        if (ga == gb) cost += cost;
        uint32_t part_a = 0, part_b = 0;
        if (ga) {
            const uint32_t body = G6P_R32(c + C_BODY_A), used = G6P_R32(ga + S_COST);
            if (body) part_a = g6p_part(body, G6P_R16(c + C_PART_A));
            if (G6P_COST_LIMIT - used < cost)
                do {
                    n--; t -= 3u; G6P_W32(c + C_NPOINTS, n);
                    cost = t & ~3u;
                    if (ga == gb) cost += cost;
                } while (G6P_COST_LIMIT - G6P_R32(ga + S_COST) < cost);
        }
        if (gb) {
            const uint32_t body = G6P_R32(c + C_BODY_B);
            if (body) part_b = g6p_part(body, G6P_R16(c + C_PART_B));
            if (gb != ga && G6P_COST_LIMIT - G6P_R32(gb + S_COST) < cost)
                do {
                    n--; G6P_W32(c + C_NPOINTS, n);
                    const uint32_t used = G6P_R32(gb + S_COST);
                    t -= 3u; cost = t & ~3u;
                    if (!(G6P_COST_LIMIT - used < cost)) break;
                } while (1);
        }
        const uint32_t need = t >> 2;
        uint32_t ok;
        if (ga == gb) {
            /* one group: the part with the higher order index reserves first */
            uint32_t first = part_b, second = part_a;
            if ((int32_t)G6P_R16(first + P_ORDER) < (int32_t)G6P_R16(second + P_ORDER)) { first = part_a; second = part_b; }
            if (!g6p_reserve(ga, frame + L_LAST_A, frame + L_ROOM_A, first, need)) { G6P_W32(c + C_NPOINTS, 0); ok = 0; }
            else {
                G6P_W16(first + P_ROWS, G6P_R16(first + P_ROWS) + need);
                if (!g6p_reserve(ga, frame + L_LAST_A, frame + L_ROOM_A, second, need)) {
                    G6P_W16(first + P_ROWS, G6P_R16(first + P_ROWS) - need);
                    ok = 0; G6P_W32(c + C_NPOINTS, 0);
                } else {
                    G6P_W16(second + P_ROWS, G6P_R16(second + P_ROWS) + need);
                    g6p_deal(ga);
                    ok = G6P_R32(c + C_NPOINTS);
                }
            }
        } else if (ga) {
            if (!g6p_reserve(ga, frame + L_LAST_A, frame + L_ROOM_A, part_a, need)) { G6P_W32(c + C_NPOINTS, 0); ok = 0; }
            else {
                G6P_W16(part_a + P_ROWS, G6P_R16(part_a + P_ROWS) + need);
                if (!gb) { g6p_deal(ga); ok = G6P_R32(c + C_NPOINTS); }
                else if (!g6p_reserve(gb, frame + L_LAST_B, frame + L_ROOM_B, part_b, need)) {
                    G6P_W16(part_a + P_ROWS, G6P_R16(part_a + P_ROWS) - need);
                    ok = 0; G6P_W32(c + C_NPOINTS, 0);
                } else {
                    G6P_W16(part_b + P_ROWS, G6P_R16(part_b + P_ROWS) + need);
                    g6p_deal(ga); g6p_deal(gb);
                    ok = G6P_R32(c + C_NPOINTS);
                }
            }
        } else {
            if (!g6p_reserve(gb, frame + L_LAST_B, frame + L_ROOM_B, part_b, need)) { G6P_W32(c + C_NPOINTS, 0); ok = 0; }
            else {
                G6P_W16(part_b + P_ROWS, G6P_R16(part_b + P_ROWS) + need);
                g6p_deal(gb);
                ok = G6P_R32(c + C_NPOINTS);
            }
        }
        if (!ok) { if (!G6P_R32(G6P_DROPPED)) G6P_W32(G6P_DROPPED, 1u); }
        else {
            if (ga) G6P_W32(ga + S_COST, G6P_R32(ga + S_COST) + cost);
            if (gb && gb != ga) G6P_W32(gb + S_COST, G6P_R32(gb + S_COST) + cost);
        }
    }
}

/* Cut an island that does not fit (see the top). Returns 0 when a group
 * cannot be dealt into three bins (the whole call then returns 0). */
static int g6p_cut_island(uint32_t w, uint32_t isl, uint32_t slots, uint32_t table, uint32_t frame){
    const uint32_t nslots = g6p_make_slots(w, isl, slots);
    /* joints union the groups of their sides */
    const uint32_t njoints = G6P_R32(isl + I_NJOINTS);
    for (uint32_t k = 0; k < njoints; k++) {
        const uint32_t jt = G6P_R32(G6P_R32(isl + I_JOINTS) + 4u * k);
        uint32_t g;
        if (g6p_side(jt, J_BODY_A, J_PART_A) && g6p_side(jt, J_BODY_B, J_PART_B)) {
            const uint32_t a = g6p_root_of_side(table, jt, J_BODY_A), b = g6p_root_of_side(table, jt, J_BODY_B);
            g = a == b ? a : g6p_merge(a, b);
        } else if (g6p_side(jt, J_BODY_A, J_PART_A)) g = g6p_root_of_side(table, jt, J_BODY_A);
        else g = g6p_root_of_side(table, jt, J_BODY_B);
        G6P_W32(jt + J_GROUP, g);
        G6P_W32(g + S_NJOINTS, G6P_R32(g + S_NJOINTS) + 1u);
    }
    /* deal each group into bins; points allowed per contact: all (4) when
     * its contacts' rows fit the budget left, else the budget per contact
     * (1, 2 or, from 3 on, 4) */
    uint32_t last = 0;
    for (uint32_t k = 0; k < G6P_R32(isl + I_NBODIES); k++) {
        const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k);
        const uint32_t r = g6p_root(g6p_slot(table, body));
        if (G6P_R32(r + S_PARENT) || last == r) continue;
        last = r;
        if (!g6p_deal(r)) return 0;
        const uint32_t left = G6P_R32(w + W_ROW_BUDGET) - G6P_R32(r + S_ROWS);
        if (G6P_R32(r + S_POINTS) < left) G6P_W32(r + S_POINTS, 4u);
        else {
            psp_divu(left, G6P_R32(r + S_NCONTACTS));
            const uint32_t q = psp_cpu.lo;
            G6P_W32(r + S_POINTS, q);
            if (!q) G6P_W32(r + S_POINTS, 1u);
            if (!(G6P_R32(r + S_POINTS) < 3u)) G6P_W32(r + S_POINTS, 4u);
        }
    }
    g6p_reserve_contacts(isl, table, frame);
    /* contacts between two groups merge them when they fit together, else
     * they are split (the copies go to the head of the list) */
    for (uint32_t c = G6P_R32(isl + I_CONTACTS); c; c = G6P_R32(c + C_NEXT)) {
        if (g6p_side(c, C_BODY_A, C_PART_A) && g6p_side(c, C_BODY_B, C_PART_B)) {
            const uint32_t a = g6p_root_of_side(table, c, C_BODY_A), b = g6p_root_of_side(table, c, C_BODY_B);
            if (a == b) G6P_W32(c + C_GROUP, a);
            else if (g6p_fits(w, isl, a, b)) {
                const uint32_t g = g6p_merge(a, b);
                g6p_deal(g);
                G6P_W32(c + C_GROUP, g);
            } else g6p_split(w, isl, c);
        } else if (g6p_side(c, C_BODY_A, C_PART_A)) G6P_W32(c + C_GROUP, g6p_root_of_side(table, c, C_BODY_A));
        else G6P_W32(c + C_GROUP, g6p_root_of_side(table, c, C_BODY_B));
    }
    /* every root group becomes an island (the first keeps this record),
     * its bodies and joints slices of this island's arrays */
    const uint32_t contacts = G6P_R32(isl + I_CONTACTS);
    const uint32_t nj = G6P_R32(isl + I_NJOINTS);
    uint32_t jcur = G6P_R32(isl + I_JOINTS), bcur = G6P_R32(isl + I_BODIES);
    int first = 1;
    for (uint32_t k = 0; k < nslots; k++) {
        const uint32_t slot = slots + S_SIZE * k;
        if (G6P_R32(slot + S_PARENT)) { G6P_W32(slot + S_ISLAND, G6P_R32(G6P_R32(slot + S_PARENT) + S_ISLAND)); continue; }
        uint32_t out;
        if (first) { first = 0; out = isl; G6P_W32(slot + S_ISLAND, isl); }
        else {
            const uint32_t n = G6P_R32(w + W_NISLANDS);
            out = G6P_R32(w + W_ISLANDS) + 40u * n;
            G6P_W32(w + W_NISLANDS, n + 1u);
            G6P_W32(slot + S_ISLAND, out);
        }
        G6P_W32(out + I_FLAGS, 0);
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_NBODIES, 0);
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_BODIES, bcur);
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_NPARTS, 0);
        const uint32_t nbodies = G6P_R32(slot + S_NBODIES);
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_NJOINTS, 0);
        bcur += 4u * nbodies;
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_JOINTS, jcur);
        const uint32_t njs = G6P_R32(slot + S_NJOINTS);
        G6P_W32(G6P_R32(slot + S_ISLAND) + I_CONTACTS, 0);
        jcur += 4u * njs;
        uint32_t prev = 0;
        for (uint32_t m = G6P_R32(slot + S_MEMBERS); m; m = G6P_R32(m + N_NEXT)) {
            const uint32_t body = G6P_R32(m + N_BODY);
            if (body == prev) continue;
            const uint32_t o = G6P_R32(slot + S_ISLAND);
            prev = body;
            const uint32_t arr = G6P_R32(o + I_BODIES), n = G6P_R32(o + I_NBODIES);
            G6P_W32(o + I_NBODIES, n + 1u);
            G6P_W32(arr + 4u * n, body);
            const uint32_t o2 = G6P_R32(slot + S_ISLAND);
            G6P_W32(o2 + I_NPARTS, G6P_R32(o2 + I_NPARTS) + G6P_R16(body + B_NPARTS));
        }
    }
    /* the joints, through a copy, to their groups' islands */
    for (uint32_t k = 0; k < nj; k++) {
        const uint32_t src = G6P_R32(isl + I_JOINTS), tmp = G6P_R32(w + W_JOINT_TMP);
        G6P_W32(tmp + 4u * k, G6P_R32(src + 4u * k));
    }
    for (uint32_t k = 0; k < nj; k++) {
        const uint32_t jt = G6P_R32(G6P_R32(w + W_JOINT_TMP) + 4u * k);
        const uint32_t o = G6P_R32(G6P_R32(jt + J_GROUP) + S_ISLAND);
        const uint32_t arr = G6P_R32(o + I_JOINTS), n = G6P_R32(o + I_NJOINTS);
        G6P_W32(o + I_NJOINTS, n + 1u);
        G6P_W32(arr + 4u * n, jt);
    }
    /* the contacts to theirs (pushed at the heads) */
    for (uint32_t c = contacts; c; ) {
        const uint32_t o = G6P_R32(G6P_R32(c + C_GROUP) + S_ISLAND), next = G6P_R32(c + C_NEXT);
        G6P_W32(c + C_NEXT, G6P_R32(o + I_CONTACTS));
        G6P_W32(o + I_CONTACTS, c);
        c = next;
    }
    return 1;
}

/* Every awake island's rows per bin, its parts dealt in order (bin rows
 * kept as the bin size times the closed bins plus the open one's). */
static void g6p_bin_rows(uint32_t w){
    uint32_t n = G6P_R32(w + W_NISLANDS);
    if (!n) return;
    uint32_t i = 0;
    do {
        const uint32_t isl = G6P_R32(w + W_ISLANDS) + 40u * i;
        if (G6P_R32(isl + I_FLAGS) & 1u) continue;
        for (uint32_t k = 0; k < 3u; k++) G6P_W16(isl + I_BIN_ROWS + 2u * k, 0);
        G6P_W32(isl + I_ROWS, 0);
        uint32_t bin = 0;
        int full = 0;
        for (uint32_t k = 0; k < G6P_R32(isl + I_NBODIES) && !full; k++) {
            const uint32_t body = G6P_R32(G6P_R32(isl + I_BODIES) + 4u * k);
            for (uint32_t j = 0, np = G6P_R16(body + B_NPARTS); j < np && !full; j++, np = G6P_R16(body + B_NPARTS)) {
                const uint32_t p = g6p_part(body, j);
                const uint32_t size = G6P_R16(G6P_BIN_SIZE);
                if ((int32_t)size < (int32_t)(G6P_R16(isl + I_BIN_ROWS + 2u * bin) + G6P_R16(p + P_ROWS))) {
                    bin++;
                    psp_mult(size, bin);
                    G6P_W32(isl + I_ROWS, psp_cpu.lo);
                }
                if (bin < 3u) {
                    const uint32_t at = isl + I_BIN_ROWS + 2u * bin;
                    G6P_W16(at, G6P_R16(at) + G6P_R16(p + P_ROWS));
                    G6P_W32(isl + I_ROWS, G6P_R32(isl + I_ROWS) + G6P_R16(p + P_ROWS));
                } else full = 1;
            }
        }
        n = G6P_R32(w + W_NISLANDS);
    } while (++i != n);
}

/* 089C35DC */
static uint32_t g6p_partition(uint32_t w){
    const uint32_t frame = phys_stack_push(G6P_FRAME);
    const uint32_t slots = G6P_R32(w + W_SLOTS), table = G6P_R32(w + W_SLOT_OF), nisl = G6P_R32(w + W_NISLANDS);
    G6P_W16(G6P_BIN_SIZE, 40u);
    for (uint32_t i = 0; i < nisl; i++) {
        const uint32_t isl = G6P_R32(w + W_ISLANDS) + 40u * i;
        if (G6P_R32(isl + I_FLAGS) & 1u) continue;
        int over;
        uint32_t total = g6p_count_rows(isl, slots, table, &over);
        if (over) total = g6p_thin_contacts(isl, total);
        int cut = G6P_R32(w + W_ROW_BUDGET) < total;
        if (!cut) cut = g6p_island_overflows(isl, frame);
        if (!cut) continue;
        if (!g6p_cut_island(w, isl, slots, table, frame)) { phys_stack_pop(G6P_FRAME); return 0; }
    }
    g6p_bin_rows(w);
    phys_stack_pop(G6P_FRAME);
    return w;
}

uint32_t g6_partition_islands(uint32_t w){ return g6p_partition(w); }
PHYS_ENTRY(089C35DC){ PV0 = g6p_partition(PA0); }
PHYS_ENTRY(089C30C0){ PV0 = g6p_split(PA0, PA1, PA2); }
