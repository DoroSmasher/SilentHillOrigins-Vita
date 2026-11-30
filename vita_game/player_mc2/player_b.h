/* player_b: PLAYER TICK part B as plain Vita C (mc round 2, 2026-11-20).
 *
 * Three subtrees of the player's state update 088379D4, ported from REA (semantic, no psp_cpu,
 * no psp_func_* / psp_dispatch in the per-frame path). Part A (the rest of 08835CE4 / 088379D4)
 * calls them in the game's order:
 *     player_b_finisher_target(C);          08831494   (088379D4 tail, first)
 *     player_b_weapon_hit(C + 0x1600, dt);  0884FE78   (second)
 *     ... 08834200, 08833738, two flag-registry writes (part A) ...
 *     player_b_char_step(C, dt);            08826FEC   (last)
 * Arguments: C = the player's character object (guest address, *(08D8BF40+0x14)); its class must
 * be the player's (vtable C+0x3C == PLAYER_B_VTABLE, player_b_is_player() says so: every method
 * the three bodies reach through C's vtable is resolved to the player's own method); dt = the
 * tick's seconds (the message's float, f12 in the game). W = C+0x1600, the player's weapon-piece
 * record (held weapon clump +8, flying flag +0x150, broken pieces +0x20, capsules +0x14).
 *
 * What each does (REA addresses; details in player_b.c):
 *  08826FEC character step: grab-start check (state "GrabStart"), grab-align counter, delayed hit
 *    (0882F538 damage / death state), body capsules (088087F8 -> svc_capsules_step) and their
 *    attack-window groups (0882257C/088A5220 window, 0880864C groups), clip clocks, animation
 *    graph inputs (named flag registry 088A5454 / 088A54C8 / 088A553C), locomotion 08825FC4
 *    (state locomotion, gravity, root motion, knockback, clamp, body enable, wall trail and ground
 *    probe on the level mesh, wall slide, body velocity), facing / teleport (08822EF0), the frame's
 *    axes or clip-driven rotation (08991DA0) / placement (08821098), graph inputs, the state's
 *    timed attachment event (08822FEC), material (morph) animation 0880A844 / 089485BC.
 *  0884FE78 weapon pieces: fade-out of a broken weapon's pieces (velocities, gravity, alpha
 *    088E1A8C, light colour), their removal at 0.5 s; the thrown weapon's flight (0884FA48: gravity,
 *    level-mesh hit or water-volume crossing 0883F448, the break 0884F758 into pieces, the light
 *    attach 0884F624); the weapon's collision capsules (088087F8).
 *  08831494 finisher target: the nearest stunned, finishable enemy in range and in front
 *    (C+0x1478, graph flag C+0x154C).
 *
 * Guest calls left (each one call, only on events, never on the per-frame path; see player_b.c
 * "boundaries"): message bus 0890D978 (svc_msg_post), RwFrameCreate 089769E8 / RwFrameDestroy
 * 08976AD0 and RpWorldRemoveLight 088823F0 (RenderWare free lists and plugin constructors /
 * destructors), material-animation teardown 0880A52C (RenderWare geometry lock / unlock and
 * resource free), the timed attachment event (player vtable +0x374 = 088329DC: effects manager),
 * the scripted-character contact update (player vtable +0x35C = 08832878: only with C+0xC0E).
 *
 * Threading: everything here writes the player's own objects and a few shared RenderWare lists
 * (dirty frames 08CF8634+0xBC, broadphase boxes, the world's light lists). It runs on the game
 * thread inside the player's tick, in the order above; nothing else touches the player then. */
#ifndef PLAYER_B_H
#define PLAYER_B_H
#include <stdint.h>

#define PLAYER_B_VTABLE 0x08CFBA00u   /* Travis (the player) character class */

int player_b_is_player(uint32_t C);              /* C+0x3C == PLAYER_B_VTABLE */
void player_b_char_step(uint32_t C, float dt);   /* 08826FEC(dt, C) for the player */
void player_b_weapon_hit(uint32_t W, float dt);  /* 0884FE78(dt, W), W = C+0x1600 */
void player_b_finisher_target(uint32_t C);       /* 08831494(C) */

typedef struct {
    uint64_t steps, finisher, weapon;
    uint64_t moves, probes, probe_nomesh, trail_drops, slides, scripted, teleports, rotate, place;
    uint64_t delayed_hits, deaths, align_ticks, caps, caps_mask, mat_anim, mat_loops, mat_stop, att_events;
    uint64_t fade_ticks, fade_ends, flights, breaks, light_attach;
    uint64_t unreachable;     /* grab start / grab align with a partner: never for the player (see .c) */
    uint64_t boundary;        /* guest calls made at the boundaries listed above */
    uint64_t unmapped;        /* a required guest scratch block missing (boundary skipped) */
} player_b_stats_t;
extern player_b_stats_t player_b_stats;
#endif
