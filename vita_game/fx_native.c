/* F2 (2026-11-18): the effect manager's per-slot tick (game 0886982C, called from the
 * tick loop 08869E70 of handler 0886A1AC) as Vita C.
 *
 * What one slot tick is (REA 0886982C, 088694A0, 088E0124 > 0895AFEC > 088E00E0 >
 * 088DFFF8, 088F1EF4, 08976EFC > 08976C2C):
 *   step   = scale * dt, the scale from the slot's callback (+0x48);
 *   attach = the matrix that places the effect clone (+4, an RpClump) from its owner:
 *            "frame" callback (+0x40) and "bone" callback (+0x44), combined by the
 *            stage's attach type (def + 4 + 4*stage: byte 0 type, byte 1 bone id);
 *            written as the clone frame's modelling matrix (RwFrameTransform replace);
 *   material animations of the clone's atomics advanced by the clamped step;
 *   particles of the slot (+0x20) advanced by the step;
 *   the clone's clip (+8 hierarchy, +0x20 its interpolator) advanced, posed, the
 *   billboard frames turned to the camera; at the clip's end the slot is held (loop
 *   flag 0x10) or done.
 *
 * Here:
 *   - the callbacks are game functions, but every one met in the recordings (full1,
 *     anim3, pilot3: 239 k slot ticks, 100%) is one of eleven small accessors, each
 *     read from REA and implemented below as what it reads: the owner's frame matrix
 *     (C+0x38 -> +0x10), its hierarchy's bone matrix (C+0xE0, RpHAnimIDGetIndex),
 *     a matrix inside the user object, the identity, the owner's speed product
 *     (C+400 * C+0x2A0), "is the owner still registered" (list *089EE100 +8). A slot
 *     with any other callback is not taken (reason callback);
 *   - the matrix math is host float math (RwMatrixMultiply semantics: affine rows,
 *     flags = l & r); not bit-exact with the PSP's VFPU code, same values to rounding;
 *   - the colour-key material animations (interpolate 088E3E80: 24-byte keys, prev
 *     pointer +0, time +4, four values +8) are advanced here: the key-stream walk of
 *     RtAnimInterpolatorAddAnimTime and the lerp of 088E3E80, no guest call per key;
 *     other material formats: the slot is not taken (reason mat_format);
 *   - the clip, pose and billboards are the Vita animation subsystem's kernels
 *     (anim_vita.c va_advance / va_pose / va_billboards), called directly;
 *   - particles: ptx_native's handle update;
 *   - kept as game code at the boundary (psp_call_guest): clip events and the
 *     animation format's acquire/release (inside va_advance and here), the end
 *     callbacks and the release (08869CB0) in the caller.
 * Before anything is written the slot is checked whole; anything outside the above
 * returns 0 with nothing changed and the caller runs its old path. The tick on which
 * a non-looping clip ends (once per slot life) is predicted with the advance's own
 * float arithmetic and also left to the old path (reason clip_end).
 *
 * Game state stays where the game and the renderer read it: the clone frame's
 * matrix and dirty bits, the interpolator time/records, the hierarchy matrices, the
 * slot's done/held words. Vita-side state: the bone index per slot (owner hierarchy,
 * id -> index), statistics. */
#include "fx_native.h"
#if SHO_FIX_FXNATIVE
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <string.h>

/* Kernels of other subsystems; weak so a build without them falls back cleanly. */
int va_advance(uint32_t interpolator, float dt) __attribute__((weak));
int va_pose(uint32_t hierarchy, int no_matrices) __attribute__((weak));
int va_billboards(uint32_t root, uint32_t camera) __attribute__((weak));
/* A2 (anim_vita.c SHO_FIX_ANIM_A2): the three in one call, returns how many of them
 * it did, in order. 0: as before A2 (ptx_native.c gates its C entry the same way). */
#ifndef SHO_FIX_ANIM_A2
#define SHO_FIX_ANIM_A2 1
#endif
int va_effect_clip(uint32_t interpolator, uint32_t hierarchy, uint32_t clump, uint32_t camera, float dt) __attribute__((weak));
void sho_ptx_update_handle(uint32_t handle, float emit_dt, float sim_dt) __attribute__((weak));   /* requested of ptx_native.c */
uint64_t sho_pool_us(void);
/* vrw155 FNPROF (diagnostic): the parts of a slot tick as pseudo functions EF100001..4 (fnprof.c; absent: no marks) */
void sho_fp_in_call(uint32_t a) __attribute__((weak));
void sho_fp_out_call(void) __attribute__((weak));
#define FX_SEC_IN(k) do { if (sho_fp_in_call) sho_fp_in_call(0xEF100000u | (k)); } while (0)
#define FX_SEC_OUT() do { if (sho_fp_out_call) sho_fp_out_call(); } while (0)
extern volatile uint32_t sho_prof_fn;

/* ---- game addresses (REA) ---------------------------------------------------------- */
#define G_REGISTRY   0x089EE100u   /* word: the owner registry, +8 list {+0 owner, +4 next} (08806790) */
#define G_RUNNING    0x089F7A90u   /* byte: game running (08911CA8) */
#define G_RW         0x08CF8634u   /* word: RenderWare globals, +0xBC dirty frame list */
#define G_ATOMIC_EXT 0x089F5440u   /* word: the game's block in an atomic, +20 material animations */
#define F_SLOT_TICK  0x0886982Cu   /* sampler tag */
#define F_KEY_LERP   0x088E3E80u   /* colour key interpolate */
#define F_ADVANCE    0x08945DDCu   /* RtAnimInterpolatorAddAnimTime, the residual path */
#define F_POSE       0x0894A5E4u
#define F_BILLBOARDS 0x088E31ACu
#define F_PTX_UPDATE 0x088F1E24u
/* callbacks: frame (+0x40), bone (+0x44), scale (+0x48), valid (+0x50) */
#define CB_FRAME_COPY10  0x08861788u   /* out = user+0x10 */
#define CB_FRAME_OWNER   0x0880747Cu   /* out = owner frame (C+0x38) +0x10, owner registered */
#define CB_FRAME_IDENT   0x08861F58u
#define CB_FRAME_OWNER30 0x08820288u   /* out = (user) frame +0x10 */
#define CB_FRAME_OBJ     0x08853F44u   /* out = user+0x30, pos += user+0x7C */
#define CB_BONE_IDENT_A  0x08861810u
#define CB_BONE_IDENT_B  0x088202BCu
#define CB_BONE_IDENT_C  0x08853F68u
#define CB_BONE_OWNER    0x088074B0u   /* owner hierarchy matrix of the bone id, identity if absent */
#define CB_BONE_USER     0x08861ED4u   /* out = 64 bytes at user */
#define CB_BONE_USER_Y   0x08861FACu   /* the same, pos.y = user word 16 */
#define CB_SCALE_ONE     0x08861864u
#define CB_SCALE_OWNER   0x0880756Cu   /* owner +400 * +0x2A0 */
#define CB_VALID_OWNER   0x08807650u

/* slot (0x6C) */
enum { S_MODEL = 4, S_HIER = 8, S_BOUNDS = 12, S_ANIMATED = 16, S_PARTICLES = 32, S_DEF = 36, S_STAGE = 40,
       S_DONE = 44, S_HELD = 48, S_FLAGS = 52, S_ANCHOR = 56, S_FIXED = 60, S_FRAME_CB = 64, S_BONE_CB = 68,
       S_SCALE_CB = 72, S_VALID_CB = 80, S_USER = 92, S_SIZE = 0x6C };
/* RtAnimInterpolator header (0x4C), records after it */
enum { I_ANIM = 0, I_TIME = 4, I_NEXT = 8, I_TIMED_CB = 12, I_TIMED_DATA = 16, I_CB_TIME = 20, I_LOOP_CB = 24,
       I_LOOP_DATA = 28, I_RS = 36, I_KS = 40, I_TRACKS = 44, I_APPLY = 60, I_INTERP = 68, I_SIZE = 0x4C };

/* ---- guest memory -------------------------------------------------------------------- */
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;
static inline const uint8_t *fx_rd(uint32_t a, uint32_t n){
    if (__builtin_expect(sho_spw.span >= n && a - sho_spw.lo <= sho_spw.span + 4u - n, 1)) return sho_spw.base + (a - PSP_RAM_BASE);
    return psp_mem_read_ptr(a, n);
}
static inline uint8_t *fx_wr(uint32_t a, uint32_t n){ return psp_mem_ptr(a, n); }
static inline void fx_mark(uint32_t a, uint32_t n){ psp_mem_mark_write(a, n); }
static inline uint32_t fx_lw(const uint8_t *p, unsigned o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float fx_lf(const uint8_t *p, unsigned o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void fx_sw(uint8_t *p, unsigned o, uint32_t v){ memcpy(p + o, &v, 4); }
static inline void fx_sf(uint8_t *p, unsigned o, float v){ memcpy(p + o, &v, 4); }
/* one word, 0 when not mapped (*bad set) */
static inline uint32_t fx_w(uint32_t a, int *bad){ const uint8_t *p = fx_rd(a, 4); if (!p) { *bad = 1; return 0; } return fx_lw(p, 0); }
static inline float fx_f(uint32_t a, int *bad){ const uint8_t *p = fx_rd(a, 4); if (!p) { *bad = 1; return 0.0f; } return fx_lf(p, 0); }

/* A game function at the boundary (psp_call_guest: arguments in a0.., the register file
 * put back after). floats: its f12/f13 (the clip step), for the residual paths. */
static uint32_t fx_call(uint32_t fn, const uint32_t *args, int n, int floats, float step){
    if (floats) { psp_cpu.f[12] = step; psp_cpu.f[13] = step; }
    return psp_call_guest(fn, args, n);
}

/* ---- statistics ------------------------------------------------------------------------ */
enum { R_UNMAPPED, R_NO_MODEL, R_BOUNDS, R_CALLBACK, R_TYPE, R_MAT_FORMAT, R_CLIP_FORMAT, R_CLIP_END, R_NO_KERNELS, R_COUNT };
static const char *const fx_reason_name[R_COUNT] = { "unmapped", "no_model", "bounds", "callback", "type", "mat_format", "clip_format", "clip_end", "no_kernels" };
static uint64_t fx_ticks, fx_native, fx_fallback[R_COUNT];
static uint64_t fx_adv_declined, fx_pose_declined, fx_bb_declined, fx_end_missed, fx_mat_anims, fx_notifies, fx_events, fx_ptx_c, fx_ptx_guest, fx_invalid;
static uint64_t fx_sampled, fx_us, fx_clip_fused;
/* vrw162 (diagnostic): FIGHT TEST (debug.c), weak: 0 in builds without it; fx_ablated counts the effects it ended */
extern volatile int sho_debug_fight_mode __attribute__((weak));
static inline int fx_fight_mode(void){ return &sho_debug_fight_mode ? sho_debug_fight_mode : 0; }
static uint64_t fx_ablated;
static unsigned fx_pick;

/* ---- per-effect breakdown (2026-11-18, diagnostic only: nothing it does changes a slot) ----
 * Which effect definitions take the time and in which part of the tick. One row per
 * definition address (the resource key's first word printed with it); every 4th
 * slot call timed: check (before the slot is taken), attach, materials, particles,
 * clip (advance + pose + billboards). */
#define FXD_ROWS 48
enum { FXD_CHECK, FXD_ATTACH, FXD_MAT, FXD_PTX, FXD_CLIP, FXD_PARTS };
typedef struct {
    uint32_t def, key0, key1, nodes, atomics, anims, ptx, type, cb;
    uint64_t calls, taken, timed, us[FXD_PARTS];
} fxd_row;
static fxd_row fxd[FXD_ROWS];
static unsigned fxd_used, fxd_pick;
static uint64_t fxd_lost;
static fxd_row *fxd_get(uint32_t def){
    for (unsigned i = 0; i < fxd_used; i++) if (fxd[i].def == def) return &fxd[i];
    if (fxd_used >= FXD_ROWS) { fxd_lost++; return 0; }
    fxd_row *r = &fxd[fxd_used++];
    memset(r, 0, sizeof *r); r->def = def;
    const uint8_t *k = fx_rd(def, 8);
    if (k) { r->key0 = fx_lw(k, 0); r->key1 = fx_lw(k, 4); }
    return r;
}

/* ---- matrices: RwMatrix rows right, up, at, pos; word 3 the flags -------------------- */
typedef struct { float f[16]; } fx_m;
static inline uint32_t fx_flags(const fx_m *m){ uint32_t v; memcpy(&v, &m->f[3], 4); return v; }
static inline void fx_set_flags(fx_m *m, uint32_t v){ memcpy(&m->f[3], &v, 4); }
static inline void fx_ident(fx_m *m){
    memset(m, 0, sizeof *m); m->f[0] = m->f[5] = m->f[10] = m->f[15] = 1.0f; fx_set_flags(m, 0x20003u);
}
static inline int fx_load(fx_m *m, uint32_t a){ const uint8_t *p = fx_rd(a, 64); if (!p) return 0; memcpy(m, p, 64); return 1; }
/* RwMatrixMultiply(out, l, r): l then r; out may alias */
static void fx_mul(fx_m *out, const fx_m *l, const fx_m *r){
    fx_m d;
    for (unsigned row = 0; row < 4; row++)
        for (unsigned c = 0; c < 3; c++) {
            const float v = (l->f[row * 4] * r->f[c] + l->f[row * 4 + 1] * r->f[4 + c]) + l->f[row * 4 + 2] * r->f[8 + c];
            d.f[row * 4 + c] = row == 3 ? v + r->f[12 + c] : v;
        }
    d.f[7] = d.f[11] = 0.0f; d.f[15] = 1.0f; fx_set_flags(&d, fx_flags(l) & fx_flags(r));
    *out = d;
}

/* ---- owners ------------------------------------------------------------------------------ */
/* 08807440 / 08806790: the user word when it is in the registry list, else 0 */
static uint32_t fx_owner(uint32_t user, int *bad){
    const uint32_t reg = fx_w(G_REGISTRY, bad);
    if (!reg) return 0;
    uint32_t n = fx_w(reg + 8u, bad);
    for (unsigned k = 0; n && k < 4096u; k++) {
        const uint8_t *p = fx_rd(n, 8);
        if (!p) { *bad = 1; return 0; }
        if (fx_lw(p, 0) == user) return user;
        n = fx_lw(p, 4);
    }
    return 0;
}
/* RpHAnimIDGetIndex (08949CCC), cached per slot: hierarchy +4 count, +0x10 nodes {id, index, flags, frame} */
typedef struct { uint32_t slot, hier, nodes, id; int32_t count, index; } fx_bone_cache;
static fx_bone_cache fx_bones[96];
static int32_t fx_bone_index(unsigned si, uint32_t hier, uint32_t id, int *bad){
    const uint8_t *h = fx_rd(hier, 0x14);
    if (!h) { *bad = 1; return -1; }
    const int32_t count = (int32_t)fx_lw(h, 4); const uint32_t nodes = fx_lw(h, 0x10);
    fx_bone_cache *c = &fx_bones[si % 96u];
    if (c->hier == hier && c->nodes == nodes && c->count == count && c->id == id) {
        if (c->index < 0) return -1;
        const uint8_t *nd = fx_rd(nodes + 16u * (uint32_t)c->index, 4);
        if (nd && fx_lw(nd, 0) == id) return c->index;
    }
    int32_t index = -1;
    if (count > 0 && count <= 4096) {
        const uint8_t *nd = fx_rd(nodes, 16u * (uint32_t)count);
        if (!nd) { *bad = 1; return -1; }
        for (int32_t i = 0; i < count; i++) if (fx_lw(nd, 16u * (uint32_t)i) == id) { index = i; break; }
    }
    c->hier = hier; c->nodes = nodes; c->count = count; c->id = id; c->index = index;
    return index;
}

/* ---- a classified slot ------------------------------------------------------------------- */
typedef struct {
    uint32_t slot, model, frame, hier, ip, particles, user, owner, anchor, fixed;
    uint32_t frame_cb, bone_cb, scale_cb, valid_cb;
    unsigned index, type, bone;
    uint16_t flags;
    int animated;
    float step;
} fx_slot_t;

static int fx_known_frame(uint32_t f){
    return f == 0u || f == CB_FRAME_COPY10 || f == CB_FRAME_OWNER || f == CB_FRAME_IDENT || f == CB_FRAME_OWNER30 || f == CB_FRAME_OBJ;
}
static int fx_known_bone(uint32_t f){
    return f == 0u || f == CB_BONE_IDENT_A || f == CB_BONE_IDENT_B || f == CB_BONE_IDENT_C || f == CB_BONE_OWNER || f == CB_BONE_USER || f == CB_BONE_USER_Y;
}
/* the frame callback's matrix; 0: it would read what this code does not know */
static int fx_frame_matrix(const fx_slot_t *s, uint32_t fn, fx_m *out, int *bad){
    switch (fn) {
    case CB_FRAME_COPY10: return fx_load(out, s->user + 0x10u) || (*bad = 1, 0);
    case CB_FRAME_IDENT: fx_ident(out); return 1;
    case CB_FRAME_OWNER: {
        if (!s->owner) return 0;   /* the game would copy its uninitialised stack */
        const uint32_t f = fx_w(s->owner + 0x38u, bad);
        return (f && fx_load(out, f + 0x10u)) || (*bad = 1, 0);
    }
    case CB_FRAME_OWNER30: {
        if (!s->user) return 0;
        const uint32_t f = fx_w(s->user + 0x38u, bad);
        return (f && fx_load(out, f + 0x10u)) || (*bad = 1, 0);
    }
    case CB_FRAME_OBJ: {
        const uint8_t *p = fx_rd(s->user + 0x30u, 0x58);
        if (!p) { *bad = 1; return 0; }
        memcpy(out, p, 64);
        for (unsigned k = 0; k < 3; k++) out->f[12 + k] += fx_lf(p, 0x4Cu + 4u * k);
        fx_set_flags(out, fx_flags(out) & 0xFFFDFFFFu);
        return 1;
    }
    }
    return 0;
}
static int fx_bone_matrix(const fx_slot_t *s, fx_m *out, int *bad){
    const uint32_t id = s->bone == 0xFFu ? 9999u : s->bone;
    switch (s->bone_cb) {
    case CB_BONE_IDENT_A: case CB_BONE_IDENT_B: case CB_BONE_IDENT_C: fx_ident(out); return 1;
    case CB_BONE_USER: return fx_load(out, s->user) || (*bad = 1, 0);
    case CB_BONE_USER_Y: {
        const uint8_t *p = fx_rd(s->user, 0x44);
        if (!p) { *bad = 1; return 0; }
        memcpy(out, p, 64); out->f[13] = fx_lf(p, 0x40);
        return 1;
    }
    case CB_BONE_OWNER: {
        if (!s->owner) return 0;
        const uint32_t h = fx_w(s->owner + 0xE0u, bad);
        if (!h) return 0;
        const int32_t i = fx_bone_index(s->index, h, id, bad);
        if (*bad) return 0;
        if (i < 0) { fx_ident(out); return 1; }
        const uint32_t count = fx_w(h + 4u, bad), mats = fx_w(h + 8u, bad);
        if ((uint32_t)i >= count) return 0;
        return fx_load(out, mats + 64u * (uint32_t)i) || (*bad = 1, 0);
    }
    }
    return 0;
}

/* ---- the attach (088694A0) ------------------------------------------------------------- */
/* Planned before the slot is taken (reads only): AT_NONE nothing to place, AT_PLACE out,
 * AT_GONE the owner is gone (done is set, as the game does), AT_ANCHOR out is also
 * written to the anchor and the slot's flag bit 2 cleared; -1 an input not readable. */
enum { AT_NONE, AT_PLACE, AT_GONE, AT_ANCHOR };
static void fx_frame_set(uint32_t frame, const fx_m *m);
static int fx_attach_plan(const fx_slot_t *s, fx_m *out, int *bad){
    if (s->type == 3u || s->type == 4u) return AT_NONE;
    if (s->fixed) return fx_load(out, s->fixed) ? AT_PLACE : -1;
    if (!s->frame_cb) return AT_NONE;
    if (s->valid_cb && !s->owner) return AT_GONE;
    fx_m base;
    if (s->type == 0u || s->type == 1u) {
        fx_m bone;
        if (!fx_frame_matrix(s, s->frame_cb, &base, bad) || !fx_bone_matrix(s, &bone, bad)) return -1;
        if (s->type == 0u) { fx_mul(out, &bone, &base); return AT_PLACE; }
        /* the bone turned about its own position p: rotation R, position p - p R */
        const float p[3] = { bone.f[12], bone.f[13], bone.f[14] };
        fx_m turn = bone;
        for (unsigned c = 0; c < 3; c++)
            turn.f[12 + c] = p[c] - ((p[0] * bone.f[c] + p[1] * bone.f[4 + c]) + p[2] * bone.f[8 + c]);
        fx_set_flags(&turn, fx_flags(&bone) & 0xFFFDFFFFu);
        turn.f[7] = turn.f[11] = 0.0f; turn.f[15] = 1.0f;
        fx_mul(out, &turn, &base);
        return AT_PLACE;
    }
    /* anchored: refreshed through the frame callback when flagged, then taken as it is */
    if (s->flags & 6u) {
        if (!fx_frame_matrix(s, s->frame_cb, out, bad) || !fx_rd(s->anchor, 64)) return -1;
        return AT_ANCHOR;
    }
    return fx_load(out, s->anchor) ? AT_PLACE : -1;
}
static void fx_attach_apply(fx_slot_t *s, int plan, const fx_m *m){
    if (plan == AT_GONE) {
        uint8_t *p = fx_wr(s->slot + S_DONE, 4);
        if (p) { fx_sw(p, 0, 1u); fx_mark(s->slot + S_DONE, 4); }
        fx_invalid++;
        return;
    }
    if (plan == AT_ANCHOR) {
        uint8_t *a = fx_wr(s->anchor, 64), *f = fx_wr(s->slot + S_FLAGS, 2);
        if (a) { memcpy(a, m, 64); fx_mark(s->anchor, 64); }
        if (f) { s->flags &= 0xFFFDu; memcpy(f, &s->flags, 2); fx_mark(s->slot + S_FLAGS, 2); }
    }
    if ((plan == AT_PLACE || plan == AT_ANCHOR) && s->frame) fx_frame_set(s->frame, m);
}
/* RwFrameTransform(frame, m, replace) = local := m, then RwFrameUpdateObjects (08976C2C) */
static void fx_frame_set(uint32_t frame, const fx_m *m){
    uint8_t *f = fx_wr(frame, 0xA4);
    if (!f) return;
    memcpy(f + 0x10, m, 64); fx_mark(frame + 0x10u, 64);
    const uint32_t root = fx_lw(f, 0xA0);
    uint8_t *r = fx_wr(root, 0x10);
    if (!r) return;
    const uint8_t prior = r[3];
    if (!(prior & 3u)) {
        int bad = 0;
        const uint32_t head = fx_w(G_RW, &bad) + 0xBCu, first = fx_w(head, &bad);
        uint8_t *h = fx_wr(head, 4), *n = fx_wr(first + 4u, 4);
        if (!bad && h && n) {
            fx_sw(r, 8, first); fx_sw(r, 12, head); fx_mark(root + 8u, 8);
            fx_sw(n, 0, root + 8u); fx_mark(first + 4u, 4);
            fx_sw(h, 0, root + 8u); fx_mark(head, 4);
        }
    }
    r[3] = prior | 3u; fx_mark(root + 3u, 1);
    f[3] |= 0xCu; fx_mark(frame + 3u, 1);
}

/* ---- colour-key material animations ------------------------------------------------------ */
/* the format this code advances; 0: another one (the slot goes to the old path) */
static int fx_colour_ok(uint32_t ipa){
    const uint8_t *ip = fx_rd(ipa, I_SIZE);
    if (!ip || fx_lw(ip, I_INTERP) != F_KEY_LERP || fx_lw(ip, I_KS) != 24u || fx_lw(ip, I_RS) < 24u) return 0;
    const int32_t tracks = (int32_t)fx_lw(ip, I_TRACKS);
    if (tracks <= 0 || tracks > 64) return 0;
    const uint8_t *a = fx_rd(fx_lw(ip, I_ANIM), 24);
    if (!a || !(fx_lf(a, 12) > 0.0f)) return 0;
    const uint32_t frames = fx_lw(a, 4);
    return frames >= 2u * (uint32_t)tracks && frames < 65536u && fx_rd(fx_lw(a, 16), frames * 24u) && fx_rd(ipa + I_SIZE, (uint32_t)tracks * fx_lw(ip, I_RS));
}
/* the animation format's acquire (1) / release (0): game code (type +0x30) */
static void fx_notify(uint32_t anim, uint32_t acquire){
    int bad = 0;
    const uint32_t type = fx_w(anim, &bad), fn = type ? fx_w(type + 0x30u, &bad) : 0u;
    if (!fn || bad) return;
    const uint32_t args[2] = { anim, acquire };
    fx_notifies++;
    fx_call(fn, args, 2, 0, 0.0f);
}
/* RtAnimInterpolatorSetCurrentAnim's key reset (0894588C), keys only: the records'
 * values are rewritten by the advance that follows */
static void fx_colour_reset(uint32_t ipa, uint32_t anim){
    uint8_t *ip = fx_wr(ipa, I_SIZE);
    if (!ip) return;
    if (fx_lw(ip, I_ANIM)) fx_notify(fx_lw(ip, I_ANIM), 0u);
    fx_notify(anim, 1u);
    ip = fx_wr(ipa, I_SIZE);
    const uint8_t *a = fx_rd(anim, 24);
    if (!ip || !a) return;
    const uint32_t keys = fx_lw(a, 16), tracks = fx_lw(ip, I_TRACKS), rs = fx_lw(ip, I_RS), ks = fx_lw(ip, I_KS);
    fx_sw(ip, I_ANIM, anim); fx_sf(ip, I_TIME, 0.0f);
    uint8_t *rec = fx_wr(ipa + I_SIZE, tracks * rs);
    if (!rec) return;
    for (uint32_t k = 0; k < tracks; k++) { fx_sw(rec + k * rs, 0, keys + k * ks); fx_sw(rec + k * rs, 4, keys + (k + tracks) * ks); }
    fx_mark(ipa + I_SIZE, tracks * rs);
    fx_sw(ip, I_NEXT, keys + tracks * ks * 2u);
    fx_mark(ipa, I_SIZE);
}
/* RtAnimInterpolatorAddAnimTime (08945DDC) for colour keys */
static void fx_colour_advance(uint32_t ipa, float dt){
    if (!(dt > 0.0f)) return;
    fx_mat_anims++;
    uint8_t *ip = fx_wr(ipa, I_SIZE);
    if (!ip) return;
    const uint32_t anim = fx_lw(ip, I_ANIM);
    const uint8_t *a = fx_rd(anim, 24);
    if (!a) return;
    const float duration = fx_lf(a, 12), when = fx_lf(ip, I_CB_TIME), before = fx_lf(ip, I_TIME);
    float time = before + dt;
    int hit = before < when && when <= time, looped = 0;
    fx_sf(ip, I_TIME, time);
    if (time > duration) {
        do { time -= duration; hit |= when <= time; looped = 1; } while (time > duration);
        fx_colour_reset(ipa, anim);
        ip = fx_wr(ipa, I_SIZE); if (!ip) return;
        fx_sf(ip, I_TIME, time);
    }
    if (!fx_lw(ip, I_NEXT)) {
        time = fx_lf(ip, I_TIME);
        fx_colour_reset(ipa, anim);
        ip = fx_wr(ipa, I_SIZE); if (!ip) return;
        fx_sf(ip, I_TIME, time);
    }
    a = fx_rd(anim, 24);
    if (!a) return;
    const uint32_t tracks = fx_lw(ip, I_TRACKS), rs = fx_lw(ip, I_RS), ks = fx_lw(ip, I_KS);
    const uint32_t keys = fx_lw(a, 16), frames = fx_lw(a, 4), end = keys + frames * ks;
    const uint8_t *kb = fx_rd(keys, frames * ks);
    uint8_t *rec = fx_wr(ipa + I_SIZE, tracks * rs);
    if (!kb || !rec || !tracks) return;
    time = fx_lf(ip, I_TIME);
    /* every key whose predecessor's time has passed replaces that predecessor in its track */
    uint32_t cursor = fx_lw(ip, I_NEXT), which = 0;
    while (cursor >= keys && cursor < end) {
        const uint32_t prev = fx_lw(kb, cursor - keys);
        if (prev < keys || prev >= end || !(fx_lf(kb, prev - keys + 4u) <= time)) break;
        uint8_t *pair = 0;
        for (uint32_t tries = 0; tries < tracks; tries++) {
            uint8_t *q = rec + which * rs;
            if (++which == tracks) which = 0;
            if (fx_lw(q, 4) == prev) { pair = q; break; }
        }
        if (!pair) break;   /* not an RW key stream: stop where the game would loop forever */
        fx_sw(pair, 0, prev); fx_sw(pair, 4, cursor);
        cursor = fx_lw(ip, I_NEXT) + ks; fx_sw(ip, I_NEXT, cursor);
    }
    /* 088E3E80 per track: values +8..+24 lerped by (time - t0) / |t1 - t0|, 0 under 0.02 */
    for (uint32_t k = 0; k < tracks; k++) {
        uint8_t *r = rec + k * rs;
        const uint32_t la = fx_lw(r, 0), lb = fx_lw(r, 4);
        if (la < keys || la >= end || lb < keys || lb >= end) continue;
        const uint8_t *ka = kb + (la - keys), *kz = kb + (lb - keys);
        const float t0 = fx_lf(ka, 4);
        float span = fx_lf(kz, 4) - t0;
        if (span < 0.0f) span = -span;
        const float s = span < 0.02f ? 0.0f : (time - t0) / span;
        for (unsigned v = 8; v < 24; v += 4) { const float base = fx_lf(ka, v); fx_sf(r, v, (fx_lf(kz, v) - base) * s + base); }
    }
    fx_mark(ipa + I_SIZE, tracks * rs);
    fx_mark(ipa, I_SIZE);
    /* clip events: game code, after every write */
    const uint32_t timed = fx_lw(ip, I_TIMED_CB), loop = fx_lw(ip, I_LOOP_CB);
    if (hit && timed) {
        const uint32_t args[3] = { ipa, fx_lw(ip, I_TIMED_DATA), timed };
        fx_events++;
        if (!fx_call(timed, args, 3, 0, 0.0f)) { ip = fx_wr(ipa, I_SIZE); if (ip) { fx_sw(ip, I_TIMED_CB, 0u); fx_mark(ipa + I_TIMED_CB, 4); } }
    }
    if (looped && loop) {
        ip = fx_wr(ipa, I_SIZE);
        if (ip) {
            const uint32_t args[3] = { ipa, fx_lw(ip, I_LOOP_DATA), fx_lw(ip, I_LOOP_CB) };
            fx_events++;
            if (args[2] && !fx_call(args[2], args, 3, 0, 0.0f)) { ip = fx_wr(ipa, I_SIZE); if (ip) { fx_sw(ip, I_LOOP_CB, 0u); fx_mark(ipa + I_LOOP_CB, 4); } }
        }
    }
}
/* 088E0124 > 0895AFEC > 088E00E0 > 088DFFF8 over the clone's atomics. check: only test the formats */
static int fx_materials(uint32_t clump, float dt, int check, int *bad){
    const float step = dt < 0.0f ? 0.02f : dt <= 2.0f ? dt : 2.0f;
    const uint32_t ext = fx_w(G_ATOMIC_EXT, bad), head = clump + 8u;
    unsigned guard = 0;
    for (uint32_t link = fx_w(head, bad); link != head && !*bad && guard < 64u; guard++) {
        const uint32_t atomic = link - 64u;
        link = fx_w(link, bad);
        if (!atomic) break;
        const uint32_t block = fx_w(atomic + ext + 20u, bad);
        if (!block) continue;
        for (int set = 0; set < 2; set++) {
            /* materials: count +4, list *(+24 + 4 * +52); single values: count +0, list *(+12 + 4 * +48) */
            const int32_t many = (int32_t)fx_w(block + (set ? 0u : 4u), bad);
            for (int32_t i = 0; i < many && i < 256 && !*bad; i++) {
                const uint32_t list = set ? fx_w(block + 12u + 4u * fx_w(block + 48u, bad), bad) : fx_w(block + 24u + 4u * fx_w(block + 52u, bad), bad);
                const uint32_t anim = fx_w(list + 4u * (uint32_t)i, bad);
                if (!anim || *bad) continue;
                if (check) { if (!fx_colour_ok(anim)) return 0; }
                else fx_colour_advance(anim, step);
            }
        }
    }
    return !*bad;
}

/* ---- the clip ---------------------------------------------------------------------------- */
/* va_advance's own acceptance (anim_vita.c): standard or the game's scaled keys */
static int fx_clip_ok(uint32_t ipa, float *duration){
    const uint8_t *ip = fx_rd(ipa, I_SIZE);
    if (!ip) return 0;
    const uint32_t interp = fx_lw(ip, I_INTERP), rs = fx_lw(ip, I_RS), ks = fx_lw(ip, I_KS);
    const int32_t nodes = (int32_t)fx_lw(ip, I_TRACKS);
    if (!((interp == 0x0894AE10u && rs == 0x24u && ks == 0x24u) || (interp == 0x088E61D8u && rs == 0x30u && ks == 0x30u))) return 0;
    if (nodes <= 0 || nodes > 512) return 0;
    const uint8_t *a = fx_rd(fx_lw(ip, I_ANIM), 24);
    if (!a || !(fx_lf(a, 12) > 0.0f)) return 0;
    *duration = fx_lf(a, 12);
    return 1;
}
/* the residual paths when a kernel declines after the slot was taken (never seen on the
 * device: PERF ANIM_VITA pose_fallback=0 bb_fallback=0): the game's entry at the boundary */
static void fx_guest_advance(uint32_t ipa, float dt){
    const uint32_t args[1] = { ipa };
    fx_call(F_ADVANCE, args, 1, 1, dt);
}
static void fx_pose(uint32_t hier, int *bad){
    const uint32_t flags = fx_w(hier, bad);
    if (va_pose(hier, (flags & 2u) != 0u)) return;
    const uint32_t args[1] = { hier };
    fx_pose_declined++;
    fx_call(F_POSE, args, 1, 0, 0.0f);
}
static void fx_billboards(uint32_t root, uint32_t camera){
    if (!camera || va_billboards(root, camera)) return;
    const uint32_t args[2] = { root, camera };
    fx_bb_declined++;
    fx_call(F_BILLBOARDS, args, 2, 0, 0.0f);
}

/* ---- the slot ----------------------------------------------------------------------------- */
static int fx_decline(unsigned why){ fx_fallback[why]++; return 0; }

int sho_fxn_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt){
    if (!va_advance || !va_pose || !va_billboards) return fx_decline(R_NO_KERNELS);
    const uint8_t *sp = fx_rd(slot, S_SIZE);
    if (!sp) return fx_decline(R_UNMAPPED);
    fx_slot_t s; memset(&s, 0, sizeof s);
    int bad = 0;
    s.slot = slot; s.index = (slot - manager - 0x3C0Cu) / 0x6Cu;
    s.model = fx_lw(sp, S_MODEL); s.hier = fx_lw(sp, S_HIER); s.particles = fx_lw(sp, S_PARTICLES);
    s.user = fx_lw(sp, S_USER); s.anchor = fx_lw(sp, S_ANCHOR); s.fixed = fx_lw(sp, S_FIXED);
    s.frame_cb = fx_lw(sp, S_FRAME_CB); s.bone_cb = fx_lw(sp, S_BONE_CB); s.scale_cb = fx_lw(sp, S_SCALE_CB); s.valid_cb = fx_lw(sp, S_VALID_CB);
    memcpy(&s.flags, sp + S_FLAGS, 2);
    s.animated = fx_lw(sp, S_ANIMATED) != 0u;
    if (!s.model) return fx_decline(R_NO_MODEL);
    if (fx_lw(sp, S_BOUNDS)) return fx_decline(R_BOUNDS);
    const uint32_t entry = fx_lw(sp, S_DEF) + 4u + 4u * sp[S_STAGE];
    const uint8_t *e = fx_rd(entry, 2);
    if (!e) return fx_decline(R_UNMAPPED);
    s.type = e[0]; s.bone = e[1];
    fxd_row *dr = fxd_get(fx_lw(sp, S_DEF));
    const int dprof = dr && !(fxd_pick++ & 3u);
    const uint64_t d0 = dprof ? sho_pool_us() : 0u;
    if (dr) { dr->calls++; dr->type = s.type; dr->cb = fx_lw(sp, S_FRAME_CB); }
    {   /* vrw162 (diagnostic, FIGHT TEST 6-8, debug.c): one effect ended at its first tick, as the game ends it (S_DONE):
         * 6 the muzzle flash (21 nodes), 7 the blood drops (4 nodes with particles), 8 both; known by their shape, not address */
        const int fm = fx_fight_mode();
        const int flash = dr && dr->nodes == 21u, blood = dr && dr->nodes == 4u && dr->ptx;
        if ((fm == 6 && flash) || (fm == 7 && blood) || (fm == 8 && (flash || blood))) {
            uint8_t *d = fx_wr(slot + S_DONE, 4);
            if (d) { fx_sw(d, 0, 1u); fx_mark(slot + S_DONE, 4); fx_ablated++; return 1; }
        }
    }
    if (s.type > 4u) return fx_decline(R_TYPE);
    /* every callback this tick would make is a known accessor */
    if (!fx_known_frame(s.frame_cb) || !fx_known_bone(s.bone_cb) ||
        !(s.scale_cb == 0u || s.scale_cb == CB_SCALE_ONE || s.scale_cb == CB_SCALE_OWNER) ||
        !(s.valid_cb == 0u || s.valid_cb == CB_VALID_OWNER)) return fx_decline(R_CALLBACK);
    const int owned = s.frame_cb == CB_FRAME_OWNER || s.bone_cb == CB_BONE_OWNER || s.scale_cb == CB_SCALE_OWNER || s.valid_cb == CB_VALID_OWNER;
    if (owned) s.owner = fx_owner(s.user, &bad);
    if (bad) return fx_decline(R_UNMAPPED);
    /* a placing callback that would read the game's uninitialised stack: the old path */
    if (s.type <= 2u && !s.fixed && s.frame_cb && !(s.valid_cb && !s.owner)) {
        if ((s.frame_cb == CB_FRAME_OWNER || (s.type <= 1u && s.bone_cb == CB_BONE_OWNER)) && !s.owner) return fx_decline(R_CALLBACK);
        if (s.frame_cb == CB_FRAME_OWNER30 && !s.user) return fx_decline(R_CALLBACK);
        if (s.type <= 1u && !s.bone_cb) return fx_decline(R_CALLBACK);
    }
    /* step = scale * dt */
    float scale = 1.0f;
    if (s.scale_cb == CB_SCALE_OWNER && s.owner) scale = fx_f(s.owner + 400u, &bad) * fx_f(s.owner + 0x2A0u, &bad);
    s.step = scale * dt;
    /* the materials, the clip: formats, and the clip's end */
    if (!fx_materials(s.model, s.step, 1, &bad)) return fx_decline(bad ? R_UNMAPPED : R_MAT_FORMAT);
    int running = 0;
    float before = 0.0f;
    if (s.animated && s.hier) {
        const uint8_t *rb = fx_rd(G_RUNNING, 1);
        if (!rb) return fx_decline(R_UNMAPPED);
        running = rb[0] != 0;
        if (running) {
            s.ip = fx_w(s.hier + 0x20u, &bad);
            float duration;
            if (bad || !fx_clip_ok(s.ip, &duration)) return fx_decline(bad ? R_UNMAPPED : R_CLIP_FORMAT);
            before = fx_f(s.ip + I_TIME, &bad);
            if (!(s.flags & 1u) && s.step > 0.0f) {
                float t = before + s.step;
                if (duration < t) do t -= duration; while (duration < t);
                if (t < before) return fx_decline(R_CLIP_END);
            }
        }
    }
    s.frame = fx_w(s.model + 4u, &bad);
    if (bad) return fx_decline(R_UNMAPPED);
    fx_m m;
    const int plan = fx_attach_plan(&s, &m, &bad);
    if (plan < 0) return fx_decline(bad ? R_UNMAPPED : R_CALLBACK);

    /* ---- taken: from here the slot is ticked here ---- */
    uint64_t d1 = dprof ? sho_pool_us() : 0u, d2 = 0u, d3 = 0u, d4 = 0u;
    if (dr) { dr->taken++; dr->ptx = s.particles != 0u; if (s.ip) { const uint8_t *ipp = fx_rd(s.ip, I_SIZE); if (ipp) dr->nodes = fx_lw(ipp, I_TRACKS); } }
    const uint32_t owner_tag = sho_prof_fn;
    sho_prof_fn = F_SLOT_TICK;
    fx_native++;
    const int timed = !(fx_pick++ & 15u);
    const uint64_t t0 = timed ? sho_pool_us() : 0u;
    FX_SEC_IN(1u); fx_attach_apply(&s, plan, &m); FX_SEC_OUT();
    if (dprof) d2 = sho_pool_us();
    bad = 0;
    { FX_SEC_IN(2u); const uint64_t a0 = fx_mat_anims; fx_materials(s.model, s.step, 0, &bad); if (dr) dr->anims = (uint32_t)(fx_mat_anims - a0); FX_SEC_OUT(); }
    if (dprof) d3 = sho_pool_us();
    if (s.particles) {
        if (sho_ptx_update_handle) { FX_SEC_IN(3u); sho_ptx_update_handle(s.particles, s.step, s.step); FX_SEC_OUT(); fx_ptx_c++; }
        else {
            const uint32_t args[1] = { s.particles };
            fx_call(F_PTX_UPDATE, args, 1, 1, s.step);
            fx_ptx_guest++;
        }
    }
    if (dprof) d4 = sho_pool_us();
    if (running) {
        bad = 0;
        uint32_t root;
        /* va_effect_clip: what it did not do, the residual paths do, in order */
        FX_SEC_IN(4u);
        const int done = SHO_FIX_ANIM_A2 && va_effect_clip ? va_effect_clip(s.ip, s.hier, s.model, camera, s.step) : -1;
        if (done < 0) {
            if (!va_advance(s.ip, s.step)) { fx_adv_declined++; fx_guest_advance(s.ip, s.step); }
            fx_pose(s.hier, &bad);
            root = fx_w(s.model + 4u, &bad);
            fx_billboards(root, camera);
        } else {
            fx_clip_fused += done == 3;
            if (done < 1) { fx_adv_declined++; fx_guest_advance(s.ip, s.step); }
            if (done < 2) fx_pose(s.hier, &bad);
            root = fx_w(s.model + 4u, &bad);
            if (done < 3) fx_billboards(root, camera);
        }
        FX_SEC_OUT();
        /* the end predicted above did not hold (a clip event moved the time): done as
         * the game does, held without the material rewind; counted */
        uint16_t flags; const uint8_t *fp = fx_rd(slot + S_FLAGS, 2);
        memcpy(&flags, fp ? fp : (const uint8_t *)&s.flags, 2);
        const float now = fx_f(s.ip + I_TIME, &bad);
        if (!(flags & 1u) && now < before) {
            fx_end_missed++;
            if (flags & 0x10u) {
                uint8_t *h = fx_wr(slot + S_HELD, 4);
                if (h) { fx_sw(h, 0, 1u); fx_mark(slot + S_HELD, 4); }
                if (!va_advance(s.ip, before - now)) fx_guest_advance(s.ip, before - now);
                fx_pose(s.hier, &bad);
                fx_billboards(root, camera);
            } else {
                uint8_t *d = fx_wr(slot + S_DONE, 4);
                if (d) { fx_sw(d, 0, 1u); fx_mark(slot + S_DONE, 4); }
            }
        }
    }
    if (timed) { fx_us += sho_pool_us() - t0; fx_sampled++; }
    if (dprof) {
        const uint64_t d5 = sho_pool_us();
        dr->timed++;
        dr->us[FXD_CHECK] += d1 - d0; dr->us[FXD_ATTACH] += d2 - d1; dr->us[FXD_MAT] += d3 - d2;
        dr->us[FXD_PTX] += d4 - d3; dr->us[FXD_CLIP] += d5 - d4;
    }
    sho_prof_fn = owner_tag;
    return 1;
}

void sho_fxn_tick_end(void){
    if (++fx_ticks & 0x3FFu) return;
    char why[256]; size_t n = 0; uint64_t fb = 0;
    for (unsigned k = 0; k < R_COUNT; k++) {
        fb += fx_fallback[k];
        if (n < sizeof why) {
            const int w = snprintf(why + n, sizeof why - n, " %s=%llu", fx_reason_name[k], (unsigned long long)fx_fallback[k]);
            n = w > 0 ? n + (size_t)w : n;
        }
    }
    fprintf(stderr, "PERF FXNATIVE ticks=%llu native=%llu fallback=%llu%s adv_declined=%llu pose_declined=%llu bb_declined=%llu end_missed=%llu "
        "invalid=%llu mat_anims=%llu notify=%llu events=%llu ptx_c=%llu ptx_guest=%llu clip_fused=%llu sampled=%llu us_slot=%.1f ablated=%llu\n",
        (unsigned long long)fx_ticks, (unsigned long long)fx_native, (unsigned long long)fb, why,
        (unsigned long long)fx_adv_declined, (unsigned long long)fx_pose_declined, (unsigned long long)fx_bb_declined, (unsigned long long)fx_end_missed,
        (unsigned long long)fx_invalid, (unsigned long long)fx_mat_anims, (unsigned long long)fx_notifies, (unsigned long long)fx_events,
        (unsigned long long)fx_ptx_c, (unsigned long long)fx_ptx_guest, (unsigned long long)fx_clip_fused, (unsigned long long)fx_sampled,
        fx_sampled ? (double)fx_us / (double)fx_sampled : 0.0, (unsigned long long)fx_ablated);
    /* the per-effect rows, biggest estimated total first (estimate = taken * mean) */
    unsigned order[FXD_ROWS]; double est[FXD_ROWS];
    for (unsigned i = 0; i < fxd_used; i++) {
        uint64_t t = 0; for (unsigned k = 0; k < FXD_PARTS; k++) t += fxd[i].us[k];
        est[i] = fxd[i].timed ? (double)t / (double)fxd[i].timed * (double)fxd[i].calls : 0.0; order[i] = i;
    }
    for (unsigned i = 1; i < fxd_used; i++) for (unsigned j = i; j > 0 && est[order[j]] > est[order[j - 1]]; j--) { const unsigned x = order[j]; order[j] = order[j - 1]; order[j - 1] = x; }
    for (unsigned n = 0; n < fxd_used && n < 12u; n++) {
        const fxd_row *r = &fxd[order[n]]; const double q = r->timed ? 1.0 / (double)r->timed : 0.0;
        fprintf(stderr, "PERF FXDEF ticks=%llu def=%08X key=%08X%08X type=%u cb=%08X calls=%llu taken=%llu nodes=%u anims=%u ptx=%u "
            "us check=%.1f attach=%.1f mat=%.1f ptx=%.1f clip=%.1f total_ms=%.0f lost=%llu\n",
            (unsigned long long)fx_ticks, r->def, r->key0, r->key1, r->type, r->cb, (unsigned long long)r->calls, (unsigned long long)r->taken,
            r->nodes, r->anims, r->ptx, r->us[FXD_CHECK] * q, r->us[FXD_ATTACH] * q, r->us[FXD_MAT] * q, r->us[FXD_PTX] * q, r->us[FXD_CLIP] * q,
            est[order[n]] / 1000.0, (unsigned long long)fxd_lost);
    }
}
#else
int sho_fxn_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt){ (void)manager; (void)slot; (void)camera; (void)dt; return 0; }
void sho_fxn_tick_end(void){}
#endif
