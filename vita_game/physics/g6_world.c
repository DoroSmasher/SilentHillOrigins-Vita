/* Fable PX G6: the collision world's box query as Vita C.
 *
 *  089CEF40 DispatchWorldIntersectionQuery(world, shape, cb, user) -> v0 world
 *  089CFEA4 TraverseSpatialTreesAndReportOverlappingTriangles(world, box, cb, user)
 *
 * The world is a kd-tree of sectors (root word at world+28; an inner node:
 * axis byte offset at 0 (< 0 marks a leaf), children at 8 / 12, split values
 * at 16 / 20). A leaf carries its triangles (index list at 4, 8 bytes per
 * triangle: vertex numbers u16 at 0, 2, 4; vertex array at 8, 12 bytes per
 * vertex) and, at the global offset word(08CF7FD0), its sector record: bounds
 * at 4..12 / 16..24, triangle count u16 at 28, node count u16 at 30, the
 * sector's own AABB tree at 32 (16-byte nodes, two 8-byte child entries:
 * axis byte (bits 2..3), count byte (FF: inner, then u16 child node number;
 * else a run of u16 first triangle at 2), split float at 4) and an optional
 * triangle remap table (u16) at 36.
 *
 * For each triangle that may touch the query box the callback is called as
 * cb(box, leaf, &rec, user; f12 = 0) with rec = { unit normal xyz, v0 xyz,
 * triangle number, &v0, &v1, &v2 } on the guest stack; a 0 return ends the
 * query. Triangles of tree parts wholly inside the box are reported without
 * the triangle test (089D4058); the 6-bit flags say which box faces still cut
 * the current part.
 *
 * Semantics follow the MIPS (generated batch-037), including which reads see
 * the caller's box live (sector test, flags, the triangle test, the callback
 * argument) and which see the copies the original takes (the kd descent: a
 * copy at entry; the AABB tree descent: a copy per sector).
 *
 * Phase A (speed): records are read through one mapping each; a leaf's
 * triangle records, vertices and tree nodes through windows mapped once per
 * leaf (a record outside a window maps on its own); the game's one callback
 * (0899AA2C, group 1) is called without the dispatcher. */
#include "g6_common.h"
#include "g1_api.h"

void physics_reference_089CFEA4(void), physics_reference_089CEF40(void);

#define G6_WORLD_ROOT      28
#define G6_SECTOR_OFFSET   0x08CF7FD0u   /* word: byte offset of a leaf's sector pointer */
#define G6_OUTER_SLOTS     65            /* the original's kd stack (sp+24..sp+280) */
#define G6_INNER_SLOTS     33            /* the original's AABB-tree stack (sp+352..sp+608) */
#define G6_MESH_CALLBACK   0x0899AA2Cu   /* the game's callback (group 1's port) */
#define G6_TRI_WIN   (8u * 0x10000u)     /* every triangle record a u16 can name */
#define G6_VERT_WIN  (12u * 0x10000u)
#define G6_NODE_WIN  (16u * 0x10000u)

typedef struct { uint32_t node, flags; } g6_entry;

typedef struct {
    uint32_t box, leaf, sector, cb, user, tris, verts;
    const uint8_t *qbox, *sec;
    uint8_t *tw, *vw;
} g6_query;

/* Report the triangles first..end-1 of a leaf run; returns 0 when the
 * callback ended the query. test: the box still cuts this part. */
static int g6_report_run(const g6_query *q, uint32_t first, uint32_t end, uint32_t test){
    uint32_t remap_at = 0; uint8_t *rw = NULL;   /* the remap table's window over first..end */
    for (int32_t i = (int32_t)first; i < (int32_t)end; i = (i + 1) & 0xFFFF) {
        const uint32_t remap = phys_ld32(q->sec, 36);     /* live: the callback may change it */
        uint32_t tri = (uint32_t)i;
        if (remap) {
            if (remap != remap_at) { remap_at = remap; rw = g6_window(remap + 2u * first, 2u * (end - first)); }
            tri = phys_ld16(g6_rec(rw, remap + 2u * first, 2u * (end - first), remap + 2u * (uint32_t)i, 2, 0x089D03C8u), 0);
        }
        const uint8_t *t = g6_rec(q->tw, q->tris, G6_TRI_WIN, q->tris + tri * 8u, 6, 0x089D03D0u);
        const uint32_t a0 = q->verts + 12u * phys_ld16(t, 0), a1 = q->verts + 12u * phys_ld16(t, 2), a2 = q->verts + 12u * phys_ld16(t, 4);
        float v0[3], v1[3], v2[3];
        memcpy(v0, g6_rec(q->vw, q->verts, G6_VERT_WIN, a0, 12, 0x089D0438u), 12);
        memcpy(v1, g6_rec(q->vw, q->verts, G6_VERT_WIN, a1, 12, 0x089D0438u), 12);
        memcpy(v2, g6_rec(q->vw, q->verts, G6_VERT_WIN, a2, 12, 0x089D0438u), 12);
        if (test) {
            g6_box bx; memcpy(&bx, q->qbox, 24);   /* live */
            if (!g6_triangle_box(&bx, v0, v1, v2)) continue;
        }
        /* n = (v1 - v0) x (v2 - v0), normalised unless its length is <= 0 */
        const float e1x = phys_fsub(v1[0], v0[0]), e1y = phys_fsub(v1[1], v0[1]), e1z = phys_fsub(v1[2], v0[2]);
        const float e2x = phys_fsub(v2[0], v0[0]), e2y = phys_fsub(v2[1], v0[1]), e2z = phys_fsub(v2[2], v0[2]);
        const float nx = phys_fsub(phys_fmul(e1y, e2z), phys_fmul(e1z, e2y));
        const float ny = phys_fsub(phys_fmul(e1z, e2x), phys_fmul(e1x, e2z));
        const float nz = phys_fsub(phys_fmul(e1x, e2y), phys_fmul(e1y, e2x));
        float s = phys_fsqrt(phys_fadd(phys_fadd(phys_fmul(nx, nx), phys_fmul(ny, ny)), phys_fmul(nz, nz)));
        if (!(s <= 0.0f)) s = phys_fdiv(1.0f, s);
        /* the record where the original keeps it (its frame is 768 bytes,
         * the record at +628), so the callback sees the same stack */
        const uint32_t rec = phys_stack_push(768) + 628u;
        uint8_t *r = g6_map(rec, 40, 0x089D0520u);
        phys_stf(r, 0, phys_fmul(nx, s)); phys_stf(r, 4, phys_fmul(ny, s)); phys_stf(r, 8, phys_fmul(nz, s));
        memcpy(r + 12, v0, 12);
        phys_st32(r, 24, tri); phys_st32(r, 28, a0); phys_st32(r, 32, a1); phys_st32(r, 36, a2);
        phys_dirty(rec, 40);
        uint32_t cbr;
        if (q->cb == G6_MESH_CALLBACK) cbr = g1_append_contact(q->leaf, rec, q->user);   /* direct C call */
        else {
            PA0 = q->box; PA1 = q->leaf; PA2 = rec; PA3 = q->user; PF(12) = 0.0f;
            phys_call(q->cb, 0x089D0538u);
            cbr = PV0;
        }
        PV0 = cbr;
        phys_stack_pop(768);
        if (!cbr) return 0;
    }
    return 1;
}

/* The sector's AABB tree against the box; returns 0 when the callback ended
 * the query. */
static int g6_query_sector(g6_query *q){
    const uint8_t *sec = q->sec, *leaf = g6_map(q->leaf, 12, 0x089CFFF4u);
    q->tris = phys_ld32(leaf, 4); q->verts = phys_ld32(leaf, 8);
    q->tw = g6_window(q->tris, G6_TRI_WIN); q->vw = g6_window(q->verts, G6_VERT_WIN);
    float b[6]; memcpy(b, q->qbox, 24);
    /* the sector's bounds must enclose the box's start... as the MIPS */
    if (!(phys_ldf(sec, 16) <= b[0]) || !(phys_ldf(sec, 20) <= b[1]) || !(phys_ldf(sec, 24) <= b[2]) ||
        phys_ldf(sec, 4) < b[3] || phys_ldf(sec, 8) < b[4] || phys_ldf(sec, 12) < b[5])
        return 1;
    /* the root entry: a run of all triangles when there is no tree */
    uint8_t root[8] = { 0, 0xFF, 0, 0 };
    if (!phys_ld16(sec, 30)) root[1] = (uint8_t)phys_ld16(sec, 28);
    float lo[3], hi[3];   /* the per-sector copy of the box (both copies the MIPS takes are equal) */
    memcpy(lo, b, 12); memcpy(hi, b + 3, 12);
    uint32_t flags = (phys_ldf(sec, 16) < b[3] ? 1u : 0u) | (phys_ldf(sec, 20) < b[4] ? 4u : 0u) | (phys_ldf(sec, 24) < b[5] ? 0x10u : 0u) |
                     (!(phys_ldf(sec, 4) <= b[0]) ? 2u : 0u) | (!(phys_ldf(sec, 8) <= b[1]) ? 8u : 0u) | (!(phys_ldf(sec, 12) <= b[2]) ? 0x20u : 0u);
    /* the stack holds child entries: guest addresses of 8-byte entries, or 0
     * for the root entry above. The node array's base is re-read per entry
     * as the original does; its window is remapped when it moves. */
    uint32_t nodes_at = 0; uint8_t *nw = NULL;
    g6_entry st[G6_INNER_SLOTS]; int top = 0;
    st[0].node = 0; st[0].flags = flags;
    do {
        uint32_t ent = st[top].node; uint32_t fl = st[top].flags;
        for (;;) {   /* one entry: split down to a run */
            const uint8_t *e = ent ? g6_rec(nw, nodes_at, G6_NODE_WIN, ent, 8, 0x089D0214u) : root;
            const uint32_t count = e[1], idx = phys_ld16(e, 2);
            if (count != 0xFF) {
                if (!g6_report_run(q, idx, idx + count, fl)) return 0;
                break;
            }
            const uint32_t nodes = phys_ld32(sec, 32), nd = nodes + 16u * idx;
            if (nodes != nodes_at || !nw) { nodes_at = nodes; nw = g6_window(nodes, G6_NODE_WIN); }
            const uint8_t *n = g6_rec(nw, nodes, G6_NODE_WIN, nd, 16, 0x089D0244u);
            if (!fl) {   /* wholly inside: every triangle under nd, leftmost to rightmost leaf */
                uint32_t c = n[1], first = phys_ld16(n, 2);
                while (c == 0xFF) { const uint8_t *m = g6_rec(nw, nodes, G6_NODE_WIN, nodes + 16u * first, 4, 0x089D0254u); c = m[1]; first = phys_ld16(m, 2); }
                const uint8_t *r = n + 8;
                c = r[1]; uint32_t last = phys_ld16(r, 2);
                while (c == 0xFF) { r = g6_rec(nw, nodes, G6_NODE_WIN, nodes + 16u * last + 8u, 4, 0x089D0278u); c = r[1]; last = phys_ld16(r, 2); }
                const uint32_t end = first + ((last + c - first) & 0xFFFF);
                if (!g6_report_run(q, first, end, 0)) return 0;
                break;
            }
            const uint32_t ax = n[0] & 0xC;
            if (ax == 12) psp_unimplemented(0x089D02B4u, "g6: tree axis 3");
            const int k = (int)(ax >> 2);
            const float s0 = phys_ldf(n, 4), s1 = phys_ldf(n, 12);
            if (!(s1 <= lo[k])) { ent = nd; continue; }            /* first child only */
            ent = nd + 8;                                          /* second child */
            if (s0 < hi[k]) continue;                              /* ... only */
            /* both: the second child stays below, the first goes on top */
            if (top + 1 >= G6_INNER_SLOTS) psp_unimplemented(0x089D0304u, "g6: tree stack overflow");
            st[top].node = nd + 8; st[top].flags = fl;
            uint32_t f0 = fl;
            if (s0 <= lo[k]) f0 &= ~(2u << (2 * k));
            if (!(s1 < hi[k])) st[top].flags &= ~(1u << (2 * k));
            st[++top].node = nd; st[top].flags = f0;
            ent = nd; fl = f0;
        }
    } while (top-- > 0);
    return 1;
}

void g6_world_query(uint32_t world, uint32_t box, uint32_t cb, uint32_t user){
    g6_query q = { box, 0, 0, cb, user, 0, 0, NULL, NULL, NULL, NULL };
    q.qbox = g6_map(box, 24, 0x089CFEA8u);
    float l[6]; memcpy(l, q.qbox, 24);   /* the copy the kd descent compares against */
    uint32_t st[G6_OUTER_SLOTS]; int top = 0;
    st[0] = phys_r32(world + G6_WORLD_ROOT);
    do {
        uint32_t node = st[top];
        for (;;) {
            const uint8_t *n = g6_map(node, 24, 0x089CFF4Cu);
            const int32_t off = phys_lds32(n, 0);
            if (off < 0) break;
            if (off != 0 && off != 4 && off != 8) psp_unimplemented(0x089CFF68u, "g6: kd axis offset");
            const int k = off >> 2;
            if (phys_ldf(n, 20) <= l[k]) {
                st[top] = phys_ld32(n, 12);
                if (!(phys_ldf(n, 16) < l[3 + k])) {
                    if (top + 1 >= G6_OUTER_SLOTS) psp_unimplemented(0x089CFFB4u, "g6: kd stack overflow");
                    st[++top] = phys_ld32(n, 8);
                }
            } else
                st[top] = phys_ld32(n, 8);
            node = st[top];
        }
        const uint32_t sector = phys_r32(node + phys_r32(G6_SECTOR_OFFSET));
        if (!sector) continue;
        q.leaf = node; q.sector = sector; q.sec = g6_map(sector, 40, 0x089CFFF4u);
        if (!g6_query_sector(&q)) return;
    } while (top-- > 0);
}

PHYS_ENTRY(089CFEA4){
    g6_world_query(PA0, PA1, PA2, PA3);
}

/* 089CEF40: by the shape's kind (word at shape+24): 1 -> 089CF2F8, 3 ->
 * 089D05B4(world, shape, shape, cb, user), 4 -> the box query above, 5 ->
 * 089D05B4(world, a copy of the 16 bytes word(0895AB4C(shape[0])) points
 * at, shape, cb, user). Returns the world. */
uint32_t g6_world_dispatch(uint32_t world, uint32_t shape, uint32_t cb, uint32_t user){
    const uint32_t frame = phys_stack_push(48);   /* the original's frame: callees see the same sp */
    switch (phys_r32(shape + 24)) {
    case 1:
        PA0 = world; PA1 = shape; PA2 = cb; PA3 = user;
        phys_call(0x089CF2F8u, 0x089CEFA0u);
        break;
    case 3:
        PA0 = world; PA1 = shape; PA2 = shape; PA3 = cb; PT0 = user;
        phys_call(0x089D05B4u, 0x089CEFD8u);
        break;
    case 4:
        g6_world_query(world, shape, cb, user);
        break;
    case 5: {
        PA0 = phys_r32(shape);
        phys_call(0x0895AB4Cu, 0x089CF034u);
        /* the 16 bytes v0 points at, into the frame's first 16 bytes */
        memmove(g6_map(frame, 16, 0x089CF044u), g6_map(PV0, 16, 0x089CF034u), 16);
        phys_dirty(frame, 16);
        PA0 = world; PA1 = frame; PA2 = shape; PA3 = cb; PT0 = user;
        phys_call(0x089D05B4u, 0x089CF070u);
        break;
    }
    default: break;
    }
    phys_stack_pop(48);
    return world;
}
PHYS_ENTRY(089CEF40){ PV0 = g6_world_dispatch(PA0, PA1, PA2, PA3); }
