/* anim_mc core: a character's animation advance (see anim_mc.h). Behaviour from the REA pseudocode of each
 * function named below; plain C over the game's objects through anim_mc_mem.h, other subsystems through
 * the amc_b_* boundaries. No guest registers, no guest calls.
 *
 * Character fields (C = the character, +0x30 into an enemy):
 *   +0x38 frame, +0x3C vtable, +0x48 attached model component, +0xCC clip table (0x60 per clip: +0x24 anim,
 *   +0x28 effect defs[], +0x48 u16 bones[], +0x58 count), +0xE0 / +0xE4 main / upper hierarchy (+0x20 its
 *   interpolator), +0x150 root motion block R, +0x154 cross-fade source block, +0x160 / +0x164 upper fade
 *   interpolators, +0x168 / +0x16C the clocks the layers advance, +0x170..+0x17C clip index / fade target of
 *   both layers, +0x180..+0x18C fade length / left, +0x190 / +0x194 speeds, +0x198 / +0x19C playing,
 *   +0x1A0..+0x1A3 "started" / "ended" flags, +0x1A4 / +0x1A8 repeat modes, +0x1B0 root move, +0x1C0 root
 *   delta, +0x1D0 root bone, +0x1D4 bone bounds, +0x1DC[16] / +0x21C clip effects, +0x220 / +0x224 / +0x228
 *   event clip / anim / last time, +0x250 events on, +0x253 root move pending, +0x255 upper layer on,
 *   +0x256, +0x257 skip one root move, +0x258 root yaw delta, +0x2A0 time scale.
 *   R: +0 delta (4 floats), +0x10 last (4), +0x20 yaw delta, +0x24 yaw, +0x28 clock, +0x2C/+0x2D/+0x2E mode.
 * Interpolator (RtAnimInterpolator): +0 anim, +4 time, +8 next key, +0xC timed cb, +0x10 data, +0x14 cb
 *   time, +0x18 loop cb, +0x1C data, +0x24 record size, +0x2C tracks, +0x40 blend, +0x44 interpolate,
 *   +0x4C records (key1, key2, value: +8 quaternion, +0x18 translation, rich: +0x24 scale).
 * Anim: +0xC duration, +0x14 custom data. Key: +0 previous key, +4 time. */
#include <math.h>
#include <string.h>
#include "anim_mc.h"
#include "anim_mc_mem.h"
#include "../a1_math.h"

amc_stats amc_stat;

static inline void z3(uint32_t a){ amc_wf(a, 0.0f); amc_wf(a + 4u, 0.0f); amc_wf(a + 8u, 0.0f); }
static inline void cp3(uint32_t d, uint32_t s){ amc_w32(d, amc_r32(s)); amc_w32(d + 4u, amc_r32(s + 4u)); amc_w32(d + 8u, amc_r32(s + 8u)); }
static inline uint32_t ip_of(uint32_t holder){ return amc_r32(holder + 0x20u); }
static inline uint32_t record(uint32_t ip, uint32_t n){ return ip + 0x4Cu + n * amc_r32(ip + 0x24u); }
static inline uint32_t root_record(uint32_t C){ return record(amc_r32(C + 0x168u), amc_r32(C + 0x1D0u)); }
static inline int game_running(void){ return amc_r8(AMC_G_RUNNING) != 0; }   /* 08911CA8 */

/* ---------------------------------------------------------------- blends (interpolator +0x40) */
/* 0894AEFC: translation lerp, rotation slerp (089CE784). */
static void blend_std(float t, uint32_t out, uint32_t a, uint32_t b){
    for (uint32_t o = 0x18u; o <= 0x20u; o += 4u) amc_wf(out + o, amc_rf(a + o) + t * (amc_rf(b + o) - amc_rf(a + o)));
    float qa[4], qb[4], q[4];
    for (int i = 0; i < 4; i++) { qa[i] = amc_rf(a + 8u + 4u * i); qb[i] = amc_rf(b + 8u + 4u * i); }
    a1_slerp(q, qa, qb, t);
    for (int i = 0; i < 4; i++) amc_wf(out + 8u + 4u * i, q[i]);
}
/* 088E5FCC: the rich key: the shorter way round (b's quaternion is turned over in place), slerp, and the six
 * scalars (translation, scale) moved by the slerp's b weight. */
static void blend_rich(float t, uint32_t out, uint32_t a, uint32_t b){
    float qa[4], qb[4];
    for (int i = 0; i < 4; i++) { qa[i] = amc_rf(a + 8u + 4u * i); qb[i] = amc_rf(b + 8u + 4u * i); }
    float dot = ((qa[0] * qb[0] + qa[1] * qb[1]) + qa[2] * qb[2]) + qa[3] * qb[3];
    if (dot < 0.0f) { for (int i = 0; i < 4; i++) { qb[i] = -qb[i]; amc_wf(b + 8u + 4u * i, qb[i]); } dot = -dot; }
    float wa = 1.0f - t, wb = t;
    if (dot < 0.999f) { const float angle = acosf(dot), den = sinf(angle); wa = sinf(wa * angle) / den; wb = sinf(t * angle) / den; }
    for (int i = 0; i < 4; i++) amc_wf(out + 8u + 4u * i, wa * qa[i] + wb * qb[i]);
    for (uint32_t o = 0x18u; o < 0x30u; o += 4u) { const float va = amc_rf(a + o); amc_wf(out + o, va + wb * (amc_rf(b + o) - va)); }
}
#define AMC_BLEND_STD  0x0894AEFCu   /* types 1, 0x1101, 0x1108, 0x1109 */
#define AMC_BLEND_RICH 0x088E5FCCu   /* type 0x44A07195 and 0x1102 (its copy) */

/* 08945C98: every track of out = blend(t) of from and to (out's own blend function). */
void amc_blend_layers(float t, uint32_t out, uint32_t from, uint32_t to){
    const uint32_t fn = amc_r32(out + 0x40u);
    const int32_t n = (int32_t)amc_r32(out + 0x2Cu);
    if (fn != AMC_BLEND_STD && fn != AMC_BLEND_RICH) { amc_stat.blend_unknown++; return; }
    for (int32_t i = 0; i < n; i++) {
        const uint32_t o = record(out, (uint32_t)i), a = record(from, (uint32_t)i), b = record(to, (uint32_t)i);
        if (fn == AMC_BLEND_STD) blend_std(t, o, a, b); else blend_rich(t, o, a, b);
    }
}

/* ---------------------------------------------------------------- clock helpers */
/* 08945C44: move the clock to `time` (forward through the engine, backward here). */
void amc_seek(uint32_t ip, float time){
    amc_stat.seeks++;
    const float d = time - amc_rf(ip + 4u);
    if (0.0f <= d) amc_b_clock(ip, d); else amc_step_back(ip, -d);
}

static void run_callback(uint32_t ip, uint32_t slot){
    const uint32_t fn = amc_r32(ip + slot);
    if (!fn) return;
    int keep = 1;
    if (!amc_callback(fn, ip, amc_r32(ip + slot + 4u), &keep)) return;   /* counted in amc_callback */
    if (!keep) amc_w32(ip + slot, 0);
}

/* 08945A54: the clock steps back by `back`; past the clip's start it wraps (restart + advance), otherwise
 * each track walks its key pair back along the previous-key links and re-interpolates. */
void amc_step_back(uint32_t ip, float back){
    amc_stat.step_backs++;
    const float before = amc_rf(ip + 4u), cb_time = amc_rf(ip + 0x14u);
    float t = before - back;
    int hit = 0, wrapped = 0;
    if (cb_time < before && !(cb_time < t)) hit = 1;
    amc_wf(ip + 4u, t);
    if (t < 0.0f) {
        const uint32_t anim = amc_r32(ip);
        const float duration = amc_rf(anim + 0xCu);
        do t += duration; while (t < 0.0f);
        amc_wf(ip + 4u, t);
        amc_b_clip_start(ip, anim);
        amc_b_clock(ip, t);
        hit |= amc_rf(ip + 4u) < cb_time;
        wrapped = 1;
    } else {
        const uint32_t n = amc_r32(ip + 0x2Cu), rs = amc_r32(ip + 0x24u), fn = amc_r32(ip + 0x44u);
        const uint32_t data = amc_r32(amc_r32(ip) + 0x14u);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t rec = ip + 0x4Cu + i * rs;
            uint32_t k1 = amc_r32(rec);
            if (t < amc_rf(k1 + 4u)) {
                amc_w32(rec + 4u, k1);
                for (;;) {
                    k1 = amc_r32(k1);
                    amc_w32(rec, k1);
                    if (amc_rf(k1 + 4u) <= t) break;
                    amc_w32(rec + 4u, k1);
                }
            }
            amc_b_interpolate(fn, rec, k1, amc_r32(rec + 4u), data, t);
        }
        amc_w32(ip + 8u, 0);
    }
    if (hit) run_callback(ip, 0x0Cu);
    if (wrapped) run_callback(ip, 0x18u);
}

/* ---------------------------------------------------------------- root motion */
/* the root bone's translation since the last tick, into R (088041D4's common part) */
static void root_take(uint32_t R, uint32_t rec){
    cp3(R, rec + 0x18u);
    for (uint32_t o = 0; o < 16u; o += 4u) amc_wf(R + o, amc_rf(R + o) - amc_rf(R + 0x10u + o));
    cp3(R + 0x10u, rec + 0x18u);
    z3(rec + 0x18u);
}
/* 08972BE4 + the turn to degrees about +y: the root bone's rotation as a yaw */
static float quat_yaw(uint32_t q){
    const float x = amc_rf(q), y = amc_rf(q + 4u), z = amc_rf(q + 8u), w = amc_rf(q + 12u);
    const float len = sqrtf(x * x + y * y + z * z);
    float inv = 0.0f;
    if (0.0f < len) inv = 1.0f / len;
    const float half = atan2f(len, w);
    float axis_y, deg;
    if (1.5707964f < half) { axis_y = y * -inv; deg = (3.1415927f - half) * 114.59155f; }
    else { axis_y = y * inv; deg = half * 114.59155f; }
    return axis_y < 0.0f ? 360.0f - deg : deg;
}
/* 088041D4: the root bone's motion of this tick, by the root block's mode: +0x2C moves the character
 * (C+0x1B0, unless +0x257 skips one), +0x2D only reports it (C+0x1C0), +0x2E moves and turns (the bone's
 * rotation becomes the yaw delta C+0x258; the bone keeps no rotation). The bone itself keeps none of it. */
void amc_root_motion(uint32_t C){
    z3(C + 0x1B0u); z3(C + 0x1C0u);
    const uint32_t R = amc_r32(C + 0x150u);
    const int playing = amc_r32(C + 0x198u) != 0;
    if (amc_r8(R + 0x2Cu) || amc_r8(R + 0x2Du)) {
        const int move = amc_r8(R + 0x2Cu) != 0;
        const uint32_t rec = root_record(C);
        if (!playing) {
            z3(rec + 0x18u); z3(R); z3(R + 0x10u);
            if (!move) z3(C + 0x1C0u);
            return;
        }
        root_take(R, rec);
        if (move) {
            if (!amc_r8(C + 0x257u)) cp3(C + 0x1B0u, R);
            amc_w8(C + 0x257u, 0);
        } else cp3(C + 0x1C0u, R);
    } else if (amc_r8(R + 0x2Eu)) {
        const uint32_t rec = root_record(C);
        root_take(R, rec);
        const float yaw = quat_yaw(rec + 8u);
        amc_wf(rec + 8u, 0.0f); amc_wf(rec + 0x14u, 1.0f); amc_wf(rec + 0xCu, 0.0f); amc_wf(rec + 0x10u, 0.0f);
        amc_wf(R + 0x20u, yaw - amc_rf(R + 0x24u));
        amc_wf(R + 0x24u, yaw);
        amc_w32(C + 0x258u, amc_r32(R + 0x20u));
        cp3(C + 0x1B0u, R);
    }
}

/* ---------------------------------------------------------------- fades */
static uint32_t clip_anim(uint32_t C, int32_t index){ return amc_r32(amc_r32(C + 0xCCu) + (uint32_t)index * 0x60u + 0x24u); }
/* 088045D0: the main layer's fade ended: its own clock takes the target clip at the fade clock's time */
static void main_fade_end(uint32_t C){
    const uint32_t ip = ip_of(amc_r32(C + 0xE0u)), R = amc_r32(C + 0x150u);
    amc_b_clip_start(ip, clip_anim(C, (int32_t)amc_r32(C + 0x170u)));
    amc_seek(ip, amc_rf(amc_r32(R + 0x28u) + 4u));
    amc_w8(C + 0x1A0u, 1);
    amc_w32(C + 0x168u, ip);
    if (amc_r8(R + 0x2Cu)) z3(root_record(C) + 0x18u);
}
/* 08804688: the same for the upper layer */
static void sub_fade_end(uint32_t C){
    const uint32_t ip = ip_of(amc_r32(C + 0xE4u));
    amc_b_clip_start(ip, clip_anim(C, (int32_t)amc_r32(C + 0x178u)));
    amc_seek(ip, amc_rf(amc_r32(C + 0x160u) + 4u));
    amc_w8(C + 0x1A1u, 1);
    amc_w32(C + 0x16Cu, ip);
}
/* one layer's cross-fade step; returns 1 when it ended */
/* the layer's interpolator and the two blended records are read only once the fade is on, as 08804700 does:
 * a character without the sub layer has C+0xE4 = 0 (vrw188d crash: read32 0x00000020) */
static int fade_step(uint32_t C, uint32_t left_at, uint32_t len_at, uint32_t index_at, uint32_t target_at, int sub, float step){
    const float left = amc_rf(C + left_at);
    if (!(0.0f < left) || (int32_t)amc_r32(C + target_at) == -1) return 0;
    amc_stat.fades++;
    const uint32_t out = sub ? ip_of(amc_r32(C + 0xE4u)) : ip_of(amc_r32(C + 0xE0u));
    const uint32_t from = sub ? amc_r32(C + 0x160u) : amc_r32(amc_r32(C + 0x150u) + 0x28u);
    const uint32_t to = sub ? amc_r32(C + 0x164u) : amc_r32(amc_r32(C + 0x154u) + 0x28u);
    amc_blend_layers(left / amc_rf(C + len_at), out, from, to);
    const float now = left - step;
    amc_wf(C + left_at, now);
    if (!(now <= 0.0f)) return 0;
    amc_w32(C + index_at, amc_r32(C + target_at));
    amc_w32(C + target_at, 0xFFFFFFFFu);
    amc_stat.fade_ends++;
    return 1;
}

/* ---------------------------------------------------------------- 08804700 */
void amc_advance(uint32_t C, float dt){
    if (!game_running()) return;
    amc_stat.advance++;
    const float scale = amc_rf(C + 0x2A0u), sub_speed = amc_rf(C + 0x194u);
    const float step = amc_rf(C + 0x190u) * scale * dt;
    if (amc_r32(C + 0x198u) == 1u) {
        amc_w8(C + 0x1A2u, 0);
        amc_stat.clock++;
        amc_b_clock(amc_r32(C + 0x168u), step);
        amc_root_motion(C);
        if (fade_step(C, 0x184u, 0x180u, 0x170u, 0x174u, 0, step))
            main_fade_end(C);
        if (fade_step(C, 0x18Cu, 0x188u, 0x178u, 0x17Cu, 1, step))
            sub_fade_end(C);
        amc_w8(C + 0x256u, 0);
        amc_stat.poses++;
        amc_b_pose(amc_r32(C + 0xE0u));
    }
    if (amc_r8(C + 0x255u)) {
        if (amc_r32(C + 0x19Cu) == 1u) {
            amc_w8(C + 0x1A3u, 0);
            amc_stat.clock++;
            amc_b_clock(amc_r32(C + 0x16Cu), sub_speed * scale * dt);
        }
        amc_stat.poses++;
        amc_b_pose(amc_r32(C + 0xE4u));
    }
    if (amc_r32(C + 0x198u) == 1u || amc_r32(C + 0x19Cu) == 1u) {
        amc_events(C);
        const uint32_t bb = amc_r32(C + 0x1D4u);
        if (bb) amc_bone_bounds(bb);
    }
}

/* 088048FC: the tick part of the character handler (0883D71C first: 0883DDBC is empty, 0880B2AC hands the
 * tick to the attached model component when it has a model and a clump) */
void amc_tick(uint32_t C, uint32_t msg){
    const int tick = amc_r32(msg) == amc_r32(AMC_MSG_TICK);
    const uint32_t comp = C + 0x48u;
    if (tick && amc_r32(comp + 0x20u) && amc_r32(comp + 0x1Cu)) amc_b_attached(comp, amc_r32(msg + 4u));
    if (tick) amc_advance(C, amc_rf(amc_r32(msg + 4u) + 8u));
}

/* ---------------------------------------------------------------- clip events */
/* 08806714: drop one effect from the character's list (the last one takes its place) */
static void events_forget(uint32_t C, uint32_t slot){
    const uint32_t n = amc_r32(C + 0x21Cu);
    for (uint32_t i = 0; i < n; i++) {
        if (amc_r32(C + 0x1DCu + 4u * i) != slot) continue;
        const int32_t last = (int32_t)n - 1;
        if (0 < last && (int32_t)i < last) amc_w32(C + 0x1DCu + 4u * i, amc_r32(C + 0x1DCu + 4u * (uint32_t)last));
        amc_w32(C + 0x21Cu, (uint32_t)last);
        return;
    }
}
/* 08806AD0: release the clip's effects (all, or the finished ones) */
void amc_events_stop(uint32_t C, int all){
    uint32_t gone[16], k = 0;
    const uint32_t n = amc_r32(C + 0x21Cu);
    for (uint32_t i = 0; i < n && k < 16u; i++) {
        const uint32_t s = amc_r32(C + 0x1DCu + 4u * i);
        if (all || amc_b_fx_finished(s)) { amc_b_fx_release(s); amc_stat.fx_released++; gone[k++] = s; }
    }
    for (uint32_t i = 0; i < k; i++) events_forget(C, gone[i]);
}
/* 088067C8 (+08806790): the character joins the effect owners' list (once) */
void amc_owner_register(uint32_t C){
    const uint32_t L = amc_r32(AMC_G_OWNERS);
    for (uint32_t p = amc_r32(L + 8u); p; p = amc_r32(p + 4u)) if (amc_r32(p) == C) return;
    const uint32_t node = amc_r32(L);
    if (!node) return;
    uint32_t next = amc_r32(node + 4u);
    const uint32_t prev = amc_r32(node + 8u);
    if (prev) { amc_w32(prev + 4u, next); next = amc_r32(node + 4u); }
    if (next) amc_w32(next + 8u, prev);
    if (amc_r32(L) == node) amc_w32(L, amc_r32(node + 4u));
    amc_w32(L + 4u, amc_r32(L + 4u) - 1u);
    const uint32_t head = amc_r32(L + 8u);
    if (head) amc_w32(head + 8u, node);
    amc_w32(node + 4u, head);
    amc_w32(node + 8u, 0);
    amc_w32(L + 8u, node);
    amc_w32(L + 0xCu, amc_r32(L + 0xCu) + 1u);
    amc_w32(L + 0x14u, amc_r32(L + 0x14u) - 1u);
    amc_w32(node, C);
}
/* 088070E0: when the main clock's clip changed or wrapped, the old clip's finished effects go and the
 * new clip's effects are spawned on their bones (at most 16 held) */
void amc_events(uint32_t C){
    const uint32_t ip = amc_r32(C + 0x168u);
    const float now = amc_rf(ip + 4u);                 /* 08805E34 */
    const uint32_t anim = amc_r32(ip);
    const int same = amc_r32(C + 0x224u) == anim;
    const int wrapped = same && now < amc_rf(C + 0x228u);
    amc_wf(C + 0x228u, now);
    if (!amc_r8(C + 0x250u) || (same && !wrapped)) return;
    amc_events_stop(C, 0);
    int32_t idx = (int32_t)amc_r32(C + 0x174u);
    amc_w32(C + 0x224u, amc_r32(amc_r32(C + 0x168u)));
    if (idx == -1 || idx == (int32_t)amc_r32(C + 0x170u)) idx = (int32_t)amc_r32(C + 0x170u);
    amc_w32(C + 0x220u, (uint32_t)idx);
    amc_owner_register(C);                              /* vtable +0xAC = 0880687C (every class) */
    const uint32_t clip = amc_r32(C + 0xCCu) + (uint32_t)idx * 0x60u;
    const uint32_t n = amc_r32(clip + 0x58u);
    for (uint32_t i = 0; i < n; i++) {
        if (amc_r32(C + 0x21Cu) >= 16u) continue;
        uint32_t s = 0;
        const uint32_t filled = amc_b_fx_spawn(amc_r32(clip + 0x28u + 4u * i), amc_r32(C + 8u), C, amc_r16(clip + 0x48u + 2u * i), &s);
        amc_stat.events_fired++;
        if (!filled) continue;
        const uint32_t k = amc_r32(C + 0x21Cu);
        amc_w32(C + 0x21Cu, k + 1u);
        amc_w32(C + 0x1DCu + 4u * k, s);
        amc_stat.fx_spawned++;
    }
}

/* ---------------------------------------------------------------- bone bounds (0880B9B8) */
/* 0895BA38: a morphing geometry's bounding sphere between its two morph targets */
static void morph_sphere(uint32_t g){
    const uint32_t geo = amc_r32(g + 0x18u);
    if (!geo) return;
    const int32_t a = (int16_t)amc_r16(g + 0x50u), b = (int16_t)amc_r16(g + 0x52u), n = (int32_t)amc_r32(geo + 0x18u);
    const uint32_t targets = amc_r32(geo + 0x5Cu);
    if (a == b || n <= a || n <= b) {
        const uint32_t t = (n <= a || n <= b) ? targets : targets + (uint32_t)a * 0x1Cu;
        for (uint32_t o = 0; o < 16u; o += 4u) amc_w32(g + 0x1Cu + o, amc_r32(t + 4u + o));
    } else {
        const uint32_t ta = targets + (uint32_t)a * 0x1Cu, tb = targets + (uint32_t)b * 0x1Cu;
        const float k = amc_rf(g + 0x58u) * amc_rf(g + 0x5Cu);
        amc_wf(g + 0x28u, (amc_rf(tb + 0x10u) - amc_rf(ta + 0x10u)) * k + amc_rf(ta + 0x10u));
        for (uint32_t o = 0; o < 12u; o += 4u) amc_wf(g + 0x1Cu + o, (amc_rf(tb + 4u + o) - amc_rf(ta + 4u + o)) * k + amc_rf(ta + 4u + o));
    }
    amc_w32(g + 0x4Cu, amc_r32(g + 0x4Cu) & ~2u);
    amc_w8(g + 3u, (uint8_t)(amc_r8(g + 3u) | 1u));
}
/* 08991E84: the inverse of a frame matrix (flag 0x20000 with the engine's: identity -> copy; flags 3:
 * orthonormal -> transpose, 08991698; else the general 3x3 inverse, 08992ACC) */
static void matrix_inverse(float o[16], uint32_t m){
    float s[16]; uint32_t flags = amc_r32(m + 12u);
    for (int i = 0; i < 16; i++) s[i] = amc_rf(m + 4u * (uint32_t)i);
    const uint32_t eng = amc_r32(amc_r32(AMC_G_RW_ENGINE) + amc_r32(AMC_G_RW_MATOFS) + 4u);
    if (eng & 0x20000u & flags) { memcpy(o, s, sizeof s); return; }
    if ((flags & 3u) == 3u) {
        o[0] = s[0]; o[1] = s[4]; o[2] = s[8]; o[4] = s[1]; o[5] = s[5]; o[6] = s[9]; o[8] = s[2]; o[9] = s[6]; o[10] = s[10];
        o[12] = -(s[12] * s[0] + s[13] * s[1] + s[14] * s[2]);
        o[13] = -(s[12] * s[4] + s[13] * s[5] + s[14] * s[6]);
        o[14] = -(s[12] * s[8] + s[13] * s[9] + s[14] * s[10]);
        return;
    }
    const float c0 = s[5] * s[10] - s[6] * s[9], c1 = s[2] * s[9] - s[1] * s[10], c2 = s[1] * s[6] - s[2] * s[5];
    const float det = c0 * s[0] + c1 * s[4] + c2 * s[8];
    const float r = det == 0.0f ? 1.0f : 1.0f / det;
    o[0] = c0 * r; o[1] = c1 * r; o[2] = c2 * r;
    o[4] = (s[6] * s[8] - s[4] * s[10]) * r; o[5] = (s[0] * s[10] - s[2] * s[8]) * r; o[6] = (s[2] * s[4] - s[0] * s[6]) * r;
    o[8] = (s[4] * s[9] - s[5] * s[8]) * r; o[9] = (s[1] * s[8] - s[0] * s[9]) * r; o[10] = (s[0] * s[5] - s[1] * s[4]) * r;
    o[12] = -(s[12] * o[0] + s[13] * o[4] + s[14] * o[8]);
    o[13] = -(s[12] * o[1] + s[13] * o[5] + s[14] * o[9]);
    o[14] = -(s[12] * o[2] + s[13] * o[6] + s[14] * o[10]);
}
/* 0880B9B8: per part, the sphere around its bones' spheres, in the part's frame space unless the part says
 * world (flag 0x4000), scaled by self+4, into the part object's sphere (+0x1C) */
void amc_bone_bounds(uint32_t self){
    amc_stat.bounds++;
    for (uint32_t node = amc_r32(self + 8u); node; node = amc_r32(node)) {
        const uint32_t obj = amc_r32(node + 4u);
        const uint32_t ltm = amc_b_frame_ltm(amc_r32(obj + 4u));
        if (amc_r32(obj + 0x4Cu) & 2u) morph_sphere(obj);
        const uint32_t flags = amc_r32(amc_r32(node + 8u));
        const int32_t count = (int32_t)amc_r32(node + 16u);
        uint32_t b = amc_r32(node + 12u);
        const uint32_t m0 = amc_r32(b) + 0x30u;
        float lo[3] = { amc_rf(m0), amc_rf(m0 + 4u), amc_rf(m0 + 8u) }, hi[3] = { lo[0], lo[1], lo[2] };
        for (int32_t i = 0; i < count; i++, b += 16u) {
            const uint32_t m = amc_r32(b) + 0x30u;
            const float r = amc_rf(b + 12u);
            for (int k = 0; k < 3; k++) {
                const float p = amc_rf(m + 4u * (uint32_t)k);
                if (!(lo[k] <= p - r)) lo[k] = p - r;
                if (hi[k] < p + r) hi[k] = p + r;
            }
        }
        float c[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
        const float ex = hi[0] - c[0], ey = hi[1] - c[1], ez = hi[2] - c[2];
        const float radius = sqrtf(ex * ex + ey * ey + ez * ez);
        if (!(flags & 0x4000u)) {   /* 089962C8 = 08995EEC: the point through the inverse */
            float inv[16]; matrix_inverse(inv, ltm);
            const float x = c[0], y = c[1], z = c[2];
            c[0] = x * inv[0] + y * inv[4] + z * inv[8] + inv[12];
            c[1] = x * inv[1] + y * inv[5] + z * inv[9] + inv[13];
            c[2] = x * inv[2] + y * inv[6] + z * inv[10] + inv[14];
        }
        amc_wf(obj + 0x1Cu, c[0]); amc_wf(obj + 0x20u, c[1]); amc_wf(obj + 0x24u, c[2]);
        amc_wf(obj + 0x28u, radius * amc_rf(self + 4u));
    }
}

/* ---------------------------------------------------------------- interpolator callbacks */
/* 088049A0: the root bone's pending translation moves the character (frame axes), then the bone keeps none */
static void root_move(uint32_t C){
    const uint32_t rec = root_record(C);
    const float t0 = amc_rf(rec + 0x18u), t1 = amc_rf(rec + 0x1Cu), t2 = amc_rf(rec + 0x20u);
    float m[16];
    const uint32_t f = amc_r32(C + 0x38u) + 0x10u;     /* 0883E2CC */
    for (int i = 0; i < 16; i++) m[i] = amc_rf(f + 4u * (uint32_t)i);
    for (int k = 0; k < 3; k++) m[12 + k] = m[12 + k] + m[k] * t0 + m[4 + k] * t1 + m[8 + k] * t2;
    amc_stat.places++;
    amc_b_place(C, m);
    z3(rec + 0x18u);
    amc_w8(C + 0x253u, 0);
}
#define AMC_CB_MAIN_END  0x08805EECu
#define AMC_CB_SUB_END   0x08805F98u
#define AMC_CB_NONE      0x08805EE4u
#define AMC_CB_PROP_END  0x0888B2B4u
int amc_callback(uint32_t fn, uint32_t ip, uint32_t data, int *keep){
    amc_stat.callbacks++;
    *keep = ip != 0;   /* every one of them returns the interpolator */
    switch (fn) {
    case AMC_CB_MAIN_END: {   /* the main clip ended: a clip that does not repeat stops at its last frame */
        const uint32_t C = data;
        if (ip == amc_r32(C + 0x168u) && amc_r32(C + 0x1A4u) == 0u) {
            amc_w32(C + 0x198u, 0); z3(C + 0x1B0u); z3(C + 0x1C0u);   /* 08805544 */
            amc_seek(ip, amc_rf(amc_r32(ip) + 0xCu));
            if (amc_r8(C + 0x253u)) root_move(C);
        }
        const uint32_t R = amc_r32(C + 0x150u);
        if (amc_r8(R + 0x2Cu) && amc_r32(C + 0x1A4u) == 1u) z3(R + 0x10u);
        amc_w8(C + 0x1A2u, 1);
        return 1;
    }
    case AMC_CB_SUB_END: {
        const uint32_t C = data;
        if (amc_r32(C + 0x1A8u) == 0u) {
            amc_w32(C + 0x19Cu, 0);                                    /* 08805574 */
            amc_seek(ip, amc_rf(amc_r32(ip) + 0xCu));
        }
        amc_w8(C + 0x1A3u, 1);
        return 1;
    }
    case AMC_CB_NONE:
        return 1;
    case AMC_CB_PROP_END:    /* 0888ADF4: the prop's state 3 (ended), its clock to the end */
        amc_w32(data + 0x88u, 3u);
        amc_seek(ip_of(amc_r32(data + 0x8Cu)), amc_rf(amc_r32(ip) + 0xCu));
        return 1;
    }
    amc_stat.cb_unknown++;
    return 0;
}
