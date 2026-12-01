/* Fable PX, group G4: the query records of the broad phase (STATUS_g4.md).
 *
 *  089B7F44 CollectBoundedMatrixAndBoxRecords
 *  089B7704 ExpandShapeHierarchyIntoQueryRecords
 *  089B7418 AppendTriangleRecordsWithOptionalNormalRebuild
 *  089B7150 AppendFilteredCrossGroupBoundsPairs
 *
 * The query (q) keeps three parallel pools: records of 20 bytes at q+12
 * (used +16, capacity +20: body/ref +0, part +4 (16 bits), shape +8, id +12,
 * matrix +16), matrices of 64 bytes at q+24 (+28 used, +32 capacity), boxes
 * of 32 bytes (min +0, max +16) at q+36 indexed like the records; the
 * margin +112, the overflow flag +120. Shapes: +92 -> the kind record (+0
 * kind, 8 = compound; +16 box callback; +64 flags: 1 hierarchy, 2 no own
 * matrix, 4 mesh), compound children +64 -> {array (96 bytes each), count},
 * mesh callbacks +68 (records in a box) / +72 (triangles in a box). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_api.h"

void physics_reference_089B7F44(void), physics_reference_089B7704(void), physics_reference_089B7418(void);
void physics_reference_089B7150(void);
void psp_func_08991D30(void);

#define Q_REC 12u
#define Q_NREC 16u
#define Q_CAPREC 20u
#define Q_MAT 24u
#define Q_NMAT 28u
#define Q_CAPMAT 32u
#define Q_BOX 36u
#define Q_MARGIN 112u
#define Q_OVERFLOW 120u
#define SHAPE_KIND 92u
#define KIND_FLAGS 64u

/* div by 20 / arithmetic shift by 64 as the MIPS does them (div sets hi/lo). */
static uint32_t g4q_div20(uint32_t x){
    const int32_t v = (int32_t)x;
    psp_cpu.lo = (uint32_t)(v / 20); psp_cpu.hi = (uint32_t)(v % 20);
    return psp_cpu.lo;
}
static uint32_t g4q_div64(uint32_t x){
    const uint32_t t = (uint32_t)((int32_t)x >> 6) >> 26;
    return (uint32_t)((int32_t)(x + t) >> 6);
}
static void g4q_copy(uint32_t dst, uint32_t src, uint32_t bytes){
    uint8_t *d = g4_map(dst, bytes, 0x089B7704u); const uint8_t *s = g4_map(src, bytes, 0x089B7704u);
    for (uint32_t k = 0; k < bytes; k += 4u) phys_st32(d, k, phys_ld32(s, k));
    g4_dirty(dst, bytes);
}
static void g4q_matmul(uint32_t dst, uint32_t a, uint32_t b, uint32_t return_pc){
    PA0 = dst; PA1 = a; PA2 = b;
    g4_guest(PHYS_GUEST(08991D30), return_pc);
}
/* the box callback of a shape kind: (shape, matrix, 0, box) */
static void g4q_box(uint32_t kind, uint32_t shape, uint32_t mat, uint32_t box, uint32_t return_pc){
    PA0 = shape; PA1 = mat; PA2 = 0; PA3 = box;
    g4_indirect(phys_r32(kind + 16u), return_pc);
}
/* box b within margin m of box q (both 32 bytes) */
static int g4q_overlap(uint32_t b, uint32_t q, float m){
    const uint8_t *B = g4_map(b, 28, 0x089B7704u), *Q = g4_map(q, 28, 0x089B7704u);
    for (uint32_t k = 0; k < 12u; k += 4u) {
        if (!(g4_sub(phys_ldf(B, 16u + k), phys_ldf(Q, k)) <= m)) return 0;
        if (!(g4_sub(phys_ldf(Q, 16u + k), phys_ldf(B, k)) <= m)) return 0;
    }
    return 1;
}

/* ---- 089B7150 (q, nA, nB, maskA, maskB) -----------------------------------
 * Pairs every record of the first nA with each of the nB after them (q+0
 * the pair list, +4 its size, +8 capacity) unless: either is disabled
 * (shape word 1), the same body part, both whole bodies, masked by the part
 * mask table (maskA: +4 stride, +12 bits) or by the shape-group table
 * (maskB, the shapes' +90 ids), or their boxes are apart by more than the
 * margin. Returns the pair count. */
uint32_t g4_query_pairs(uint32_t q, uint32_t na, uint32_t nb, uint32_t mask_a, uint32_t mask_b){
    uint8_t *Q = g4_map(q, 124, 0x089B7150u);
    const float m = phys_ldf(Q, Q_MARGIN);
    const uint32_t pairs = phys_ld32(Q, 0), cap = phys_ld32(Q, 8u);
    const uint32_t recs = phys_ld32(Q, Q_REC), boxes = phys_ld32(Q, Q_BOX);
    uint32_t count = 0;
    if (na && nb && cap) {
        const uint8_t *R = g4_map(recs, 20u * (na + nb), 0x089B7150u), *B = g4_map(boxes, 32u * (na + nb), 0x089B7150u);
        uint8_t *P = g4_map(pairs, 8u * cap, 0x089B7150u);
        const uint8_t *MA = mask_a ? g4_map(mask_a, 12, 0x089B7150u) : NULL, *MB = mask_b ? g4_map(mask_b, 12, 0x089B7150u) : NULL;
        for (uint32_t i = 0; i < na && count < cap; i++) {
            const uint8_t *ra = R + 20u * i, *ba = B + 32u * i;
            if (phys_ld32(ra, 8) == 1u) continue;
            for (uint32_t j = 0; j < nb; j++) {
                const uint8_t *rb = R + 20u * (na + j), *bb = B + 32u * (na + j);
                const uint32_t sb = phys_ld32(rb, 8);
                if (sb == 1u) continue;
                const uint32_t pa = phys_ld16(ra, 4), pb = phys_ld16(rb, 4);
                if (phys_ld32(ra, 0) == phys_ld32(rb, 0) && pa == pb) continue;
                if (pa == 0xFFFFu && pb == 0xFFFFu) continue;
                if (MA) {
                    const int64_t p = (int64_t)(int32_t)pa * (int32_t)phys_ld32(MA, 4);
                    psp_cpu.lo = (uint32_t)p; psp_cpu.hi = (uint32_t)((uint64_t)p >> 32);
                    const uint32_t bit = (uint32_t)p + pb;
                    if (phys_r32(mask_a + 12u + 4u * (bit >> 5)) & (1u << (bit & 31u))) continue;
                }
                if (MB) {
                    const uint32_t ga = phys_ld16(g4_map(phys_ld32(ra, 8) + 90u, 2, 0x089B7150u), 0);
                    const uint32_t gb = phys_ld16(g4_map(sb + 90u, 2, 0x089B7150u), 0);
                    const int64_t p = (int64_t)(int32_t)ga * (int32_t)phys_ld32(MB, 4);
                    psp_cpu.lo = (uint32_t)p; psp_cpu.hi = (uint32_t)((uint64_t)p >> 32);
                    const uint32_t bit = (uint32_t)p + gb;
                    if (phys_r32(mask_b + 12u + 4u * (bit >> 5)) & (1u << (bit & 31u))) continue;
                }
                if (ba != bb) {
                    int ok = 1;
                    for (uint32_t k = 0; k < 12u && ok; k += 4u) {
                        if (!(g4_sub(phys_ldf(ba, 16u + k), phys_ldf(bb, k)) <= m)) ok = 0;
                        else if (!(g4_sub(phys_ldf(bb, 16u + k), phys_ldf(ba, k)) <= m)) ok = 0;
                    }
                    if (!ok) continue;
                }
                phys_st32(P, 8u * count, recs + 20u * i); phys_st32(P, 8u * count + 4u, recs + 20u * (na + j));
                count++;
                if (!(count < cap)) { phys_st32(Q, Q_OVERFLOW, 1); break; }
            }
        }
        if (count) g4_dirty(pairs, 8u * count);
    }
    phys_st32(Q, 4u, count);
    g4_dirty(q, 124);
    return count;
}
PHYS_ENTRY(089B7150){
    GUEST_PREEMPT_CHECK(0x089B7150u);
    psp_cpu.r[2] = g4_query_pairs(PA0, PA1, PA2, PA3, PT0);
}

/* ---- 089B7418 (q, ref, part, matrix, id, mesh) ----------------------------
 * The triangles a mesh query found (q+68 list of 76-byte triangles, +72
 * count; flag 0x10 at +72 of a triangle = skip) become triangle shapes (96
 * bytes from the pool q+88, +92 used, +96 capacity: the triangle, the
 * triangle kind 089ED774, the mesh's material +76..+84/+90) and records with
 * their boxes (0899B6BC, g1). With q+80 bit 2 the face normal (+48) is
 * rebuilt and normalised (089A4998, g2; degenerate ones are dropped) and
 * +28 = n . v0. Returns the number of records. (s1-s7/f20, which the MIPS
 * uses without saving, are its caller's to restore: only 089B7704 calls it.) */
#define G4_TRI_KIND 0x089ED774u
uint32_t g4_query_triangles(uint32_t q, uint32_t ref, uint32_t part, uint32_t mat, uint32_t id, uint32_t mesh){
    uint8_t *Q = g4_map(q, 124, 0x089B7150u);
    uint32_t tri = phys_ld32(Q, 68u), n = phys_ld32(Q, 72u), count = 0;
    for (uint32_t i = 0; i < n; ) {
        const uint32_t t = tri;
        tri = t + 76u;
        if (phys_r32(t + 72u) & 0x10u) { i++; continue; }
        if (!(phys_ld32(Q, 92u) < phys_ld32(Q, 96u)) || !(phys_ld32(Q, Q_NREC) < phys_ld32(Q, Q_CAPREC))) {
            phys_st32(Q, Q_OVERFLOW, 1); g4_dirty(q, 124); return count;
        }
        const uint32_t used = phys_ld32(Q, 92u);
        const uint32_t s = phys_ld32(Q, 88u) + 96u * used;
        i++;
        phys_st32(Q, 92u, used + 1u);
        g4q_copy(s, t, 76);
        phys_w32(s + 92u, G4_TRI_KIND);
        phys_wf(s + 76u, phys_rf(mesh + 76u)); phys_wf(s + 80u, phys_rf(mesh + 80u)); phys_wf(s + 84u, phys_rf(mesh + 84u));
        g4_w16(s + 90u, phys_ld16(g4_map(mesh + 90u, 2, 0x089B7418u), 0));
        const uint8_t *T = g4_map(t, 76, 0x089B7418u);
        if (phys_ld32(Q, 80u) & 2u) {
            const float x0 = phys_ldf(T, 0), y0 = phys_ldf(T, 4), z0 = phys_ldf(T, 8);
            const float x1 = phys_ldf(T, 16), y1 = phys_ldf(T, 20), z1 = phys_ldf(T, 24);
            const float x2 = phys_ldf(T, 32), y2 = phys_ldf(T, 36), z2 = phys_ldf(T, 40);
            phys_wf(s + 48u, g4_add(g4_add(g4_mul(y0, g4_sub(z1, z2)), g4_mul(y1, g4_sub(z2, z0))), g4_mul(y2, g4_sub(z0, z1))));
            phys_wf(s + 52u, g4_add(g4_add(g4_mul(z0, g4_sub(x1, x2)), g4_mul(z1, g4_sub(x2, x0))), g4_mul(z2, g4_sub(x0, x1))));
            phys_wf(s + 56u, g4_add(g4_add(g4_mul(x0, g4_sub(y1, y2)), g4_mul(x1, g4_sub(y2, y0))), g4_mul(x2, g4_sub(y0, y1))));
            if (g2_normalize(s + 48u, s + 48u) < phys_float(0x00800000u)) { n = phys_ld32(Q, 72u); continue; }
        }
        phys_wf(s + 28u, g4_add(g4_add(g4_mul(phys_rf(s + 48u), phys_ldf(T, 0)), g4_mul(phys_rf(s + 52u), phys_ldf(T, 4))),
                               g4_mul(phys_rf(s + 56u), phys_ldf(T, 8))));
        const uint32_t k = phys_ld32(Q, Q_NREC);
        const uint32_t r = phys_ld32(Q, Q_REC) + 20u * k, box = phys_ld32(Q, Q_BOX) + 32u * k;
        const uint32_t r1 = phys_r32(ref + 4u), r0 = phys_r32(ref);
        phys_w32(r + 4u, r1); phys_w32(r, r0);
        g4_w16(r + 4u, (uint16_t)part);
        phys_w32(r + 8u, s); phys_w32(r + 16u, mat);
        g1_shape_bounds_slot(s, mat, 0, box);
        phys_w32(r + 12u, phys_r32(t + 68u) + id);
        count++;
        phys_st32(Q, Q_NREC, phys_ld32(Q, Q_NREC) + 1u);
        n = phys_ld32(Q, 72u);
    }
    g4_dirty(q, 124);
    return count;
}
PHYS_ENTRY(089B7418){
    GUEST_PREEMPT_CHECK(0x089B7418u);
    psp_cpu.r[2] = g4_query_triangles(PA0, PA1, PA2 & 0xFFFFu, PA3, PT0, PT1);
}

/* ---- 089B7704 (q, ref, part, shape, matrix, id, rec, box_in; stack: qbox,
 * user) ----------------------------------------------------------------------
 * Expands a shape into records: a leaf becomes one record (kind 0 shapes
 * none); a compound its children (matrix = parent x child, 08991D30; box from
 * box_in or the kind's callback, kept within the margin of qbox),
 * recursively; a mesh the triangles in qbox (+72 callback, 089B7418) or the
 * records its +68 callback finds in qbox transformed into its space
 * (089A4E1C, g2), each with its matrix and box, recursing into hierarchies.
 * Returns the number of children / records handled. */
uint32_t g4_query_expand(uint32_t q, uint32_t ref, uint32_t part, uint32_t shape, uint32_t mat, uint32_t id,
                         uint32_t rec, uint32_t box_in, uint32_t qbox, uint32_t user){
    g4_saved keep; g4_save(&keep);
    uint8_t *Q = g4_map(q, 124, 0x089B7704u);
    uint32_t ret = 0;
    phys_st32(Q, Q_NREC, g4q_div20(rec - phys_ld32(Q, Q_REC)));
    phys_st32(Q, Q_NMAT, g4q_div64(mat - phys_ld32(Q, Q_MAT)));
    if (!(phys_ld32(Q, Q_NMAT) < phys_ld32(Q, Q_CAPMAT)) || !(phys_ld32(Q, Q_NREC) < phys_ld32(Q, Q_CAPREC))) {
        phys_st32(Q, Q_OVERFLOW, 1); goto done;
    }
    phys_st32(Q, Q_NMAT, phys_ld32(Q, Q_NMAT) + 1u);
    const uint32_t kind = phys_r32(shape + SHAPE_KIND);
    if (!(phys_r32(kind + KIND_FLAGS) & 1u)) {
        if (!phys_ld16(g4_map(kind, 2, 0x089B7704u), 0)) goto done;
        phys_w32(rec + 16u, mat);
        const uint32_t r1 = phys_r32(ref + 4u), r0 = phys_r32(ref);
        phys_w32(rec + 4u, r1); phys_w32(rec, r0);
        g4_w16(rec + 4u, (uint16_t)part);
        phys_w32(rec + 8u, shape); phys_w32(rec + 12u, id);
        phys_st32(Q, Q_NREC, phys_ld32(Q, Q_NREC) + 1u);
        ret = 1; goto done;
    }
    const float m = phys_ldf(Q, Q_MARGIN);
    const uint32_t id_hi = id << 16;
    if (phys_ld16(g4_map(kind, 2, 0x089B7704u), 0) == 8u) {
        const uint32_t list = phys_r32(shape + 64u);
        uint32_t child = phys_r32(list);
        const uint32_t nchild = phys_r32(list + 4u);
        ret = nchild;
        for (uint32_t i = 0; i < nchild; i++, child += 96u) {
            const uint32_t ck = phys_r32(child + SHAPE_KIND);
            if (!(phys_ld32(Q, Q_NMAT) < phys_ld32(Q, Q_CAPMAT)) || !(phys_ld32(Q, Q_NREC) < phys_ld32(Q, Q_CAPREC))) {
                phys_st32(Q, Q_OVERFLOW, 1); goto done;
            }
            const uint32_t cm = phys_ld32(Q, Q_MAT) + 64u * phys_ld32(Q, Q_NMAT);
            const uint32_t cb = phys_ld32(Q, Q_BOX) + 32u * phys_ld32(Q, Q_NREC);
            if (phys_r32(ck + KIND_FLAGS) & 2u) g4q_copy(cm, mat, 64);
            else if (mat) g4q_matmul(cm, child, mat, 0x089B7A08u);
            else g4q_copy(cm, child, 64);
            if (box_in) g4q_copy(cb, box_in, 32);
            else {
                g4q_box(ck, child, cm, cb, 0x089B7A6Cu);
                if (!(nchild < 2u) && cb != qbox && !g4q_overlap(cb, qbox, m)) continue;
            }
            g4_query_expand(q, ref, part, child, cm, i + id_hi, rec, box_in, qbox, user);
            rec = phys_ld32(Q, Q_REC) + 20u * phys_ld32(Q, Q_NREC);
        }
        goto done;
    }
    /* the query box grown by the margin */
    g4_frame f = g4_frame_open(32, 0x089B7704u);
    const uint8_t *QB = g4_map(qbox, 28, 0x089B7704u);
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, k, g4_add(phys_ldf(QB, k), m));
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, 16u + k, g4_sub(phys_ldf(QB, 16u + k), m));
    if (phys_r32(kind + KIND_FLAGS) & 4u) {
        if (!box_in) {
            PA0 = shape; PA1 = mat; PA2 = f.addr; PA3 = user; PT0 = q + 68u;
            g4_indirect(phys_r32(shape + 72u), 0x089B7C10u);
            if (psp_cpu.r[2]) ret = g4_query_triangles(q, ref, part, mat, id_hi, shape);
        }
    } else if (!box_in) {
        g2_transform_bounds(f.addr, f.addr, mat);
        PA0 = shape; PA1 = f.addr; PA2 = user; PA3 = q + 12u;
        g4_indirect(phys_r32(shape + 68u), 0x089B7C84u);
        const uint32_t found = psp_cpu.r[2];
        uint32_t r = rec;
        uint32_t box = phys_ld32(Q, Q_BOX) + 32u * g4q_div20(r - phys_ld32(Q, Q_REC));
        rec = phys_ld32(Q, Q_REC) + 20u * phys_ld32(Q, Q_NREC);
        ret = found;
        for (uint32_t i = 0; i < found; i++, r += 20u, box += 32u) {
            if (!(phys_ld32(Q, Q_NMAT) < phys_ld32(Q, Q_CAPMAT))) { phys_st32(Q, Q_OVERFLOW, 1); break; }
            const uint32_t sm = phys_ld32(Q, Q_MAT) + 64u * phys_ld32(Q, Q_NMAT);
            const uint32_t sub = phys_r32(r + 8u), sk = phys_r32(sub + SHAPE_KIND);
            phys_w32(r, phys_r32(ref));
            g4_w16(r + 4u, (uint16_t)part);
            phys_w32(r + 16u, sm);
            phys_w32(r + 12u, phys_r32(r + 12u) + id_hi);
            if (phys_r32(sk + KIND_FLAGS) & 2u) g4q_copy(sm, mat, 64);
            else if (mat) g4q_matmul(sm, sub, mat, 0x089B7E6Cu);
            else g4q_copy(sm, sub, 64);
            g4q_box(sk, sub, sm, box, 0x089B7E84u);
            if (phys_r32(sk + KIND_FLAGS) & 1u) {
                g4_query_expand(q, ref, part, sub, sm, phys_r32(r + 12u), rec, 0, qbox, user);
                rec = phys_ld32(Q, Q_REC) + 20u * phys_ld32(Q, Q_NREC);
                phys_w32(r + 8u, 1);
            } else phys_st32(Q, Q_NMAT, phys_ld32(Q, Q_NMAT) + 1u);
        }
    }
    g4_frame_close(&f);
done:
    g4_dirty(q, 124);
    g4_restore(&keep, G4_S0_S7_FP, 0x1u);
    return ret;
}
PHYS_ENTRY(089B7704){
    GUEST_PREEMPT_CHECK(0x089B7704u);
    psp_cpu.r[2] = g4_query_expand(PA0, PA1, PA2 & 0xFFFFu, PA3, PT0, PT1, PT2, PT3, phys_r32(PSP_), phys_r32(PSP_ + 4u));
}

/* ---- 089B7F44 (q, ref, box_in, box0, qbox, user) --------------------------
 * The records of one body reference (ref +0 body, +4 part or FFFF): the
 * whole body (its matrix, or identity flagged 0x20003, and box0) expanded
 * (089B7704); or each part of the body (+16 parts of 12 bytes: shape, -,
 * local matrix; +12 count): matrix, box (box_in stepping 32, box0 for a
 * single part, else the kind's callback), kept within the margin of qbox;
 * hierarchies expanded, leaves recorded. Returns the records added. */
uint32_t g4_query_collect(uint32_t q, uint32_t ref, uint32_t box_in, uint32_t box0, uint32_t qbox, uint32_t user){
    g4_saved keep; g4_save(&keep);
    uint8_t *Q = g4_map(q, 124, 0x089B7F44u);
    const uint32_t n0 = phys_ld32(Q, Q_NREC);
    uint32_t rec = phys_ld32(Q, Q_REC) + 20u * n0;
    const uint32_t rec_end = phys_ld32(Q, Q_REC) + 20u * phys_ld32(Q, Q_CAPREC);
    uint32_t mat = phys_ld32(Q, Q_MAT) + 64u * phys_ld32(Q, Q_NMAT);
    const uint32_t mat_end = phys_ld32(Q, Q_MAT) + 64u * phys_ld32(Q, Q_CAPMAT);
    uint32_t box = phys_ld32(Q, Q_BOX) + 32u * n0;
    const float m = phys_ldf(Q, Q_MARGIN);
    uint32_t ret;
    if (phys_ld16(g4_map(ref + 4u, 2, 0x089B7F44u), 0) == 0xFFFFu) {
        const uint32_t body = phys_r32(ref);
        if (!(phys_r32(phys_r32(body + SHAPE_KIND) + KIND_FLAGS) & 2u)) g4q_copy(mat, body, 64);
        else {
            uint8_t *M = g4_map(mat, 64, 0x089B7F44u);
            static const uint8_t ones[] = { 0, 5, 10 };
            for (uint32_t k = 0; k < 16u; k++) if (k != 3u && k != 7u && k != 11u && k != 15u) phys_stf(M, 4u * k, 0.0f);
            for (int k = 0; k < 3; k++) phys_stf(M, 4u * ones[k], 1.0f);
            phys_st32(M, 12, phys_ld32(M, 12) | 0x20003u);
            g4_dirty(mat, 64);
        }
        g4q_copy(phys_ld32(Q, Q_BOX) + 32u * n0, box0, 32);
        g4_query_expand(q, ref, phys_ld16(g4_map(ref + 4u, 2, 0x089B7F44u), 0), phys_r32(ref), mat, 0, rec, box_in, qbox, user);
        ret = phys_ld32(Q, Q_NREC) - n0;
        goto done;
    }
    const uint32_t body = phys_r32(ref);
    uint32_t part = phys_r32(body + 16u);
    const uint32_t nparts = phys_ld16(g4_map(body + 12u, 2, 0x089B7F44u), 0);
    for (uint32_t i = 0; i < nparts; i++, part += 12u) {
        if (!(mat < mat_end) || !(rec < rec_end)) { phys_st32(Q, Q_OVERFLOW, 1); break; }
        const uint32_t shape = phys_r32(part), kind = phys_r32(shape + SHAPE_KIND), local = phys_r32(part + 8u);
        if (phys_r32(kind + KIND_FLAGS) & 2u) g4q_copy(mat, local, 64);
        else if (!local) g4q_copy(mat, shape, 64);
        else g4q_matmul(mat, shape, local, 0x089B8308u);
        if (box_in) g4q_copy(box, box_in, 32);
        else if (nparts == 1u) g4q_copy(box, box0, 32);
        else g4q_box(kind, shape, mat, box, 0x089B83C4u);
        if (nparts == 1u || box == qbox || g4q_overlap(box, qbox, m)) {
            if (phys_r32(kind + KIND_FLAGS) & 1u) {
                g4_query_expand(q, ref, i & 0xFFFFu, shape, mat, 0, rec, box_in, qbox, user);
                rec = phys_ld32(Q, Q_REC) + 20u * phys_ld32(Q, Q_NREC);
                mat = phys_ld32(Q, Q_MAT) + 64u * phys_ld32(Q, Q_NMAT);
                box = phys_ld32(Q, Q_BOX) + 32u * phys_ld32(Q, Q_NREC);
            } else {
                const uint32_t r1 = phys_r32(ref + 4u), r0 = phys_r32(ref);
                phys_w32(rec + 4u, r1); phys_w32(rec, r0);
                g4_w16(rec + 4u, (uint16_t)i);
                phys_w32(rec + 12u, 0); phys_w32(rec + 8u, phys_r32(part));
                phys_w32(rec + 16u, mat);
                rec += 20u; box += 32u; mat += 64u;
            }
        }
        if (box_in) box_in += 32u;
    }
    const uint32_t nrec = g4q_div20(rec - phys_ld32(Q, Q_REC));
    phys_st32(Q, Q_NMAT, g4q_div64(mat - phys_ld32(Q, Q_MAT)));
    phys_st32(Q, Q_NREC, nrec);
    ret = nrec - n0;
done:
    g4_dirty(q, 124);
    g4_restore(&keep, G4_S0_S7_FP, 0x1u);
    return ret;
}
PHYS_ENTRY(089B7F44){
    GUEST_PREEMPT_CHECK(0x089B7F44u);
    psp_cpu.r[2] = g4_query_collect(PA0, PA1, PA2, PA3, PT0, PT1);
}
