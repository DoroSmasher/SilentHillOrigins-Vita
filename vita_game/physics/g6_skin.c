/* Fable PX G6: skin palette analysis as Vita C.
 *
 *  089CDF20 CountMaterialBoneInfluencesAndSubtrees(m) -> v0 m
 *
 * m: +8 mesh (triangles at +44: 8 bytes, vertex numbers u16 at 0/2/4,
 * material u16 at 6), +16/+20 arguments of 08950F1C (-> the bone count per
 * material row), +24 weights (16 bytes per vertex), +28 bone bytes (a word
 * per vertex), +44 the most bones one triangle uses, +48 triangle count,
 * +60 sub-tree count, +68 the largest weight lane in use (1..4), +72 bones
 * per material, +76 triangles per bone... (counts of first uses), +80 the
 * (material, bone) use counts, +84 triangles per material, +88/+92 the
 * sub-tree arrays handed to 089CCEA8.
 *
 * A vertex's lanes are its weights 0..3; a lane with weight > 0 names a bone
 * byte. As the MIPS does it, the byte of lane k is the word shifted right by
 * 8 for each of lanes 1..k-1 that was in use (and lane 3 always shifts once
 * more): the game's own reading, kept.
 *
 * Semantics follow the MIPS (generated batch-037). */
#include "g6_common.h"

void physics_reference_089CDF20(void);




/* One lane in use: bone b of the triangle t (material at t+6, row s2). */
static void g6_skin_use(uint32_t m, uint32_t t, uint32_t s2, uint32_t b, uint32_t bit, uint32_t seen[12], uint32_t *nseen){
    const uint32_t cell = G6_R32(m + 80) + 4u * (b + s2);
    G6_W32(cell, G6_R32(cell) + 1);
    if (G6_R32(G6_R32(m + 80) + 4u * (b + s2)) == 1) {
        const uint32_t pm = G6_R32(m + 72) + 4u * G6_R16(t + 6);
        G6_W32(pm, G6_R32(pm) + 1);
        const uint32_t pb = G6_R32(m + 76) + 4u * b;
        G6_W32(pb, G6_R32(pb) + 1);
    }
    G6_W32(m + 68, G6_R32(m + 68) | bit);
    uint32_t k = 0;
    while (k < *nseen && seen[k] != b) k++;
    if (k == *nseen) {
        if (k >= 12) psp_unimplemented(0x089CE0B0u, "g6: more than 12 bones in a triangle");
        seen[k] = b; (*nseen)++;
    }
}

uint32_t g6_skin_analyse(uint32_t m){
    const uint32_t mesh = G6_R32(m + 8), arg = G6_R32(m + 20);
    PA0 = G6_R32(m + 16); PA1 = arg;
    phys_stack_push(96);   /* the original's frame: the callees see the same sp */
    phys_call(0x08950F1Cu, 0x089CDF68u);
    const uint32_t rows = PV0;
    const uint32_t bones = G6_R32(m + 28), weights = G6_R32(m + 24);
    G6_W32(m + 68, 0); G6_W32(m + 44, 0);
    uint32_t t = G6_R32(mesh + 44);
    int have_mult = 0; uint32_t lo = 0, hi = 0;
    for (uint32_t i = 0; i < G6_R32(m + 48); i++, t += 8) {
        const uint32_t mat = G6_R16(t + 6);
        const int64_t p = (int64_t)(int32_t)mat * (int32_t)rows;
        lo = (uint32_t)p; hi = (uint32_t)((uint64_t)p >> 32); have_mult = 1;
        const uint32_t pc = G6_R32(m + 84) + 4u * mat;
        G6_W32(pc, G6_R32(pc) + 1);
        const uint32_t s2 = lo;
        uint32_t seen[12] = { 0 }, nseen = 0;
        for (uint32_t v = 0; v < 3; v++) {
            const uint32_t vi = G6_R16(t + 2 * v);
            uint32_t word = G6_R32(bones + 4u * vi);
            const uint32_t w = weights + 16u * vi;
            if (!(G6_RF(w + 0) <= 0.0f)) g6_skin_use(m, t, s2, word & 0xFF, 1, seen, &nseen);
            if (!(G6_RF(w + 4) <= 0.0f)) { word >>= 8; g6_skin_use(m, t, s2, word & 0xFF, 2, seen, &nseen); }
            if (!(G6_RF(w + 8) <= 0.0f)) { word >>= 8; g6_skin_use(m, t, s2, word & 0xFF, 4, seen, &nseen); }
            if (!(G6_RF(w + 12) <= 0.0f)) g6_skin_use(m, t, s2, (word >> 8) & 0xFF, 8, seen, &nseen);
        }
        if (G6_R32(m + 44) < nseen) G6_W32(m + 44, nseen);
    }
    if (have_mult) { psp_cpu.lo = lo; psp_cpu.hi = hi; }
    const uint32_t f = G6_R32(m + 68), nsub = G6_R32(m + 60);
    if (f & 8) G6_W32(m + 68, 4);
    else if (f & 4) G6_W32(m + 68, 3);
    else if (f & 2) G6_W32(m + 68, 2);
    else if (f & 1) G6_W32(m + 68, 1);
    for (uint32_t s = 0, n = nsub; s < n; s++) {
        PA0 = m; PA1 = arg; PA2 = s; PA3 = G6_R32(m + 88) + 4u * s; PT0 = G6_R32(m + 92) + 32u * s;
        phys_call(0x089CCEA8u, 0x089CE3DCu);
        n = G6_R32(m + 60);
    }
    phys_stack_pop(96);
    return m;
}

PHYS_ENTRY(089CDF20){ PV0 = g6_skin_analyse(PA0); }
