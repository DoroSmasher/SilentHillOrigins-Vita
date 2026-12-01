/* NRW WP3: skinned atomics (nrw.h: nrw_skin_bones, nrw_skin_render).
 *
 * The replaced subtree is T[8] of the skin pipeline: 08952790 (bit 29 of the
 * geometry's skin flags picks 089534A8, else the static 0896B728, not ours)
 * -> 089534A8(resource a0, atomic a1, type a2, flags a3), as the native build
 * runs it (089534A8's entry wrapper ngu_rw_mesh_header(a3), then the body,
 * model_geometry_native.c:74-152):
 *   0898A534  pending matrices (08D8D4A8: 4 world camera-relative, 2 view,
 *             1 projection, 8 texture matrix), then 08D8D4A8 = 0
 *   0897E100  pending render states (STATE word 0): native only when 0
 *   rw FLAGS (08CF8298) & 4 clear: the vertex-colour VFPU state (C000 = the
 *             world ambient 08D8D3F0, S032 = 255, S033 = 1/255)
 *   per mesh i (resource+0x20 + 32 i, i < u16 resource+0x1E): the bone
 *             matrices of its palette runs (skin+0x40/0x44) into slots 0..,
 *             the material (089675A4 + texture bind, WP1), the draw 08982E6C
 *   STATE+4 last raster, +8 0, +12/+16/+36/+304..+316 the sampler fields,
 *             then (FLAGS & 4 clear) 089676A0 (WP1's nrw_mesh_end).
 * Bones are computed here, not read from the palette buffer (*08CF808C): in
 * compare mode the native pass runs before the guest subtree, when that
 * buffer still holds the previous skinned atomic's palette. The math is
 * 08951530's gameplay branch exactly as skin_a4.inc does it (same products,
 * same order, NEON on the Vita), copied because skin_a4.inc is batch-only.
 * The palette's no-hierarchy branch gives identity matrices; its two frame
 * branches (LTM inverse through the guest) fall back.
 *
 * Payload: the mesh's vertices are the skin pack's output (08955BF0 wrote the
 * resEntry's vertex area once, at instance time; nothing rewrites it until a
 * reinstance). They are recorded as an immutable host copy (R5) whose
 * version comes from ngu_version_next, kept while the bytes' write
 * generation (psp_mem_range_generation) stays the same; a replaced copy goes
 * to ngu's grave (ngu_payload_retire). Indices stay guest (copied by ngu).
 *
 * Declared exits (R1), in the guest's order:
 *   08D8D4A8 = 0 (0898A534, always)
 *   psp_cpu vfpu_ctrl[0..2] = E4/E4/0 (vimm's prefix reset; only with
 *     FLAGS & 4 clear; the lanes v[0..3], v[98], v[99] are nrw_mesh_begin's)
 *   raster+8 = its own value (the alternate raster swap and restore of
 *     FLAGS & 2; the net bytes are unchanged, the write is the guest's)
 *   STATE+4..+19, +36, +304..+319 (the sampler/raster words)
 *   plus whatever WP1's nrw_mesh_begin/material_bind/mesh_end declare;
 *   nrw_mesh_end(u, NULL, ...) reads STATE+4 back from these exits.
 *   the GE words the device's guest still stores at the list cursor 08D8BA7C,
 *     and the cursor past them (integration, 2026-11-08): 0898A534's view and
 *     texture-matrix uploads go through 0898A99C, whose body prepare_ngu.py
 *     keeps (SHADOW_KEEP: VIEW/TMATRIX start + 12 data words each); the
 *     projection goes through 0898AABC (body dropped: no word), the world
 *     through 0898A3F4 (native only). 089676A0's two words are WP1's. The
 *     cursor is read later (sceGuGetMemory's vertex memory, vol303, flash293),
 *     so live mode must leave it where the guest does.
 * Not exits: the mesh header words 089534A8 no longer writes on the device
 * (SHO_FIX_MODEL_DEAD_GE) and 08967398's TFLUSH (skin_b.inc's skb_ host path,
 * SHO_FIX_SKB_DEAD_GE).
 *
 * Fallback (all decided before the first nrw_emit, R2): another render
 * callback than 08952790 or a static geometry, morph targets (> 1), delta
 * morph (089487AC data on geometry and atomic), MatFX data on a material
 * (environment map 0894E588, UV animation), pending render states, pending
 * matrices with the batch cursor 08CF82C0 set, a pending VFPU prefix, more
 * than 8 bone slots in a mesh, a palette index the palette did not build,
 * the palette's frame branches, through-mode / vertex-morph / unweighted
 * vtypes, a draw ngu_emit_check rejects (count 0, index format 3, ...), more
 * than NRW_SKIN_MESHES meshes, anything unreadable, WP1 declining
 * (nrw_material_read, nrw_mesh_begin) or disagreeing about whether a mesh
 * binds a texture, a payload copy that cannot be made. */
#ifdef __clang__
#pragma clang fp contract(off)   /* the palette's sums round as the A4 reference */
#endif
#include "nrw.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <stdlib.h>
#if defined(NRW_SKIN_VECTOR_TEST)
#include "tests/particle_vector_test.h"
#define NRW_SKIN_NEON 1
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#define NRW_SKIN_NEON 1
#endif

#define NRW_SKIN_RENDER_CB   0x08952790u   /* T[8] of the skin pipeline */
#define NRW_G_HIER_OFF       0x08CF8084u   /* atomic plugin offset: the bone hierarchy */
#define NRW_G_SKIN_OFF       0x08CF8088u   /* geometry plugin offset: the skin */
#define NRW_G_SKIN_FLAGS     0x08D8D450u   /* geometry plugin offset: skin flags, bit 29 matrix palette */
#define NRW_G_RW_FLAGS       0x08CF8298u
#define NRW_G_STATE          0x08D8B3F8u   /* the RW render-state block (word 0: pending states) */
#define NRW_G_ALT_OFF        0x08D8CBC0u   /* raster plugin offset of the alternate raster (+100) */
#define NRW_G_MTX_DIRTY      0x08D8D4A8u
#define NRW_G_MTX_PROJ       0x08D8D498u
#define NRW_G_MTX_VIEW       0x08D8D49Cu
#define NRW_G_MTX_WORLD      0x08D8D4A0u
#define NRW_G_MTX_TEX        0x08D8D4A4u
#define NRW_G_BATCH_CURSOR   0x08CF82C0u
#define NRW_G_ORIGIN         0x08D8B580u   /* the camera origin of the camera-relative world upload */
#define NRW_G_AMBIENT        0x08D8D3F0u
#define NRW_G_MATFX_OFF      0x08CF7FF8u   /* material plugin offset: MatFX data */
#define NRW_G_DMORPH_GEO     0x08CF7FD8u   /* geometry plugin offset: delta morph data (089487AC) */
#define NRW_G_DMORPH_ATOMIC  0x08CF7FE0u   /* atomic plugin offset: delta morph weights */
#define NRW_SKIN_MESHES 32u
#define NRW_SKIN_PAYS 128u

/* ---- guest reads (const spans only, R1) ----------------------------------- */
typedef struct { int bad; } nrw_rd;
static inline uint32_t nrw_r32(nrw_rd *k, uint32_t a){
    const uint8_t *p = psp_mem_read_ptr(a & 0x0FFFFFFFu, 4);
    uint32_t v = 0; if (p) memcpy(&v, p, 4); else k->bad = 1;
    return v;
}
static inline uint32_t nrw_r16(nrw_rd *k, uint32_t a){
    const uint8_t *p = psp_mem_read_ptr(a & 0x0FFFFFFFu, 2);
    uint16_t v = 0; if (p) memcpy(&v, p, 2); else k->bad = 1;
    return v;
}
static inline uint32_t nrw_r8(nrw_rd *k, uint32_t a){
    const uint8_t *p = psp_mem_read_ptr(a & 0x0FFFFFFFu, 1);
    if (!p) { k->bad = 1; return 0; }
    return *p;
}
static inline int nrw_rblk(void *dst, uint32_t a, uint32_t n){
    const uint8_t *p = a ? psp_mem_read_ptr(a & 0x0FFFFFFFu, n) : NULL;
    if (!p) return 0;
    memcpy(dst, p, n); return 1;
}

/* ---- 08951530's palette entry (skin_a4.inc a4_mul / a4_palette_bones) ----- */
/* d = (L x b) x m, column 3 of every operand taken as (0,0,0,1): rows 0..2 =
 * ((l0 x0 + l1 x1) + l2 x2), row 3 adds x3. Only rows 0..3, columns 0..2 of d
 * are used (the 4x3 upload). */
#ifdef NRW_SKIN_NEON
#ifdef NRW_SKIN_VECTOR_TEST
#define NRW_LANE_MUL(v, d, lane) vmulq_f32((v), vdupq_n_f32((d)[lane]))
#else
#define NRW_LANE_MUL(v, d, lane) vmulq_lane_f32((v), (d), (lane))
#endif
#define NRW_ROW(l, x0, x1, x2) \
    vmlaq_lane_f32(vmlaq_lane_f32(NRW_LANE_MUL((x0), vget_low_f32(l), 0), (x1), vget_low_f32(l), 1), (x2), vget_high_f32(l), 0)
static void nrw_skin_entry(float *d, const float *L, const float *b, const float *m){
    const float32x4_t l0 = vld1q_f32(L), l1 = vld1q_f32(L + 4), l2 = vld1q_f32(L + 8), l3 = vld1q_f32(L + 12);
    const float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8), b3 = vld1q_f32(b + 12);
    const float32x4_t m0 = vld1q_f32(m), m1 = vld1q_f32(m + 4), m2 = vld1q_f32(m + 8), m3 = vld1q_f32(m + 12);
    const float32x4_t f0 = NRW_ROW(l0, b0, b1, b2), f1 = NRW_ROW(l1, b0, b1, b2), f2 = NRW_ROW(l2, b0, b1, b2);
    const float32x4_t f3 = vaddq_f32(NRW_ROW(l3, b0, b1, b2), b3);
    vst1q_f32(d, NRW_ROW(f0, m0, m1, m2)); vst1q_f32(d + 4, NRW_ROW(f1, m0, m1, m2));
    vst1q_f32(d + 8, NRW_ROW(f2, m0, m1, m2)); vst1q_f32(d + 12, vaddq_f32(NRW_ROW(f3, m0, m1, m2), m3));
}
#else
static void nrw_skin_mul(float *d, const float *l, const float *r){
    for (unsigned i = 0; i < 4; i++)
        for (unsigned c = 0; c < 3; c++) {
            const float x = (l[4 * i] * r[c] + l[4 * i + 1] * r[4 + c]) + l[4 * i + 2] * r[8 + c];
            d[4 * i + c] = i == 3 ? x + r[12 + c] : x;
        }
    d[3] = d[7] = d[11] = 0.0f; d[15] = 1.0f;
}
static void nrw_skin_entry(float *d, const float *L, const float *b, const float *m){
    float first[16];
    nrw_skin_mul(first, L, b);
    nrw_skin_mul(d, first, m);
}
#endif

/* Pure. Mesh `batch`'s bone slots (089534A8: the runs of the skin map), each
 * the palette entry 08951530 builds for it. */
int nrw_skin_bones(const nrw_unit_info *info, unsigned batch, nrw_bones *out){
    if (out) memset(out, 0, sizeof *out);
    if (!info || !out || !info->atomic || !info->res_entry) return NRW_FALLBACK;
    nrw_rd k = { 0 };
    const uint32_t atomic = info->atomic, res = info->res_entry;
    const uint32_t geometry = nrw_r32(&k, atomic + 0x18u);
    const uint32_t skin = nrw_r32(&k, geometry + nrw_r32(&k, NRW_G_SKIN_OFF));
    const uint32_t hier = nrw_r32(&k, atomic + nrw_r32(&k, NRW_G_HIER_OFF));
    if (k.bad || !skin) return NRW_FALLBACK;
    const uint32_t map = nrw_r32(&k, skin + 0x40u), runs = nrw_r32(&k, skin + 0x44u);
    const uint32_t first = (nrw_r8(&k, map + 2u * batch) & 0x7Fu) * 2u, nrun = nrw_r8(&k, map + 2u * batch + 1u);
    uint8_t index[8]; unsigned n = 0;
    for (uint32_t j = 0; j < nrun; j++) {
        const uint32_t at = runs + first + 2u * j, base = nrw_r8(&k, at), len = nrw_r8(&k, at + 1u);
        for (uint32_t b = 0; b < len; b++) { if (n >= 8u) return NRW_FALLBACK; index[n++] = (uint8_t)(base + b); }
    }
    if (k.bad) return NRW_FALLBACK;
    if (!hier) {   /* identity entries, for the *(int *)skin the palette wrote */
        const int32_t built = (int32_t)nrw_r32(&k, skin);
        for (unsigned s = 0; s < n; s++) {
            if (k.bad || (int32_t)index[s] >= built) return NRW_FALLBACK;
            for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) out->m[s].r[r][c] = r == c ? 1.0f : 0.0f;
        }
    } else {
        const uint32_t flags = nrw_r32(&k, hier);
        const int32_t built = (int32_t)nrw_r32(&k, hier + 4u);
        const uint32_t bones = nrw_r32(&k, hier + 8u), bind = nrw_r32(&k, skin + 0xCu);
        if (k.bad || (flags & 2u) || !(flags & 0x4000u)) return NRW_FALLBACK;   /* the frame branches */
        const uint32_t local = nrw_r32(&k, res + 0x68u + nrw_r16(&k, res + 0x1Eu) * 0x20u);
        float L[16];
        if (k.bad || !nrw_rblk(L, local, 64)) return NRW_FALLBACK;
        for (unsigned s = 0; s < n; s++) {
            float b[16], m[16], d[16];
            if ((int32_t)index[s] >= built || !nrw_rblk(b, bind + 64u * index[s], 64) || !nrw_rblk(m, bones + 64u * index[s], 64))
                return NRW_FALLBACK;
            nrw_skin_entry(d, L, b, m);
            for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) out->m[s].r[r][c] = d[4 * r + c];
        }
    }
    out->count = n; out->mask = n ? (1u << n) - 1u : 0u;
    return NRW_DONE;
}

/* ---- payloads: immutable host copies of the packed vertices (R5) ---------- */
typedef struct { uint32_t vaddr, bytes, stamp; uint64_t gen, version; void *data; } nrw_skin_pay;
static nrw_skin_pay nrw_skin_pays[NRW_SKIN_PAYS];
static uint32_t nrw_skin_clock;
static const nrw_skin_pay *nrw_skin_payload(uint32_t vaddr, uint32_t bytes){
    vaddr &= 0x0FFFFFFFu;
    const uint8_t *src = psp_mem_read_ptr(vaddr, bytes);
    if (!src || !bytes) return NULL;
    const uint64_t gen = psp_mem_range_generation(vaddr, bytes);
    const unsigned h = (unsigned)((vaddr >> 4) * 2654435761u) % NRW_SKIN_PAYS;
    nrw_skin_pay *slot = NULL, *stale = NULL, *empty = NULL;
    for (unsigned i = 0; i < 8u; i++) {
        nrw_skin_pay *e = &nrw_skin_pays[(h + i) % NRW_SKIN_PAYS];
        if (!e->data) { if (!empty) empty = e; continue; }
        if (e->vaddr == vaddr && e->bytes == bytes) {
            if (e->gen == gen) { e->stamp = ++nrw_skin_clock; return e; }
            if (!stale) stale = e;   /* the same stream, rewritten: replaced by a new version */
            continue;
        }
        if (!slot || e->stamp < slot->stamp) slot = e;   /* the oldest of the window */
    }
    if (stale) slot = stale; else if (empty) slot = empty;
    void *p = malloc(bytes);
    if (!p) return NULL;
    memcpy(p, src, bytes);
    if (slot->data) ngu_payload_retire(slot->data);
    slot->vaddr = vaddr; slot->bytes = bytes; slot->gen = gen; slot->data = p;
    slot->version = ngu_version_next(); slot->stamp = ++nrw_skin_clock;
    return slot;
}

/* ---- the unit ----------------------------------------------------------------- */
enum { NRW_TEX_NONE, NRW_TEX_OFF, NRW_TEX_ON, NRW_TEX_ALT, NRW_TEX_ALT_NONE };
typedef struct {
    uint32_t mesh, material, texture, raster, prev8;
    int tex;                       /* NRW_TEX_*: what 089534A8 does with the texture */
    nrw_draw d;
    uint32_t vbytes;
} nrw_skin_mesh;
typedef struct {
    uint32_t res, atomic, geometry, flags, rw, count, sampler0, dirty;
    ngu_m43 world, view, tex; ngu_m44 proj;
    nrw_skin_mesh m[NRW_SKIN_MESHES];
    nrw_bones bones[NRW_SKIN_MESHES];
    nrw_material mat[NRW_SKIN_MESHES];
} nrw_skin_plan;
static nrw_skin_plan nrw_skin_P;   /* R8: one unit at a time */

/* Guest bytes as the unit's declared writes so far leave them (integration,
 * 2026-11-08): the walk declares the node's LTM push (the matrix stack slot,
 * the product at top+64, the dirty word) and WP2 the lights before T[8] runs,
 * so 0898A534's inputs must be read through them, not from guest memory (the
 * world top was the pre-push one: x.world wrong by the atomic's LTM). */
static int nrw_ov(const nrw_unit *u, uint32_t a, void *dst, uint32_t n){
    a &= 0x0FFFFFFFu;
    const uint8_t *p = a ? psp_mem_read_ptr(a, n) : NULL;
    if (!p) return 0;
    memcpy(dst, p, n);
    if (u) for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        const uint64_t lo = a > w->addr ? a : w->addr, hi = (uint64_t)a + n < (uint64_t)w->addr + w->bytes ? (uint64_t)a + n : (uint64_t)w->addr + w->bytes;
        for (uint64_t x = lo; x < hi; x++) ((uint8_t *)dst)[x - a] = u->exit.data[w->off + (x - w->addr)];
    }
    return 1;
}
static uint32_t nrw_ov32(const nrw_unit *u, nrw_rd *k, uint32_t a){ uint32_t v = 0; if (!nrw_ov(u, a, &v, 4)) k->bad = 1; return v; }
static int nrw_load43(const nrw_unit *u, ngu_m43 *m, uint32_t a){   /* ngu_load43: rows of a ScePspFMatrix4, column w dropped */
    uint8_t s[60];
    if (!a || !nrw_ov(u, a, s, sizeof s)) return 0;
    for (int r = 0; r < 4; r++) memcpy(m->r[r], s + 16 * r, sizeof m->r[r]);
    return 1;
}
static int nrw_vtype_ok(uint32_t vt){
    vt &= 0xFFFFFFu;
    if (vt & (1u << 23)) return 0;          /* through mode */
    if ((vt >> 18) & 7u) return 0;          /* vertex morphing */
    if (!((vt >> 9) & 3u)) return 0;        /* no weights: not a skinned format */
    if (!((vt >> 7) & 3u)) return 0;        /* no position */
    return 1;
}

/* Pure: everything that can make the unit fall back (R2). u: the unit whose
 * declared writes overlay the matrix stack reads (NULL: guest memory). */
static int nrw_skin_prepare(const nrw_unit *u, const nrw_unit_info *info, nrw_skin_plan *P){
    nrw_rd k = { 0 };
    memset(P, 0, offsetof(nrw_skin_plan, m));
    P->res = info->res_entry; P->atomic = info->atomic; P->flags = info->geometry_flags;
    if (!P->res || !P->atomic || info->table[8] != NRW_SKIN_RENDER_CB) return 0;
    P->geometry = nrw_r32(&k, P->atomic + 0x18u);
    if (k.bad || !P->geometry || (info->geometry && info->geometry != P->geometry)) return 0;
    if (!((nrw_r32(&k, P->geometry + nrw_r32(&k, NRW_G_SKIN_FLAGS)) >> 28) & 2u)) return 0;   /* 0896B728's */
    if ((int32_t)nrw_r32(&k, P->geometry + 0x18u) > 1) return 0;                                /* morph targets */
    if (nrw_r32(&k, P->geometry + nrw_r32(&k, NRW_G_DMORPH_GEO)) && nrw_r32(&k, P->atomic + nrw_r32(&k, NRW_G_DMORPH_ATOMIC))) return 0;
    P->rw = nrw_r32(&k, NRW_G_RW_FLAGS);
    if (nrw_r32(&k, NRW_G_STATE)) return 0;   /* 0897E100 would apply render states */
    P->dirty = nrw_ov32(u, &k, NRW_G_MTX_DIRTY);
    if (k.bad) return 0;
    if ((P->dirty & 7u) && nrw_r32(&k, NRW_G_BATCH_CURSOR)) return 0;
    if (P->dirty & 4u) {
        float o[3];
        if (!nrw_load43(u, &P->world, nrw_ov32(u, &k, NRW_G_MTX_WORLD)) || !nrw_rblk(o, NRW_G_ORIGIN, sizeof o)) return 0;
        for (int c = 0; c < 3; c++) P->world.r[3][c] -= o[c];
    }
    if ((P->dirty & 2u) && !nrw_load43(u, &P->view, nrw_ov32(u, &k, NRW_G_MTX_VIEW))) return 0;
    if ((P->dirty & 1u) && !nrw_ov(u, nrw_ov32(u, &k, NRW_G_MTX_PROJ), &P->proj, sizeof P->proj)) return 0;
    if ((P->dirty & 8u) && !nrw_load43(u, &P->tex, nrw_ov32(u, &k, NRW_G_MTX_TEX))) return 0;
    if (!(P->rw & 4u)) {
        if (psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] != 0xE4u || psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] != 0xE4u || psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] != 0u) return 0;
    }
    const uint32_t S = NRW_G_STATE;
    P->sampler0 = (nrw_r32(&k, S + 12u) & 7u) | (nrw_r32(&k, S + 16u) & 7u) << 3 | (nrw_r32(&k, S + 36u) & 7u) << 6 |
                  (nrw_r32(&k, S + 304u) & 7u) << 9 | (nrw_r32(&k, S + 308u) & 7u) << 12 | (nrw_r32(&k, S + 312u) & 7u) << 15 |
                  (nrw_r32(&k, S + 316u) & 1u) << 18;
    P->count = nrw_r16(&k, P->res + 0x1Eu);
    if (k.bad || P->count > NRW_SKIN_MESHES) return 0;
    const uint32_t matfx = nrw_r32(&k, NRW_G_MATFX_OFF), alt_off = nrw_r32(&k, NRW_G_ALT_OFF);
    if (k.bad) return 0;
    for (uint32_t i = 0; i < P->count; i++) {
        nrw_skin_mesh *M = &P->m[i];
        memset(M, 0, sizeof *M);
        M->mesh = P->res + 0x20u + 32u * i;
        if (nrw_skin_bones(info, i, &P->bones[i]) != NRW_DONE) return 0;
        nrw_draw *d = &M->d;
        const uint32_t prim = nrw_r32(&k, M->mesh + 12u), vtype = nrw_r32(&k, M->mesh + 16u), count = nrw_r32(&k, M->mesh + 20u);
        d->iaddr = nrw_r32(&k, M->mesh + 24u); d->vaddr = nrw_r32(&k, M->mesh + 28u);
        if (k.bad || prim > 7u || !count || count > 0xFFFFu || !nrw_vtype_ok(vtype)) return 0;
        d->prim = (uint8_t)prim; d->count = (uint16_t)count; d->vtype = vtype & 0xFFFFFFu;
        d->vsrc = d->isrc = NRW_SRC_GUEST; d->mesh = M->mesh;
        if (!ngu_emit_check(d, NULL, &M->vbytes, NULL)) return 0;
        M->material = (P->rw & 4u) ? 0u : nrw_r32(&k, M->mesh + 4u);
        if (k.bad) return 0;
        M->tex = NRW_TEX_NONE;
        if (!M->material) continue;
        if (nrw_r32(&k, M->material + matfx)) return 0;   /* MatFX: environment map, UV animation */
        if (nrw_material_read(M->material, P->flags, P->rw, &P->mat[i]) != NRW_DONE || (P->mat[i].flags & NRW_MAT_UNSUPPORTED)) return 0;
        M->texture = nrw_r32(&k, M->material);
        M->raster = M->texture ? nrw_r32(&k, M->texture) : 0u;
        if (!M->texture || !(P->flags & 0x84u) || !M->raster) M->tex = NRW_TEX_OFF;
        else if (P->rw & 2u) {
            M->tex = nrw_r32(&k, M->raster + alt_off + 100u) ? NRW_TEX_ALT : NRW_TEX_ALT_NONE;
            M->prev8 = nrw_r32(&k, M->raster + 8u);
        } else M->tex = NRW_TEX_ON;
        if (k.bad) return 0;
        const int binds = M->tex == NRW_TEX_ON || M->tex == NRW_TEX_ALT;
        if (binds != !!(P->mat[i].flags & NRW_MAT_TEXTURED)) return 0;   /* WP1 and 089534A8 must agree */
        if (binds && (M->tex == NRW_TEX_ALT) != !!(P->mat[i].flags & NRW_MAT_ALTERNATE)) return 0;
        d->material = M->material; d->raster = binds ? P->mat[i].raster : 0u;
    }
    return 1;
}

/* 0898A99C(type, m) for the view (1, cmd 0x3C) and texture (3, cmd 0x40)
 * matrices as its body stores them: the start word, then rows 0..3 columns
 * 0..2 as 24-bit floats, at the list cursor (as the unit's exits leave it),
 * and the cursor 13 words on. 0: not reproducible (before any emit). */
#define NRW_G_GE_CURSOR 0x08D8BA7Cu
static uint32_t nrw_skin_cursor(const nrw_unit *u){
    uint8_t b[4]; const uint8_t *g = psp_mem_read_ptr(NRW_G_GE_CURSOR, 4);
    if (g) memcpy(b, g, 4); else memset(b, 0, 4);
    for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        for (uint32_t k = 0; k < 4; k++) if (NRW_G_GE_CURSOR + k - w->addr < w->bytes) b[k] = u->exit.data[w->off + (NRW_G_GE_CURSOR + k - w->addr)];
    }
    uint32_t v; memcpy(&v, b, 4); return v;
}
static int nrw_skin_matrix_words(nrw_unit *u, uint32_t cmd, uint32_t matrix){
    static const uint8_t at[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };
    uint32_t m[15], w[13];
    if (!matrix || !nrw_ov(u, matrix, m, sizeof m)) return 0;
    w[0] = cmd << 24;
    for (unsigned k = 0; k < 12; k++) w[1 + k] = (cmd + 1u) << 24 | m[at[k]] >> 8;
    const uint32_t cur = nrw_skin_cursor(u), next = cur + sizeof w;
    if ((cur & 3u) || !psp_mem_read_ptr(cur & PSP_ADDR_MASK, sizeof w)) return 0;
    return nrw_exit_guest(u, cur & PSP_ADDR_MASK, w, sizeof w, NRW_C_EXACT) && nrw_exit_guest(u, NRW_G_GE_CURSOR, &next, 4, NRW_C_EXACT);
}
static int nrw_skin_late(nrw_unit *u){   /* a failure after state edits: before the first record the unit falls back */
    if (!u->emitted) return 0;
    u->failed++; return 1;
}
int nrw_skin_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls){
    nrw_skin_plan *P = &nrw_skin_P;
    if (!u || !info || u->emitted || !nrw_skin_prepare(u, info, P)) return NRW_FALLBACK;
    for (uint32_t i = 0; i < P->count; i++) {   /* payloads first: a copy that fails falls back */
        nrw_draw *d = &P->m[i].d;
        const nrw_skin_pay *pay = nrw_skin_payload(d->vaddr, P->m[i].vbytes);
        if (!pay) return NRW_FALLBACK;
        d->vsrc = NRW_SRC_HOST; d->vertices = pay->data; d->vertex_bytes = pay->bytes; d->vertex_version = pay->version;
        if (!ngu_emit_check(d, NULL, NULL, NULL)) return NRW_FALLBACK;
    }
    /* 089534A8's entry: ngu_rw_mesh_header (WP1) */
    if (nrw_mesh_begin(u, P->flags, ls) != NRW_DONE) return NRW_FALLBACK;
    /* 0898A534 */
    if (P->dirty & 4u) NRW_PUTN(u, NGU_BLK_XFORM, &u->s.x.world, &P->world, sizeof P->world);
    if (P->dirty & 2u) NRW_PUTN(u, NGU_BLK_VIEW, &u->s.v.view, &P->view, sizeof P->view);
    if (P->dirty & 1u) NRW_PUTN(u, NGU_BLK_VIEW, &u->s.v.proj, &P->proj, sizeof P->proj);
    if (P->dirty & 8u) NRW_PUTN(u, NGU_BLK_VIEW, &u->s.v.texmtx, &P->tex, sizeof P->tex);
    {   /* 0898A99C's words, in 0898A534's order (view, then the texture matrix); no record yet */
        nrw_rd k = { 0 };
        if ((P->dirty & 2u) && !nrw_skin_matrix_words(u, 0x3Cu, nrw_ov32(u, &k, NRW_G_MTX_VIEW))) return NRW_FALLBACK;
        if ((P->dirty & 8u) && !nrw_skin_matrix_words(u, 0x40u, nrw_ov32(u, &k, NRW_G_MTX_TEX))) return NRW_FALLBACK;
        if (k.bad) return NRW_FALLBACK;
    }
    const uint32_t zero = 0;
    nrw_exit_guest(u, NRW_G_MTX_DIRTY, &zero, 4, NRW_C_EXACT);
    /* the vertex-colour VFPU state: WP1's nrw_mesh_begin declares the lanes
     * (v[0..3] the world ambient after the lights, v[98] 255, v[99] 1/255);
     * vimm's prefix reset is this body's */
    if (!(P->rw & 4u)) {
        const uint32_t pfx[3] = { 0xE4u, 0xE4u, 0u };
        nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, vfpu_ctrl[0]), pfx, sizeof pfx, NRW_C_EXACT);
    }
    if (u->exit.overflow) return NRW_FALLBACK;
    uint32_t last_raster = 0, sampler = P->sampler0;
    for (uint32_t i = 0; i < P->count; i++) {
        nrw_skin_mesh *M = &P->m[i];
        const nrw_bones *B = &P->bones[i];
        for (uint32_t s = 0; s < B->count; s++) {   /* 089827B0 = ngu_bone_matrix */
            NRW_PUTN(u, NGU_BLK_XFORM, &u->s.x.bone[s], &B->m[s], sizeof B->m[s]);
            NRW_PUT(u, NGU_BLK_XFORM, u->s.x.vtype_bones, u->s.x.vtype_bones | 1u << s);
        }
        if (M->material) {
            if (nrw_material_bind(u, &P->mat[i], P->flags, ls) != NRW_DONE && !nrw_skin_late(u)) return NRW_FALLBACK;
            switch (M->tex) {
            case NRW_TEX_OFF: last_raster = 0; break;
            case NRW_TEX_ON: sampler = P->mat[i].sampler_bits; last_raster = M->raster; break;
            case NRW_TEX_ALT:
                sampler = P->mat[i].sampler_bits; last_raster = M->raster;
                nrw_exit_guest(u, M->raster + 8u, &M->prev8, 4, NRW_C_EXACT);   /* the swap's restore */
                break;
            case NRW_TEX_ALT_NONE: last_raster = M->raster; break;
            default: break;
            }
        }
        if (u->exit.overflow && !nrw_skin_late(u)) return NRW_FALLBACK;
        (void)nrw_emit(u, &M->d);   /* gated: as the guest's draw; failed: counted in u */
    }
    /* the STATE words after the loop */
    const uint32_t w0[4] = { last_raster, 0u, sampler & 7u, (sampler >> 3) & 7u };
    const uint32_t w9 = (sampler >> 6) & 7u;
    const uint32_t w76[4] = { (sampler >> 9) & 7u, (sampler >> 12) & 7u, (sampler >> 15) & 7u, (sampler >> 18) & 1u };
    nrw_exit_guest(u, NRW_G_STATE + 4u, w0, sizeof w0, NRW_C_EXACT);
    nrw_exit_guest(u, NRW_G_STATE + 36u, &w9, 4, NRW_C_EXACT);
    nrw_exit_guest(u, NRW_G_STATE + 304u, w76, sizeof w76, NRW_C_EXACT);
    if (u->exit.overflow && !nrw_skin_late(u)) return NRW_FALLBACK;
    /* 089676A0 (WP1, skipped there with FLAGS & 4): it reads STATE+4 from the
     * exits just declared; last = NULL, the STATE words are ours */
    if (nrw_mesh_end(u, NULL, P->flags, ls) != NRW_DONE && !nrw_skin_late(u)) return NRW_FALLBACK;
    if (u->exit.overflow && !nrw_skin_late(u)) return NRW_FALLBACK;
    return NRW_DONE;
}
