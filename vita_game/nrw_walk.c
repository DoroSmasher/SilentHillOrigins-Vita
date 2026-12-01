/* NRW WP4: the walk driver (nrw.h nrw_walk_*). One unit = one atomic at the
 * AllInOne node 0896E108 (hot_a_native.c's seam). Per unit:
 *
 *   classify   pure guest reads: may this atomic run native, its kind and
 *              description; every fallback reason of nrw.h R6 that is known
 *              before the resource entry (pipeline, node table, callback,
 *              FLAGS, batch cursor, morph, sw-clip, skin on the CPU) and, when
 *              the entry is already good, the entry's (prebuilt GE lists at
 *              resource+32, vertex types, bones per mesh)
 *   pair rule  the first sight of an atomic in a frame decides its plan for
 *              every later pass of that frame (main pass, flashlight shadow
 *              pass, fog mask: ngx pairs records across passes). A later pass
 *              that cannot go native after an earlier one did is a broken
 *              pair: the atomic stays guest for the session.
 *   prepare    the guest half the seam lends us (instance T[0], serial check,
 *              reinstance, LRU relink, LTM sync): idempotent, so the guest node
 *              may run it again; then the entry's checks if they had to wait
 *   unit       live: the lights (WP2), the LTM push declared as exits, T[8]
 *              through nrw_static_render (WP2) or nrw_skin_render (WP3), the
 *              pop declared as exits, then nrw_unit_commit; the guest node does
 *              not run. Compare: the same into the side stream between
 *              nrw_cmp_open and nrw_cmp_native_done, then the guest node runs
 *              (through the seam's hook) and is shown, then nrw_cmp_close.
 *
 * What the node does that the unit replaces (0896E108, hot_a_native.c
 * hot_callback): T[6] (0896C14C: nothing for an unlocked, unmorphed geometry,
 * which classify requires; the skin pipeline's 08952724 also builds the bone
 * palette 08951530 into *08CF808C: that one stays guest and runs in the seam's
 * prepare, idempotent, so the guest memory the palette leaves is the game's
 * and no exit is needed), T[7] 0896E3E0 (WP2), the LTM
 * push (0898A1E8 + 0898A92C as hot_push_ltm: the product into the next matrix
 * stack slot, the slot pointer, the dirty bit, the LTM rows left in M000),
 * T[8], the pop (0898A8EC). Result 1.
 *
 * Guest calls: none here (R1). The seam registers two hooks before each unit:
 * nrw_walk_guest_prepare (the guest half above) and nrw_walk_guest_node (the
 * whole guest node, for compare). Without them a unit falls back.
 * PERF NRW_WALK: the units, their plans and why they fell back, with every
 * PERF NRW_CMP report (cumulative; *_skin = the skinned share). One-off lines
 * (NRW WALK PAIR / LATE / FALLBACK / FAILED) print the first 16 of each kind.
 *
 * Integration notes (2026-11-08):
 *  - s3b world_draw (world_draw.txt "1"): every unit stays guest (why world_draw).
 *  - A pair broken mid-frame (native in an earlier pass, guest now) is safe
 *    for that frame: the native records are field-equivalent to the guest's
 *    (what compare proves) with the same vaddr/iaddr, so ngx's flashlight
 *    pairing (vaddr + world matrix, ngx_light_match) and the W1 memo see the
 *    same identities whichever side drew a pass; the guest draws the later
 *    pass from guest state that the native pass left exactly as the guest
 *    would (declared exits, GE words and cursor included). Only a package
 *    that fails after its first record (LATE) leaves a frame short.
 *  - A per-call fallback (GS dirty, matrix dirty bits, a dirty frame) that
 *    happens in a later pass is such a break; the atomic is guest for the
 *    session from then on (conservative; PERF pair_breaks). */
#include "nrw.h"
#include "a1_math.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <stdio.h>

/* ---- guest addresses (as hot_a_native.c, static_model_native.c, rw189.c) - */
#define W_FLAGS 0x08CF8298u          /* rw pass flags (089655D0 / 08965B9C) */
#define W_CURSOR 0x08CF82BCu         /* static batch record cursor (rw189 record()) */
#define W_ENGINE 0x08CF8634u
#define W_DEFAULT_PIPE 0x08D8D468u   /* engine + [this] + 0x3C: the default atomic pipeline */
#define W_GEO_EXT 0x08D8D450u        /* geometry + [this]: plugin word, flags in the top nibble */
#define W_SKIN_EXT 0x08CF8088u       /* geometry + [this]: the skin (08950E10) */
#define W_SKIN_T6 0x08CF80D0u        /* the skin pipeline's saved original T[6] */
#define W_MS 0x08D8D494u             /* matrix stack: index, tops at +4, dirty bits at +0x14 */
#define W_RENDER 0x0895A32Cu         /* atomic+0x48 default: the object through its pipeline */
#define W_GAME_RENDER 0x088E0B3Cu    /* atomic+0x48 set by the game: material animation, then *W_GAME_SAVED */
#define W_GAME_SAVED 0x089F5448u     /* 088E0A20's saved render callback */
/* AllInOne private tables (RW_NATIVE_RECON.md section 2) */
#define T_INSTANCE 0x089681D4u
#define T_SKIN_INSTANCE 0x08953D04u
#define T_LIGHTABLE 0x0896C14Cu
#define T_SKIN_LIGHTABLE 0x08952724u
#define T_LIGHTS 0x0896E3E0u
#define T_RENDER 0x0896B728u
#define T_SKIN_RENDER 0x08952790u
/* FLAGS: alternate raster, no material, texture owner records, sw-clip set
 * (0x396), and the static batch record/replay bits 0x20/0x40/0x80/0x100 */
#define W_FLAGS_FALLBACK (0x396u | 0x20u | 0x40u | 0x80u | 0x100u)
#define W_MESHES_MAX 64u

/* ---- the seam's guest halves (set by hot_a_native.c before each unit) ---- */
int (*nrw_walk_guest_prepare)(nrw_unit_info *info);   /* 1 = the entry is instanced and current, LTM synced */
uint32_t (*nrw_walk_guest_node)(void);                /* runs the guest node of this unit, its result */

/* ---- why a unit went to the guest ---------------------------------------- */
enum {
    WHY_UNMAPPED, WHY_NOT_ATOMIC, WHY_CALLBACK, WHY_PIPELINE, WHY_TABLE, WHY_EMPTY, WHY_MORPH, WHY_LOCKED,
    WHY_SKIN_CPU, WHY_SWCLIP, WHY_FLAGS, WHY_CURSOR, WHY_MESHES, WHY_PREBUILT, WHY_VTYPE, WHY_BONES,
    WHY_PREPARE, WHY_HOOK, WHY_NESTED, WHY_WORLD_DRAW, WHY_N
};
static const char *const nrw_why_names[WHY_N] = {
    "unmapped", "not_atomic", "callback", "pipeline", "table", "empty", "morph", "locked",
    "skin_cpu", "swclip", "flags", "cursor", "meshes", "prebuilt", "vtype", "bones",
    "prepare", "hook", "nested", "world_draw"
};
/* counters (cumulative; PERF NRW_WALK). *_skin: the skinned share of the one before. */
enum {
    C_UNITS, C_CLASSIFIED, C_PLAN_GUEST, C_LIVE, C_LIVE_SKIN, C_COMPARED, C_CMP_EQUAL, C_CMP_EQUAL_SKIN, C_CMP_MISMATCH,
    C_CMP_MISMATCH_SKIN, C_CMP_DECLINED, C_NATIVE_FALLBACK, C_NATIVE_FALLBACK_SKIN, C_FAILED, C_LATE, C_PAIR_BREAKS,
    C_PAIR_HELD, C_PAIR_FULL, C_N
};
static const char *const nrw_count_names[C_N] = {
    "units", "classified", "plan_guest", "live", "live_skin", "compared", "cmp_equal", "cmp_equal_skin", "cmp_mismatch",
    "cmp_mismatch_skin", "cmp_declined", "native_fallback", "native_fallback_skin", "failed", "late", "pair_breaks",
    "pair_held", "pair_full"
};
/* one-off lines (pair breaks, late units, native fallbacks, failed commits):
 * the first NRW_WALK_LINES of each kind, then counted only (memory card) */
#define NRW_WALK_LINES 16u
enum { L_PAIR, L_LATE, L_FALLBACK, L_FAILED, L_N };
static struct {
    uint64_t count[C_N], why[WHY_N];
    int last_why, depth, world_draw;
    uint64_t reports;
    uint32_t lines[L_N];
    nrw_unit_info info;
    nrw_lightset ls;
} W = { .last_why = -1, .world_draw = -1 };
static nrw_unit nrw_walk_u;   /* ~14 KB: static (nrw.h) */
#define NO(r) do { W.last_why = (r); W.why[(r)]++; return NRW_FALLBACK; } while (0)
static int nrw_walk_line(int kind){ return W.lines[kind] < NRW_WALK_LINES ? (int)++W.lines[kind] : 0; }
const char *nrw_walk_why(void);   /* the last unit's fallback rule (below; tests too) */

/* Fable s3b (world_draw_native.c, ux0:data/sho_native/world_draw.txt "1"):
 * unlit static atomics of the main scene go to the Vita renderer inside the
 * guest T[8], which no native unit reproduces. While it is on every unit stays
 * guest (classify: why world_draw). Read once, as wd_enabled reads it (absent
 * or unreadable: off). nrw_walk_set_world_draw: tests. */
#ifndef NRW_WORLD_DRAW_PATH
#define NRW_WORLD_DRAW_PATH "ux0:data/sho_native/world_draw.txt"
#endif
void nrw_walk_set_world_draw(int on){ W.world_draw = on ? 1 : 0; }
static int nrw_walk_world_draw(void){
    if (W.world_draw < 0) {
        W.world_draw = 0;
        FILE *f = fopen(NRW_WORLD_DRAW_PATH, "r");
        if (f) { int v; if (fscanf(f, "%d", &v) == 1) W.world_draw = v != 0; fclose(f); }
        if (W.world_draw) fprintf(stderr, "NRW WALK world_draw on: every unit stays guest\n");
    }
    return W.world_draw;
}

/* ---- guest reads (R1: psp_mem_read_ptr only) ----------------------------- */
static const uint8_t *rp(uint32_t a, uint32_t n){ return a ? (const uint8_t *)psp_mem_read_ptr(a, n) : NULL; }
static uint32_t ld32(const uint8_t *p){ uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t ld16(const uint8_t *p){ uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t rd32(uint32_t a){ const uint8_t *p = rp(a, 4); return p ? ld32(p) : 0u; }

/* ---- the resource entry's meshes (pure) ------------------------------------ */
/* resEntry: +30 u16 mesh count, +32 meshes of 32 bytes (+0 prebuilt GE list,
 * +4 material, +8 bounds, +12 prim, +16 vtype, +20 count, +24 indices,
 * +28 vertices). 0 or a WHY_* (+1). */
static int nrw_walk_meshes(const nrw_unit_info *info){
    const uint32_t entry = info->res_entry, skinned = info->kind & NRW_K_SKINNED;
    const uint8_t *e = rp(entry, 32);
    if (!e) return WHY_UNMAPPED + 1;
    const uint32_t count = ld16(e + 30);
    if (!count || count > W_MESHES_MAX) return WHY_MESHES + 1;
    const uint8_t *ms = rp(entry + 32u, count * 32u);
    if (!ms) return WHY_UNMAPPED + 1;
    if (ld32(ms)) return WHY_PREBUILT + 1;   /* resource+32: prebuilt GE lists (0896B728's other branch) */
    const uint32_t high = rd32(info->geometry + rd32(W_GEO_EXT)) >> 28;
    const uint8_t *map = NULL; uint32_t runs = 0;
    if (skinned) {
        const uint32_t skin = rd32(info->geometry + rd32(W_SKIN_EXT));
        const uint8_t *s = rp(skin, 0x48);
        if (!s) return WHY_BONES + 1;
        map = rp(ld32(s + 0x40), count * 2u); runs = ld32(s + 0x44);
        if (!map || !runs) return WHY_BONES + 1;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *m = ms + 32u * i;
        const uint32_t prim = ld32(m + 12), vtype = ld32(m + 16), n = ld32(m + 20), verts = ld32(m + 28);
        if (prim > 7u || !n || n > 0xFFFFu || !verts) return WHY_VTYPE + 1;
        if (vtype >> 24 || vtype & 0x800000u || (vtype >> 18 & 7u) || (vtype >> 11 & 3u) == 3u || !(vtype >> 7 & 3u)) return WHY_VTYPE + 1;
        if (!skinned && (vtype >> 9 & 3u)) return WHY_VTYPE + 1;   /* weights in a static mesh */
        /* frustum-classified static atomics: only what N2 draws whole (rw189
         * gpu_clip); other formats go through the CPU clipper 08971324 */
        if (!skinned && (high & 4u) && !(vtype == 0x1FFu && (prim == 3u || prim == 4u))) return WHY_SWCLIP + 1;
        if (skinned) {   /* the bone runs of mesh i (089534A8): at most 8 bones per draw */
            const uint32_t first = (map[2u * i] & 0x7Fu) * 2u, nruns = map[2u * i + 1u];
            const uint8_t *r = nruns ? rp(runs + first, nruns * 2u) : NULL;
            if (nruns && !r) return WHY_BONES + 1;
            uint32_t bones = 0;
            for (uint32_t k = 0; k < nruns; k++) bones += r[2u * k + 1u];
            if (bones > 8u) return WHY_BONES + 1;
        }
    }
    return 0;
}

/* ---- classify ------------------------------------------------------------------ */
int nrw_walk_classify(uint32_t node, uint32_t object, nrw_unit_info *out){
    memset(out, 0, sizeof *out);
    out->node = node; out->object = out->atomic = object;
    if (nrw_walk_world_draw()) NO(WHY_WORLD_DRAW);
    /* the atomic: +0 type, +4 frame, +24 geometry, +72 render callback, +108 pipeline */
    const uint8_t *a = rp(object, 112);
    if (!a) NO(WHY_UNMAPPED);
    if (a[0] != 1u) NO(WHY_NOT_ATOMIC);
    const uint32_t frame = ld32(a + 4), geometry = ld32(a + 24), render = ld32(a + 72);
    uint32_t pipeline = ld32(a + 108);
    /* nrw1d device run: the game sets 088E0B3C on almost every atomic (1.2 M units, all
     * "callback"). It runs the material animation 088DFA74, sets render state 0x14 and
     * calls 088E0A20 -> the saved callback *089F5448 (0895A32C) -> this node; transparents
     * are queued by 088E0400 and reach the node later the same way. The node sees the
     * state those leave, as the guest does, so 088E0B3C is fine when its saved callback
     * is the default one. */
    if (render != W_RENDER && !(render == W_GAME_RENDER && rd32(W_GAME_SAVED) == W_RENDER)) NO(WHY_CALLBACK);
    if (!pipeline) pipeline = rd32(rd32(W_ENGINE) + rd32(W_DEFAULT_PIPE) + 0x3Cu);
    if (!pipeline || rd32(pipeline + 8u) != node) NO(WHY_PIPELINE);
    const uint8_t *t = rp(rd32(node + 0x14u), 36);
    if (!t) NO(WHY_TABLE);
    for (unsigned i = 0; i < 9; i++) out->table[i] = ld32(t + 4u * i);
    const uint32_t *T = out->table;
    int skinned;
    if (T[0] == T_INSTANCE && (T[6] == 0 || T[6] == T_LIGHTABLE) && T[8] == T_RENDER) skinned = 0;
    else if (T[0] == T_SKIN_INSTANCE && T[6] == T_SKIN_LIGHTABLE && T[8] == T_SKIN_RENDER) {
        const uint32_t saved = rd32(W_SKIN_T6);
        if (saved && saved != T_LIGHTABLE) NO(WHY_TABLE);
        skinned = 1;
    } else NO(WHY_TABLE);   /* MatFX (08951FFC), the 08966F50 / 0896EDF4 variants, game nodes */
    if (T[7] && T[7] != T_LIGHTS) NO(WHY_TABLE);
    /* the geometry: +8 flags, +12 u16 locked, +20 meshes, +24 morph targets, +84 header, +88 entry */
    const uint8_t *g = rp(geometry, 92);
    if (!g) NO(WHY_UNMAPPED);
    const uint32_t gflags = ld32(g + 8), locked = ld16(g + 12), header = ld32(g + 84), entry = ld32(g + 88);
    const int32_t meshes = (int32_t)ld32(g + 20), morphs = (int32_t)ld32(g + 24);
    const uint8_t *h = rp(header, 8);
    if (meshes <= 0 || !h || !ld16(h + 4)) NO(WHY_EMPTY);   /* the node returns 1 at once: nothing to win */
    if (morphs > 1) NO(WHY_MORPH);                         /* T[6] interpolates (0896C234) */
    const uint32_t high = rd32(geometry + rd32(W_GEO_EXT)) >> 28;
    if (skinned && !(high & 2u)) NO(WHY_SKIN_CPU);          /* 08952FFC: vertices through GE memory */
    if (!skinned && (high & 8u)) NO(WHY_SWCLIP);
    const uint32_t rwflags = rd32(W_FLAGS);
    if (rwflags & 0x396u) NO(WHY_FLAGS);
    if (rwflags & W_FLAGS_FALLBACK) NO(WHY_CURSOR);
    if (rd32(W_CURSOR)) NO(WHY_CURSOR);                     /* a batch record producer is open */
    const uint8_t *f = rp(frame, 0xA4);
    if (!f || !rp(ld32(f + 0xA0), 4)) NO(WHY_UNMAPPED);
    out->geometry = geometry; out->header = header; out->frame = frame; out->pipeline = pipeline;
    out->geometry_flags = gflags; out->resource = header;
    out->kind = (skinned ? NRW_K_SKINNED : NRW_K_STATIC) | (T[7] ? NRW_K_LIGHTS : 0u);
    memcpy(out->ltm, f + 0x50, sizeof out->ltm);   /* final after nrw_walk_prepare (LTM sync) */
    out->ltm_keep = ld32(f + 0x5C) & 0x20000u;
    /* an entry the node will use as it is: its checks now, before any side effect */
    const uint8_t *e = rp(entry, 32);
    if (e && !(gflags & 0x10000u) && ((gflags & 0x1000000u) || ld16(e + 28) == ld16(h + 6))) {
        if (locked & 0xFFEu) NO(WHY_LOCKED);   /* T[6] would call the reinstance callback */
        out->res_entry = entry;
        const int r = nrw_walk_meshes(out);
        if (r) NO(r - 1);
    }
    W.count[C_CLASSIFIED]++;
    return NRW_DONE;
}

/* ---- prepare ------------------------------------------------------------------- */
int nrw_walk_prepare(nrw_unit_info *info){
    if (!nrw_walk_guest_prepare) NO(WHY_HOOK);
    if (!nrw_walk_guest_prepare(info)) NO(WHY_PREPARE);
    /* re-read what the guest half may have changed */
    const uint8_t *g = rp(info->geometry, 92), *f = rp(info->frame, 0xA4);
    if (!g || !f) NO(WHY_UNMAPPED);
    const uint8_t *root = rp(ld32(f + 0xA0), 4);
    info->geometry_flags = ld32(g + 8);
    info->res_entry = ld32(g + 88);
    if (!info->res_entry || (info->geometry_flags & 0x10000u) || !root || (root[3] & 1u)) NO(WHY_PREPARE);
    if (ld16(g + 12) & 0xFFEu) NO(WHY_LOCKED);
    memcpy(info->ltm, f + 0x50, sizeof info->ltm);
    info->ltm_keep = ld32(f + 0x5C) & 0x20000u;
    const int r = nrw_walk_meshes(info);
    if (r) NO(r - 1);
    return NRW_DONE;
}

/* ---- the pair rule ------------------------------------------------------------- */
#define NRW_PAIRS 4096u
#define NRW_PAIR_PROBE 16u
typedef struct { uint32_t atomic, frame1; uint8_t plan, broken; uint16_t native; } nrw_pair;
static nrw_pair nrw_pairs[NRW_PAIRS];
static uint32_t nrw_frame1(void){ return (uint32_t)nrw_cmp_counters()->frames + 1u; }
/* The atomic's slot. A slot of an earlier frame that is not broken holds
 * nothing any more and is taken over; broken ones stay for the session. */
static nrw_pair *nrw_pair_at(uint32_t atomic, uint32_t frame1){
    nrw_pair *take = NULL;
    for (uint32_t k = 0, i = (atomic * 2654435761u) >> 20; k < NRW_PAIR_PROBE; k++, i = (i + 1u) & (NRW_PAIRS - 1u)) {
        nrw_pair *p = &nrw_pairs[i];
        if (p->atomic == atomic) return p;
        if (!take && (!p->atomic || (!p->broken && p->frame1 != frame1))) take = p;
    }
    if (take) { memset(take, 0, sizeof *take); take->atomic = atomic; }
    return take;
}
/* this sight of the atomic can not go native */
static void nrw_pair_fail(nrw_pair *p){
    if (p->native && !p->broken) {
        p->broken = 1; W.count[C_PAIR_BREAKS]++;
        if (nrw_walk_line(L_PAIR))
            fprintf(stderr, "NRW WALK PAIR atomic=%08X broken (native earlier this frame, guest now; why=%s frame=%u): guest for the session\n",
                    (unsigned)p->atomic, nrw_walk_why(), (unsigned)p->frame1 - 1u);
    }
    p->plan = NRW_PLAN_GUEST;
}
static int nrw_pair_plan(nrw_pair *p, uint32_t frame1, int ok, const nrw_unit_info *info){
    if (!p) { W.count[C_PAIR_FULL]++; return NRW_PLAN_GUEST; }
    if (p->broken) { W.count[C_PAIR_HELD]++; return NRW_PLAN_GUEST; }
    if (p->frame1 != frame1) {   /* the first sight this frame decides */
        p->frame1 = frame1; p->native = 0;
        p->plan = (uint8_t)(ok ? nrw_plan(info->kind, info->resource) : NRW_PLAN_GUEST);
        return p->plan;
    }
    if (p->plan == NRW_PLAN_GUEST) { if (ok) W.count[C_PAIR_HELD]++; return NRW_PLAN_GUEST; }
    if (!ok) { nrw_pair_fail(p); return NRW_PLAN_GUEST; }
    return p->plan;
}

/* ---- the node's own effects as declared exits ------------------------------------ */
/* The 4 bytes at addr as they will be after the unit's declared writes so far. */
static uint32_t nrw_walk_peek(const nrw_unit *u, uint32_t addr){
    uint8_t b[4]; const uint8_t *g = rp(addr, 4);
    if (g) memcpy(b, g, 4); else memset(b, 0, 4);
    for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        for (uint32_t k = 0; k < 4; k++)
            if (addr + k >= w->addr && addr + k - w->addr < w->bytes) b[k] = u->exit.data[w->off + (addr + k - w->addr)];
    }
    uint32_t v; memcpy(&v, b, 4); return v;
}
/* hot_push_ltm: top' = top + 64, *top' = *top x LTM (column 3 = 0 0 0 1), the
 * dirty bit, the LTM rows in M000 (v[0..3], v[32..35], v[64..67], v[96..99]). */
static int nrw_walk_push(nrw_unit *u, const nrw_unit_info *info){
    const uint32_t index = nrw_walk_peek(u, W_MS);
    if (index > 3u) return 0;
    const uint32_t slot = W_MS + 4u + 4u * index, top = nrw_walk_peek(u, slot), dirty = nrw_walk_peek(u, W_MS + 0x14u) | 1u << (index & 31u);
    const uint8_t *fp = rp(top & ~15u, 64);
    if (!fp) return 0;
    a1_matrix from, m, to;
    memcpy(&from, fp, sizeof from); memcpy(&m, info->ltm, sizeof m);
    m.word[3] = m.word[7] = m.word[11] = 0; m.word[15] = 0x3F800000u;
    a1_product(&to, &from, &m);
    const uint32_t next = top + 64u;
    int ok = nrw_exit_guest(u, next & ~15u, &to, sizeof to, NRW_C_FLOAT);
    ok &= nrw_exit_guest(u, slot, &next, 4, NRW_C_EXACT);
    ok &= nrw_exit_guest(u, W_MS + 0x14u, &dirty, 4, NRW_C_EXACT);
    for (uint32_t row = 0; row < 4; row++)
        ok &= nrw_exit_cpu(u, (uint32_t)(offsetof(psp_cpu_state, v) + sizeof(float) * 32u * row), &m.word[4u * row], 16, NRW_C_EXACT);
    return ok;
}
/* hot_pop (0898A8EC) after T[8]: the top back by 64, the dirty bit */
static int nrw_walk_pop(nrw_unit *u){
    const uint32_t index = nrw_walk_peek(u, W_MS);
    if (index > 3u) return 0;
    const uint32_t slot = W_MS + 4u + 4u * index, top = nrw_walk_peek(u, slot) - 64u, dirty = nrw_walk_peek(u, W_MS + 0x14u) | 1u << (index & 31u);
    return nrw_exit_guest(u, slot, &top, 4, NRW_C_EXACT) & nrw_exit_guest(u, W_MS + 0x14u, &dirty, 4, NRW_C_EXACT);
}
/* The native unit: NRW_DONE when complete (exits and records), else
 * NRW_FALLBACK; u->emitted tells whether a record was emitted before it. */
static int nrw_walk_native(nrw_unit *u, const nrw_unit_info *info){
    const nrw_lightset *ls = NULL;
    if (info->kind & NRW_K_LIGHTS) {   /* T[7] 0896E3E0 */
        if (nrw_lights_gather(info, &W.ls) != NRW_DONE || nrw_lights_apply(u, &W.ls) != NRW_DONE) return NRW_FALLBACK;
        ls = &W.ls;
    }
    if (!info->ltm_keep && !nrw_walk_push(u, info)) return NRW_FALLBACK;
    const int st = (info->kind & NRW_K_SKINNED) ? nrw_skin_render(u, info, ls) : nrw_static_render(u, info, ls);
    if (st != NRW_DONE) return NRW_FALLBACK;
    if (!info->ltm_keep && !nrw_walk_pop(u)) return NRW_FALLBACK;
    return u->exit.overflow ? NRW_FALLBACK : NRW_DONE;
}

/* ---- the seam ------------------------------------------------------------------------ */
/* A unit a package declined after classify and prepare took it (why=none: the
 * package's own rule; the first ones only, with what locates the object). */
static void nrw_walk_fallback_line(const nrw_unit_info *info, const nrw_unit *u){
    if (!nrw_walk_line(L_FALLBACK)) return;
    const uint8_t *e = rp(info->res_entry, 32);
    fprintf(stderr, "NRW WALK FALLBACK atomic=%08X resource=%08X entry=%08X kind=%02X meshes=%u gflags=%08X rwflags=%08X why=%s exits=%u/%u overflow=%u\n",
            (unsigned)info->atomic, (unsigned)info->resource, (unsigned)info->res_entry, (unsigned)info->kind, e ? (unsigned)ld16(e + 30) : 0u,
            (unsigned)info->geometry_flags, (unsigned)rd32(W_FLAGS), nrw_walk_why(), (unsigned)u->exit.nw, (unsigned)u->exit.nc, (unsigned)u->exit.overflow);
}
static int nrw_walk_live(nrw_unit_info *info, nrw_pair *p, uint32_t *result){
    if (nrw_walk_prepare(info) != NRW_DONE) { nrw_pair_fail(p); return NRW_FALLBACK; }
    const nrw_ids ids = { info->atomic, info->resource, 0, 0, 0, { 0 } };
    nrw_unit *u = &nrw_walk_u;
    nrw_unit_open(u, info->kind, &ids, NRW_PLAN_LIVE);
    const int st = nrw_walk_native(u, info);
    const int skin = (info->kind & NRW_K_SKINNED) != 0;
    if (st == NRW_DONE) {
        nrw_unit_commit(u);
        p->native++; W.count[C_LIVE]++; W.count[C_LIVE_SKIN] += (uint64_t)skin; *result = 1;
        if (u->failed) {   /* a draw ngu could not record (list full), or a package's late exit: complete, but say so */
            W.count[C_FAILED]++;
            if (nrw_walk_line(L_FAILED))
                fprintf(stderr, "NRW WALK FAILED atomic=%08X resource=%08X kind=%02X emitted=%u gated=%u failed=%u overflow=%u\n", (unsigned)info->atomic,
                        (unsigned)info->resource, (unsigned)info->kind, (unsigned)u->emitted, (unsigned)u->gated, (unsigned)u->failed, (unsigned)u->exit.overflow);
        }
        return NRW_DONE;
    }
    if (!u->emitted) {
        nrw_walk_fallback_line(info, u);
        nrw_pair_fail(p); W.count[C_NATIVE_FALLBACK]++; W.count[C_NATIVE_FALLBACK_SKIN] += (uint64_t)skin; return NRW_FALLBACK;
    }
    /* R2 broken by a package: records are in the list and cannot be taken
     * back, the exits are incomplete. Neither the guest (it would draw twice)
     * nor a partial commit (a matrix stack without its pop); the resource goes
     * to the guest from the next frame on. */
    W.count[C_LATE]++; p->native++;
    nrw_blacklist_add(info->resource);
    if (nrw_walk_line(L_LATE))
        fprintf(stderr, "NRW WALK LATE atomic=%08X resource=%08X kind=%02X emitted=%u overflow=%u: blacklisted\n",
                (unsigned)info->atomic, (unsigned)info->resource, (unsigned)info->kind, (unsigned)u->emitted, (unsigned)u->exit.overflow);
    *result = 1;
    return NRW_DONE;
}
static int nrw_walk_compare(nrw_unit_info *info, nrw_pair *p, uint32_t *result){
    if (!nrw_walk_guest_node) { W.why[WHY_HOOK]++; W.last_why = WHY_HOOK; nrw_pair_fail(p); return NRW_FALLBACK; }
    if (nrw_walk_prepare(info) != NRW_DONE) { nrw_pair_fail(p); return NRW_FALLBACK; }
    const nrw_ids ids = { info->atomic, info->resource, 0, 0, 0, { 0 } };
    nrw_unit *u = &nrw_walk_u;
    if (!nrw_cmp_open(u, info->kind, &ids)) { *result = nrw_walk_guest_node(); W.count[C_CMP_DECLINED]++; return NRW_DONE; }
    const int st = nrw_walk_native(u, info);
    const int skin = (info->kind & NRW_K_SKINNED) != 0;
    const int go = nrw_cmp_native_done(u, st);
    *result = nrw_walk_guest_node();   /* the guest is shown */
    if (st == NRW_DONE) p->native++;
    else { nrw_walk_fallback_line(info, u); nrw_pair_fail(p); W.count[C_NATIVE_FALLBACK]++; W.count[C_NATIVE_FALLBACK_SKIN] += (uint64_t)skin; }
    if (go) {
        W.count[C_COMPARED]++;
        if (nrw_cmp_close(u)) { W.count[C_CMP_MISMATCH]++; W.count[C_CMP_MISMATCH_SKIN] += (uint64_t)skin; }
        else { W.count[C_CMP_EQUAL]++; W.count[C_CMP_EQUAL_SKIN] += (uint64_t)skin; }
    } else W.count[C_CMP_DECLINED]++;
    return NRW_DONE;
}
int nrw_walk_atomic(uint32_t node, uint32_t object, uint32_t *result){
    if (!nrw_mode()) return NRW_FALLBACK;
    if (W.depth) { W.why[WHY_NESTED]++; W.last_why = WHY_NESTED; return NRW_FALLBACK; }   /* inside a compared guest node (R8) */
    W.count[C_UNITS]++; W.last_why = -1;
    nrw_unit_info *info = &W.info;
    const int ok = nrw_walk_classify(node, object, info) == NRW_DONE;
    const uint32_t frame1 = nrw_frame1();
    nrw_pair *p = nrw_pair_at(object, frame1);
    const int plan = nrw_pair_plan(p, frame1, ok, info);
    if (plan == NRW_PLAN_GUEST) { W.count[C_PLAN_GUEST]++; return NRW_FALLBACK; }
    W.depth = 1;
    const int rc = plan == NRW_PLAN_LIVE ? nrw_walk_live(info, p, result) : nrw_walk_compare(info, p, result);
    W.depth = 0;
    return rc;
}

/* ---- reports ----------------------------------------------------------------------- */
void nrw_walk_report(void){
    char line[1536]; int n = snprintf(line, sizeof line, "PERF NRW_WALK");
    for (unsigned i = 0; i < C_N && n < (int)sizeof line - 40; i++)
        n += snprintf(line + n, sizeof line - (size_t)n, " %s=%llu", nrw_count_names[i], (unsigned long long)W.count[i]);
    n += snprintf(line + n, sizeof line - (size_t)n, " why:");
    for (unsigned i = 0; i < WHY_N && n < (int)sizeof line - 40; i++)
        if (W.why[i]) n += snprintf(line + n, sizeof line - (size_t)n, " %s=%llu", nrw_why_names[i], (unsigned long long)W.why[i]);
    fprintf(stderr, "%s\n", line);
}
/* From the scene pass seam (world_scene_native.c), any number of times a
 * frame: a PERF NRW_WALK line after each PERF NRW_CMP report. */
void nrw_walk_frame(void){
    if (!nrw_mode()) return;
    const uint64_t r = nrw_cmp_counters()->reports;
    if (r != W.reports) { W.reports = r; nrw_walk_report(); }
}
/* host tests */
uint64_t nrw_walk_count(const char *name){
    for (unsigned i = 0; i < C_N; i++) if (!strcmp(name, nrw_count_names[i])) return W.count[i];
    for (unsigned i = 0; i < WHY_N; i++) if (!strcmp(name, nrw_why_names[i])) return W.why[i];
    return ~0ull;
}
const char *nrw_walk_why(void){ return W.last_why >= 0 && W.last_why < WHY_N ? nrw_why_names[W.last_why] : "none"; }
const nrw_unit *nrw_walk_unit(void){ return &nrw_walk_u; }   /* the last unit (its exits: the e2e test's FLOAT ranges) */
