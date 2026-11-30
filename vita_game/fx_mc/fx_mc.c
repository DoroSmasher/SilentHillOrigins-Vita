/* F2-MC (2026-11-20): the effect slot loop (game 08869E70) in phases, the per-slot body
 * spread over CPU0..CPU2.
 *
 * What one slot tick is (REA 0886982C; fx_native.c header has the detail): step = scale *
 * dt; attach (088694A0) = the clone frame's modelling matrix from its owner, written by
 * RwFrameTransform(replace) 08976EFC = matrix, then 08976C2C (root into the RW dirty
 * frame list, dirty bits); the clone's colour-key material animations advanced
 * (088E0124 > 0895AFEC > 088E00E0 > 088DFFF8, interpolate 088E3E80); particles
 * (088F1EF4 -> 088F1E24); the clip (08945DDC advance, 0894A5E4 pose, 088E31AC
 * billboards) and its end (held / done).
 *
 * Phases of one manager tick (sho_fxmc_tick):
 *  G  gather (CPU0): the live slots in 08869E70's order and rule (+0 set, +0x30 held 0,
 *     at most +0x6490 of them).
 *  P  plan (parallel, reads only): each slot classified as fx_native.c sho_fxn_slot
 *     would (known callbacks, formats, clip end ahead) plus one more condition: no game
 *     code would run in the slot's native part this tick (a colour animation that loops
 *     with an acquire/release function, or reaches its timed / loop callback). Such a
 *     slot, and any slot fx_native would decline, goes to the SERIAL lane. The plan
 *     lists the game objects the slot's parallel part would write (clone frame, its root,
 *     anchor, colour interpolators).
 *  R  resolve (CPU0): a written object listed by two slots sends both to the SERIAL lane
 *     (two clones never share these in the recordings; this keeps the phase correct if
 *     some effect does).
 *  X  execute (parallel, PAR lane only): attach (matrix, dirty bits; the dirty-list link
 *     is only noted), materials, and the clone tree's frame sync (08979EB8 semantics:
 *     LTM = local x parent LTM where dirty) when the slot has particles, so the
 *     particle update does not call the game's sync; then (PTX-MC) the slot's particle
 *     update (ptx_native.c sho_ptx_mc_update: per-set generator, atomic pool) when P / R
 *     cleared it: P scans the handle (fx_mc/ptx_mc.h: its sets, the frame roots it reads
 *     outside the clone, nothing that needs the game's sync); R makes missing sets on
 *     CPU0 and keeps a handle serial when one of its sets is another slot's too, or a
 *     root it reads is another slot's clone root or written by another PAR slot.
 *     FXCLIPX (2026-11-21): then the slot's clip (anim_vita.c va_fx_run: advance, pose,
 *     billboards) when fm_clip_plan (CPU0, after R) admitted it: no slot before it in slot
 *     order has a tail with game code or a clip, its own particles ran in X, its objects
 *     are no other slot's, and va_fx_prepare found no game code ahead (it does the host
 *     cache lookups); the camera tree is synced before (va_fx_camera).
 *  T  tail (CPU0, slot order): PAR slots: the dirty-list link (08976C2C's list part),
 *     particles not run in X (ptx_native.c serial entry; X's counters merged), the clip
 *     (FXCLIPX: va_fx_finish, the dirty-list link the clip noted; else anim_vita.c
 *     va_effect_clip: shared caches, game clip events), the end check; SERIAL slots: the
 *     caller's path (sho_fxn_slot / generated 0886982C). Then the done list in slot order.
 *     FXWAVE (2026-11-21): after the tail of the first slot that stops FXCLIPX (a SERIAL
 *     slot, a clip kept in the tail), the clips up to the next such slot run as one more
 *     wave of jobs under the same rule (fm_wave; fxwave_old.txt "1" = off).
 *  FXLEAN (2026-11-21): X advances the material animations from the list P's walk made
 *     (it->w[0..nmat)) instead of walking the clone's atomics again (fxlean_old.txt "1" = off).
 * Nothing in P and X calls game code, touches psp_cpu, sho_prof_fn or another slot's
 * objects; the job body writes only its own item. The tail keeps the per-slot order of
 * every effect the game can observe across slots (game calls). The particles run in X
 * touch only their own sets (the generator is the set's own), so their result does not
 * depend on the order of slots (tests/ptx_mc_test.c: byte-equal to the tail run).
 *
 * Differences from the sequential loop: the dirty-list links are made after all slots'
 * attach (same list, same order); the parallel slots' particle and clip work runs after
 * every slot's attach and materials (no slot reads another slot's clone); a slot that a
 * game callback in the SERIAL lane creates or frees mid-loop is not seen by this tick
 * (the gather is up front; the old loop could reach it). With FXMC_PRESYNC the clone's
 * world matrices are computed before the particles instead of by the particles' first
 * frame lookup: the same products of the same locals (the pose that follows re-dirties
 * what it changes). */
#include "fx_mc.h"
#if SHO_FIX_FXMC
#include "ptx_mc.h"
#include "../services_mc/services_mc.h"
#include "../anim_vita.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <string.h>

#ifndef FXMC_PRESYNC
#define FXMC_PRESYNC 1
#endif
/* below this many live slots the phases run inline on CPU0 (a fork-join costs more than
 * it saves; most effect ticks have 1-3 live slots, fights 15-40: fxmc_census.py) */
#ifndef FXMC_MIN_PAR
#define FXMC_MIN_PAR 6u
#endif
volatile int sho_fxmc_parallel = 1;
volatile int sho_fxmc_ptx_parallel = 1;
volatile int sho_fxmc_uv = 1;   /* FXUV: 0 = a UV-animated slot takes the old path (fx_old.txt "1") */
volatile int sho_fxmc_clipx = 1;   /* FXCLIPX: 0 = every clip on CPU0 in the tail (fxclip_old.txt "1") */
volatile int sho_fxmc_wave = 1;    /* FXWAVE: 0 = clips after a blocking slot stay in the tail (fxwave_old.txt "1") */
volatile int sho_fxmc_lean = 1;    /* FXLEAN: 0 = X re-walks the clone's atomics for the materials (fxlean_old.txt "1") */
#ifndef FXCLIP_OLD_FILE
#define FXCLIP_OLD_FILE "ux0:data/sho_native/fxclip_old.txt"
#endif
#ifndef FXWAVE_OLD_FILE
#define FXWAVE_OLD_FILE "ux0:data/sho_native/fxwave_old.txt"
#endif
#ifndef FXLEAN_OLD_FILE
#define FXLEAN_OLD_FILE "ux0:data/sho_native/fxlean_old.txt"
#endif
/* FXWAVE: a wave runs its clips as jobs from this many on (fewer: the tail, as before) */
#ifndef FXWAVE_MIN
#define FXWAVE_MIN 3u
#endif
#ifndef FXUV_OLD_FILE
#define FXUV_OLD_FILE "ux0:data/sho_native/fx_old.txt"
#endif

/* other subsystems, weak: absent -> the slot goes to the SERIAL lane / inline jobs */
typedef void (*sho_job_fn)(void *ctx, unsigned i);
void sho_jobs_run(sho_job_fn fn, void *ctx, unsigned n) __attribute__((weak));
int va_advance(uint32_t interpolator, float dt) __attribute__((weak));
int va_pose(uint32_t hierarchy, int no_matrices) __attribute__((weak));
int va_billboards(uint32_t root, uint32_t camera) __attribute__((weak));
int va_effect_clip(uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera, float dt) __attribute__((weak));
int va_fx_scan(va_fx_job *j, uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera) __attribute__((weak));
void va_fx_camera(uint32_t camera) __attribute__((weak));
int va_fx_prepare(va_fx_job *j, float dt) __attribute__((weak));
int va_fx_confirm(va_fx_job *j) __attribute__((weak));
void va_fx_run(va_fx_job *j) __attribute__((weak));
int va_fx_finish(va_fx_job *j) __attribute__((weak));
void va_fx_counters(unsigned long long out[VA_FX_COUNTERS]) __attribute__((weak));
void fxg_after_clip(uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera) __attribute__((weak));   /* fx_gpu.c */
void sho_ptx_update_handle(uint32_t handle, float emit_dt, float sim_dt) __attribute__((weak));
int sho_ptx_mc_scan(uint32_t handle, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs) __attribute__((weak));
int sho_ptx_mc_prepare(uint32_t handle, uint32_t own_root, float emit_dt, sho_ptx_mc_refs *refs) __attribute__((weak));
void sho_ptx_mc_update(uint32_t handle, float emit_dt, float sim_dt, sho_ptx_mc_stats *st) __attribute__((weak));
void sho_ptx_mc_merge(const sho_ptx_mc_stats *st) __attribute__((weak));
unsigned sho_ptx_mc_pool_free(void) __attribute__((weak));
extern volatile int sho_debug_fight_mode __attribute__((weak));
uint64_t sho_pool_us(void);

/* ---- game addresses (REA) ------------------------------------------------------------- */
#define G_REGISTRY   0x089EE100u   /* owner registry, +8 list {+0 owner, +4 next} (08806790) */
#define G_RUNNING    0x089F7A90u   /* byte (08911CA8) */
#define G_RW         0x08CF8634u   /* RenderWare globals, +0xBC dirty frame list (08976C2C) */
#define G_ATOMIC_EXT 0x089F5440u   /* the game's block in an atomic, +20 material animations */
#define F_KEY_LERP   0x088E3E80u
/* FXUV (2026-11-21): the RenderWare UV animations of a material (RpUVAnim, registered by
 * 089CA71C from the interpolator infos at 08CF919C / 08CF91D0 in the module image:
 * type 0x1C0 linear and 0x1C1 parametric, key and record 0x20 bytes, no acquire/release).
 * Their interpolate callbacks (REA 089CBCA8 / 089CC094) are below as fm_uv_lerp. */
#define F_UV_LINEAR  0x089CBCA8u
#define F_UV_PARAM   0x089CC094u
#define F_ADVANCE    0x08945DDCu
#define F_POSE       0x0894A5E4u
#define F_BILLBOARDS 0x088E31ACu
#define F_PTX_UPDATE 0x088F1E24u
#define CB_FRAME_COPY10  0x08861788u
#define CB_FRAME_OWNER   0x0880747Cu
#define CB_FRAME_IDENT   0x08861F58u
#define CB_FRAME_OWNER30 0x08820288u
#define CB_FRAME_OBJ     0x08853F44u
#define CB_BONE_IDENT_A  0x08861810u
#define CB_BONE_IDENT_B  0x088202BCu
#define CB_BONE_IDENT_C  0x08853F68u
#define CB_BONE_OWNER    0x088074B0u
#define CB_BONE_USER     0x08861ED4u
#define CB_BONE_USER_Y   0x08861FACu
#define CB_SCALE_ONE     0x08861864u
#define CB_SCALE_OWNER   0x0880756Cu
#define CB_VALID_OWNER   0x08807650u
#define M_ACTIVE 0x6490u
#define M_SLOTS  0x3C0Cu
#define M_STRIDE 0x6Cu
enum { S_MODEL = 4, S_HIER = 8, S_BOUNDS = 12, S_ANIMATED = 16, S_PARTICLES = 32, S_DEF = 36, S_STAGE = 40,
       S_DONE = 44, S_HELD = 48, S_FLAGS = 52, S_ANCHOR = 56, S_FIXED = 60, S_FRAME_CB = 64, S_BONE_CB = 68,
       S_SCALE_CB = 72, S_VALID_CB = 80, S_USER = 92, S_SIZE = 0x6C };
enum { I_ANIM = 0, I_TIME = 4, I_NEXT = 8, I_TIMED_CB = 12, I_TIMED_DATA = 16, I_CB_TIME = 20, I_LOOP_CB = 24,
       I_LOOP_DATA = 28, I_RS = 36, I_KS = 40, I_TRACKS = 44, I_INTERP = 68, I_SIZE = 0x4C };
/* RwFrame: +3 flags, +4 parent, +0x10 local, +0x50 world, +0x98 child, +0x9C next, +0xA0 root */
enum { F_FLAGS = 3, F_PARENT = 4, F_LOCAL = 0x10, F_LTM = 0x50, F_CHILD = 0x98, F_NEXT = 0x9C, F_ROOT = 0xA0, F_SIZE = 0xA4 };

/* ---- guest memory (native pointers; no game code) -------------------------------------- */
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;
static inline const uint8_t *fm_rd(uint32_t a, uint32_t n){
    if (__builtin_expect(sho_spw.span >= n && a - sho_spw.lo <= sho_spw.span + 4u - n, 1)) return sho_spw.base + (a - PSP_RAM_BASE);
    return psp_mem_read_ptr(a, n);
}
static inline uint8_t *fm_wr(uint32_t a, uint32_t n){ return psp_mem_ptr(a, n); }
static inline void fm_mark(uint32_t a, uint32_t n){ psp_mem_mark_write(a, n); }
static inline uint32_t fm_lw(const uint8_t *p, unsigned o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float fm_lf(const uint8_t *p, unsigned o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void fm_sw(uint8_t *p, unsigned o, uint32_t v){ memcpy(p + o, &v, 4); }
static inline void fm_sf(uint8_t *p, unsigned o, float v){ memcpy(p + o, &v, 4); }
static inline uint32_t fm_w(uint32_t a, int *bad){ const uint8_t *p = fm_rd(a, 4); if (!p) { *bad = 1; return 0; } return fm_lw(p, 0); }
static inline float fm_f(uint32_t a, int *bad){ const uint8_t *p = fm_rd(a, 4); if (!p) { *bad = 1; return 0.0f; } return fm_lf(p, 0); }

/* ---- matrices: RwMatrix rows right, up, at, pos; word 3 the flags ---------------------- */
typedef struct { float f[16]; } fm_m;
static inline uint32_t fm_flags(const fm_m *m){ uint32_t v; memcpy(&v, &m->f[3], 4); return v; }
static inline void fm_set_flags(fm_m *m, uint32_t v){ memcpy(&m->f[3], &v, 4); }
static inline void fm_ident(fm_m *m){ memset(m, 0, sizeof *m); m->f[0] = m->f[5] = m->f[10] = m->f[15] = 1.0f; fm_set_flags(m, 0x20003u); }
static inline int fm_load(fm_m *m, uint32_t a){ const uint8_t *p = fm_rd(a, 64); if (!p) return 0; memcpy(m, p, 64); return 1; }
/* RwMatrixMultiply (08991D30): out = l then r, affine; flags = l & r */
static void fm_mul(fm_m *out, const fm_m *l, const fm_m *r){
    fm_m d;
    for (unsigned row = 0; row < 4; row++)
        for (unsigned c = 0; c < 3; c++) {
            const float v = (l->f[row * 4] * r->f[c] + l->f[row * 4 + 1] * r->f[4 + c]) + l->f[row * 4 + 2] * r->f[8 + c];
            d.f[row * 4 + c] = row == 3 ? v + r->f[12 + c] : v;
        }
    d.f[7] = d.f[11] = 0.0f; d.f[15] = 1.0f; fm_set_flags(&d, fm_flags(l) & fm_flags(r));
    *out = d;
}

/* ---- the items of one tick -------------------------------------------------------------- */
enum { LANE_PAR, LANE_SERIAL };
enum { AT_NONE, AT_PLACE, AT_GONE, AT_ANCHOR };
enum { W_MAX = 24 };   /* written objects listed per slot */
enum { R_UNMAPPED, R_NO_MODEL, R_BOUNDS, R_CALLBACK, R_TYPE, R_MAT_FORMAT, R_CLIP_FORMAT, R_CLIP_END, R_NO_KERNELS,
       R_GUEST_MAT, R_SHARED, R_FIGHT_TEST, R_COUNT };
static const char *const fm_reason_name[R_COUNT] = { "unmapped", "no_model", "bounds", "callback", "type", "mat_format", "clip_format",
    "clip_end", "no_kernels", "guest_mat", "shared", "fight_test" };
typedef struct {
    uint32_t slot, model, frame, root, hier, ip, particles, user, owner, anchor, fixed;
    uint32_t frame_cb, bone_cb, scale_cb, valid_cb;
    unsigned index, type, bone, lane, reason, plan, link, writes, mats;
    unsigned nmat;   /* FXLEAN: w[0..nmat) are the clone's material animations in the walk's order (fm_materials mode 0) */
    int lean;        /* FXLEAN: X advanced them from that list (no second walk) */
    uint16_t flags;
    int running;
    float step, before;
    fm_m m;
    uint32_t w[W_MAX];
    /* PTX-MC: the particle handle in X (ptx), the scan's verdict and references, X's counters */
    uint32_t clone_root;
    int ptx, ptx_scan;
    sho_ptx_mc_refs pref;
    sho_ptx_mc_stats pst;
    /* FXUV: UV animations the plan accepted (uv), met at all (uv_seen, also when the tick
     * declines them: the old-path sample), the interpolate callback of the first material
     * animation of an unknown format (diagnostic) */
    unsigned uv, uv_seen;
    uint32_t bad_interp;
    /* FXCLIPX: the clip as a job of X (clipx: the job runs in X, the tail finishes it) */
    int clipx;
    va_fx_job clip;
} fm_item;
typedef struct {
    uint32_t manager, camera;
    float dt;
    int uv_ok;   /* FXUV for this tick (sho_fxmc_uv, off on the old-path sample ticks) */
    int clip_ok;   /* FXCLIPX for this tick (sho_fxmc_clipx, the jobs spread, not an old-path sample tick) */
    int ptx_on;    /* fm_ptx_enabled() this tick */
    int cam_ok;    /* FXCLIPX: the camera frame and its root are no slot's (fm_clip_plan) */
    unsigned wave_next;   /* FXWAVE: the slot before whose tail the next wave is tried (n: none) */
    unsigned n;
    fm_item it[96];
} fm_tick;
static fm_tick fm_t;

/* ---- owners ------------------------------------------------------------------------------ */
/* 08807440 / 08806790: the user word when it is in the registry list, else 0 */
static uint32_t fm_owner(uint32_t user, int *bad){
    const uint32_t reg = fm_w(G_REGISTRY, bad);
    if (!reg) return 0;
    uint32_t n = fm_w(reg + 8u, bad);
    for (unsigned k = 0; n && k < 4096u; k++) {
        const uint8_t *p = fm_rd(n, 8);
        if (!p) { *bad = 1; return 0; }
        if (fm_lw(p, 0) == user) return user;
        n = fm_lw(p, 4);
    }
    return 0;
}
/* RpHAnimIDGetIndex (08949CCC), cached per slot index (an item writes only its own entry) */
typedef struct { uint32_t hier, nodes, id; int32_t count, index; } fm_bone_cache;
static fm_bone_cache fm_bones[96];
static int32_t fm_bone_index(unsigned si, uint32_t hier, uint32_t id, int *bad){
    const uint8_t *h = fm_rd(hier, 0x14);
    if (!h) { *bad = 1; return -1; }
    const int32_t count = (int32_t)fm_lw(h, 4); const uint32_t nodes = fm_lw(h, 0x10);
    fm_bone_cache *c = &fm_bones[si % 96u];
    if (c->hier == hier && c->nodes == nodes && c->count == count && c->id == id) {
        if (c->index < 0) return -1;
        const uint8_t *nd = fm_rd(nodes + 16u * (uint32_t)c->index, 4);
        if (nd && fm_lw(nd, 0) == id) return c->index;
    }
    int32_t index = -1;
    if (count > 0 && count <= 4096) {
        const uint8_t *nd = fm_rd(nodes, 16u * (uint32_t)count);
        if (!nd) { *bad = 1; return -1; }
        for (int32_t i = 0; i < count; i++) if (fm_lw(nd, 16u * (uint32_t)i) == id) { index = i; break; }
    }
    c->hier = hier; c->nodes = nodes; c->count = count; c->id = id; c->index = index;
    return index;
}

/* ---- callbacks (each a small game accessor, read from REA; fx_native.c lists them) ------- */
static int fm_known_frame(uint32_t f){
    return f == 0u || f == CB_FRAME_COPY10 || f == CB_FRAME_OWNER || f == CB_FRAME_IDENT || f == CB_FRAME_OWNER30 || f == CB_FRAME_OBJ;
}
static int fm_known_bone(uint32_t f){
    return f == 0u || f == CB_BONE_IDENT_A || f == CB_BONE_IDENT_B || f == CB_BONE_IDENT_C || f == CB_BONE_OWNER || f == CB_BONE_USER || f == CB_BONE_USER_Y;
}
static int fm_frame_matrix(const fm_item *s, fm_m *out, int *bad){
    switch (s->frame_cb) {
    case CB_FRAME_COPY10: return fm_load(out, s->user + 0x10u) || (*bad = 1, 0);
    case CB_FRAME_IDENT: fm_ident(out); return 1;
    case CB_FRAME_OWNER: {
        if (!s->owner) return 0;
        const uint32_t f = fm_w(s->owner + 0x38u, bad);
        return (f && fm_load(out, f + 0x10u)) || (*bad = 1, 0);
    }
    case CB_FRAME_OWNER30: {
        if (!s->user) return 0;
        const uint32_t f = fm_w(s->user + 0x38u, bad);
        return (f && fm_load(out, f + 0x10u)) || (*bad = 1, 0);
    }
    case CB_FRAME_OBJ: {
        const uint8_t *p = fm_rd(s->user + 0x30u, 0x58);
        if (!p) { *bad = 1; return 0; }
        memcpy(out, p, 64);
        for (unsigned k = 0; k < 3; k++) out->f[12 + k] += fm_lf(p, 0x4Cu + 4u * k);
        fm_set_flags(out, fm_flags(out) & 0xFFFDFFFFu);
        return 1;
    }
    }
    return 0;
}
static int fm_bone_matrix(const fm_item *s, fm_m *out, int *bad){
    const uint32_t id = s->bone == 0xFFu ? 9999u : s->bone;
    switch (s->bone_cb) {
    case CB_BONE_IDENT_A: case CB_BONE_IDENT_B: case CB_BONE_IDENT_C: fm_ident(out); return 1;
    case CB_BONE_USER: return fm_load(out, s->user) || (*bad = 1, 0);
    case CB_BONE_USER_Y: {
        const uint8_t *p = fm_rd(s->user, 0x44);
        if (!p) { *bad = 1; return 0; }
        memcpy(out, p, 64); out->f[13] = fm_lf(p, 0x40);
        return 1;
    }
    case CB_BONE_OWNER: {
        if (!s->owner) return 0;
        const uint32_t h = fm_w(s->owner + 0xE0u, bad);
        if (!h) return 0;
        const int32_t i = fm_bone_index(s->index, h, id, bad);
        if (*bad) return 0;
        if (i < 0) { fm_ident(out); return 1; }
        const uint32_t count = fm_w(h + 4u, bad), mats = fm_w(h + 8u, bad);
        if ((uint32_t)i >= count) return 0;
        return fm_load(out, mats + 64u * (uint32_t)i) || (*bad = 1, 0);
    }
    }
    return 0;
}
/* 088694A0, reads only: what the attach will write (AT_*), -1 an input unreadable */
static int fm_attach_plan(const fm_item *s, fm_m *out, int *bad){
    if (s->type == 3u || s->type == 4u) return AT_NONE;
    if (s->fixed) return fm_load(out, s->fixed) ? AT_PLACE : -1;
    if (!s->frame_cb) return AT_NONE;
    if (s->valid_cb && !s->owner) return AT_GONE;
    fm_m base;
    if (s->type == 0u || s->type == 1u) {
        fm_m bone;
        if (!fm_frame_matrix(s, &base, bad) || !fm_bone_matrix(s, &bone, bad)) return -1;
        if (s->type == 0u) { fm_mul(out, &bone, &base); return AT_PLACE; }
        /* the bone turned about its own position p: rotation R, position p - p R */
        const float p[3] = { bone.f[12], bone.f[13], bone.f[14] };
        fm_m turn = bone;
        for (unsigned c = 0; c < 3; c++) turn.f[12 + c] = p[c] - ((p[0] * bone.f[c] + p[1] * bone.f[4 + c]) + p[2] * bone.f[8 + c]);
        fm_set_flags(&turn, fm_flags(&bone) & 0xFFFDFFFFu);
        turn.f[7] = turn.f[11] = 0.0f; turn.f[15] = 1.0f;
        fm_mul(out, &turn, &base);
        return AT_PLACE;
    }
    if (s->flags & 6u) {   /* anchored, refreshed through the frame callback */
        if (!fm_frame_matrix(s, out, bad) || !fm_rd(s->anchor, 64)) return -1;
        return AT_ANCHOR;
    }
    return fm_load(out, s->anchor) ? AT_PLACE : -1;
}

/* ---- colour-key material animations (RtAnimInterpolatorAddAnimTime 08945DDC over keys of
 * 088E3E80: prev +0, time +4, values +8..+24) ------------------------------------------------ */
static int fm_colour_ok(uint32_t ipa){
    const uint8_t *ip = fm_rd(ipa, I_SIZE);
    if (!ip || fm_lw(ip, I_INTERP) != F_KEY_LERP || fm_lw(ip, I_KS) != 24u || fm_lw(ip, I_RS) < 24u) return 0;
    const int32_t tracks = (int32_t)fm_lw(ip, I_TRACKS);
    if (tracks <= 0 || tracks > 64) return 0;
    const uint8_t *a = fm_rd(fm_lw(ip, I_ANIM), 24);
    if (!a || !(fm_lf(a, 12) > 0.0f)) return 0;
    const uint32_t frames = fm_lw(a, 4);
    return frames >= 2u * (uint32_t)tracks && frames < 65536u && fm_rd(fm_lw(a, 16), frames * 24u) && fm_rd(ipa + I_SIZE, (uint32_t)tracks * fm_lw(ip, I_RS));
}
/* FXUV: a UV animation the advance below can take: its interpolator as the info's key reset
 * (0894588C) sets it up, so the reset here (keys only) leaves the same header; the info's
 * +0x30 (acquire/release, 08945474 / 089454A0) empty; tracks, keys and records readable */
enum { MK_NONE, MK_COLOUR, MK_UV_LINEAR, MK_UV_PARAM };
static int fm_uv_ok(uint32_t ipa, const uint8_t *ip){
    const uint32_t interp = fm_lw(ip, I_INTERP), rs = fm_lw(ip, I_RS), ks = fm_lw(ip, I_KS);
    if (rs != 0x20u || ks != 0x20u) return 0;
    const int32_t tracks = (int32_t)fm_lw(ip, I_TRACKS);
    if (tracks <= 0 || tracks > 64) return 0;
    const uint8_t *a = fm_rd(fm_lw(ip, I_ANIM), 24);
    if (!a || !(fm_lf(a, 12) > 0.0f)) return 0;
    const uint8_t *info = fm_rd(fm_lw(a, 0), 0x34);
    if (!info || fm_lw(info, 4) != rs || fm_lw(info, 8) != ks || fm_lw(info, 0x14) != interp || fm_lw(info, 0x30)) return 0;
    if (fm_lw(ip, 0x3C) != fm_lw(info, 0x0C) || fm_lw(ip, 0x40) != fm_lw(info, 0x10) || fm_lw(ip, 0x48) != fm_lw(info, 0x18)) return 0;
    const uint32_t frames = fm_lw(a, 4);
    return frames >= 2u * (uint32_t)tracks && frames < 65536u && fm_rd(fm_lw(a, 16), frames * ks) && fm_rd(ipa + I_SIZE, (uint32_t)tracks * rs);
}
/* the format of a material animation (MK_*); *uv_seen: a UV one, taken or not */
static unsigned fm_mat_kind(uint32_t ipa, int uv_ok, unsigned *uv_seen){
    const uint8_t *ip = fm_rd(ipa, I_SIZE);
    if (!ip) return MK_NONE;
    const uint32_t interp = fm_lw(ip, I_INTERP);
    if (interp == F_KEY_LERP) return fm_colour_ok(ipa) ? MK_COLOUR : MK_NONE;
    if (interp != F_UV_LINEAR && interp != F_UV_PARAM) return MK_NONE;
    if (!fm_uv_ok(ipa, ip)) return MK_NONE;
    ++*uv_seen;
    if (!uv_ok) return MK_NONE;
    return interp == F_UV_LINEAR ? MK_UV_LINEAR : MK_UV_PARAM;
}
/* would advancing ipa by dt run game code (acquire/release on a key reset, timed or loop
 * callback)? The same float steps as the advance below. */
static int fm_colour_needs_game(uint32_t ipa, float dt, int *bad){
    if (!(dt > 0.0f)) return 0;
    const uint8_t *ip = fm_rd(ipa, I_SIZE);
    if (!ip) { *bad = 1; return 1; }
    const uint32_t anim = fm_lw(ip, I_ANIM);
    const uint8_t *a = fm_rd(anim, 24);
    if (!a) { *bad = 1; return 1; }
    const float duration = fm_lf(a, 12), when = fm_lf(ip, I_CB_TIME), before = fm_lf(ip, I_TIME);
    float time = before + dt;
    int hit = before < when && when <= time, looped = 0;
    if (time > duration) { do { time -= duration; hit |= when <= time; looped = 1; } while (time > duration); }
    /* the colour-key type 0xA02 (REA 088E43F4) registers +0x30 = 0 (089450E0 copies 13 words):
     * no acquire/release can run for an animation fm_colour_ok accepted */
    if (hit && fm_lw(ip, I_TIMED_CB)) return 1;
    if (looped && fm_lw(ip, I_LOOP_CB)) return 1;
    return *bad;
}
/* RtAnimInterpolatorSetCurrentAnim's key reset (0894588C), keys only (no acquire/release:
 * the plan sent every slot that has one to the SERIAL lane) */
static void fm_colour_reset(uint8_t *ip, uint32_t ipa, uint32_t anim, const uint8_t *a){
    const uint32_t keys = fm_lw(a, 16), tracks = fm_lw(ip, I_TRACKS), rs = fm_lw(ip, I_RS), ks = fm_lw(ip, I_KS);
    fm_sw(ip, I_ANIM, anim); fm_sf(ip, I_TIME, 0.0f);
    uint8_t *rec = fm_wr(ipa + I_SIZE, tracks * rs);
    if (rec) {
        for (uint32_t k = 0; k < tracks; k++) { fm_sw(rec + k * rs, 0, keys + k * ks); fm_sw(rec + k * rs, 4, keys + (k + tracks) * ks); }
        fm_mark(ipa + I_SIZE, tracks * rs);
    }
    fm_sw(ip, I_NEXT, keys + tracks * ks * 2u);
    fm_mark(ipa, I_SIZE);
}
static unsigned fm_colour_advance(uint32_t ipa, float dt){
    if (!(dt > 0.0f)) return 0;
    uint8_t *ip = fm_wr(ipa, I_SIZE);
    if (!ip) return 1;
    const uint32_t anim = fm_lw(ip, I_ANIM);
    const uint8_t *a = fm_rd(anim, 24);
    if (!a) return 1;
    const float duration = fm_lf(a, 12), before = fm_lf(ip, I_TIME);
    float time = before + dt;
    fm_sf(ip, I_TIME, time);
    if (time > duration) {
        do time -= duration; while (time > duration);
        fm_colour_reset(ip, ipa, anim, a);
        fm_sf(ip, I_TIME, time);
    }
    if (!fm_lw(ip, I_NEXT)) { time = fm_lf(ip, I_TIME); fm_colour_reset(ip, ipa, anim, a); fm_sf(ip, I_TIME, time); }
    const uint32_t tracks = fm_lw(ip, I_TRACKS), rs = fm_lw(ip, I_RS), ks = fm_lw(ip, I_KS);
    const uint32_t keys = fm_lw(a, 16), frames = fm_lw(a, 4), end = keys + frames * ks;
    const uint8_t *kb = fm_rd(keys, frames * ks);
    uint8_t *rec = fm_wr(ipa + I_SIZE, tracks * rs);
    if (!kb || !rec || !tracks) return 1;
    time = fm_lf(ip, I_TIME);
    /* every key whose predecessor's time has passed replaces that predecessor in its track */
    uint32_t cursor = fm_lw(ip, I_NEXT), which = 0;
    while (cursor >= keys && cursor < end) {
        const uint32_t prev = fm_lw(kb, cursor - keys);
        if (prev < keys || prev >= end || !(fm_lf(kb, prev - keys + 4u) <= time)) break;
        uint8_t *pair = 0;
        for (uint32_t tries = 0; tries < tracks; tries++) {
            uint8_t *q = rec + which * rs;
            if (++which == tracks) which = 0;
            if (fm_lw(q, 4) == prev) { pair = q; break; }
        }
        if (!pair) break;
        fm_sw(pair, 0, prev); fm_sw(pair, 4, cursor);
        cursor = fm_lw(ip, I_NEXT) + ks; fm_sw(ip, I_NEXT, cursor);
    }
    const uint32_t interp = fm_lw(ip, I_INTERP);
    if (interp == F_UV_LINEAR || interp == F_UV_PARAM) {
        /* FXUV: 089CBCA8 / 089CC094 per track: u = (time - t0) / (t1 - t0) (no guard, as the
         * game), the six values +8..+0x1C a + u (b - a); the parametric one's first value
         * (the angle) takes the shorter way: its difference moved into [-pi, pi] by 2 pi */
        for (uint32_t k = 0; k < tracks; k++) {
            uint8_t *r = rec + k * rs;
            const uint32_t la = fm_lw(r, 0), lb = fm_lw(r, 4);
            if (la < keys || la + 0x20u > end || lb < keys || lb + 0x20u > end) continue;
            const uint8_t *ka = kb + (la - keys), *kz = kb + (lb - keys);
            const float t0 = fm_lf(ka, 4), u = (time - t0) / (fm_lf(kz, 4) - t0);
            unsigned v = 8;
            if (interp == F_UV_PARAM) {
                float d = fm_lf(kz, 8) - fm_lf(ka, 8);
                if (d < -3.1415927f) d = d + 6.2831855f;
                else if (3.1415927f < d) d = d - 6.2831855f;
                fm_sf(r, 8, fm_lf(ka, 8) + d * u);
                v = 12;
            }
            for (; v < 0x20u; v += 4) { const float base = fm_lf(ka, v); fm_sf(r, v, base + u * (fm_lf(kz, v) - base)); }
        }
        fm_mark(ipa + I_SIZE, tracks * rs);
        fm_mark(ipa, I_SIZE);
        return 1;
    }
    /* 088E3E80 per track: values lerped by (time - t0) / |t1 - t0|, 0 under 0.02 */
    for (uint32_t k = 0; k < tracks; k++) {
        uint8_t *r = rec + k * rs;
        const uint32_t la = fm_lw(r, 0), lb = fm_lw(r, 4);
        if (la < keys || la >= end || lb < keys || lb >= end) continue;
        const uint8_t *ka = kb + (la - keys), *kz = kb + (lb - keys);
        const float t0 = fm_lf(ka, 4);
        float span = fm_lf(kz, 4) - t0;
        if (span < 0.0f) span = -span;
        const float s = span < 0.02f ? 0.0f : (time - t0) / span;
        for (unsigned v = 8; v < 24; v += 4) { const float base = fm_lf(ka, v); fm_sf(r, v, (fm_lf(kz, v) - base) * s + base); }
    }
    fm_mark(ipa + I_SIZE, tracks * rs);
    fm_mark(ipa, I_SIZE);
    return 1;
}
/* 088E0124 > 0895AFEC > 088E00E0 > 088DFFF8 over the clone's atomics.
 * mode 0 check (formats, game code ahead, the interpolators into it->w), 1 advance */
static int fm_materials(fm_item *it, int mode, int uv_ok, int *bad, int *game){
    const float dt = it->step, step = dt < 0.0f ? 0.02f : dt <= 2.0f ? dt : 2.0f;
    const uint32_t ext = fm_w(G_ATOMIC_EXT, bad), head = it->model + 8u;
    unsigned guard = 0;
    for (uint32_t link = fm_w(head, bad); link != head && !*bad && guard < 64u; guard++) {
        const uint32_t atomic = link - 64u;
        link = fm_w(link, bad);
        if (!atomic) break;
        const uint32_t block = fm_w(atomic + ext + 20u, bad);
        if (!block) continue;
        for (int set = 0; set < 2; set++) {
            const int32_t many = (int32_t)fm_w(block + (set ? 0u : 4u), bad);
            for (int32_t i = 0; i < many && i < 256 && !*bad; i++) {
                const uint32_t list = set ? fm_w(block + 12u + 4u * fm_w(block + 48u, bad), bad) : fm_w(block + 24u + 4u * fm_w(block + 52u, bad), bad);
                const uint32_t anim = fm_w(list + 4u * (uint32_t)i, bad);
                if (!anim || *bad) continue;
                if (mode == 0) {
                    const unsigned kind = fm_mat_kind(anim, uv_ok, &it->uv_seen);
                    if (kind == MK_NONE) {
                        if (!it->bad_interp) { const uint8_t *ip = fm_rd(anim, I_SIZE); it->bad_interp = ip ? fm_lw(ip, I_INTERP) : 1u; }
                        return 0;
                    }
                    if (kind != MK_COLOUR) it->uv++;
                    /* one interpolator twice in one clone: advanced twice; the prediction above
                     * covers one step only, so such a slot is the old path's */
                    for (unsigned k = 0; k < it->writes; k++) if (it->w[k] == anim) { *game = 1; return 1; }
                    if (it->writes >= W_MAX) { *game = 1; return 1; }
                    it->w[it->writes++] = anim;
                    if (fm_colour_needs_game(anim, step, bad)) { *game = 1; return 1; }
                } else it->mats += fm_colour_advance(anim, step);
            }
        }
    }
    return !*bad;
}

/* ---- the clip's acceptance (anim_vita.c va_advance: standard or the game's scaled keys) -- */
static int fm_clip_ok(uint32_t ipa, float *duration){
    const uint8_t *ip = fm_rd(ipa, I_SIZE);
    if (!ip) return 0;
    const uint32_t interp = fm_lw(ip, I_INTERP), rs = fm_lw(ip, I_RS), ks = fm_lw(ip, I_KS);
    const int32_t nodes = (int32_t)fm_lw(ip, I_TRACKS);
    if (!((interp == 0x0894AE10u && rs == 0x24u && ks == 0x24u) || (interp == 0x088E61D8u && rs == 0x30u && ks == 0x30u))) return 0;
    if (nodes <= 0 || nodes > 512) return 0;
    const uint8_t *a = fm_rd(fm_lw(ip, I_ANIM), 24);
    if (!a || !(fm_lf(a, 12) > 0.0f)) return 0;
    *duration = fm_lf(a, 12);
    return 1;
}

/* ---- P: plan one slot (reads only, except its own bone cache entry) ----------------------- */
static void fm_serial(fm_item *it, unsigned why){ it->lane = LANE_SERIAL; it->reason = why; }
/* vrw209 (diagnostic, every 8th tick): what one slot's P job spends its time on, summed over the jobs on every thread:
 * [0] slot, definition, callbacks, owner; [1] the material walk (fm_materials mode 0); [2] clip check, attach plan,
 * frame and root; [3] the clip's scan (va_fx_scan); [4] the particle scan (sho_ptx_mc_scan). PERF FXPLAN. */
static int fmp_on;
static uint64_t fmp_us[5], fmp_items, fmp_ticks;
static inline void fmp_lap(unsigned k, uint64_t *t){ if (!fmp_on) return; const uint64_t n = sho_pool_us(); __atomic_fetch_add(&fmp_us[k], n - *t, __ATOMIC_RELAXED); *t = n; }
static void fm_plan(void *ctx, unsigned i){
    uint64_t fmp_t = fmp_on ? sho_pool_us() : 0u;
    if (fmp_on) __atomic_fetch_add(&fmp_items, 1u, __ATOMIC_RELAXED);
    fm_tick *t = ctx;
    fm_item *s = &t->it[i];
    const uint32_t slot = s->slot;
    s->lane = LANE_PAR; s->writes = 0; s->link = 0; s->mats = 0; s->ip = 0; s->running = 0; s->nmat = 0; s->lean = 0;
    s->uv = s->uv_seen = 0; s->bad_interp = 0;
    s->clipx = 0; s->clip.scan = 0; s->clip.ready = 0;
    if (!va_advance || !va_pose || !va_billboards) { fm_serial(s, R_NO_KERNELS); return; }
    const uint8_t *sp = fm_rd(slot, S_SIZE);
    if (!sp) { fm_serial(s, R_UNMAPPED); return; }
    int bad = 0;
    s->model = fm_lw(sp, S_MODEL); s->hier = fm_lw(sp, S_HIER); s->particles = fm_lw(sp, S_PARTICLES);
    s->user = fm_lw(sp, S_USER); s->anchor = fm_lw(sp, S_ANCHOR); s->fixed = fm_lw(sp, S_FIXED);
    s->frame_cb = fm_lw(sp, S_FRAME_CB); s->bone_cb = fm_lw(sp, S_BONE_CB); s->scale_cb = fm_lw(sp, S_SCALE_CB); s->valid_cb = fm_lw(sp, S_VALID_CB);
    memcpy(&s->flags, sp + S_FLAGS, 2);
    s->owner = 0;
    if (!s->model) { fm_serial(s, R_NO_MODEL); return; }
    if (s->particles && !sho_ptx_update_handle) { fm_serial(s, R_NO_KERNELS); return; }   /* PTX-MC: no particle system linked: never the game's 088F1E24 here */
    if (fm_lw(sp, S_BOUNDS)) { fm_serial(s, R_BOUNDS); return; }
    const uint8_t *e = fm_rd(fm_lw(sp, S_DEF) + 4u + 4u * sp[S_STAGE], 2);
    if (!e) { fm_serial(s, R_UNMAPPED); return; }
    s->type = e[0]; s->bone = e[1];
    if (s->type > 4u) { fm_serial(s, R_TYPE); return; }
    if (!fm_known_frame(s->frame_cb) || !fm_known_bone(s->bone_cb) ||
        !(s->scale_cb == 0u || s->scale_cb == CB_SCALE_ONE || s->scale_cb == CB_SCALE_OWNER) ||
        !(s->valid_cb == 0u || s->valid_cb == CB_VALID_OWNER)) { fm_serial(s, R_CALLBACK); return; }
    if (s->frame_cb == CB_FRAME_OWNER || s->bone_cb == CB_BONE_OWNER || s->scale_cb == CB_SCALE_OWNER || s->valid_cb == CB_VALID_OWNER)
        s->owner = fm_owner(s->user, &bad);
    if (bad) { fm_serial(s, R_UNMAPPED); return; }
    if (s->type <= 2u && !s->fixed && s->frame_cb && !(s->valid_cb && !s->owner)) {   /* the game would read its uninitialised stack */
        if ((s->frame_cb == CB_FRAME_OWNER || (s->type <= 1u && s->bone_cb == CB_BONE_OWNER)) && !s->owner) { fm_serial(s, R_CALLBACK); return; }
        if (s->frame_cb == CB_FRAME_OWNER30 && !s->user) { fm_serial(s, R_CALLBACK); return; }
        if (s->type <= 1u && !s->bone_cb) { fm_serial(s, R_CALLBACK); return; }
    }
    float scale = 1.0f;
    if (s->scale_cb == CB_SCALE_OWNER && s->owner) scale = fm_f(s->owner + 400u, &bad) * fm_f(s->owner + 0x2A0u, &bad);
    s->step = scale * t->dt;
    int game = 0;
    fmp_lap(0, &fmp_t);
    const int mats_ok = fm_materials(s, 0, t->uv_ok, &bad, &game);
    fmp_lap(1, &fmp_t);
    if (!mats_ok) { fm_serial(s, bad ? R_UNMAPPED : R_MAT_FORMAT); return; }
    if (game) { fm_serial(s, R_GUEST_MAT); return; }
    s->nmat = s->writes;   /* FXLEAN: the walk above listed every animation it met (a PAR slot's walk ran to its end) */
    s->before = 0.0f;
    if (fm_lw(sp, S_ANIMATED) && s->hier) {
        const uint8_t *rb = fm_rd(G_RUNNING, 1);
        if (!rb) { fm_serial(s, R_UNMAPPED); return; }
        s->running = rb[0] != 0;
        if (s->running) {
            s->ip = fm_w(s->hier + 0x20u, &bad);
            float duration;
            if (bad || !fm_clip_ok(s->ip, &duration)) { fm_serial(s, bad ? R_UNMAPPED : R_CLIP_FORMAT); return; }
            s->before = fm_f(s->ip + I_TIME, &bad);
            if (!(s->flags & 1u) && s->step > 0.0f) {   /* the clip ends on this tick: once per life, the old path */
                float tm = s->before + s->step;
                if (duration < tm) do tm -= duration; while (duration < tm);
                if (tm < s->before) { fm_serial(s, R_CLIP_END); return; }
            }
        }
    }
    s->frame = fm_w(s->model + 4u, &bad);
    if (bad) { fm_serial(s, R_UNMAPPED); return; }
    const int plan = fm_attach_plan(s, &s->m, &bad);
    if (plan < 0) { fm_serial(s, bad ? R_UNMAPPED : R_CALLBACK); return; }
    s->plan = (unsigned)plan;
    s->root = 0;
    if (s->frame) {
        const uint8_t *f = fm_rd(s->frame, F_SIZE);
        if (!f) { fm_serial(s, R_UNMAPPED); return; }
        s->root = fm_lw(f, F_ROOT);
        if (!fm_rd(s->root, 0x10)) { fm_serial(s, R_UNMAPPED); return; }
    }
    /* the objects X writes besides the slot itself: frame, root, anchor (interpolators are in) */
    if (s->writes + 3u > W_MAX) { fm_serial(s, R_SHARED); return; }
    if (s->frame) { s->w[s->writes++] = s->frame; s->w[s->writes++] = s->root; }
    if (plan == AT_ANCHOR) s->w[s->writes++] = s->anchor;
    /* FXCLIPX: the clip's objects fit a job of X (reads only) */
    fmp_lap(2, &fmp_t);
    if (t->clip_ok && s->running && va_fx_scan) va_fx_scan(&s->clip, s->ip, s->hier, s->model, t->camera);
    fmp_lap(3, &fmp_t);
}

/* ---- R: an object written by two slots -> both serial (CPU0) ------------------------------ */
static void fm_resolve(fm_tick *t){
    enum { H = 1024 };
    static uint32_t key[H]; static uint8_t who[H]; static uint16_t epoch_of[H]; static uint16_t epoch;
    if (++epoch == 0) { memset(epoch_of, 0, sizeof epoch_of); epoch = 1; }
    for (unsigned i = 0; i < t->n; i++) {
        fm_item *s = &t->it[i];
        for (unsigned k = 0; k < s->writes; k++) {
            const uint32_t a = s->w[k];
            if (!a) continue;
            for (unsigned h = (a >> 2) * 2654435761u >> 22, probe = 0; probe < H; probe++, h = (h + 1u) & (H - 1u)) {
                if (epoch_of[h] != epoch) { epoch_of[h] = epoch; key[h] = a; who[h] = (uint8_t)i; break; }
                if (key[h] == a) {
                    if (who[h] != i) { fm_serial(&t->it[who[h]], R_SHARED); fm_serial(s, R_SHARED); }
                    break;
                }
            }
        }
    }
}

/* ---- PTX-MC: the particle handle of a slot in X ------------------------------------------- */
static int fm_ptx_enabled(void){
    return FXMC_PRESYNC && sho_fxmc_ptx_parallel && sho_ptx_mc_scan && sho_ptx_mc_prepare && sho_ptx_mc_update && sho_ptx_mc_merge && sho_ptx_mc_pool_free;
}
/* P, after fm_plan: every slot with particles is scanned (reads only); a PAR slot's verdict
 * counts, a SERIAL slot's sets are listed for R */
static void fm_plan_job(void *ctx, unsigned i){
    fm_tick *t = ctx;
    fm_item *s = &t->it[i];
    fm_plan(ctx, i);
    s->ptx = 0; s->ptx_scan = PTXMC_NO; s->clone_root = 0; s->pref.nsets = s->pref.nroots = 0; s->pref.incomplete = 0;
    const uint8_t *sp = fm_rd(s->slot, S_SIZE);
    if (!sp) return;
    int bad = 0;
    const uint32_t model = fm_lw(sp, S_MODEL), frame = model ? fm_w(model + 4u, &bad) : 0u;
    s->clone_root = frame && !bad ? fm_w(frame + F_ROOT, &bad) : 0u;
    if (bad) s->clone_root = 0;
    const uint32_t particles = fm_lw(sp, S_PARTICLES);
    if (!particles) return;
    const int par = s->lane == LANE_PAR;   /* a SERIAL slot's step is unknown here: its sets' headroom is all they lack */
    uint64_t fmp_t = fmp_on ? sho_pool_us() : 0u;
    s->ptx_scan = sho_ptx_mc_scan(particles, par ? s->root : 0u, par ? s->step : -1.0f, &s->pref);
    fmp_lap(4, &fmp_t);
}
static uint64_t st_ptx_x, st_ptx_warm, st_ptx_no, st_ptx_conflict, st_ptx_off;
/* R, CPU0: missing sets made; a handle stays serial when a set of it is another slot's too,
 * or a root it reads is another slot's clone root or written by another PAR slot's X */
static void fm_ptx_resolve(fm_tick *t){
    enum { H = 8192, MULTI = 0xFFu };
    static uint32_t key[H]; static uint8_t who[H]; static uint16_t epoch_of[H]; static uint16_t epoch;
    if (++epoch == 0) { memset(epoch_of, 0, sizeof epoch_of); epoch = 1; }
    int ok = 1;
    unsigned headroom = 0;
    for (unsigned i = 0; i < t->n; i++) {
        fm_item *s = &t->it[i];
        if (s->lane == LANE_PAR && s->particles && s->ptx_scan == PTXMC_WARM) { s->ptx_scan = sho_ptx_mc_prepare(s->particles, s->root, s->step, &s->pref); st_ptx_warm++; }
        if (s->pref.incomplete) ok = 0;
        headroom += s->pref.headroom;
    }
    /* the pool: with room for every set's growth this tick no allocation can fail, so the
     * order in which the jobs take blocks does not matter (game logs: at most 71 of 320 used) */
    if (headroom > sho_ptx_mc_pool_free()) ok = 0;
    /* owners: sets (every slot), clone roots (every slot), X's writes (PAR slots) */
    for (unsigned i = 0; i < t->n && ok; i++) {
        fm_item *s = &t->it[i];
        for (unsigned k = 0, n = s->pref.nsets + 1u + (s->lane == LANE_PAR ? s->writes : 0u); k < n && ok; k++) {
            const uint32_t a = k < s->pref.nsets ? s->pref.sets[k] : k == s->pref.nsets ? s->clone_root : s->w[k - s->pref.nsets - 1u];
            if (!a) continue;
            unsigned probe = 0;
            for (unsigned h = (a >> 2) * 2654435761u >> 19; probe < H; probe++, h = (h + 1u) & (H - 1u)) {
                if (epoch_of[h] != epoch) { epoch_of[h] = epoch; key[h] = a; who[h] = (uint8_t)i; break; }
                if (key[h] == a) { if (who[h] != i) who[h] = MULTI; break; }
            }
            if (probe == H) ok = 0;
        }
    }
    for (unsigned i = 0; i < t->n; i++) {
        fm_item *s = &t->it[i];
        if (s->lane != LANE_PAR || !s->particles) continue;
        if (s->ptx_scan != PTXMC_OK) { st_ptx_no++; continue; }
        if (!ok) { st_ptx_off++; continue; }
        int clash = 0;
        for (unsigned k = 0; k < s->pref.nsets + s->pref.nroots && !clash; k++) {
            const int is_set = k < s->pref.nsets;
            const uint32_t a = is_set ? s->pref.sets[k] : s->pref.roots[k - s->pref.nsets];
            for (unsigned h = (a >> 2) * 2654435761u >> 19, probe = 0; probe < H; probe++, h = (h + 1u) & (H - 1u)) {
                if (epoch_of[h] != epoch) break;   /* a read root nobody owns */
                if (key[h] == a) { clash = is_set ? who[h] == MULTI : who[h] != i; break; }
            }
        }
        if (clash) { st_ptx_conflict++; continue; }
        s->ptx = 1;
    }
}

/* ---- FXCLIPX: which clips run in X (CPU0, after R) ------------------------------------------ */
/* The clip of a PAR slot moves from the tail into the slot's X job (after its attach,
 * materials, presync and particles, as in the tail) when nothing the tail does before the
 * slot's turn can see the difference:
 *  - every slot before it in slot order has a tail without game code and without a clip:
 *    no SERIAL slot (the caller's path, game code), no clip left in the tail (its residual
 *    paths call the game), no particle update left in the tail that reads a frame root of
 *    another slot (or one whose reads are not known);
 *  - its own particles ran in X (they read the clone before its clip, as in the tail);
 *  - the job's objects are nobody else's in X: the interpolator and hierarchy are not
 *    written by another slot's X (materials, attach, anchor) nor another job's, the
 *    clone root is this slot's alone, the camera frame and its root are no slot's;
 *  - va_fx_prepare / va_fx_confirm (anim_vita.c): no game code in this clip this tick,
 *    the host lookups done here.
 * The first slot that fails the test keeps its clip in the tail and every later one too.
 * The camera tree is synced (va_fx_camera) before the first prepare: what that first
 * clip's billboards would do in the tail, after tails that cannot touch the camera. */
enum { CX_H = 1024, CX_MULTI = 0xFFu };
static uint32_t cx_key[CX_H]; static uint8_t cx_who[CX_H]; static uint16_t cx_epoch_of[CX_H], cx_epoch;
static int cx_find(uint32_t a){   /* owner, -1 none */
    for (unsigned h = (a >> 2) * 2654435761u >> 22, probe = 0; probe < CX_H; probe++, h = (h + 1u) & (CX_H - 1u)) {
        if (cx_epoch_of[h] != cx_epoch) return -1;
        if (cx_key[h] == a) return cx_who[h];
    }
    return CX_MULTI;
}
static void cx_put(uint32_t a, unsigned who){
    if (!a) return;
    for (unsigned h = (a >> 2) * 2654435761u >> 22, probe = 0; probe < CX_H; probe++, h = (h + 1u) & (CX_H - 1u)) {
        if (cx_epoch_of[h] != cx_epoch) { cx_epoch_of[h] = cx_epoch; cx_key[h] = a; cx_who[h] = (uint8_t)who; return; }
        if (cx_key[h] == a) { if (cx_who[h] != who) cx_who[h] = CX_MULTI; return; }
    }
}
static uint64_t st_cx_ticks, st_cx_x, st_cx_t, st_cx_blocked, st_cx_noscan, st_cx_ptx, st_cx_owner, st_cx_prep_no, st_cx_lost, st_cx_cam,
                st_cx_fin_t;   /* finish returned -1: the clip ran in the tail after all */
/* sampled CPU0 cost of the clips (every 8th tick, fm_clip_timed): [0] old (every clip in
 * the tail: mode old, or the old-path sample tick of mode new, 1 in 8 of the sampled),
 * [1] new (the decision pass, the finishes of jobs, the clips left in the tail); sampled
 * ticks with clips, us, clips, the dearest tick */
static uint64_t st_cx_s_ticks[2], st_cx_s_us[2], st_cx_s_clips[2], st_cx_s_max[2];
static int fm_clip_timed;   /* 0 none, 1 an old-path sample tick, 2 new */
static uint64_t fm_clip_us, fm_clip_n;   /* this sampled tick */
static void fm_clip_plan(fm_tick *t, int ptx){
    if (!t->clip_ok) return;
    st_cx_ticks++;
    if (++cx_epoch == 0) { memset(cx_epoch_of, 0, sizeof cx_epoch_of); cx_epoch = 1; }
    for (unsigned i = 0; i < t->n; i++) {
        const fm_item *s = &t->it[i];
        cx_put(s->clone_root, i);
        if (s->lane == LANE_PAR) for (unsigned k = 0; k < s->writes; k++) cx_put(s->w[k], i);
    }
    int cam_ok = 1;
    if (t->camera) {
        int bad = 0;
        const uint32_t cr = fm_w(t->camera + F_ROOT, &bad);
        cam_ok = !bad && cx_find(t->camera) < 0 && cx_find(cr) < 0;
    }
    if (!cam_ok) st_cx_cam++;
    t->cam_ok = cam_ok;
    int blocked = !cam_ok, synced = 0;
    unsigned last = t->n;   /* the first slot after which no job may run */
    unsigned first_block = t->n;   /* FXWAVE: the first slot whose tail stops the jobs after it */
    for (unsigned i = 0; i < t->n; i++) {
        fm_item *s = &t->it[i];
        s->clipx = 0;
        if (s->lane == LANE_SERIAL) { if (!blocked && first_block == t->n) first_block = i; blocked = 1; continue; }
        if (s->running) {
            int ok = !blocked;
            if (ok && !s->clip.scan) { ok = 0; st_cx_noscan++; }
            if (ok && s->particles && !s->ptx) { ok = 0; st_cx_ptx++; }
            if (ok && (s->clip.root != s->root || cx_find(s->root) != (int)i || cx_find(s->ip) >= 0 || cx_find(s->hier) >= 0)) { ok = 0; st_cx_owner++; }
            if (ok) {
                if (!synced) { va_fx_camera(t->camera); synced = 1; }
                if (!va_fx_prepare(&s->clip, s->step)) { ok = 0; st_cx_prep_no++; }
            }
            if (ok) { s->clipx = 1; cx_put(s->ip, i); cx_put(s->hier, i); }
            else { if (!blocked) { last = i; if (first_block == t->n) first_block = i; } blocked = 1; }
            if (blocked && !ok && i != last) st_cx_blocked++;
        }
        /* particles left in the tail that read another slot's frames */
        if (s->particles && !s->ptx && !blocked) {
            int reads = !ptx || s->pref.incomplete;
            for (unsigned k = 0; k < s->pref.nroots && !reads; k++) { const int o = cx_find(s->pref.roots[k]); reads = o >= 0 && o != (int)i; }
            if (reads) { blocked = 1; last = i; if (first_block == t->n) first_block = i; }
        }
    }
    /* a prepare after another may have moved its host objects: from the first such slot on,
     * the tail keeps the clips */
    int lost = 0;
    for (unsigned i = 0; i < t->n; i++) {
        fm_item *s = &t->it[i];
        if (!s->clipx) continue;
        if (lost || !va_fx_confirm(&s->clip)) {
            if (!lost) { st_cx_lost++; if (i < first_block) first_block = i; }
            lost = 1; s->clipx = 0; s->clip.ready = 0;
        }
    }
    /* FXWAVE: the next wave is tried once the first blocking slot's tail has run */
    t->wave_next = cam_ok && sho_fxmc_wave && first_block < t->n ? first_block + 1u : t->n;
}

/* ---- FXWAVE: the clips after a blocking slot as one more wave of jobs ---------------------- */
/* fm_clip_plan's rule stops at the first slot whose tail has game code or a clip (a SERIAL
 * slot, a clip that stays in the tail, particles in the tail that read another slot's
 * frames): every later clip ran in the tail on CPU0. A wave is the same rule once more, at
 * the tail's turn after such a slot (its tail and every one before it have run): the
 * candidates are the slots up to the next blocking one; their clips are scanned again (game
 * code may have run since P: va_fx_scan, reads only, on the jobs), prepared and confirmed on
 * CPU0 in slot order (the camera tree synced first, as the first of those clips'
 * billboards would in the tail), run as jobs, and finished in their tails in slot order as
 * the first wave's. The objects of a wave's job are nobody else's in it: X is over, the
 * ownership table of fm_clip_plan (clone roots, X's writes, the jobs' interpolators and
 * hierarchies) is kept and the wave's jobs are added to it. A wave of fewer than FXWAVE_MIN
 * clips is not run (its clips stay in the tail). */
static uint64_t st_wv_try, st_wv_runs, st_wv_clips, st_wv_small, st_wv_scan_no, st_wv_owner, st_wv_prep_no, st_wv_lost, st_wv_scans, st_wv_ptx, st_wv_capped;
/* at most this many waves are tried per tick (a wave cut at its first clip has scanned the
 * candidates after it for nothing: the next try scans them again) */
#ifndef FXWAVE_TRIES
#define FXWAVE_TRIES 4u
#endif
static unsigned fm_wave_tries;
static uint64_t st_wv_s_n, st_wv_s_us, st_wv_s_clips;   /* sampled (fm_clip_timed ticks): tries, CPU0 us in fm_wave (scan jobs, prepares, run jobs), clips run */
typedef struct { fm_tick *t; unsigned n; uint8_t idx[96]; } fm_wave_ctx;
static fm_wave_ctx fm_wv;
static void fm_wave_scan_job(void *ctx, unsigned k){
    fm_wave_ctx *w = ctx;
    fm_item *s = &w->t->it[w->idx[k]];
    va_fx_scan(&s->clip, s->ip, s->hier, s->model, w->t->camera);
}
static void fm_wave_run_job(void *ctx, unsigned k){
    fm_wave_ctx *w = ctx;
    va_fx_run(&w->t->it[w->idx[k]].clip);
}
static void fm_wave_jobs(sho_job_fn fn, fm_wave_ctx *w, unsigned min){
    if (sho_fxmc_parallel && sho_jobs_run && w->n >= min) sho_jobs_run(fn, w, w->n);
    else for (unsigned k = 0; k < w->n; k++) fn(w, k);
}
/* before slot i0's tail; sets the slot before whose tail the next wave is tried */
static void fm_wave(fm_tick *t, unsigned i0){
    if (++fm_wave_tries > FXWAVE_TRIES) { st_wv_capped++; t->wave_next = t->n; return; }
    st_wv_try++;
    fm_wave_ctx *w = &fm_wv;
    w->t = t; w->n = 0;
    unsigned stop = t->n;   /* the first slot that blocks: candidates are the clips before it */
    for (unsigned j = i0; j < t->n; j++) {
        fm_item *s = &t->it[j];
        if (s->lane == LANE_SERIAL) { stop = j; break; }
        if (s->running) {
            if (s->particles && !s->ptx) { st_wv_ptx++; stop = j; break; }   /* its particles in the tail read the clone first */
            w->idx[w->n++] = (uint8_t)j;
            continue;
        }
        if (s->particles && !s->ptx) {   /* particles in the tail that read another slot's frames */
            int reads = !t->ptx_on || s->pref.incomplete;
            for (unsigned k = 0; k < s->pref.nroots && !reads; k++) { const int o = cx_find(s->pref.roots[k]); reads = o >= 0 && o != (int)j; }
            if (reads) { stop = j; break; }
        }
    }
    if (w->n < FXWAVE_MIN) { if (w->n) st_wv_small++; t->wave_next = stop + 1u; return; }
    st_wv_scans += w->n;
    fm_wave_jobs(fm_wave_scan_job, w, FXMC_MIN_PAR);   /* the scans: reads only */
    /* in slot order: the first clip that fails stays in the tail and ends the wave */
    unsigned keep = 0, cut = stop;
    int synced = 0;
    for (unsigned k = 0; k < w->n; k++) {
        fm_item *s = &t->it[w->idx[k]];
        const unsigned j = w->idx[k];
        int ok = s->clip.scan;
        if (!ok) st_wv_scan_no++;
        if (ok && (s->clip.root != s->root || cx_find(s->root) != (int)j || cx_find(s->ip) >= 0 || cx_find(s->hier) >= 0)) { ok = 0; st_wv_owner++; }
        if (ok) {
            if (!synced) { va_fx_camera(t->camera); synced = 1; }
            if (!va_fx_prepare(&s->clip, s->step)) { ok = 0; st_wv_prep_no++; }
        }
        if (!ok) { s->clip.ready = 0; cut = j; break; }
        cx_put(s->ip, j); cx_put(s->hier, j);
        keep++;
    }
    for (unsigned k = 0; k < keep; k++) {   /* as fm_clip_plan: a later prepare may have moved an earlier one's host objects */
        fm_item *s = &t->it[w->idx[k]];
        if (!va_fx_confirm(&s->clip)) {
            st_wv_lost++;
            for (unsigned q = k; q < keep; q++) t->it[w->idx[q]].clip.ready = 0;
            cut = w->idx[k]; keep = k;
            break;
        }
    }
    t->wave_next = cut + 1u;
    if (keep < FXWAVE_MIN) {   /* too few left: the tail, as before (prepared, never run: nothing written) */
        for (unsigned k = 0; k < keep; k++) t->it[w->idx[k]].clip.ready = 0;
        st_wv_small++;
        return;
    }
    w->n = keep;
    for (unsigned k = 0; k < keep; k++) t->it[w->idx[k]].clipx = 1;
    fm_wave_jobs(fm_wave_run_job, w, FXWAVE_MIN);
    st_wv_runs++; st_wv_clips += keep;
}

/* ---- X: the parallel part of a PAR slot ----------------------------------------------------- */
/* RwFrameTransform(frame, m, replace) without the list link (08976C2C's list part is the
 * tail's): local := m, root flags |= 3, frame flags |= 0xC; the link is due when the root
 * had neither bit */
static void fm_frame_set(fm_item *s){
    uint8_t *f = fm_wr(s->frame, F_SIZE), *r = fm_wr(s->root, 0x10);
    if (!f || !r) return;
    memcpy(f + F_LOCAL, &s->m, 64); fm_mark(s->frame + F_LOCAL, 64);
    const uint8_t prior = r[F_FLAGS];
    s->link = !(prior & 3u);
    r[F_FLAGS] = prior | 3u; fm_mark(s->root + F_FLAGS, 1);
    f[F_FLAGS] |= 0xCu; fm_mark(s->frame + F_FLAGS, 1);
}
#if FXMC_PRESYNC
/* 08979EB8 / 08979E28: the tree's world matrices where dirty (bit 4), root flags &= 0xFA */
static void fm_sync_children(uint32_t fa, uint32_t inherited, unsigned depth){
    for (unsigned guard = 0; fa && guard < 256u && depth < 64u; guard++) {
        uint8_t *f = fm_wr(fa, F_SIZE);
        if (!f) return;
        const uint32_t flags = inherited | f[F_FLAGS];
        if (flags & 4u) {
            const uint8_t *pp = fm_rd(fm_lw(f, F_PARENT), F_SIZE);
            if (pp) {
                fm_m l, p, o; memcpy(&l, f + F_LOCAL, 64); memcpy(&p, pp + F_LTM, 64);
                fm_mul(&o, &l, &p);
                memcpy(f + F_LTM, &o, 64); fm_mark(fa + F_LTM, 64);
            }
            f[F_FLAGS] &= 0xFBu; fm_mark(fa + F_FLAGS, 1);
        }
        fm_sync_children(fm_lw(f, F_CHILD), flags, depth + 1u);
        fa = fm_lw(f, F_NEXT);
    }
}
static void fm_sync(uint32_t roota){
    uint8_t *r = fm_wr(roota, F_SIZE);
    if (!r || !(r[F_FLAGS] & 1u)) return;   /* ptx_native frame_ltm syncs only a dirty root */
    const uint8_t flags = r[F_FLAGS];
    if (flags & 4u) { memcpy(r + F_LTM, r + F_LOCAL, 64); fm_mark(roota + F_LTM, 64); }
    fm_sync_children(fm_lw(r, F_CHILD), flags, 0);
    r[F_FLAGS] = flags & 0xFAu; fm_mark(roota + F_FLAGS, 1);
}
#endif
static void fm_exec(void *ctx, unsigned i){
    fm_tick *t = ctx;
    fm_item *s = &t->it[i];
    if (s->lane != LANE_PAR) return;
    if (s->plan == AT_GONE) {
        uint8_t *p = fm_wr(s->slot + S_DONE, 4);
        if (p) { fm_sw(p, 0, 1u); fm_mark(s->slot + S_DONE, 4); }
    } else if (s->plan == AT_ANCHOR) {
        uint8_t *a = fm_wr(s->anchor, 64), *f = fm_wr(s->slot + S_FLAGS, 2);
        if (a) { memcpy(a, &s->m, 64); fm_mark(s->anchor, 64); }
        if (f) { s->flags &= 0xFFFDu; memcpy(f, &s->flags, 2); fm_mark(s->slot + S_FLAGS, 2); }
    }
    if ((s->plan == AT_PLACE || s->plan == AT_ANCHOR) && s->frame) fm_frame_set(s);
    if (sho_fxmc_lean) {   /* FXLEAN: the animations the plan's walk listed, in its order (nothing in P..X writes the atomics' lists) */
        const float dt = s->step, step = dt < 0.0f ? 0.02f : dt <= 2.0f ? dt : 2.0f;
        for (unsigned k = 0; k < s->nmat; k++) s->mats += fm_colour_advance(s->w[k], step);
        s->lean = 1;
    } else {
        int bad = 0, game = 0;
        fm_materials(s, 1, 1, &bad, &game);
    }
#if FXMC_PRESYNC
    if (s->particles && s->root) fm_sync(s->root);
#endif
    if (s->ptx) {   /* PTX-MC: after the presync (the clone's world matrices are current) */
        memset(&s->pst, 0, sizeof s->pst);
        sho_ptx_mc_update(s->particles, s->step, s->step, &s->pst);
    }
    if (s->clipx) va_fx_run(&s->clip);   /* FXCLIPX: the clip, after the particles as in the tail */
}

/* ---- T: the tail of a PAR slot on CPU0 (game calls allowed here) --------------------------- */
static uint32_t fm_call(uint32_t fn, const uint32_t *args, int n, int floats, float step){
    if (floats) { psp_cpu.f[12] = step; psp_cpu.f[13] = step; }
    return psp_call_guest(fn, args, n);
}
/* 08976C2C's list part: services_mc's (weak only so host tests without services_mc.c link;
 * the same list insert inline then) */
void svc_frame_link(uint32_t root) __attribute__((weak));
static void fm_link(uint32_t root){
    if (svc_frame_link) { svc_frame_link(root); return; }
    int bad = 0;
    const uint32_t head = fm_w(G_RW, &bad) + 0xBCu, first = fm_w(head, &bad);
    uint8_t *r = fm_wr(root, 0x10), *h = fm_wr(head, 4), *n = fm_wr(first + 4u, 4);
    if (bad || !r || !h || !n) return;
    fm_sw(r, 8, first); fm_sw(r, 12, head); fm_mark(root + 8u, 8);
    fm_sw(n, 0, root + 8u); fm_mark(first + 4u, 4);
    fm_sw(h, 0, root + 8u); fm_mark(head, 4);
}
static uint64_t st_ticks, st_items, st_par, st_serial, st_reason[R_COUNT], st_mats, st_ptx, st_clip_residual, st_end_missed;
static uint64_t st_sampled, st_us_plan, st_us_exec, st_us_tail, st_us_all, st_max_n;
/* vrw202 (diagnostic): the sampled ticks per FIGHT TEST mode (debug.c), PERF FXMODE every 4 s: plan / exec / tail on the
 * game thread, of which the join wait of the jobs (sho_jobs.c) in plan and exec, the exec items taken per thread, the
 * tail's old-path slots */
extern volatile uint64_t sho_jobs_wait_total_us __attribute__((weak)), sho_jobs_taken_total[3] __attribute__((weak));
#define FM_MODES 10
static struct { uint64_t n, items, plan, plan_wait, exec, exec_wait, tail, tail_serial, serial_slots, by[3];
                uint64_t p_walk, p_jobs, p_resolve, p_clip, pby[3]; } fmm[FM_MODES];   /* vrw203: plan = walk + jobs + resolve (R, PTX R) + clip plan */
static uint64_t fmm_last;
static uint64_t fmm_wait(void){ return &sho_jobs_wait_total_us ? sho_jobs_wait_total_us : 0u; }
static uint64_t fmm_taken(unsigned k){ return &sho_jobs_taken_total ? sho_jobs_taken_total[k] : 0u; }
static void fmm_report(uint64_t now){
    if (!fmm_last) { fmm_last = now; return; }
    if (now - fmm_last < 4000000u) return;
    fmm_last = now;
    for (unsigned m = 0; m < FM_MODES; m++) {
        if (!fmm[m].n) continue;
        const double q = 1.0 / (double)fmm[m].n; const uint64_t by = fmm[m].by[0] + fmm[m].by[1] + fmm[m].by[2], pb = fmm[m].pby[0] + fmm[m].pby[1] + fmm[m].pby[2];
        fprintf(stderr, "PERF FXMODE t=%u mode=%u ticks=%llu items=%.1f us plan=%.1f plan_wait=%.1f exec=%.1f exec_wait=%.1f tail=%.1f "
            "tail_serial=%.1f serial_slots=%.2f exec_items cpu0=%.0f%% cpu1=%.0f%% cpu2=%.0f%% "
            "plan_split walk=%.1f jobs=%.1f resolve=%.1f clip=%.1f plan_items cpu0=%.0f%% cpu1=%.0f%% cpu2=%.0f%%\n",
            (unsigned)(now / 1000u), m, (unsigned long long)fmm[m].n, fmm[m].items * q, fmm[m].plan * q, fmm[m].plan_wait * q, fmm[m].exec * q,
            fmm[m].exec_wait * q, fmm[m].tail * q, fmm[m].tail_serial * q, fmm[m].serial_slots * q,
            by ? 100.0 * fmm[m].by[0] / by : 0.0, by ? 100.0 * fmm[m].by[1] / by : 0.0, by ? 100.0 * fmm[m].by[2] / by : 0.0,
            fmm[m].p_walk * q, fmm[m].p_jobs * q, fmm[m].p_resolve * q, fmm[m].p_clip * q,
            pb ? 100.0 * fmm[m].pby[0] / pb : 0.0, pb ? 100.0 * fmm[m].pby[1] / pb : 0.0, pb ? 100.0 * fmm[m].pby[2] / pb : 0.0);
    }
    memset(fmm, 0, sizeof fmm);
    if (fmp_ticks && fmp_items) {   /* vrw209: CPU us per tick (all threads) and per slot, of the P jobs' parts */
        const double qt = 1.0 / (double)fmp_ticks, qi = 1.0 / (double)fmp_items;
        fprintf(stderr, "PERF FXPLAN t=%u ticks=%llu items=%.1f cpu_us_per_tick slot=%.1f mats=%.1f clipchk=%.1f clipscan=%.1f ptxscan=%.1f "
            "per_item slot=%.2f mats=%.2f clipchk=%.2f clipscan=%.2f ptxscan=%.2f\n",
            (unsigned)(now / 1000u), (unsigned long long)fmp_ticks, fmp_items * qt,
            fmp_us[0] * qt, fmp_us[1] * qt, fmp_us[2] * qt, fmp_us[3] * qt, fmp_us[4] * qt,
            fmp_us[0] * qi, fmp_us[1] * qi, fmp_us[2] * qi, fmp_us[3] * qi, fmp_us[4] * qi);
    }
    memset(fmp_us, 0, sizeof fmp_us); fmp_items = fmp_ticks = 0;
}
/* FXUV counters (PERF FXUV, see fm_report_uv). Timed ticks (every 16th) time every slot of
 * the tail: serial lane (the caller's old path) and PAR tail, its clip part apart, each
 * also for the slots with UV animations. Every 32nd tick (half of the timed ones) runs the
 * UV-animated slots on the old path (uv_ok 0): one run gives both costs. */
static uint64_t st_uv_items, st_uv_anims, st_uv_declined, st_uv_old_items;
static uint64_t st_t_serial_n, st_t_serial_us, st_t_serial_uv_n, st_t_serial_uv_us;
static uint64_t st_t_par_n, st_t_par_us, st_t_par_uv_n, st_t_par_uv_us, st_t_clip_n, st_t_clip_us;
static uint64_t st_t_uvtick_n[2], st_t_uvtick_us[2], st_t_uvtick_items[2], st_t_uvtick_uv[2];   /* [0] old sample, [1] new */
enum { BAD_ROWS = 6 };
static uint32_t st_bad_interp[BAD_ROWS]; static uint64_t st_bad_count[BAD_ROWS], st_bad_other;
static int fm_tail_timed;
static void fm_pose(uint32_t hier){
    int bad = 0;
    const uint32_t flags = fm_w(hier, &bad);
    if (va_pose(hier, (flags & 2u) != 0u)) return;
    const uint32_t args[1] = { hier };
    st_clip_residual++;
    fm_call(F_POSE, args, 1, 0, 0.0f);
}
static void fm_billboards(uint32_t root, uint32_t camera){
    if (!camera || va_billboards(root, camera)) return;
    const uint32_t args[2] = { root, camera };
    st_clip_residual++;
    fm_call(F_BILLBOARDS, args, 2, 0, 0.0f);
}
static void fm_advance(uint32_t ip, float dt){
    if (va_advance(ip, dt)) return;
    const uint32_t args[1] = { ip };
    st_clip_residual++;
    fm_call(F_ADVANCE, args, 1, 1, dt);
}
static uint64_t st_lean_slots;   /* FXLEAN: PAR slots whose materials X advanced from the plan's list */
static void fm_tail(fm_tick *t, fm_item *s){
    if (s->link) fm_link(s->root);
    st_mats += s->mats; st_lean_slots += (unsigned)s->lean;
    if (s->particles) {
        if (s->ptx) { sho_ptx_mc_merge(&s->pst); st_ptx_x++; }   /* ran in X */
        else sho_ptx_update_handle(s->particles, s->step, s->step);   /* the plan made sure it is linked */
        st_ptx++;
    }
    if (!s->running) return;
    const uint64_t c0 = fm_tail_timed ? sho_pool_us() : 0u;
    int bad = 0;
    /* FXCLIPX: a clip that ran in X is finished here (the dirty-list link, in slot order) */
    const uint64_t x0 = fm_clip_timed ? sho_pool_us() : 0u;
    int done = s->clipx ? va_fx_finish(&s->clip) : -1;
    if (done >= 0) st_cx_x++;
    else {
        if (s->clipx) st_cx_fin_t++;
        st_cx_t++;
        done = va_effect_clip ? va_effect_clip(s->ip, s->hier, s->model, t->camera, s->step) : -1;
    }
    if (fm_clip_timed) { fm_clip_us += sho_pool_us() - x0; fm_clip_n++; }
    if (done < 1) fm_advance(s->ip, s->step);
    if (done < 2) fm_pose(s->hier);
    const uint32_t root = fm_w(s->model + 4u, &bad);
    if (done < 3) fm_billboards(root, t->camera);
    /* the end the plan ruled out did not hold (a clip event moved the time): as the game */
    uint16_t flags; const uint8_t *fp = fm_rd(s->slot + S_FLAGS, 2);
    memcpy(&flags, fp ? fp : (const uint8_t *)&s->flags, 2);
    const float now = fm_f(s->ip + I_TIME, &bad);
    const int missed = !(flags & 1u) && now < s->before;
    if (missed) {
        st_end_missed++;
        if (flags & 0x10u) {
            uint8_t *h = fm_wr(s->slot + S_HELD, 4);
            if (h) { fm_sw(h, 0, 1u); fm_mark(s->slot + S_HELD, 4); }
            fm_advance(s->ip, s->before - now);
            fm_pose(s->hier);
            fm_billboards(root, t->camera);
        } else {
            uint8_t *d = fm_wr(s->slot + S_DONE, 4);
            if (d) { fm_sw(d, 0, 1u); fm_mark(s->slot + S_DONE, 4); }
        }
    }
    if (fm_tail_timed) { st_t_clip_n++; st_t_clip_us += sho_pool_us() - c0; }
    /* FXGPU stage 1 (fx_gpu.c, fx_gpu.txt; mode 0 returns at once): pack, upload, compare; reads only */
    if (done == 3 && !missed && fxg_after_clip) fxg_after_clip(s->ip, s->hier, s->model, t->camera);
}
static void fm_note_bad(uint32_t interp){
    for (unsigned k = 0; k < BAD_ROWS; k++) {
        if (st_bad_count[k] && st_bad_interp[k] == interp) { st_bad_count[k]++; return; }
        if (!st_bad_count[k]) { st_bad_interp[k] = interp; st_bad_count[k] = 1; return; }
    }
    st_bad_other++;
}
/* FXUV A/B: ux0:data/sho_native/fx_old.txt "1" = UV-animated slots on the old path always */
static void fm_uv_init(void){
    static int done;
    if (done) return;
    done = 1;
    FILE *f = fopen(FXUV_OLD_FILE, "rb");
    int c = 0;
    if (f) { c = fgetc(f); fclose(f); }
    if (c == '1') sho_fxmc_uv = 0;
    fprintf(stderr, "FXUV mode=%s file=%s (1 = old: UV-animated effect slots take the old path)\n", sho_fxmc_uv ? "new" : "old", f ? "found" : "absent");
}
/* FXCLIPX A/B: ux0:data/sho_native/fxclip_old.txt "1" = every effect clip on CPU0 in the tail */
static void fm_clip_init(void){
    static int done;
    if (done) return;
    done = 1;
    FILE *f = fopen(FXCLIP_OLD_FILE, "rb");
    int c = 0;
    if (f) { c = fgetc(f); fclose(f); }
    if (c == '1') sho_fxmc_clipx = 0;
    const int linked = va_fx_scan && va_fx_camera && va_fx_prepare && va_fx_confirm && va_fx_run && va_fx_finish;
    fprintf(stderr, "FXCLIP mode=%s file=%s kernels=%d (1 = old: effect clips advance/pose/billboard on CPU0 in the tail)\n",
            sho_fxmc_clipx ? "new" : "old", f ? "found" : "absent", linked);
}
/* FXWAVE / FXLEAN A/B: ux0:data/sho_native/fxwave_old.txt "1" = no waves after a blocking slot;
 * fxlean_old.txt "1" = X walks the clone's atomics again for the materials */
static int fm_flag_file(const char *path, int *found){
    FILE *f = fopen(path, "rb");
    int c = 0;
    if (f) { c = fgetc(f); fclose(f); }
    *found = f != 0;
    return c == '1';
}
static void fm_wave_init(void){
    static int done;
    if (done) return;
    done = 1;
    int fw = 0, fl = 0;
    if (fm_flag_file(FXWAVE_OLD_FILE, &fw)) sho_fxmc_wave = 0;
    if (fm_flag_file(FXLEAN_OLD_FILE, &fl)) sho_fxmc_lean = 0;
    fprintf(stderr, "FXWAVE mode=%s file=%s min=%u (1 = old: clips after a serial / blocking slot stay on CPU0 in the tail)\n",
            sho_fxmc_wave ? "new" : "old", fw ? "found" : "absent", (unsigned)FXWAVE_MIN);
    fprintf(stderr, "FXLEAN mode=%s file=%s (1 = old: X walks the clone's atomics again for the material animations)\n",
            sho_fxmc_lean ? "new" : "old", fl ? "found" : "absent");
}

/* ---- the tick ----------------------------------------------------------------------------- */
static void fm_run(sho_job_fn fn, fm_tick *t){
    if (sho_fxmc_parallel && sho_jobs_run && t->n >= FXMC_MIN_PAR) sho_jobs_run(fn, t, t->n);
    else for (unsigned i = 0; i < t->n; i++) fn(t, i);
}
static void fm_report(void);
unsigned sho_fxmc_tick(uint32_t manager, uint32_t camera, float dt, sho_fxmc_serial_fn serial, uint32_t *done, unsigned max_done){
    fm_tick *t = &fm_t;
    fm_uv_init();
    fm_clip_init();
    fm_wave_init();
    t->manager = manager; t->camera = camera; t->dt = dt; t->n = 0;
    t->cam_ok = 0; t->ptx_on = 0; t->wave_next = 96u; fm_wave_tries = 0;
    const int timed = !(st_ticks & 15u);
    t->uv_ok = sho_fxmc_uv;   /* vrw212: no old-path sample tick (was every 32nd) */
    const uint64_t t0 = timed ? sho_pool_us() : 0u;
    const uint64_t w0 = timed ? fmm_wait() : 0u;   /* vrw202 */
    /* G: 08869E70's walk */
    int bad = 0;
    uint32_t left = fm_w(manager + M_ACTIVE, &bad);
    uint32_t slot = manager + M_SLOTS;
    for (unsigned i = 0; i < 96u && left; i++, slot += M_STRIDE) {
        const uint8_t *p = fm_rd(slot, S_SIZE);
        if (!p || !fm_lw(p, 0) || fm_lw(p, S_HELD)) continue;
        left--;
        fm_item *s = &t->it[t->n++];
        s->slot = slot; s->index = i; s->ptx = 0; s->uv = s->uv_seen = 0; s->bad_interp = 0;
        s->clipx = 0; s->clip.scan = 0; s->clip.ready = 0;
    }
    /* FXCLIPX this tick: the jobs spread X (else X is inline on CPU0: nothing to gain), the
     * kernels linked; every 8th tick is timed, 1 in 8 of those is the old-path sample */
    fm_clip_timed = (st_ticks & 7u) == 4u ? (!sho_fxmc_clipx ? 1 : 2) : 0;   /* vrw212: no old-path sample tick (was every 64th) */
    fm_clip_us = fm_clip_n = 0;
    t->clip_ok = sho_fxmc_clipx && fm_clip_timed != 1 && sho_fxmc_parallel && sho_jobs_run && t->n >= FXMC_MIN_PAR &&
                 va_fx_scan && va_fx_camera && va_fx_prepare && va_fx_confirm && va_fx_run && va_fx_finish && va_effect_clip;
    /* FIGHT TEST 6-8 (debug.c) ends effects inside sho_fxn_slot: all slots take that path */
    const int fight = &sho_debug_fight_mode ? sho_debug_fight_mode : 0;
    uint64_t pw = 0, pj = 0, pr = 0, pc = 0, pk[3] = { 0, 0, 0 };   /* vrw203: the plan's parts, this tick (timed ticks) */
    if (fight >= 6 && fight <= 8) { t->clip_ok = 0; for (unsigned i = 0; i < t->n; i++) fm_serial(&t->it[i], R_FIGHT_TEST); }
    else {
        const int ptx = fm_ptx_enabled();
        t->ptx_on = ptx; t->wave_next = t->n;
        const uint64_t q0 = timed ? sho_pool_us() : 0u;
        if (timed) for (unsigned k = 0; k < 3u; k++) pk[k] = fmm_taken(k);
        fmp_on = timed; if (timed) fmp_ticks++;   /* vrw209 PERF FXPLAN */
        fm_run(ptx ? fm_plan_job : fm_plan, t);   /* P */
        fmp_on = 0;
        const uint64_t q1 = timed ? sho_pool_us() : 0u;
        if (timed) for (unsigned k = 0; k < 3u; k++) pk[k] = fmm_taken(k) - pk[k];
        fm_resolve(t);        /* R */
        if (ptx) fm_ptx_resolve(t);
        const uint64_t c0 = (fm_clip_timed || timed) ? sho_pool_us() : 0u;
        fm_clip_plan(t, ptx);   /* FXCLIPX: which clips run in X */
        const uint64_t c1 = (fm_clip_timed || timed) ? sho_pool_us() : 0u;
        if (fm_clip_timed) fm_clip_us += c1 - c0;
        if (timed) { pw = q0 - t0; pj = q1 - q0; pr = c0 - q1; pc = c1 - c0; }
    }
    const uint64_t t1 = timed ? sho_pool_us() : 0u;
    const uint64_t w1 = timed ? fmm_wait() : 0u, k0 = timed ? fmm_taken(0) : 0u, k1 = timed ? fmm_taken(1) : 0u, k2 = timed ? fmm_taken(2) : 0u;   /* vrw202 */
    fm_run(fm_exec, t);       /* X */
    const uint64_t t2 = timed ? sho_pool_us() : 0u;
    const uint64_t w2 = timed ? fmm_wait() : 0u;
    uint64_t tick_serial_us = 0, tick_serial_n = 0;   /* vrw202 */
    unsigned nd = 0, uv_items = 0;
    fm_tail_timed = timed;
    for (unsigned i = 0; i < t->n; i++) {   /* T, slot order */
        fm_item *s = &t->it[i];
        if (i == t->wave_next && t->clip_ok) {   /* FXWAVE: the slots before have had their tails */
            const uint64_t v0 = fm_clip_timed ? sho_pool_us() : 0u, c0 = st_wv_clips;
            fm_wave(t, i);
            if (fm_clip_timed) { const uint64_t d = sho_pool_us() - v0; fm_clip_us += d; st_wv_s_us += d; st_wv_s_clips += st_wv_clips - c0; st_wv_s_n++; }
        }
        const uint64_t s0 = timed ? sho_pool_us() : 0u;
        if (s->uv_seen) uv_items++;
        if (s->lane == LANE_SERIAL) {
            serial(manager, s->slot, camera, dt); st_serial++; st_reason[s->reason]++;
            if (s->reason == R_MAT_FORMAT && s->bad_interp) fm_note_bad(s->bad_interp);
            if (s->uv_seen) { if (t->uv_ok) st_uv_declined++; else st_uv_old_items++; }
            if (timed) {
                const uint64_t d = sho_pool_us() - s0;
                st_t_serial_n++; st_t_serial_us += d; tick_serial_us += d; tick_serial_n++;
                if (s->uv_seen) { st_t_serial_uv_n++; st_t_serial_uv_us += d; }
            }
        } else {
            fm_tail(t, s); st_par++;
            if (s->uv) { st_uv_items++; st_uv_anims += s->uv; }
            if (timed) {
                const uint64_t d = sho_pool_us() - s0;
                st_t_par_n++; st_t_par_us += d;
                if (s->uv) { st_t_par_uv_n++; st_t_par_uv_us += d; }
            }
        }
        const uint8_t *p = fm_rd(s->slot + S_DONE, 4);
        if (p && fm_lw(p, 0) && nd < max_done) done[nd++] = s->slot;
    }
    fm_tail_timed = 0;
    if (fm_clip_timed && fm_clip_n) {
        const unsigned k = fm_clip_timed == 2 ? 1u : 0u;
        st_cx_s_ticks[k]++; st_cx_s_us[k] += fm_clip_us; st_cx_s_clips[k] += fm_clip_n;
        if (fm_clip_us > st_cx_s_max[k]) st_cx_s_max[k] = fm_clip_us;
    }
    fm_clip_timed = 0;
    st_items += t->n;
    if (t->n > st_max_n) st_max_n = t->n;
    if (timed) {
        const uint64_t t3 = sho_pool_us();
        st_sampled++; st_us_plan += t1 - t0; st_us_exec += t2 - t1; st_us_tail += t3 - t2; st_us_all += t3 - t0;
        {   /* vrw202 */
            const unsigned m = (unsigned)(fight < 0 ? 0 : fight) % FM_MODES;
            fmm[m].n++; fmm[m].items += t->n; fmm[m].plan += t1 - t0; fmm[m].plan_wait += w1 - w0; fmm[m].exec += t2 - t1; fmm[m].exec_wait += w2 - w1;
            fmm[m].tail += t3 - t2; fmm[m].tail_serial += tick_serial_us; fmm[m].serial_slots += tick_serial_n;
            fmm[m].p_walk += pw; fmm[m].p_jobs += pj; fmm[m].p_resolve += pr; fmm[m].p_clip += pc;
            for (unsigned k = 0; k < 3u; k++) fmm[m].pby[k] += pk[k];
            fmm[m].by[0] += fmm_taken(0) - k0; fmm[m].by[1] += fmm_taken(1) - k1; fmm[m].by[2] += fmm_taken(2) - k2;
            fmm_report(t3);
        }
        if (uv_items) {
            const int k = t->uv_ok ? 1 : 0;
            st_t_uvtick_n[k]++; st_t_uvtick_us[k] += t3 - t0; st_t_uvtick_items[k] += t->n; st_t_uvtick_uv[k] += uv_items;
        }
    }
    if (!(++st_ticks & 0x3FFu)) fm_report();
    return nd;
}
/* PERF FXUV (with PERF FXMC every 1024 ticks):
 *   mode            new / old (fx_old.txt)
 *   uv_items        PAR slots whose UV animations fx_mc advanced (engaged), uv_anims their animations
 *   uv_declined     UV-animated slots the plan sent to the old path for another reason (new ticks)
 *   uv_old          UV-animated slots on the old path because of the sample tick or mode old
 *   tick_new/old    timed ticks with UV-animated slots: count, us per tick (whole fx_mc tick),
 *                   slots per tick, UV-animated slots per tick; new = UV in fx_mc, old = the sample
 *   us/slot         timed tail per slot: serial (old path), serial_uv, par, par_uv, clip (of par)
 *   bad             interpolate callbacks of material animations the plan did not know (mat_format) */
static void fm_report_uv(void){
    char bad[160]; size_t n = 0;
    bad[0] = 0;
    for (unsigned k = 0; k < BAD_ROWS && st_bad_count[k] && n < 120u; k++) {
        const int w = snprintf(bad + n, sizeof bad - n, "%s%08X:%llu", k ? "," : "", (unsigned)st_bad_interp[k], (unsigned long long)st_bad_count[k]);
        n = w > 0 ? n + (size_t)w : n;
    }
    #define FM_AVG(a, b) ((b) ? (double)(a) / (double)(b) : 0.0)
    fprintf(stderr, "PERF FXUV mode=%s uv_items=%llu uv_anims=%llu uv_declined=%llu uv_old=%llu "
        "tick_new n=%llu us=%.1f slots=%.1f uv=%.1f tick_old n=%llu us=%.1f slots=%.1f uv=%.1f "
        "us/slot serial=%.1f(%llu) serial_uv=%.1f(%llu) par=%.1f(%llu) par_uv=%.1f(%llu) clip=%.1f(%llu) bad=%s other=%llu\n",
        sho_fxmc_uv ? "new" : "old", (unsigned long long)st_uv_items, (unsigned long long)st_uv_anims,
        (unsigned long long)st_uv_declined, (unsigned long long)st_uv_old_items,
        (unsigned long long)st_t_uvtick_n[1], FM_AVG(st_t_uvtick_us[1], st_t_uvtick_n[1]), FM_AVG(st_t_uvtick_items[1], st_t_uvtick_n[1]), FM_AVG(st_t_uvtick_uv[1], st_t_uvtick_n[1]),
        (unsigned long long)st_t_uvtick_n[0], FM_AVG(st_t_uvtick_us[0], st_t_uvtick_n[0]), FM_AVG(st_t_uvtick_items[0], st_t_uvtick_n[0]), FM_AVG(st_t_uvtick_uv[0], st_t_uvtick_n[0]),
        FM_AVG(st_t_serial_us, st_t_serial_n), (unsigned long long)st_t_serial_n, FM_AVG(st_t_serial_uv_us, st_t_serial_uv_n), (unsigned long long)st_t_serial_uv_n,
        FM_AVG(st_t_par_us, st_t_par_n), (unsigned long long)st_t_par_n, FM_AVG(st_t_par_uv_us, st_t_par_uv_n), (unsigned long long)st_t_par_uv_n,
        FM_AVG(st_t_clip_us, st_t_clip_n), (unsigned long long)st_t_clip_n, n ? bad : "-", (unsigned long long)st_bad_other);
    #undef FM_AVG
}
/* PERF FXCLIP (with PERF FXMC every 1024 ticks):
 *   mode        new / old (fxclip_old.txt)
 *   ticks       ticks whose clips could go to X (jobs spread, kernels linked, not a sample)
 *   x           clips run in X and finished in the tail; tail: clips run in the tail (with
 *               fin_tail: jobs that declined in X and ran in the tail after all)
 *   why         first reasons a clip stayed in the tail: noscan (objects outside the clone
 *               tree, format), ptx (its particles in the tail), owner (objects shared with
 *               another slot's X), prep (game code ahead, lookup), lost (host objects moved
 *               by a later lookup), cam (camera tree is a slot's), blocked (after such a slot)
 *   kernel      anim_vita counters: prepared, ready, prep_no, game (game code ahead), lost,
 *               ran, declined, partial, links (dirty-frame links made by the finishes)
 *   cpu0        sampled ticks with clips (every 8th tick; old = every clip in the tail, the
 *               1-in-8 sample or mode old; new = decision pass + finishes + tail clips):
 *               ticks, us/tick, us/clip, the dearest tick in us */
static void fm_report_clip(void){
    unsigned long long k[VA_FX_COUNTERS] = { 0 };
    if (va_fx_counters) va_fx_counters(k);
    #define FC_AVG(a, b) ((b) ? (double)(a) / (double)(b) : 0.0)
    fprintf(stderr, "PERF FXCLIP mode=%s ticks=%llu x=%llu tail=%llu fin_tail=%llu why noscan=%llu ptx=%llu owner=%llu prep=%llu lost=%llu cam=%llu blocked=%llu "
        "kernel prep=%llu ready=%llu prep_no=%llu game=%llu lost=%llu ran=%llu declined=%llu partial=%llu links=%llu "
        "cpu0 old n=%llu us/tick=%.1f us/clip=%.1f max=%llu new n=%llu us/tick=%.1f us/clip=%.1f max=%llu "
        "wave mode=%s tries=%llu runs=%llu clips=%llu scans=%llu small=%llu capped=%llu cut scan=%llu owner=%llu ptx=%llu prep=%llu lost=%llu "
        "sampled tries=%llu us/try=%.1f us/clip=%.1f\n",
        sho_fxmc_clipx ? "new" : "old", (unsigned long long)st_cx_ticks, (unsigned long long)st_cx_x, (unsigned long long)st_cx_t,
        (unsigned long long)st_cx_fin_t, (unsigned long long)st_cx_noscan, (unsigned long long)st_cx_ptx, (unsigned long long)st_cx_owner,
        (unsigned long long)st_cx_prep_no, (unsigned long long)st_cx_lost, (unsigned long long)st_cx_cam, (unsigned long long)st_cx_blocked,
        k[VA_FXC_PREP], k[VA_FXC_READY], k[VA_FXC_PREP_NO], k[VA_FXC_GAME], k[VA_FXC_LOST], k[VA_FXC_RAN], k[VA_FXC_DECLINED],
        k[VA_FXC_PARTIAL], k[VA_FXC_LINKS],
        (unsigned long long)st_cx_s_ticks[0], FC_AVG(st_cx_s_us[0], st_cx_s_ticks[0]), FC_AVG(st_cx_s_us[0], st_cx_s_clips[0]), (unsigned long long)st_cx_s_max[0],
        (unsigned long long)st_cx_s_ticks[1], FC_AVG(st_cx_s_us[1], st_cx_s_ticks[1]), FC_AVG(st_cx_s_us[1], st_cx_s_clips[1]), (unsigned long long)st_cx_s_max[1],
        sho_fxmc_wave ? "new" : "old", (unsigned long long)st_wv_try, (unsigned long long)st_wv_runs, (unsigned long long)st_wv_clips,
        (unsigned long long)st_wv_scans, (unsigned long long)st_wv_small, (unsigned long long)st_wv_capped, (unsigned long long)st_wv_scan_no,
        (unsigned long long)st_wv_owner, (unsigned long long)st_wv_ptx, (unsigned long long)st_wv_prep_no, (unsigned long long)st_wv_lost,
        (unsigned long long)st_wv_s_n, FC_AVG(st_wv_s_us, st_wv_s_n), FC_AVG(st_wv_s_us, st_wv_s_clips));
    #undef FC_AVG
}
static void fm_report(void){
    char why[512]; size_t n = 0;
    for (unsigned k = 0; k < R_COUNT && n < 400u; k++) {   /* 12 names of <= 12 chars + 20 digits: < 400 */
        const int w = snprintf(why + n, sizeof why - n, " %.12s=%llu", fm_reason_name[k], (unsigned long long)st_reason[k]);
        n = w > 0 ? n + (size_t)w : n;
    }
    why[n < sizeof why ? n : sizeof why - 1] = 0;
    const double q = st_sampled ? 1.0 / (double)st_sampled : 0.0;
    fprintf(stderr, "PERF FXMC ticks=%llu items=%llu par=%llu serial=%llu%s mats=%llu ptx=%llu ptx_x=%llu ptx_warm=%llu ptx_no=%llu ptx_conflict=%llu ptx_off=%llu "
        "residual=%llu end_missed=%llu max_n=%llu us/tick plan=%.1f exec=%.1f tail=%.1f all=%.1f parallel=%d ptx_parallel=%d lean=%s lean_slots=%llu\n",
        (unsigned long long)st_ticks, (unsigned long long)st_items, (unsigned long long)st_par, (unsigned long long)st_serial, why,
        (unsigned long long)st_mats, (unsigned long long)st_ptx, (unsigned long long)st_ptx_x, (unsigned long long)st_ptx_warm,
        (unsigned long long)st_ptx_no, (unsigned long long)st_ptx_conflict, (unsigned long long)st_ptx_off,
        (unsigned long long)st_clip_residual, (unsigned long long)st_end_missed,
        (unsigned long long)st_max_n, st_us_plan * q, st_us_exec * q, st_us_tail * q, st_us_all * q, (int)sho_fxmc_parallel, (int)sho_fxmc_ptx_parallel,
        sho_fxmc_lean ? "new" : "old", (unsigned long long)st_lean_slots);
    fm_report_uv();
    fm_report_clip();
}
#else
unsigned sho_fxmc_tick(uint32_t manager, uint32_t camera, float dt, sho_fxmc_serial_fn serial, uint32_t *done, unsigned max_done){
    (void)manager; (void)camera; (void)dt; (void)serial; (void)done; (void)max_done; return 0;
}
volatile int sho_fxmc_parallel = 0;
volatile int sho_fxmc_ptx_parallel = 0;
volatile int sho_fxmc_uv = 0;
volatile int sho_fxmc_clipx = 0;
volatile int sho_fxmc_wave = 0;
volatile int sho_fxmc_lean = 0;
#endif
