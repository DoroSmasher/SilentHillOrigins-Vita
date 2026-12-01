/* Core split, stage 1, P4 (2026-11-20): the objects (atomics) of the scene passes and the transparent list, as a CPU0
 * snapshot and a CPU1 draw. Interface: scene_objects.h, scene_packet.h.
 *
 * What the game did per atomic (objects.md 1; REA 0x88e0b3c.c, 0x88e0a94.c, 0x88e0c00.c, 0x88e0400.c, 0x88e0a20.c):
 * the walk 08965B9C calls the atomic's render callback +0x48, one of
 *   088E0B3C / 088E0A94  transparent (geometry + *089F54A8 and a material alpha != 255) -> 088E0400, else material
 *                        animation 088DFA74, cull 1 / 2 around 088E0A20 (= *089F5448(atomic), then block +0x1C = 1)
 *   088E0400             push on the list 089F5444 (block +0x20 = head, head = atomic)
 *   088E0C00             088DFA74, cull by block +0xC around renderer 089F5424[block +0x10 & 0xFFFF] (each ends in
 *                        088E0A20), then src 5 / dst 6
 *   0895A32C             the default pipeline: 0896E108 = instance (hot_entry_ready), T[6], T[7] lights, LTM push, T[8]
 *                        -> vrw_game.c meshes() -> vrw_mesh_draw
 *   089487AC             DMorph: the weights into the vertices (animation_a2.c), then the callback at its +8.
 * The list flush 088E1034 (hot_c_native.c:1391): zwrite 0, sort 088E0F1C (far first) when 089F5420 and its argument,
 * each entry 088E0D2C: kind 0 = cull, 088DFA74, renderer 089F5424[+0x10]; then the states back, src 5, dst 6, head 0.
 *
 * Here, CPU0 (so_walk_begin / so_snapshot_atomic / so_snapshot_transparent): the same classification, the game's own
 * writes (W1 drawn flag, the W11 push as 088E0400 makes it, W9 088DFA74, W8 DMorph weights, W7 instance / reinstance /
 * LRU and T[6] incl. the skin palette, the frame sync) and a copy of what the draw reads into the packet: LTM, model
 * sphere, palette, material values, MatFX, lights (copies of the light objects), list alpha / mode / sort key.
 * The static mesh data is copied once per RwResEntry into a resident set (host memory: vertices, indices, mesh matrix,
 * bone runs), rebuilt when RenderWare rewrites the entry (serial, reinstance flag, lock, morph targets; plus one set
 * compared with the game's data each frame). CPU1 (so_draw_pass): lights, then meshes() / the MatFX passes / the list's
 * renderers, rebuilt from the packet and the sets only, through the driver's ordinary entry points.
 *
 * Not taken (0 to the caller, the game's path runs, counted by reason in SPLIT OBJECTS): an unknown render callback or
 * pipeline (first node not 0896E108, T[6..8] outside the known ones), the CPU skin branch (08952FFC: the bosses, its
 * vertices are rewritten every frame), DMorph chained to anything but 0895A32C, walks with a pass callback (lamp passes),
 * a list holding an effect entry (kind 1-4: the effects agent's), a renderer function not in the known seven, the
 * packet full, and builds without the two CPU0 exports below. Every CPU0 write before a "not taken" is one the game's
 * path repeats harmlessly (088DFA74 sets values from the keys, DMorph applies only weight changes, the instance step
 * is idempotent: hot_a_native.c:454), and the drawn flag is never written before the decision.
 *
 * Exports this file needs from outside split/ (weak here: missing = every walk / list not taken, counted no_export):
 *   int      sho_hot_atomic_prepare(uint32_t atomic, int check_only, uint32_t out[5])   hot_a_native.c
 *   uint32_t sho_delta_morph_apply(uint32_t atomic)                                      animation_a2.c
 * (bodies in the P4 report). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include "scene_packet.h"
#include "scene_objects.h"
#include "sp_time.h"   /* vrw188n */
#include "../vrw/vrw_driver.h"
#include "../ptx_batch.h"

_Static_assert(sizeof(((sp_object *)0)->anim[0][0]) == sizeof(vrw_anim_at), "sp_object.anim is vrw_anim_at");

/* ---- the game's addresses (CPU0 only) ---- */
#define G_ENGINE        0x08CF8634u   /* +0 camera, +4 world */
#define G_PASS_MODE     0x08CF8298u   /* the walk's mode | 0x40000000, read by meshes() / lights / MatFX */
#define G_LIST_OFF      0x089F5440u   /* the game's block in an atomic (plugin 0xA06, 088E067C) */
#define G_LIST_HEAD     0x089F5444u
#define G_LIST_DEFAULT  0x089F5448u   /* 088E0A20's callback: 088E067C stores the first atomic's +0x48 (REA, game.pseudocode.c:158179) */
#define G_LIST_TABLE    0x089F5424u   /* 7 renderers */
#define G_LIST_SORT     0x089F5420u   /* byte */
#define G_GEOM_TRANS    0x089F54A8u   /* geometry + it: "may be transparent" (088E0890) */
#define G_SKIN_GEO      0x08CF8088u   /* skin data offset in a geometry */
#define G_SKIN_HIER     0x08CF8084u   /* hierarchy offset in an atomic */
#define G_PALETTE       0x08CF808Cu   /* the palette buffer 08951530 writes (64 bytes a bone) */
#define G_MATFX_MAT     0x08CF7FF8u
#define G_DMORPH_AT     0x08CF7FE0u
#define G_DMORPH_GEO    0x08CF7FD8u
#define G_GEO_PLUGIN    0x08D8D450u   /* bit 29 of geometry + it: the GE skin (08952724 / 08952790 / 08951FFC) */
#define G_LIGHT_PLUGIN  0x08D856B0u
#define G_UV_Z          0x08CF8030u
#define G_UV_W          0x08CF8034u
#define G_PLAYER        0x08D8BF54u
static int dg_player(uint32_t atomic);   /* vrw252/257: also the flashlight casters' rule (B37) */
#define F_PIPE          0x0895A32Cu
#define F_DMORPH        0x089487ACu
#define F_CULL_NONE     0x088E0B3Cu
#define F_CULL_BACK     0x088E0A94u
#define F_DEFER         0x088E0400u
#define F_RENDERER      0x088E0C00u
#define F_MATANIM       0x088DFA74u
#define F_NOP           0x088E0924u   /* round 2: REA 0x88e0924.c returns its argument: a render callback that draws nothing */
#define F_SHADOW_QUAD   0x0886CEE8u   /* round 2: REA 0x886cee8.c: the foot shadow's quad atomic (0886CB40, vrw_game_shadow.inc): P6 */
#define F_LIST_ENTRY    0x088E0D2Cu   /* one entry of the transparent list (hot_c_native.c fx_draw) */
#define F_PTX_OBJECT    0x088F3124u   /* a kind-1 entry's particles (ptx_native.c sho_ptx_render_object) */
#define T6_STATIC       0x0896C14Cu
#define T6_SKIN         0x08952724u
#define T7_LIGHTS       0x0896E3E0u
#define T8_STATIC       0x0896B728u
#define T8_SKIN         0x08952790u
#define T8_SKIN_GE      0x089534A8u
#define T8_MATFX        0x08951FFCu
#define T8_MATFX_STATIC 0x0894DF94u
#define T8_MATFX_SKIN   0x08952074u
/* block fields (bench/SHO_REC_FORMAT.md "List block") */
enum { B_ALPHA = 0, B_OLD = 4, B_KIND = 8, B_CULL = 0xC, B_RENDER = 0x10, B_DRAWN = 0x1C, B_NEXT = 0x20 };
/* render states (RenderWare numbers, vrw_state_set) */
enum { RS_ZWRITE = 8, RS_SRC = 10, RS_DST = 11, RS_VALPHA = 12, RS_FOG = 14, RS_FOGCOL = 15, RS_CULL = 0x14 };

int      sho_hot_atomic_prepare(uint32_t atomic, int check_only, uint32_t out[5]) __attribute__((weak));
uint32_t sho_delta_morph_apply(uint32_t atomic) __attribute__((weak));
int vrw_draw_target(uint32_t *w, uint32_t *h);   /* vrw/vrw_internal.h; vrw_game.c:376 asks it the same way */
uint32_t vrw_draw_ncmds(void); void vrw_draw_mark_veg(uint32_t from, unsigned v);   /* vrw224 (diagnostic): vrw/vrw_internal.h */
extern volatile int sho_bench_meshcut_off __attribute__((weak));
extern volatile int sho_bench_hide __attribute__((weak));
extern volatile int sho_bench_skinenv_off __attribute__((weak));
/* round 2: the particle sets of a kind-1 list entry. ptx_native.c (the integrator's edit, P4 round 2 report) hands each
 * set to sho_ptx_sink instead of vrw_game_ptx_draw while it is set, and says so by sho_ptx_sink_supported; the driver's
 * builder Im3D (vrw_im3d.c, round 2) draws them on CPU1 */
int (*sho_ptx_sink)(uint32_t raster, uint32_t mode, const sho_ptx_vertex *v, uint32_t quads);
extern const int sho_ptx_sink_supported __attribute__((weak));
extern uint32_t sho_ptx_on __attribute__((weak));
int vrw_im3d_split_ready(void) __attribute__((weak));
_Static_assert(sizeof(sho_ptx_vertex) == sizeof(((sp_frame *)0)->ptx_vtx[0]), "sp_frame.ptx_vtx is sho_ptx_vertex");

/* ---- guest memory, CPU0 only: unmapped reads as 0 (as hot_a_native.c hot_obj) ---- */
static inline const uint8_t *gspan(uint32_t a, uint32_t n){ return a && n ? (const uint8_t *)psp_mem_read_ptr(a & PSP_ADDR_MASK, n) : NULL; }
static inline uint32_t g32(uint32_t a){ const uint8_t *p = gspan(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static inline uint16_t g16(uint32_t a){ const uint8_t *p = gspan(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
static inline uint8_t g8(uint32_t a){ const uint8_t *p = gspan(a, 1); return p ? *p : 0u; }
static inline float gf(uint32_t a){ const uint32_t v = g32(a); float f; memcpy(&f, &v, 4); return f; }
static inline void gw32(uint32_t a, uint32_t v){ uint8_t *p = psp_mem_ptr(a & PSP_ADDR_MASK, 4); if (p) { memcpy(p, &v, 4); psp_mem_mark_write(a & PSP_ADDR_MASK, 4); } }
static inline void gw8(uint32_t a, uint8_t v){ uint8_t *p = psp_mem_ptr(a & PSP_ADDR_MASK, 1); if (p) { *p = v; psp_mem_mark_write(a & PSP_ADDR_MASK, 1); } }
static inline void gcopy(void *dst, uint32_t a, uint32_t n){ const uint8_t *p = gspan(a, n); if (p) memcpy(dst, p, n); else memset(dst, 0, n); }
/* a game function that stays the game's (088DFA74: its apply callbacks are game code), the sampler tag kept */
static uint32_t guest1(uint32_t fn, uint32_t a0){
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
    extern volatile uint32_t sho_prof_fn; const uint32_t owner = sho_prof_fn;
#endif
    const uint32_t a[1] = { a0 };
    const uint32_t r = psp_call_guest(fn, a, 1);
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
    sho_prof_fn = owner;
#endif
    return r;
}

/* ---- counters ---- */
enum { FB_UNKNOWN_CB, FB_WALK_CB, FB_NO_EXPORT, FB_DMORPH, FB_NO_BLOCK, FB_PIPELINE, FB_T6, FB_T7, FB_T8, FB_CPU_SKIN,
       FB_DEFAULT_CB, FB_RENDERER, FB_FULL, FB_SET, FB_SHADOW, FB_LIST_MARKS, FB_LIST_FULL, FB_LIST_LATE, FB_N };
static const char *const fb_name[FB_N] = { "unknown_cb", "walk_cb", "no_export", "dmorph", "no_block", "pipeline", "t6", "t7", "t8",
    "cpu_skin", "default_cb", "renderer", "full", "set", "shadow_quad", "list_marks", "list_full", "list_late" };
static struct {
    uint64_t fb[FB_N], walks, atomics, items, objects, reused, pushed, flags, nothing, off_target, lists, list_items, empty_lists;
    uint64_t sets_built, sets_rebuilt, sets_reused, sets_missed, sets_verified, sets_retired, sets_freed, light_cut, fx_cut;
    uint64_t nop, dmorph, cpu_skin, list_kind[6], list_cpu1, list_cpu0[6], list_none, list_runs, ptx_sets, ptx_quads, ptx_full;
    uint32_t live_sets, live_kb;
} SO;
static struct { uint64_t passes, items, meshes, lists, env, dual, uv; } SO1;   /* CPU1's, read by CPU0's report (diagnostic) */
static uint32_t so_unknown[8]; static unsigned so_nunknown;
static void fb(unsigned why){ SO.fb[why]++; }
static void note_unknown(uint32_t cb){
    for (unsigned i = 0; i < so_nunknown; i++) if (so_unknown[i] == cb) return;
    if (so_nunknown < 8u) { so_unknown[so_nunknown++] = cb; fprintf(stderr, "SPLIT OBJECTS UNKNOWN callback %08X (the game's path draws it)\n", (unsigned)cb); }
}

/* ---- resident mesh sets: one RwResEntry's meshes as host copies (CPU0 builds, CPU1 reads, never changed once
 * published; a replaced or unused set is freed two packets after the packet that last used it) ---- */
typedef struct {
    uint32_t key, ikey;                 /* the game's vertex / index addresses: the driver's cache keys, not read on CPU1 */
    uint32_t prim, vtype, count, nverts, stride, ibytes;
    const uint8_t *vertices, *indices;  /* host copies (indices NULL: none) */
    uint32_t mat;                       /* the game's material (read on CPU0 each frame) */
    uint8_t  skip, nbones, bad_bones, pad;
    uint8_t  bone[8];                   /* palette numbers of the mesh's bone runs (skinned), in weight order */
} so_smesh;
typedef struct so_set {
    struct so_set *next;                /* hash chain (CPU0) */
    uint32_t entry, geometry, total;    /* total: res +0x1E as read; n: the meshes kept (at most 1024, as meshes()) */
    uint16_t serial, n;
    uint8_t  skinned, skin_ok, has_mm, stale;   /* stale: CPU0 only (a verify found the game's data changed) */
    /* round 2: 08952FFC's branch (the bosses, vrw_game_skin.inc): the resource's vertices without the skin's part (plain,
     * the same for every mesh, as meshes() :387-389) and the skin's vertices (bind pose, bone numbers, weights), both static
     * between instancings; the layout read as vrw_game_skin_vertices reads it */
    uint8_t  cpu_req, cpu_skin, sk_pos, sk_nrm, sk_has_nrm, sk_idx, sk_wt, sk_has_wt, sk_influences, sk_pad[3];
    uint32_t sk_stride, sk_nverts, sk_bones, plain;
    const uint8_t *sk_vertices;
    uint32_t bone_span, bytes;
    uint64_t last_used;
    float    mm[16];
    so_smesh mesh[];
} so_set;
#define SET_BUCKETS 1024u
static so_set *set_hash[SET_BUCKETS];
static uint64_t so_serial;              /* packets this file has filled (frees wait two of them) */
typedef struct { so_set *s; uint64_t stamp; } so_retired;
static so_retired *retired; static unsigned nretired, capretired;
static unsigned set_bucket(uint32_t entry){ return ((entry >> 4) * 2654435761u) >> 22 & (SET_BUCKETS - 1u); }
static void set_retire(so_set *s){
    if (nretired == capretired) {
        const unsigned cap = capretired ? capretired * 2u : 64u;
        so_retired *r = realloc(retired, cap * sizeof *r);
        if (!r) return;   /* cannot track it: leak it rather than free it under CPU1 */
        retired = r; capretired = cap;
    }
    retired[nretired++] = (so_retired){ s, so_serial };
    SO.sets_retired++; SO.live_sets--; SO.live_kb -= s->bytes >> 10;
}
static void set_unlink(so_set *s){
    so_set **pp = &set_hash[set_bucket(s->entry)];
    while (*pp && *pp != s) pp = &(*pp)->next;
    if (*pp) *pp = s->next;
}
static void sets_free_done(void){
    unsigned w = 0;
    for (unsigned i = 0; i < nretired; i++) {
        if (so_serial >= retired[i].stamp + 2u) { free(retired[i].s); SO.sets_freed++; }   /* packet `stamp` is drawn: ring of 2 */
        else retired[w++] = retired[i];
    }
    nretired = w;
}
/* the copy of one entry. Field reads and skips as vrw_game.c meshes() :442-466 / :477-489; the mesh matrix :448-452 */
/* the indexed skin of 08952FFC's branch (vrw_game_skin.inc vrw_game_skin_vertices: the same reads and checks; 0 = none,
 * meshes() then draws the resource's own vertices) */
static int cpu_skin_of(uint32_t entry, uint32_t geometry, uint32_t total, so_set *k){
    const uint32_t skin = geometry ? g32(geometry + g32(G_SKIN_GEO)) : 0u, e = entry + 0x20u + 32u * total;
    const uint32_t nv = g32(geometry + 0x14u), flags = g32(geometry + 8u), src = g32(e + 0x34u), stride = g32(e + 0x38u), desc = g32(e + 0x40u);
    const uint32_t bones = skin ? g32(skin) : 0u, per = skin ? g32(skin + 0x10u) : 0u, plain = g32(e + 0x2Cu);
    const uint8_t *d = desc ? gspan(desc, 6u) : NULL, *t = gspan(0x08CF8340u + (g32(e + 0x3Cu) & 0xFu), 1u);
    if (!skin || !plain || !nv || nv > 0x10000u || !src || !stride || stride > 256u || !d || !t || !bones || bones > 256u || !g32(G_PALETTE)) return 0;
    if (flags & 0x10u) {
        k->sk_has_nrm = 1; k->sk_nrm = 0; k->sk_pos = 4; k->sk_wt = (uint8_t)(d[5] - d[4] + t[0]); k->sk_idx = (uint8_t)(k->sk_wt + 4u);
        if (per >= 2u && per <= 4u) { k->sk_has_wt = 1; k->sk_influences = (uint8_t)per; } else { k->sk_has_wt = 0; k->sk_influences = 1; }
    } else {
        k->sk_has_nrm = 0; k->sk_pos = 0; k->sk_wt = t[0]; k->sk_idx = (uint8_t)(k->sk_wt + 4u);
        if (per == 1u) { k->sk_has_wt = 0; k->sk_influences = 1; } else { k->sk_has_wt = 1; k->sk_influences = 4; }
    }
    if (k->sk_idx + 4u > stride || k->sk_pos + 12u > stride || !gspan(src, nv * stride)) return 0;
    k->sk_stride = stride; k->sk_nverts = nv; k->sk_bones = bones; k->plain = plain; k->sk_vertices = NULL;
    k->cpu_skin = 1;
    return (int)src;
}
static so_set *set_build(uint32_t entry, uint32_t geometry, int skinned, int cpu_req){
    const uint32_t total = g16(entry + 0x1Eu), n = total < 1024u ? total : 1024u;
    so_set kk; memset(&kk, 0, sizeof kk);
    const uint32_t sk_src = cpu_req ? (uint32_t)cpu_skin_of(entry, geometry, total, &kk) : 0u;
    size_t bytes = sizeof(so_set) + n * sizeof(so_smesh) + (sk_src ? (kk.sk_nverts * kk.sk_stride + 15u) & ~15u : 0u);
    for (uint32_t i = 0; i < n; i++) {   /* sizes first */
        const uint32_t m = entry + 0x20u + 32u * i, vtx = sk_src ? kk.plain : g32(m + 0x1Cu), idx = g32(m + 0x18u), vtype = g32(m + 0x10u), count = g32(m + 0x14u);
        if (!vtx || !count || count > 0x40000u) continue;
        const uint32_t ib = vrw_mesh_index_bytes(vtype), stride = vrw_mesh_vertex_stride(vtype);
        const uint8_t *ip = ib && idx ? gspan(idx, count * ib) : NULL;
        const uint32_t nv = vrw_mesh_vertex_count(vtype, ip, count);
        if (!stride || !nv || nv > 65536u) continue;
        bytes += (((ip ? count * ib : 0u) + 15u) & ~15u) + ((nv * stride + 15u) & ~15u);
    }
    so_set *s = calloc(1, bytes);
    if (!s) return NULL;
    s->entry = entry; s->geometry = geometry; s->total = total; s->n = (uint16_t)n; s->serial = g16(entry + 0x1Cu);
    s->skinned = (uint8_t)skinned; s->bytes = (uint32_t)bytes; s->cpu_req = (uint8_t)(cpu_req != 0);
    uint8_t *data = (uint8_t *)&s->mesh[n];
    if (sk_src) {
        s->cpu_skin = 1; s->sk_pos = kk.sk_pos; s->sk_nrm = kk.sk_nrm; s->sk_has_nrm = kk.sk_has_nrm; s->sk_idx = kk.sk_idx; s->sk_wt = kk.sk_wt;
        s->sk_has_wt = kk.sk_has_wt; s->sk_influences = kk.sk_influences; s->sk_stride = kk.sk_stride; s->sk_nverts = kk.sk_nverts;
        s->sk_bones = kk.sk_bones; s->plain = kk.plain;
        memcpy(data, gspan(sk_src, kk.sk_nverts * kk.sk_stride), kk.sk_nverts * kk.sk_stride);
        s->sk_vertices = data; data += (kk.sk_nverts * kk.sk_stride + 15u) & ~15u;
    }
    uint32_t skin = 0, pairs = 0, runs = 0;
    if (skinned) {
        skin = geometry ? g32(geometry + g32(G_SKIN_GEO)) : 0u;
        pairs = skin ? g32(skin + 0x40u) : 0u; runs = skin ? g32(skin + 0x44u) : 0u;
        s->skin_ok = skin && pairs && runs;
    } else {
        const uint32_t mm = g32(entry + 0x20u + 32u * total + 0x48u);   /* after the full mesh count, as meshes() */
        const uint8_t *mp = mm && !(g32(mm + 0x0Cu) & 0x20000u) ? gspan(mm, 64u) : NULL;
        if (mp) { memcpy(s->mm, mp, 64u); s->has_mm = 1; }
    }
    for (uint32_t i = 0; i < n; i++) {
        so_smesh *o = &s->mesh[i];
        const uint32_t m = entry + 0x20u + 32u * i, vtx = s->cpu_skin ? s->plain : g32(m + 0x1Cu), idx = g32(m + 0x18u);
        o->mat = g32(m + 4u); o->prim = g32(m + 0x0Cu); o->vtype = g32(m + 0x10u); o->count = g32(m + 0x14u);
        o->skip = 1;
        if (!vtx || !o->count || o->count > 0x40000u) continue;
        const uint32_t ib = vrw_mesh_index_bytes(o->vtype);
        const uint8_t *ip = ib && idx ? gspan(idx, o->count * ib) : NULL;
        o->nverts = vrw_mesh_vertex_count(o->vtype, ip, o->count); o->stride = vrw_mesh_vertex_stride(o->vtype);
        if (!o->stride || !o->nverts || o->nverts > 65536u) continue;
        const uint8_t *vp = gspan(vtx, o->nverts * o->stride);
        if (!vp || (ib && !ip)) continue;   /* the driver refused these (vrw_mesh.c mesh_draw bad_data): skipped, counted */
        o->skip = 0; o->key = vtx; o->ikey = idx;
        if (ip) { o->ibytes = o->count * ib; memcpy(data, ip, o->ibytes); o->indices = data; data += (o->ibytes + 15u) & ~15u; }
        memcpy(data, vp, o->nverts * o->stride); o->vertices = data; data += (o->nverts * o->stride + 15u) & ~15u;
        if (s->skin_ok) {   /* the mesh's bone runs (skin +0x40 pairs: first run, run count; +0x44 runs: first bone, count) */
            const uint8_t *pr = gspan(pairs + 2u * i, 2u);
            uint32_t nb = 0;
            if (!pr) o->bad_bones = 1;
            for (uint32_t r = 0; pr && r < pr[1]; r++) {
                const uint8_t *run = gspan(runs + 2u * ((pr[0] & 0x7Fu) + r), 2u);
                if (!run) { o->bad_bones = 1; break; }
                for (uint32_t k = 0; k < run[1]; k++, nb++) {
                    if (nb < 8u) o->bone[nb] = (uint8_t)(run[0] + k);
                    if (run[0] + k + 1u > s->bone_span) s->bone_span = run[0] + k + 1u;
                }
            }
            o->nbones = (uint8_t)(nb > 255u ? 255u : nb);
            if (!nb) o->bad_bones = 1;
        }
    }
    return s;
}
/* 1: the copy no longer is the game's data (CPU0's check of one set a frame; the driver does the same for its copies) */
static int set_differs(const so_set *s){
    for (uint32_t i = 0; i < s->n; i++) {
        const so_smesh *o = &s->mesh[i];
        if (o->skip) continue;
        const uint8_t *vp = gspan(o->key, o->nverts * o->stride), *ip = o->indices ? gspan(o->ikey, o->ibytes) : NULL;
        if (!vp || memcmp(vp, o->vertices, o->nverts * o->stride)) return 1;
        if (o->indices && (!ip || memcmp(ip, o->indices, o->ibytes))) return 1;
    }
    return 0;
}
static unsigned set_cursor;
static void sets_tend(void){   /* each frame: one verify, 16 buckets of eviction (unused 300 packets) */
    for (unsigned k = 0; k < 16u; k++, set_cursor = (set_cursor + 1u) & (SET_BUCKETS - 1u)) {
        for (so_set **pp = &set_hash[set_cursor]; *pp;) {
            so_set *s = *pp;
            if (s->last_used + 300u < so_serial) { *pp = s->next; set_retire(s); continue; }
            pp = &s->next;
        }
    }
    const so_set *v = set_hash[set_cursor];
    if (v && !v->stale) {
        SO.sets_verified++;
        if (set_differs(v)) { ((so_set *)v)->stale = 1; SO.sets_missed++; }
    }
}
/* the set of `entry` as it is now; dirty: RenderWare rewrote the entry this frame (seen before the instance step) */
static const so_set *set_get(uint32_t entry, uint32_t geometry, int skinned, int cpu_req, int dirty){
    so_set *s = set_hash[set_bucket(entry)];
    while (s && s->entry != entry) s = s->next;
    if (s && !dirty && !s->stale && s->geometry == geometry && s->skinned == skinned && s->cpu_req == (cpu_req != 0) && s->serial == g16(entry + 0x1Cu) && s->total == g16(entry + 0x1Eu)) {
        s->last_used = so_serial; SO.sets_reused++;
        return s;
    }
    so_set *b = set_build(entry, geometry, skinned, cpu_req);
    if (!b) return NULL;
    if (s) { set_unlink(s); set_retire(s); SO.sets_rebuilt++; } else SO.sets_built++;
    b->last_used = so_serial;
    b->next = set_hash[set_bucket(entry)]; set_hash[set_bucket(entry)] = b;
    SO.live_sets++; SO.live_kb += b->bytes >> 10;
    return b;
}

/* ---- per frame (CPU0) ---- */
#define OBJ_SLOTS 2048u
#define LIGHT_SLOTS 1024u
static struct { uint32_t atomic; uint16_t index; uint64_t stamp; } obj_map[OBJ_SLOTS];
static struct { uint32_t light; uint16_t index; uint64_t stamp; } light_map[LIGHT_SLOTS];
static sp_frame *cur_f; static uint32_t cur_frame, cur_passes;
static uint8_t so_table[7], so_default_ok; static uint32_t so_table_raw[8]; static int so_table_shown;
static int so_room_on;
void so_room(int on){ so_room_on = on != 0; }
static unsigned slot_of(uint32_t k, unsigned n){ return ((k >> 4) * 2654435761u) >> 16 & (n - 1u); }
static void report(void){
    fprintf(stderr, "SPLIT OBJECTS walks=%llu atomics=%llu items=%llu objects=%llu reused=%llu pushed=%llu flags=%llu nothing=%llu off_target=%llu "
            "lists=%llu list_items=%llu empty_lists=%llu sets built=%llu rebuilt=%llu reused=%llu verified=%llu missed=%llu retired=%llu freed=%llu live=%u live_kb=%u "
            "light_cut=%llu fx_cut=%llu cpu1 passes=%llu items=%llu meshes=%llu lists=%llu env=%llu dual=%llu uv=%llu\n",
            (unsigned long long)SO.walks, (unsigned long long)SO.atomics, (unsigned long long)SO.items, (unsigned long long)SO.objects,
            (unsigned long long)SO.reused, (unsigned long long)SO.pushed, (unsigned long long)SO.flags, (unsigned long long)SO.nothing,
            (unsigned long long)SO.off_target, (unsigned long long)SO.lists, (unsigned long long)SO.list_items, (unsigned long long)SO.empty_lists,
            (unsigned long long)SO.sets_built, (unsigned long long)SO.sets_rebuilt, (unsigned long long)SO.sets_reused, (unsigned long long)SO.sets_verified,
            (unsigned long long)SO.sets_missed, (unsigned long long)SO.sets_retired, (unsigned long long)SO.sets_freed, SO.live_sets, SO.live_kb,
            (unsigned long long)SO.light_cut, (unsigned long long)SO.fx_cut, (unsigned long long)SO1.passes, (unsigned long long)SO1.items, (unsigned long long)SO1.meshes,
            (unsigned long long)SO1.lists, (unsigned long long)SO1.env, (unsigned long long)SO1.dual, (unsigned long long)SO1.uv);
    fprintf(stderr, "SPLIT OBJECTS LIST kinds=%llu/%llu/%llu/%llu/%llu/%llu cpu1=%llu runs=%llu none=%llu cpu0=%llu/%llu/%llu/%llu/%llu/%llu "
            "ptx sets=%llu quads=%llu full=%llu nop_cb=%llu dmorph=%llu cpu_skin=%llu\n",
            (unsigned long long)SO.list_kind[0], (unsigned long long)SO.list_kind[1], (unsigned long long)SO.list_kind[2], (unsigned long long)SO.list_kind[3],
            (unsigned long long)SO.list_kind[4], (unsigned long long)SO.list_kind[5], (unsigned long long)SO.list_cpu1, (unsigned long long)SO.list_runs,
            (unsigned long long)SO.list_none, (unsigned long long)SO.list_cpu0[0], (unsigned long long)SO.list_cpu0[1], (unsigned long long)SO.list_cpu0[2],
            (unsigned long long)SO.list_cpu0[3], (unsigned long long)SO.list_cpu0[4], (unsigned long long)SO.list_cpu0[5], (unsigned long long)SO.ptx_sets,
            (unsigned long long)SO.ptx_quads, (unsigned long long)SO.ptx_full, (unsigned long long)SO.nop, (unsigned long long)SO.dmorph, (unsigned long long)SO.cpu_skin);
    fprintf(stderr, "SPLIT OBJECTS FALLBACK");
    for (unsigned i = 0; i < FB_N; i++) fprintf(stderr, " %s=%llu", fb_name[i], (unsigned long long)SO.fb[i]);
    fprintf(stderr, "\n");
    const uint32_t live = SO.live_sets, kb = SO.live_kb;
    memset(&SO, 0, sizeof SO); SO.live_sets = live; SO.live_kb = kb;
}
/* the renderer table read from the game each time (its order is not assumed: each function is known by what it does) */
static uint8_t renderer_of(uint32_t fn){
    switch (fn) {
    case 0x088E1448u: case 0x088E14A4u: return SO_R_ALPHA;
    case 0x088E1500u: return SO_R_ADD_STATES;
    case 0x088E155Cu: return SO_R_REVSUB;
    case 0x088E15D0u: return SO_R_BACK_SRC2;
    case 0x088E1640u: return SO_R_ADD_OBJ;
    case 0x088E16A8u: return SO_R_FADE;
    default: return SO_R_NONE;
    }
}
static void tables_read(void){
    uint32_t raw[8];
    for (unsigned k = 0; k < 7u; k++) raw[k] = g32(G_LIST_TABLE + 4u * k);
    raw[7] = g32(G_LIST_DEFAULT);
    if (so_table_shown && !memcmp(raw, so_table_raw, sizeof raw)) return;
    memcpy(so_table_raw, raw, sizeof raw);
    for (unsigned k = 0; k < 7u; k++) so_table[k] = renderer_of(raw[k]);
    so_default_ok = raw[7] == F_PIPE;
    so_table_shown = 1;
    fprintf(stderr, "SPLIT OBJECTS TABLE 089F5424 = %08X %08X %08X %08X %08X %08X %08X, *089F5448 = %08X (%s)\n",
            (unsigned)raw[0], (unsigned)raw[1], (unsigned)raw[2], (unsigned)raw[3], (unsigned)raw[4], (unsigned)raw[5], (unsigned)raw[6],
            (unsigned)raw[7], so_default_ok ? "0895A32C as expected" : "NOT 0895A32C: list and cull classes go the old way");
}
static void frame_check(sp_frame *f){
    if (f == cur_f && f->frame == cur_frame && f->npasses >= cur_passes) { cur_passes = f->npasses; return; }
    cur_f = f; cur_frame = f->frame; cur_passes = f->npasses;
    so_serial++;
    f->so_stamp = (uint32_t)so_serial; f->nobjects = f->nmeshes = f->nfx = f->nlights = f->nlight_refs = 0; f->nptx = f->nptx_quads = 0;
    sets_free_done();
    sets_tend();
    if (so_serial % 600u == 0u) report();
}
static int obj_find(uint32_t atomic){
    for (unsigned s = slot_of(atomic, OBJ_SLOTS), n = 0; n < OBJ_SLOTS; n++, s = (s + 1u) & (OBJ_SLOTS - 1u)) {
        if (obj_map[s].stamp != so_serial) return -1;
        if (obj_map[s].atomic == atomic) return obj_map[s].index;
    }
    return -1;
}
static void obj_note(uint32_t atomic, unsigned index){
    for (unsigned s = slot_of(atomic, OBJ_SLOTS), n = 0; n < OBJ_SLOTS; n++, s = (s + 1u) & (OBJ_SLOTS - 1u))
        if (obj_map[s].stamp != so_serial) { obj_map[s].atomic = atomic; obj_map[s].index = (uint16_t)index; obj_map[s].stamp = so_serial; return; }
}

/* ---- lights (CPU0 copies; vrw_game.c:561-638 reads the same fields) ---- */
static int light_copy(sp_frame *f, uint32_t l){
    if (f->nlights >= SP_LIGHTS) return -1;
    sp_light *o = &f->light[f->nlights];
    memset(o, 0, sizeof *o);
    o->addr = l; o->type = g8(l + 1u); o->flags = g8(l + 2u);
    const uint32_t frame = g32(l + 4u);
    if (frame) { o->has_frame = 1; for (unsigned i = 0; i < 3u; i++) { o->pos[i] = gf(frame + 0x80u + 4u * i); o->at[i] = gf(frame + 0x70u + 4u * i); } }
    for (unsigned i = 0; i < 3u; i++) o->colour[i] = gf(l + 0x18u + 4u * i);
    o->radius = gf(l + 0x14u); o->cone = gf(l + 0x28u);
    const uint32_t plugin = l + g32(G_LIGHT_PLUGIN);
    for (unsigned i = 0; i < 4u; i++) o->plugin[i] = gf(plugin + 4u * i);
    return (int)f->nlights++;
}
/* a sector light, once a frame */
static int light_once(sp_frame *f, uint32_t l){
    unsigned s = slot_of(l, LIGHT_SLOTS);
    for (unsigned n = 0; n < LIGHT_SLOTS; n++, s = (s + 1u) & (LIGHT_SLOTS - 1u)) {
        if (light_map[s].stamp != so_serial) break;
        if (light_map[s].light == l) return light_map[s].index;
    }
    const int k = light_copy(f, l);
    if (k >= 0 && light_map[s].stamp != so_serial) { light_map[s].light = l; light_map[s].index = (uint16_t)k; light_map[s].stamp = so_serial; }
    return k;
}
/* the world's directional and ambient lights now (08846984 may change lamps between passes: copied per walk) */
static int world_lights(sp_frame *f, uint32_t world, uint16_t *first, uint16_t *n){
    *first = (uint16_t)f->nlights; *n = 0;
    if (!world) return 1;
    const uint32_t head = world + 0x3Cu;
    uint32_t k = g32(head);
    for (unsigned guard = 0; k && k != head && guard < 256u; guard++, k = g32(k)) {
        const uint32_t l = k - 0x34u, type = g8(l + 1u);
        if (type != 1u && type != 2u) continue;   /* world_lights() uses only these two */
        if (light_copy(f, l) < 0) return 0;
        (*n)++;
    }
    return 1;
}

/* ---- the CPU0 walk state (a stack: a callback the game's path runs may open a nested walk) ---- */
typedef struct { sp_pass *p; uint32_t mode; uint16_t wfirst, wn; uint8_t has_world, room, on; } so_walk;
static so_walk WS[4]; static unsigned nws;
static so_walk *walk_top(sp_pass *p){ return nws && WS[nws - 1u].on && WS[nws - 1u].p == p ? &WS[nws - 1u] : NULL; }

/* the pipeline as 0895A32C / 0896E108 would run it: -1 ok (path, out filled), else the reason it is not taken */
static int classify(uint32_t atomic, uint32_t out[5], uint32_t *path, int *cpu){
    *cpu = 0;
    if (!sho_hot_atomic_prepare) return FB_NO_EXPORT;
    if (sho_hot_atomic_prepare(atomic, 1, out) < 0) return FB_PIPELINE;
    const uint32_t t6 = out[1], t7 = out[2], t8 = out[3], geometry = g32(atomic + 0x18u);
    if (t6 && t6 != T6_STATIC && t6 != T6_SKIN) return FB_T6;
    if (t7 && t7 != T7_LIGHTS) return FB_T7;
    const int ge_skin = (g32(geometry + g32(G_GEO_PLUGIN)) >> 28 & 2u) != 0;   /* REA 0x8952724.c / 0x8952790.c / 0x8951ffc.c */
    if (t6 == T6_SKIN && !ge_skin) {   /* 08952FFC's branch: 08952790 / 08951FFC then take the static callbacks with its skin */
        if (t8 != T8_SKIN && t8 != T8_MATFX) return FB_CPU_SKIN;   /* a GE-skin callback with the CPU skin: not seen, the old way */
        *cpu = 1;
    }
    switch (t8) {
    case T8_STATIC: *path = SO_PATH_STATIC; break;
    case T8_SKIN: *path = ge_skin ? SO_PATH_SKIN : SO_PATH_STATIC; break;
    case T8_SKIN_GE: *path = SO_PATH_SKIN; break;
    case T8_MATFX: *path = ge_skin ? SO_PATH_MATFX_SKIN : SO_PATH_MATFX; break;
    case T8_MATFX_STATIC: *path = SO_PATH_MATFX; break;
    case T8_MATFX_SKIN: *path = SO_PATH_MATFX_SKIN; break;
    default: return FB_T8;
    }
    if ((*path == SO_PATH_SKIN || *path == SO_PATH_MATFX_SKIN) && t6 != T6_SKIN) return FB_T6;   /* no palette built this draw */
    return -1;
}
/* room the copy may need, before anything is written (header +4: the mesh count, as hot_a_native.c hot_header) */
static int room_for(const sp_frame *f, uint32_t atomic, int new_object){
    if (f->natomics >= SP_ATOMICS) return 0;
    if (!new_object) return 1;
    const uint32_t geometry = g32(atomic + 0x18u), header = geometry ? g32(geometry + 0x54u) : 0u;
    const uint32_t n = header ? g16(header + 4u) : 0u;
    return f->nobjects < SP_OBJECTS && f->nmeshes + n <= SP_MESHES && f->nfx + n <= SP_FX && f->nbones + 256u <= SP_BONES
        && f->nlights + 64u <= SP_LIGHTS && f->nlight_refs + 64u <= SP_LIGHT_REFS;
}
static void anim_at(sp_object *o, unsigned layer, unsigned k, uint32_t ip){   /* vrw_game.c anim_of */
    const uint32_t an = ip ? g32(ip) : 0u;
    if (an) { o->anim[layer][k].frames = g32(an + 4u); o->anim[layer][k].duration = gf(an + 0x0Cu); o->anim[layer][k].time = gf(ip + 4u); }
}
/* MatFX of one material (vrw_game.c matfx_count, vrw_game_matfx.inc mx_* read the same) */
static void uv_copy(uint32_t m, uint8_t *on, float uv[6]){
    *on = 0;
    if (!m || (g32(m + 0x0Cu) & 0x20000u)) return;
    uv[0] = gf(m); uv[1] = gf(m + 0x10u); uv[2] = gf(m + 0x30u); uv[3] = gf(m + 4u); uv[4] = gf(m + 0x14u); uv[5] = gf(m + 0x34u);
    *on = 1;
}
static uint16_t fx_copy(sp_frame *f, uint32_t mat){
    const uint32_t d = mat ? g32(mat + g32(G_MATFX_MAT)) : 0u;
    if (!d) return 0;
    if (f->nfx >= SP_FX) { SO.fx_cut++; return 0; }   /* drawn without its effect (counted) */
    sp_fx *x = &f->fx[f->nfx];
    memset(x, 0, sizeof *x);
    const uint32_t kind = g32(d + 0x60u);
    x->type = (uint8_t)(kind <= 6u ? kind : 0u);   /* matfx_mesh switches on the word: anything else is its default */
    x->uv_z = gf(G_UV_Z); x->uv_w = gf(G_UV_W);
    if (x->type == 2u || x->type == 3u) {
        const uint32_t e = d + (x->type == 2u ? 0u : 0x30u), tex = g32(e + 4u), frame = g32(e);
        x->env_tex = tex != 0; x->env_raster = tex ? g32(tex) : 0u; x->env_filter = tex ? g32(tex + 0x50u) & 0xFFFFu : 0u;
        x->env_coef = gf(e + 8u); x->env_diffuse = gf(e + 0x10u);
        if (frame) { x->env_has_frame = 1; for (unsigned k = 0; k < 16u; k++) x->env_frame[k] = gf(frame + 0x50u + 4u * k); }
    } else if (x->type == 4u || x->type == 6u) {
        const uint32_t dual = x->type == 4u ? d : d + 0x30u, tex = g32(dual);
        x->dual_tex = tex != 0; x->dual_raster = tex ? g32(tex) : 0u; x->dual_src = g32(dual + 4u); x->dual_dst = g32(dual + 8u);
        if (x->type == 6u) { uv_copy(g32(d), &x->uv_base_on, x->uv_base); uv_copy(g32(d + 4u), &x->uv_dual_on, x->uv_dual); }
    } else if (x->type == 5u) uv_copy(g32(d), &x->uv_base_on, x->uv_base);
    return (uint16_t)(++f->nfx);
}
/* the copy of one atomic after the instance step (out: sho_hot_atomic_prepare's). -1: not copied (the caller falls
 * back), -2: meshes() would draw nothing (no frame) */
/* RpSkin's palette (vrw_game_skin.inc nsk_build, the formula it documents): bone k = inverse bind (skin +0xC) x the
 * hierarchy's matrix (+8) x inverse(the atomic's LTM); hierarchy flag 0x4000: the first two only; no hierarchy: identity.
 * Affine RwMatrix rows, row vectors. 0 = not this way (flag 2, bad data): the game's builder made *08CF808C then. */
static void aff_mul(float *restrict c, const float *restrict a, const float *restrict b){
    for (unsigned r = 0; r < 4u; r++) {
        const float x = a[4u * r], y = a[4u * r + 1u], z = a[4u * r + 2u], w = r == 3u ? 1.0f : 0.0f;
        for (unsigned k = 0; k < 3u; k++) c[4u * r + k] = x * b[k] + y * b[4u + k] + z * b[8u + k] + w * b[12u + k];
        c[4u * r + 3u] = w;
    }
}
static int aff_inv(float *restrict o, const float *restrict m){
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float A = e * i - f * h, B = f * g - d * i, C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(det > 1e-12f || det < -1e-12f)) return 0;
    const float s = 1.0f / det;
    o[0] = A * s; o[1] = (c * h - b * i) * s; o[2] = (b * f - c * e) * s; o[3] = 0.0f;
    o[4] = B * s; o[5] = (a * i - c * g) * s; o[6] = (c * d - a * f) * s; o[7] = 0.0f;
    o[8] = C * s; o[9] = (b * g - a * h) * s; o[10] = (a * e - b * d) * s; o[11] = 0.0f;
    for (unsigned k = 0; k < 3u; k++) o[12u + k] = -(m[12] * o[k] + m[13] * o[4u + k] + m[14] * o[8u + k]);
    o[15] = 1.0f;
    return 1;
}
static int cpu_palette(uint32_t atomic, uint32_t skin, uint32_t bones, float (*pal)[16], const float *ltm){
    for (uint32_t k = 0; k < bones; k++) { memset(pal[k], 0, 64u); pal[k][0] = pal[k][5] = pal[k][10] = pal[k][15] = 1.0f; }
    const uint32_t h = g32(atomic + g32(G_SKIN_HIER));
    if (!h) return 1;
    const uint32_t flags = g32(h), n = g32(h + 4u), mats = g32(h + 8u);
    if ((flags & 2u) || !n || n > bones || !mats) return 0;
    const uint8_t *ib = gspan(g32(skin + 0xCu), 64u * n), *hm = gspan(mats, 64u * n);
    if (!ib || !hm) return 0;
    float inv[16], a[16], b[16], t[16];
    if (!(flags & 0x4000u) && !aff_inv(inv, ltm)) return 0;
    for (uint32_t k = 0; k < n; k++) {
        memcpy(a, ib + 64u * k, 64u); memcpy(b, hm + 64u * k, 64u);
        if (flags & 0x4000u) aff_mul(pal[k], a, b);
        else { aff_mul(t, a, b); aff_mul(pal[k], t, inv); }
    }
    return 1;
}
static int obj_record(sp_frame *f, uint32_t atomic, const uint32_t out[5], uint32_t path, int cpu, int dirty){
    const uint32_t entry = out[0], geometry = g32(atomic + 0x18u), frame = g32(atomic + 4u);
    if (!frame) return -2;   /* vrw_game.c:383 */
    const int skinned = path == SO_PATH_SKIN || path == SO_PATH_MATFX_SKIN;
    const so_set *s = set_get(entry, geometry, skinned, cpu, dirty);
    if (!s) return -1;
    if (f->nmeshes + s->n > SP_MESHES || f->nobjects >= SP_OBJECTS) return -1;
    const unsigned index = f->nobjects;
    sp_object *o = &f->object[index];
    memset(o, 0, sizeof *o);
    o->atomic = atomic; o->entry = entry; o->geometry = geometry; o->set = s; o->path = path;
    o->gflags = g32(geometry + 8u);
    gcopy(o->ltm, frame + 0x50u, 64u);
    gcopy(o->local, atomic + 0x1Cu, 16u);
    o->light_mask = g8(atomic + 0x62u); o->receiver = (g8(atomic + 0x63u) & 8u) != 0;   /* vrw_game.c:508 */
    { const uint32_t pl_ = g32(G_PLAYER), weapon_ = pl_ ? g32(pl_ + 0x1608u) : 0u;   /* vrw257 (B37): his skeleton, his weapon (vrw_game.c) */
      o->nocaster = (uint8_t)(dg_player(atomic) || (weapon_ && g32(atomic + 0x3Cu) == weapon_)); }
    o->has_t7 = out[2] != 0;
    if (s->cpu_skin) {   /* round 2: the bosses' palette, as vrw_game_skin_vertices made it in T[6] just now */
        const uint32_t skin = g32(geometry + g32(G_SKIN_GEO)), bones = s->sk_bones;
        if (f->nbones + bones > SP_BONES) return -1;
        if (!cpu_palette(atomic, skin, bones, &f->bones[f->nbones], o->ltm)) gcopy(f->bones[f->nbones], g32(G_PALETTE), 64u * bones);
        o->bone_first = f->nbones; o->nbones = bones; f->nbones += bones;
        o->cpu_skin = 1; SO.cpu_skin++;
    }
    if (skinned) {   /* the palette 08951530 just built (T[6]), the whole of it the runs reach */
        const uint32_t skin = geometry ? g32(geometry + g32(G_SKIN_GEO)) : 0u, palette = g32(G_PALETTE), nb = skin ? g32(skin) : 0u;
        uint32_t copy = nb > s->bone_span ? nb : s->bone_span;
        if (copy > 256u) copy = 256u;
        o->skin_ok = s->skin_ok && palette && copy;
        if (o->skin_ok) {
            if (f->nbones + copy > SP_BONES) return -1;
            const uint8_t *p = gspan(palette, 64u * copy);
            if (!p) o->skin_ok = 0;
            else { memcpy(f->bones[f->nbones], p, 64u * copy); o->bone_first = f->nbones; o->nbones = copy; f->nbones += copy; }
        }
        o->palette_n = nb && nb <= 64u ? nb : 0u;   /* vrw_game.c:495-496 */
        /* vrw106 / vrw108 (vrw_game.c:397-430): the skeleton's animations for our own models */
        const uint32_t h = g32(atomic + g32(G_SKIN_HIER));
        anim_at(o, 0, 0, h ? g32(h + 0x20u) : 0u);
        const uint32_t pl = h ? g32(G_PLAYER) : 0u;
        if (pl && g32(pl + 0xE0u) == h) {
            const float r0 = gf(pl + 0x184u), n0 = gf(pl + 0x180u);
            if (r0 > 0.0f && n0 > 0.0f && g32(pl + 0x174u) != 0xFFFFFFFFu) {
                const uint32_t a = g32(pl + 0x150u), b = g32(pl + 0x154u);
                anim_at(o, 0, 1, a ? g32(a + 0x28u) : 0u); anim_at(o, 0, 2, b ? g32(b + 0x28u) : 0u);
                o->anim_blend[0] = r0 / n0;
            }
            const uint32_t h2 = g32(pl + 0xE4u);
            if (h2 && g8(pl + 0x255u)) {
                o->anim_upper = 1;
                anim_at(o, 1, 0, g32(h2 + 0x20u));
                const float r1 = gf(pl + 0x18Cu), n1 = gf(pl + 0x188u);
                if (r1 > 0.0f && n1 > 0.0f && g32(pl + 0x17Cu) != 0xFFFFFFFFu) {
                    anim_at(o, 1, 1, g32(pl + 0x160u)); anim_at(o, 1, 2, g32(pl + 0x164u));
                    o->anim_blend[1] = r1 / n1;
                }
            }
        }
        /* vrw109 (vrw_game.c:501-503): the face's morph weights */
        const uint32_t dm_a = g32(G_DMORPH_AT), dm_g = g32(G_DMORPH_GEO);
        const uint32_t dm_w = dm_a ? g32(atomic + dm_a) : 0u, dm_d = geometry && dm_g ? g32(geometry + dm_g) : 0u, dm_n = dm_d ? g32(dm_d) : 0u;
        const uint8_t *wp = dm_w && dm_n && dm_n <= 8u ? gspan(dm_w, 4u * dm_n) : NULL;
        if (wp) { memcpy(o->morph, wp, 4u * dm_n); o->morph_n = (uint8_t)dm_n; }
    }
    /* the sector lights the atomic is tied to (atomic +100 ties: +8 sector; sector +0x40: +8 light), mask-filtered,
     * each once (vrw_game.c:610-627); the range test needs the world sphere: CPU1 */
    o->light_first = f->nlight_refs;
    if (o->has_t7 && (o->gflags & 0x20u)) {
        const uint32_t ties = atomic + 100u, mask = o->light_mask;
        uint32_t t = g32(ties);
        for (unsigned g1 = 0; t && t != ties && g1 < 64u; g1++, t = g32(t)) {
            const uint32_t sector = g32(t + 8u), sl = sector + 0x40u;
            if (!sector) continue;
            uint32_t k = g32(sl);
            for (unsigned g2 = 0; k && k != sl && g2 < 256u; g2++, k = g32(k)) {
                const uint32_t l = g32(k + 8u);
                if (!l || !(g8(l + 2u) & mask)) continue;
                const int li = light_once(f, l);
                if (li < 0 || o->nlights >= 64u) { SO.light_cut++; continue; }
                int dup = 0;
                for (uint32_t q = 0; q < o->nlights && !dup; q++) dup = f->light_ref[o->light_first + q] == (uint16_t)li;
                if (!dup) f->light_ref[o->light_first + o->nlights++] = (uint16_t)li;
            }
        }
        f->nlight_refs += o->nlights;
    }
    /* per mesh: the material's values now (088DFA74 ran before: colour, uv matrices) */
    o->mesh_first = f->nmeshes; o->nmeshes = s->n;
    const int matfx = path == SO_PATH_MATFX || path == SO_PATH_MATFX_SKIN;
    for (uint32_t i = 0; i < s->n; i++) {
        sp_mesh *m = &f->mesh[f->nmeshes + i];
        memset(m, 0, sizeof *m);
        const uint32_t mat = s->mesh[i].mat;
        if (!mat || s->mesh[i].skip) continue;
        m->has_mat = 1;
        m->ka = gf(mat + 0x0Cu); m->kd = gf(mat + 0x14u);
        const uint32_t tex = g32(mat);
        m->raster = tex ? g32(tex) : 0u; m->filter = tex ? g32(tex + 0x50u) & 0xFFFFu : 0u;
        gcopy(m->colour, mat + 4u, 4u);
        if (matfx) m->fx = fx_copy(f, mat);
    }
    f->nmeshes += s->n;
    f->nobjects++;
    obj_note(atomic, index);
    SO.objects++;
    return (int)index;
}
/* geometry state before the instance step: RenderWare is about to rewrite the entry (reinstance flag 0x10000, a lock
 * since the last instance, morph targets interpolated by 0896C14C -> 0896C234), or has a new one */
typedef struct { uint32_t entry, flags, locked, targets; } so_pre;
static void pre_read(uint32_t atomic, so_pre *pr){
    const uint32_t g = g32(atomic + 0x18u);
    pr->entry = g32(g + 0x58u); pr->flags = g32(g + 8u); pr->locked = g16(g + 0x0Cu) & 0xFFEu; pr->targets = g32(g + 0x18u);
}
static int pre_dirty(const so_pre *pr, const uint32_t out[5]){
    return pr->entry != out[0] || (pr->flags & 0x10000u) || pr->locked || (out[1] == T6_STATIC && (int32_t)pr->targets > 1);
}
/* the draw step of 0895A32C for one atomic, CPU0's half: instance, T[6], the copy. 1 = object index in *index
 * (or none: *index -1, nothing drawn), 0 = not taken (reason counted) */
static int draw_step(sp_frame *f, uint32_t atomic, int *index){
    *index = obj_find(atomic);
    if (*index >= 0) { SO.reused++; return 1; }   /* this frame's copy: instanced, palette built, same LTM */
    uint32_t out[5] = { 0 }, path = 0; int cpu = 0;
    const int why = classify(atomic, out, &path, &cpu);
    if (why >= 0) { fb((unsigned)why); return 0; }
    so_pre pr; pre_read(atomic, &pr);
    const uint64_t spt_p0 = SPT_FNOW();
    const int r = sho_hot_atomic_prepare(atomic, 0, out);
    SPT_FADD(SPT_PREP, spt_p0);
    if (r < 0) { fb(FB_PIPELINE); return 0; }
    if (r == 0) { SO.nothing++; return 1; }   /* no meshes, instance failed, T[6] refused: 0896E108 draws nothing */
    const uint64_t spt_r0 = SPT_FNOW();
    const int k = obj_record(f, atomic, out, path, cpu, pre_dirty(&pr, out));
    SPT_FADD(SPT_REC, spt_r0);
    if (k == -2) { SO.nothing++; return 1; }
    if (k < 0) { fb(FB_SET); return 0; }
    *index = k;
    return 1;
}
static int on_target(void){
    if (&sho_bench_meshcut_off && sho_bench_meshcut_off) return 1;
    uint32_t w = 0, h = 0;
    return vrw_draw_target(&w, &h);   /* meshes() refuses the draw then (vrw167): the game's writes still happen */
}
/* 088E0890 + 088E08C4 (hot_c_native.c hc_transparent) */
static int transparent(uint32_t atomic){
    const uint32_t g = g32(atomic + 0x18u);
    if (!g || !g32(g + g32(G_GEOM_TRANS))) return 0;
    const int32_t count = (int32_t)g32(g + 0x24u);
    const uint32_t mats = g32(g + 0x20u);
    for (int32_t i = 0; i < count; i++) if (g8(g32(mats + 4u * (uint32_t)i) + 7u) != 255u) return 1;
    return 0;
}

/* ---- CPU0 entry points ---- */
int so_walk_begin(sp_frame *f, sp_pass *p, uint32_t mask, uint32_t mode, uint32_t callback){
    (void)mask; (void)mode;
    if (!f || !p) return 0;
    frame_check(f);
    if (callback) { fb(FB_WALK_CB); return 0; }   /* 08965B9C(.., cb): the lamp passes (0884641C, 08846B74) */
    if (!sho_hot_atomic_prepare) { fb(FB_NO_EXPORT); return 0; }
    if (nws >= 4u) { fb(FB_FULL); return 0; }
    tables_read();
    so_walk *w = &WS[nws];
    memset(w, 0, sizeof *w);
    w->p = p; w->mode = g32(G_PASS_MODE); w->room = (uint8_t)so_room_on;
    const uint32_t engine = g32(G_ENGINE), world = engine ? g32(engine + 4u) : 0u;
    w->has_world = world != 0;
    if (!world_lights(f, world, &w->wfirst, &w->wn)) { fb(FB_FULL); return 0; }
    w->on = 1; nws++;
    p->objects |= SO_PASS_WALK;
    SO.walks++;
    return 1;
}
void so_walk_end(sp_frame *f, sp_pass *p){
    (void)f;
    if (walk_top(p)) WS[--nws].on = 0;
}
/* vrw188h DIAGNOSTIC (Travis blinks with the split on, not with it off): his atomics through the snapshot (CPU0) and the
 * draw (CPU1), one line per frame whose outcome differs from the frame before. sp_object.pad = 1 marks his objects. */
static int dg_player(uint32_t atomic){
    const uint32_t pl = g32(G_PLAYER);
    if (!pl) return 0;
    const uint32_t h = g32(atomic + g32(G_SKIN_HIER));
    return h && h == g32(pl + 0xE0u);
}
static struct dg_state { uint64_t serial; uint32_t visit, cpu1, nothing, offt, fbmask, noskin; } dg_cur, dg_prev;
static uint32_t dg1_items, dg1_dropped, dg1_meshes, dg1_bad, dg1_skip, dg1_prev[5];
static uint32_t dg_lines;
static void dg_roll(void){
    if (dg_cur.serial == so_serial) return;
    const uint32_t c1[5] = { __atomic_exchange_n(&dg1_items, 0u, __ATOMIC_ACQ_REL), __atomic_exchange_n(&dg1_dropped, 0u, __ATOMIC_ACQ_REL),
                             __atomic_exchange_n(&dg1_meshes, 0u, __ATOMIC_ACQ_REL), __atomic_exchange_n(&dg1_bad, 0u, __ATOMIC_ACQ_REL),
                             __atomic_exchange_n(&dg1_skip, 0u, __ATOMIC_ACQ_REL) };
    const int changed = dg_cur.visit != dg_prev.visit || dg_cur.cpu1 != dg_prev.cpu1 || dg_cur.nothing != dg_prev.nothing ||
                        dg_cur.offt != dg_prev.offt || dg_cur.fbmask != dg_prev.fbmask || dg_cur.noskin != dg_prev.noskin ||
                        memcmp(c1, dg1_prev, sizeof c1) != 0;
    if (changed && dg_lines < 1500u) {
        dg_lines++;
        fprintf(stderr, "SPLIT TRAVIS so=%llu visit=%u cpu1=%u nothing=%u off=%u fb=%X noskin=%u | cpu1 items=%u dropped=%u meshes=%u bad=%u skip=%u\n",
                (unsigned long long)dg_cur.serial, dg_cur.visit, dg_cur.cpu1, dg_cur.nothing, dg_cur.offt, dg_cur.fbmask, dg_cur.noskin,
                c1[0], c1[1], c1[2], c1[3], c1[4]);
    }
    memcpy(dg1_prev, c1, sizeof c1);
    dg_prev = dg_cur;
    memset(&dg_cur, 0, sizeof dg_cur);
    dg_cur.serial = so_serial;
}
static int so_snapshot_atomic_body(sp_frame *f, sp_pass *p, uint32_t atomic);
int so_snapshot_atomic(sp_frame *f, sp_pass *p, uint32_t atomic){
    dg_roll();
    if (!f || !atomic || !dg_player(atomic)) return so_snapshot_atomic_body(f, p, atomic);
    uint64_t fbb[FB_N]; memcpy(fbb, SO.fb, sizeof fbb);
    const uint64_t nth = SO.nothing, off = SO.off_target;
    const uint32_t na = f->natomics;
    const int r = so_snapshot_atomic_body(f, p, atomic);
    dg_cur.visit++;
    if (SO.nothing != nth) dg_cur.nothing++;
    if (SO.off_target != off) dg_cur.offt++;
    for (unsigned i = 0; i < FB_N; i++) if (SO.fb[i] != fbb[i]) dg_cur.fbmask |= 1u << i;
    if (f->natomics != na) {
        dg_cur.cpu1++;
        sp_object *o = &f->object[f->atomic[f->natomics - 1u].object];
        o->pad = 1;
        if (!o->skin_ok && (o->path == SO_PATH_SKIN || o->path == SO_PATH_MATFX_SKIN)) dg_cur.noskin++;
    }
    return r;
}
static int so_snapshot_atomic_body(sp_frame *f, sp_pass *p, uint32_t atomic){
    so_walk *w = walk_top(p);
    if (!w || !atomic) return 0;
    SO.atomics++;
    uint32_t cb = g32(atomic + 0x48u);
    const uint32_t off = g32(G_LIST_OFF);
    int dmorph = 0;
    if (cb == F_DMORPH) {   /* 089487AC: weights, then the callback at its +8 */
        if (!sho_delta_morph_apply) { fb(FB_DMORPH); return 0; }
        dmorph = 1; cb = g32(atomic + g32(G_DMORPH_AT) + 8u);   /* round 2: any class below (characters: 088E0B3C / 088E0A94) */
        if (cb == F_DMORPH) { fb(FB_DMORPH); return 0; }
    }
    uint8_t cull = 0, renderer = SO_R_NONE, after = 0, game_block = 1;
    switch (cb) {
    case F_PIPE: game_block = 0; break;
    case F_NOP: if (dmorph) { (void)sho_delta_morph_apply(atomic); SO.dmorph++; } SO.nop++; return 1;   /* draws nothing, writes nothing */
    case F_SHADOW_QUAD: fb(FB_SHADOW); return 0;   /* the foot shadow quad: its target pass and cells are CPU0's (P6) */
    case F_CULL_NONE: cull = 1; break;
    case F_CULL_BACK: cull = 2; break;
    case F_DEFER: break;
    case F_RENDERER: {
        const uint32_t k = g32(atomic + off + B_RENDER) & 0xFFFFu;
        renderer = so_table[k > 6u ? 0u : k];
        if (renderer == SO_R_NONE) { fb(FB_RENDERER); return 0; }
        cull = g32(atomic + off + B_CULL) ? 1u : 2u; after = 1;
        break;
    }
    default: note_unknown(cb); fb(FB_UNKNOWN_CB); return 0;
    }
    if (game_block && (int32_t)off <= 0) { fb(FB_NO_BLOCK); return 0; }
    if (game_block && !so_default_ok) { fb(FB_DEFAULT_CB); return 0; }
    if (cb == F_DEFER || ((cb == F_CULL_NONE || cb == F_CULL_BACK) && transparent(atomic))) {
        /* 088E0400: on the game's list, as the game keeps it (088E0E88 empties it, the flush reads it) */
        if (dmorph) { (void)sho_delta_morph_apply(atomic); SO.dmorph++; }   /* W8: 089487AC applies them before its callback */
        gw32(atomic + off + B_NEXT, g32(G_LIST_HEAD)); gw32(G_LIST_HEAD, atomic);
        SO.pushed++;
        return 1;
    }
    if (!room_for(f, atomic, obj_find(atomic) < 0)) { fb(FB_FULL); return 0; }
    if (dmorph) { (void)sho_delta_morph_apply(atomic); SO.dmorph++; }   /* W8 */
    if (game_block) (void)guest1(F_MATANIM, atomic);   /* W9, before the draw as 088E0B3C / 088E0A94 / 088E0C00 */
    int index;
    if (!draw_step(f, atomic, &index)) return 0;
    if (game_block) { gw8(atomic + off + B_DRAWN, 1u); SO.flags++; }   /* W1: 088E0A20 marks it after its callback */
    if (index < 0) return 1;
    if (!on_target()) { SO.off_target++; return 1; }
    sp_atomic *it = &f->atomic[f->natomics++];
    memset(it, 0, sizeof *it);
    it->atomic = atomic; it->object = (uint16_t)index; it->cull = cull; it->renderer = renderer; it->after = after;
    it->mode = w->mode; it->room = w->room; it->has_world = w->has_world; it->world_first = w->wfirst; it->world_n = w->wn;
    if (renderer == SO_R_FADE) {
        const uint32_t a = g32(atomic + off + B_ALPHA);
        it->alpha = (uint8_t)(a > 255u ? 255u : a); it->alpha_test = (g32(atomic + off + B_OLD) & 0xFFFFu) != 4u;
    }
    p->natomics++;
    SO.items++;
    return 1;
}
/* ---- the transparent list (round 2) ----
 * 088E1034 in the game's order with every kind: the list is read and ordered here (088E0F1C: farthest first, equal keys
 * in push order; unsorted: as linked), then walked: an entry CPU1 can draw (kind 0 of a known pipeline and renderer; kind
 * 1 when its particle sets can be captured) joins the current run, a pass with its own mark at this place of CPU0's
 * stream; an entry it cannot (kind 3 088610CC, kind 4 the object's own draw, a kind 0 not taken) ends the run and is
 * drawn by the game's 088E0D2C on CPU0, which records it after that run's mark and before the next one; kind 2 (088F31D8
 * is empty) and kinds over 4 (088E0D2C draws nothing) draw nothing. The render states the list's draws leave are the
 * game's: CPU0 sets, after each run, the states its draws ended with (so_net), so an entry drawn on CPU0 after it and the
 * next mark see what they saw before; around the whole list CPU0 does 088E1034's own state work. */
static sp_frame *cap_f;
static int ptx_capture(uint32_t raster, uint32_t mode, const sho_ptx_vertex *v, uint32_t quads){
    sp_frame *f = cap_f;
    if (!f || !v || !quads) return 0;
    if (f->nptx >= SP_PTX || f->nptx_quads + quads > SP_PTX_QUADS) { SO.ptx_full++; return 0; }   /* not drawn (counted) */
    f->ptx[f->nptx].raster = raster; f->ptx[f->nptx].mode = mode; f->ptx[f->nptx].first = f->nptx_quads; f->ptx[f->nptx].quads = quads;
    memcpy(f->ptx_vtx[4u * f->nptx_quads], v, 4u * quads * sizeof *v);
    f->nptx++; f->nptx_quads += quads;
    SO.ptx_sets++; SO.ptx_quads += quads;
    return 1;
}
/* the render states a run's draws leave (draw_item / vrw_game_ptx_draw set them and do not put them back) */
static const uint32_t net_rs[6] = { 1u, 9u, RS_SRC, RS_DST, RS_VALPHA, RS_CULL };   /* raster, filter, blend, vertex alpha, cull */
typedef struct { uint8_t on[6]; uint32_t v[6]; } so_net;
static void net_set(so_net *n, uint32_t st, uint32_t v){ for (unsigned i = 0; i < 6u; i++) if (net_rs[i] == st) { n->on[i] = 1; n->v[i] = v; } }
static void net_item(so_net *n, const sp_frame *f, const sp_atomic *it){
    if (it->renderer == SO_R_PTX) {   /* vrw_game_im3d.inc vrw_game_ptx_draw: what a set it draws leaves */
        for (uint32_t k = 0; k < it->ptx_n; k++) {
            const uint32_t mode = f->ptx[it->ptx_first + k].mode, q = f->ptx[it->ptx_first + k].quads;
            if (!q || q > 256u || mode > 2u) continue;   /* refused before any state */
            net_set(n, RS_VALPHA, 1u); net_set(n, 1u, f->ptx[it->ptx_first + k].raster); net_set(n, RS_CULL, 1u);
            net_set(n, 9u, 2u); net_set(n, RS_SRC, 5u); net_set(n, RS_DST, mode == 0u ? 6u : 2u);
        }
        return;
    }
    if (it->cull) net_set(n, RS_CULL, it->cull);
    switch (it->renderer) {
    case SO_R_ALPHA: net_set(n, RS_SRC, 5u); net_set(n, RS_DST, 6u); break;
    case SO_R_ADD_STATES: case SO_R_REVSUB: net_set(n, RS_SRC, 5u); net_set(n, RS_DST, 2u); break;
    case SO_R_BACK_SRC2: net_set(n, RS_CULL, 2u); net_set(n, RS_SRC, 2u); net_set(n, RS_DST, 1u); break;
    default: break;
    }
}
static void net_apply(const so_net *n){ for (unsigned i = 0; i < 6u; i++) if (n->on[i]) (void)vrw_state_set(net_rs[i], n->v[i]); }
/* one entry into the run: 1 = done (its item appended, or nothing to draw), 0 = draw it on CPU0 (nothing written yet but
 * what 088E0D2C repeats harmlessly) */
static int list_entry(sp_frame *f, sp_pass *run, uint32_t a, uint32_t kind, int target, const sp_atomic *proto, so_net *net){
    const uint32_t block = a + g32(G_LIST_OFF);
    sp_atomic it = *proto;
    it.atomic = a; it.trans = 1;
    if (kind == 1u) {   /* 088E0D2C: 088F3124(atomic); the sets ptx_native.c builds come here, not to the driver */
        if (f->natomics >= SP_ATOMICS) return 0;
        const uint32_t first = f->nptx;
        cap_f = f; sho_ptx_sink = ptx_capture;
        (void)guest1(F_PTX_OBJECT, a);
        sho_ptx_sink = NULL; cap_f = NULL;
        if (f->nptx == first || !target) return 1;   /* nothing drawn / the driver would refuse it off target */
        it.renderer = SO_R_PTX; it.ptx_first = (uint16_t)first; it.ptx_n = (uint16_t)(f->nptx - first); it.cull = 0;
    } else {
        int32_t how = (int32_t)g32(block + B_RENDER);
        if (how < 0 || how > 6) how = 0;
        if (!room_for(f, a, obj_find(a) < 0)) { fb(FB_LIST_FULL); return 0; }
        (void)guest1(F_MATANIM, a);   /* W9 (088E0D2C) */
        int index;
        if (!draw_step(f, a, &index)) { fb(FB_LIST_LATE); return 0; }
        gw8(block + B_DRAWN, 1u); SO.flags++;   /* W1: each renderer ends in 088E0A20 */
        if (index < 0) return 1;
        if (!target) { SO.off_target++; return 1; }
        it.object = (uint16_t)index;
        it.cull = g32(block + B_CULL) ? 1u : 2u; it.renderer = so_table[how];
        const uint32_t alpha = g32(block + B_ALPHA);
        it.alpha = (uint8_t)(alpha > 255u ? 255u : alpha); it.alpha_test = (g32(block + B_OLD) & 0xFFFFu) != 4u;
    }
    f->atomic[f->natomics++] = it;
    run->natomics++;
    net_item(net, f, &it);
    SO.list_items++; SO.list_cpu1++;
    return 1;
}
#define SO_PASS_RESERVE 4u   /* passes left for the frame's later scene passes */
int so_snapshot_transparent(sp_frame *f, sp_pass *p, uint32_t sort){
    if (!f || !p) return 0;
    frame_check(f);
    if (!sho_hot_atomic_prepare) { fb(FB_NO_EXPORT); return 0; }
    tables_read();
    const uint32_t off = g32(G_LIST_OFF), head = g32(G_LIST_HEAD);
    if (head && (int32_t)off <= 0) { fb(FB_NO_BLOCK); return 0; }
    const uint32_t engine = g32(G_ENGINE), camera = engine ? g32(engine) : 0u, cframe = camera ? g32(camera + 4u) : 0u;
    float at[3] = { 0.0f, 0.0f, 0.0f };   /* 088E0F1C: the camera frame's at row . the world sphere centre (+0x2C) */
    if (cframe) for (unsigned i = 0; i < 3u; i++) at[i] = gf(cframe + 0x30u + 4u * i);
    const int ptx_ok = &sho_ptx_sink_supported && sho_ptx_sink_supported && &sho_ptx_on && sho_ptx_on && vrw_im3d_split_ready && vrw_im3d_split_ready();
    /* the list as linked; where: 1 CPU1, 0 CPU0, 2 nothing to draw. Nothing is written before the decision below. */
    static uint32_t L[SP_ATOMICS]; static float key[SP_ATOMICS]; static uint8_t where[SP_ATOMICS]; static uint16_t ord[SP_ATOMICS], tmp[SP_ATOMICS];
    uint32_t n = 0, cpu1 = 0;
    for (uint32_t a = head; a; a = g32(a + off + B_NEXT)) {
        if (n >= SP_ATOMICS) { fb(FB_LIST_FULL); return 0; }
        const uint32_t kind = g32(a + off + B_KIND);
        const float x = at[0] * gf(a + 0x2Cu), y = at[1] * gf(a + 0x30u), z = at[2] * gf(a + 0x34u);
        L[n] = a; key[n] = (x + y) + z;
        uint8_t w = 0;
        if (kind == 0u) {
            int32_t how = (int32_t)g32(a + off + B_RENDER);
            if (how < 0 || how > 6) how = 0;
            uint32_t out[5], path; int cpu;
            w = so_default_ok && so_table[how] != SO_R_NONE && (obj_find(a) >= 0 || classify(a, out, &path, &cpu) < 0);
        } else if (kind == 1u) w = (uint8_t)ptx_ok;
        else if (kind == 2u || kind > 4u) w = 2;   /* REA 0x88f31d8.c is empty; 0x88e0d2c.c draws kinds below 5 only */
        where[n] = w; cpu1 += w == 1;
        SO.list_kind[kind < 5u ? kind : 5u]++;
        n++;
    }
    /* 088E1034's order */
    if (g8(G_LIST_SORT) && (sort & 0xFFu) && n) {
        for (uint32_t i = 0; i < n; i++) ord[i] = (uint16_t)(n - 1u - i);   /* push order */
        for (uint32_t width = 1; width < n; width *= 2u) {   /* stable merge sort, farthest first */
            for (uint32_t lo = 0; lo < n; lo += 2u * width) {
                const uint32_t mid = lo + width < n ? lo + width : n, hi = lo + 2u * width < n ? lo + 2u * width : n;
                uint32_t i = lo, j = mid, k = lo;
                while (i < mid && j < hi) tmp[k++] = key[ord[j]] > key[ord[i]] ? ord[j++] : ord[i++];
                while (i < mid) tmp[k++] = ord[i++];
                while (j < hi) tmp[k++] = ord[j++];
            }
            memcpy(ord, tmp, n * sizeof *ord);
        }
    } else for (uint32_t i = 0; i < n; i++) ord[i] = (uint16_t)i;
    /* the runs it needs: a mark each (the first may be the caller's pass when nothing is drawn on CPU0 before it) */
    uint32_t runs = 0, open = 0, cpu0_first = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t w = where[ord[i]];
        if (w == 1u) { if (!open) { runs++; open = 1; } }
        else if (w == 0u) { if (!runs) cpu0_first = 1; open = 0; }
    }
    const uint32_t extra = runs ? runs - (cpu0_first ? 0u : 1u) : 0u;
    if (f->npasses + extra + SO_PASS_RESERVE > SP_PASSES) { fb(FB_LIST_MARKS); return 0; }
    if (f->natomics + cpu1 > SP_ATOMICS) { fb(FB_LIST_FULL); return 0; }
    /* 088E1034: the states it puts back, depth write off */
    uint32_t zw = 0, src = 0, dst = 0, cull = 0;
    (void)vrw_state_get(RS_ZWRITE, &zw); (void)vrw_state_get(RS_SRC, &src); (void)vrw_state_get(RS_DST, &dst); (void)vrw_state_get(RS_CULL, &cull);
    (void)vrw_state_set(RS_ZWRITE, 0u);
    sp_atomic proto; memset(&proto, 0, sizeof proto);
    const uint32_t world = engine ? g32(engine + 4u) : 0u;
    proto.mode = g32(G_PASS_MODE); proto.room = (uint8_t)so_room_on; proto.has_world = world != 0;
    if (!world_lights(f, world, &proto.world_first, &proto.world_n)) { proto.has_world = 0; SO.light_cut++; }   /* full: no world lights (counted) */
    const int target = on_target();
    SO.lists++; if (!head) SO.empty_lists++;
    sp_pass *run = NULL; int drew_cpu0 = 0, p_used = 0; so_net net;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t a = L[ord[i]], kind = g32(a + off + B_KIND);
        const uint8_t w = where[ord[i]];
        if (w == 2u) { SO.list_none++; continue; }
        if (w == 1u) {
            if (!run) {
                run = !drew_cpu0 && !p_used ? p : sp_pass_open(f);
                p_used = 1;
                if (run) { run->objects |= SO_PASS_LIST; memset(&net, 0, sizeof net); SO.list_runs++; }
                else fb(FB_LIST_LATE);   /* no mark: this entry and the rest of the run go on CPU0, in place */
            }
            if (run && list_entry(f, run, a, kind, target, &proto, &net)) continue;
        }
        if (run) { net_apply(&net); run = NULL; }   /* what the run's draws left, for the game's draw that follows */
        (void)guest1(F_LIST_ENTRY, a);   /* the game's draw of this entry, at its place */
        drew_cpu0 = 1;
        SO.list_cpu0[kind < 5u ? kind : 5u]++;
    }
    if (run) net_apply(&net);
    (void)vrw_state_set(RS_ZWRITE, zw ? 1u : 0u); (void)vrw_state_set(RS_SRC, src); (void)vrw_state_set(RS_DST, dst); (void)vrw_state_set(RS_CULL, cull);
    (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 6u);
    gw32(G_LIST_HEAD, 0u);   /* 088E1034's last store */
    return 1;
}

/* ======================================================================================================
 * CPU1: from the packet and the resident sets only. Nothing below reads the game's memory or runs its code.
 * ==================================================================================================== */
static int mode_unlit(uint32_t mode, int room){ return (mode & 1u) && !(room && (mode & 0xFFu) == 0x69u); }   /* vrw_game_spot.inc:31 */
static void light_of(const sp_light *l, vrw_lights *out){   /* vrw_game.c:561 */
    if (out->count >= VRW_LIGHTS) return;
    vrw_light *o = &out->light[out->count];
    memset(o, 0, sizeof *o);
    for (unsigned i = 0; i < 3u; i++) { o->pos[i] = l->pos[i]; o->at[i] = l->at[i]; o->colour[i] = l->colour[i]; }
    if (l->type == 1u) o->kind = VRW_LIGHT_DIRECTIONAL;
    else {
        const float k = l->radius != 0.0f ? 1.0f / l->radius : 0.0f;
        o->att[0] = l->plugin[1]; o->att[1] = l->plugin[2] * k; o->att[2] = l->plugin[3] * k * k;
        o->kind = l->type == 0x80u ? VRW_LIGHT_POINT : VRW_LIGHT_SPOT;
        if (o->kind == VRW_LIGHT_SPOT) { o->cos_cut = -l->cone; o->exponent = l->type == 0x82u ? l->plugin[0] : 0.0f; }
    }
    out->count++;
}
static void lights_build(const sp_frame *f, const sp_atomic *it, const sp_object *o, vrw_lights *L){   /* vrw_game.c:603 */
    memset(L, 0, sizeof *L);
    const uint32_t mask = o->light_mask;
    for (uint32_t k = 0; k < it->world_n; k++) {
        const sp_light *l = &f->light[it->world_first + k];
        if (!(l->flags & mask)) continue;
        L->any = 1;
        if (l->type == 1u) light_of(l, L);
        else for (unsigned i = 0; i < 3u; i++) L->ambient[i] += l->colour[i];
    }
    for (unsigned i = 0; i < 3u; i++) if (!(L->ambient[i] < 1.0f)) L->ambient[i] = 1.0f;
    /* the world sphere: the model sphere through the LTM, the radius times the longest axis (vrw_game.c world_sphere) */
    const float *m = o->ltm, *c = o->local;
    float sp[4];
    for (unsigned j = 0; j < 3u; j++) sp[j] = c[0] * m[j] + c[1] * m[4u + j] + c[2] * m[8u + j] + m[12u + j];
    float big = 0.0f;
    for (unsigned a = 0; a < 3u; a++) { const float l2 = m[4u * a] * m[4u * a] + m[4u * a + 1u] * m[4u * a + 1u] + m[4u * a + 2u] * m[4u * a + 2u]; if (l2 > big) big = l2; }
    sp[3] = c[3] * sqrtf(big);
    for (uint32_t k = 0; k < o->nlights; k++) {
        const sp_light *l = &f->light[f->light_ref[o->light_first + k]];
        const float dx = sp[0] - l->pos[0], dy = sp[1] - l->pos[1], dz = sp[2] - l->pos[2], reach = sp[3] + l->radius;
        if (!(dx * dx + dy * dy + dz * dz < reach * reach)) continue;
        L->any = 1;
        if (l->type == 2u) { for (unsigned i = 0; i < 3u; i++) { L->ambient[i] += l->colour[i]; if (!(L->ambient[i] < 1.0f)) L->ambient[i] = 1.0f; } }
        else if (l->radius != 0.0f || l->type == 1u) light_of(l, L);
    }
}
/* MatFX (vrw_game_matfx.inc, the same passes from the copies) */
#define MX_ENV_MAX 32u
typedef struct { vrw_mesh me; vrw_env_pass env; const float *w; } mx_item;
static mx_item MQ[MX_ENV_MAX]; static unsigned mq_n;   /* CPU1 only */
static const uint32_t mx_rs[] = { RS_ZWRITE, RS_SRC, RS_DST, RS_VALPHA, RS_FOGCOL };
#define MX_NRS (sizeof mx_rs / sizeof mx_rs[0])
static void mx_save(uint32_t *k){ for (unsigned i = 0; i < MX_NRS; i++) { k[i] = 0; (void)vrw_state_get(mx_rs[i], &k[i]); } }
static void mx_restore(const uint32_t *k){ for (unsigned i = 0; i < MX_NRS; i++) (void)vrw_state_set(mx_rs[i], k[i]); }
static void mx_uv(int on, const float m[6], const sp_fx *x, vrw_mesh *me){   /* 0894DBC8 */
    me->uv_on = 0;
    if (!on) return;
    const float q = x->uv_w;
    if (!(q > 0.0f || q < 0.0f)) return;
    const float k = 1.0f / q;
    for (unsigned i = 0; i < 6u; i++) me->uv[i] = m[i] * k;
    me->uv_on = 1; SO1.uv++;
}
static void mx_dual(const vrw_mesh *me, const float *w, const sp_fx *x, int uv, uint32_t gflags){   /* 0894E848 */
    vrw_mesh b = *me;
    mx_uv(uv && x->uv_base_on, x->uv_base, x, &b);
    const uint32_t n0 = vrw_draw_ncmds();
    vrw_mesh_draw(&b, w);
    vrw_draw_mark_veg(n0, 3u);   /* vrw224 (diagnostic, VRW FIRED): a dual material's base layer */
    if (!x->dual_tex || !(gflags & 0x84u)) return;
    vrw_mesh d = *me;
    d.raster = x->dual_raster;
    mx_uv(uv && x->uv_dual_on, x->uv_dual, x, &d);
    uint32_t keep[MX_NRS]; mx_save(keep);
    (void)vrw_state_set(RS_VALPHA, 1u); (void)vrw_state_set(RS_SRC, x->dual_src); (void)vrw_state_set(RS_DST, x->dual_dst); (void)vrw_state_set(RS_ZWRITE, 0u);
    const uint32_t n1 = vrw_draw_ncmds();
    vrw_mesh_draw(&d, w);
    vrw_draw_mark_veg(n1, 4u);   /* vrw224: its second layer */
    mx_restore(keep);
    SO1.dual++;
}
static void mx_env_queue(const vrw_mesh *me, const float *w, const sp_fx *x, uint32_t gflags){   /* 0894E588's pass, kept */
    if (!x->env_tex) return;
    const float c1 = floorf(x->env_coef * 255.0f + 0.5f), c2 = floorf(x->env_diffuse * 255.0f + 0.5f);
    if (c1 + c2 == 0.0f || mq_n >= MX_ENV_MAX) return;
    mx_item *q = &MQ[mq_n++];
    q->me = *me; q->w = w;
    q->me.uv_on = 0;
    q->me.raster = (gflags & 0x84u) ? x->env_raster : 0u;
    q->me.filter_addressing = (gflags & 0x84u) ? x->env_filter : 0u;
    q->env.frame = x->env_has_frame ? x->env_frame : NULL;   /* NULL: the camera's */
    q->env.coef = (c1 < 0.0f ? 0.0f : c1 > 255.0f ? 255.0f : c1) / 255.0f;
    q->env.diffuse = (c2 < 0.0f ? 0.0f : c2 > 255.0f ? 255.0f : c2) / 255.0f;
    q->me.env = &q->env;
}
static void mx_mesh(const vrw_mesh *me, const float *w, const sp_fx *x, uint32_t gflags, uint32_t pass, int skinned){
    const uint32_t kind = x ? x->type : 0u;
    if (skinned && (pass & 4u)) { vrw_mesh_draw(me, w); return; }   /* 08952074: no effect */
    switch (kind) {
    case 2u: case 3u:
        vrw_mesh_draw(me, w);
        if (!skinned && (pass & 2u)) return;
        if (skinned && &sho_bench_skinenv_off && sho_bench_skinenv_off) return;
        mx_env_queue(me, w, x, gflags);
        return;
    case 4u: mx_dual(me, w, x, 0, gflags); return;
    case 5u: { vrw_mesh b = *me; mx_uv(x->uv_base_on, x->uv_base, x, &b); vrw_mesh_draw(&b, w); return; }
    case 6u: mx_dual(me, w, x, 1, gflags); return;
    default: vrw_mesh_draw(me, w); return;
    }
}
static void mx_env_flush(void){
    if (!mq_n) return;
    uint32_t keep[MX_NRS], fog = 0; mx_save(keep);
    (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 2u); (void)vrw_state_set(RS_ZWRITE, 0u); (void)vrw_state_set(RS_VALPHA, 1u);
    if (vrw_state_get(RS_FOG, &fog) && fog) (void)vrw_state_set(RS_FOGCOL, 0u);
    for (unsigned i = 0; i < mq_n; i++) { vrw_mesh_draw(&MQ[i].me, MQ[i].w); SO1.env++; }
    mx_restore(keep);
    mq_n = 0;
}
/* the pipeline draw of one atomic: T[7] lights, then meshes() (vrw_game.c:379-515) from the copies */
static void draw_object(const sp_frame *f, const sp_atomic *it){
    const sp_object *o = &f->object[it->object];
    const so_set *s = o->set;
    const uint32_t mode = it->mode, gflags = o->gflags;
    const int unlit = mode_unlit(mode, it->room);
    if (o->has_t7) {
        if (unlit || !it->has_world || !(gflags & 0x20u)) vrw_lights_set(o->atomic, NULL);
        else { vrw_lights L; lights_build(f, it, o, &L); vrw_lights_set(o->atomic, &L); }
    }
    const int skinned = o->path == SO_PATH_SKIN || o->path == SO_PATH_MATFX_SKIN;
    int matfx = o->path == SO_PATH_MATFX || o->path == SO_PATH_MATFX_SKIN;
    if (o->path == SO_PATH_MATFX_SKIN && &sho_bench_hide && sho_bench_hide) return;   /* vrw162 */
    if (o->pad == 1u) { __atomic_fetch_add(&dg1_items, 1u, __ATOMIC_RELAXED); if (!s || (skinned && !o->skin_ok)) __atomic_fetch_add(&dg1_dropped, 1u, __ATOMIC_RELAXED); }   /* vrw188h */
    if (!s || (skinned && !o->skin_ok)) return;
    if (mode & 2u) matfx = 0;
    const int textured = (gflags & 0x84u) != 0 && !(mode & 2u), modulate = (gflags & 0x40u) != 0;
    if (s->total > 1024u) vrw_mesh_skipped(s->total - 1024u);
    const float *mesh_matrix = !skinned && s->has_mm ? s->mm : NULL, *w = o->ltm;
    vrw_skin_source sk; const vrw_skin_source *skp = NULL;   /* round 2: 08952FFC's branch (vrw_game_skin.inc's source, from the copies) */
    if (o->cpu_skin && s->cpu_skin && o->nbones >= s->sk_bones) {
        memset(&sk, 0, sizeof sk);
        sk.vertices = s->sk_vertices; sk.palette = f->bones[o->bone_first]; sk.stride = s->sk_stride; sk.nverts = s->sk_nverts;
        sk.palette_n = s->sk_bones; sk.pos = s->sk_pos; sk.nrm = s->sk_nrm; sk.has_nrm = s->sk_has_nrm; sk.idx = s->sk_idx;
        sk.wt = s->sk_wt; sk.has_wt = s->sk_has_wt; sk.influences = s->sk_influences;
        skp = &sk;
    }
    for (uint32_t i = 0; i < s->n; i++) {
        const so_smesh *sm = &s->mesh[i];
        const sp_mesh *pm = &f->mesh[o->mesh_first + i];
        if (sm->skip) { if (o->pad == 1u) __atomic_fetch_add(&dg1_skip, 1u, __ATOMIC_RELAXED); vrw_mesh_skipped(1u); continue; }
        vrw_mesh me; memset(&me, 0, sizeof me);
        me.prim = sm->prim; me.vtype = sm->vtype; me.count = sm->count; me.nverts = sm->nverts;
        me.vertices = sm->vertices; me.indices = sm->indices;
        me.key = sm->key; me.index_key = sm->ikey; me.entry = o->entry;
        memset(me.colour, 255, 4);
        me.lit = unlit ? 0u : (gflags & 0x20u) != 0; me.prelit = (gflags & 0x08u) != 0; me.modulate = (uint8_t)modulate;
        me.light_owner = o->atomic; me.ka = me.kd = 1.0f;
        if (pm->has_mat) {
            me.ka = pm->ka; me.kd = pm->kd;
            me.raster = textured ? pm->raster : 0u; me.filter_addressing = textured ? pm->filter : 0u;
            memcpy(me.colour, pm->colour, 4);
        }
        if (skinned) {
            me.bad_bones = sm->bad_bones; me.nbones = sm->nbones;
            for (uint32_t k = 0; k < sm->nbones && k < 8u; k++) {
                if (sm->bone[k] >= o->nbones) { me.bad_bones = 1; continue; }
                me.bones[k] = f->bones[o->bone_first + sm->bone[k]];
            }
            if (!me.nbones) me.bad_bones = 1;
            if (o->palette_n && o->palette_n <= o->nbones) { me.palette = f->bones[o->bone_first]; me.palette_n = o->palette_n; }
            memcpy(me.anim, o->anim, sizeof me.anim); memcpy(me.anim_blend, o->anim_blend, sizeof me.anim_blend); me.anim_upper = o->anim_upper;
            if (o->morph_n) { me.morph = o->morph; me.morph_n = o->morph_n; }
        }
        if (o->pad == 1u) { __atomic_fetch_add(&dg1_meshes, 1u, __ATOMIC_RELAXED); if (skinned && me.bad_bones) __atomic_fetch_add(&dg1_bad, 1u, __ATOMIC_RELAXED); }   /* vrw188h */
        me.mesh_matrix = mesh_matrix; me.matfx = (uint8_t)matfx; me.skin = skp;
        me.receiver = o->receiver; me.nocaster = o->nocaster;
        SO1.meshes++;
        if (matfx) mx_mesh(&me, w, pm->fx ? &f->fx[pm->fx - 1u] : NULL, gflags, mode, skinned); else vrw_mesh_draw(&me, w);
    }
    if (matfx) mx_env_flush();
}
/* one item through its renderer (089F5424's seven by what they do; each "draw" is 088E0A20's default callback) */
static void draw_item(const sp_frame *f, const sp_atomic *it){
    switch (it->renderer) {
    case SO_R_ALPHA: (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 6u); draw_object(f, it); break;
    case SO_R_ADD_STATES: (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 2u); draw_object(f, it); break;
    case SO_R_REVSUB:
        (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 2u);
        (void)vrw_blend_equation(VRW_BLEND_EQ_REVERSE_SUBTRACT);   /* 0897F17C(4, 2) = vrw_game_blend_mode */
        draw_object(f, it);
        (void)vrw_blend_equation(VRW_BLEND_EQ_ADD);
        break;
    case SO_R_BACK_SRC2: (void)vrw_state_set(RS_CULL, 2u); (void)vrw_state_set(RS_SRC, 2u); (void)vrw_state_set(RS_DST, 1u); draw_object(f, it); break;
    case SO_R_ADD_OBJ:   /* vrw_game_blend.inc vrw_game_list_add */
        (void)vrw_object_blend(VRW_OBJ_BLEND_ADD, 255u, 0, 0u); draw_object(f, it); (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
        break;
    case SO_R_FADE:      /* vrw_game_blend.inc vrw_game_list_fade */
        (void)vrw_object_blend(VRW_OBJ_BLEND_DEPTH_ONLY, 255u, 0, 0u);
        (void)vrw_state_set(RS_ZWRITE, 1u); draw_object(f, it); (void)vrw_state_set(RS_ZWRITE, 0u);
        (void)vrw_object_blend(VRW_OBJ_BLEND_FADE, it->alpha, it->alpha_test, 0x80u); draw_object(f, it);
        (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
        break;
    case SO_R_PTX:   /* a kind-1 entry: its particle sets, as ptx_native.c handed them (vrw_game_im3d.inc) */
        for (uint32_t k = 0; k < it->ptx_n; k++) {
            const uint32_t b = it->ptx_first + k;
            (void)vrw_game_ptx_draw(f->ptx[b].raster, f->ptx[b].mode, (const sho_ptx_vertex *)(const void *)f->ptx_vtx[4u * f->ptx[b].first], f->ptx[b].quads);
        }
        break;
    default: draw_object(f, it); break;
    }
}
void so_draw_pass(const sp_frame *f, const sp_pass *p){
    if (!f || !p || !p->objects) return;
    SO1.passes++;
    for (uint32_t i = 0; i < p->natomics; i++) {
        const sp_atomic *it = &f->atomic[p->first_atomic + i];
        if (it->trans) continue;
        uint32_t cull = 0;
        if (it->cull) { (void)vrw_state_get(RS_CULL, &cull); (void)vrw_state_set(RS_CULL, it->cull); }
        draw_item(f, it);
        if (it->cull) (void)vrw_state_set(RS_CULL, cull);
        if (it->after) { (void)vrw_state_set(RS_SRC, 5u); (void)vrw_state_set(RS_DST, 6u); }   /* 088E0C00's end */
        SO1.items++;
    }
    if (p->objects & SO_PASS_LIST) so_draw_transparent(f, p);   /* the flush's entries (trans), after any walk items */
}
/* round 2: one run of the list, in the order CPU0 made (sorted there); CPU0 did 088E1034's own state work around it */
void so_draw_transparent(const sp_frame *f, const sp_pass *p){
    if (!f || !p || !(p->objects & SO_PASS_LIST)) return;
    SO1.lists++;
    (void)vrw_state_set(RS_ZWRITE, 0u);   /* the caller's pass was marked before 088E1034 turned it off */
    for (uint32_t i = 0; i < p->natomics; i++) {
        const sp_atomic *it = &f->atomic[p->first_atomic + i];
        if (!it->trans) continue;
        if (it->cull) (void)vrw_state_set(RS_CULL, it->cull);   /* 088E0D2C: not put back per entry */
        draw_item(f, it);
        SO1.items++;
    }
}
