/* F3: the movement world's character step as Vita C (pn_core.c), in place of
 * the engine's islands / solver / integration / sleep stages (g2_pipeline.c).
 *
 * The engine's pair rebuild (089A1FA4) still runs first: the broad phase with
 * the collision groups' masks, the present / awake sets, the woken list
 * (s+116, count s+120) and the narrow phase -- this step's contacts are in
 * the pool at s+140 (count s+144, 224 bytes each) and the links the contact
 * handlers' dispatch reads. The native step takes those contacts as they are
 * (normal +0, points +12 + 40 i with depth +24, count +172, the two sides
 * {object +180, part u16 +184} / {+188, +192}; part 0xFFFF and no body = the
 * level's mesh shape), solves and moves the bodies, and the engine's
 * dispatch hands the same contacts to the handlers as before.
 *
 * When: every world-0 step whose objects are all character capsules (one
 * part, shape type 3, body flag 2, not a trigger), with no joints, at most
 * G7_MAXB bodies, every contact side one of them or a part-less shape,
 * finite inputs; and the set of objects has not changed for G7_SETTLE steps
 * (zone loads, spawns: the engine steps first). The result is checked
 * before anything is written (finite, speed < 50 m/s, a step moves a body
 * < 0.5 m); a step that fails runs the engine instead.
 *
 * Written per moved body: the unit quaternion (from the solved rows), the
 * rows from it as the engine builds them, the matrix word 12 (3, then the
 * matrix update clears it), the position, the velocities; then the objects'
 * two update methods (g2_object_moved, under the engine's 208-byte frame)
 * and the engine's sleep rule (089A343C).
 *
 * Check: every G7_CMP_PERIOD-th eligible step (every 4th for the first 64
 * after the native step starts) runs the engine instead and the native result
 * from the same state is compared with it; a gross difference (0.5 m/s or
 * 2 cm) in G7_CMP_BAD of the last 16 checks switches the native step off for
 * the session. Log: "G7 start" when it starts in a set of objects, PERF G7
 * every 120 steps. */
#include "phys_common.h"
#include "g1_api.h"
#include "g2_api.h"
#include "pn_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#if defined(__vita__)
#include <psp2/kernel/processmgr.h>
#define G7_NOW() sceKernelGetProcessTimeWide()
#else
#define G7_NOW() 0ull
#endif

#ifndef SHO_G7_NATIVE
#define SHO_G7_NATIVE 1
#endif
#define G7_MAXB 32
#define G7_MAXM 128
#define G7_CMP_PERIOD 128u
#define G7_CMP_BAD 4
#define G7_SETTLE 30u
#define G7_LOG_STEPS 120u

/* mc (2026-11-20): the step in three parts, so the middle one can run on CPU0-2 at once.
 *   gather (CPU0, serial)  g7_read + g7_contacts: the bodies and this step's engine contacts
 *                          copied into G7.B / G7.M (plain reads, no guest calls);
 *   solve (items)          pn_step_mc: islands, then bodies, on host copies only (no guest
 *                          memory, no psp_cpu, nothing static) -- the same floats as pn_step;
 *   apply (CPU0, serial)   g7_write + g7_sleep: the bodies written back, then the game's two
 *                          update methods per moved body (guest: matrix copy + RwFrame dirty
 *                          list 08976C2C, broadphase bounds) and the sleep sets.
 * sho_jobs_run (vita_game/jobs/sho_jobs.c, the lead's) runs the items when it is linked and
 * the step has at least G7_MC_MIN_POINTS contact points (below that the fork-join costs more
 * than the solve: fights have ~6 manifolds, about 100 us of solve); else a plain loop. */
extern void sho_jobs_run(void (*fn)(void *ctx, unsigned i), void *ctx, unsigned n) __attribute__((weak));
#ifndef G7_MC_MIN_POINTS
#define G7_MC_MIN_POINTS 96
#endif
static pn_mc g7_mc;

typedef struct { uint32_t obj, body, mat, quat, vel; int moving; } g7_obj;

enum { W_JOINTS, W_COUNT, W_PARTS, W_SHAPE, W_FLAGS, W_CONTACT, W_INPUT, W_SETTLE, W_OUTPUT, W_MEMORY, W_N };
static const char *const g7_why_name[W_N] = { "joints", "count", "parts", "shape", "flags", "contact", "input", "settle", "output", "memory" };

static struct {
    int off, bad;
    int ran, nb, nm;
    g7_obj o[G7_MAXB]; pn_body B[G7_MAXB], C[G7_MAXB]; pn_manifold M[G7_MAXM];
    uint32_t set_hash; unsigned settle, since_start;
    int cmp_pending; unsigned hist, eligible;
    int snap; float sp[G7_MAXB][3], sv[G7_MAXB][3];   /* vrw160: the engine's bodies after its integration, before the game's methods */
    unsigned n_native, n_engine, n_cmp, n_gross, why[W_N], steps;
    uint64_t us; float maxv, maxp;
} G7;

static int g7_finite3(const float *v) { return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]); }
/* Safe reads: g7 walks the game's object table every step, also while a zone
 * loads and objects are half made; a word that is not a pointer must not stop
 * the game (vrw146d/147d: a pointer held text, the checked read faulted).
 * As the recorder reads (sho_rec_sim.c rd): the address must lie in the PSP's
 * RAM (cache-mirror bits ignored) and be aligned, then the ordinary read
 * (phys_map alone refused plain RAM on the Vita: vrw148d, every step
 * "memory"). Otherwise G7.bad is set, 0 is read, and the step is the
 * engine's. */
static int g7_ram(uint32_t a, uint32_t n)
{
    const uint32_t off = (a & 0x3FFFFFFFu) - 0x08000000u;   /* the PSP's 32 MB of RAM */
    return off < 0x02000000u && n <= 0x02000000u - off;
}
static uint32_t g7_r32(uint32_t a) { if ((a & 3u) || !g7_ram(a, 4)) { G7.bad = 1; return 0; } return phys_r32(a); }
static uint32_t g7_r16(uint32_t a) { if ((a & 1u) || !g7_ram(a, 2)) { G7.bad = 1; return 0; } return phys_r16(a); }
static float g7_rf(uint32_t a) { if ((a & 3u) || !g7_ram(a, 4)) { G7.bad = 1; return 0.0f; } return phys_rf(a); }
static int g7_span(uint32_t a, uint32_t n) { if ((a & 3u) || !g7_ram(a, n)) { G7.bad = 1; return 0; } return 1; }
static int g7_in_list(uint32_t s, uint32_t o)
{
    const uint32_t list = g7_r32(s + 116u), n = g7_r32(s + 120u);
    for (uint32_t k = 0; k < n && k < 4096u; k++) if (g7_r32(list + 4u * k) == o) return 1;
    return 0;
}

/* vrw161 (diagnostic): the objects that refuse the step as "shape", each logged once (at most 8): the shape, its
 * type (0xFFFF: no type table), the part's world reference against the world, the body's mass and body flags */
static void g7_shape_note(uint32_t obj, uint32_t shape, uint32_t type, uint32_t pref, uint32_t pref_world, uint32_t W,
                          uint32_t body, float mass, uint32_t bflags)
{
    static uint32_t seen[8]; static unsigned n;
    for (unsigned k = 0; k < n; k++) if (seen[k] == obj) return;
    if (n >= 8u) return;
    seen[n++] = obj;
    fprintf(stderr, "G7 SHAPE obj=%08X oflags=%08X parts=%u shape=%08X type=%04X pref=%08X pref_world=%08X world=%08X body=%08X mass=%.3f bflags=%08X\n",
            (unsigned)obj, (unsigned)g7_r32(obj + 8u), (unsigned)g7_r16(obj + 12u), (unsigned)shape, (unsigned)type, (unsigned)pref,
            (unsigned)pref_world, (unsigned)W, (unsigned)body, (double)mass, (unsigned)bflags);
    G7.bad = 0;
}
/* World 0's objects into G7.o / G7.B; the reason it can not run, or -1. */
static int g7_read(uint32_t s, uint32_t *hash)
{
    const uint32_t W = g7_r32(g7_r32(s + 112u));   /* s+112 -> the world's handle, its +0 the world (089A2A18, 089A1FA4) */
    const uint32_t G = g7_r32(W + 16u);
    /* the objects the engine steps: the present set at W+92 (W+4 words), as 089A1FA4 walks it */
    const uint32_t words = g7_r32(W + 4u), table = g7_r32(W + 80u), present = g7_r32(W + 92u);
    const uint32_t max = words * 32u;
    if (g7_r32(s + 184u)) return W_JOINTS;
    uint32_t h = 2166136261u;
    G7.nb = 0;
    for (uint32_t idx = 0; idx < max && idx < 4096u; idx++) {
        if (!(g7_r32(present + 4u * (idx >> 5)) & (1u << (idx & 31u)))) continue;
        const uint32_t obj = g7_r32(table + 4u * idx);
        if (G7.bad) return W_MEMORY;
        if (!obj) continue;
        if (G7.nb >= G7_MAXB) return W_COUNT;
        if (g7_r32(obj + 8u) & 0x20u) return W_FLAGS;          /* a trigger: links only */
        const uint32_t parts = g7_r32(obj + 16u);
        if (g7_r16(obj + 12u) != 1u || !parts) return W_PARTS;
        const uint32_t shape = g7_r32(parts), pref = g7_r32(parts + 4u);
        const uint32_t tbl = shape ? g7_r32(shape + 92u) : 0u;
        if (G7.bad) return W_MEMORY;
        if (!tbl || !pref || g7_r32(pref) != W) {
            if (!G7.bad) g7_shape_note(obj, shape, tbl ? g7_r16(tbl) : 0xFFFFu, pref, pref ? g7_r32(pref) : 0u, W, 0xFFFFFFFFu, 0.0f, 0u);
            return G7.bad ? W_MEMORY : W_SHAPE;
        }
        const uint32_t body = g7_r32(pref + 4u);
        /* vrw160: a static body (mass 0: IntroRoad's two type-5 shapes, body flag 0) may be any shape: the solver
         * takes the engine's contacts and only its (zero) inverse mass; a moving one must be the capsule with flag 2 */
        const int capsule = g7_r16(tbl) == 3u && (g7_r32(g7_r32(G + 24u) + 4u * body) & 2u);
        if (!capsule && g7_rf(g7_r32(G + 32u) + 48u * body + 12u) > 0.0f) {
            if (!G7.bad) g7_shape_note(obj, shape, g7_r16(tbl), pref, g7_r32(pref), W, body, g7_rf(g7_r32(G + 32u) + 48u * body + 12u),
                                       g7_r32(g7_r32(G + 24u) + 4u * body));
            return G7.bad ? W_MEMORY : W_SHAPE;
        }
        g7_obj *o = &G7.o[G7.nb]; pn_body *b = &G7.B[G7.nb];
        o->obj = obj; o->body = body;
        o->mat = g7_r32(G) + 64u * body; o->vel = g7_r32(G + 8u) + 32u * body; o->quat = g7_r32(G + 16u) + 16u * body;
        const uint32_t mass = g7_r32(G + 32u) + 48u * body;
        if (!g7_span(o->mat, 64) || !g7_span(o->vel, 32) || !g7_span(o->quat, 16) || !g7_span(mass, 48) || G7.bad) return W_MEMORY;
        memset(b, 0, sizeof *b);
        static const uint32_t rowoff[9] = { 0, 4, 8, 16, 20, 24, 32, 36, 40 };
        for (int k = 0; k < 9; k++) b->R[k] = g7_rf(o->mat + rowoff[k]);
        for (uint32_t k = 0; k < 3; k++) {
            b->pos[k] = g7_rf(o->mat + 48u + 4u * k);
            b->v[k] = g7_rf(o->vel + 4u * k); b->w[k] = g7_rf(o->vel + 16u + 4u * k);
        }
        const float m = g7_rf(mass + 12u);
        o->moving = m > 0.0f && g7_in_list(s, obj);
        b->inv_mass = o->moving ? 1.0f / m : 0.0f;
        static const uint32_t idiag[3] = { 0, 20, 40 };
        for (int k = 0; k < 3; k++) { const float I = g7_rf(mass + idiag[k]); b->inv_inertia[k] = o->moving && I > 0.0f ? 1.0f / I : 0.0f; }
        b->collides_level = 1;
        if (o->moving) {
            int fin = g7_finite3(b->pos) && g7_finite3(b->v) && g7_finite3(b->w) && isfinite(b->inv_mass);
            for (int k = 0; k < 9; k++) fin = fin && isfinite(b->R[k]);
            for (int k = 0; k < 3; k++) fin = fin && isfinite(b->inv_inertia[k]);
            if (!fin) return W_INPUT;
        }
        h = (h ^ obj) * 16777619u; h = (h ^ (uint32_t)o->moving) * 16777619u;
        G7.nb++;
    }
    if (G7.bad) return W_MEMORY;
    *hash = h;
    return G7.nb ? -1 : W_COUNT;
}
static int g7_index(uint32_t obj)
{
    for (int k = 0; k < G7.nb; k++) if (G7.o[k].obj == obj) return k;
    return -1;
}
/* This step's contacts of the engine (s+140, s+144) as pn manifolds. */
static int g7_contacts(uint32_t s)
{
    const uint32_t pool = g7_r32(s + 140u), n = g7_r32(s + 144u);
    G7.nm = 0;
    if (G7.bad) return W_MEMORY;
    if (n > G7_MAXM) return W_CONTACT;
    if (n && !g7_span(pool, 224u * n)) return W_MEMORY;
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t ct = pool + 224u * k;
        const uint32_t np = g7_r32(ct + 172u);
        if (np > PN_MAN_POINTS) return W_CONTACT;
        int side[2];
        for (uint32_t w = 0; w < 2; w++) {
            const uint32_t obj = g7_r32(ct + 180u + 8u * w), part = g7_r16(ct + 184u + 8u * w);
            const int i = g7_index(obj);
            if (part == 0xFFFFu && i < 0) side[w] = -1;          /* the level (a part-less shape) */
            else if (part == 0u && i >= 0) side[w] = i;
            else return W_CONTACT;                               /* anything else: not ours to solve */
        }
        if (!np || (side[0] < 0 && side[1] < 0)) continue;
        pn_manifold *m = &G7.M[G7.nm++];
        memset(m, 0, sizeof *m);
        m->a = side[0]; m->b = side[1]; m->np = (int)np;
        for (uint32_t c = 0; c < 3; c++) m->n[c] = g7_rf(ct + 4u * c);
        for (uint32_t p = 0; p < np; p++) {
            for (uint32_t c = 0; c < 3; c++) m->pt[p][c] = g7_rf(ct + 12u + 40u * p + 4u * c);
            m->depth[p] = g7_rf(ct + 24u + 40u * p);
            if (!g7_finite3(m->pt[p]) || !isfinite(m->depth[p])) return W_INPUT;
        }
        if (!g7_finite3(m->n)) return W_INPUT;
    }
    return -1;
}
/* The solved bodies are sane: finite, below 50 m/s, moved less than 0.5 m. */
static int g7_sane(const pn_body *after)
{
    for (int i = 0; i < G7.nb; i++) {
        if (!G7.o[i].moving) continue;
        const pn_body *a = &after[i], *b = &G7.B[i];
        int ok = g7_finite3(a->pos) && g7_finite3(a->v) && g7_finite3(a->w);
        for (int k = 0; k < 9; k++) ok = ok && isfinite(a->R[k]);
        if (!ok) return 0;
        float v2 = 0.0f, d2 = 0.0f;
        for (int k = 0; k < 3; k++) { v2 += a->v[k] * a->v[k]; const float d = a->pos[k] - b->pos[k]; d2 += d * d; }
        if (v2 > 2500.0f || d2 > 0.25f) return 0;
    }
    return 1;
}

/* ---- write back ---------------------------------------------------------- */
static void g7_quat_from_rows(const float *R, float q[4])
{
    /* rows right, up, at; the engine's rows from (x, y, z, w): R0 = (1-2(yy+zz), 2(xy+wz), 2(xz-wy)) ... */
    const float t = R[0] + R[4] + R[8];
    if (t > 0.0f) {
        const float s = sqrtf(t + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (R[5] - R[7]) / s; q[1] = (R[6] - R[2]) / s; q[2] = (R[1] - R[3]) / s;
    } else if (R[0] > R[4] && R[0] > R[8]) {
        const float s = sqrtf(fmaxf(1.0f + R[0] - R[4] - R[8], 1e-12f)) * 2.0f;
        q[3] = (R[5] - R[7]) / s; q[0] = 0.25f * s; q[1] = (R[1] + R[3]) / s; q[2] = (R[2] + R[6]) / s;
    } else if (R[4] > R[8]) {
        const float s = sqrtf(fmaxf(1.0f + R[4] - R[0] - R[8], 1e-12f)) * 2.0f;
        q[3] = (R[6] - R[2]) / s; q[0] = (R[1] + R[3]) / s; q[1] = 0.25f * s; q[2] = (R[5] + R[7]) / s;
    } else {
        const float s = sqrtf(fmaxf(1.0f + R[8] - R[0] - R[4], 1e-12f)) * 2.0f;
        q[3] = (R[1] - R[3]) / s; q[0] = (R[2] + R[6]) / s; q[1] = (R[5] + R[7]) / s; q[2] = 0.25f * s;
    }
    const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(l > 1e-6f)) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; return; }
    for (int k = 0; k < 4; k++) q[k] /= l;
}
static void g7_write(void)
{
    for (int i = 0; i < G7.nb; i++) {
        const g7_obj *o = &G7.o[i]; const pn_body *b = &G7.B[i];
        if (!o->moving) continue;
        float q[4]; g7_quat_from_rows(b->R, q);
        float old[4]; for (uint32_t k = 0; k < 4; k++) old[k] = phys_rf(o->quat + 4u * k);
        if (q[0] * old[0] + q[1] * old[1] + q[2] * old[2] + q[3] * old[3] < 0.0f) for (int k = 0; k < 4; k++) q[k] = -q[k];
        for (uint32_t k = 0; k < 4; k++) phys_wf(o->quat + 4u * k, q[k]);
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        const float xx = 2.0f * x * x, yy = 2.0f * y * y, zz = 2.0f * z * z, xy = 2.0f * x * y, xz = 2.0f * x * z, yz = 2.0f * y * z;
        const float wx = 2.0f * w * x, wy = 2.0f * w * y, wz = 2.0f * w * z;
        const float rows[9] = { 1.0f - (yy + zz), xy + wz, xz - wy, xy - wz, 1.0f - (zz + xx), yz + wx, xz + wy, yz - wx, 1.0f - (xx + yy) };
        static const uint32_t rowoff[9] = { 0, 4, 8, 16, 20, 24, 32, 36, 40 };
        for (int k = 0; k < 9; k++) phys_wf(o->mat + rowoff[k], rows[k]);
        phys_w32(o->mat + 12u, 3u);
        for (uint32_t k = 0; k < 3; k++) {
            phys_wf(o->mat + 48u + 4u * k, b->pos[k]);
            phys_wf(o->vel + 4u * k, b->v[k]); phys_wf(o->vel + 16u + 4u * k, b->w[k]);
        }
        g1_matrix_update(o->mat);
    }
    /* the objects' update methods (vtable 08CF8FD8 +32, +28): C since mc round 2 (g2_object_moved ->
     * pn_object_moved: part matrix, broadphase bounds), so no guest frame */
    for (int i = 0; i < G7.nb; i++) if (G7.o[i].moving) g2_object_moved(G7.o[i].obj);
}
/* The engine's sleep rule (089A343C) for the moved bodies. */
static float g7_len2(uint32_t a) { const float x = g7_rf(a), y = g7_rf(a + 4u), z = g7_rf(a + 8u); return x * x + y * y + z * z; }
static void g7_sleep(uint32_t s)
{
    float t[4];
    for (uint32_t k = 0; k < 4; k++) { const float v = g7_rf(s + 12u + 4u * k); t[k] = v * v; }
    const uint32_t G = g7_r32(g7_r32(g7_r32(s + 112u)) + 16u);
    for (int i = 0; i < G7.nb; i++) {
        const g7_obj *o = &G7.o[i];
        if (!o->moving) continue;
        const uint32_t off = o->body << 5, va = g7_r32(G + 8u) + off, xa = g7_r32(G + 64u) + off;
        const int still = (g7_r32(o->obj + 8u) & 1u) && g7_len2(va) <= t[0] && g7_len2(va + 16u) <= t[1] &&
                          g7_len2(xa) <= t[2] && g7_len2(xa + 16u) <= t[3];
        const uint32_t g = g7_r32(o->obj + 36u);
        if (G7.bad) { G7.bad = 0; continue; }   /* unreadable: left as the rebuild set it (awake) */
        g1_set_membership(g, o->obj, still ? 0u : 1u);
    }
}

/* ---- the check and the log ---------------------------------------------------- */
/* vrw160: on a check step, the engine's bodies right after its integration (g2_fast_instances), before the
 * game's update methods: the native step's result is the same point of the step (its methods run after g7_write) */
void g7_engine_integrated(void)
{
    if (!G7.cmp_pending) return;
    for (int i = 0; i < G7.nb; i++) {
        if (!G7.o[i].moving) continue;
        for (uint32_t k = 0; k < 3; k++) { G7.sv[i][k] = phys_rf(G7.o[i].vel + 4u * k); G7.sp[i][k] = phys_rf(G7.o[i].mat + 48u + 4u * k); }
    }
    G7.snap = 1;
}
static void g7_check_after(void)
{
    G7.cmp_pending = 0; G7.n_cmp++;
    const int snap = G7.snap; G7.snap = 0;
    int gross = 0;
    for (int i = 0; i < G7.nb; i++) {
        if (!G7.o[i].moving) continue;
        float dv = 0.0f, dp = 0.0f;
        for (uint32_t k = 0; k < 3; k++) {
            const float ev = snap ? G7.sv[i][k] : phys_rf(G7.o[i].vel + 4u * k), ep = snap ? G7.sp[i][k] : phys_rf(G7.o[i].mat + 48u + 4u * k);
            dv = fmaxf(dv, fabsf(ev - G7.C[i].v[k]));
            dp = fmaxf(dp, fabsf(ep - G7.C[i].pos[k]));
        }
        G7.maxv = fmaxf(G7.maxv, dv); G7.maxp = fmaxf(G7.maxp, dp);
        if (!(dv <= 0.5f && dp <= 0.02f)) gross = 1;
    }
    /* vrw160 (diagnostic): the first gross checks with every moving body: before the step (B), the engine's result
     * (memory), ours (C); obj flags, inverse mass, the contacts' count; for an offline repeat of the case */
    static unsigned dumped;
    if (gross && dumped < 6u) {
        dumped++;
        fprintf(stderr, "G7 DIFF n=%u bodies=%d contacts=%d snap=%d\n", dumped, G7.nb, G7.nm, snap);
        for (int i = 0; i < G7.nb; i++) {
            const g7_obj *o = &G7.o[i]; const pn_body *b0 = &G7.B[i], *c = &G7.C[i];
            float ev[3], ep[3];
            for (uint32_t k = 0; k < 3; k++) { ev[k] = phys_rf(o->vel + 4u * k); ep[k] = phys_rf(o->mat + 48u + 4u * k); }
            if (snap) fprintf(stderr, "G7 DIFF body=%d engine_integrated p=%.4f,%.4f,%.4f v=%.4f,%.4f,%.4f (the game's methods then: dp=%.4f,%.4f,%.4f dv=%.4f,%.4f,%.4f)\n",
                             i, (double)G7.sp[i][0], (double)G7.sp[i][1], (double)G7.sp[i][2], (double)G7.sv[i][0], (double)G7.sv[i][1], (double)G7.sv[i][2],
                             (double)(ep[0] - G7.sp[i][0]), (double)(ep[1] - G7.sp[i][1]), (double)(ep[2] - G7.sp[i][2]),
                             (double)(ev[0] - G7.sv[i][0]), (double)(ev[1] - G7.sv[i][1]), (double)(ev[2] - G7.sv[i][2]));
            fprintf(stderr, "G7 DIFF body=%d obj=%08X oflags=%08X moving=%d im=%.4f p0=%.4f,%.4f,%.4f v0=%.4f,%.4f,%.4f "
                    "eng p=%.4f,%.4f,%.4f v=%.4f,%.4f,%.4f ours p=%.4f,%.4f,%.4f v=%.4f,%.4f,%.4f\n",
                    i, (unsigned)o->obj, (unsigned)phys_r32(o->obj + 8u), o->moving, (double)b0->inv_mass,
                    (double)b0->pos[0], (double)b0->pos[1], (double)b0->pos[2], (double)b0->v[0], (double)b0->v[1], (double)b0->v[2],
                    (double)ep[0], (double)ep[1], (double)ep[2], (double)ev[0], (double)ev[1], (double)ev[2],
                    (double)c->pos[0], (double)c->pos[1], (double)c->pos[2], (double)c->v[0], (double)c->v[1], (double)c->v[2]);
        }
        for (int m = 0; m < G7.nm; m++) {
            const pn_manifold *q = &G7.M[m];
            fprintf(stderr, "G7 DIFF man=%d a=%d b=%d n=%.4f,%.4f,%.4f np=%d", m, q->a, q->b, (double)q->n[0], (double)q->n[1], (double)q->n[2], q->np);
            for (int p = 0; p < q->np; p++)
                fprintf(stderr, " pt=%.4f,%.4f,%.4f d=%.4f", (double)q->pt[p][0], (double)q->pt[p][1], (double)q->pt[p][2], (double)q->depth[p]);
            fprintf(stderr, "\n");
        }
    }
    G7.n_gross += (unsigned)gross;
    G7.hist = (G7.hist << 1) | (unsigned)gross;
    if (__builtin_popcount(G7.hist & 0xFFFFu) >= G7_CMP_BAD) {
        G7.off = 1;
        fprintf(stderr, "G7 OFF: %d of the last 16 checks differ from the engine (max dv %.3f dp %.4f)\n",
                __builtin_popcount(G7.hist & 0xFFFFu), (double)G7.maxv, (double)G7.maxp);
    }
}
static void g7_log(void)
{
    if (++G7.steps < G7_LOG_STEPS) return;
    char line[400];
    int n = snprintf(line, sizeof line, "PERF G7 native=%u engine=%u us_per_native=%.1f cmp=%u gross=%u maxdv=%.3f maxdp=%.4f off=%d why",
                     G7.n_native, G7.n_engine, G7.n_native ? (double)G7.us / G7.n_native : 0.0, G7.n_cmp, G7.n_gross,
                     (double)G7.maxv, (double)G7.maxp, G7.off);
    for (int k = 0; k < W_N && n < (int)sizeof line - 24; k++) if (G7.why[k]) n += snprintf(line + n, sizeof line - (size_t)n, " %s=%u", g7_why_name[k], G7.why[k]);
    fprintf(stderr, "%s\n", line);
    G7.steps = G7.n_native = G7.n_engine = G7.n_cmp = G7.n_gross = 0; G7.us = 0; G7.maxv = G7.maxp = 0.0f;
    memset(G7.why, 0, sizeof G7.why);
}

/* ---- the entries (g2_pipeline.c) -------------------------------------------- */
static int g7_engine(int why) { G7.why[why]++; G7.n_engine++; return 0; }
/* After the pair rebuild of world 0's solver s: 1 = the step is done here. */
int g7_step(uint32_t s, float dt)
{
    G7.ran = 0; G7.cmp_pending = 0; G7.bad = 0;
    if (!SHO_G7_NATIVE || G7.off) return 0;
    g7_log();
    if (!(dt > 0.0f) || !isfinite(dt)) return g7_engine(W_INPUT);
    uint32_t hash = 0;
    int why = g7_read(s, &hash);
    if (why >= 0) { G7.set_hash = 0; G7.settle = 0; return g7_engine(why); }
    if (hash != G7.set_hash) { G7.set_hash = hash; G7.settle = 0; }
    if (G7.settle < G7_SETTLE) { G7.settle++; G7.since_start = 0; return g7_engine(W_SETTLE); }
    why = g7_contacts(s);
    if (why >= 0) return g7_engine(why);
    const uint64_t t0 = G7_NOW();
    if (G7.since_start == 0) {
        int mv = 0; for (int i = 0; i < G7.nb; i++) mv += G7.o[i].moving;
        fprintf(stderr, "G7 start bodies=%d moving=%d contacts=%d\n", G7.nb, mv, G7.nm);
    }
    const unsigned period = G7.since_start < 64u ? 4u : 0u;   /* vrw212: checks only in the first 64 steps after a start (was every G7_CMP_PERIOD-th) */
    G7.since_start++;
    memcpy(G7.C, G7.B, sizeof(pn_body) * (size_t)G7.nb);
    int npts = 0; for (int m = 0; m < G7.nm; m++) npts += G7.M[m].np;
    pn_step_mc(&g7_mc, G7.C, G7.nb, G7.M, G7.nm, dt, (sho_jobs_run && npts >= G7_MC_MIN_POINTS) ? sho_jobs_run : NULL);
    if (period && ++G7.eligible % period == 0u) {          /* the check: the engine on the game, the native result kept */
        G7.cmp_pending = 1; G7.n_engine++;
        return 0;
    }
    if (!g7_sane(G7.C)) return g7_engine(W_OUTPUT);
    memcpy(G7.B, G7.C, sizeof(pn_body) * (size_t)G7.nb);
    g7_write();
    g7_sleep(s);
    G7.ran = 1; G7.n_native++;
    G7.us += G7_NOW() - t0;
    return 1;
}
/* After the engine's step: the check's comparison. */
void g7_engine_done(void)
{
    if (G7.cmp_pending) g7_check_after();
}
int g7_ran(void) { return G7.ran; }
