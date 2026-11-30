/* s5: native AI director for plain enemies.
 *
 * Replaces the game's director tick 088A9410 (and everything under it:
 * perception 088A747C/088A7370/088A7208, steering 088A8548 idle, 088A8618
 * search, 088A8848 chase, 088A8D64 attack, attack-slot choice 088A6D34, the
 * path planner/follower 088AF3F8/088AF548 with its multi-frame A* job) and the
 * brain's state switch 088A6B90 and the mover's navmesh walk 088B0A6C for every monster of the plain enemy class
 * (CEnemyBehaviour, the same class test as monster_native.inc).
 *
 * Design
 *   - aid_t, one host record per enemy in the director's list, holds what the
 *     director owns: alert state, timers (search wait, attack cooldown, attack
 *     window), attack slot/phase and slot use counts, patrol point, path target
 *     and the current path (corner waypoints from navmesh.inc). The enemy's AI
 *     definition (perception cone/ranges per awareness level, torch factor,
 *     reaction-delay curve, the three attack types) is imported when the record
 *     is created.
 *   - The level's AI navmesh is imported once into a host graph (navmesh.inc);
 *     a path request is a synchronous A* + funnel on host data. The game keeps
 *     only its per-triangle door/occupancy word, read when a search expands a
 *     triangle.
 *   - Per frame: awareness level of the area (dark / lit / torch), then for each
 *     enemy perception (cone + range per level, torch multiplier, lose range;
 *     hit while calm = alert), steering by state, the 15-degree turn gate, and
 *     the outputs the character controller and the brain read: heading,
 *     speed, moving flag (E+2988 block), attack requests to the animation graph
 *     (block +4C/+54/+58), the attack-lunge heading (E+2790/27A0), alert state.
 *   - Path following pulls the string on the mesh: the next corner is taken
 *     as soon as the floor to it is open in a straight line (nav_straight),
 *     not after a collision line-of-sight test. Line of sight (the attack
 *     gate of enemies that need it, E+2C44) is the native world collision
 *     segment test (world_collision.inc) through the boundary.
 *   - The character controller's navmesh step (the game's 088B0A6C, through
 *     sho_nav_move) walks the same host mesh: sho_aidir_nav_move.
 *   - Fields other game code also writes (attack cooldown E+2770 from the
 *     director's message handler 088A9B74, patrol point E+2774 from death and
 *     destruction, the state through 088A6B90 callers) are taken over when
 *     their guest value differs from what was last published.
 *
 * Enemies of other classes in the list (bosses) keep the game's director: the
 * guest tick runs over a list holding only them. SHO_AIDIR_NATIVE=0 in the
 * environment or "0" in ux0:data/sho_native/aidir.txt runs the game's
 * director for everyone (read once). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>

#define AID_VT_MAIN 0x08CFACC8u
#define AID_VT_CHAR 0x08CFAFE0u
#define AID_VT_AUX  0x08CFAE80u
#define AID_CAP 16
#define AID_G_LEVEL      0x089EF088u   /* current level/zone object */
#define AID_G_TOKEN      0x089EFDACu   /* byte: one enemy at a time starts an attack */
#define AID_G_AI_OFF     0x089EFDB0u   /* byte: debug "AI off" */
extern volatile int sho_bench_aioff __attribute__((weak));   /* vrw165: the bench's "aioff on" (sho_bench.c), the same as the game's debug byte */
#define AID_G_NAV_COUNT  0x08D8B914u
#define AID_G_NAV_NODES  0x08D8B918u
#define AID_COS15 0.96592583f          /* cos(0.2617994): heading must be within 15 deg to walk */

/* Guest entries of the replaced code, counted in their wrappers:
 * 0 tick body 088A9410, 1 chase 088A8848, 2 attack 088A8D64, 3 state switch 088A6B90,
 * 4 navmesh walk 088B0A6C (any character). */
uint64_t sho_aidir_guest_calls[5];
uint64_t sho_aidir_nav_moves;

typedef struct {
    uint8_t on;
    float cos, range, cd_min, cd_max, window;
} aid_attack;

typedef struct {
    uint32_t E;
    uint32_t gen;
    /* definition */
    float cone[3], range_in[3], range_out[3], lose[3], torch_mul;
    float react_min, react_max, react_hp_lo, react_hp_hi;
    aid_attack atk[3];
    /* state */
    int32_t state, slot, phase, rr, uses[3];
    float wait, cooldown, window;
    uint8_t prev_hit;
    uint32_t point;
    sho_v3 store_fwd, store_dir;
    /* last published (to notice other writers) */
    int32_t state_pub; float cooldown_pub; uint32_t point_pub;
    /* navigation */
    uint8_t has_target, path_on;
    sho_v3 target;
    float retry;                    /* failed plan: wait before planning again for the same target */
    int wp_n, wp_i;
    sho_v3 wp[NAV_MAX_WP];
} aid_t;

static aid_t aid_tab[AID_CAP];
static uint32_t aid_gen;
static int aid_enabled = -1;
static float aid_attack_wait;        /* director's wait for the attack clip to start (D+470) */
static float aid_attack_wait_pub;
static uint32_t aid_rng = 0x2545F491u;
static nav_mesh aid_nav;
static struct { uint32_t nodes, count; float probe[18]; int ready; } aid_nav_key;
static struct {
    uint64_t ticks, enemies, guest_enemies, mixed, states, states_guest, plans, straight, astar, plan_fail,
             los, nav_imports, us, created;
} aid_st;

static inline uint32_t aid_r32(uint32_t a){ return psp_read32(a); }
static inline int32_t aid_ri(uint32_t a){ return (int32_t)psp_read32(a); }
static inline float aid_rf(uint32_t a){ return psp_read_f32(a); }
static inline uint8_t aid_r8(uint32_t a){ return psp_read8(a); }
static inline void aid_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void aid_wf(uint32_t a, float v){ psp_write_f32(a, v); }
static inline void aid_w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline sho_v3 aid_rv(uint32_t a){ sho_v3 v = { aid_rf(a), aid_rf(a + 4u), aid_rf(a + 8u) }; return v; }
static inline void aid_wv(uint32_t a, sho_v3 v){ aid_wf(a, v.x); aid_wf(a + 4u, v.y); aid_wf(a + 8u, v.z); }
static inline sho_v3 aid_sub(sho_v3 a, sho_v3 b){ sho_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline float aid_dot(sho_v3 a, sho_v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float aid_d2xz(sho_v3 a, sho_v3 b){ const float x = a.x - b.x, z = a.z - b.z; return x * x + z * z; }
static inline nav_v3 aid_nv(sho_v3 v){ nav_v3 r = { v.x, v.y, v.z }; return r; }
static inline sho_v3 aid_sv(nav_v3 v){ sho_v3 r = { v.x, v.y, v.z }; return r; }
static sho_v3 aid_norm(sho_v3 v){
    const float l = sqrtf(aid_dot(v, v));
    if (l > 0.0f) { const float i = 1.0f / l; v.x *= i; v.y *= i; v.z *= i; }
    return v;
}
/* Ground-plane unit heading, `fallback` when v has no horizontal part. */
static sho_v3 aid_flat(sho_v3 v, sho_v3 fallback){
    v.y = 0.0f;
    const float l2 = v.x * v.x + v.z * v.z;
    if (l2 == 0.0f) return fallback;
    const float i = 1.0f / sqrtf(l2);
    v.x *= i; v.z *= i;
    return v;
}
static float aid_rand01(void){ aid_rng = aid_rng * 1664525u + 1013904223u; return (float)(aid_rng >> 8) * (1.0f / 16777216.0f); }
static uint32_t aid_randu(void){ aid_rng = aid_rng * 1664525u + 1013904223u; return aid_rng >> 8; }
/* Uniform in [lo, hi], at least 0, and never lowers `cur`. */
static float aid_raise(float cur, float lo, float hi){
    float v = lo + aid_rand01() * (hi - lo);
    if (v < 0.0f) v = 0.0f;
    return v < cur ? cur : v;
}
static int aid_plain(uint32_t E){
    return E && aid_r32(E + 0x2Cu) == AID_VT_MAIN && aid_r32(E + 0x6Cu) == AID_VT_CHAR && aid_r32(E + 0x74u) == AID_VT_AUX;
}
static int aid_on(void){
    if (aid_enabled < 0) {
        const char *e = getenv("SHO_AIDIR_NATIVE");
        aid_enabled = !(e && e[0] == '0');
        FILE *f = fopen("ux0:data/sho_native/aidir.txt", "r");
        if (f) { int c = fgetc(f); if (c == '0') aid_enabled = 0; else if (c == '1') aid_enabled = 1; fclose(f); }
        fprintf(stderr, "AIDIR native=%d\n", aid_enabled);
    }
    return aid_enabled;
}

/* ---- navmesh import (the level's rwID_AINAVMESH: 0x30-byte triangles) ---- */
static uint16_t aid_tri_state(void *ctx, int32_t tri){
    (void)ctx;
    return psp_read16(aid_nav_key.nodes + (uint32_t)tri * 0x30u + 0x2Eu);
}
static int aid_nav_current(void){
    const uint32_t count = aid_r32(AID_G_NAV_COUNT), nodes = aid_r32(AID_G_NAV_NODES);
    if (!count || !nodes || count > 65535u) { aid_nav_key.ready = 0; return 0; }
    float probe[18];
    for (int k = 0; k < 9; k++) {
        probe[k] = aid_rf(nodes + 4u + 4u * (uint32_t)k);
        probe[9 + k] = aid_rf(nodes + (count - 1u) * 0x30u + 4u + 4u * (uint32_t)k);
    }
    if (aid_nav_key.ready && aid_nav_key.nodes == nodes && aid_nav_key.count == count && !memcmp(probe, aid_nav_key.probe, sizeof probe)) return 1;
    nav_tri *t = malloc(sizeof(nav_tri) * count);
    if (!t) { aid_nav_key.ready = 0; return 0; }
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t a = nodes + i * 0x30u;
        for (int k = 0; k < 3; k++) {
            t[i].v[k].x = aid_rf(a + 4u + 12u * (uint32_t)k);
            t[i].v[k].y = aid_rf(a + 8u + 12u * (uint32_t)k);
            t[i].v[k].z = aid_rf(a + 12u + 12u * (uint32_t)k);
            const uint16_t nb = psp_read16(a + 0x28u + 2u * (uint32_t)k);
            t[i].nb[k] = nb == 0xFFFFu ? -1 : (int32_t)nb;
        }
    }
    aid_nav_key.ready = nav_build(&aid_nav, t, (int32_t)count);
    aid_nav_key.nodes = nodes; aid_nav_key.count = count;
    memcpy(aid_nav_key.probe, probe, sizeof probe);
    /* a new level: every path refers to the old mesh */
    for (int i = 0; i < AID_CAP; i++) { aid_tab[i].path_on = 0; aid_tab[i].retry = 0.0f; }
    aid_st.nav_imports++;
    fprintf(stderr, "AIDIR navmesh import tris=%u grid=%dx%d ok=%d\n", (unsigned)count, aid_nav.gx, aid_nav.gz, aid_nav_key.ready);
    return aid_nav_key.ready;
}

/* ---- records ---- */
static void aid_publish(aid_t *a){
    const uint32_t E = a->E;
    aid_w32(E + 0x2764u, (uint32_t)a->state);
    aid_wf(E + 0x2770u, a->cooldown);
    aid_w32(E + 0x2774u, a->point);
    aid_w32(E + 0x27B0u, (uint32_t)a->slot);
    aid_w32(E + 0x27B4u, (uint32_t)a->phase);
    a->state_pub = a->state; a->cooldown_pub = a->cooldown; a->point_pub = a->point;
}
static void aid_import(aid_t *a, uint32_t E){
    memset(a, 0, sizeof *a);
    a->E = E;
    for (int l = 0; l < 3; l++) {
        a->cone[l] = aid_rf(E + 0x26C8u + 4u * (uint32_t)l);
        a->range_in[l] = aid_rf(E + 0x26D4u + 4u * (uint32_t)l);
        a->range_out[l] = aid_rf(E + 0x26E0u + 4u * (uint32_t)l);
        a->lose[l] = aid_rf(E + 0x26ECu + 4u * (uint32_t)l);
    }
    a->torch_mul = aid_rf(E + 0x26F8u);
    for (int i = 0; i < 3; i++) {
        const uint32_t b = E + 0x26FCu + 0x1Cu * (uint32_t)i;
        a->atk[i].on = aid_r8(b);
        a->atk[i].cos = aid_rf(b + 4u); a->atk[i].range = aid_rf(b + 8u);
        a->atk[i].cd_min = aid_rf(b + 0xCu); a->atk[i].cd_max = aid_rf(b + 0x10u);
        a->atk[i].window = aid_rf(b + 0x14u);
        a->uses[i] = aid_ri(b + 0x18u);
    }
    a->react_min = aid_rf(E + 0x2750u); a->react_max = aid_rf(E + 0x2754u);
    a->react_hp_lo = aid_rf(E + 0x2758u); a->react_hp_hi = aid_rf(E + 0x275Cu);
    a->prev_hit = aid_r8(E + 0x2762u);
    a->state = aid_ri(E + 0x2764u);
    a->wait = aid_rf(E + 0x276Cu);
    a->cooldown = aid_rf(E + 0x2770u);
    a->point = aid_r32(E + 0x2774u);
    a->slot = aid_ri(E + 0x27B0u);
    a->phase = aid_ri(E + 0x27B4u);
    a->rr = aid_ri(E + 0x27BCu);
    a->window = aid_rf(E + 0x27C0u);
    a->has_target = aid_r8(E + 0x2761u);
    a->target = aid_rv(E + 0x2780u);
    a->state_pub = a->state; a->cooldown_pub = a->cooldown; a->point_pub = a->point;
    a->path_on = 0;
    aid_st.created++;
}
static aid_t *aid_find(uint32_t E){
    for (int i = 0; i < AID_CAP; i++) if (aid_tab[i].E == E) return &aid_tab[i];
    return 0;
}
static aid_t *aid_get(uint32_t E){
    aid_t *a = aid_find(E);
    if (a) return a;
    for (int i = 0; i < AID_CAP; i++) if (!aid_tab[i].E) { aid_import(&aid_tab[i], E); aid_tab[i].gen = aid_gen; return &aid_tab[i]; }
    return 0;
}
/* The game's own writes since the last publish win. */
static void aid_sync_in(aid_t *a){
    const uint32_t E = a->E;
    const float cd = aid_rf(E + 0x2770u);
    if (cd != a->cooldown_pub) a->cooldown = a->cooldown_pub = cd;
    const uint32_t pt = aid_r32(E + 0x2774u);
    if (pt != a->point_pub) a->point = a->point_pub = pt;
    const int32_t s = aid_ri(E + 0x2764u);
    if (s != a->state_pub) a->state = a->state_pub = s;
}
static void aid_raise_cooldown(uint32_t E, float lo, float hi){
    aid_t *a = aid_plain(E) ? aid_find(E) : 0;
    if (a) { a->cooldown = aid_raise(a->cooldown, lo, hi); aid_publish(a); }
    else aid_wf(E + 0x2770u, aid_raise(aid_rf(E + 0x2770u), lo, hi));
}
static void aid_point_release(uint32_t pt){
    if (!pt) return;
    const int32_t n = aid_ri(pt + 0x54u) - 1;
    aid_w32(pt + 0x54u, (uint32_t)(n < 0 ? 0 : n));
}

/* ---- navigation ---- */
static void aid_path_stop(aid_t *a){ a->has_target = 0; a->path_on = 0; a->wp_n = a->wp_i = 0; }
static void aid_plan(aid_t *a){
    a->path_on = 0; a->wp_n = a->wp_i = 0;
    aid_st.plans++;
    if (!aid_nav_key.ready) { aid_st.plan_fail++; return; }
    sho_v3 apos;
    int32_t s = sho_nav_agent(a->E, &apos);
    if (s < 0 || s >= aid_nav.n) s = nav_locate(&aid_nav, aid_nv(apos), 0.5f, 0);
    nav_v3 wp[NAV_MAX_WP];
    int straight = 0;
    const int n = nav_find_path(&aid_nav, s, aid_nv(apos), aid_nv(a->target), 4.0f, aid_tri_state, 0, wp, NAV_MAX_WP, &straight);
    if (n <= 0) { aid_st.plan_fail++; a->retry = 0.5f; return; }
    for (int i = 0; i < n; i++) a->wp[i] = aid_sv(wp[i]);
    a->wp_n = n; a->path_on = 1; a->retry = 0.0f;
    if (straight) aid_st.straight++; else aid_st.astar++;
}
/* New goal for the path: plan when there is none, the last one is done or
 * failed (retry after a pause), or the goal moved by more than a unit. */
static void aid_set_target(aid_t *a, sho_v3 p){
    if (aid_r8(a->E + 0x2640u)) return;              /* this enemy does not path */
    const float moved = aid_d2xz(a->target, p) + (a->target.y - p.y) * (a->target.y - p.y);
    if (a->has_target && a->path_on && moved <= 1.0f) return;
    if (a->has_target && !a->path_on && a->retry > 0.0f && moved <= 1.0f) return;
    a->target = p;
    a->has_target = 1;
    aid_plan(a);
}
/* Heading along the path (or straight at the goal without one); 1 = walk. */
static int aid_follow(aid_t *a, sho_v3 epos, sho_v3 *dir){
    if (!a->has_target) return 0;
    if (a->path_on) {
        sho_v3 apos;
        const int32_t at = sho_nav_agent(a->E, &apos);
        /* next corner: when this one is reached, or when the floor to the one
         * after it is open in a straight line (string pulling on the mesh) */
        while (a->wp_i < a->wp_n - 1 && aid_d2xz(apos, a->wp[a->wp_i]) < 0.04f) a->wp_i++;
        if (a->wp_i < a->wp_n - 1 && at >= 0 && at < aid_nav.n &&
            nav_straight(&aid_nav, at, aid_nv(apos), aid_nv(a->wp[a->wp_i + 1]), aid_tri_state, 0)) a->wp_i++;
        const sho_v3 d = aid_sub(a->wp[a->wp_i], apos);
        if (a->wp_i == a->wp_n - 1 && d.x * d.x + d.z * d.z < 1.0f) { a->path_on = 0; a->wp_n = a->wp_i = 0; }
        else { *dir = aid_flat(d, *dir); return 1; }
    }
    const sho_v3 d = aid_sub(a->target, epos);
    if (d.x * d.x + d.z * d.z > 1.0f) { *dir = aid_flat(d, *dir); return 1; }
    return 0;
}

/* ---- state ---- */
static int aid_zone_index(int32_t slot){ return slot == 1 ? 3 : slot == 2 ? 0 : 2; }
static void aid_set_state(aid_t *a, int32_t s, const sho_v3 *at){
    const uint32_t E = a->E;
    if (a->state == 3 && s != 3) {                   /* leaving an attack */
        aid_wf(aid_r32(E + 0x2988u) + 0x4Cu + 4u * (uint32_t)aid_zone_index(a->slot), 0.0f);
        if (a->cooldown <= 0.0f && a->slot >= 0 && a->slot < 3)
            a->cooldown = aid_raise(a->cooldown, a->atk[a->slot].cd_min, a->atk[a->slot].cd_max);
        a->phase = 0; a->slot = -1;
        aid_w8(AID_G_TOKEN, 0);
    }
    a->state = s;
    aid_path_stop(a);
    if (at) aid_set_target(a, *at);
    aid_publish(a);
    aid_st.states++;
}

/* Reaction delay after a hit ends (longer when healthier), and the timers. */
static void aid_timers(aid_t *a, float dt, int hit){
    if (a->prev_hit && !hit) {
        const float hp = aid_rf(a->E + 0xBA0u);
        const float span = a->react_hp_hi - a->react_hp_lo;
        const float f = span != 0.0f ? (hp - a->react_hp_lo) / span : 0.0f;
        float v = a->react_min + (a->react_max - a->react_min) * f + aid_rand01() * 2.0f - 1.0f;
        if (v < a->react_min) v = a->react_min; else if (v > a->react_max) v = a->react_max;
        if (v < 0.0f) v = 0.0f;
        if (v > a->cooldown) a->cooldown = v;
    }
    a->cooldown = fmaxf(a->cooldown - dt, 0.0f);
    a->wait = fmaxf(a->wait - dt, 0.0f);
    a->window = fmaxf(a->window - dt, 0.0f);
    a->prev_hit = (uint8_t)hit;
}

/* Hunters of the whole list (alive, alert 2/3): with company nobody gives up. */
static int aid_hunters(uint32_t D){
    const uint32_t n = aid_r32(D + 8u);
    int c = 0;
    for (uint32_t i = 0; i < n && i < 8u; i++) {
        const uint32_t X = aid_r32(D + 0xCu + 4u * i);
        if (!X || !(aid_rf(X + 0xB9Cu) > 0.0f)) continue;
        const int32_t s = aid_ri(X + 0x2764u);
        if (s == 2 || s == 3) c++;
    }
    return c;
}
static int aid_detect(const aid_t *a, int lvl, sho_v3 epos, sho_v3 efwd, sho_v3 ppos, int torch){
    const sho_v3 d = aid_sub(ppos, epos);
    const float d2 = aid_dot(d, d);
    if (d2 < 1.1920929e-07f) return 1;
    const float c = aid_dot(efwd, d) / sqrtf(d2);
    float r = c < a->cone[lvl] ? a->range_out[lvl] : a->range_in[lvl];
    if (torch) r *= a->torch_mul;
    return d2 < r * r;
}

/* Attack type for the next attack: each enabled type (the third not while
 * the player swings, when the definition says so; none while the player is
 * held), never the same one three times running; or strictly in turn. */
static int32_t aid_pick_slot(aid_t *a, int player_attacking){
    int avail[3] = { 0 }, heavy[3] = { 0 }, na = 0, nh = 0;
    const int lock = sho_player_grab_lock();
    for (int i = 0; i < 3; i++) {
        if (!a->atk[i].on || lock) continue;
        if (i == 2 && aid_r8(a->E + 0x2760u) && player_attacking) continue;
        avail[i] = 1; na++;
        if (a->uses[i] > 1) { heavy[i] = 1; nh++; }
    }
    int32_t slot = -1;
    if (aid_r8(a->E + 0x27B8u)) {                    /* in turn */
        int i = a->rr;
        for (int k = 0; k < 3; k++) { i = i + 1 > 2 ? 0 : i + 1; if (avail[i] || i == a->rr) break; }
        a->rr = i; slot = i; a->uses[i]++;
        aid_w32(a->E + 0x27BCu, (uint32_t)a->rr);
    } else if (na) {
        if (na <= nh) memset(heavy, 0, sizeof heavy);
        int cand[3], nc = 0;
        for (int i = 0; i < 3; i++) if (avail[i] && !heavy[i]) cand[nc++] = i;
        if (nc) slot = cand[aid_randu() % (uint32_t)nc];
        for (int i = 0; i < 3; i++) a->uses[i] = i == slot ? a->uses[i] + 1 : 0;
    }
    for (int i = 0; i < 3; i++) aid_w32(a->E + 0x2714u + 0x1Cu * (uint32_t)i, (uint32_t)a->uses[i]);
    return slot;
}
static int aid_in_range(const aid_t *a, sho_v3 epos, sho_v3 aim){
    if (a->slot < 0 || a->slot > 2) return 0;
    const float r = a->atk[a->slot].range + 0.25f;
    return aid_d2xz(aim, epos) <= r * r;
}
static int aid_clear_shot(aid_t *a, sho_v3 ppos, sho_v3 epos){
    if (!aid_r8(a->E + 0x2C44u)) return 1;
    ppos.y += 1.0f; epos.y += 1.0f;
    aid_st.los++;
    return sho_world_segment_clear(ppos, epos);
}

typedef struct {
    uint32_t D, P;
    float dt;
    int lvl;
    sho_v3 ppos, pfwd, aim;
    sho_player_info pi;
} aid_frame;

/* ---- steering by state ---- */
/* Patrol point for the enemy's group: random, the first, or the one the
 * current point links to; none when that point is taken. */
static int aid_name_eq(uint32_t a, uint32_t b){
    if (!a || !b) return 0;
    for (int i = 0; i < 128; i++) {
        int x = aid_r8(a + (uint32_t)i), y = aid_r8(b + (uint32_t)i);
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
    return 1;
}
static uint32_t aid_pick_point(const aid_frame *f, aid_t *a){
    const uint32_t name = aid_r32(a->E + 0x26C4u), groups = aid_r32(f->D + 0x2Cu);
    uint32_t g = 0;
    for (uint32_t i = 0; i < groups && i < 16u; i++) {
        const uint32_t gi = f->D + 0x30u + 0x44u * i;
        const uint32_t first = aid_r32(gi + 4u);
        if (first && aid_name_eq(aid_r32(first + 0x40u), name)) { g = gi; break; }
    }
    if (!g) return 0;
    const uint32_t n = aid_r32(g);
    if (!n) return 0;
    uint32_t pt = 0;
    if (aid_ri(a->E + 0x26C0u) == 1) pt = aid_r32(g + 4u + 4u * (aid_randu() % n));
    else if (!a->point) pt = aid_r32(g + 4u);
    else {
        const uint32_t link = aid_r32(a->point + 0x48u);
        for (uint32_t i = 0; i < n && i < 15u; i++) {
            const uint32_t c = aid_r32(g + 4u + 4u * i);
            if (c && aid_name_eq(aid_r32(c + 0x44u), link)) { pt = c; break; }
        }
    }
    if (pt && aid_ri(pt + 0x54u) > 0) pt = 0;
    return pt;
}
static void aid_take_point(aid_t *a, uint32_t pt){
    aid_point_release(a->point);
    a->point = pt;
    if (pt) aid_w32(pt + 0x54u, aid_r32(pt + 0x54u) + 1u);
    aid_publish(a);
}

static void aid_idle(const aid_frame *f, aid_t *a){
    if (!aid_r32(a->E + 0x26C0u) || !aid_r32(a->E + 0x26C4u) || a->wait > 0.0f) return;
    const uint32_t pt = aid_pick_point(f, a);
    if (!pt) return;
    const sho_v3 at = sho_char_pos(pt);
    aid_set_state(a, 1, &at);
    aid_take_point(a, pt);
}
static void aid_search(const aid_frame *f, aid_t *a, sho_v3 epos, sho_v3 *dir, float *speed){
    if (aid_follow(a, epos, dir)) *speed = 0.5f;
    if (!a->point) { aid_set_state(a, 0, 0); return; }
    const sho_v3 pp = sho_char_pos(a->point);
    const sho_v3 d = aid_sub(pp, epos);
    if (aid_dot(d, d) > 2.0f) return;
    const float w = aid_rf(a->point + 0x4Cu) + aid_rand01() * (aid_rf(a->point + 0x50u) - aid_rf(a->point + 0x4Cu));
    if (w > 0.0f) { aid_set_state(a, 0, 0); a->wait = w; return; }
    const uint32_t next = aid_pick_point(f, a);
    if (!next) { aid_set_state(a, 0, 0); aid_take_point(a, 0); return; }
    aid_take_point(a, next);
    aid_set_target(a, sho_char_pos(next));
}
static void aid_chase(const aid_frame *f, aid_t *a, sho_v3 epos, sho_v3 *dir, float *speed){
    if (!f->P) { aid_set_state(a, 0, 0); return; }
    const uint32_t C = a->E + 0x30u;
    if (a->slot == -1 && a->cooldown <= 0.0f) {
        a->slot = aid_pick_slot(a, sho_char_attacking(f->P));
        a->window = a->slot >= 0 ? a->atk[a->slot].window : 0.0f;
    }
    if (!aid_r8(AID_G_TOKEN) && aid_in_range(a, epos, f->aim) && aid_clear_shot(a, f->ppos, epos)) {
        aid_set_state(a, 3, &f->aim);
        a->phase = 1;
        aid_w8(AID_G_TOKEN, 1);
    } else {
        const sho_v3 d = aid_sub(f->ppos, epos);
        const float r = sho_char_radius(C) + sho_char_radius(f->P) + 0.25f;
        if (aid_dot(d, d) <= r * r) {                /* touching: face the player, stand */
            aid_path_stop(a);
            *dir = aid_norm(d);
            *speed = 0.0f;
        } else {
            aid_set_target(a, f->ppos);
            if (aid_follow(a, epos, dir)) *speed = 1.0f;
        }
    }
    if (a->slot >= 0 && a->slot < 3 && a->atk[a->slot].window > 0.0f && a->window <= 0.0f) {
        a->cooldown = aid_raise(a->cooldown, a->atk[a->slot].cd_min, a->atk[a->slot].cd_max);
        a->phase = 0; a->slot = -1;
    }
    aid_publish(a);
}
static void aid_attack_step(const aid_frame *f, aid_t *a, sho_v3 epos, sho_v3 efwd, sho_v3 *dir){
    const uint32_t E = a->E, C = E + 0x30u, blk = aid_r32(E + 0x2988u);
    const int zi = aid_zone_index(a->slot);
    int end = a->cooldown > 0.0f, finished = 0;
    if (!f->P) { aid_set_state(a, 0, 0); end = 1; }
    else {
        const sho_v3 to = aid_flat(aid_sub(f->aim, epos), (sho_v3){ 0.0f, 0.0f, 0.0f });
        *dir = to;
        if (!end) {
            if (a->phase == 1) {
                if (!aid_in_range(a, epos, f->aim)) end = 1;
                else {
                    const sho_v3 n = aid_norm(aid_sub(f->aim, epos));
                    if (a->slot >= 0 && aid_dot(efwd, n) >= a->atk[a->slot].cos) {   /* facing: swing */
                        a->phase = 2;
                        aid_wf(blk + 0x4Cu + 4u * (uint32_t)zi, 1.0f);
                        aid_attack_wait = 1.5f;
                    }
                }
            } else if (a->phase == 2) {
                if (!sho_char_attacking(C)) { aid_attack_wait -= f->dt; if (aid_attack_wait <= 0.0f) end = 1; }
                else {                                   /* the clip started: lunge heading */
                    a->phase = 3;
                    aid_wf(blk + 0x4Cu + 4u * (uint32_t)zi, 0.0f);
                    const int still = a->slot == 2 && aid_r8(E + 0x2760u);
                    a->store_fwd = still ? (sho_v3){ 0, 0, 0 } : efwd;
                    a->store_dir = still ? (sho_v3){ 0, 0, 0 } : to;
                    aid_wv(E + 0x2790u, a->store_fwd);
                    aid_wv(E + 0x27A0u, a->store_dir);
                }
            } else if (a->phase == 3 && !sho_char_attacking(C)) { end = 1; finished = 1; }
        }
    }
    if (end) {
        aid_wf(blk + 0x4Cu + 4u * (uint32_t)zi, 0.0f);
        if (finished && a->slot >= 0 && a->slot < 3) {   /* everyone waits before the next attack */
            const float lo = a->atk[a->slot].cd_min, hi = a->atk[a->slot].cd_max;
            const uint32_t n = aid_r32(f->D + 8u);
            for (uint32_t i = 0; i < n && i < 8u; i++) {
                const uint32_t X = aid_r32(f->D + 0xCu + 4u * i);
                if (X) aid_raise_cooldown(X, lo, hi);
            }
        } else if (a->cooldown <= 0.0f && a->slot >= 0 && a->slot < 3) {
            a->cooldown = aid_raise(a->cooldown, a->atk[a->slot].cd_min, a->atk[a->slot].cd_max);
        }
        a->phase = 0; a->slot = -1;
        aid_set_state(a, 2, f->P ? &f->ppos : 0);
        aid_w8(AID_G_TOKEN, 0);
    }
    aid_publish(a);
}

static void aid_step(const aid_frame *f, aid_t *a){
    const uint32_t E = a->E, C = E + 0x30u;
    const sho_v3 epos = sho_char_pos(C), efwd = sho_char_fwd(C);
    sho_v3 apos;
    const int on_mesh = sho_nav_agent(E, &apos) >= 0;
    const int eligible = (on_mesh || aid_r8(E + 0x2C20u)) && aid_r8(E + 0x2763u) && !aid_r8(E + 0x2AA0u) && !aid_r8(AID_G_AI_OFF) && !(&sho_bench_aioff && sho_bench_aioff);
    const int hit = aid_r8(E + 0xC36u) != 0;
    a->retry = fmaxf(a->retry - f->dt, 0.0f);
    if (eligible) {
        aid_timers(a, f->dt, hit);
        if (f->P) {
            if (a->state == 2 || a->state == 3) {
                if (!hit && aid_hunters(f->D) <= 1) {
                    const sho_v3 d = aid_sub(f->ppos, epos);
                    if (aid_dot(d, d) > a->lose[f->lvl] * a->lose[f->lvl]) aid_set_state(a, 0, 0);
                }
            } else if (hit || aid_detect(a, f->lvl, epos, efwd, f->ppos, f->pi.torch > 0.0f)) {
                aid_set_state(a, 2, &f->ppos);
            }
        }
    }
    const sho_v3 fwd = aid_flat(efwd, (sho_v3){ 0.0f, 0.0f, 1.0f });
    sho_v3 dir = fwd;
    float speed = 0.0f;
    if (eligible) {
        switch (a->state) {
        case 0: aid_idle(f, a); break;
        case 1: aid_search(f, a, epos, &dir, &speed); break;
        case 2: aid_chase(f, a, epos, &dir, &speed); break;
        case 3: aid_attack_step(f, a, epos, efwd, &dir); break;
        default: break;
        }
        if (aid_dot(fwd, dir) < AID_COS15) speed = 0.0f;   /* turn before walking */
    }
    dir = aid_flat(dir, (sho_v3){ 0.0f, 0.0f, 1.0f });
    const uint32_t blk = aid_r32(E + 0x2988u);
    aid_wf(blk + 0x74u, speed > 0.0f ? 1.0f : 0.0f);
    aid_wf(blk + 0x48u, speed);
    aid_wf(blk + 0x38u, dir.x); aid_wf(blk + 0x3Cu, dir.z);
    aid_wf(blk + 0x40u, dir.x); aid_wf(blk + 0x44u, dir.z);
    aid_publish(a);
}

static void aid_perf(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    next = now + 10000000u;
    int live = 0;
    for (int i = 0; i < AID_CAP; i++) live += aid_tab[i].E != 0;
    fprintf(stderr, "PERF AIDIR on=%d ticks=%llu enemies=%llu live=%d created=%llu guest_enemies=%llu mixed=%llu states=%llu states_guest=%llu "
            "plans=%llu straight=%llu astar=%llu fail=%llu expanded=%llu los=%llu nav_tris=%d nav_imports=%llu us=%llu "
            "guest_tick=%llu guest_chase=%llu guest_attack=%llu guest_state=%llu nav_moves=%llu guest_navwalk=%llu\n",
            aid_enabled, (unsigned long long)aid_st.ticks, (unsigned long long)aid_st.enemies, live, (unsigned long long)aid_st.created,
            (unsigned long long)aid_st.guest_enemies, (unsigned long long)aid_st.mixed, (unsigned long long)aid_st.states,
            (unsigned long long)aid_st.states_guest, (unsigned long long)aid_st.plans, (unsigned long long)aid_st.straight,
            (unsigned long long)aid_st.astar, (unsigned long long)aid_st.plan_fail, (unsigned long long)aid_nav.expanded,
            (unsigned long long)aid_st.los, aid_nav.n, (unsigned long long)aid_st.nav_imports, (unsigned long long)aid_st.us,
            (unsigned long long)sho_aidir_guest_calls[0], (unsigned long long)sho_aidir_guest_calls[1],
            (unsigned long long)sho_aidir_guest_calls[2], (unsigned long long)sho_aidir_guest_calls[3],
            (unsigned long long)sho_aidir_nav_moves, (unsigned long long)sho_aidir_guest_calls[4]);
}

/* The guest tick runs over the other classes only: their list, restored after. */
static struct { uint32_t D, n, list[8]; int active; } aid_saved;

/* Entry from the wrapper of 088A9410 (a0 director, a1 player character, f12 dt).
 * 1 = done here; 2 = run the game's tick for the enemies left in the list,
 * then sho_aidir_tick_restore(); 0 = the game's tick for everyone. */
int sho_aidir_tick(void){
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    if (!aid_on()) { sho_aidir_guest_calls[0]++; return 0; }
    aid_perf(t0);
    const uint32_t sp0 = r_sp, ra0 = r_ra, a0 = r_a0, a1 = r_a1;
    const float f12 = psp_cpu.f[12];
    aid_frame f;
    memset(&f, 0, sizeof f);
    f.D = a0; f.P = a1; f.dt = f12;
    if (f.P) { f.pi = sho_player_read(f.P); if (!(f.pi.health > 0.0f)) f.P = 0; }
    /* awareness of the area: lit, or dark (with the torch on: torch) */
    f.lvl = sho_area_lit() ? 1 : (f.P && f.pi.torch_on) ? 2 : 0;
    aid_w32(f.D + 0x474u, (uint32_t)f.lvl);
    if (aid_rf(f.D + 0x470u) != aid_attack_wait_pub) aid_attack_wait = aid_rf(f.D + 0x470u);
    if (f.P) {
        f.ppos = sho_char_pos(f.P); f.pfwd = sho_char_fwd(f.P);
        f.aim = f.ppos;
        if (f.dt > 0.0f) {                           /* half a second ahead of the player */
            const float k = f.pi.step / f.dt * 0.5f;
            f.aim.x += f.pfwd.x * k; f.aim.z += f.pfwd.z * k;
        }
    }
    aid_nav_current();
    aid_gen++;
    const uint32_t n = aid_r32(f.D + 8u);
    uint32_t others[8], no = 0;
    for (uint32_t i = 0; i < n && i < 8u; i++) {
        const uint32_t E = aid_r32(f.D + 0xCu + 4u * i);
        if (!E) continue;
        if (!aid_plain(E)) { others[no++] = E; aid_st.guest_enemies++; continue; }
        aid_t *a = aid_get(E);
        if (!a) { others[no++] = E; aid_st.guest_enemies++; continue; }
        a->gen = aid_gen;
        aid_sync_in(a);
        aid_step(&f, a);
        aid_st.enemies++;
    }
    aid_wf(f.D + 0x470u, aid_attack_wait); aid_attack_wait_pub = aid_attack_wait;
    for (int i = 0; i < AID_CAP; i++) if (aid_tab[i].E && aid_tab[i].gen != aid_gen) memset(&aid_tab[i], 0, sizeof aid_tab[i]);
    r_sp = sp0; r_ra = ra0; r_a0 = a0; r_a1 = a1; psp_cpu.f[12] = f12;
    aid_st.ticks++;
    aid_st.us += sceKernelGetProcessTimeWide() - t0;
    if (!no) return 1;
    aid_st.mixed++;
    aid_saved.D = f.D; aid_saved.n = n; aid_saved.active = 1;
    for (uint32_t i = 0; i < 8u; i++) aid_saved.list[i] = aid_r32(f.D + 0xCu + 4u * i);
    for (uint32_t i = 0; i < 8u; i++) aid_w32(f.D + 0xCu + 4u * i, i < no ? others[i] : 0u);
    aid_w32(f.D + 8u, no);
    sho_aidir_guest_calls[0]++;
    return 2;
}
void sho_aidir_tick_restore(void){
    if (!aid_saved.active) return;
    for (uint32_t i = 0; i < 8u; i++) aid_w32(aid_saved.D + 0xCu + 4u * i, aid_saved.list[i]);
    aid_w32(aid_saved.D + 8u, aid_saved.n);
    aid_saved.active = 0;
}

/* State switch for a plain enemy (the brain's 088A6B90, also called by the
 * director's message handler, the monster's death and its destructor).
 * 1 = handled natively. */
int sho_aidir_set_state(uint32_t mon, int32_t state, const sho_v3 *at){
    if (!aid_on() || !aid_plain(mon)) return 0;
    aid_t *a = aid_get(mon);
    if (!a) return 0;
    aid_sync_in(a);
    aid_set_state(a, state, at);
    return 1;
}
/* Wrapper entry for 088A6B90 (a0 brain = E+1440, a1 state, a2 position or 0). */
int sho_aidir_state_hook(void){
    const uint32_t brain = r_a0, at = r_a2;
    const int32_t state = (int32_t)r_a1;
    sho_v3 p = { 0.0f, 0.0f, 0.0f };
    if (at) p = aid_rv(at);
    if (sho_aidir_set_state(brain - 0x1440u, state, at ? &p : 0)) return 1;
    sho_aidir_guest_calls[3]++;
    aid_st.states_guest++;
    return 0;
}

/* The movement step of a plain enemy's navmesh agent (the game's 088B0A6C,
 * asked by the native character controller through sho_nav_move): from the
 * agent's last position toward *pos inside the mesh, sliding along walls; the
 * agent's triangle and the triangles' occupant counts follow. Off the mesh:
 * find the triangle under *pos and attach. 1 = done here. */
int sho_aidir_nav_move(uint32_t mon, sho_v3 *pos){
    if (!aid_on() || !aid_nav_current()) return 0;
    const uint16_t node = psp_read16(mon + 0x26A4u);
    const int16_t weight = (int16_t)psp_read16(mon + 0x2654u);
    sho_aidir_nav_moves++;
    if (node == 0xFFFFu || node >= (uint32_t)aid_nav.n) {
        const int32_t t = nav_locate(&aid_nav, aid_nv(*pos), 0.0f, 0);
        if (t < 0) { aid_w8(mon + 0x26B0u, 0); return 1; }
        const uint32_t occ = aid_nav_key.nodes + (uint32_t)t * 0x30u + 0x2Eu;
        psp_write16(occ, (uint16_t)(psp_read16(occ) + (uint16_t)weight));
        aid_w8(mon + 0x26B0u, 1);
        aid_wv(mon + 0x2660u, *pos);
        psp_write16(mon + 0x26A4u, (uint16_t)t);
        return 1;
    }
    nav_v3 out;
    const int32_t t = nav_walk(&aid_nav, (int32_t)node, aid_nv(aid_rv(mon + 0x2660u)), aid_nv(*pos), &out);
    pos->x = out.x; pos->z = out.z;
    aid_wv(mon + 0x2660u, *pos);
    psp_write16(mon + 0x26A4u, (uint16_t)t);
    if (t != (int32_t)node) {
        const uint32_t o0 = aid_nav_key.nodes + (uint32_t)node * 0x30u + 0x2Eu, o1 = aid_nav_key.nodes + (uint32_t)t * 0x30u + 0x2Eu;
        psp_write16(o0, (uint16_t)(psp_read16(o0) - (uint16_t)weight));
        psp_write16(o1, (uint16_t)(psp_read16(o1) + (uint16_t)weight));
    }
    return 1;
}
