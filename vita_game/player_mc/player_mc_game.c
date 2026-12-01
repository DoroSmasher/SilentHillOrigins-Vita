/* player_mc game side (Vita): snapshot of the game's objects, the per-monster sight items on the job
 * system, the decisions (player_mc_core.c), the writes back. See player_mc.h.
 *
 * Round 2 (2026-11-20): plain C entry points called by the player's native tick (player_mc2,
 * 08835CE4): pmc_heart_update (08833A64), pmc_target_update (08835504), pmc_radio_update
 * (08833528). No guest code: the heartbeat messages go through msgbus (pmc2_post -> sho_msg_send),
 * the radio sound objects through pmc2_radio_channel (08833394, game side; the sound manager calls
 * are the audio system's boundary). The class answers are known for every class the enemy list can
 * hold: every character vtable of the executable (the 7 with 08821098 at +0x24) answers "alive" with
 * the same body (hp > 0 and life < 3), and the 4 enemy classes answer "needs sight" 1, 1, 1, 0
 * (08CFACC8 / 08CFB360 / 08CFA100 -> 1, 08CFBFB8 -> 0). The enemy list holds at most 8 (088A7B5C
 * clears an 8-pointer array at +0xC of the 0x478 block). Line of sight: the native level mesh
 * (world_collision.inc); when it cannot answer (-1), the collision subsystem's own query is the
 * boundary (pmc2_b_segment_clear).
 * The old guest-ABI entries psp_func_08833A64 / 08835504 / 08833528 stay as thin wrappers for the
 * game's tick when player_mc2 is off (they have no other callers in REA). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include <psp2/kernel/processmgr.h>
#include "player_mc.h"
#include "../jobs/sho_jobs.h"

#include "../player_mc2/player_mc2.h"
#define r_a0 psp_cpu.r[4]
extern volatile uint32_t sho_prof_fn;
void pmc2_post(uint32_t handle_global);
/* The native level collision (monster/world_collision.inc): 1 hit, 0 clear, -1 cannot answer. */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));

#define G_PLAYER       0x08D8BF54u
#define G_LEVEL        0x089EF088u
#define G_ENEMIES      0x089EFDA8u
#define G_INVENTORY    0x089EF6E0u
#define G_HB_GAP       0x089EE648u
#define G_RUMBLE       0x089F550Cu
#define G_RUMBLE_CLAMP 0x089F5500u
#define G_MSG_LUB      0x08D8B1D0u
#define G_MSG_DUB      0x08D8B1D8u
#define SIGHT_JOBS_MIN 3u            /* fewer sight questions than this: inline on the game thread */

static struct { uint64_t target, heart, radio, nomesh, over, sight_asked, jobs, us; } st;

static inline uint32_t r32(uint32_t a){ return psp_read32(a); }
static inline float rf(uint32_t a){ return psp_read_f32(a); }
static inline uint8_t r8(uint32_t a){ return psp_read8(a); }
static inline pmc_v3 rv(uint32_t a){ pmc_v3 v = { rf(a), rf(a + 4u), rf(a + 8u) }; return v; }
static inline pmc_v3 frame_pos(uint32_t chr){ return rv(r32(chr + 0x38u) + 0x40u); }

/* vtable +0x19C of every character class (08828900, 0882D880, 0882CFC4, 0881F8B8, 0883C020, 088223C4,
 * 0888B558): hp > 0 and life below "dying" */
static int alive_known(uint32_t chr, uint8_t *alive){
    *alive = rf(chr + 0xB6Cu) > 0.0f && (int32_t)r32(chr + 0xEA4u) < 3;
    return 1;
}
/* E vtable +0xB4 of the 4 enemy classes: 0883D0F8 (08CFBFB8) returns 0, the other three 1 */
static int needs_sight_known(uint32_t e, uint8_t *needs){
    *needs = r32(r32(e + 0x2Cu) + 0xB4u) != 0x0883D0F8u;
    return 1;
}

int pmc_gather(uint32_t P, float dt, pmc_in *in){
    memset(in, 0, offsetof(pmc_in, en));
    in->dt = dt;
    in->pos = frame_pos(P);
    in->eye = in->pos; in->eye.y += 1.6f;
    in->facing = rv(P + 0x17A0u);
    in->hp = rf(P + 0xB6Cu); in->hp_max = rf(P + 0xB68u);
    in->flags = r32(P + 0xAF4u);
    in->target = r32(P + 0x1474u);
    in->forget_target = r8(P + 0x177Eu);
    in->switch_left = r8(P + 0x1A9Du); in->switch_right = r8(P + 0x1A9Eu);
    const uint32_t inv = r32(G_INVENTORY), item = inv ? r32(inv + 0x54u) : 0u;
    in->range = rf(P + (item && r32(item + 0x50u) == 3u ? 0x1858u : 0x1854u));
    const uint32_t level = r32(G_LEVEL), zone = level ? r32(level + 0xCu) : 0u;
    in->world = zone ? r32(zone + 0x78u) : 0u;
    in->hb_rate_lo = rf(P + 0x19DCu); in->hb_rate_hi = rf(P + 0x19E0u);
    in->hb_timer = rf(P + 0x19F4u); in->hb_dub_at = rf(P + 0x19F8u);
    in->hb_lub = rf(P + 0x19FCu); in->hb_dub = rf(P + 0x1A00u);
    in->hb_low = rf(P + 0x1A04u); in->hb_decay = rf(P + 0x1A08u); in->hb_rumble = rf(P + 0x1A0Cu);
    in->hb_gap = rf(G_HB_GAP);
    in->radio_on = r8(P + 0x1464u);
    in->radio_min[0] = rf(P + 0x1448u); in->radio_reach[0] = rf(P + 0x144Cu);
    in->radio_min[1] = rf(P + 0x1458u); in->radio_reach[1] = rf(P + 0x145Cu);
    const uint32_t tgt = in->forget_target ? 0u : in->target;
    if (tgt) in->target_pos = frame_pos(tgt + 0x30u);
    const uint32_t list = r32(G_ENEMIES);
    if (!list) return 1;
    uint32_t n = r32(list + 8u);
    if (n > PMC_MAX_ENEMIES) { st.over++; n = PMC_MAX_ENEMIES; }   /* cannot happen: the list holds 8 */
    const uint32_t gp = r32(G_PLAYER);
    for (uint32_t i = 0; i < n; i++) {
        pmc_enemy *e = &in->en[i];
        const uint32_t E = r32(list + 0xCu + 4u * i), C = E + 0x30u;
        memset(e, 0, sizeof *e);
        e->e = E;
        if (!alive_known(C, &e->alive) || !needs_sight_known(E, &e->needs_sight)) return 0;
        e->targetable = r8(E + 0x2BE3u);
        e->hp = rf(C + 0xB6Cu);
        e->pos = frame_pos(C);
        const uint32_t M = r32(E);
        e->body = rv(M + 0x30u); e->axis = rv(M);
        e->off = rv(E + 0x10u);
        e->slide = gp ? rf(E + 0x28u) : 0.0f;
    }
    in->n = n;
    return 1;
}

static int seg_clear(uint32_t world, pmc_v3 a, pmc_v3 b, void *u){
    (void)u;
    const float p0[3] = { a.x, a.y, a.z }, p1[3] = { b.x, b.y, b.z };
    float q[3], nn[3];
    return sho_wcol_segment_host(world, p0, p1, q, nn) == 0;   /* the mesh is checked current before the items run */
}
typedef struct { const pmc_in *in; } sight_ctx;
static void sight_job(void *ctx, unsigned i){
    const pmc_in *in = ((sight_ctx *)ctx)->in;
    pmc_sight_item(in, (pmc_enemy *)&in->en[i], seg_clear, NULL);
}

/* ---- serial part (game thread) ---- */
static void pmc_apply_target(uint32_t P, const pmc_out *o){
    if (o->forget_done) psp_write8(P + 0x177Eu, 0);
    psp_write_f32(P + 0x1468u, o->nearest_dist);
    psp_write_f32(P + 0x146Cu, o->target_dist);
    psp_write32(P + 0x1470u, o->nearest);
    psp_write32(P + 0x1474u, o->target);
}
static void apply_heart(uint32_t P, const pmc_in *in, const pmc_out *o){
    psp_write_f32(P + 0x19F4u, o->hb_timer);
    if (in->hp / in->hp_max < 1.0f) {
        psp_write_f32(P + 0x19F8u, o->hb_dub_at);
        psp_write_f32(P + 0x19FCu, o->hb_lub); psp_write_f32(P + 0x1A00u, o->hb_dub);
        if (o->msgs & PMC_MSG_LUB) pmc2_post(G_MSG_LUB);
        if (o->msgs & PMC_MSG_DUB) pmc2_post(G_MSG_DUB);
    }
    psp_write32(G_RUMBLE, (uint32_t)o->rumble);            /* 088E7F50 */
    int32_t c = (int32_t)r32(G_RUMBLE_CLAMP);
    if (c < 0) psp_write32(G_RUMBLE_CLAMP, 0); else if (c > 0xFF) psp_write32(G_RUMBLE_CLAMP, 0xFFu);
}

static void perf(void){
    static uint64_t next;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now < next) return;
    next = now + 10000000u;
    fprintf(stderr, "PERF PLAYER_MC target=%llu heart=%llu radio=%llu nomesh=%llu over=%llu sight=%llu jobs=%llu us=%llu\n",
            (unsigned long long)st.target, (unsigned long long)st.heart, (unsigned long long)st.radio, (unsigned long long)st.nomesh, (unsigned long long)st.over,
            (unsigned long long)st.sight_asked, (unsigned long long)st.jobs, (unsigned long long)st.us);
}

static pmc_in g_in;   /* game thread only */

static int seg_boundary(uint32_t world, pmc_v3 a, pmc_v3 b, void *u){
    (void)u;
    const float p0[3] = { a.x, a.y, a.z }, p1[3] = { b.x, b.y, b.z };
    return pmc2_b_segment_clear(world, p0, p1);
}

/* 08835504 */
void pmc_target_update(uint32_t P){
    perf();
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    (void)pmc_gather(P, 0.0f, &g_in);
    int native_mesh = 1;
    if (g_in.world) {   /* the native mesh answers every item, or the collision subsystem's query answers them all */
        const float z[3] = { 0, 0, 0 }; float q[3], nn[3];
        native_mesh = sho_wcol_segment_host && sho_wcol_segment_host(g_in.world, z, z, q, nn) >= 0;
    }
    if (native_mesh) {
        unsigned asks = 0;
        for (unsigned i = 0; i < g_in.n; i++) { const pmc_enemy *e = &g_in.en[i]; asks += e->alive && e->targetable && e->needs_sight; }
        sight_ctx ctx = { &g_in };
        if (asks >= SIGHT_JOBS_MIN) { sho_jobs_run(sight_job, &ctx, g_in.n); st.jobs++; }
        else for (unsigned i = 0; i < g_in.n; i++) sight_job(&ctx, i);
    } else {
        st.nomesh++;
        for (unsigned i = 0; i < g_in.n; i++) pmc_sight_item(&g_in, &g_in.en[i], seg_boundary, NULL);
    }
    for (unsigned i = 0; i < g_in.n; i++) st.sight_asked += g_in.en[i].clear >= 0;
    pmc_out o;
    pmc_target_choose(&g_in, &o);
    pmc_apply_target(P, &o);
    st.target++;
    st.us += sceKernelGetProcessTimeWide() - t0;
}

/* 08833A64 */
void pmc_heart_update(uint32_t P, float dt){
    pmc_in *in = &g_in;
    memset(in, 0, offsetof(pmc_in, en));
    in->dt = dt;
    in->hp = rf(P + 0xB6Cu); in->hp_max = rf(P + 0xB68u);
    in->hb_rate_lo = rf(P + 0x19DCu); in->hb_rate_hi = rf(P + 0x19E0u);
    in->hb_timer = rf(P + 0x19F4u); in->hb_dub_at = rf(P + 0x19F8u);
    in->hb_lub = rf(P + 0x19FCu); in->hb_dub = rf(P + 0x1A00u);
    in->hb_low = rf(P + 0x1A04u); in->hb_decay = rf(P + 0x1A08u); in->hb_rumble = rf(P + 0x1A0Cu);
    in->hb_gap = rf(G_HB_GAP);
    pmc_out o;
    pmc_heartbeat(in, &o);
    apply_heart(P, in, &o);
    st.heart++;
}

/* 08833528 */
void pmc_radio_update(uint32_t P, float dt){
    pmc_in *in = &g_in;
    in->radio_on = r8(P + 0x1464u);
    in->radio_min[0] = rf(P + 0x1448u); in->radio_reach[0] = rf(P + 0x144Cu);
    in->radio_min[1] = rf(P + 0x1458u); in->radio_reach[1] = rf(P + 0x145Cu);
    pmc_out o;
    pmc_radio(in, rf(P + 0x1468u), &o);
    pmc2_radio_channel(P, P + 0x1444u, o.radio[0], dt);
    pmc2_radio_channel(P, P + 0x1454u, o.radio[1], dt);
    st.radio++;
}

/* guest-ABI wrappers (the game's 08835CE4 calls these when player_mc2 is off; no other callers) */
void psp_func_08835504(void){ pmc_target_update(r_a0); sho_prof_fn = 0x08835504u; }
void psp_func_08833A64(void){ pmc_heart_update(r_a0, psp_cpu.f[12]); sho_prof_fn = 0x08833A64u; }
void psp_func_08833528(void){ pmc_radio_update(r_a0, psp_cpu.f[12]); sho_prof_fn = 0x08833528u; }
