/* vrw95: our own vegetation. The game's spruce (texture "In_road_Tree06x": cut-out cards in the world
 * sectors) is drawn as our own model (vrw_veg_spruce.h: an opaque crown, a narrow cut-out fringe). The
 * trees are found in the cards' own vertices, as the driver got them (the mesh copy, world space): a tree
 * is a tip (a vertex no higher vertex is near) with a crown under it. A tree is drawn with the sector mesh
 * that holds its tip, once per draw of that mesh, in place of the cards; the trunk stays the game's.
 * Diagnostic A/B: in odd 300-frame phases the cards are drawn as before (VRW VEG reports both phases'
 * frame times). No game memory, no game code: plain values from the boundary.
 * vrw118: the model is our hemlock v5a (vrw_veg_hemlock.h, the original tree is a
 * hemlock-like conifer, not a spruce), all opaque: no fringe, no alpha test (the cards' cut-out cost 2.94 ms at the
 * truck, vrw84d). VEG_SPRUCE stays the kind's name.
 * vrw121: the hemlock rejected (it looked awful up close); the models are our balsam fir and red spruce
 * (vrw_veg_conifers.h, the vrw95 spruce's recipe: an opaque crown, a narrow cut-out fringe), mixed by each tree's
 * place; our trees are not receivers of projected lights (the flashlight's light map: +0.9 ms with the hemlock,
 * vrw119d), as the cards they replace are not. */
#include <string.h>
#include <stdio.h>
#include "vrw_internal.h"
/* vrw121: the two conifers (vrw_veg_hemlock.h and vrw_veg_spruce.h are not used) */
#include "vrw_veg_conifers.h"

enum { VEG_NONE = 0, VEG_SPRUCE = 1 };
#define VEG_TREES 128u
#define VEG_SEEN 128u
#define VEG_SCAN 4096u
#define VEG_TEX_CORE ((vrw_id)0xF0E00010u)     /* our textures' ids: no game raster is there; + 0x20 a kind */
#define VEG_TEX_FRINGE ((vrw_id)0xF0E00020u)
#define VEG_AB_FRAMES 300u
#define VEG_KINDS 2u                            /* 0 balsam fir, 1 red spruce */

typedef struct { float x, z, y0, y1, rad, rgb[3]; vrw_id owner; uint8_t rot, kind; } veg_tree;
static veg_tree TR[VEG_TREES]; static unsigned ntr;
static struct { vrw_id key; uint32_t nverts; } SEEN[VEG_SEEN]; static unsigned nseen;
static struct { int tried, ok; vrwb_mem mem; const vrw_mvtx *cv[VEG_KINDS], *fv[VEG_KINDS]; const uint16_t *ci[VEG_KINDS], *fi[VEG_KINDS];
                uint32_t nci[VEG_KINDS], nfi[VEG_KINDS]; float width[VEG_KINDS]; } A;
static struct { uint64_t scans, points, tips, rejected, merged, trees_added, draws, tree_draws, refused, own_phase, cards_phase, full, resets, scan_us, scan_max_us; } C;   /* vrw130: scan_us */
static struct { uint64_t frame, t; unsigned phase; uint64_t frames[2], us[2]; } FT;

static void veg_reset(void){ ntr = 0; nseen = 0; C.resets++; }

unsigned vrw_veg_kind_of_name(const char *name, uint32_t n){ VQ_SYNC();
    static const char want[] = "in_road_tree06x";
    uint32_t i = 0;
    for (; i < n && name[i]; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (i >= sizeof want - 1u || c != want[i]) return VEG_NONE;
    }
    if (i != sizeof want - 1u) return VEG_NONE;
    veg_reset();   /* the texture is loaded with its level: the trees found before belong to another */
    return VEG_SPRUCE;
}

/* the model in GPU-readable memory, our two textures */
static int assets(void){
    if (A.tried) return A.ok;
    A.tried = 1;
    /* vrw121: the two conifers' models, one after the other (4-byte aligned) */
    static const struct { const vrw_mvtx *cv, *fv; const uint16_t *ci, *fi; uint32_t cvb, fvb, cib, fib; const uint8_t *tex, *ftex; unsigned tw, th, fw, fh; float width; } K[VEG_KINDS] = {
        { veg_fir_core_v, veg_fir_fringe_v, veg_fir_core_i, veg_fir_fringe_i, sizeof veg_fir_core_v, sizeof veg_fir_fringe_v, sizeof veg_fir_core_i, sizeof veg_fir_fringe_i,
          veg_fir_tex, veg_fir_ftex, VEG_FIR_TEX_W, VEG_FIR_TEX_H, VEG_FIR_FTEX_W, VEG_FIR_FTEX_H, VEG_FIR_WIDTH },
        { veg_rsp_core_v, veg_rsp_fringe_v, veg_rsp_core_i, veg_rsp_fringe_i, sizeof veg_rsp_core_v, sizeof veg_rsp_fringe_v, sizeof veg_rsp_core_i, sizeof veg_rsp_fringe_i,
          veg_rsp_tex, veg_rsp_ftex, VEG_RSP_TEX_W, VEG_RSP_TEX_H, VEG_RSP_FTEX_W, VEG_RSP_FTEX_H, VEG_RSP_WIDTH } };
    uint32_t bytes = 64u;
    for (unsigned k = 0; k < VEG_KINDS; k++) bytes += K[k].cvb + K[k].fvb + ((K[k].cib + 3u) & ~3u) + ((K[k].fib + 3u) & ~3u);
    if (!vrwb_mem_alloc(&A.mem, "vrw_veg", bytes, VRWB_MEM_GPU_READ) || !A.mem.base) { fprintf(stderr, "VRW VEG model memory failed\n"); return 0; }
    uint8_t *p = A.mem.base;
    for (unsigned k = 0; k < VEG_KINDS; k++) {
        memcpy(p, K[k].cv, K[k].cvb); A.cv[k] = (const vrw_mvtx *)(void *)p; p += K[k].cvb;
        memcpy(p, K[k].fv, K[k].fvb); A.fv[k] = (const vrw_mvtx *)(void *)p; p += K[k].fvb;
        memcpy(p, K[k].ci, K[k].cib); A.ci[k] = (const uint16_t *)(void *)p; p += (K[k].cib + 3u) & ~3u;
        memcpy(p, K[k].fi, K[k].fib); A.fi[k] = (const uint16_t *)(void *)p; p += (K[k].fib + 3u) & ~3u;
        A.nci[k] = K[k].cib / 2u; A.nfi[k] = K[k].fib / 2u; A.width[k] = K[k].width;
        if (!vrw_texture_own(VEG_TEX_CORE + 0x20u * k, K[k].tw, K[k].th, K[k].tex)
            || !vrw_texture_own(VEG_TEX_FRINGE + 0x20u * k, K[k].fw, K[k].fh, K[k].ftex)) { fprintf(stderr, "VRW VEG textures failed\n"); return 0; }
    }
    A.ok = 1;
    fprintf(stderr, "VRW VEG ready: fir %u + %u tris, red spruce %u + %u tris (core + fringe)\n",
            (unsigned)(A.nci[0] / 3u), (unsigned)(A.nfi[0] / 3u), (unsigned)(A.nci[1] / 3u), (unsigned)(A.nfi[1] / 3u));
    return 1;
}

/* the trees whose tips are in this mesh's vertices (world space), added to (or merged with) the list */
static float SX[VEG_SCAN], SY[VEG_SCAN], SZ[VEG_SCAN];
/* vrw130 (B36): the points by xz cells (a counting sort), so a point is compared only with the points of the cells
 * within the distance asked; vrw121-129 compared every point with every other: ~230 ms on the game thread in the
 * frame the road's tree sectors were first seen (the first frame after the intro film). The same trees. */
#define VEG_CELLS 4096u
static uint16_t GO[VEG_SCAN]; static uint32_t GS[VEG_CELLS + 1u];
static struct { float x0, z0, inv; uint32_t w, h; } G;
static uint32_t cell_x(float x){ const float f = (x - G.x0) * G.inv; return f > 0.0f ? (f < (float)(G.w - 1u) ? (uint32_t)f : G.w - 1u) : 0u; }
static uint32_t cell_z(float z){ const float f = (z - G.z0) * G.inv; return f > 0.0f ? (f < (float)(G.h - 1u) ? (uint32_t)f : G.h - 1u) : 0u; }
static void grid_make(uint32_t nv){
    float x0 = SX[0], x1 = SX[0], z0 = SZ[0], z1 = SZ[0];
    for (uint32_t i = 1; i < nv; i++) {
        x0 = SX[i] < x0 ? SX[i] : x0; x1 = SX[i] > x1 ? SX[i] : x1;
        z0 = SZ[i] < z0 ? SZ[i] : z0; z1 = SZ[i] > z1 ? SZ[i] : z1;
    }
    G.x0 = x0; G.z0 = z0; G.w = G.h = 1u; G.inv = 0.0f;
    if (x1 - x0 < 1.0e6f && z1 - z0 < 1.0e6f) {   /* else (not finite, or huge): one cell, every point compared as before */
        float cs = 3.5f;   /* the largest distance asked */
        for (;;) {
            const uint32_t w = (uint32_t)((x1 - x0) / cs) + 1u, h = (uint32_t)((z1 - z0) / cs) + 1u;
            if ((uint64_t)w * h <= VEG_CELLS) { G.w = w; G.h = h; G.inv = 1.0f / cs; break; }
            cs *= 2.0f;
        }
    }
    const uint32_t nc = G.w * G.h;
    memset(GS, 0, (nc + 1u) * sizeof GS[0]);
    for (uint32_t i = 0; i < nv; i++) GS[cell_z(SZ[i]) * G.w + cell_x(SX[i]) + 1u]++;
    for (uint32_t c = 0; c < nc; c++) GS[c + 1u] += GS[c];
    static uint32_t at[VEG_CELLS];
    memcpy(at, GS, nc * sizeof at[0]);
    for (uint32_t i = 0; i < nv; i++) GO[at[cell_z(SZ[i]) * G.w + cell_x(SX[i])]++] = (uint16_t)i;
}
/* the cells within r of point i: for each, its points k in [GS[c], GS[c + 1]) are GO[k] */
#define NEAR_CELLS(i, r) for (uint32_t cz_ = cell_z(SZ[i] - (r)), cz1_ = cell_z(SZ[i] + (r)); cz_ <= cz1_; cz_++) \
                         for (uint32_t cx_ = cell_x(SX[i] - (r)), cx1_ = cell_x(SX[i] + (r)), c_; cx_ <= cx1_ && (c_ = cz_ * G.w + cx_, 1); cx_++) \
                         for (uint32_t k_ = GS[c_]; k_ < GS[c_ + 1u]; k_++)
static void scan(vrw_id key, const vrw_mvtx *v, uint32_t nv, const float *world){
    C.scans++;
    if (nv > VEG_SCAN) nv = VEG_SCAN;
    float rgb[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < nv; i++) {
        const float x = v[i].x, y = v[i].y, z = v[i].z;
        if (world) {   /* row vectors: p x world */
            SX[i] = x * world[0] + y * world[4] + z * world[8] + world[12];
            SY[i] = x * world[1] + y * world[5] + z * world[9] + world[13];
            SZ[i] = x * world[2] + y * world[6] + z * world[10] + world[14];
        } else { SX[i] = x; SY[i] = y; SZ[i] = z; }
        for (unsigned k = 0; k < 3u; k++) rgb[k] += v[i].rgba[k];
    }
    if (!nv) return;
    for (unsigned k = 0; k < 3u; k++) rgb[k] /= (float)nv * 255.0f;
    C.points += nv;
    grid_make(nv);   /* vrw130 */
    for (uint32_t i = 0; i < nv; i++) {
        int tip = 1;
        NEAR_CELLS(i, 2.5f) {   /* a higher vertex within 2.5 (xz): not a tip */
            const uint32_t j = GO[k_];
            if (SY[j] <= SY[i]) continue;
            const float dx = SX[j] - SX[i], dz = SZ[j] - SZ[i];
            if (dx * dx + dz * dz < 6.25f) { tip = 0; goto tip_known; }   /* vrw131: out of every cell (vrw130 left only the one) */
        }
    tip_known:
        if (!tip) continue;
        int dup = 0;   /* the same tip again (shared vertices) */
        {   /* the same place: the same cell */
            const uint32_t c = cell_z(SZ[i]) * G.w + cell_x(SX[i]);
            for (uint32_t k = GS[c]; k < GS[c + 1u] && !dup; k++) { const uint32_t j = GO[k]; if (j < i && SY[j] == SY[i] && SX[j] == SX[i] && SZ[j] == SZ[i]) dup = 1; }
        }
        if (dup) continue;
        C.tips++;
        /* the crown under it: points within 3.5 and below; their centre near the tip, their height span > 5.5 */
        unsigned n = 0, hist[64]; float cx = 0, cz = 0, ymin = SY[i];
        memset(hist, 0, sizeof hist);
        NEAR_CELLS(i, 3.5f) {
            const uint32_t j = GO[k_];
            const float dx = SX[j] - SX[i], dz = SZ[j] - SZ[i], d2 = dx * dx + dz * dz;
            if (d2 >= 12.25f || SY[j] >= SY[i]) continue;
            n++; cx += SX[j]; cz += SZ[j]; if (SY[j] < ymin) ymin = SY[j];
            unsigned b = (unsigned)(__builtin_sqrtf(d2) / 3.5f * 64.0f); hist[b < 64u ? b : 63u]++;
        }
        if (n < 20u) { C.rejected++; continue; }
        cx /= (float)n; cz /= (float)n;
        const float ox = cx - SX[i], oz = cz - SZ[i];
        if (ox * ox + oz * oz >= 1.0f || SY[i] - ymin <= 5.5f) { C.rejected++; continue; }
        unsigned acc = 0, b = 0;   /* the 85th percentile of the distances: the crown's radius */
        for (; b < 64u; b++) { acc += hist[b]; if (acc * 100u >= n * 85u) break; }
        const float rad = (b + 1u) * 3.5f / 64.0f;
        veg_tree *t = NULL;
        for (unsigned k = 0; k < ntr && !t; k++) { const float dx = TR[k].x - SX[i], dz = TR[k].z - SZ[i]; if (dx * dx + dz * dz < 1.0f) t = &TR[k]; }
        if (t) {   /* the same tree from another sector: the higher tip owns it */
            C.merged++;
            if (SY[i] > t->y1) { t->x = SX[i]; t->z = SZ[i]; t->y1 = SY[i]; t->owner = key; }
            if (ymin < t->y0) t->y0 = ymin;
            if (rad > t->rad) t->rad = rad;
            continue;
        }
        if (ntr >= VEG_TREES) { C.full++; continue; }
        t = &TR[ntr++]; C.trees_added++;
        t->x = SX[i]; t->z = SZ[i]; t->y0 = ymin; t->y1 = SY[i]; t->rad = rad; t->owner = key;
        memcpy(t->rgb, rgb, sizeof rgb);
        const uint32_t h = (uint32_t)(int32_t)(SX[i] * 7.0f) * 2654435761u ^ (uint32_t)(int32_t)(SZ[i] * 13.0f) * 40503u;
        t->rot = (uint8_t)(h >> 13 & 7u);
        t->kind = (uint8_t)(h >> 7 & 1u);   /* vrw121: fir or red spruce, by the tree's place (the same every visit) */
    }
}

static void frame_note(unsigned phase){
    const uint64_t f = vrw_frames_shown();
    if (f == FT.frame) return;
    const uint64_t t = vrwb_time_us();
    if (FT.frame && f == FT.frame + 1u && FT.phase == phase) { FT.frames[phase]++; FT.us[phase] += t - FT.t; }
    FT.frame = f; FT.t = t; FT.phase = phase;
}

/* vrw96: the spruce kept but off (the original tree back for now; the spruce gave ~1 ms at the truck, vrw95d).
 * vrw118: on again with the hemlock (A/B of 300 frames against the cards, VRW VEG) */
#define VEG_ON 0   /* vrw236: off (test the truck without our trees, geometry is in CDRAM since vrw194); vrw121: on with the fir and red spruce */
#define VEG_AB 0   /* vrw122d: ours always (vrw121 A/B at the truck: 16.83 ms ours vs 17.5 ms the cards; the look accepted) */
int vrw_veg_mesh(const vrw_mesh *m, vrw_id key, const vrw_mvtx *v, uint32_t nverts, const float *world, unsigned kind){ VQ_SYNC();
    if (!VEG_ON || kind != VEG_SPRUCE) return -1;
    const unsigned phase = VEG_AB ? (unsigned)(vrw_frames_shown() / VEG_AB_FRAMES % 2u) : 0u;   /* 0: ours, 1: the cards */
    frame_note(phase);
    if (phase) { C.cards_phase++; return -1; }
    C.own_phase++;
    if (!assets()) { C.refused++; return -1; }
    unsigned s = 0;
    for (; s < nseen; s++) if (SEEN[s].key == key && SEEN[s].nverts == nverts) break;
    if (s == nseen) {
        if (nseen < VEG_SEEN) { SEEN[nseen].key = key; SEEN[nseen].nverts = nverts; nseen++; }
        const uint64_t t0 = vrwb_time_us();   /* vrw130 (B36) */
        scan(key, v, nverts, world);
        const uint64_t dt = vrwb_time_us() - t0; C.scan_us += dt; if (dt > C.scan_max_us) C.scan_max_us = dt;
    }
    const float *vp = vrw_view_projection();
    if (!vp) { C.refused++; return 0; }
    static const float rc[8] = { 1.0f, 0.70711f, 0.0f, -0.70711f, -1.0f, -0.70711f, 0.0f, 0.70711f };
    static const float rs[8] = { 0.0f, 0.70711f, 1.0f, 0.70711f, 0.0f, -0.70711f, -1.0f, -0.70711f };
    const int lighted = m->lit && vrw_lights_for(m->light_owner);
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const uint8_t *base = lighted && !m->modulate ? white : m->colour;
    /* our draws: depth tested and written, no culling (the crown's both sides), the fringe cut at alpha 128 */
    uint32_t old[5]; static const uint32_t st[5] = { 6u, 8u, 20u, 29u, 30u };   /* ZTEST, ZWRITE, CULLMODE, ALPHATESTFUNCTION, ALPHATESTFUNCTIONREF */
    for (unsigned k = 0; k < 5u; k++) if (!vrw_state_get(st[k], &old[k])) old[k] = 0u;
    vrw_state_set(6u, 1u); vrw_state_set(8u, 1u); vrw_state_set(20u, 1u);
    int drawn = 0;
    for (unsigned k = 0; k < ntr; k++) {
        const veg_tree *t = &TR[k];
        if (t->owner != key) continue;
        const unsigned kd = t->kind < VEG_KINDS ? t->kind : 0u;
        const float h = t->y1 - t->y0, r = t->rad * A.width[kd], c = rc[t->rot], sn = rs[t->rot];
        const float w[16] = { c * r, 0.0f, -sn * r, 0.0f,   0.0f, h, 0.0f, 0.0f,   sn * r, 0.0f, c * r, 0.0f,   t->x, t->y0, t->z, 1.0f };
        float mvp[16];
        for (unsigned row = 0; row < 4u; row++) for (unsigned col = 0; col < 4u; col++)
            mvp[4u * row + col] = w[4u * row] * vp[col] + w[4u * row + 1u] * vp[4u + col] + w[4u * row + 2u] * vp[8u + col] + w[4u * row + 3u] * vp[12u + col];
        uint8_t colour[4];
        for (unsigned j = 0; j < 3u; j++) { const float q = base[j] * t->rgb[j]; colour[j] = (uint8_t)(q > 255.0f ? 255.0f : q); }
        colour[3] = 255u;
        /* vrw121: receiver 0: out of the projected lights (the flashlight's light map), as the cards are */
        const vrw_draw_lit lit = { w, m->ka, m->kd, m->prelit ? 1.0f : 0.0f, (uint8_t)(lighted != 0), 0u, NULL, 0u, NULL };
        vrw_state_set(29u, 8u);   /* the core: no alpha test (always) */
        const int a = vrw_draw_3d(A.cv[kd], A.ci[kd], A.nci[kd], VRW_PRIM_TRIANGLES, mvp, colour, VEG_TEX_CORE + 0x20u * kd, 0x1102u, 0, NULL, 0u, &lit);
        vrw_state_set(29u, 5u); vrw_state_set(30u, 127u);   /* the fringe: alpha greater than 127 */
        const int b = vrw_draw_3d(A.fv[kd], A.fi[kd], A.nfi[kd], VRW_PRIM_TRIANGLES, mvp, colour, VEG_TEX_FRINGE + 0x20u * kd, 0x3102u, 0, NULL, 0u, &lit);
        if (a > 0 || b > 0) { drawn = 1; C.tree_draws++; }
        C.draws += (a > 0) + (b > 0);
    }
    for (unsigned k = 0; k < 5u; k++) vrw_state_set(st[k], old[k]);
    (void)drawn;
    return 1;   /* the cards are not drawn in our phase (a mesh without a tip of its own draws nothing) */
}

void vrw_veg_report(void){ VQ_SYNC();
    fprintf(stderr, "VRW VEG trees=%u meshes=%u scans=%llu points=%llu tips=%llu rejected=%llu merged=%llu added=%llu full=%llu resets=%llu draws=%llu tree_draws=%llu refused=%llu"
            " own_meshes=%llu cards_meshes=%llu scan_ms=%.2f scan_max_ms=%.2f | frame ms: own %.2f (%llu frames) cards %.2f (%llu frames)\n",
            ntr, nseen, (unsigned long long)C.scans, (unsigned long long)C.points, (unsigned long long)C.tips, (unsigned long long)C.rejected,
            (unsigned long long)C.merged, (unsigned long long)C.trees_added, (unsigned long long)C.full, (unsigned long long)C.resets,
            (unsigned long long)C.draws, (unsigned long long)C.tree_draws, (unsigned long long)C.refused,
            (unsigned long long)C.own_phase, (unsigned long long)C.cards_phase, C.scan_us / 1000.0, C.scan_max_us / 1000.0,
            FT.frames[0] ? FT.us[0] / 1000.0 / (double)FT.frames[0] : 0.0, (unsigned long long)FT.frames[0],
            FT.frames[1] ? FT.us[1] / 1000.0 / (double)FT.frames[1] : 0.0, (unsigned long long)FT.frames[1]);
    for (unsigned p = 0; p < 2u; p++) { FT.frames[p] = 0; FT.us[p] = 0; }   /* per report: the phases of these last frames */
}
