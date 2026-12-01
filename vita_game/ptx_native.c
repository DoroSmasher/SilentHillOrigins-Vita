/* s1 (Fable, 2026-11-02): the game's particle system (Climax "ParticleX",
 * ClimaxP1*) as a Vita subsystem.
 *
 * The game keeps effects as trees of ClimaxP1ChainItem ("items"); each item
 * owns one ParticleSet. Every frame a ParticleX_Handle (count +4, entries +8,
 * root item at entry+4) was updated by 088F1E24 (-> 088F1A6C per item ->
 * 088F12E0 Update -> 088EC734 schedule, 088F11EC allocation, five emitter
 * shapes 088ECBD0/088ECEB8/088ED31C/088ED77C/088EDD68, 088EC8C0 particle
 * initialisation, 088EE0EC integration with 088EE638 field cache) and drawn,
 * object by object in the sorted transparent list 088E1034, by 088F3124 ->
 * 088F3050 -> 088F2838 (camera-facing quads through RenderWare Im3D, the
 * driver's GE words, the guest libgu). Particles lived in guest blocks of a
 * 320 x 8 pool (088F0EAC).
 *
 * Here the particles and the emission schedule live in host memory (a table
 * keyed by the ParticleSet's address; 48-byte particles, at most 64 a set as
 * in the game). The boundary with the game:
 *   088F1E24 handle update (f12 emission dt, f13 simulation dt, a0 handle)
 *   088F1F10 handle prime  (f12 time, a0 handle)
 *   088F3124 render one object's item tree (a0 object), at its place in the
 *            sorted list: quads built here (GE space), one NGU_REC_PTX batch
 *            per set (ptx_batch.h) for the particle pass ngx_ptx.inc (own
 *            programs, fog in the shader, resident textures, depth-tested
 *            against the main depth; the death smoke accumulated and
 *            subtracted once). vrw52, SHO_VRW=1 (the Vita RenderWare driver):
 *            the same quads in world space go to the boundary's
 *            vrw_game_ptx_draw (vrw_game_im3d.inc), which draws them as
 *            088F2838 did: its render states, RenderWare Im3D (ptx_batch.h)
 *   088EC5A8 ParticleSet initialise (a0 emitter def, a1 particle def, a2 set,
 *            a3 keep particles): an event, the set's schedule restarts
 *   088F1138 ParticleSet destroy: an event (the original body then frees it)
 * None of the per-emitter guest code runs any more (old-entry counters in
 * the PERF line). Read from the game at the boundary: the item tree and its
 * definitions (assets, immutable), frame matrices (RwFrameGetLTM's data; a
 * dirty hierarchy is synced by the game's own sync 08979EB8 first), the
 * camera frame, the material's raster and blend mode, the emitting flag
 * (+0x50, set by Start/StopEmissions), and once the game's static tables:
 * the 256-entry sine table 089F0C00, the noise table 089F1000, gravity
 * 089F5698 and the default direction 089F5688. Runtime A/B (s1b):
 * ux0:data/sho_native/ptx.txt "0" runs the game's own system (sho_ptx_on), read once at boot. Written back: the item's time (+0x12C), the set's
 * live count (+8) and start time (+4), which the game may read.
 *
 * Behaviour follows the REA reading of the functions above (semantics, not
 * their instruction order). Deliberate differences: only the fields the
 * game's cache fills (every other one) act; fab45's P36 drag rule for long
 * frames is kept; the game's rand() and noise walk are the subsystem's own.
 *
 * PTX-MC (2026-11-20, fx_mc/ptx_mc.h): the handle update is reentrant for
 * different handles, so fx_mc.c runs it on CPU0..CPU2 in its phase X:
 *  - the generator is per set: each ParticleSet carries its own noise walk
 *    (three indices) and xorshift state. Its initialise (088EC5A8, game thread)
 *    takes them from the spawn cursor (R1..R3, ptx_seed below), which then
 *    moves on; a set the update meets before any initialise starts from a
 *    hash of its address. One set alone draws exactly the sequence the single
 *    global walk gave it before (tests/ptx_native_test.c, cursor at 0); with
 *    several sets each draws a contiguous walk of its own instead of its share
 *    of one interleaved walk: the same values and distribution, an order
 *    that no longer depends on which handle ran first;
 *  - the 320-block pool count is taken and given back atomically;
 *  - a worker never creates a set or allocates (sho_ptx_mc_prepare does that
 *    on CPU0 first), never calls the game (a dirty frame root outside the
 *    effect's clone sends the handle to the serial path), never writes
 *    sho_prof_fn or the PERF counters (its own sho_ptx_mc_stats, merged on
 *    CPU0). The serial entry sho_ptx_update_handle is the same code with the
 *    game's sync allowed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <psp2/kernel/processmgr.h>
#include "n1_words.h"
#include "ngu_calls.h"
#include "ptx_batch.h"
#include "fx_mc/ptx_mc.h"

extern volatile uint32_t sho_prof_fn;

/* ---- guest reads at the boundary ---------------------------------------- */
static inline uint32_t *gwp(uint32_t a){ return psp_mem_ptr(a & 0x3FFFFFFFu, 4); }
static inline void gmark(uint32_t a){ psp_mem_mark_write(a & 0x3FFFFFFFu, 4); }
static inline uint32_t gw(uint32_t a){ const uint32_t *p = gwp(a); return p ? *p : 0; }
static inline float gf(uint32_t a){ const uint32_t v = gw(a); float f; memcpy(&f, &v, 4); return f; }
static inline uint8_t gb(uint32_t a){ const uint8_t *p = psp_mem_ptr(a & 0x3FFFFFFFu, 1); return p ? *p : 0; }
static inline void gwf(uint32_t a, float v){ uint32_t w; memcpy(&w, &v, 4); uint32_t *p = gwp(a); if (p) { *p = w; gmark(a); } }
static inline void gww(uint32_t a, uint32_t v){ uint32_t *p = gwp(a); if (p && *p != v) { *p = v; gmark(a); } }
static inline int32_t ptx_trunc(float f){ return (f >= -2147483648.0f && f < 2147483648.0f) ? (int32_t)f : 0x7FFFFFFF; }
static uint32_t ptx_guest(uint32_t fn, uint32_t a0){
    const uint32_t owner = sho_prof_fn;
    const uint32_t r = psp_call_guest(fn, &a0, 1);
    sho_prof_fn = owner;
    return r;
}

/* ---- the game's tables, imported once ----------------------------------- */
static float T_sin[256], T_noise[256], G_gravity[3], G_default_dir[3], T_noise3_max;   /* PTX-MC: the largest rnd3() */
/* RenderWare plugin offsets, registered at boot: read where used. */
#define P_set_plugin gw(0x089F56C0u)
#define P_material_plugin gw(0x089F54B0u)
static int ptx_imported;
static void ptx_import(void){
    if (ptx_imported) return;
    const float *s = psp_mem_ptr(0x089F0C00u, 1024), *n = psp_mem_ptr(0x089F1000u, 1024);
    if (!s || !n) return;
    memcpy(T_sin, s, sizeof T_sin); memcpy(T_noise, n, sizeof T_noise);
    for (int i = 0; i < 3; i++) { G_gravity[i] = gf(0x089F5698u + 4u * i); G_default_dir[i] = gf(0x089F5688u + 4u * i); }
    float mx = 0.0f; for (int i = 0; i < 256; i++) if (T_noise[i] > mx) mx = T_noise[i];
    T_noise3_max = 3.0f * mx;
    ptx_imported = 1;
    fprintf(stderr, "PTX tables sin[64]=%g noise[0]=%g gravity=%g,%g,%g plugin=%X/%X\n", (double)T_sin[64], (double)T_noise[0],
            (double)G_gravity[0], (double)G_gravity[1], (double)G_gravity[2], (unsigned)P_set_plugin, (unsigned)P_material_plugin);
}
/* The game's angle lookups: 256 steps a turn, of |x|. */
static inline unsigned ptx_ai(float x){ return (unsigned)ptx_trunc(fabsf(x) * 40.743664f); }
static inline float S_(float x){ return T_sin[ptx_ai(x) & 255u]; }
static inline float C_(float x){ return T_sin[(ptx_ai(x) + 192u) & 255u]; }
/* Noise: three walking indices into the noise table, as the game draws it
 * (its own indices: the game's 089F1400.. stay with its other users), and a
 * xorshift for the game's rand(). PTX-MC: one generator per set. */
typedef struct { unsigned r1, r2, r3; uint32_t seed; } ptx_rng;
static inline float rnd3(ptx_rng *g){
    g->r1 = (g->r1 + 1u) & 255u; g->r2 = (g->r2 + 9u) & 255u; g->r3 = (g->r3 + 27u) & 255u;
    return T_noise[g->r1] + T_noise[g->r2] + T_noise[g->r3];
}
static inline uint32_t xorshift(uint32_t x){ x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static inline uint32_t irand(ptx_rng *g){ g->seed = xorshift(g->seed); return g->seed >> 1; }
/* The spawn cursor (game thread only): a set's generator at its initialise.
 * It moves by (1, 53, 107) and one xorshift step, off the walk's own (1, 9,
 * 27) line, so two sets started one after the other draw different walks,
 * not one walk shifted by a draw. */
static unsigned R1, R2, R3;
static uint32_t ptx_seed = 0x2545F491u;
static void rng_from_cursor(ptx_rng *g){
    g->r1 = R1; g->r2 = R2; g->r3 = R3; g->seed = ptx_seed;
    R1 = (R1 + 1u) & 255u; R2 = (R2 + 53u) & 255u; R3 = (R3 + 107u) & 255u; ptx_seed = xorshift(ptx_seed);
}
/* A set first met by an update or prime (no initialise seen): from its address,
 * the same whichever thread or handle order meets it. */
static void rng_from_address(ptx_rng *g, uint32_t e){
    uint32_t h = e * 0x9E3779B1u; h ^= h >> 15; h *= 0x85EBCA77u; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    g->r1 = h & 255u; g->r2 = (h >> 8) & 255u; g->r3 = (h >> 16) & 255u; g->seed = (h ^ 0x2545F491u) | 1u;
}

/* ---- RenderWare matrices (right +0, up +16, at +32, pos +48) ------------- */
typedef struct { float m[16]; } ptx_mat;
static const ptx_mat ptx_identity = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
static inline void xform(float *o, const float *p, const ptx_mat *M){
    const float *m = M->m, x = p[0], y = p[1], z = p[2];
    o[0] = x * m[0] + y * m[4] + z * m[8] + m[12]; o[1] = x * m[1] + y * m[5] + z * m[9] + m[13]; o[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
}
static inline void rotv(float *o, const float *p, const ptx_mat *M){
    const float *m = M->m, x = p[0], y = p[1], z = p[2];
    o[0] = x * m[0] + y * m[4] + z * m[8]; o[1] = x * m[1] + y * m[5] + z * m[9]; o[2] = x * m[2] + y * m[6] + z * m[10];
}
static void invert(ptx_mat *o, const ptx_mat *M){
    const float *m = M->m;
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float A = e * i - f * h, B = f * g - d * i, C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(fabsf(det) > 1e-20f)) { *o = ptx_identity; return; }
    const float k = 1.0f / det;
    float *r = o->m;
    r[0] = A * k; r[1] = (c * h - b * i) * k; r[2] = (b * f - c * e) * k; r[3] = 0;
    r[4] = B * k; r[5] = (a * i - c * g) * k; r[6] = (c * d - a * f) * k; r[7] = 0;
    r[8] = C * k; r[9] = (b * g - a * h) * k; r[10] = (a * e - b * d) * k; r[11] = 0;
    const float tx = m[12], ty = m[13], tz = m[14];
    r[12] = -(tx * r[0] + ty * r[4] + tz * r[8]); r[13] = -(tx * r[1] + ty * r[5] + tz * r[9]); r[14] = -(tx * r[2] + ty * r[6] + tz * r[10]); r[15] = 1;
}
static void load_mat(ptx_mat *o, uint32_t a){ const float *p = psp_mem_ptr(a, 64); if (p) memcpy(o->m, p, 64); else *o = ptx_identity; }
/* The update's context: its counters, and whether it runs on a job (no set
 * creation, no allocation, no frame sync outside its own clone). */
typedef struct { sho_ptx_mc_stats *st; int worker; } ptx_ctx;
static uint64_t ptx_frame_syncs;
/* ---- the frame hierarchy's world matrices (REA 08979EB8 / 08979E28), native.
 * RwFrame: +3 flags (1 root dirty, 4 this frame's LTM stale), +4 parent,
 * +0x10 modelling matrix, +0x50 LTM, +0x98 first child, +0x9C next sibling.
 * A dirty root: its LTM = its modelling matrix when stale; every descendant
 * whose own or an ancestor's bit 4 is set: LTM = modelling x parent LTM
 * (RwMatrixMultiply 08991D30: affine, flags word = l & r), bit 4 cleared; the
 * root's bits 0 and 2 cleared. The dirty frame list is not touched (the game's
 * sync does not either). */
static void ltm_mul(uint8_t *out, const uint8_t *l, const uint8_t *r){
    float a[16], b[16], d[16];
    memcpy(a, l, 64); memcpy(b, r, 64);
    for (unsigned row = 0; row < 4; row++)
        for (unsigned k = 0; k < 3; k++) {
            const float v = (a[row * 4] * b[k] + a[row * 4 + 1] * b[4 + k]) + a[row * 4 + 2] * b[8 + k];
            d[row * 4 + k] = row == 3 ? v + b[12 + k] : v;
        }
    uint32_t fl, fr; memcpy(&fl, &a[3], 4); memcpy(&fr, &b[3], 4); fl &= fr;
    d[7] = d[11] = 0.0f; d[15] = 1.0f; memcpy(&d[3], &fl, 4);
    memcpy(out, d, 64);
}
static void frame_sync_children(uint32_t fa, uint32_t inherited, unsigned depth){
    for (unsigned guard = 0; fa && guard < 256u && depth < 64u; guard++) {
        uint8_t *f = psp_mem_ptr(fa, 0xA4u);
        if (!f) return;
        const uint32_t flags = inherited | f[3];
        if (flags & 4u) {
            uint32_t parent; memcpy(&parent, f + 4, 4);
            const uint8_t *pp = parent ? psp_mem_ptr(parent, 0xA4u) : NULL;
            if (pp) { ltm_mul(f + 0x50, f + 0x10, pp + 0x50); psp_mem_mark_write(fa + 0x50u, 64); }
            f[3] &= 0xFBu; psp_mem_mark_write(fa + 3u, 1);
        }
        uint32_t child, next; memcpy(&child, f + 0x98, 4); memcpy(&next, f + 0x9C, 4);
        frame_sync_children(child, flags, depth + 1u);
        fa = next;
    }
}
static void frame_sync(uint32_t roota){
    uint8_t *r = psp_mem_ptr(roota, 0xA4u);
    if (!r) return;
    const uint8_t flags = r[3];
    if (flags & 4u) { memcpy(r + 0x50, r + 0x10, 64); psp_mem_mark_write(roota + 0x50u, 64); }
    uint32_t child; memcpy(&child, r + 0x98, 4);
    frame_sync_children(child, flags, 0);
    r[3] = flags & 0xFAu; psp_mem_mark_write(roota + 3u, 1);
}
/* A frame's world matrix (RwFrameGetLTM 08976CA0: a dirty hierarchy synced
 * first). On a job the scan made sure every read root is the slot's clone
 * (fx_mc synced it in X) or clean; one dirty anyway is read as it stands and
 * counted (a job never writes another slot's frames). */
static int frame_ltm(ptx_ctx *c, ptx_mat *o, uint32_t frame){
    if (!frame) { *o = ptx_identity; return 0; }
    const uint32_t root = gw(frame + 0xA0u);
    if (root && (gb(root + 3u) & 1u)) {
        if (c->worker) c->st->stale++;
        else { frame_sync(root); ptx_frame_syncs++; }
    }
    load_mat(o, frame + 0x50u);
    return 1;
}
static inline void normalize(float *v){
    const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) { const float k = 1.0f / l; v[0] *= k; v[1] *= k; v[2] *= k; }
}

/* ---- host state ------------------------------------------------------------ */
typedef struct { float pos[3], size, vel[3], age, life, key, cell, rot; } ptx_particle;
_Static_assert(sizeof(ptx_particle) == 48, "particle");
#define PTX_MAX 64          /* the game's cap per set (088F11EC) */
#define PTX_POOL_BLOCKS 320 /* the game's pool: 320 blocks of 8 (088F0EAC) */
typedef struct {
    uint32_t guest;                     /* the ParticleSet; 0: free slot */
    int count, cap, idle, valid;        /* valid: updated once (render's local check) */
    float time, next, interval, last, rate, rate_rand, life_base, life_rand, acc;
    ptx_particle *p;
    ptx_rng rng;                        /* PTX-MC: the set's own generator */
} ptx_set;
#define PTX_SLOTS 2048u
static ptx_set ptx_sets[PTX_SLOTS];
static unsigned ptx_nsets;
static unsigned ptx_blocks_used;   /* PTX-MC: atomic (jobs on CPU0..CPU2 take and give back blocks) */
static int pool_take(void){
    unsigned u = __atomic_load_n(&ptx_blocks_used, __ATOMIC_RELAXED);
    while (u < PTX_POOL_BLOCKS)
        if (__atomic_compare_exchange_n(&ptx_blocks_used, &u, u + 1u, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return 1;
    return 0;
}
static void pool_give(unsigned blocks){ if (blocks) __atomic_fetch_sub(&ptx_blocks_used, blocks, __ATOMIC_RELAXED); }
static inline unsigned ptx_hash(uint32_t a){ return (a >> 2) * 2654435761u >> 21; }   /* 11 bits */
static ptx_set *set_find(uint32_t e){
    for (unsigned i = ptx_hash(e), k = 0; k < PTX_SLOTS; k++, i = (i + 1u) & (PTX_SLOTS - 1u)) {
        if (ptx_sets[i].guest == e) return &ptx_sets[i];
        if (!ptx_sets[i].guest) return NULL;
    }
    return NULL;
}
static uint64_t ptx_table_full;
static ptx_set *set_get(uint32_t e){
    ptx_set *s = set_find(e);
    if (s || !e) return s;
    if (ptx_nsets >= PTX_SLOTS * 3u / 4u) { ptx_table_full++; return NULL; }
    for (unsigned i = ptx_hash(e);; i = (i + 1u) & (PTX_SLOTS - 1u))
        if (!ptx_sets[i].guest) {
            memset(&ptx_sets[i], 0, sizeof ptx_sets[i]); ptx_sets[i].guest = e; ptx_sets[i].rate = 1.0f; ptx_nsets++;
            rng_from_address(&ptx_sets[i].rng, e);
            return &ptx_sets[i];
        }
}
/* 088F0FD0: the particles and their blocks go back to the pool. keep: a job
 * keeps the (host) buffer, it may not free; the set's destroy frees it. */
static void set_clear(ptx_set *s, int keep){
    pool_give((unsigned)s->cap / 8u);
    s->cap = s->count = 0;
    if (!keep) { free(s->p); s->p = NULL; }
}
static void set_remove(ptx_set *s){   /* linear probing: shift the cluster back */
    set_clear(s, 0);
    unsigned i = (unsigned)(s - ptx_sets);
    ptx_sets[i].guest = 0; ptx_nsets--;
    for (unsigned j = (i + 1u) & (PTX_SLOTS - 1u); ptx_sets[j].guest; j = (j + 1u) & (PTX_SLOTS - 1u)) {
        const unsigned h = ptx_hash(ptx_sets[j].guest);
        if (((j - h) & (PTX_SLOTS - 1u)) >= ((j - i) & (PTX_SLOTS - 1u))) { ptx_sets[i] = ptx_sets[j]; ptx_sets[j].guest = 0; ptx_sets[j].p = NULL; i = j; }
    }
}

#ifdef SHO_BENCH
/* Bench stand (sho_bench_io.c bench_fx): live particle sets and particles. */
void sho_ptx_bench_counts(unsigned *sets, unsigned *particles){
    unsigned live = 0;
    for (unsigned i = 0; i < PTX_SLOTS; i++) if (ptx_sets[i].guest) live += (unsigned)ptx_sets[i].count;
    *sets = ptx_nsets; *particles = live;
}
/* rec1: the generator state for the F2 recorder (sho_rec_sim.c FX_TICK): xorshift seed, noise indices.
 * PTX-MC: the spawn cursor (it moves at each set initialise; the draws are the sets' own). */
void sho_ptx_bench_rng(uint32_t out[4]){ out[0] = ptx_seed; out[1] = R1; out[2] = R2; out[3] = R3; }
#endif
/* ---- statistics (PERF PTX every ~10 s) ----------------------------------- */
uint32_t sho_ptx_on = 1;   /* the routed wrappers test it (prepare_ptx_native.py) */
uint64_t sho_ptx_old_calls[16];   /* guest entries that should not run any more (prepare_ptx_native.py) */
static uint64_t st_updates, st_items, st_sims, st_spawned, st_renders, st_draws, st_quads, st_prime, st_init, st_destroy, st_us_update, st_us_render, st_draw_fail;
static uint64_t st_mc_updates, st_mc_us, st_stale, st_missing, st_pool_full;   /* PTX-MC: job updates (merged on CPU0) */
static void ptx_report(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    if (!next) { next = now + 10000000u; return; }
    next = now + 10000000u;
    unsigned live = 0;
    for (unsigned i = 0; i < PTX_SLOTS; i++) if (ptx_sets[i].guest) live += (unsigned)ptx_sets[i].count;
    fprintf(stderr, "PERF PTX updates=%llu items=%llu sims=%llu spawned=%llu renders=%llu draws=%llu quads=%llu prime=%llu init=%llu destroy=%llu "
            "sets=%u particles=%u blocks=%u/%u update_us=%llu render_us=%llu draw_fail=%llu syncs=%llu full=%llu "
            "old 088F12E0=%llu 088EE0EC=%llu 088F2838=%llu 088EC734=%llu 088F11EC=%llu 088F3050=%llu 088F1A6C=%llu 088EC8C0=%llu 08863AF0=%llu 0886432C=%llu 0886490C=%llu native=%u "
            "mc_updates=%llu mc_us=%llu stale=%llu missing=%llu pool_full=%llu\n",
            (unsigned long long)st_updates, (unsigned long long)st_items, (unsigned long long)st_sims, (unsigned long long)st_spawned,
            (unsigned long long)st_renders, (unsigned long long)st_draws, (unsigned long long)st_quads, (unsigned long long)st_prime,
            (unsigned long long)st_init, (unsigned long long)st_destroy, ptx_nsets, live, ptx_blocks_used, PTX_POOL_BLOCKS,
            (unsigned long long)st_us_update, (unsigned long long)st_us_render, (unsigned long long)st_draw_fail,
            (unsigned long long)ptx_frame_syncs, (unsigned long long)ptx_table_full,
            (unsigned long long)sho_ptx_old_calls[0], (unsigned long long)sho_ptx_old_calls[1], (unsigned long long)sho_ptx_old_calls[2],
            (unsigned long long)sho_ptx_old_calls[3], (unsigned long long)sho_ptx_old_calls[4], (unsigned long long)sho_ptx_old_calls[5],
            (unsigned long long)sho_ptx_old_calls[6], (unsigned long long)sho_ptx_old_calls[7], (unsigned long long)sho_ptx_old_calls[8],
            (unsigned long long)sho_ptx_old_calls[9], (unsigned long long)sho_ptx_old_calls[10], (unsigned)sho_ptx_on,
            (unsigned long long)st_mc_updates, (unsigned long long)st_mc_us, (unsigned long long)st_stale, (unsigned long long)st_missing,
            (unsigned long long)st_pool_full);
    st_updates = st_items = st_sims = st_spawned = st_renders = st_draws = st_quads = st_prime = st_init = st_destroy = st_us_update = st_us_render = st_draw_fail = 0;
    st_mc_updates = st_mc_us = st_stale = st_missing = st_pool_full = 0;
    ptx_frame_syncs = 0;
}

/* ---- the item and its definitions ----------------------------------------- */
typedef struct {
    uint32_t item, set, edef, pdef;
    int local;   /* particles in the space of the item's atomic frame */
} ptx_item;
static int item_load(ptx_item *it, uint32_t item){
    it->item = item; it->set = gw(item);
    const uint32_t defs = gw(gw(item + 4u) + 8u);
    it->edef = gw(defs + gw(item + 8u) * 4u); it->pdef = gw(defs + gw(item + 12u) * 4u);
    if (!it->set || !it->edef || !it->pdef) return 0;
    it->local = gb(it->pdef + 0x14u) != 0;
    return 1;
}
static inline uint32_t item_emitter_frame(uint32_t item){ const uint32_t h = gw(item + 0x1Cu); return h ? gw(h + 4u) : 0; }
static inline uint32_t item_atomic_frame(uint32_t item){ const uint32_t h = gw(item + 0x20u); return h ? gw(h + 4u) : 0; }
/* The emitter key in force at the item's time (24 keys a second). */
static uint32_t emitter_key(uint32_t edef, float item_time, int32_t *raw){
    const int32_t nk = (int32_t)gw(edef + 0x10u), k = ptx_trunc(item_time * 24.0f);
    if (raw) *raw = k;
    return gw(gw(edef + 0x18u) + (uint32_t)((k < 0 || k > nk - 1) ? nk - 1 : k) * 4u);
}
static uint32_t particle_key(uint32_t pdef, float key){
    const int32_t nk = (int32_t)gw(pdef + 0x2Cu); int32_t k = ptx_trunc(key);
    if (k < 0 || k > nk - 1) k = nk - 1;
    return gw(gw(pdef + 0x34u) + (uint32_t)k * 4u);
}

/* ---- the emission schedule (088EC5A8 initialise, 088EC734 update) -------- */
static void schedule_rest(ptx_set *s, uint32_t key){
    const float rr = gf(key + 0x28u);
    s->rate_rand = rr >= 1.0f ? rr : 0.0f;
    s->life_base = gf(key + 0x2Cu) * (1.0f / 24.0f); s->life_rand = gf(key + 0x30u) * (1.0f / 24.0f);
}
static void schedule_update(ptx_set *s, uint32_t edef, float item_time){
    int32_t k; const uint32_t key = emitter_key(edef, item_time, &k);
    if (!key) return;
    const float rate = gf(key + 0x24u);
    if (rate >= 1.0f) { s->rate = rate; s->interval = 0.0f; s->next = s->time; }
    else {
        s->rate = 1.0f;
        if (rate < 0.001f) {
            const int32_t to = (int32_t)gw(key + 0x34u);
            if (to == -1) { s->rate = 0.0f; s->interval = (float)(int32_t)gw(edef + 0x10u) * (1.0f / 24.0f); s->next = s->last + s->interval; }
            else { s->last = s->time; s->interval = (float)(to - k) * (1.0f / 24.0f); s->next = s->time + s->interval; }
        } else { s->interval = (1.0f / rate) * (1.0f / 24.0f); s->next = s->last + s->interval; }
    }
    schedule_rest(s, key);
}
static void schedule_initialise(ptx_set *s, uint32_t edef){
    s->time = s->next = s->last = 0.0f;
    const int32_t nk = (int32_t)gw(edef + 0x10u);
    const uint32_t key = gw(gw(edef + 0x18u) + (uint32_t)(nk - 1 < 0 ? nk - 1 : 0) * 4u);
    if (!key) return;
    const float rate = gf(key + 0x24u);
    if (rate >= 1.0f) { s->rate = rate; s->interval = 0.0f; }
    else {
        s->rate = 1.0f;
        if (rate < 0.001f) {
            const int32_t to = (int32_t)gw(key + 0x34u);
            if (to == -1) { s->rate = 0.0f; s->interval = (float)nk * (1.0f / 24.0f); }
            else { s->last = s->time; s->interval = (float)to * (1.0f / 24.0f); s->next = s->time + s->interval; }
        } else { s->interval = (1.0f / rate) * (1.0f / 24.0f); s->next = s->last + s->interval; }
    }
    schedule_rest(s, key);
}

/* ---- allocation (088F11EC): blocks of 8 from the shared pool, 64 a set ---- */
static int set_alloc(ptx_ctx *c, ptx_set *s, int n){
    while (s->cap - s->count < n && s->cap < PTX_MAX) {
        if (!s->p && (c->worker || !(s->p = malloc(PTX_MAX * sizeof *s->p)))) { c->st->missing += c->worker; break; }
        if (!pool_take()) { c->st->pool_full++; break; }
        s->cap += 8;
    }
    if (n > s->cap - s->count) n = s->cap - s->count;
    return n > 0 ? n : 0;
}

/* ---- emitter shapes: position (world) and unit direction of new particles -- */
/* 088EC360: two unit vectors across n */
static void basis(const float *n, float *t1, float *t2){
    t2[0] = 0.0f; t2[1] = n[2]; t2[2] = -n[1];
    t1[0] = n[1]; t1[1] = -n[0]; t1[2] = 0.0f;
    const float l2 = t2[0] * t2[0] + t2[1] * t2[1] + t2[2] * t2[2], l1 = t1[0] * t1[0] + t1[1] * t1[1] + t1[2] * t1[2];
    if (l2 < l1) { normalize(t1); t2[0] = t1[1] * n[2] - t1[2] * n[1]; t2[1] = t1[2] * n[0] - t1[0] * n[2]; t2[2] = t1[0] * n[1] - t1[1] * n[0]; }
    else { normalize(t2); t1[0] = t2[1] * n[2] - t2[2] * n[1]; t1[1] = t2[2] * n[0] - t2[0] * n[2]; t1[2] = t2[0] * n[1] - t2[1] * n[0]; }
}
/* A cone of half-angle cone/2 degrees around n (088ED77C / 088EDD68). */
static void cone_dir(ptx_rng *g, float *v, const float *n, float cone){
    float t1[3], t2[3]; basis(n, t1, t2);
    const float a = cone * 0.5f * 0.0174f * rnd3(g), b = rnd3(g) * 6.283f;
    const float sa = S_(a), ca = C_(a), cb = C_(b), sb = S_(b);
    for (int i = 0; i < 3; i++) v[i] = n[i] * sa + t2[i] * (ca * cb) + t1[i] * (ca * sb);
}
static void emit_shape(ptx_ctx *c, const ptx_item *it, ptx_set *s, ptx_particle *p, int n, const ptx_mat *E){
    ptx_rng *const g = &s->rng;
    const uint32_t type = gw(it->edef);
    const uint32_t key = emitter_key(it->edef, gf(it->item + 0x12Cu), NULL);
    const float cone = gf(key);
    for (int i = 0; i < n; i++, p++) {
        switch (type) {
        case 1: {   /* 088ECEB8 sphere */
            const float r1 = rnd3(g), b = rnd3(g) * 6.283f, rad = gf(key + 0x38u) + rnd3(g) * (gf(key + 0x3Cu) - gf(key + 0x38u));
            const float a = cone * 0.5f * 0.0174f * r1;
            float l[3] = { rad * S_(r1 * 3.142f), rad * S_(a - 1.5707964f) * S_(b - 1.5707964f), rad * S_(a - 1.5707964f) * S_(b) };
            xform(p->pos, l, E);
            p->vel[0] = S_(a); p->vel[1] = C_(a) * C_(b); p->vel[2] = S_(b) * C_(a);
            break; }
        case 2: {   /* 088ED31C torus */
            const float r1 = rnd3(g), u = r1 * 6.283f, w = rnd3(g) * 6.283f;
            const float R = gf(key + 0x38u), rad = gf(key + 0x3Cu) + rnd3(g) * (gf(key + 0x40u) - gf(key + 0x3Cu));
            float l[3] = { R * S_(u - 1.5707964f) + rad * S_(w), rad * S_(w - 1.5707964f), R * S_(u) + rad * S_(w) };
            xform(p->pos, l, E);
            const float a = cone * 0.5f * 0.0174f * r1;
            p->vel[0] = S_(a); p->vel[1] = C_(a) * C_(w); p->vel[2] = S_(w) * C_(a);
            break; }
        case 3: {   /* 088ED77C mesh vertices: position and normal of a random vertex */
            const uint32_t nv = gw(it->edef + 0x30u);
            const float *v = nv ? psp_mem_ptr(gw(it->edef + 0x34u) + (irand(g) % nv) * 0x18u, 0x18) : NULL;
            float nrm[3] = { 0, 1, 0 };
            if (v) { xform(p->pos, v, E); memcpy(nrm, v + 3, 12); } else { p->pos[0] = E->m[12]; p->pos[1] = E->m[13]; p->pos[2] = E->m[14]; }
            cone_dir(g, p->vel, nrm, cone);
            break; }
        case 4: {   /* 088EDD68 / 088EDB54: from a random particle of the parent item */
            float dir[3] = { G_default_dir[0], G_default_dir[1], G_default_dir[2] };
            p->pos[0] = E->m[12]; p->pos[1] = E->m[13]; p->pos[2] = E->m[14];
            const uint32_t parent = gw(it->item + 0x18u);
            ptx_item pi;
            if (parent && item_load(&pi, parent)) {
                ptx_set *ps = set_find(pi.set);
                if (ps && ps->count > 0) {
                    const ptx_particle *q = &ps->p[irand(g) % (uint32_t)ps->count];
                    if (q->vel[0] * q->vel[0] + q->vel[1] * q->vel[1] + q->vel[2] * q->vel[2] >= 0.0001f) { memcpy(dir, q->vel, 12); normalize(dir); }
                    if (pi.local) { ptx_mat M; frame_ltm(c, &M, item_atomic_frame(parent)); xform(p->pos, q->pos, &M); rotv(dir, dir, &M); }
                    else memcpy(p->pos, q->pos, 12);
                }
            }
            ptx_mat F; load_mat(&F, item_emitter_frame(it->item) + 0x10u);   /* the emitter frame's own matrix, as 088EF4E8 */
            rotv(dir, dir, &F);
            cone_dir(g, p->vel, dir, cone);
            break; }
        default: {  /* 088ECBD0 point (shape 0; the game left other types unset) */
            const float a = cone * 0.5f * 0.0174f * rnd3(g), b = rnd3(g) * 6.283f;
            p->pos[0] = E->m[12]; p->pos[1] = E->m[13]; p->pos[2] = E->m[14];
            p->vel[0] = S_(a); p->vel[1] = C_(a) * C_(b); p->vel[2] = S_(b) * C_(a);
            break; }
        }
    }
    (void)s;
}
/* 088EC8C0: speed, size, spin, atlas cell and life of new particles. */
static void emit_init(const ptx_item *it, ptx_set *s, ptx_particle *p, int n, const ptx_mat *E, const ptx_mat *Linv){
    const uint32_t key = emitter_key(it->edef, gf(it->item + 0x12Cu), NULL);
    const float scale = gf(it->item + 0x130u);
    const float sp = gf(key + 0x0Cu), spr = gf(key + 0x10u), sz = gf(key + 0x14u), szr = gf(key + 0x18u);
    const float rot = gf(key + 0x1Cu), rotr = gf(key + 0x20u), cell = gf(key + 4u), cellr = gf(key + 8u);
    for (int i = 0; i < n; i++, p++) {
        const float r = rnd3(&s->rng), speed = sp + spr * r;
        float v[3] = { p->vel[0] * speed, p->vel[1] * speed, p->vel[2] * speed };
        rotv(p->vel, v, E);
        if (it->local) { float q[3]; xform(q, p->pos, Linv); memcpy(p->pos, q, 12); rotv(q, p->vel, Linv); memcpy(p->vel, q, 12); }
        p->size = (sz + szr * r) * scale;
        p->age = 0.0f; p->key = 0.0f;
        p->rot = (rot + rotr * r) * 0.0174f;
        p->cell = cell + r * cellr;
        p->life = s->life_base + rnd3(&s->rng) * s->life_rand;
    }
}

/* ---- force fields of the item (088EE638 cache, 088EE778 / 088EE830) ------ */
typedef struct { uint32_t type, def; ptx_mat M, Minv; } ptx_field;
#define PTX_FIELDS 8
static int load_fields(ptx_ctx *c, const ptx_item *it, ptx_field *f){
    const uint32_t cache = gw(it->item + 0x24u);
    if (!cache) return 0;
    const int32_t nf = (int32_t)gw(cache + 108u);
    const uint32_t arr = gw(cache + 112u), list = gw(gw(it->edef + 40u) + 28u);
    int n = 0;
    for (int32_t i = 0; i < nf && n < PTX_FIELDS; i += 2) {   /* the game's cache walks every other field */
        const uint32_t F = gw(list + 8u * (uint32_t)i + 4u);
        if (!F) continue;
        f[n].type = gw(F); f[n].def = F;
        frame_ltm(c, &f[n].M, gw(gw(arr + 80u * (uint32_t)i + 4u) + 4u));
        invert(&f[n].Minv, &f[n].M);
        n++;
    }
    return n;
}
/* out keeps its value where the field gives no force: the game's force
 * buffer then still holds the last force it computed (the previous particle's,
 * already turned into the set's space), which is added again. */
static void field_force(const ptx_field *f, const float *pl, int32_t key, float *out){
    if (f->type != 6 && f->type != 7) return;
    const int32_t nk = (int32_t)gw(f->def + 0x10u);
    const uint32_t k = gw(f->def + 0x14u) + (uint32_t)((key < 0 || key > nk - 1) ? nk - 1 : key) * 16u;
    const float d2 = pl[0] * pl[0] + pl[1] * pl[1] + pl[2] * pl[2], R = gf(k + 4u);
    if (!(R > d2)) return;
    const float s = (R - d2) * gf(k + 12u) * gf(k + 8u);
    if (f->type == 6) { out[0] = -(pl[0] * s); out[1] = -(pl[1] * s); out[2] = -(pl[2] * s); }
    else { out[0] = -(pl[2] * s); out[1] = 0.0f; out[2] = pl[0] * s; }
}

/* ---- one ParticleSet a frame (088F12E0) ------------------------------------ */
static void simulate(ptx_ctx *c, const ptx_item *it, ptx_set *s, float dt, const ptx_mat *L, const ptx_mat *Linv){
    float g[3] = { G_gravity[0], G_gravity[1], G_gravity[2] };
    if (it->local) rotv(g, G_gravity, Linv);
    ptx_field fields[PTX_FIELDS];
    const int nf = load_fields(c, it, fields);
    const float field_scale = dt * 100.0f, age_step = dt * 24.0f;
    float force[3] = { 0, 0, 0 };
    int live = 0;
    for (int i = 0; i < s->count; i++) {
        ptx_particle p = s->p[i];
        if (!(p.age < p.life)) continue;
        p.age += dt;
        const uint32_t key = particle_key(it->pdef, p.key);
        const float step = dt * gf(key + 0x14u), gs = gf(key + 0x18u) * step;
        /* the field key: the game reads it from the old slot, already advanced
         * only while no particle has died before this one in the pass */
        const float field_key = live == i ? p.key + age_step : p.key;
        p.key += age_step;
        p.vel[0] += g[0] * gs; p.vel[1] += g[1] * gs; p.vel[2] += g[2] * gs;
        if (nf) {
            float w[3];
            if (it->local) xform(w, p.pos, L); else memcpy(w, p.pos, 12);
            for (int j = 0; j < nf; j++) {
                float pl[3], fw[3];
                xform(pl, w, &fields[j].Minv);
                field_force(&fields[j], pl, ptx_trunc(field_key), force);
                rotv(fw, force, &fields[j].M);
                if (it->local) rotv(force, fw, Linv); else memcpy(force, fw, 12);
                p.vel[0] += field_scale * force[0]; p.vel[1] += field_scale * force[1]; p.vel[2] += field_scale * force[2];
            }
        }
        float d = 1.0f - gf(key + 0x1Cu);
        if (d < 0.0f) d = 0.0f;
        if (!(d <= 1.0f)) d = 1.0f;
        d = d * step * -24.0f;
        {   /* P36 (fab45): above 1/30 s the drag is n = 30 dt steps of the 30 FPS rule,
             * so at long frames the velocity does not flip and lift blood and smoke. */
            const float steps = dt * 30.0f;
            if (steps > 1.0f) { float b = 1.0f + d / steps; if (b < 0.0f) b = 0.0f; d = powf(b, steps) - 1.0f; } }
        p.vel[0] += p.vel[0] * d; p.vel[1] += p.vel[1] * d; p.vel[2] += p.vel[2] * d;
        p.pos[0] += p.vel[0] * step; p.pos[1] += p.vel[1] * step; p.pos[2] += p.vel[2] * step;
        /* The game's compaction moves every field but the size: after a
         * death the survivors take the sizes of the slots they move into
         * (088EE0EC never stores +12). Kept, it is part of the look. */
        const float slot_size = s->p[live].size;
        s->p[live] = p; s->p[live].size = slot_size; live++;
    }
    s->count = live;
    c->st->sims++;
}
static void set_update(ptx_ctx *c, const ptx_item *it, ptx_set *s, const float *dt){
    ptx_mat E, L, Linv; int mats = 0;
    if (s->count == 0) { if (++s->idle > 20 && s->cap) set_clear(s, c->worker); }
    else {
        s->idle = 0;
        schedule_update(s, it->edef, gf(it->item + 0x12Cu));
        frame_ltm(c, &E, item_emitter_frame(it->item)); frame_ltm(c, &L, item_atomic_frame(it->item)); invert(&Linv, &L); mats = 1;
        simulate(c, it, s, dt[1], &L, &Linv);
        s->valid = 1;
    }
    if (gb(it->set + 0x50u)) {   /* emitting (Start/StopEmissions) */
        if (!mats) { frame_ltm(c, &E, item_emitter_frame(it->item)); frame_ltm(c, &L, item_atomic_frame(it->item)); invert(&Linv, &L); }
        schedule_update(s, it->edef, gf(it->item + 0x12Cu));
        if (s->next <= s->time) {
            s->last = s->time; s->next = s->time + s->interval;
            s->acc += (s->rate + rnd3(&s->rng) * s->rate_rand) * dt[0] * 60.0f;
        }
        if (s->acc >= 1.0f) {
            const int n = set_alloc(c, s, ptx_trunc(s->acc));
            s->acc -= (float)n;
            if (n) {
                ptx_particle *p = s->p + s->count;
                memset(p, 0, (size_t)n * sizeof *p);
                if (item_emitter_frame(it->item)) emit_shape(c, it, s, p, n, &E);
                emit_init(it, s, p, n, &E, &Linv);
                s->count += n; c->st->spawned += (uint32_t)n;
            }
        }
    }
    s->time += dt[1];
    gww(it->set + 8u, (uint32_t)s->count);   /* the game may ask a set whether it is empty */
}
/* ---- runtime A/B: ux0:data/sho_native/ptx.txt, "0" the game's own systems,
 * "1" (or no file) this subsystem and the cloud fields. s1c: read once at
 * boot, before the game thread runs (fab46d: an open every 2 s on the game
 * thread blocked 260-490 ms behind the log writer). ---- */
#include <stdio.h>
__attribute__((constructor)) static void ptx_ab_boot(void){
    FILE *f = fopen("ux0:data/sho_native/ptx.txt", "r");
    if (!f) return;
    int v = 1;
    if (fscanf(f, "%d", &v) == 1) sho_ptx_on = v != 0;
    fclose(f);
    fprintf(stderr, "PTX AB native=%u (ptx.txt)\n", (unsigned)sho_ptx_on);
}
/* 088F1A6C: the item's time, its set, then children +0x14, +0x10. A job only
 * finds sets (sho_ptx_mc_prepare made them on CPU0). */
static void item_tree_update(ptx_ctx *c, uint32_t item, const float *dt, int depth){
    while (item && depth < 64) {
        gwf(item + 0x12Cu, gf(item + 0x12Cu) + dt[0]);
        ptx_item it;
        if (item_load(&it, item)) {
            ptx_set *s = c->worker ? set_find(it.set) : set_get(it.set);
            if (s) set_update(c, &it, s, dt);
            else c->st->missing += (uint32_t)c->worker;
            c->st->items++;
        }
        item_tree_update(c, gw(item + 0x14u), dt, depth + 1);
        item = gw(item + 0x10u); depth++;
    }
}
static void handle_update(ptx_ctx *c, uint32_t h, float emit_dt, float sim_dt){
    float dt[2] = { emit_dt, sim_dt };
    for (int i = 0; i < 2; i++) if (dt[i] < 0.0f || dt[i] > 10.0f || dt[i] != dt[i]) dt[i] = 0.02f;
    if (ptx_imported && h) {
        const int32_t n = (int32_t)gw(h + 4u); const uint32_t e = gw(h + 8u);
        for (int32_t i = 0; i < n && i < 256; i++) item_tree_update(c, gw(e + 8u * (uint32_t)i + 4u), dt, 0);
    }
    c->st->updates++;
}
static void stats_merge(const sho_ptx_mc_stats *st){
    st_updates += st->updates; st_items += st->items; st_sims += st->sims; st_spawned += st->spawned;
    st_stale += st->stale; st_missing += st->missing; st_pool_full += st->pool_full;
}

/* ---- boundary: per-frame update and prime ---------------------------------- */
#define PTX_UPDATE_FN 0x088F1E24u
/* A2: the C entry (fx_native.c takes it when it is linked, weak there). 0: not
 * defined, fx_native calls 088F1E24 through the game as before. */
#ifndef SHO_FIX_ANIM_A2
#define SHO_FIX_ANIM_A2 1
#endif
#if !SHO_FIX_ANIM_A2
static
#endif
/* 088F1E24 with its arguments (a0 handle, f12 emission dt, f13 simulation dt) as
 * C arguments, for native callers (fx_native.c). ptx.txt "0": the game's own. */
void sho_ptx_update_handle(uint32_t h, float emit_dt, float sim_dt){
    if (!sho_ptx_on) {
        psp_cpu.f[12] = emit_dt; psp_cpu.f[13] = sim_dt;
        ptx_guest(PTX_UPDATE_FN, h);
        return;
    }
    const uint32_t owner = sho_prof_fn; sho_prof_fn = PTX_UPDATE_FN;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    ptx_import();
    sho_ptx_mc_stats st; memset(&st, 0, sizeof st);
    ptx_ctx c = { &st, 0 };
    handle_update(&c, h, emit_dt, sim_dt);
    stats_merge(&st);
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    st_us_update += t1 - t0;
    ptx_report(t1);
    sho_prof_fn = owner;
}

/* ---- PTX-MC: the handle update on a job (fx_mc/ptx_mc.h) ------------------- */
typedef struct { sho_ptx_mc_refs *refs; uint32_t own_root; float dt; int create, verdict; uint32_t parents[PTXMC_SETS]; unsigned nparents; } ptx_scan;
/* The pool blocks a set can take in this tick's update: from its accumulator, the
 * largest rate (and random part) among its emitter keys, the emission dt (set_update,
 * schedule_update); every block it lacks when dt is unknown (<= 0). One particle spare
 * for float rounding. */
static unsigned set_headroom(const ptx_set *s, uint32_t set, uint32_t edef, float dt){
    const int cap = s ? s->cap : 0, room = (PTX_MAX - cap) / 8;
    if (!room) return 0;
    if (!s || !(dt > 0.0f) || !ptx_imported) return (unsigned)room;
    if (!gb(set + 0x50u)) return 0;   /* not emitting: set_update allocates nothing */
    if (dt > 10.0f) dt = 0.02f;
    const int32_t nk = (int32_t)gw(edef + 0x10u);
    const uint32_t keys = gw(edef + 0x18u);
    float rate = 1.0f, rr = 0.0f;
    for (int32_t k = 0; k < nk && k < 4096; k++) {
        const uint32_t key = gw(keys + 4u * (uint32_t)k);
        if (!key) continue;
        const float r = gf(key + 0x24u), q = gf(key + 0x28u);
        if (r > rate) rate = r;
        if (q >= 1.0f && q > rr) rr = q;
    }
    if (!(rate < 1e6f) || !(rr < 1e6f)) return (unsigned)room;
    const float acc = s->acc + (rate + T_noise3_max * rr) * dt * 60.0f;
    if (!(acc < 1e6f)) return (unsigned)room;
    if (acc < 1.0f) return 0;
    const int need = s->count + (int)acc + 1 - cap;
    if (need <= 0) return 0;
    const int blocks = (need + 7) / 8;
    return (unsigned)(blocks < room ? blocks : room);
}
static void scan_no(ptx_scan *k){ k->verdict = PTXMC_NO; }
static void scan_warm(ptx_scan *k){ if (k->verdict == PTXMC_OK) k->verdict = PTXMC_WARM; }
static int scan_set(ptx_scan *k, uint32_t e){   /* 1: a set not listed before */
    sho_ptx_mc_refs *r = k->refs;
    for (unsigned i = 0; i < r->nsets; i++) if (r->sets[i] == e) return 0;
    if (r->nsets >= PTXMC_SETS) { scan_no(k); r->incomplete = 1; return 0; }
    r->sets[r->nsets++] = e;
    return 1;
}
/* a frame the update reads: its root is the clone's (fx_mc syncs it in X) or
 * clean now and listed (fx_mc checks that no other job writes it) */
static void scan_frame(ptx_scan *k, uint32_t frame){
    if (!frame) return;
    const uint32_t root = gw(frame + 0xA0u);
    if (!root || (k->own_root && root == k->own_root)) return;
    if (gb(root + 3u) & 1u) { scan_no(k); return; }   /* the game's sync would run: serial */
    sho_ptx_mc_refs *r = k->refs;
    for (unsigned i = 0; i < r->nroots; i++) if (r->roots[i] == root) return;
    if (r->nroots >= PTXMC_ROOTS) { scan_no(k); return; }
    r->roots[r->nroots++] = root;
}
/* item_tree_update's walk, reads only (create: CPU0, sets and buffers made) */
static void scan_tree(ptx_scan *k, uint32_t item, int depth){
    while (item && depth < 64) {   /* the whole tree even after a NO: fx_mc needs every set */
        ptx_item it;
        if (item_load(&it, item)) {
            const int first = scan_set(k, it.set);
            ptx_set *s = k->create ? set_get(it.set) : set_find(it.set);
            if (first) k->refs->headroom += set_headroom(s, it.set, it.edef, k->dt);
            if (!s) { if (k->create) scan_no(k); else scan_warm(k); }
            else if (!s->p) {
                if (!k->create) scan_warm(k);
                else if (!(s->p = malloc(PTX_MAX * sizeof *s->p))) scan_no(k);
            }
            scan_frame(k, item_emitter_frame(item)); scan_frame(k, item_atomic_frame(item));
            const uint32_t cache = gw(item + 0x24u);   /* load_fields' frames */
            if (cache) {
                const int32_t nf = (int32_t)gw(cache + 108u);
                const uint32_t arr = gw(cache + 112u), list = gw(gw(it.edef + 40u) + 28u);
                for (int32_t i = 0, n = 0; i < nf && n < PTX_FIELDS; i += 2) {
                    if (!gw(list + 8u * (uint32_t)i + 4u)) continue;
                    scan_frame(k, gw(gw(arr + 80u * (uint32_t)i + 4u) + 4u)); n++;
                }
            }
            if (gw(it.edef) == 4u) {   /* emit_shape 4 reads the parent item's set and frame */
                const uint32_t parent = gw(item + 0x18u);
                ptx_item pi;
                if (parent && item_load(&pi, parent)) {
                    if (k->nparents >= PTXMC_SETS) scan_no(k); else k->parents[k->nparents++] = pi.set;
                    if (pi.local) scan_frame(k, item_atomic_frame(parent));
                }
            }
        }
        scan_tree(k, gw(item + 0x14u), depth + 1);
        item = gw(item + 0x10u); depth++;
    }
}
static int handle_scan(uint32_t h, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs, int create){
    ptx_scan k; memset(&k, 0, sizeof k);
    k.dt = emit_dt;
    refs->nsets = refs->nroots = 0; refs->incomplete = 0; refs->headroom = 0;
    k.refs = refs; k.own_root = own_root; k.create = create; k.verdict = PTXMC_OK;
    if (!sho_ptx_on) { refs->incomplete = 1; return PTXMC_NO; }   /* the game's own system: sets unknown */
    if (!h) return PTXMC_NO;
    if (!ptx_imported && create) ptx_import();
    if (!ptx_imported) k.verdict = create ? PTXMC_NO : PTXMC_WARM;   /* the walk still lists the sets */
    const int32_t n = (int32_t)gw(h + 4u); const uint32_t e = gw(h + 8u);
    for (int32_t i = 0; i < n && i < 256; i++) scan_tree(&k, gw(e + 8u * (uint32_t)i + 4u), 0);
    for (unsigned i = 0; i < k.nparents && k.verdict != PTXMC_NO; i++) {   /* a parent set outside the handle: another job's */
        unsigned j = 0;
        while (j < refs->nsets && refs->sets[j] != k.parents[i]) j++;
        if (j == refs->nsets) scan_no(&k);
    }
    return k.verdict;
}
unsigned sho_ptx_mc_pool_free(void){ const unsigned u = __atomic_load_n(&ptx_blocks_used, __ATOMIC_RELAXED); return u < PTX_POOL_BLOCKS ? PTX_POOL_BLOCKS - u : 0u; }
int sho_ptx_mc_scan(uint32_t h, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs){ return handle_scan(h, own_root, emit_dt, refs, 0); }
int sho_ptx_mc_prepare(uint32_t h, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs){ return handle_scan(h, own_root, emit_dt, refs, 1); }
void sho_ptx_mc_update(uint32_t h, float emit_dt, float sim_dt, sho_ptx_mc_stats *st){
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    ptx_ctx c = { st, 1 };
    handle_update(&c, h, emit_dt, sim_dt);
    st->us += (uint32_t)(sceKernelGetProcessTimeWide() - t0);
}
void sho_ptx_mc_merge(const sho_ptx_mc_stats *st){
    stats_merge(st);
    st_mc_updates += st->updates; st_mc_us += st->us; st_us_update += st->us;
    ptx_report(sceKernelGetProcessTimeWide());
}
void sho_ptx_handle_update(void){   /* 088F1E24, from the game */
    sho_ptx_update_handle(psp_cpu.r[PSP_REG_A0], psp_cpu.f[12], psp_cpu.f[13]);
}
static void item_tree_prime(uint32_t item, float t, int depth){   /* 088F192C */
    while (item && depth < 64) {
        ptx_item it;
        if (item_load(&it, item)) {
            gwf(it.set + 4u, t); gwf(item + 0x12Cu, t);
            ptx_set *s = set_get(it.set);
            if (s) schedule_update(s, it.edef, t);
        }
        item_tree_prime(gw(item + 0x14u), t, depth + 1);
        item = gw(item + 0x10u); depth++;
    }
}
void sho_ptx_handle_prime(void){   /* 088F1F10 */
    const uint32_t owner = sho_prof_fn; sho_prof_fn = 0x088F1F10u;
    ptx_import();
    const float t = psp_cpu.f[12];
    const uint32_t h = psp_cpu.r[PSP_REG_A0];
    if (h) {
        const int32_t n = (int32_t)gw(h + 4u); const uint32_t e = gw(h + 8u);
        for (int32_t i = 0; i < n && i < 256; i++) item_tree_prime(gw(e + 8u * (uint32_t)i + 4u), t, 0);
    }
    st_prime++;
    sho_prof_fn = owner;
}
void sho_ptx_set_initialise(void){   /* 088EC5A8 (a0 emitter def, a1 particle def, a2 set, a3 keep) */
    const uint32_t edef = psp_cpu.r[PSP_REG_A0], e = psp_cpu.r[PSP_REG_A2], keep = psp_cpu.r[PSP_REG_A3];
    ptx_set *s = set_get(e);
    st_init++;
    if (!s) return;
    s->idle = 0; s->acc = 0.0f;
    rng_from_cursor(&s->rng);   /* PTX-MC: the set's generator */
    schedule_initialise(s, edef);
    if (!keep) { gww(e + 4u, 0); set_clear(s, 0); s->valid = 0; gww(e + 8u, 0); }
}
void sho_ptx_set_destroy(void){   /* 088F1138 (a0 set), before the game frees it */
    ptx_set *s = set_find(psp_cpu.r[PSP_REG_A0]);
    if (s) set_remove(s);
    st_destroy++;
}
/* vrw191b: the same for native callers of 088F1138 (fx_end_mc.c frees an effect atomic's
 * emitter tree itself; without this the host set outlived its guest set: pool blocks
 * never given back, a stale set for the next set at that address). */
void sho_ptx_set_forget(uint32_t set){
    ptx_set *s = set_find(set);
    if (s) set_remove(s);
    st_destroy++;
}

/* ---- drawing (088F3124 / 088F3050 / 088F2838) ----------------------------- */
/* s1b: the batch handed to the GXM pass (ptx_batch.h): header, then the quads. */
static sho_ptx_mc_stats ptx_draw_stats;   /* the render's frame lookups (game thread; its syncs count in ptx_frame_syncs) */
static struct { sho_ptx_header h; sho_ptx_vertex v[PTX_MAX * 4]; } ptx_batch;
#if SHO_VRW
/* P4 round 2 (split/scene_objects.c): while the list snapshot sets it, a set goes to it in place of the driver */
extern int (*sho_ptx_sink)(uint32_t raster, uint32_t mode, const sho_ptx_vertex *v, uint32_t quads) __attribute__((weak));
const int sho_ptx_sink_supported = 1;
#endif
static void item_draw(const ptx_item *it, ptx_set *s){
    if (it->local && !s->valid) return;   /* 088F2838: the field cache was never filled */
    const uint32_t cam = gw(gw(0x08CF8634u)), cf = gw(cam + 4u);
    const float *cr = psp_mem_ptr(cf + 0x10u, 12), *cu = psp_mem_ptr(cf + 0x20u, 12), *org = psp_mem_ptr(0x08D8B580u, 12);
    if (!cr || !cu || !org) return;
    const float R[3] = { cr[0], cr[1], cr[2] }, U[3] = { cu[0], cu[1], cu[2] }, O[3] = { org[0], org[1], org[2] };
    ptx_mat L = ptx_identity;
    if (it->local) { ptx_ctx c = { &ptx_draw_stats, 0 }; frame_ltm(&c, &L, item_atomic_frame(it->item)); }
    const int32_t cols = (int32_t)gw(it->pdef + 0x1Cu), cells = (int32_t)gw(it->pdef + 0x28u);
    const float ch = gf(it->pdef + 0x20u), cw = gf(it->pdef + 0x24u);
    if (!cols || !cells) return;
    unsigned q = 0;
    for (int i = 0; i < s->count; i++) {
        const ptx_particle *p = &s->p[i];
        const uint8_t *k = psp_mem_ptr(particle_key(it->pdef, p->key), 20);
        if (!k || k[3] < 8) continue;
        const float *kf = (const float *)k;
        const float ang = p->rot + kf[1] * 0.0174f;
        const int32_t cell = ptx_trunc(kf[4] + p->cell) % cells;
        const float sx = p->size * kf[2], sy = p->size * kf[3], c = C_(ang), sn = S_(ang);
        const float a = sx * sn + sy * c, b = sx * c - sy * sn, e = sx * sn - sy * c, f = sx * c + sy * sn;
        uint32_t colour; memcpy(&colour, k, 4);
        const float u0 = (float)(cell % cols) * cw, v0 = (float)(cell / cols) * ch, u1 = cw + u0, v1 = ch + v0;
        float w[3];
        if (it->local) xform(w, p->pos, &L); else memcpy(w, p->pos, 12);
#if SHO_VRW
        (void)O;   /* vrw52: world space, the driver's camera transforms it */
#else
        w[0] -= O[0]; w[1] -= O[1]; w[2] -= O[2];   /* GE space: world minus the camera origin */
#endif
        sho_ptx_vertex *v = &ptx_batch.v[q * 4u];
        const float ra[3] = { R[0] * a + U[0] * b, R[1] * a + U[1] * b, R[2] * a + U[2] * b };
        const float re[3] = { R[0] * e + U[0] * f, R[1] * e + U[1] * f, R[2] * e + U[2] * f };
        v[0] = (sho_ptx_vertex){ w[0] - ra[0], w[1] - ra[1], w[2] - ra[2], u0, v0, colour };
        v[1] = (sho_ptx_vertex){ w[0] + re[0], w[1] + re[1], w[2] + re[2], u1, v0, colour };
        v[2] = (sho_ptx_vertex){ w[0] + ra[0], w[1] + ra[1], w[2] + ra[2], u1, v1, colour };
        v[3] = (sho_ptx_vertex){ w[0] - re[0], w[1] - re[1], w[2] - re[2], u0, v1, colour };
        q++;
    }
    if (!q) return;
    /* The material: its texture's raster and the blend mode of the effect
     * (088EF554, 088E4630, 089F5700: 0 alpha, 1 additive, 2 subtractive). */
    const uint32_t geom = gw(gw(it->item + 0x20u) + 0x18u), mat = geom ? gw(gw(geom + 0x20u)) : 0;
    const uint32_t tex = mat ? gw(mat) : 0, raster = tex ? gw(tex) : 0;
    int mode = 1;
    if (mat) { mode = (int)gw(mat + P_material_plugin + 4u); if (mode < 0 || mode > 2) mode = 0; }
#if SHO_VRW
    /* vrw52: the driver draws the set through the boundary's Im3D (vrw_game_im3d.inc), in the
     * game's order; no GE texture words, no ngu record. P4 round 2: or the list snapshot's sink (CPU1 draws it) */
    int (*const sink)(uint32_t, uint32_t, const sho_ptx_vertex *, uint32_t) = &sho_ptx_sink ? sho_ptx_sink : NULL;
    if (sink ? sink(raster, (uint32_t)mode, ptx_batch.v, q) : vrw_game_ptx_draw(raster, (uint32_t)mode, ptx_batch.v, q)) { st_draws++; st_quads += q; }
    else st_draw_fail++;
#else
    uint32_t words[32]; unsigned nw = 0;
    if (raster) nw = n1_raster(gw, raster, words);
    ptx_batch.h = (sho_ptx_header){ raster, (uint32_t)mode, q, 0 };
    if (ngu_ptx_record(words, nw, &ptx_batch, (uint32_t)(sizeof ptx_batch.h + q * 4u * sizeof(sho_ptx_vertex)))) { st_draws++; st_quads += q; }
    else st_draw_fail++;
#endif
}
static void item_tree_draw(uint32_t item, int depth){   /* 088F3050: the item, then +0x14, then +0x10 */
    while (item && depth < 64) {
        ptx_item it;
        if (item_load(&it, item)) { ptx_set *s = set_find(it.set); if (s && s->count > 0) item_draw(&it, s); }
        item_tree_draw(gw(item + 0x14u), depth + 1);
        item = gw(item + 0x10u); depth++;
    }
}
void sho_ptx_render_object(void){   /* 088F3124 (a0 object) */
    const uint32_t owner = sho_prof_fn; sho_prof_fn = 0x088F3124u;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const uint32_t obj = psp_cpu.r[PSP_REG_A0];
    ptx_import();
    if (obj && ptx_imported) item_tree_draw(gw(obj + P_set_plugin + 4u), 0);
    st_renders++;
    st_us_render += sceKernelGetProcessTimeWide() - t0;
    sho_prof_fn = owner;
}
