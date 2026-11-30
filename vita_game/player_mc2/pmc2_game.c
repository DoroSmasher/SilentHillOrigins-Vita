/* player_mc2 game side (Vita): the entry from the game's message bus and the boundaries.
 *
 * Entry: psp_func_08835CE4 (build.py renames the generated one to native_reference_08835CE4). The bus
 * calls it with a0 = the player (this), a1 = the message block {id, arg}. Per-frame messages (tick,
 * paused tick, post tick, GetPlayer, heartbeat lub / dub) run natively (pmc2_message); any other
 * message is an event (grab, weapon break, save / load, cutscene start / end ...) and runs the game's
 * handler (counted: events_game). SHO_PLAYER_MC2=0 at run time sends every message to the game's
 * handler (same-build A/B).
 *
 * Boundaries (each one guest call into another subsystem; the only guest calls player_mc2 makes):
 *   audio system: sound manager *089EE18C 0880F118 play, 0880F46C follow, 0880F2BC stop, 0880F740
 *     volume, 0880E50C find voice;
 *   messages: all sends go through vita_game/msgbus (native 0890D978); listeners without a native
 *     entry there are msgbus's own boundary calls. player_mc2 registers its two listeners as plain C
 *     (sho_msgbus_register_native): the player 08835CE4 and the virtual controller 08899E5C;
 *   events: the game's 08835CE4 for non-per-frame messages; the player's life-state hooks (vtable
 *     0x2FC/0x30C/0x314/0x324/0x32C/0x33C) and the spawning / dying updates (0x304 / 0x334);
 *   cutscene system: 0888731C one-time init (before its first use only);
 *   physics capsules: 08809314 (post tick, C+0xC00 with +0x1C set);
 *   RenderWare: 08964BB4 RpWorldRemoveAtomic (gun model leaving the world);
 *   inventory: 08896A18 / 08896B38 / 08896C98 weapon cycle, 08897324 equip (on button presses);
 *   points of interest: 0888F15C choice (player_native.c, native body behind a guest-ABI entry),
 *     0888F630 use, 0888FEB0 release, the interaction object's +0x54 method (on use / release);
 *   action map 088B5214 (grab struggle end);
 *   level collision 0892DA48 (only when world_collision.inc has no mesh for the world).
 * The animation engine (anim_vita.c sho_anim_*, anim_mc amc_*) and services_mc (svc_*) are native C. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include <psp2/kernel/processmgr.h>
#include "player_mc2.h"
#include "pmc2_int.h"
#include "../anim_mc/anim_mc.h"
#include "../services_mc/services_mc.h"
#include "../msgbus/msgbus.h"

#define r_a0 psp_cpu.r[4]
#define r_a1 psp_cpu.r[5]
#define r_a2 psp_cpu.r[6]
#define r_a3 psp_cpu.r[7]
#define r_v0 psp_cpu.r[2]
#define r_sp psp_cpu.r[29]
#define r_ra psp_cpu.r[31]
#define G_SNDMGR 0x089EE18Cu

extern volatile uint32_t sho_prof_fn;
void native_reference_08835CE4(void);
void psp_func_0880F118(void), psp_func_0880F46C(void), psp_func_0880F2BC(void), psp_func_0880F740(void), psp_func_0880E50C(void);
void psp_func_0888731C(void), psp_func_08809314(void), psp_func_08964BB4(void);
void psp_func_08896A18(void), psp_func_08896B38(void), psp_func_08896C98(void), psp_func_08897324(void), psp_func_088969C4(void);
void psp_func_0888F15C(void), psp_func_0888F630(void), psp_func_0888FEB0(void), psp_func_088B5214(void), psp_func_0892DA48(void);
void psp_func_0882EB24(void), psp_func_0882F1C0(void), psp_func_08823174(void), psp_func_08823258(void), psp_func_0882EBF0(void);
void psp_func_0882EC9C(void), psp_func_0882ED6C(void), psp_func_0882F4D0(void);
void sho_anim_clip_start(uint32_t interp, uint32_t anim);
void sho_anim_pose(uint32_t hierarchy);

/* ---- one guest call ---- */
typedef struct { uint32_t sp, ra, pc; } gsave;
static inline gsave g_enter(uint32_t frame_bytes){ gsave s = { r_sp, r_ra, psp_cpu.pc }; r_sp = (r_sp - frame_bytes) & ~15u; return s; }
static inline void g_leave(gsave s){ r_sp = s.sp; r_ra = s.ra; psp_cpu.pc = s.pc; }
static inline void g_call(void (*fn)(void), uint32_t return_pc){ r_ra = return_pc; psp_cpu.pc = return_pc - 4u; fn(); sho_prof_fn = 0x08835CE4u; }

volatile int sho_pmc2_on = -1;   /* vrw188k: the debug menu's PLAYER NATIVE switches it in place */
static int enabled(void){
    if (sho_pmc2_on < 0) { const char *e = getenv("SHO_PLAYER_MC2"); sho_pmc2_on = !(e && e[0] == '0'); }
    return sho_pmc2_on;
}
static void perf(void){
    static uint64_t next;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now < next) return;
    next = now + 10000000u;
    const pmc2_stats_t *s = &pmc2_stats;
    fprintf(stderr, "PERF PLAYER_MC2 on=%d ticks=%llu paused=%llu post=%llu getp=%llu heart=%llu updates=%llu steps=%llu sends=%llu "
            "vctrl=%llu graph_new=%llu sounds=%llu snd_b=%llu inv_b=%llu poi_b=%llu life_b=%llu "
            "events=%llu ammo=%llu aim=%llu struggle=%llu\n", sho_pmc2_on,
            (unsigned long long)s->ticks, (unsigned long long)s->paused, (unsigned long long)s->post, (unsigned long long)s->get_player,
            (unsigned long long)s->heart_msgs, (unsigned long long)s->updates, (unsigned long long)s->steps, (unsigned long long)s->sends,
            (unsigned long long)s->answers_vctrl,
            (unsigned long long)s->graph_new, (unsigned long long)s->sounds, (unsigned long long)s->snd_boundary, (unsigned long long)s->inv_boundary,
            (unsigned long long)s->poi_boundary, (unsigned long long)s->life_hooks, (unsigned long long)s->events_game,
            (unsigned long long)s->ammo_lookups, (unsigned long long)s->aim_blends, (unsigned long long)s->struggle);
}

/* ---- entry ---- */
static void player_on_message(uint32_t C, uint32_t blk);
static void register_listeners(void){
    static int done;
    if (done) return;
    done = 1;
    sho_msgbus_register_native(0x08835CE4u, player_on_message);
    sho_msgbus_register_native(0x08899E5Cu, pmc2_vctrl_on_message);
}
static void player_on_message(uint32_t C, uint32_t blk){
    perf();
    register_listeners();
    sho_prof_fn = 0x08835CE4u;
    if (enabled()) {
        const uint32_t id = psp_read32(blk), arg = psp_read32(blk + 4u);
        uint32_t ans = arg;
        if (pmc2_message(C, blk, id, arg, &ans)) {
            if (ans != arg) psp_write32(blk + 4u, ans);
            sho_prof_fn = 0x08835CE4u;
            return;
        }
    }
    pmc2_stats.events_game++;
    const gsave s = g_enter(16u);
    r_a0 = C; r_a1 = blk;
    native_reference_08835CE4();
    sho_prof_fn = 0x08835CE4u;
    g_leave(s);
}
void psp_func_08835CE4(void){ player_on_message(r_a0, r_a1); }   /* the guest bus or a direct guest call */

/* ---- audio system ---- */
static void snd(void (*fn)(void), uint32_t ret, uint32_t sound, uint32_t emitter, uint32_t pos, float vol){
    pmc2_stats.snd_boundary++;
    const gsave s = g_enter(16u);
    r_a0 = psp_read32(G_SNDMGR); r_a1 = sound; r_a2 = emitter; r_a3 = pos; psp_cpu.f[12] = vol;
    g_call(fn, ret);
    g_leave(s);
}
void pmc2_b_snd_play(uint32_t sound, uint32_t emitter, uint32_t pos){ snd(psp_func_0880F118, 0x088103D8u, sound, emitter, pos, 0.0f); }
void pmc2_b_snd_follow(uint32_t sound, uint32_t emitter, uint32_t pos){ snd(psp_func_0880F46C, 0x08810424u, sound, emitter, pos, 0.0f); }
void pmc2_b_snd_stop(uint32_t sound, uint32_t emitter){ snd(psp_func_0880F2BC, 0x08810400u, sound, emitter, 0u, 0.0f); }
void pmc2_b_snd_volume(uint32_t sound, uint32_t emitter, float vol){ snd(psp_func_0880F740, 0x0881046Cu, sound, emitter, 0u, vol); }
/* 08810478 / 088104D8: the voice query record {0, sound, emitter, 0, 0, 1.0, 0, 1.0, 0, 0, u8 0} */
uint32_t pmc2_b_snd_voice(uint32_t sound, uint32_t emitter){
    pmc2_stats.snd_boundary++;
    const gsave s = g_enter(64u);
    const uint32_t q = r_sp + 16u;
    static const uint32_t rec[11] = { 0u, 0u, 0u, 0u, 0u, 0x3F800000u, 0u, 0x3F800000u, 0u, 0u, 0u };
    for (unsigned i = 0; i < 11u; i++) psp_write32(q + 4u * i, rec[i]);
    psp_write32(q + 4u, sound); psp_write32(q + 8u, emitter);
    r_a0 = psp_read32(G_SNDMGR); r_a1 = q;
    g_call(psp_func_0880E50C, 0x088104A8u);
    const uint32_t v = r_v0;
    g_leave(s);
    return v;
}

/* ---- messages: vita_game/msgbus ---- */
/* the weapon-switch posts carry the address of a stack word ({msg, &result}) */
void pmc2_b_send_ref(uint32_t handle, uint32_t value){
    pmc2_stats.sends++;
    const gsave s = g_enter(16u);
    psp_write32(r_sp, value);
    (void)sho_msg_send(handle, r_sp);
    g_leave(s);
}

/* ---- events / rare paths ---- */
void pmc2_b_life_hook(uint32_t C, uint32_t slot, float dt){
    pmc2_stats.life_hooks++;
    void (*fn)(void) = 0;
    switch (slot) {   /* the player class 08CFBA00, read from the executable (all with this offset 0) */
    case 0x2FCu: fn = psp_func_08823174; break;
    case 0x304u: fn = psp_func_0882EB24; break;
    case 0x30Cu: fn = psp_func_08823258; break;
    case 0x314u: fn = psp_func_0882EBF0; break;
    case 0x324u: fn = psp_func_0882EC9C; break;
    case 0x32Cu: fn = psp_func_0882ED6C; break;
    case 0x334u: fn = psp_func_0882F1C0; break;
    case 0x33Cu: fn = psp_func_0882F4D0; break;
    default: return;
    }
    const gsave s = g_enter(16u);
    r_a0 = C; r_a1 = 1u; psp_cpu.f[12] = dt;   /* 0x2FC takes (C, 1); the updates take (dt, C) */
    g_call(fn, 0x08826EA0u);
    g_leave(s);
}
void pmc2_b_igc_init(void){ const gsave s = g_enter(16u); g_call(psp_func_0888731C, 0x0888797Cu); g_leave(s); }
void pmc2_b_capsules_post(uint32_t C){   /* 08822D0C */
    const uint32_t caps = psp_read32(C + 0xC00u);
    if (!caps || !psp_read8(caps + 0x1Cu)) return;
    const gsave s = g_enter(16u);
    r_a0 = caps;
    g_call(psp_func_08809314, 0x08822D34u);
    g_leave(s);
}
void pmc2_b_world_remove_atomic(uint32_t world, uint32_t atomic){
    const gsave s = g_enter(16u);
    r_a0 = world; r_a1 = atomic;
    g_call(psp_func_08964BB4, 0x08882414u);
    g_leave(s);
}
uint32_t pmc2_b_inv_call(uint32_t fn, uint32_t inv){
    pmc2_stats.inv_boundary++;
    void (*f)(void) = fn == 0x08896A18u ? psp_func_08896A18 : fn == 0x08896B38u ? psp_func_08896B38 :
                      fn == 0x08896C98u ? psp_func_08896C98 : fn == 0x08897324u ? psp_func_08897324 : 0;
    if (!f) return 0;
    const gsave s = g_enter(16u);
    r_a0 = inv;
    g_call(f, 0x08834060u);
    const uint32_t v = r_v0;
    g_leave(s);
    return v;
}
void pmc2_b_poi_choose(uint32_t mgr, const float from[3], const float facing[3]){
    pmc2_stats.poi_boundary++;
    const gsave s = g_enter(48u);
    const uint32_t a = r_sp + 16u, b = r_sp + 32u;
    for (unsigned i = 0; i < 3u; i++) { psp_write_f32(a + 4u * i, from[i]); psp_write_f32(b + 4u * i, facing[i]); }
    r_a0 = mgr; r_a1 = a; r_a2 = b;
    g_call(psp_func_0888F15C, 0x088381D0u);
    g_leave(s);
}
void pmc2_b_poi_use(uint32_t mgr, uint32_t C, int which){
    pmc2_stats.poi_boundary++;
    const gsave s = g_enter(16u);
    r_a0 = mgr; r_a1 = C; r_a2 = (uint32_t)(which & 0xFF);
    g_call(psp_func_0888F630, 0x0883820Cu);
    g_leave(s);
}
void pmc2_b_poi_release(uint32_t poi, uint32_t C){
    pmc2_stats.poi_boundary++;
    const gsave s = g_enter(16u);
    r_a0 = poi; r_a1 = C;
    g_call(psp_func_0888FEB0, 0x08833F78u);
    g_leave(s);
}
void pmc2_b_interact_end(uint32_t obj, uint32_t C, uint8_t which){
    pmc2_stats.poi_boundary++;
    const uint32_t vt = psp_read32(obj + 0x2Cu);
    const gsave s = g_enter(16u);
    r_a0 = obj + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x50u); r_a1 = C; r_a2 = which;
    r_ra = 0x08830B9Cu;
    psp_dispatch(psp_read32(vt + 0x54u));   /* the object's own class (doors, items ...) */
    sho_prof_fn = 0x08835CE4u;
    g_leave(s);
}
void pmc2_b_actionmap(uint32_t fn, uint32_t map, uint32_t a1){
    if (fn != 0x088B5214u) return;
    const gsave s = g_enter(16u);
    r_a0 = map; r_a1 = a1; r_a2 = 0;
    g_call(psp_func_088B5214, 0x0880C150u);
    g_leave(s);
}
int pmc2_b_segment_clear(uint32_t world, const float from[3], const float to[3]){
    const gsave s = g_enter(96u);
    const uint32_t a = r_sp + 16u, b = r_sp + 32u, out = r_sp + 48u;
    for (unsigned i = 0; i < 3u; i++) { psp_write_f32(a + 4u * i, from[i]); psp_write_f32(b + 4u * i, to[i]); }
    r_a0 = world; r_a1 = a; r_a2 = b; r_a3 = out;
    g_call(psp_func_0892DA48, 0x0888ED50u);
    const int hit = r_v0 != 0;
    g_leave(s);
    return !hit;
}

/* ---- native neighbours ---- */
void pmc2_b_clip_start(uint32_t interp, uint32_t anim){ sho_anim_clip_start(interp, anim); }
void pmc2_b_seek(uint32_t interp, float t){ amc_seek(interp, t); }
void pmc2_b_blend(float t, uint32_t out, uint32_t from, uint32_t to){ amc_blend_layers(t, out, from, to); }
void pmc2_b_pose(uint32_t hierarchy){ sho_anim_pose(hierarchy); }
void pmc2_b_anim_tick(uint32_t C, uint32_t blk){ if (blk) amc_tick(C, blk); }
void pmc2_b_body_glow(uint32_t C){ svc_char_body_glow(C, 0); }
void pmc2_b_force_fields(uint32_t fields, uint32_t pos){ svc_force_fields(fields, pos); }
void pmc2_b_attached_follow(uint32_t C, float dt){ svc_char_attached_follow(C, dt); }
