/* player_mc2 core: game services the player's tick uses, as plain C over the game's memory
 * (pmc2_mem.h). No guest calls here except through the named pmc2_b_* boundaries.
 * Semantic ports from the REA pseudocode (addresses in the comments), checked against the
 * executable where the pseudocode loses an argument. */
#include <math.h>
#include "player_mc2.h"
#include "pmc2_mem.h"
#include "pmc2_int.h"
#include "../msgbus/msgbus.h"

pmc2_stats_t pmc2_stats;

/* ---------------------------------------------------------------- strings, names */
/* 088FDE68: case-insensitive compare of at most n bytes, the game's ctype table (bit 0 = upper) */
static inline int ct_low(int c){ return (p2_r8(G_CTYPE + (uint32_t)(int32_t)(int8_t)c) & 1u) ? c + 0x20 : c; }
int pmc2_strnicmp_gh(uint32_t g, const char *h, int n){
    if (n == 0) return 0;
    uint32_t a = g;
    while (n != 0) {
        const int c1 = (int)(int8_t)p2_r8(a), c2 = (int)(int8_t)*h;
        if (ct_low(c1) != ct_low(c2) || n - 1 == 0 || c1 == 0 || c2 == 0) break;
        a++; h++; n--;
    }
    const int u1 = p2_r8(a), u2 = (uint8_t)*h;
    return (int)((uint32_t)ct_low(u1) - (uint32_t)ct_low(u2));
}
static int strnicmp_gg(uint32_t a, uint32_t b, int n){
    char tmp[0x40]; int i = 0;
    for (; i < n && i < (int)sizeof tmp - 1; i++) { tmp[i] = (char)p2_r8(b + (uint32_t)i); if (!tmp[i]) break; }
    tmp[i < (int)sizeof tmp ? i : (int)sizeof tmp - 1] = 0;
    return pmc2_strnicmp_gh(a, tmp, n);
}
/* 0889BD24: name hash (upper-cased bytes, at most n) */
uint32_t pmc2_hash_h(const char *s, int n){
    uint32_t h = 0;
    for (; *s && n != 0; n--, s++) h = (h * 7u) ^ (uint32_t)(int32_t)(int8_t)((uint8_t)*s & 0xDFu) ^ (h >> 29);
    return h;
}
static uint32_t hash_g(uint32_t a, int n){
    uint32_t h = 0;
    for (uint8_t c = p2_r8(a); c && n != 0; n--) { h = (h * 7u) ^ (uint32_t)(int32_t)(int8_t)(c & 0xDFu) ^ (h >> 29); c = p2_r8(++a); }
    return h;
}
/* 0889BDC4: equal ignoring case (bit 0x20) */
static int name_eq_gh(uint32_t g, const char *h){
    for (;;) {
        const uint8_t a = p2_r8(g), b = (uint8_t)*h;
        if (!a && !b) return 1;
        if ((a & 0xDFu) != (b & 0xDFu)) return 0;
        g++; h++;
    }
}
static int name_eq_gg(uint32_t g, uint32_t q){
    for (;;) {
        const uint8_t a = p2_r8(g), b = p2_r8(q);
        if (!a && !b) return 1;
        if ((a & 0xDFu) != (b & 0xDFu)) return 0;
        g++; q++;
    }
}

/* 08805708: index of a clip by name in a character's clip table (C+0xCC, 0x60 each, count C+0xD8), -1 none */
int32_t pmc2_clip_index(uint32_t C, const char *name){
    const uint32_t h = pmc2_hash_h(name, 0x20), tab = p2_r32(C + 0xCCu), n = p2_r32(C + 0xD8u);
    for (uint32_t i = 0; i < n; i++)
        if (p2_r32(tab + i * 0x60u + 0x20u) == h && pmc2_strnicmp_gh(tab + i * 0x60u, name, 0x20) == 0) return (int32_t)i;
    return -1;
}
/* 08805878: the clip's animation, 0 for -1 */
uint32_t pmc2_clip_anim(uint32_t C, int32_t i){ return i == -1 ? 0u : p2_r32(p2_r32(C + 0xCCu) + (uint32_t)i * 0x60u + 0x24u); }

/* ---------------------------------------------------------------- animation graph parameters */
/* 088A5314: the record whose name matches (64 records of 0x20: +0 type, +4 value, +8 name[0x14], +0x1C hash) */
static uint32_t graph_find(uint32_t g, uint32_t name){
    for (uint32_t i = 0; i < 0x40u; i++) if (strnicmp_gg(g + 8u + i * 0x20u, name, 0x14) == 0) return g + i * 0x20u;
    return 0;
}
/* 088A53A4: a new record of `type` in the first free one */
static uint32_t graph_new(uint32_t g, uint32_t name, uint32_t type){
    for (uint32_t i = 0; i < 0x40u; i++) {
        const uint32_t r = g + i * 0x20u;
        if (p2_r32(r)) continue;
        /* 088FDFB8 strncpy(r+8, name, 0x14): copy through the terminator, then zero to 0x14 */
        uint32_t k = 0; uint8_t c = 1;
        for (; k < 0x14u && c; k++) { c = p2_r8(name + k); p2_w8(r + 8u + k, c); }
        for (; k < 0x14u; k++) p2_w8(r + 8u + k, 0);
        p2_w32(r, type);
        p2_w32(r + 0x1Cu, hash_g(r + 8u, 0x14));
        pmc2_stats.graph_new++;
        return r;
    }
    return 0;
}
static uint32_t graph_slot(uint32_t g, uint32_t slot, uint32_t type){
    uint32_t r = p2_r32(slot + 4u);
    if (!r) {
        r = graph_find(g, p2_r32(slot));
        if (!r) r = graph_new(g, p2_r32(slot), type);
        p2_w32(slot + 4u, r);
    }
    return r;
}
void pmc2_graph_bool(uint32_t g, uint32_t slot, int v){ p2_w32(graph_slot(g, slot, 1u) + 4u, (uint32_t)v & 0xFFu); }
void pmc2_graph_int(uint32_t g, uint32_t slot, uint32_t v){ p2_w32(graph_slot(g, slot, 2u) + 4u, v); }
void pmc2_graph_float(uint32_t g, uint32_t slot, float v){ p2_wf(graph_slot(g, slot, 3u) + 4u, v); }
/* 088A55B4: the cached record's value != 0 */
int pmc2_graph_get(uint32_t slot){ return p2_r32(p2_r32(slot + 4u) + 4u) != 0; }
/* 088A4F9C: the current state's name; 088A50FC / 088A5178: a state's three tuning words */
static uint32_t graph_state_rec(uint32_t g, uint32_t state){ return p2_r32(p2_r32(g + 0x804u) + 8u) + state * 0x98u; }
uint32_t pmc2_graph_state_name(uint32_t g){ return graph_state_rec(g, p2_r32(g + 0x80Cu)) + 4u; }
void pmc2_graph_state_tuning(uint32_t g, uint32_t state, float out[3]){
    const uint32_t r = graph_state_rec(g, state);
    out[2] = p2_rf(r + 0x5Cu); out[0] = p2_rf(r + 0x60u); out[1] = p2_rf(r + 0x64u);
}
/* 088A5220: the current state's timed window containing `t` (records of 12: start, end, value); sets g+0x830 */
static uint32_t graph_window(float t, uint32_t g){
    const uint32_t r = graph_state_rec(g, p2_r32(g + 0x80Cu));
    const int32_t n = (int32_t)p2_r32(r + 0x74u);
    const uint32_t w = p2_r32(r + 0x8Cu);
    for (int32_t i = 0; i < n; i++) {
        const uint32_t e = w + (uint32_t)i * 12u;
        if (p2_rf(e) <= t + p2_rf(g + 0x814u) && t < p2_rf(e + 4u)) { p2_w32(g + 0x830u, (uint32_t)i); return e; }
    }
    return 0;
}

/* ---------------------------------------------------------------- frames, characters */
/* 08805E34 / 08805E5C: the main / upper layer clip time */
float pmc2_layer_time(uint32_t C){ return p2_rf(p2_r32(C + 0x168u) + 4u); }
float pmc2_upper_time(uint32_t C){
    if (!p2_r32(C + 0xE4u) || !p2_r8(C + 0x255u)) return 0.0f;
    return p2_rf(p2_r32(C + 0x16Cu) + 4u);
}
/* 0882257C: in an action window of the current clip (C+0xAF4 bit 0x40) */
static int in_window(uint32_t C){
    if (!(p2_r32(C + 0xAF4u) & 0x40u)) return 0;
    const float t = p2_r8(C + 0x255u) ? pmc2_upper_time(C) : pmc2_layer_time(C);
    return graph_window(t, C + 0x2B8u) != 0;
}
/* 088224A8 / 088A52C8: the window's value (graph +0x83C bit 0x40) times C+0xEAC */
static float window_value(uint32_t C){
    const float t = p2_r8(C + 0x255u) ? pmc2_upper_time(C) : pmc2_layer_time(C);
    const uint32_t g = C + 0x2B8u;
    float v = 0.0f;
    if (p2_r32(g + 0x83Cu) & 0x40u) { const uint32_t w = graph_window(t, g); if (w) v = p2_rf(w + 8u); }
    return v * p2_rf(C + 0xEACu);
}
/* player class vtable slots (08CFBA00), read from the executable */
int pmc2_vt_busy(uint32_t C){ return in_window(C) || p2_r8(C + 0x1A44u); }       /* +0x22C 08830050 */
float pmc2_vt_recover_rate(uint32_t C){                                         /* +0x1E4 0882F850 */
    const uint32_t item = p2_r32(p2_r32(G_INV) + 0x54u);
    return window_value(C) * (item ? p2_rf(item + 0x5Cu) : 1.0f);
}
/* 08822BC8 / 08822C1C (vtable +0x27C / +0x284 of every character class, checked on all 7) */
void pmc2_char_grab_side(uint32_t chr, int held){
    pmc2_graph_bool(chr + 0x2B8u, chr + 0xD34u, held);
    pmc2_graph_bool(chr + 0x2B8u, chr + 0xD3Cu, !held);
    p2_w32(chr + 0xB60u, 0); p2_w8(chr + 0xC0Cu, 0);
}
/* 08823100: ask for the next life state */
void pmc2_life_next(uint32_t C){
    const uint32_t s = p2_r32(C + 0xEA4u);
    if (s >= 5u) return;
    p2_w32(C + 0xEA8u, s == 1u ? 2u : s == 2u ? 3u : s == 3u ? 4u : s == 4u ? p2_r32(C + 0xEA8u) : 1u);
}
/* camera director *089EE3A8: the active camera object (08813224, 08836B1C) */
uint32_t pmc2_camera(void){
    const uint32_t d = p2_r32(G_CAMDIR);
    const uint32_t list = p2_r32(d + 0x198u);
    uint32_t cam = list ? p2_r32(list) : 0u;
    if (!cam) cam = p2_r32(d + p2_r32(d + 8u) * 4u + 0xD8u);
    return cam;
}

/* ---------------------------------------------------------------- statistics, rumble, noise */
float pmc2_stat(uint32_t i){ return p2_rf(G_STATS + 4u * i); }              /* 08884B64 */
void pmc2_stat_set(uint32_t i, float v){ p2_wf(G_STATS + 4u * i, v); }      /* 088850CC */
/* 088E7FE8 + 088EA06C: the screen-noise colour (alpha boosted by 0x50 when *089F54F4) */
void pmc2_noise_colour(uint32_t c){
    const uint32_t o = p2_r32(G_NOISE_OBJ);
    if (!o) return;
    if (p2_r8(G_NOISE_BOOST)) { uint32_t a = (c >> 24) + 0x50u; if (a > 0xFFu) a = 0xFFu; c = (c & 0x00FFFFFFu) | a << 24; }
    const uint32_t a = c >> 24;
    p2_w32(o + 0x14u, a | a << 8 | a << 16 | a << 24);
    p2_w32(o + 0x10u, c & 0x00FFFFFFu);
}

/* ---------------------------------------------------------------- sounds (game side) */
/* the sound object of a character is C+0x2B0; a sound slot is {definition, ..., +0xC fade seconds} */
void pmc2_snd_play(uint32_t emitter, uint32_t sound, uint32_t pos){ pmc2_stats.sounds++; pmc2_b_snd_play(sound, emitter, pos); }          /* 088103BC */
void pmc2_snd_follow(uint32_t emitter, uint32_t sound, uint32_t pos){ pmc2_stats.sounds++; pmc2_b_snd_follow(sound, emitter, pos); }      /* 08810408 */
void pmc2_snd_stop(uint32_t emitter, uint32_t sound){ pmc2_stats.sounds++; pmc2_b_snd_stop(sound, emitter); }                             /* 088103E4 */
void pmc2_snd_volume(uint32_t emitter, uint32_t sound, float v){ pmc2_stats.sounds++; pmc2_b_snd_volume(sound, emitter, v); }              /* 08810454 */
/* 08833394: one radio channel toward `target` at 1/fade per second */
void pmc2_radio_channel(uint32_t C, uint32_t chan, float target, float dt){
    const uint32_t em = C + 0x2B0u, snd = p2_r32(chan), pos = p2_r32(C + 0x38u) + 0x40u;
    const uint32_t voice = pmc2_b_snd_voice(snd, em);                        /* 08810478 */
    if (!voice) {
        if (0.0f < target) { pmc2_snd_play(em, snd, pos); pmc2_snd_volume(em, snd, 0.0f); }
        return;
    }
    pmc2_snd_follow(em, snd, pos);
    const float now = p2_rf(voice + 0x20u);                                  /* 088104D8 */
    const float step = dt / p2_float(p2_r32(chan + 0xCu));
    if (target < now) {
        const float v = now - step;
        pmc2_snd_volume(em, snd, target <= v ? v : target);
    } else if (now < target) {
        const float v = now + step;
        pmc2_snd_volume(em, snd, v <= target ? v : target);
    } else if (now == 0.0f) {
        pmc2_snd_stop(em, snd);
    }
}

/* ---------------------------------------------------------------- inventory */
/* 088969C4: the item being switched to (0 when none or the "no weapon" kind 0x11) */
uint32_t pmc2_inv_pending(uint32_t inv){
    if (!p2_r8(inv + 0xC4u)) return 0;
    const uint32_t it = p2_r32(inv + 0xC0u);
    return (it && p2_r32(it + 0x54u) == 0x11u) ? 0u : it;
}
/* 08895B90 (+08895780, 088956F4, 08894074 find-only): does "<item name>Ammo" exist with a count > 0.
 * The game builds the name in a fresh heap block every frame; here it is a host buffer. */
int pmc2_inv_has_ammo(uint32_t inv, uint32_t item){
    char name[0x48];
    unsigned n = 0;
    for (uint8_t c = p2_r8(item); c && n < sizeof name - 5u; c = p2_r8(item + n)) name[n++] = (char)c;
    if (!n) return 0;
    name[n] = 'A'; name[n + 1] = 'm'; name[n + 2] = 'm'; name[n + 3] = 'o'; name[n + 4] = 0;
    pmc2_stats.ammo_lookups++;
    const uint32_t h = pmc2_hash_h(name, -1);
    for (uint32_t node = p2_r32(inv + 0x24u + 4u); node; node = p2_r32(node + 4u)) {
        const uint32_t it = p2_r32(node);
        if (p2_r32(it + 0x24u) == h && name_eq_gh(it, name)) return 0 < (int32_t)p2_r32(it + 0x58u);
    }
    return 0;
}
int pmc2_state_is(uint32_t C, const char *name){ return name_eq_gh(pmc2_graph_state_name(C + 0x2B8u), name); }
int pmc2_names_equal(uint32_t a, uint32_t b){ return name_eq_gg(a, b); }

/* ---------------------------------------------------------------- RenderWare bits */
/* 0897C2F0(atomic, 0): detach an object from its frame's object list */
void pmc2_object_detach(uint32_t obj){
    if (p2_r32(obj + 4u)) {
        const uint32_t next = p2_r32(obj + 8u);
        p2_w32(p2_r32(obj + 0xCu), next);
        p2_w32(next + 4u, p2_r32(obj + 0xCu));
    }
    p2_w32(obj + 4u, 0);
}
/* 0895AFEC(clump, 08850BD8, on): every atomic's render flag (088DEAD4: byte +2 bit 4) */
void pmc2_clump_visible(uint32_t clump, int on){
    const uint32_t head = clump + 8u;
    for (uint32_t link = p2_r32(head); link != head; link = p2_r32(link)) {
        const uint32_t atomic = link - 0x40u;
        const uint8_t f = p2_r8(atomic + 2u);
        p2_w8(atomic + 2u, on ? (uint8_t)(f | 4u) : (uint8_t)(f & 0xFBu));
    }
}
/* 08850834: the weapon part's model shown / hidden */
void pmc2_weapon_visible(uint32_t W, int on){ const uint32_t clump = p2_r32(W + 8u); if (clump) pmc2_clump_visible(clump, on != 0); }
/* 08945A20: copy one interpolator's keyframe block into another */
void pmc2_interp_copy(uint32_t dst, uint32_t src){
    const uint32_t n = p2_r32(dst + 0x24u) * p2_r32(dst + 0x2Cu);
    uint32_t i = 0;
    for (; i + 4u <= n; i += 4u) p2_w32(dst + 0x4Cu + i, p2_r32(src + 0x4Cu + i));
    for (; i < n; i++) p2_w8(dst + 0x4Cu + i, p2_r8(src + 0x4Cu + i));
}

/* ---------------------------------------------------------------- messages (vita_game/msgbus) */
/* One bus: every send goes through msgbus (sho_msg_*: the native 0890D978); the listeners answered
 * here are registered there as plain C (pmc2_game.c): the virtual controller 08899E5C below and the
 * player 08835CE4. The pad 088990FC is player_native.c's sho_pad_on_message (msgbus built-in). */
uint32_t pmc2_query(uint32_t handle){ uint32_t d = 0; pmc2_stats.sends++; (void)sho_msg_query(handle, &d); return d; }
void pmc2_post(uint32_t handle){ pmc2_stats.sends++; (void)sho_msg_send(handle, 0u); }

/* 08899E5C: the virtual controller answers its action values (pair = {message, answer}) */
void pmc2_vctrl_on_message(uint32_t vc, uint32_t pair){
    const uint32_t id = p2_r32(pair);
    static const uint16_t first[4][2] = { { 0x8Cu, 0x38u }, { 0x94u, 0x3Cu }, { 0x9Cu, 0x40u }, { 0xA4u, 0x44u } };
    for (unsigned i = 0; i < 4u; i++) if (id == p2_r32(vc + first[i][0])) { p2_w32(pair + 4u, p2_r32(vc + first[i][1])); pmc2_stats.answers_vctrl++; return; }
    for (uint32_t i = 0; i < 0x10u; i++) if (id == p2_r32(vc + 0xACu + 8u * i)) { p2_w32(pair + 4u, p2_r32(vc + 0x4Cu + 4u * i)); pmc2_stats.answers_vctrl++; return; }
}
