/* Fable PX G6: the solver's island builder as Vita C.
 *
 *  089C4E1C FindIslandRoot(entry) -> v0 island
 *  089C4E98 CreateIsland(ctx, e1, e2, link1, link2) -> v0 island
 *  089C4F64 AppendIslandBody(island, parent, e, link1, link2)
 *  089C5038 UnionIslands(ctx, i1, i2, link1, link2)
 *  089C52F0 ZeroFirstWordOfStridedRecords(ctx, T, n)
 *  089C531C ExportIslandsToSolverArrays(ctx, out, T, -, bodies, nbodies)
 *  089C5564 BuildIslandsFromConstraintsAndContacts(ctx, T, -, -, -, cons, ncons, contacts; sp[0] ncontacts)
 *  089C5A08 RebuildAndExportSolverIslands(out, ctx, T, nT, bodies, nbodies, cons, ncons; sp[0] contacts, sp[4] ncontacts)
 *
 * Union-find over the bodies: T holds a 16-byte entry per body { parent
 * entry (0: none yet, itself: root), island, next entry, body }. ctx = { -,
 * count, islands[] of 40 bytes at +8 }: { rank, nbodies, first entry, last
 * entry, nlinks1, first link1, last link1, nlinks2, first link2, last
 * link2 }. link1 is a constraint's list node (constraint + 8), link2 a
 * contact's (contact + 212); a link's word 0 is the next link.
 *
 * A body takes part when its "awake" bit is set: bit b = body.u16[32] of the
 * bit array word(word(body+36)+96). A constraint or contact joins the islands
 * of its awake bodies.
 *
 * Semantics follow the MIPS (generated batch-036): every guest word is read
 * and written in the original's order (the structures are pointer-linked
 * and may alias). 089C5564 and 089C531C clobber s0..s5 (089C5A08 saves them
 * for them); their guest entries leave the same values there. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g6_common.h"

void physics_reference_089C4E1C(void), physics_reference_089C4E98(void), physics_reference_089C4F64(void);
void physics_reference_089C5038(void), physics_reference_089C52F0(void), physics_reference_089C531C(void);
void physics_reference_089C5564(void), physics_reference_089C5A08(void);




/* 089C4E1C: the island of an entry's root (0 for an entry not in one),
 * compressing the path. */
static uint32_t g6_isl_find(uint32_t e){
    if (!G6_R32(e)) return 0;
    uint32_t r = G6_R32(e);
    if (r == e) return G6_R32(e + 4);
    for (uint32_t p = G6_R32(r); r != p; p = G6_R32(r)) r = p;
    for (uint32_t a = e, n = G6_R32(a); a != n; n = G6_R32(a)) { G6_W32(a, r); a = n; }
    return G6_R32(r + 4);
}

/* Append a link to one of an island's two link lists (base 16: link1,
 * 28: link2): { count, first, last }. */
static void g6_isl_link(uint32_t isl, uint32_t base, uint32_t link){
    G6_W32(link, 0);
    if (!G6_R32(isl + base)) {
        G6_W32(isl + base + 8, link); G6_W32(isl + base + 4, link); G6_W32(isl + base, 1);
    } else {
        G6_W32(G6_R32(isl + base + 8), link);
        const uint32_t n = G6_R32(isl + base);
        G6_W32(isl + base + 8, link); G6_W32(isl + base, n + 1);
    }
}

/* 089C4E98 */
static uint32_t g6_isl_create(uint32_t ctx, uint32_t e1, uint32_t e2, uint32_t l1, uint32_t l2){
    const uint32_t n = G6_R32(ctx + 4), isl = ctx + 40u * n + 8u;
    G6_W32(ctx + 4, n + 1);
    G6_W32(isl, 1);
    if (!e2 || e1 == e2) {
        G6_W32(e1, e1); G6_W32(e1 + 4, isl); G6_W32(e1 + 8, 0);
        G6_W32(isl + 12, e1); G6_W32(isl + 8, e1); G6_W32(isl + 4, 1);
    } else {
        G6_W32(e1, e1); G6_W32(e1 + 4, isl); G6_W32(e1 + 8, e2);
        G6_W32(e2, e1 ? e1 : e2);
        G6_W32(e2 + 4, 0); G6_W32(e2 + 8, 0);
        G6_W32(isl + 8, e1); G6_W32(isl + 12, G6_R32(e1 + 8)); G6_W32(isl + 4, 2);
    }
    if (l1) { G6_W32(l1, 0); G6_W32(isl + 24, l1); G6_W32(isl + 20, l1); G6_W32(isl + 16, 1); G6_W32(isl + 28, 0); }
    if (l2) { G6_W32(l2, 0); G6_W32(isl + 16, 0); G6_W32(isl + 36, l2); G6_W32(isl + 32, l2); G6_W32(isl + 28, 1); }
    return isl;
}

/* 089C4F64 */
static void g6_isl_append(uint32_t isl, uint32_t parent, uint32_t e, uint32_t l1, uint32_t l2){
    if (parent) {
        G6_W32(isl, G6_R32(isl) + 1);
        G6_W32(e, parent ? parent : e);
        G6_W32(e + 4, 0); G6_W32(e + 8, 0);
        G6_W32(G6_R32(isl + 12) + 8, e);
        const uint32_t n = G6_R32(isl + 4);
        G6_W32(isl + 12, e); G6_W32(isl + 4, n + 1);
    }
    if (l1) g6_isl_link(isl, 16, l1);
    if (l2) g6_isl_link(isl, 28, l2);
}

/* Concatenate i1's link list (base) onto i2's. */
static void g6_isl_merge_links(uint32_t i1, uint32_t i2, uint32_t base){
    if (!G6_R32(i1 + base)) return;
    const uint32_t first = G6_R32(i1 + base + 4);
    if (!G6_R32(i2 + base)) {
        G6_W32(i2 + base + 4, first); G6_W32(i2 + base + 8, G6_R32(i1 + base + 8)); G6_W32(i2 + base, G6_R32(i1 + base));
    } else {
        G6_W32(G6_R32(i2 + base + 8), first);
        const uint32_t last = G6_R32(i1 + base + 8), n = G6_R32(i2 + base);
        G6_W32(i2 + base + 8, last); G6_W32(i2 + base, n + G6_R32(i1 + base));
    }
}

/* 089C5038: merge island i1 into i2 by rank (the larger rank survives,
 * equal ranks: i2, rank + 1), then add the links; the last island of ctx
 * moves into the freed slot. */
static void g6_isl_union(uint32_t ctx, uint32_t i1, uint32_t i2, uint32_t l1, uint32_t l2){
    if (i1 == i2) {
        if (l1) g6_isl_link(i1, 16, l1);
        if (l2) g6_isl_link(i1, 28, l2);
        return;
    }
    if (G6_R32(i2) < G6_R32(i1)) { const uint32_t t = i2; i2 = i1; i1 = t; }
    else if (G6_R32(i2) == G6_R32(i1)) G6_W32(i2, G6_R32(i2) + 1);
    G6_W32(G6_R32(i1 + 8), G6_R32(i2 + 8));          /* i1's root entry now points at i2's */
    G6_W32(G6_R32(i1 + 8) + 4, 0);
    G6_W32(G6_R32(i2 + 12) + 8, G6_R32(i1 + 8));     /* i1's entries after i2's */
    { const uint32_t last = G6_R32(i1 + 12), n = G6_R32(i2 + 4);
      G6_W32(i2 + 12, last); G6_W32(i2 + 4, n + G6_R32(i1 + 4)); }
    g6_isl_merge_links(i1, i2, 16);
    g6_isl_merge_links(i1, i2, 28);
    if (l1) g6_isl_link(i2, 16, l1);
    if (l2) g6_isl_link(i2, 28, l2);
    const uint32_t n = G6_R32(ctx + 4) - 1;
    G6_W32(ctx + 4, n);
    if (!n) return;
    const uint32_t s = ctx + 40u * n + 8u;   /* in the original's load/store order */
    uint32_t a2 = G6_R32(s + 8), a3 = G6_R32(s + 0), t0 = G6_R32(s + 4);
    G6_W32(i1 + 8, a2); G6_W32(i1 + 0, a3);
    a2 = G6_R32(s + 12); G6_W32(i1 + 4, t0);
    a3 = G6_R32(s + 16); t0 = G6_R32(s + 20); G6_W32(i1 + 12, a2);
    a2 = G6_R32(s + 24); G6_W32(i1 + 16, a3);
    a3 = G6_R32(s + 28); G6_W32(i1 + 20, t0);
    t0 = G6_R32(s + 32); G6_W32(i1 + 24, a2);
    const uint32_t a0 = G6_R32(s + 36); G6_W32(i1 + 28, a3); G6_W32(i1 + 32, t0);
    a2 = G6_R32(i1 + 8); G6_W32(i1 + 36, a0);
    G6_W32(a2 + 4, i1);
}

static int g6_awake(uint32_t body){
    const uint32_t bit = G6_R16(body + 32);
    const uint32_t word = G6_R32(G6_R32(G6_R32(body + 36) + 96) + ((uint32_t)((int32_t)bit >> 5) << 2));
    return (word & (1u << (bit & 31))) != 0;
}
static uint32_t g6_entry_of(uint32_t T, uint32_t body){ return T + 16u * G6_R16(body + 32); }

/* One constraint or contact with bodies at b0 / b1 (the words at rec+o0 and
 * rec+o1, unused when the u16 after them is FFFF) and its link. */
static void g6_isl_join(uint32_t ctx, uint32_t T, uint32_t rec, uint32_t o0, uint32_t o1, uint32_t link, int is_contact){
    const uint32_t l1 = is_contact ? 0 : link, l2 = is_contact ? link : 0;
    const int a0 = G6_R16(rec + o0 + 4) != 0xFFFF && g6_awake(G6_R32(rec + o0));
    const int a1 = G6_R16(rec + o1 + 4) != 0xFFFF && g6_awake(G6_R32(rec + o1));
    if (a0 != a1) {   /* one awake body: it alone */
        const uint32_t b = G6_R32(rec + (a0 ? o0 : o1)), e = g6_entry_of(T, b);
        if (!G6_R32(e)) { G6_W32(e + 12, b); g6_isl_create(ctx, e, 0, l1, l2); }
        else g6_isl_append(g6_isl_find(e), 0, e, l1, l2);
        return;
    }
    const uint32_t b0 = G6_R32(rec + o0), b1 = G6_R32(rec + o1);
    const uint32_t e0 = g6_entry_of(T, b0), e1 = g6_entry_of(T, b1);
    const int n0 = !G6_R32(e0), n1 = !G6_R32(e1);
    if (n0) G6_W32(e0 + 12, b0);
    if (n1) G6_W32(e1 + 12, b1);
    if (n0 != n1) {
        if (n0) g6_isl_append(g6_isl_find(e1), e1, e0, l1, l2);
        else    g6_isl_append(g6_isl_find(e0), e0, e1, l1, l2);
    } else if (n0) g6_isl_create(ctx, e0, e1, l1, l2);
    else { const uint32_t i0 = g6_isl_find(e0), i1 = g6_isl_find(e1); g6_isl_union(ctx, i0, i1, l1, l2); }
}

/* What 089C5564 / 089C531C leave in s0..s5 (their callers' business). */
typedef struct { uint32_t s[6]; uint8_t set[6]; } g6_sres;
static void g6_sset(g6_sres *r, int k, uint32_t v){ if (r) { r->s[k] = v; r->set[k] = 1; } }

/* 089C5564 */
static void g6_isl_build(uint32_t ctx, uint32_t T, uint32_t cons, uint32_t ncons, uint32_t contacts, uint32_t ncontacts, g6_sres *res){
    g6_sset(res, 1, 0);
    if (ncons) {
        g6_sset(res, 0, 0xFFFF);
        for (uint32_t i = 0; i < ncons; i++) {
            const uint32_t c = G6_R32(cons + 4u * i);
            g6_isl_join(ctx, T, c, 80, 88, c + 8, 0);
            g6_sset(res, 2, c + 8);
        }
        g6_sset(res, 1, ncons);
    }
    for (uint32_t i = 0; i < ncontacts; i++) {
        const uint32_t r = contacts + 224u * i;
        if (!G6_R32(r + 172)) continue;
        g6_sset(res, 0, r + 212);
        g6_isl_join(ctx, T, r, 180, 188, r + 212, 1);
    }
}

/* 089C531C: the islands into out = { -, nislands, entries[], links[],
 * islands[] of 40 bytes }: { bodies, first contact, links, nbodies, nlinks,
 * dof (sum of the bodies' u16 at 12), 0 }; the contacts of an island are
 * chained through contact+220. Then each awake body of the list that is in
 * no island becomes an island of its own; bodies that were in one get their
 * entry cleared. */
static uint32_t g6_isl_export(uint32_t ctx, uint32_t out, uint32_t T, uint32_t list, uint32_t nlist, g6_sres *res){
    const uint32_t n = G6_R32(ctx + 4);
    uint32_t isl = n ? ctx + 8 : 0, ne = 0, nl = 0, i = 0;
    g6_sset(res, 4, 212);
    if (n) g6_sset(res, 3, 8);
    for (; i < n; i++, isl += 40) {
        const uint32_t cnt = G6_R32(isl + 4), nl1 = G6_R32(isl + 16), nl2 = G6_R32(isl + 28);
        const uint32_t o = G6_R32(out + 16) + 40u * i;
        G6_W32(o, G6_R32(out + 8) + 4u * ne);
        uint32_t e = G6_R32(isl + 8), dof = 0;
        g6_sset(res, 0, e);
        if (cnt) g6_sset(res, 2, 0);
        for (uint32_t k = 0; k < cnt; k++) {
            G6_W32(G6_R32(o) + 4u * k, G6_R32(e + 12));
            e = G6_R32(e + 8);
            dof += G6_R16(G6_R32(G6_R32(o) + 4u * k) + 12);
            g6_sset(res, 0, e); g6_sset(res, 1, k + 1); g6_sset(res, 2, 4u * (k + 1)); g6_sset(res, 5, 0);
        }
        if (!cnt) g6_sset(res, 1, 0);
        G6_W32(o + 12, cnt); G6_W32(o + 20, dof);
        G6_W32(o + 8, G6_R32(out + 12) + 4u * nl);
        ne += cnt;
        uint32_t v = G6_R32(isl + 20);
        for (uint32_t k = 0; k < nl1; k++) {
            G6_W32(G6_R32(o + 8) + 4u * k, v - 8);
            g6_sset(res, 1, v - 8);
            v = G6_R32(v);
            g6_sset(res, 0, 0);
        }
        G6_W32(o + 16, nl1); G6_W32(o + 4, 0);
        nl += nl1;
        v = G6_R32(isl + 32);
        uint32_t prev = 0;
        for (uint32_t k = 0; k < nl2; k++) {
            const uint32_t c = v - 212;
            if (!k) G6_W32(o + 4, c); else G6_W32(prev + 220, c);
            prev = c; v = G6_R32(v);
        }
        if (prev) G6_W32(prev + 220, 0);
        G6_W32(o + 24, 0);
    }
    G6_W32(out + 4, i);
    uint32_t m = n;
    for (uint32_t k = 0; k < nlist; k++) {
        const uint32_t b = G6_R32(list + 4u * k), e = g6_entry_of(T, b);
        if (G6_R32(e)) { G6_W32(e, 0); continue; }
        if (!g6_awake(b)) continue;
        const uint32_t o = G6_R32(out + 16) + 40u * m, slot = G6_R32(out + 8) + 4u * ne;
        G6_W32(o, slot); G6_W32(slot, b);
        G6_W32(o + 12, 1); G6_W32(o + 16, 0); G6_W32(o + 4, 0);
        m++; ne++;
        G6_W32(o + 24, 0); G6_W32(o + 20, G6_R16(G6_R32(G6_R32(o)) + 12));
    }
    G6_W32(out + 4, m);
    return m;
}

static void g6_sapply(const g6_sres *r){ for (int k = 0; k < 6; k++) if (r->set[k]) PR(16 + k) = r->s[k]; }

PHYS_ENTRY(089C4E1C){ PV0 = g6_isl_find(PA0); }
PHYS_ENTRY(089C4E98){ PV0 = g6_isl_create(PA0, PA1, PA2, PA3, PT0); PA0 = 1; }
PHYS_ENTRY(089C4F64){ g6_isl_append(PA0, PA1, PA2, PA3, PT0); }
PHYS_ENTRY(089C5038){ g6_isl_union(PA0, PA1, PA2, PA3, PT0); }
PHYS_ENTRY(089C52F0){ for (uint32_t i = 0; i < PA2; i++) G6_W32(PA1 + 16u * i, 0); }
PHYS_ENTRY(089C5564){
    g6_sres r = { { 0 }, { 0 } };
    g6_isl_build(PA0, PA1, PT1, PT2, PT3, G6_R32(PSP_), &r);
    g6_sapply(&r);
}
PHYS_ENTRY(089C531C){
    g6_sres r = { { 0 }, { 0 } };
    const uint32_t m = g6_isl_export(PA0, PA1, PA2, PT0, PT1, &r);
    g6_sapply(&r);
    PV0 = m;
}
/* 089C5A08: ctx emptied, the entries of T zeroed, the islands built from the
 * constraints and contacts and exported with the free bodies. The arrays
 * are windows (g6_common.h), mapped once: T, the island records, the
 * constraint list, the contacts, the export arrays. Returns 089C531C's v0. */
uint32_t g6_rebuild_islands(uint32_t out, uint32_t ctx, uint32_t T, uint32_t nT, uint32_t bodies, uint32_t nbodies,
                            uint32_t cons, uint32_t ncons, uint32_t contacts, uint32_t ncontacts){
    const uint32_t nisl = ncons + ncontacts + 1u;   /* at most one island per constraint or contact */
    if (nT < 0x10000u && nisl < 0x10000u && nbodies < 0x10000u) {
        g6_win_open(T, 16u * nT);
        g6_win_open(ctx, 8u + 40u * nisl);
        g6_win_open(contacts, 224u * ncontacts);
        g6_win_open(cons, 4u * ncons);
        g6_win_open(out, 20u);
        g6_win_open(G6_R32(out + 16), 40u * (nisl + nbodies));
        g6_win_open(G6_R32(out + 8), 4u * (nT + nbodies));
        g6_win_open(G6_R32(out + 12), 4u * (ncons + 1u));
    }
    G6_W32(ctx + 4, 0);
    for (uint32_t i = 0; i < nT; i++) G6_W32(T + 16u * i, 0);
    g6_isl_build(ctx, T, cons, ncons, contacts, ncontacts, NULL);
    const uint32_t m = g6_isl_export(ctx, out, T, bodies, nbodies, NULL);
    g6_win_close();
    return m;
}
PHYS_ENTRY(089C5A08){
    PV0 = g6_rebuild_islands(PA0, PA1, PA2, PA3, PT0, PT1, PT2, PT3, G6_R32(PSP_), G6_R32(PSP_ + 4));
}
