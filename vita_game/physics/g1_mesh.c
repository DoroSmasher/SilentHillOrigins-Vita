/* Fable PX G1: bounds and triangle gathering of the representation-typed
 * shapes (shape+64 the data, shape+68 the representation, shape+76 the
 * collision skin added to every bound).
 *
 *   0899AEC0 ComputeShapeBoundsByRepresentation(shape, m, _, box): box =
 *            max 0..8, min 16..24. 0/1: the data's box (at +80 / +72),
 *            grown by the skin, then through m by 089A4CC0 when m; 2/3: a
 *            sphere (data+28 after 0895BA38 refreshes a dirty one / word
 *            data+92 + 4), its centre through m (affine) when m, radius +
 *            skin; 4: +-10000; others: v0 = 0.
 *   0899B1B0 EnumerateShapeTrianglesInExpandedBounds(shape, m, box, out):
 *            the box grown by the skin, then per representation the guest
 *            walkers (089CEF40 / 0899AC38 / 089CF1E4 / 089CF090) with the
 *            query (box, or the box corners in the shape's frame for 3) on
 *            the guest stack and the gatherer 0899AA2C / 0899AC14. v0 = shape.
 *   0899AA2C AppendNormalizedContactWithPackedMaterialNibble(_, mat, tri,
 *            list): a triangle with a unit normal (|n|^2 in [0.98, 1.02])
 *            appended (76 bytes: its 3 vertices, normal, mat, the triangle's
 *            index, the 4-bit material of that index (15 without a table));
 *            v0 = tri, or 0 when the list is full. */
#include "g1_common.h"
#include "g3_api.h"
#include "g6_api.h"

void psp_func_089A4CC0(void), psp_func_0895BA38(void), psp_func_089A417C(void),
     psp_func_089AAF10(void), psp_func_089CF1E4(void), psp_func_0899AC38(void),
     psp_func_089CF090(void);

#define G1_SHAPE_DATA 64u
#define G1_SHAPE_REP 68u
#define G1_SHAPE_SKIN 76u

uint32_t g1_append_contact(uint32_t mat, uint32_t tri, uint32_t list)
{
    if (!(phys_r32(list + 4) < phys_r32(list + 8))) return 0;
    const float x = phys_rf(tri), y = phys_rf(tri + 4), z = phys_rf(tri + 8);
    const float l2 = g1_add(g1_add(g1_mul(x, x), g1_mul(y, y)), g1_mul(z, z));
    if (l2 < g1_k(0x3F7AE148u) || !(l2 <= g1_k(0x3F828F5Cu))) return tri;
    const uint32_t idx = phys_r32(list + 4);
    phys_w32(list + 4, idx + 1u);
    const uint32_t rec = phys_r32(list) + 76u * idx;
    if (mat) phys_w32(list + 16, g3_selected_entry(mat));
    uint8_t *r = phys_map(rec, 76); const uint8_t *t = phys_map(tri, 40);
    const uint8_t *vp[3] = { 0, 0, 0 };
    int fast = r && t && g1_apart(rec, 76, tri, 40) && g1_apart(rec, 76, list, 20);
    for (uint32_t v = 0; fast && v < 3; v++) {
        const uint32_t pa = phys_ld32(t, 28 + 4u * v);
        vp[v] = phys_map(pa, 12);
        fast = vp[v] && g1_apart(rec, 76, pa, 12);
    }
    if (fast) {   /* the same words, through the maps */
        for (uint32_t v = 0; v < 3; v++) for (uint32_t c = 0; c < 12; c += 4) phys_st32(r, 16u * v + c, phys_ld32(vp[v], c));
        for (uint32_t c = 0; c < 12; c += 4) phys_st32(r, 48 + c, phys_ld32(t, c));
        phys_st32(r, 64, mat);
        const uint32_t ti = phys_ld32(t, 24);
        phys_st32(r, 68, ti);
        uint32_t nib = 15;
        const uint32_t table = phys_r32(list + 16);
        if (table) nib = (phys_r32(phys_r32(table) + (ti >> 3) * 4u) >> ((ti & 7u) * 4u)) & 0xFu;
        phys_st32(r, 72, nib);
        phys_dirty(rec, 76);
        return tri;
    }
    for (uint32_t v = 0; v < 3; v++) {
        const uint32_t p = phys_r32(tri + 28 + 4u * v);
        for (uint32_t c = 0; c < 3; c++) phys_w32(rec + 16u * v + 4u * c, phys_r32(p + 4u * c));
    }
    for (uint32_t c = 0; c < 3; c++) phys_w32(rec + 48 + 4u * c, phys_r32(tri + 4u * c));
    phys_w32(rec + 64, mat);
    const uint32_t ti = phys_r32(tri + 24);
    phys_w32(rec + 68, ti);
    uint32_t nib = 15;
    const uint32_t table = phys_r32(list + 16);
    if (table) nib = (phys_r32(phys_r32(table) + (ti >> 3) * 4u) >> ((ti & 7u) * 4u)) & 0xFu;
    phys_w32(rec + 72, nib);
    return tri;
}
PHYS_ENTRY(0899AA2C) { PV0 = g1_append_contact(PA1, PA2, PA3); }

uint32_t g1_mesh_bounds(uint32_t shape, uint32_t mat, uint32_t box)
{
    const uint32_t rep = phys_r32(shape + G1_SHAPE_REP);
    phys_stack_push(64);
    uint32_t r = 0;
    if (rep == 0 || rep == 1) {
        const uint32_t p = phys_r32(shape + G1_SHAPE_DATA) + (rep == 1 ? 72u : 80u);
        if (p) {
            for (uint32_t c = 0; c < 3; c++) phys_w32(box + 16 + 4u * c, phys_r32(p + 12 + 4u * c));
            for (uint32_t c = 0; c < 3; c++) phys_w32(box + 4u * c, phys_r32(p + 4u * c));
            for (uint32_t c = 0; c < 3; c++) phys_wf(box + 16 + 4u * c, g1_sub(phys_rf(box + 16 + 4u * c), phys_rf(shape + G1_SHAPE_SKIN)));
            for (uint32_t c = 0; c < 3; c++) phys_wf(box + 4u * c, g1_add(phys_rf(box + 4u * c), phys_rf(shape + G1_SHAPE_SKIN)));
            if (mat) { PA0 = box; PA1 = box; PA2 = mat; G1_CALL(089A4CC0, 0x0899AFF4u); }
            r = box;
        }
    } else if (rep == 4) {
        for (uint32_t c = 0; c < 3; c++) { phys_w32(box + 16 + 4u * c, 0xC61C4000u); }
        for (uint32_t c = 0; c < 3; c++) { phys_w32(box + 4u * c, 0x461C4000u); }
        PF(12) = g1_k(0xC61C4000u); PF(13) = g1_k(0x461C4000u);
        r = box;
    } else if (rep == 2 || rep == 3) {
        uint32_t s;
        if (rep == 2) {
            if (phys_r32(phys_r32(shape + G1_SHAPE_DATA) + 76) & 2u) { PA0 = phys_r32(shape + G1_SHAPE_DATA); G1_CALL(0895BA38, 0x0899B028u); }
            s = phys_r32(shape + G1_SHAPE_DATA) + 28u;
        } else s = phys_r32(phys_r32(shape + G1_SHAPE_DATA) + 92) + 4u;
        if (s) {
            float c[3], rad;
            if (mat) {
                const float x = phys_rf(s), y = phys_rf(s + 4), z = phys_rf(s + 8);
                for (uint32_t k = 0; k < 3; k++)
                    c[k] = g1_add(g1_add(g1_add(g1_mul(x, phys_rf(mat + 4 * k)), g1_mul(y, phys_rf(mat + 16 + 4 * k))),
                                         g1_mul(z, phys_rf(mat + 32 + 4 * k))), phys_rf(mat + 48 + 4 * k));
            } else for (uint32_t k = 0; k < 3; k++) c[k] = phys_rf(s + 4 * k);
            rad = g1_add(phys_rf(s + 12), phys_rf(shape + G1_SHAPE_SKIN));
            for (uint32_t k = 0; k < 3; k++) phys_wf(box + 4 * k, g1_add(c[k], rad));
            for (uint32_t k = 0; k < 3; k++) phys_wf(box + 16 + 4 * k, g1_sub(c[k], rad));
            r = box;
        }
    }
    phys_stack_pop(64);
    return r;
}
PHYS_ENTRY(0899AEC0) { PV0 = g1_mesh_bounds(PA0, PA1, PA3); }

PHYS_ENTRY(0899B1B0)
{
    const uint32_t shape = PA0, mat = PA1, box = PA2, out = PT0;
    phys_w32(out + 4, 0); phys_w32(out + 12, 0);
    const uint32_t sp = phys_stack_push(144);
    for (uint32_t k = 0; k < 4; k++) { phys_w32(sp + 32 + 4 * k, phys_r32(box + 4 * k)); phys_w32(sp + 48 + 4 * k, phys_r32(box + 16 + 4 * k)); }
    const float skin = phys_rf(shape + G1_SHAPE_SKIN);
    for (uint32_t k = 0; k < 3; k++) phys_wf(sp + 48 + 4 * k, g1_sub(phys_rf(sp + 48 + 4 * k), skin));
    for (uint32_t k = 0; k < 3; k++) phys_wf(sp + 32 + 4 * k, g1_add(phys_rf(sp + 32 + 4 * k), skin));
    const uint32_t rep = phys_r32(shape + G1_SHAPE_REP), data = phys_r32(shape + G1_SHAPE_DATA);
    if (rep == 0) {
        phys_w32(sp + 24, 4);
        for (uint32_t k = 0; k < 3; k++) { phys_w32(sp + 12 + 4 * k, phys_r32(sp + 48 + 4 * k)); phys_w32(sp + 4 * k, phys_r32(sp + 32 + 4 * k)); }
        g6_world_dispatch(data, sp, 0x0899AA2Cu, out);
    } else if (rep == 1) {
        phys_w32(out + 16, g3_selected_entry(data));
        PA0 = phys_r32(shape + G1_SHAPE_DATA); PA1 = sp + 32; PA2 = out;
        G1_CALL(0899AC38, 0x0899B38Cu);
        phys_w32(out + 12, phys_r32(out + 12) | 2u);
    } else if (rep == 2) {
        phys_w32(sp + 24, 3);
        PA0 = sp; PA1 = sp + 32; G1_CALL(089A417C, 0x0899B2C0u);
        PA0 = phys_r32(phys_r32(shape + G1_SHAPE_DATA) + 24); G1_CALL(089AAF10, 0x0899B2CCu);
        phys_w32(out + 16, PV0);
        PA0 = phys_r32(shape + G1_SHAPE_DATA); PA1 = sp; PA2 = 0x0899AC14u; PA3 = out;
        G1_CALL(089CF1E4, 0x0899B2E8u);
        phys_w32(out + 12, phys_r32(out + 12) | 1u);
    } else if (rep == 3) {
        phys_w32(sp + 24, 4);
        float m[4][3];
        for (uint32_t r = 0; r < 4; r++) for (uint32_t c = 0; c < 3; c++) m[r][c] = phys_rf(mat + 16 * r + 4 * c);
        for (uint32_t corner = 0; corner < 2; corner++) {   /* max (sp+32) to sp+0, min (sp+48) to sp+12 */
            const uint32_t from = sp + 32 + 16 * corner, to = sp + 12 * corner;
            const float d[3] = { g1_sub(phys_rf(from), m[3][0]), g1_sub(phys_rf(from + 4), m[3][1]), g1_sub(phys_rf(from + 8), m[3][2]) };
            float l[3];
            for (uint32_t r = 0; r < 3; r++) l[r] = g1_add(g1_add(g1_mul(d[0], m[r][0]), g1_mul(d[1], m[r][1])), g1_mul(d[2], m[r][2]));
            for (uint32_t r = 0; r < 3; r++) phys_wf(to + 4 * r, l[r]);
        }
        PA0 = phys_r32(shape + G1_SHAPE_DATA); G1_CALL(089AAF10, 0x0899B4A0u);
        phys_w32(out + 16, PV0);
        PA0 = phys_r32(shape + G1_SHAPE_DATA); PA1 = sp; PA2 = 0x0899AC14u; PA3 = out;
        G1_CALL(089CF090, 0x0899B4BCu);
        phys_w32(out + 12, phys_r32(out + 12) | 1u);
    }
    phys_stack_pop(144);
    PV0 = shape;
}
