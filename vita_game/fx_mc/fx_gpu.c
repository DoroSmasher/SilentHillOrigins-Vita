/* FXGPU stage 1 (2026-11-21): fx_gpu.h has the data layout, the switch and the semantics.
 *
 * Three parts:
 *  fxg_eval     the GPU-equivalent evaluation, written as the effect vertex program will do
 *               it: no state between calls (no key cursors: a bounded binary search per
 *               track), fixed loops, data only from the two packed blocks and three inputs.
 *               The arithmetic is anim_vita.c's (same formulas, same operation order: the
 *               fast slerp polynomials, RwMatrix products as va_mul, the billboard faces and
 *               the matrix classification of 088E31AC's walk).
 *  packing      CLIP from the host clip anim_vita.c imported (va_fxgpu_clip_view, read only),
 *               RIG from the clone in game memory (read only: frames, plugin data, hierarchy
 *               nodes, RW tolerances), each cached and written once into a slot of the
 *               driver's GPU block (vrw_fx_keys_block); a rig is re-packed and compared with
 *               its cached copy at every check, so "packed once" is measured (rig_changed).
 *  comparison   mode 2: fxg_eval over the uploaded bytes against the world matrices the CPU
 *               path wrote into the frames this tick (PERF FXGPU).
 * Game memory is only read here; no game code is called; the CPU path is unchanged. */
#include "fx_gpu.h"
#include "../anim_vita.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __clang__
#pragma clang fp contract(off)
#endif

/* ------------------------------------------------------------------ the evaluation */
typedef struct { float f[16]; } fxg_m;
static inline uint32_t fxg_bits(float f){ uint32_t v; memcpy(&v, &f, 4); return v; }
static inline float fxg_float(uint32_t v){ float f; memcpy(&f, &v, 4); return f; }
static inline uint32_t fxg_flags(const fxg_m *m){ return fxg_bits(m->f[3]); }
static inline void fxg_set_flags(fxg_m *m, uint32_t w){ m->f[3] = fxg_float(w); }
static void fxg_mul(fxg_m *out, const fxg_m *l, const fxg_m *r){
    const uint32_t flags = fxg_flags(l) & fxg_flags(r);
    fxg_m d;
    for (unsigned row = 0; row < 4; row++)
        for (unsigned c = 0; c < 3; c++) {
            const float v = (l->f[row * 4] * r->f[c] + l->f[row * 4 + 1] * r->f[4 + c]) + l->f[row * 4 + 2] * r->f[8 + c];
            d.f[row * 4 + c] = row == 3 ? v + r->f[12 + c] : v;
        }
    d.f[7] = d.f[11] = 0.0f; d.f[15] = 1.0f; fxg_set_flags(&d, flags);
    *out = d;
}
static void fxg_key_matrix(fxg_m *m, const float *q, const float *t){
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z;
    m->f[0] = 1.0f - 2.0f * (yy + zz); m->f[1] = 2.0f * (xy + w * z); m->f[2] = 2.0f * (xz - w * y);
    m->f[4] = 2.0f * (xy - w * z); m->f[5] = 1.0f - 2.0f * (xx + zz); m->f[6] = 2.0f * (yz + w * x);
    m->f[8] = 2.0f * (xz + w * y); m->f[9] = 2.0f * (yz - w * x); m->f[10] = 1.0f - 2.0f * (xx + yy);
    m->f[12] = t[0]; m->f[13] = t[1]; m->f[14] = t[2];
    m->f[7] = m->f[11] = 0.0f; m->f[15] = 1.0f; fxg_set_flags(m, 3u);
}
/* acos on [0, 1] and sin on [0, pi/2]: the polynomials anim_vita.c's fast slerp uses */
static inline float fxg_acos01(float x){
    float p = -0.0012624911f;
    p = p * x + 0.0066700901f; p = p * x - 0.0170881256f; p = p * x + 0.0308918810f;
    p = p * x - 0.0501743046f; p = p * x + 0.0889789874f; p = p * x - 0.2145988016f;
    p = p * x + 1.5707963050f;
    return sqrtf(1.0f - x) * p;
}
static inline float fxg_sin_quarter(float x){
    const float s = x * x;
    float p = 2.60510774e-06f;
    p = p * s - 0.000198090172f; p = p * s + 0.00833304971f; p = p * s - 0.166666582f;
    return x * (p * s + 1.0f);
}
static inline void fxg_weights(float angle, float den, float t, float *wa, float *wb){
    if (t >= 0.0f && t <= 1.0f) { const float inv = 1.0f / den; *wa = fxg_sin_quarter((1.0f - t) * angle) * inv; *wb = fxg_sin_quarter(t * angle) * inv; }
    else { *wa = sinf((1.0f - t) * angle) / den; *wb = sinf(t * angle) / den; }
}
/* one track's sample at time t: q (4), t (3), s (3); key a = the bracketing key's row */
static void fxg_sample(float out[10], const float *ka, const float *kb, int rich, float time){
    const float ta = ka[0], u = (time - ta) / (kb[0] - ta);
    const float *va = ka + 1, *vb = kb + 1;
    if (!rich) {
        for (unsigned i = 4; i < 7; i++) out[i] = va[i] + u * (vb[i] - va[i]);
        float dot = ((va[0] * vb[0] + va[1] * vb[1]) + va[2] * vb[2]) + va[3] * vb[3];
        dot = fminf(1.0f, fmaxf(-1.0f, dot));
        float wa = 1.0f - u, wb = u;
        if (dot < 0.998046875f) {
            const float d = fabsf(dot), den = sqrtf((1.0f - d) * (1.0f + d));
            if (den < 0.00005f) { memcpy(out, va, 16); out[7] = out[8] = out[9] = 1.0f; return; }
            fxg_weights(fxg_acos01(d), den, u, &wa, &wb);
            if (dot < 0.0f) wb = -wb;
        }
        float d4[4];
        for (unsigned k = 0; k < 4; k++) d4[k] = wa * va[k] + wb * vb[k];
        memcpy(out, d4, 16);
        out[7] = out[8] = out[9] = 1.0f;
        return;
    }
    float qb[4]; memcpy(qb, vb, 16);
    float dot = ((va[0] * qb[0] + va[1] * qb[1]) + va[2] * qb[2]) + va[3] * qb[3];
    if (dot < 0.0f) { for (unsigned i = 0; i < 4; i++) qb[i] = -qb[i]; dot = -dot; }
    float wa = 1.0f - u, wb = u;
    if (dot < 0.999f) fxg_weights(fxg_acos01(dot), sqrtf((1.0f - dot) * (1.0f + dot)), u, &wa, &wb);
    for (unsigned i = 0; i < 4; i++) out[i] = wa * va[i] + wb * qb[i];
    for (unsigned i = 4; i < 10; i++) out[i] = va[i] + wb * (vb[i] - va[i]);
}
static inline void fxg_norm(float v[3]){
    float l = sqrtf((v[0] * v[0] + v[1] * v[1]) + v[2] * v[2]);
    if (0.0f < l) l = 1.0f / l;
    v[0] *= l; v[1] *= l; v[2] *= l;
}
static inline void fxg_cross(float o[3], const float a[3], const float b[3]){
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
static void fxg_classify(fxg_m *m, const float tol[3]){
    const float *f = m->f;
    const float n0 = (f[0] * f[0] + f[1] * f[1] + f[2] * f[2]) - 1.0f, n1 = (f[4] * f[4] + f[5] * f[5] + f[6] * f[6]) - 1.0f,
                n2 = (f[8] * f[8] + f[9] * f[9] + f[10] * f[10]) - 1.0f;
    const float normal = n0 * n0 + n1 * n1 + n2 * n2;
    const float o0 = f[4] * f[8] + f[5] * f[9] + f[6] * f[10], o1 = f[8] * f[0] + f[9] * f[1] + f[10] * f[2], o2 = f[0] * f[4] + f[1] * f[5] + f[2] * f[6];
    const float ortho = o0 * o0 + o1 * o1 + o2 * o2;
    int identity = 0;
    if (normal <= tol[0] && ortho <= tol[1]) {
        const float id = (f[0] - 1.0f) * (f[0] - 1.0f) + f[1] * f[1] + f[2] * f[2] + f[4] * f[4] + (f[5] - 1.0f) * (f[5] - 1.0f) + f[6] * f[6]
                       + f[8] * f[8] + f[9] * f[9] + (f[10] - 1.0f) * (f[10] - 1.0f) + f[12] * f[12] + f[13] * f[13] + f[14] * f[14];
        identity = id <= tol[2];
    }
    uint32_t w = fxg_flags(m);
    w = normal <= tol[0] ? w | 1u : w & ~1u;
    w = ortho <= tol[1] ? w | 2u : w & ~2u;
    w = identity ? w | 0x20000u : w & ~0x20000u;
    fxg_set_flags(m, w);
}
/* the largest key j in [0, n - 2] with time[j] <= t (0 when none): what anim_vita.c's cursor
 * walk arrives at from any start for keys in time order; 17 steps cover 65536 keys */
static unsigned fxg_find(const float *keys, unsigned n, float t){
    unsigned lo = 0, hi = n - 2u;
    for (unsigned k = 0; k < 17u && lo < hi; k++) {
        const unsigned mid = (lo + hi + 1u) >> 1;
        if (keys[mid * FXG_KEY_STRIDE] <= t) lo = mid; else hi = mid - 1u;
    }
    return lo;
}
unsigned fxg_eval(const float *clip, const float *rig, float t, const float root_world[16], const float cam_world[16], float *out){
    const unsigned tracks = (unsigned)clip[0], nkeys = (unsigned)clip[1], frames = (unsigned)rig[0];
    const int rich = clip[2] != 0.0f, from_keys = rig[6] != 0.0f;
    if (!frames || frames > FXG_MAX_FRAMES) return 0;
    const float *tt = clip + FXG_CLIP_HDR, *keys = tt + 4u * tracks;
    const float rs = rig[2], tol[3] = { rig[3], rig[4], rig[5] };
    /* the camera's rotation mirrored by diag(-1, 1, -1), scaled by the root's billboard scale */
    fxg_m view;
    for (unsigned row = 0; row < 3; row++) {
        view.f[row * 4 + 0] = -cam_world[row * 4 + 0]; view.f[row * 4 + 1] = cam_world[row * 4 + 1]; view.f[row * 4 + 2] = -cam_world[row * 4 + 2];
    }
    for (unsigned row = 0; row < 3; row++) for (unsigned c = 0; c < 3; c++) view.f[row * 4 + c] *= rs;
    view.f[12] = view.f[13] = view.f[14] = 0.0f; view.f[7] = view.f[11] = 0.0f; view.f[15] = 1.0f; fxg_set_flags(&view, 0u);
    const float *campos = cam_world + 12;
    fxg_m *W = (fxg_m *)out;
    memcpy(W[0].f, root_world, 64);
    for (unsigned i = 1; i < frames; i++) {
        const float *fr = rig + FXG_RIG_HDR + i * FXG_RIG_STRIDE;
        const unsigned p = (unsigned)fr[0];
        const int kind = (int)fr[1], bone = (int)fr[2];
        if (p >= i) return 0;
        const fxg_m *pw = &W[p];
        if (kind == 0) {
            fxg_m local;
            if (from_keys && bone >= 0) {
                if ((unsigned)bone >= tracks) return 0;
                const unsigned first = (unsigned)tt[bone * 4], count = (unsigned)tt[bone * 4 + 1];
                if (count < 2u || first + count > nkeys) return 0;
                const float *tk = keys + first * FXG_KEY_STRIDE;
                const unsigned j = fxg_find(tk, count, t);
                float s[10];
                fxg_sample(s, tk + j * FXG_KEY_STRIDE, tk + (j + 1u) * FXG_KEY_STRIDE, rich, t);
                fxg_key_matrix(&local, s, s + 4);
                if (rich) {
                    for (unsigned row = 0; row < 3; row++) for (unsigned c = 0; c < 3; c++) local.f[row * 4 + c] *= s[7 + row];
                    fxg_set_flags(&local, 0u);
                }
            } else memcpy(local.f, fr + 8, 64);
            fxg_mul(&W[i], &local, pw);
            continue;
        }
        /* billboards: the position in the parent's space through the parent's world */
        float pos[3];
        {
            const float *f = pw->f, *in = fr + 4;
            pos[0] = ((in[0] * f[0] + in[1] * f[4]) + in[2] * f[8]) + f[12];
            pos[1] = ((in[0] * f[1] + in[1] * f[5]) + in[2] * f[9]) + f[13];
            pos[2] = ((in[0] * f[2] + in[1] * f[6]) + in[2] * f[10]) + f[14];
        }
        fxg_m m;
        if (kind == 3) { m = view; m.f[12] = pos[0]; m.f[13] = pos[1]; m.f[14] = pos[2]; }
        else {
            float r[3], u[3], a[3];
            const float sc = fr[3];
            a[0] = campos[0] - pos[0]; a[2] = campos[2] - pos[2];
            if (kind == 1) {
                a[1] = campos[1] - pos[1];
                fxg_norm(a);
                memcpy(u, view.f + 4, 12);
                fxg_cross(r, u, a); fxg_cross(u, a, r);
                fxg_norm(r); fxg_norm(u);
            } else {
                a[1] = 0.0f;
                fxg_norm(a);
                u[0] = 0.0f; u[1] = 1.0f; u[2] = 0.0f;
                fxg_cross(r, u, a);
            }
            for (unsigned k = 0; k < 3; k++) { m.f[k] = r[k] * sc; m.f[4 + k] = u[k] * sc; m.f[8 + k] = a[k] * sc; m.f[12 + k] = pos[k]; }
            m.f[7] = m.f[11] = 0.0f; m.f[15] = 1.0f; fxg_set_flags(&m, 0u);
        }
        fxg_classify(&m, tol);
        W[i] = m;
    }
    return frames;
}

/* ------------------------------------------------------------------ game side (Vita build, host tests) */
#define FXG_FILE "ux0:data/sho_native/fx_gpu.txt"
void *vrw_fx_keys_block(uint32_t bytes, uint32_t *given) __attribute__((weak));
int va_fxgpu_clip_view(uint32_t interpolator, va_clip_view *v) __attribute__((weak));
/* game memory, read only (direct reads, no accessor in anim_vita.c) */
#include <psprecomp/mem.h>
#define FXG_RW_GLOBALS    0x08cf8634u   /* RwEngineInstance */
#define FXG_MATRIX_MODULE 0x08d8ab60u   /* matrix module offset: +0xc tolerances */
#define FXG_PLUGIN_OFFSET 0x089f54a0u   /* billboard plugin offset in RwFrame */
uint64_t sho_pool_us(void);

static const uint8_t *fxg_rd(uint32_t a, uint32_t n){ return a ? (const uint8_t *)psp_mem_read_ptr(a & PSP_ADDR_MASK, n) : 0; }
static uint32_t fxg_w(const uint8_t *p, unsigned o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static float fxg_f(const uint8_t *p, unsigned o){ float v; memcpy(&v, p + o, 4); return v; }
static int fxg_rw(uint32_t *plugin, float tol[3]){
    const uint8_t *po = fxg_rd(FXG_PLUGIN_OFFSET, 4), *g = fxg_rd(FXG_RW_GLOBALS, 4), *mm = fxg_rd(FXG_MATRIX_MODULE, 4);
    const uint8_t *t = po && g && mm ? fxg_rd(fxg_w(g, 0) + fxg_w(mm, 0) + 0xcu, 12) : 0;
    if (!t) return 0;
    *plugin = fxg_w(po, 0); memcpy(tol, t, 12);
    return 1;
}

/* RwFrame: +3 flags, +4 parent, +10 local, +50 world, +98 child, +9c sibling, +a0 root */
enum { R_OK, R_NO_CLIP, R_CLIP_BIG, R_NO_CAMERA, R_ROOT, R_TREE, R_KIND, R_DEPTH, R_FRAMES, R_BONE_OUTSIDE, R_BONES, R_GLOBALS,
       R_DIRTY, R_EVAL, R_ARENA, R_COUNT };
static const char *const fxg_why_name[R_COUNT] = { "ok", "no_clip", "clip_big", "no_camera", "root", "tree", "kind", "depth", "frames",
                                                    "bone_outside", "bones", "globals", "dirty", "eval", "arena" };

typedef struct {
    uint32_t ha, root, frame[FXG_MAX_FRAMES];
    unsigned last_use, floats;
    int arena;   /* slot index in the GPU block, -1 host only */
    float *host;
} fxg_rig_e;
typedef struct {
    uint32_t anim, nodes; int rich; unsigned serial, last_use, floats;
    int arena;
    float *host;
} fxg_clip_e;
enum { RIG_SLOTS = 48, CLIP_SLOTS = 24, RIG_SLOT_BYTES = FXG_RIG_FLOATS * 4, CLIP_SLOT_BYTES = FXG_CLIP_FLOATS * 4,
       ARENA_BYTES = RIG_SLOTS * RIG_SLOT_BYTES + CLIP_SLOTS * CLIP_SLOT_BYTES };
static fxg_rig_e fxg_rigs[RIG_SLOTS];
static fxg_clip_e fxg_clips[CLIP_SLOTS];
static uint8_t *fxg_arena; static uint32_t fxg_arena_bytes; static int fxg_arena_tried;
static unsigned fxg_clock;
static int fxg_mode_v = -1;

static struct {
    unsigned long long calls, eligible, why[R_COUNT], clip_packs, clip_hits, rig_packs, rig_hits, rig_changed, uploads, upload_bytes;
    unsigned long long checks, frames, exact, flag_diff, big, pack_us, eval_us, evals;
    unsigned long long kind[4], keyed;
    double max_rot, max_pos;
    uint32_t worst_ha; unsigned worst_frame;
} S;

int fxg_mode(void){ return fxg_mode_v < 0 ? 0 : fxg_mode_v; }
void fxg_stats(fxg_stats_t *o){
    o->checks = S.checks; o->frames = S.frames; o->exact = S.exact; o->flag_diff = S.flag_diff; o->big = S.big; o->keyed = S.keyed;
    for (unsigned k = 0; k < 4; k++) o->kind[k] = S.kind[k];
    for (unsigned k = 0; k < 16 && k < R_COUNT; k++) o->why[k] = S.why[k];
    o->rig_changed = S.rig_changed; o->rig_packs = S.rig_packs; o->clip_packs = S.clip_packs; o->uploads = S.uploads;
    o->max_rot = S.max_rot; o->max_pos = S.max_pos;
}
#ifdef FXG_TEST
void fxg_test_mode(int m){ fxg_mode_v = m; }
#endif
static void fxg_init(void){
    if (fxg_mode_v >= 0) return;
    fxg_mode_v = 0;
    FILE *f = fopen(FXG_FILE, "rb");
    int c = 0;
    if (f) { c = fgetc(f); fclose(f); }
    if (c == '1') fxg_mode_v = 1; else if (c == '2') fxg_mode_v = 2;
    fprintf(stderr, "FXGPU mode=%d file=%s (0 off, 1 pack+upload, 2 pack+upload+compare; draws unchanged in every mode)\n",
            fxg_mode_v, f ? "found" : "absent");
}
static uint8_t *fxg_slot(int rig, int k){
    if (!fxg_arena_tried) {
        fxg_arena_tried = 1;
        fxg_arena = vrw_fx_keys_block ? (uint8_t *)vrw_fx_keys_block(ARENA_BYTES, &fxg_arena_bytes) : 0;
        if (fxg_arena && fxg_arena_bytes < (uint32_t)ARENA_BYTES) fxg_arena = 0;
    }
    if (!fxg_arena || k < 0) return 0;
    return rig ? fxg_arena + (size_t)k * RIG_SLOT_BYTES : fxg_arena + (size_t)RIG_SLOTS * RIG_SLOT_BYTES + (size_t)k * CLIP_SLOT_BYTES;
}

/* CLIP from the host clip: tracks, then keys in track order */
static unsigned fxg_pack_clip(const va_clip_view *v, float *out){
    const unsigned tracks = v->nodes, keys = v->first[v->nodes];
    if ((size_t)FXG_CLIP_HDR + 4u * tracks + (size_t)keys * FXG_KEY_STRIDE > FXG_CLIP_FLOATS) return 0;
    out[0] = (float)tracks; out[1] = (float)keys; out[2] = v->rich ? 1.0f : 0.0f; out[3] = 0.0f;
    float *tt = out + FXG_CLIP_HDR, *k = tt + 4u * tracks;
    for (unsigned n = 0; n < tracks; n++) { tt[n * 4] = (float)v->first[n]; tt[n * 4 + 1] = (float)(v->first[n + 1] - v->first[n]); tt[n * 4 + 2] = tt[n * 4 + 3] = 0.0f; }
    for (unsigned j = 0; j < keys; j++) {
        float *d = k + (size_t)j * FXG_KEY_STRIDE;
        d[0] = v->time[j];
        memcpy(d + 1, v->val + (size_t)j * VA_VIEW_VALS, VA_VIEW_VALS * 4);
        d[11] = 0.0f;
    }
    return FXG_CLIP_HDR + 4u * tracks + keys * FXG_KEY_STRIDE;
}
static fxg_clip_e *fxg_clip_get(const va_clip_view *v, unsigned *why){
    fxg_clip_e *victim = 0;
    for (unsigned k = 0; k < CLIP_SLOTS; k++) {
        fxg_clip_e *e = &fxg_clips[k];
        if (e->host && e->anim == v->anim && e->nodes == v->nodes && e->rich == v->rich && e->serial == v->serial) { e->last_use = fxg_clock; S.clip_hits++; return e; }
        if (!victim || (victim->host && (!e->host || e->last_use < victim->last_use))) victim = e;   /* an empty slot, else the oldest */
    }
    if (!victim->host) victim->host = malloc(CLIP_SLOT_BYTES);
    if (!victim->host) { *why = R_ARENA; return 0; }
    const unsigned n = fxg_pack_clip(v, victim->host);
    if (!n) { victim->anim = 0; free(victim->host); victim->host = 0; *why = R_CLIP_BIG; return 0; }
    victim->anim = v->anim; victim->nodes = v->nodes; victim->rich = v->rich; victim->serial = v->serial; victim->floats = n; victim->last_use = fxg_clock;
    victim->arena = (int)(victim - fxg_clips);
    uint8_t *g = fxg_slot(0, victim->arena);
    if (g) { memcpy(g, victim->host, n * 4u); S.uploads++; S.upload_bytes += n * 4u; } else victim->arena = -1;
    S.clip_packs++;
    return victim;
}

/* RIG from the clone in game memory (read only) */
static unsigned fxg_pack_rig(uint32_t ha, uint32_t clump, uint32_t cama, float *out, uint32_t *frame_of, unsigned *why){
    const uint8_t *h = fxg_rd(ha, 0x24), *cl = fxg_rd(clump + 4u, 4);
    uint32_t plugin = 0; float tol[3];
    if (!h || !cl || !fxg_rw(&plugin, tol)) { *why = R_GLOBALS; return 0; }
    const uint32_t flags = fxg_w(h, 0), count = fxg_w(h, 4), nodes = fxg_w(h, 0x10), root = fxg_w(cl, 0);
    if (!cama) { *why = R_NO_CAMERA; return 0; }
    const uint8_t *rf = fxg_rd(root, 0xa4), *rpd = rf ? fxg_rd(root + plugin, 0x14) : 0, *cf = fxg_rd(cama, 0xa4);
    if (!rf || !rpd || fxg_w(rf, 0xa0) != root) { *why = R_ROOT; return 0; }
    if (!cf || fxg_w(cf, 0xa0) == root) { *why = R_NO_CAMERA; return 0; }
    if (count < 1u || count > 256u) { *why = R_BONES; return 0; }
    const uint8_t *nd = fxg_rd(nodes, count * 16u);
    if (!nd) { *why = R_BONES; return 0; }
    /* the tree, parents before children; every frame walked by the billboards (088E31AC: depth <= 64) */
    unsigned n = 0, depth[FXG_MAX_FRAMES];
    frame_of[n] = root; depth[n] = 0; n++;
    memset(out, 0, FXG_RIG_FLOATS * 4);
    for (unsigned i = 0; i < n; i++) {
        const uint8_t *f = fxg_rd(frame_of[i], 0xa4);
        if (!f) { *why = R_TREE; return 0; }
        for (uint32_t c = fxg_w(f, 0x98); c; ) {
            const uint8_t *cf2 = fxg_rd(c, 0xa4);
            if (!cf2 || fxg_w(cf2, 0xa0) != root || fxg_w(cf2, 4) != frame_of[i]) { *why = R_TREE; return 0; }
            if (n >= FXG_MAX_FRAMES) { *why = R_FRAMES; return 0; }
            if (depth[i] + 1u > 64u) { *why = R_DEPTH; return 0; }
            const uint8_t *pd = fxg_rd(c + plugin, 0x14);
            if (!pd) { *why = R_TREE; return 0; }
            const int32_t kind = (int32_t)fxg_w(pd, 0);
            if (kind < 0 || kind > 3) { *why = R_KIND; return 0; }
            float *fr = out + FXG_RIG_HDR + n * FXG_RIG_STRIDE;
            fr[0] = (float)i; fr[1] = (float)kind; fr[2] = -1.0f; fr[3] = fxg_f(pd, 0x10);
            fr[4] = fxg_f(pd, 4); fr[5] = fxg_f(pd, 8); fr[6] = fxg_f(pd, 12);
            frame_of[n] = c; depth[n] = depth[i] + 1u; n++;
            c = fxg_w(cf2, 0x9c);
        }
    }
    const int from_keys = (flags & 0x1000u) != 0u;
    for (uint32_t b = 0; b < count; b++) {
        const uint32_t fa = fxg_w(nd, b * 16u + 12u);
        if (!fa) continue;
        unsigned k = 0;
        while (k < n && frame_of[k] != fa) k++;
        if (k == n) { *why = R_BONE_OUTSIDE; return 0; }   /* the pose writes a frame outside the tree */
        if (k && from_keys) out[FXG_RIG_HDR + k * FXG_RIG_STRIDE + 2] = (float)b;   /* the last node naming it wins, as in the pose */
    }
    for (unsigned k = 1; k < n; k++) {   /* static locals: kind 0 frames the keys do not drive */
        float *fr = out + FXG_RIG_HDR + k * FXG_RIG_STRIDE;
        if (fr[1] != 0.0f || fr[2] >= 0.0f) continue;
        const uint8_t *f = fxg_rd(frame_of[k] + 0x10u, 64);
        if (!f) { *why = R_TREE; return 0; }
        memcpy(fr + 8, f, 64);
    }
    out[0] = (float)n; out[1] = (float)count; out[2] = fxg_f(rpd, 0x10);
    out[3] = tol[0]; out[4] = tol[1]; out[5] = tol[2]; out[6] = from_keys ? 1.0f : 0.0f; out[7] = 0.0f;
    return FXG_RIG_HDR + n * FXG_RIG_STRIDE;
}
static float fxg_tmp_rig[FXG_RIG_FLOATS];
static fxg_rig_e *fxg_rig_get(uint32_t ha, uint32_t clump, uint32_t cama, unsigned *why){
    uint32_t frames[FXG_MAX_FRAMES];
    const unsigned n = fxg_pack_rig(ha, clump, cama, fxg_tmp_rig, frames, why);
    if (!n) return 0;
    fxg_rig_e *victim = 0;
    for (unsigned k = 0; k < RIG_SLOTS; k++) {
        fxg_rig_e *e = &fxg_rigs[k];
        if (e->host && e->ha == ha && e->root == frames[0]) {
            e->last_use = fxg_clock;
            if (e->floats == n && !memcmp(e->host, fxg_tmp_rig, n * 4u) && !memcmp(e->frame, frames, (size_t)(unsigned)fxg_tmp_rig[0] * 4u)) { S.rig_hits++; return e; }
            S.rig_changed++; victim = e; break;
        }
        if (!victim || (victim->host && (!e->host || e->last_use < victim->last_use))) victim = e;
    }
    if (!victim->host) victim->host = malloc(RIG_SLOT_BYTES);
    if (!victim->host) { *why = R_ARENA; return 0; }
    memcpy(victim->host, fxg_tmp_rig, n * 4u);
    memcpy(victim->frame, frames, (size_t)(unsigned)fxg_tmp_rig[0] * 4u);
    victim->ha = ha; victim->root = frames[0]; victim->floats = n; victim->last_use = fxg_clock;
    victim->arena = (int)(victim - fxg_rigs);
    uint8_t *g = fxg_slot(1, victim->arena);
    if (g) { memcpy(g, victim->host, n * 4u); S.uploads++; S.upload_bytes += n * 4u; } else victim->arena = -1;
    S.rig_packs++;
    return victim;
}

void fxg_report_now(void);
static void fxg_report(int force){
    static uint64_t next;
    const uint64_t now = sho_pool_us();
    if (!force && now < next) return;
    next = now + 10000000u;
    char why[512]; unsigned o = 0;
    for (unsigned k = 1; k < R_COUNT && o < sizeof why - 40; k++) o += (unsigned)snprintf(why + o, sizeof why - o, " %s=%llu", fxg_why_name[k], S.why[k]);
    fprintf(stderr, "PERF FXGPU mode=%d calls=%llu eligible=%llu checks=%llu frames=%llu keyed=%llu kinds=%llu/%llu/%llu/%llu exact=%llu flag_diff=%llu big=%llu "
            "max_rot=%.3g max_pos=%.3g worst=%08X/%u clip_packs=%llu clip_hits=%llu rig_packs=%llu rig_hits=%llu rig_changed=%llu "
            "uploads=%llu upload_kb=%.1f arena=%s us_pack=%.2f us_eval=%.2f why%s\n",
            fxg_mode(), S.calls, S.eligible, S.checks, S.frames, S.keyed, S.kind[0], S.kind[1], S.kind[2], S.kind[3], S.exact, S.flag_diff, S.big, S.max_rot, S.max_pos, (unsigned)S.worst_ha, S.worst_frame,
            S.clip_packs, S.clip_hits, S.rig_packs, S.rig_hits, S.rig_changed, S.uploads, (double)S.upload_bytes / 1024.0,
            fxg_arena ? "cdram" : fxg_arena_tried ? "none" : "untried",
            S.calls ? (double)S.pack_us / (double)S.calls : 0.0, S.evals ? (double)S.eval_us / (double)S.evals : 0.0, why);
}

static float fxg_out[FXG_MAX_FRAMES * 16];
void fxg_after_clip(uint32_t ipa, uint32_t ha, uint32_t clump, uint32_t cama){
    fxg_init();
    if (!fxg_mode_v) return;
    fxg_clock++;
    S.calls++;
    const uint64_t t0 = sho_pool_us();
    unsigned why = R_OK;
    va_clip_view v;
    fxg_clip_e *ce = 0; fxg_rig_e *re = 0;
    const uint8_t *ip = fxg_rd(ipa, 8);
    if (!va_fxgpu_clip_view || !ip || !va_fxgpu_clip_view(ipa, &v) || v.anim != fxg_w(ip, 0)) why = R_NO_CLIP;
    if (!why) ce = fxg_clip_get(&v, &why);
    if (!why) re = fxg_rig_get(ha, clump, cama, &why);
    if (!why && (unsigned)re->host[1] > v.nodes) why = R_BONES;
    const uint64_t t1 = sho_pool_us();
    S.pack_us += t1 - t0;
    if (!why && fxg_mode_v == 2) {
        /* the comparison: inputs as the renderer would hand them (time, root and camera worlds) */
        const unsigned n = (unsigned)re->host[0];
        const uint8_t *root = fxg_rd(re->root, 0xa4), *cam = fxg_rd(cama + 0x50u, 64);
        for (unsigned k = 0; root && k < n && !why; k++) { const uint8_t *f = fxg_rd(re->frame[k], 4); if (!f || (f[3] & 4u)) why = R_DIRTY; }   /* a later sync would change them */
        if (!root || !cam) why = R_ROOT;
        if (!why) {
            const float *cg = ce->arena >= 0 ? (const float *)fxg_slot(0, ce->arena) : ce->host;
            const float *rg = re->arena >= 0 ? (const float *)fxg_slot(1, re->arena) : re->host;
            float rw[16], cw[16];
            memcpy(rw, root + 0x50, 64); memcpy(cw, cam, 64);
            const uint64_t e0 = sho_pool_us();
            const unsigned got = fxg_eval(cg ? cg : ce->host, rg ? rg : re->host, fxg_f(ip, 4), rw, cw, fxg_out);
            S.eval_us += sho_pool_us() - e0; S.evals++;
            if (got != n) why = R_EVAL;
            else {
                S.checks++;
                for (unsigned k = 1; k < n; k++) {
                    const uint8_t *g = fxg_rd(re->frame[k] + 0x50u, 64);
                    if (!g) continue;
                    float m[16]; memcpy(m, g, 64);
                    const float *e = fxg_out + k * 16;
                    double rot = 0.0, pos = 0.0; int same = 1;
                    for (unsigned c = 0; c < 16; c++) {
                        if (c == 3 || c == 7 || c == 11 || c == 15) continue;
                        double d = fabs((double)m[c] - (double)e[c]);
                        if (m[c] != m[c] && e[c] != e[c]) d = 0.0;
                        else if (d != d) d = 1e30;   /* a NaN on one side only counts as the worst */
                        if (fxg_bits(m[c]) != fxg_bits(e[c])) same = 0;
                        if (c < 12) { if (d > rot) rot = d; } else if (d > pos) pos = d;
                    }
                    S.frames++;
                    { const float *fr = re->host + FXG_RIG_HDR + k * FXG_RIG_STRIDE; S.kind[(unsigned)fr[1] & 3u]++; if (fr[1] == 0.0f && fr[2] >= 0.0f && re->host[6] != 0.0f) S.keyed++; }
                    if (same) S.exact++;
                    if (fxg_bits(m[3]) != fxg_bits(e[3])) S.flag_diff++;
                    if (rot > 1e-4 || pos > 1e-3) S.big++;
                    if (rot > S.max_rot || pos > S.max_pos) { S.worst_ha = ha; S.worst_frame = k; }
                    if (rot > S.max_rot) S.max_rot = rot;
                    if (pos > S.max_pos) S.max_pos = pos;
                }
            }
        }
    }
    if (why) S.why[why]++; else S.eligible++;
    fxg_report(0);
}
void fxg_report_now(void){ fxg_report(1); }
