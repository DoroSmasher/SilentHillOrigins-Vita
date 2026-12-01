/* player_mc2 (round 2, 2026-11-20): the player's per-frame tick as native Vita C — part A.
 *
 * Per frame the message bus 0890D978 delivers iMsgRunningTick (and iMsgRunningPostTick, or
 * iMsgPausedTick when paused) to the player's handler 08835CE4. What runs (REA pseudocode, the
 * player class vtable 08CFBA00 read from the executable):
 *   08835CE4  tick / paused tick: 08887974 (cutscene running? 0888731C), the IGCActive query
 *             (*08D8B2D0), then heartbeat 08833A64, target choice 08835504, radio 08833528
 *             (player_mc, round 1, now plain C here: pmc_*_update);
 *             088249E0 base: 088048FC (anim_mc amc_tick: attached component + animation advance),
 *             on tick vtable +0x2F4 = 08830DC0 -> 08826D94 (life-state step, player part here),
 *             on post tick with C+0xC00: 08822D0C;
 *             back in 08835CE4 on tick: play-time statistics 7 / 8 (08884B64 / 088850CC), the
 *             fall-out-of-world kill (vtable +0x36C = 0882F538 when y < -750).
 *   08826D94  (player): life-state change hooks, the state's update — alive (2): vtable +0x31C =
 *             088379D4 — then force fields 08843980 and the attached shadow 088235FC (services_mc).
 *   088379D4  the state update (see pmc2_tick.c for the step list), ending in part B's character
 *             step 08826FEC.
 *
 * Native here: the bodies of 08835CE4 (per-frame messages + heartbeat lub/dub), 088249E0 (tick,
 * post tick, GetPlayer), 08826D94 (player), 088379D4 and its non-B callees: 0883E200, 0883E290,
 * 0883E254, 0883E1D0, 0883E29C, 08884B64, 088850CC, 08813224, 08850834 (+0895AFEC, 08850BD8,
 * 088DEAD4), 08839BAC (+08964C10, 0897C2F0), 08839C9C (+08805708 name search, 0888ED54, acosf),
 * 08839BF8 (+08805878, 08805E5C, 08945A20, 08806100), 08810408 / 088103BC / 088103E4 / 08810454 /
 * 08810478 / 088104D8 (game side of the sounds), 08833394 (radio channel), 0882EF70, 0886E804,
 * 0882EFB4 (+088E7FE8, 088EA06C, cosf/powf), 088858B0, 088308A8, 088A5454 / 088A54C8 /
 * 088A553C / 088A55B4 / 088A5314 / 088A53A4 (animation-graph parameters), 0889BD24 / 0889BDC4
 * (name hash / compare), 08895B90 (+08895780, 088956F4, 08894074 lookup: "<item>Ammo"),
 * 0880C410 / 0880C2A4 / 0880C1D4 (+0880BED0, 0880C074), 08830F74, 08836B1C (+08822DC4,
 * 08830ED4, 08996234), 08830AA0, 08833EE0, 088372FC, 089961E8, vtable 0x2D4 / 0x2C4 / 0x114 /
 * 0x1FC / 0x22C / 0x1E4 targets of the player class (08830E18, 08830E44, 08831ACC, 0882D938,
 * 08830050 + 0882257C + 088A5220, 0882F850 + 088224A8 + 088A52C8), 08834200 (+08833FC4),
 * 08833738 (+0883369C, 088336AC, 0883370C, 08831ADC, 088A50FC, 088A5178), 08823100, the
 * message-bus walk of 0890D978 for the listeners below.
 *
 * Messages: one bus, vita_game/msgbus (native 0890D978). The player's 18 pad-action queries
 * ("return RwReal" messages bound by name from the player's data, handles C+0x156C + 8 i) are answered
 * by the only "return RwReal" subscribers the executable has (0890E3C0 callers): 08898748 (the pad,
 * handler 088990FC: player_native.c sho_pad_on_message, a msgbus built-in) and 08899A04 / 08899C98 (the
 * virtual controller, vtable 08D01950, handler 08899E5C: pmc2_vctrl_on_message here). The player's own
 * handler 08835CE4 is registered too, so the heartbeat lub / dub reach it as plain C.
 *
 * Boundaries (other subsystems; pmc2_b_*, bound in pmc2_game.c on the Vita, by fakes in tests). */
#ifndef PLAYER_MC2_H
#define PLAYER_MC2_H
#include <stdint.h>

/* ---- native entry points ---- */
/* 08835CE4 for the per-frame messages (tick, paused tick, post tick, GetPlayer, heartbeat
 * lub / dub). Returns 0 for any other message (events: the caller runs the game's handler). */
int  pmc2_message(uint32_t C, uint32_t blk, uint32_t msg_id, uint32_t msg_arg, uint32_t *answer);   /* blk: the guest block, 0 from the native bus */
void pmc2_state_update(uint32_t C, float dt);                 /* 088379D4 */
void pmc2_char_step(uint32_t C, float dt);                    /* 08826D94 for the player */
/* msgbus native listeners (registered by pmc2_game.c): pair = guest {message, data} */
void pmc2_vctrl_on_message(uint32_t vc, uint32_t pair);   /* 08899E5C */
/* 08833394: one radio channel (C+0x1444 / C+0x1454) toward `target` loudness. */
void pmc2_radio_channel(uint32_t C, uint32_t chan, float target, float dt);
/* animation graph parameters (graph = C + 0x2B8; slot = {name hash key, cached record}) */
void pmc2_graph_bool(uint32_t graph, uint32_t slot, int v);   /* 088A5454 */
void pmc2_graph_int(uint32_t graph, uint32_t slot, uint32_t v); /* 088A54C8 */
void pmc2_graph_float(uint32_t graph, uint32_t slot, float v);/* 088A553C */

/* ---- boundaries ---- */
/* sound manager *089EE18C (audio system) */
void pmc2_b_snd_play(uint32_t sound, uint32_t emitter, uint32_t pos);    /* 0880F118 */
void pmc2_b_snd_follow(uint32_t sound, uint32_t emitter, uint32_t pos);  /* 0880F46C */
void pmc2_b_snd_stop(uint32_t sound, uint32_t emitter);                  /* 0880F2BC */
void pmc2_b_snd_volume(uint32_t sound, uint32_t emitter, float vol);     /* 0880F740 */
uint32_t pmc2_b_snd_voice(uint32_t sound, uint32_t emitter);             /* 0880E50C: the playing voice or 0 */
/* a send whose data is the address of a word (the game's stack): msgbus send with a guest word */
void pmc2_b_send_ref(uint32_t handle, uint32_t value);
/* the game's handler for event messages (not per frame) and the player's life-state hooks */
void pmc2_b_life_hook(uint32_t C, uint32_t slot, float dt);              /* vtable slot of 08CFBA00 */
/* the cutscene system's one-time init (0888731C before its first use) */
void pmc2_b_igc_init(void);
/* RenderWare: remove an atomic from its world (08964BB4) */
void pmc2_b_world_remove_atomic(uint32_t world, uint32_t atomic);
/* inventory (*089EF6E0): weapon switch requests and the queries next to them */
uint32_t pmc2_b_inv_call(uint32_t fn, uint32_t inv);                     /* 08896A18 / 08896B38 / 08896C98 / 08897318 / 08897324 / 088969C4 */
/* points of interest manager *089EF660: choice (player_native.c 0888F15C), use (0888F630 ->
 * the point's class vtable +0x24), the interaction object's end (0888FEB0, +0x54 of its class) */
void pmc2_b_poi_choose(uint32_t mgr, const float from[3], const float facing[3]);
void pmc2_b_poi_use(uint32_t mgr, uint32_t C, int which);
void pmc2_b_poi_release(uint32_t poi, uint32_t C);                       /* 0888FEB0 */
void pmc2_b_interact_end(uint32_t obj, uint32_t C, uint8_t which);       /* obj vtable(+0x2C) +0x54 */
/* the action map *089EFEB0 (grab struggle): 088B68B4 (on), 088B5214 (0,0), 088B68E8 */
void pmc2_b_actionmap(uint32_t fn, uint32_t map, uint32_t a1);
/* level collision: segment clear? (0892DA48 when the native mesh cannot answer) */
int pmc2_b_segment_clear(uint32_t world, const float from[3], const float to[3]);
/* animation engine (anim_vita / anim_mc natives): start a clip, seek, blend, pose */
void pmc2_b_clip_start(uint32_t interp, uint32_t anim);                  /* 0894588C */
void pmc2_b_seek(uint32_t interp, float t);                              /* 08945C44 */
void pmc2_b_blend(float t, uint32_t out, uint32_t from, uint32_t to);    /* 08945C98 */
void pmc2_b_pose(uint32_t hierarchy);                                    /* 0894A5E4 */
/* services_mc / anim_mc natives (plain C on the Vita, fakes in tests) */
void pmc2_b_anim_tick(uint32_t C, uint32_t msg_block);                   /* 088048FC = amc_tick */
void pmc2_b_body_glow(uint32_t C);                                       /* 0899C0C0(shape, 0) + 0899D0D4(ref, 0.1) */
void pmc2_b_force_fields(uint32_t fields, uint32_t pos);                 /* 08843980 */
void pmc2_b_attached_follow(uint32_t C, float dt);                       /* 088235FC */
void pmc2_b_capsules_post(uint32_t C);                                   /* 08822D0C: 08809314 when C+0xC00 +0x1C */
/* round 1 parts (player_mc) */
void pmc_heart_update(uint32_t C, float dt);                             /* 08833A64 */
void pmc_target_update(uint32_t C);                                      /* 08835504 */
void pmc_radio_update(uint32_t C, float dt);                             /* 08833528 */

typedef struct {
    uint64_t ticks, paused, post, get_player, heart_msgs, updates, steps;
    uint64_t sends, answers_vctrl;
    uint64_t graph_new, sounds, snd_boundary, inv_boundary, poi_boundary, life_hooks, events_game;
    uint64_t ammo_lookups, aim_blends, struggle;
} pmc2_stats_t;
extern pmc2_stats_t pmc2_stats;
#endif
