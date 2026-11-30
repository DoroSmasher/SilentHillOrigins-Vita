/* s4: native monster update.
 *
 * Every monster of the plain enemy class (CEnemyBehaviour: straightjackets,
 * carrion, nurses, two-backs and the other data-driven types; the character
 * vtable 08CFAFE0) is updated here once per frame instead of by the game's
 * character update 08826D94 and the enemy handlers behind it (life-state
 * handlers 0882A6F8..0882AB24, alive update 0882C4B4, turning 0882BE48).
 *
 * Design
 *   - mon_t, a host struct per live monster (table below), holds the state the
 *     monster brain owns: turn controller (mode, start/goal headings), wound
 *     zone flags of the previous frame and their hold counter, previous alert
 *     level. It is created on the monster's first frame (or when the native
 *     path first sees it) from the values the game's constructor left, and
 *     dropped when the monster is gone.
 *   - Per frame the brain imports what the game owns and other code writes
 *     (life-state request, health, stun flags and timers set by the damage and
 *     animation-event handlers, the AI director's desired heading/speed, tuning
 *     values from the monster's definition), runs its logic in C over host
 *     values, and publishes results (facing, life state, speed, animation
 *     graph inputs, messages).
 *   - All calls into other subsystems go through sho_monster_io.h (adapters
 *     in monster_io.inc): animation graph, character controller, render clump,
 *     effects, AI director, message bus.
 *
 * Life cycle (the game's: 0 new, 1 spawning, 2 alive, 3 dying, 4 gone). The
 * animation graph entering its DEAD state, the leash or a scripted kill request
 * the next state; the brain runs the exit/enter actions and the per-state
 * update. Death (3): stop being a target, drop awareness and group slot, then
 * at the switch to 4 the death effect at the body's position.
 *
 * c1: CCalibanBehaviour (Caliban, CarrionMother, CalibanBoss: character vtable
 * 08CFA418, constructor 0881FBB4 = the CEnemyBehaviour one + its own vtables)
 * runs here too (SHO_MON_CALIBAN, default 1; SHO_MONSTER_CALIBAN=0 at run time
 * sends it back to the game). Every slot this path reaches is the enemy's code
 * word for word (checked on the executable: life-state slots of 08826D94, the
 * virtual calls of the alive update and the controller) except two, which the
 * class extends here:
 *   - spawn update (0x304, 08820200): one placed dead also starts the corpse
 *     effect (definition slot 1), hides its body, takes its collision out of
 *     the world and switches its light off;
 *   - leaving "alive" (0x324, 088201C0): the death effect (definition slot 0)
 *     and the corpse fade armed (+0x2C64 = 1, +0x2C68 = 255).
 * The fade itself (-2 per frame, then hide body and light) stays in the class's
 * message handler 08820018 around this update; the effects are the effect
 * manager's (guest callbacks), reached through the boundary.
 *
 * Other characters on 08826D94 (cutscene characters, Flauros 08CFB680,
 * SadDaddy) run the game's update. SHO_MONSTER_NATIVE=0 in the environment
 * sends every monster there too (same-build A/B). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>

#define MON_VT_ENEMY_CHAR 0x08CFAFE0u   /* character part of CEnemyBehaviour */
#define MON_VT_ENEMY_MAIN 0x08CFACC8u
#define MON_VT_ENEMY_AUX  0x08CFAE80u
#ifndef SHO_MON_CALIBAN
#define SHO_MON_CALIBAN 1                 /* c1: CCalibanBehaviour on the native path */
#endif
#define MON_VT_CALIBAN_CHAR 0x08CFA418u
#define MON_VT_CALIBAN_MAIN 0x08CFA100u
#define MON_VT_CALIBAN_AUX  0x08CFA2B8u
enum { MON_CLASS_ENEMY = 0, MON_CLASS_CALIBAN = 1, MON_CLASSES = 2 };
#define MON_CAP 48

/* Guest entries of the replaced handlers, counted in their wrappers:
 * 0 alive update 0882C4B4, 1 turning 0882BE48, 2 spawn update 0882A748. */
uint64_t sho_mon_guest_calls[3];

typedef struct {
    uint32_t mon;          /* guest monster object (identity at the boundary) */
    uint64_t seen_us;
    int32_t  turn_mode;    /* 0 idle, 1/6 settle, 2/3 track left/right, 4/5 turn on the spot */
    sho_v3   turn_from, turn_to;
    int32_t  hold;         /* frames the front zones copy zone 0 after a block */
    int32_t  alert_prev;   /* previous alert level (0/1 calm, 2/3 hunting) */
    uint8_t  zones[16];    /* wound-zone flags of the previous frame */
    int32_t  cls;          /* c1: MON_CLASS_* */
    cc_t     cc;           /* s4c: character controller state (charctl_native.inc) */
} mon_t;

static mon_t mon_tab[MON_CAP];
static int mon_enabled = -1;
static int mon_class_on[MON_CLASSES] = { 1, -1 };   /* c1: per-class switch (-1 = read SHO_MONSTER_CALIBAN) */
static struct {
    uint64_t ticks, monsters_seen, fallback_class, fallback_full, deaths, despawn_leash, spawns, us;
    uint32_t fallback_vt[4]; uint64_t fallback_vt_n[4];
    uint64_t ticks_cls[MON_CLASSES];
    uint64_t fb_off, fb_class_off;      /* c1: fallbacks by reason (switched off; class switched off) */
    uint64_t cal_deaths, cal_dead_spawns;
} mon_st;

static inline uint32_t mon_r32(uint32_t a){ return psp_read32(a); }
static inline int32_t  mon_ri(uint32_t a){ return (int32_t)psp_read32(a); }
static inline float    mon_rf(uint32_t a){ return psp_read_f32(a); }
static inline uint8_t  mon_r8(uint32_t a){ return psp_read8(a); }
static inline void mon_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void mon_wf(uint32_t a, float v){ psp_write_f32(a, v); }
static inline void mon_w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline sho_v3 mon_rv(uint32_t a){ sho_v3 v = { mon_rf(a), mon_rf(a + 4u), mon_rf(a + 8u) }; return v; }
static inline void mon_wv(uint32_t a, sho_v3 v){ mon_wf(a, v.x); mon_wf(a + 4u, v.y); mon_wf(a + 8u, v.z); }
static inline float mon_v3_dot(sho_v3 a, sho_v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline sho_v3 mon_v3_sub(sho_v3 a, sho_v3 b){ sho_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }

/* Signed angle from heading a to b; the sign says which side of `right` b is. */
static float mon_angle(sho_v3 a, sho_v3 b, sho_v3 right){
    float d = mon_v3_dot(a, b);
    if (d > 1.0f) d = 1.0f; else if (d < -1.0f) d = -1.0f;
    const float ang = acosf(d);
    return mon_v3_dot(b, right) < 0.0f ? -ang : ang;
}
/* Heading h turned by `ang` about the vertical axis (result in the ground plane). */
static sho_v3 mon_turn(float ang, sho_v3 h){
    const float c = cosf(ang), s = sinf(ang);
    sho_v3 r = { h.x * c + h.z * s, 0.0f, h.z * c - h.x * s };
    return r;
}

/* ---- registry ---- */
static void mon_import(mon_t *m, uint32_t E){
    m->mon = E;
    m->turn_mode = mon_ri(E + 0x2AC4u);
    m->turn_from = mon_rv(E + 0x2AE0u);
    m->turn_to = mon_rv(E + 0x2AF0u);
    m->hold = mon_ri(E + 0x2C48u);
    m->alert_prev = mon_ri(E + 0x2768u);
    for (int i = 0; i < 16; i++) m->zones[i] = mon_r8(E + 0x2934u + (uint32_t)i);
    memset(&m->cc, 0, sizeof m->cc);   /* controller state of a new monster (nurse1: early-step record too) */
}
static mon_t *mon_get(uint32_t E, uint64_t now){
    static int last;
    if (mon_tab[last].mon == E) { mon_tab[last].seen_us = now; return &mon_tab[last]; }
    int free_i = -1;
    for (int i = 0; i < MON_CAP; i++) {
        if (mon_tab[i].mon == E) { last = i; mon_tab[i].seen_us = now; return &mon_tab[i]; }
        if (free_i < 0 && (!mon_tab[i].mon || now - mon_tab[i].seen_us > 1000000u)) free_i = i;
    }
    if (free_i < 0) return 0;
    mon_import(&mon_tab[free_i], E);
    mon_tab[free_i].seen_us = now;
    mon_st.monsters_seen++;
    last = free_i;
    return &mon_tab[free_i];
}

/* ---- life cycle ---- */
/* The next life state after the current one (the game's request rule). */
static void mon_request_next(uint32_t C){
    const uint32_t s = mon_r32(C + 0xEA4u);
    if (s >= 5u || s == 4u) return;
    mon_w32(C + 0xEA8u, s == 0u ? 1u : s + 1u);
}
static void mon_kill(uint32_t E, int keep_reward){
    mon_wf(E + 0xB9Cu, 0.0f);
    mon_w8(E + 0x2BA8u, 1);
    if (!keep_reward) mon_w32(E + 0xE44u, 0);
    mon_request_next(E + 0x30u);
}

static void mon_exit(const mon_t *m, uint32_t E, uint32_t state){
    const uint32_t C = E + 0x30u;
    if (state == 1u) {                       /* spawned */
        if (mon_r32(C + 0xEA8u) != 2u) sho_char_release(C, 1);
        sho_anim_set_playing(C, 1);
    } else if (state == 2u) {                /* stops living */
        sho_char_combat(C, 0);
        sho_anim_stop(C);
        sho_char_release(C, mon_r32(C + 0x40u) != 1u);
        if (m->cls == MON_CLASS_CALIBAN) {   /* c1 (088201C0): death effect, corpse fade armed */
            sho_fx_class_death(E, 0);
            mon_w8(E + 0x2C64u, 1);
            mon_w32(E + 0x2C68u, 255u);
            mon_st.cal_deaths++;
        }
    } else if (state == 3u) {                /* dying -> gone: last word and the death effect */
        if (mon_r32(C + 0x40u) == 1u) sho_char_drop_prop(C);
        if ((int16_t)psp_read16(C + 0xB8Eu) > 0) sho_msg_post(mon_r32(C + 0xB88u), C);
        sho_fx_death(sho_char_pos(C), sho_char_fwd(C));
        mon_st.deaths++;
    }
}
static void mon_enter(mon_t *m, uint32_t E, uint32_t state){
    const uint32_t C = E + 0x30u;
    if (state == 1u) {
        if (mon_rf(E + 0xB9Cu) <= 0.0f) { mon_w32(E + 0xE44u, 0); mon_w32(E + 0xE40u, 0); }
        sho_anim_event(C, mon_r32(C + 0xE10u), sho_char_pos(C));
        sho_anim_stop(C);
        mon_st.spawns++;
    } else if (state == 2u) {
        sho_char_combat(C, 1);
        sho_anim_param_bool(C, E + 0x28B4u, 0);
        sho_anim_param_bool(C, E + 0x28BCu, 0);
    } else if (state == 3u) {
        sho_anim_event(C, mon_r32(C + 0xE14u), sho_char_pos(C));
        sho_ai_unregister(E);
        sho_ai_awareness_reset(E);
        const uint32_t group = mon_r32(E + 0x2774u);
        if (group) { int32_t n = mon_ri(group + 0x54u) - 1; mon_w32(group + 0x54u, (uint32_t)(n < 0 ? 0 : n)); }
        mon_w32(E + 0x2774u, 0);
    }
    (void)m;
}

/* Spawning frame: show the body, settle monsters placed dead, otherwise join
 * the AI director, bind the attach bone and step off the player. */
static void mon_update_spawn(const mon_t *m, uint32_t E){
    const uint32_t C = E + 0x30u;
    sho_char_body_enable(C);
    if (!mon_r8(E + 0x2C3Cu)) sho_char_visible(C, mon_r32(E + 0xECu), 1);
    if (mon_rf(E + 0xB9Cu) == 0.0f) {
        mon_w32(C + 0xEA8u, 3);
        sho_anim_settle_dead(C, 0x089DC3CCu);   /* "DEAD" */
        if (m->cls == MON_CLASS_CALIBAN) {       /* c1 (08820200): placed dead = a corpse */
            sho_fx_class_death(E, 1);
            sho_char_visible(C, mon_r32(E + 0xECu), 0);
            sho_char_body_active(C, 0);
            mon_w8(C + 0xC43u, 0);
            sho_char_light(C, 0);
            mon_st.cal_dead_spawns++;
        }
        return;
    }
    sho_ai_register(E);
    if (!mon_r32(E + 0x2BE4u) && mon_ri(E + 0x2BE8u) >= 0)
        mon_w32(E + 0x2BE4u, sho_anim_bone_matrix(C, mon_ri(E + 0x2BE8u)));
    const uint32_t player = sho_player();
    if (player) {
        const sho_v3 d = mon_v3_sub(sho_char_pos(C), sho_char_pos(player));
        if (sqrtf(mon_v3_dot(d, d)) < sho_char_radius(C) + sho_char_radius(player)) sho_char_place(C, E + 0x2B50u);
    }
    mon_request_next(C);
}

/* Turning: heading the body should face this frame (published at E+2AD0). */
static void mon_turning(mon_t *m, uint32_t E, float dt){
    const uint32_t C = E + 0x30u, blk = mon_r32(E + 0x2988u);
    const sho_v3 fwd = sho_char_fwd(C), right = sho_char_right(C);
    sho_v3 goal = { mon_rf(blk + 0x38u), 0.0f, mon_rf(blk + 0x3Cu) };
    {   float l = sqrtf(mon_v3_dot(goal, goal)); if (l > 0.0f) l = 1.0f / l;
        goal.x *= l; goal.y *= l; goal.z *= l; }
    const float rate = mon_rf(E + 0x26ACu);
    const int allowed = mon_r8(E + 0x2AC1u) != 0;   /* set by the animation graph ("Turn" states) */
    sho_v3 face = fwd;
    float ang = mon_rf(E + 0x2AC8u);
    if (mon_ri(E + 0x27B4u) == 3) {                  /* scripted look-at */
        const int locked = mon_r8(E + 0x2760u) && mon_ri(E + 0x27B0u) == 2;
        if (!locked) {
            m->turn_mode = 1;
            const sho_v3 want = mon_rv(E + 0x27A0u);
            ang = mon_angle(fwd, want, right);
            if (fabsf(ang) < 0.08726646f) { face = want; ang = 0.0f; }
            else { float st = fminf(fabsf(ang), rate * dt); face = mon_turn(ang < 0.0f ? -st : st, fwd); }
        }
    } else switch (m->turn_mode) {
    case 0:
        if (mon_rf(blk + 0x74u) == 0.0f) {          /* standing: turn toward the goal */
            ang = mon_angle(fwd, goal, right);
            const float a = fabsf(ang);
            if (a > 0.2617994f) {
                if (a < 1.5707964f) m->turn_mode = ang > 0.0f ? 2 : 3;
                else { m->turn_from = fwd; m->turn_to = goal; m->turn_mode = ang > 0.0f ? 4 : 5; }
            }
        }
        break;
    case 1: case 6:
        if (!allowed) {
            m->turn_mode = 0; ang = 0.0f;
            m->turn_from = (sho_v3){ 0, 0, 0 }; m->turn_to = (sho_v3){ 0, 0, 0 };
        }
        break;
    case 2: case 3:
        if (allowed) {
            ang = mon_angle(fwd, goal, right);
            const float a = fabsf(ang);
            if (a < 0.08726646f) { face = goal; m->turn_mode = 6; }
            else if (a > 1.5707964f) m->turn_mode = 6;
            else {
                float st = fminf(a, rate * dt); if (ang < 0.0f) st = -st;
                face = mon_turn(st, fwd);
                m->turn_mode = st > 0.0f ? 2 : 3;
            }
        }
        break;
    case 4: case 5:
        if (allowed) {                                /* follows the turn clip's progress */
            const float t = mon_rf(E + 0xB04u) / mon_rf(E + 0xB0Cu);
            face = mon_turn(ang * t, m->turn_from);
            if (t >= 1.0f) { m->turn_mode = 6; face = m->turn_to; }
        }
        break;
    }
    mon_wf(E + 0x2AC8u, ang);
    mon_wv(E + 0x2AD0u, face);
    mon_w8(E + 0x2AC2u, (uint8_t)allowed);
    sho_anim_param_float(C, E + 0x28A4u, m->turn_mode == 4 ? -1.0f : m->turn_mode == 5 ? 1.0f : 0.0f);
    sho_anim_param_float(C, E + 0x28ACu, m->turn_mode == 2 ? -1.0f : m->turn_mode == 3 ? 1.0f : 0.0f);
}

/* Alive frame. */
static void mon_update_alive(mon_t *m, uint32_t E, float dt){
    const uint32_t C = E + 0x30u;
    sho_char_body_glow(C, mon_r8(C + 0xC0Bu));
    mon_turning(m, E, dt);
    cc_step(&m->cc, C, dt);   /* s4c: native character controller (charctl_native.inc) */

    const uint32_t player = sho_player();
    const float leash = mon_rf(E + 0x2980u);
    if (leash > 0.0f && player) {                     /* wandered off the player: despawn */
        const sho_v3 d = mon_v3_sub(sho_char_pos(player), sho_char_pos(C));
        if (mon_v3_dot(d, d) > leash * leash) { mon_kill(E, 0); mon_st.despawn_leash++; }
    }
    if (mon_r8(E + 0x2B38u)) { sho_anim_set_playing(C, 1); mon_w8(E + 0x2B38u, 0); }

    const sho_v3 pos = sho_char_pos(C);
    {   const sho_v3 d = mon_v3_sub(pos, mon_rv(E + 0x2960u));
        mon_wf(E + 0x2970u, sqrtf(mon_v3_dot(d, d)));
        mon_wv(E + 0x2960u, pos); }

    /* Wound zones the animation graph reports (>0.5) while alive. */
    uint8_t z[16] = { 0 };
    if (mon_rf(E + 0xB9Cu) > 0.0f) {
        const uint32_t blk = mon_r32(E + 0x2988u);
        for (int i = 0; i < 16; i++) z[i] = mon_rf(blk + 0x4Cu + 4u * (uint32_t)i) > 0.5f;
    }
    if (mon_r8(E + 0xC36u)) m->hold = 3;
    if (m->hold > 0) { m->hold--; z[3] = z[0]; z[2] = z[0]; }

    /* Stun recovery: timer runs out (and the player is not mid-finisher), or the graph forces a stand-up. */
    if (mon_r8(E + 0x2AA0u)) {
        float t = mon_rf(E + 0x2ABCu) - dt;
        if (t < 0.0f) t = 0.0f;
        mon_wf(E + 0x2ABCu, t);
        const int busy = player ? sho_player_busy(player) : 0;
        if (mon_r8(E + 0x2AC0u) || (t == 0.0f && !busy)) {
            if (mon_rf(E + 0xB9Cu) > 0.0f) {
                mon_w8(E + 0x2AA0u, 0);
                mon_wf(E + 0xB9Cu, mon_rf(E + 0xB98u) * mon_rf(E + 0x2AA8u));
                sho_msg_post(mon_r32(E + 0x2C14u), 0);
            }
            mon_w8(E + 0x2AC0u, 0);
        }
    }

    /* Animation graph inputs: stun, flinch, zone hits and zone "newly hit" edges. */
    sho_anim_param_bool(C, E + 0x28B4u, mon_r8(E + 0x2AA0u));
    sho_anim_param_bool(C, E + 0x28BCu, mon_r8(E + 0x2AA1u));
    mon_w8(E + 0x294Du, mon_r8(C + 0x1A2u));
    static const uint16_t hit[9] = { 0x280C, 0x2814, 0x281C, 0x2824, 0x282C, 0x2834, 0x283C, 0x2844, 0x284C };
    static const uint8_t hit_zone[9] = { 3, 2, 0, 1, 10, 12, 13, 11, 4 };
    for (int i = 0; i < 9; i++) sho_anim_param_bool(C, E + hit[i], z[hit_zone[i]]);
    static const uint16_t edge[8] = { 0x2854, 0x285C, 0x2864, 0x286C, 0x2874, 0x287C, 0x2884, 0x288C };
    static const uint8_t edge_zone[8] = { 10, 3, 2, 0, 1, 12, 13, 11 };
    for (int i = 0; i < 8; i++) {
        const int k = edge_zone[i];
        sho_anim_param_bool(C, E + edge[i], !z[k] && m->zones[k] == 1);
    }
    sho_anim_param_bool(C, E + 0x2894u, 0);
    sho_anim_param_bool(C, E + 0x289Cu, 0);   /* plain enemies have no "carried" state */
    for (int i = 0; i < 16; i++) m->zones[i] = z[i];

    sho_anim_frame_dirty(C);
    {   const uint32_t bone = mon_r32(E + 0x2BE4u);
        if (bone) {                                   /* attach point in the body frame */
            const float sx = mon_rf(bone + 0x30u), sy = mon_rf(bone + 0x34u), sz = mon_rf(bone + 0x38u);
            const sho_v3 r = sho_char_right(C), f = sho_char_fwd(C);
            const sho_v3 u = mon_rv(mon_r32(C + 0x38u) + 0x20u);
            mon_wf(E + 0x10u, r.x * sx + u.x * sy + f.x * sz);
            mon_wf(E + 0x14u, r.y * sx + u.y * sy + f.y * sz);
            mon_wf(E + 0x18u, r.z * sx + u.z * sy + f.z * sz);
        } }

    /* Calm -> hunting: the alert cry and the call to the others nearby. */
    const int32_t alert = mon_ri(E + 0x2764u);
    const int was_calm = m->alert_prev == 0 || m->alert_prev == 1;
    const int hunting = alert == 2 || alert == 3;
    m->alert_prev = alert;
    if (was_calm && hunting) {
        sho_anim_event(C, mon_r32(E + 0x2C28u), pos);
        sho_msg_alert(pos, mon_rf(E + 0x26D4u + 4u * (uint32_t)sho_ai_awareness_level()));
    }
}

static void mon_tick(mon_t *m, uint32_t E, float dt){
    const uint32_t C = E + 0x30u;
    if (mon_r32(C + 0xEA4u) == 0u) { mon_import(m, E); mon_request_next(C); }
    const uint32_t cur = mon_r32(C + 0xEA4u);
    if (mon_r32(C + 0xEA8u) != cur) {
        mon_exit(m, E, cur);
        const uint32_t next = mon_r32(C + 0xEA8u);
        mon_w32(C + 0xEA4u, next);
        mon_enter(m, E, next);
    }
    switch (mon_r32(C + 0xEA4u)) {
    case 1u: mon_update_spawn(m, E); break;
    case 2u: mon_update_alive(m, E, dt); break;
    case 3u: mon_request_next(C); break;
    case 4u: m->seen_us = 0; break;               /* gone: free the host slot */
    default: break;
    }
    sho_char_post_step(C, dt);
}

static void mon_perf(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    next = now + 10000000u;
    int live = 0;
    for (int i = 0; i < MON_CAP; i++) if (mon_tab[i].mon && now - mon_tab[i].seen_us < 1000000u) live++;
    fprintf(stderr, "PERF MONSTER on=%d ticks=%llu live=%d seen=%llu spawns=%llu deaths=%llu leash=%llu io=%llu us=%llu "
            "guest_alive=%llu guest_turn=%llu guest_spawn=%llu fb_class=%llu fb_full=%llu fb_vt=%08X:%llu,%08X:%llu,%08X:%llu,%08X:%llu "
            "cls_ticks=%llu,%llu fb_off=%llu fb_cls_off=%llu cal_on=%d cal_deaths=%llu cal_dead_spawns=%llu\n",
            mon_enabled, (unsigned long long)mon_st.ticks, live, (unsigned long long)mon_st.monsters_seen,
            (unsigned long long)mon_st.spawns, (unsigned long long)mon_st.deaths, (unsigned long long)mon_st.despawn_leash,
            (unsigned long long)sho_mon_io_calls, (unsigned long long)mon_st.us,
            (unsigned long long)sho_mon_guest_calls[0], (unsigned long long)sho_mon_guest_calls[1], (unsigned long long)sho_mon_guest_calls[2],
            (unsigned long long)mon_st.fallback_class, (unsigned long long)mon_st.fallback_full,
            (unsigned)mon_st.fallback_vt[0], (unsigned long long)mon_st.fallback_vt_n[0], (unsigned)mon_st.fallback_vt[1], (unsigned long long)mon_st.fallback_vt_n[1],
            (unsigned)mon_st.fallback_vt[2], (unsigned long long)mon_st.fallback_vt_n[2], (unsigned)mon_st.fallback_vt[3], (unsigned long long)mon_st.fallback_vt_n[3],
            (unsigned long long)mon_st.ticks_cls[0], (unsigned long long)mon_st.ticks_cls[1],
            (unsigned long long)mon_st.fb_off, (unsigned long long)mon_st.fb_class_off, mon_class_on[MON_CLASS_CALIBAN],
            (unsigned long long)mon_st.cal_deaths, (unsigned long long)mon_st.cal_dead_spawns);
}

/* c1: the monster class of E (its three vtables), -1 for any other character. */
static int mon_class(uint32_t E, uint32_t vt_char){
    const uint32_t vm = mon_r32(E + 0x2Cu), va = mon_r32(E + 0x74u);
    if (vt_char == MON_VT_ENEMY_CHAR && vm == MON_VT_ENEMY_MAIN && va == MON_VT_ENEMY_AUX) return MON_CLASS_ENEMY;
#if SHO_MON_CALIBAN
    if (vt_char == MON_VT_CALIBAN_CHAR && vm == MON_VT_CALIBAN_MAIN && va == MON_VT_CALIBAN_AUX) return MON_CLASS_CALIBAN;
#endif
    return -1;
}
static int mon_class_enabled(int cls){
    if (mon_class_on[cls] < 0) {
        const char *e = getenv("SHO_MONSTER_CALIBAN");
        mon_class_on[cls] = !(e && e[0] == '0');
    }
    return mon_class_on[cls];
}

/* Entry from the wrapper of 08826D94: a0 = character, f12 = dt. Returns 1
 * when the monster was updated here, 0 to run the game's update. */
static int sho_mon_tick(void){
    if (mon_enabled < 0) { const char *e = getenv("SHO_MONSTER_NATIVE"); mon_enabled = !(e && e[0] == '0'); }
    /* nurse1: the controller setting is read here, at the first character update
     * (player, before any monster), not inside a monster's first step (cc_on). */
    {   static int cc_read; if (!cc_read) { cc_read = 1; cc_on(); } }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    mon_perf(t0);
    const uint32_t C = r_a0, E = C - 0x30u;
    const uint32_t vt = mon_r32(C + 0x3Cu);
    const int cls = mon_enabled ? mon_class(E, vt) : -1;
    if (cls < 0 || !mon_class_enabled(cls)) {
        if (!mon_enabled) mon_st.fb_off++;
        else if (cls >= 0) mon_st.fb_class_off++;
        mon_st.fallback_class++;
        for (int i = 0; i < 4; i++) {
            if (mon_st.fallback_vt[i] == vt || !mon_st.fallback_vt[i]) { mon_st.fallback_vt[i] = vt; mon_st.fallback_vt_n[i]++; break; }
        }
        return 0;
    }
    {   /* vrw153d (diagnostic): FIGHT TEST (debug.c) 3 / 5 = monsters frozen: the update is skipped (the game's too) */
        extern volatile int sho_debug_fight_mode __attribute__((weak));
        if (&sho_debug_fight_mode && (sho_debug_fight_mode == 3 || sho_debug_fight_mode == 5)) return 1;
        extern volatile int sho_bench_freeze __attribute__((weak));   /* vrw162: the effects bench, freeze on */
        if (&sho_bench_freeze && sho_bench_freeze) return 1;
        extern volatile uint32_t sho_bench_frozen[4] __attribute__((weak));   /* P0e: the bench's stage, enemies it did not place */
        if (&sho_bench_frozen) for (int q = 0; q < 4; q++) if (sho_bench_frozen[q] == E) return 1;
    }
    mon_t *m = mon_get(E, t0);
    if (!m) { mon_st.fallback_full++; return 0; }
    m->cls = cls;
    mon_st.ticks_cls[cls]++;
    const float dt = psp_cpu.f[12];
    const uint32_t sp0 = r_sp, ra0 = r_ra;
    mon_tick(m, E, dt);
    r_sp = sp0; r_ra = ra0;
    mon_st.ticks++;
    mon_st.us += sceKernelGetProcessTimeWide() - t0;
    return 1;
}
