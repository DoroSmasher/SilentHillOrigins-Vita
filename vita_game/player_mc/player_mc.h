/* player_mc: the player's per-frame "senses" as native Vita C (2026-11-20).
 *
 * What 08835CE4 (the player's message handler) does on iMsgRunningTick / iMsgPausedTick before it
 * hands the message to the character base (088249E0 -> state update 088379D4):
 *   08833A64  heartbeat: below full health a pulse at a rate between two tuning rates, a "lub" and a
 *             "dub" message per beat, and the pad rumble strength from the pulse (088E7F50).
 *   08835504  target choice: the nearest living, targetable monster (C+0x1468 distance, C+0x1470 who),
 *             the soft target (C+0x1474, kept while it stays in range and in sight), and the switch to
 *             the next monster on the left/right when the player asks for it (C+0x1A9D / C+0x1A9E).
 *   08833528  radio static: two loudness targets from the distance of the nearest monster; the sound
 *             objects themselves (08833394: emitter C+0x2B0) stay with the game.
 *
 * Split for the job system (vita_game/jobs/sho_jobs.h):
 *   1. pmc_gather (CPU0, game thread): one read-only snapshot of what these need (player fields, the
 *      enemy list with positions, sight points, flags, the class answers) into host structs.
 *   2. pmc_sight_item (any core, one item per monster): distance and line of sight. Reads only the
 *      snapshot and the host collision mesh; writes only its own pmc_enemy.
 *   3. pmc_target_choose / pmc_heartbeat / pmc_radio (pure, any core): the decisions, into pmc_out.
 *   4. pmc_apply (CPU0): player field writes, rumble word, then the serial part: the heartbeat messages
 *      (player_mc2's bus walk) and the radio sound updates (player_mc2 08833394; the sound manager is
 *      the audio system's boundary).
 * The pure parts (2, 3) take no guest memory at all: host tests feed them from *.shsim recordings. */
#ifndef PLAYER_MC_H
#define PLAYER_MC_H
#include <stdint.h>

#define PMC_MAX_ENEMIES 64u
#define PMC_FLT_MAX 3.4028235e+38f

typedef struct { float x, y, z; } pmc_v3;

/* One monster from the enemy list *089EFDA8 (+8 count, +0xC pointers E; C = E + 0x30). */
typedef struct {
    uint32_t e;              /* the monster (E), as the game names it in C+0x1470 / C+0x1474 */
    pmc_v3 pos;              /* C frame position: *(C+0x38) + 0x40 */
    pmc_v3 body, axis, off;  /* sight point source (0888ED54): matrix *(E+0) position (+0x30) and first
                                axis (+0), offset E+0x10, slide limit E+0x28 along the axis toward the player */
    float slide;
    float hp;                /* C+0xB6C */
    uint8_t alive;           /* class answer "alive": hp > 0 and life (C+0xEA4) < 3 */
    uint8_t targetable;      /* E+0x2BE3 */
    uint8_t needs_sight;     /* class answer (E+0x2C vtable +0xB4): 1 = must be in sight to be the target */
    /* filled by pmc_sight_item */
    float dist;              /* 3D distance player -> monster position */
    pmc_v3 sight;            /* the sight point + 0.1 up */
    int8_t clear;            /* line of sight eye -> sight point: 1 clear, 0 blocked, -1 not asked */
} pmc_enemy;

typedef struct {
    float dt;                /* the tick's dt (message +4 +8) */
    pmc_v3 pos;              /* player frame position */
    pmc_v3 eye;              /* pos + 1.6 up (0883E1D0 + 1.6) */
    pmc_v3 facing;           /* C+0x17A0 */
    float hp, hp_max;        /* C+0xB6C, C+0xB68 */
    uint32_t flags;          /* C+0xAF4 (4 = may switch targets, 0x2000 = no target) */
    uint32_t target;         /* C+0x1474 before this tick */
    pmc_v3 target_pos;       /* its frame position (read even when it left the list) */
    uint8_t forget_target;   /* C+0x177E: drop the target first */
    uint8_t switch_left, switch_right;   /* C+0x1A9D, C+0x1A9E */
    float range;             /* C+0x1854, or C+0x1858 with a reloadable gun (item +0x50 == 3) */
    uint32_t world;          /* level collision world (zone +0x78), 0 = none */
    /* heartbeat tuning and state (08833A64) */
    float hb_rate_lo, hb_rate_hi;        /* C+0x19DC, C+0x19E0: beats per minute at full / no health */
    float hb_timer, hb_dub_at;           /* C+0x19F4, C+0x19F8 */
    float hb_lub, hb_dub;                /* C+0x19FC, C+0x1A00: pulse phases 1 -> 0 */
    float hb_low, hb_decay, hb_rumble;   /* C+0x1A04, C+0x1A08, C+0x1A0C */
    float hb_gap;                        /* *089EE648: share of the beat before the "dub" */
    /* radio (08833528) */
    uint8_t radio_on;                    /* C+0x1464 */
    float radio_min[2], radio_reach[2];  /* C+0x1448 / C+0x144C, C+0x1458 / C+0x145C */
    unsigned n;
    pmc_enemy en[PMC_MAX_ENEMIES];
} pmc_in;

enum { PMC_MSG_LUB = 1u, PMC_MSG_DUB = 2u };

typedef struct {
    /* target choice */
    float nearest_dist;      /* C+0x1468 */
    uint32_t nearest;        /* C+0x1470 */
    float target_dist;       /* C+0x146C */
    uint32_t target;         /* C+0x1474 */
    uint8_t forget_done;     /* C+0x177E <- 0 */
    /* heartbeat */
    float hb_timer, hb_dub_at, hb_lub, hb_dub;
    int32_t rumble;          /* 088E7F50 argument */
    uint32_t msgs;           /* PMC_MSG_*: broadcasts to send, in this order (lub before dub) */
    /* radio loudness targets for the two channels */
    float radio[2];
} pmc_out;

/* Pure parts (no guest memory). */
void pmc_sight_item(const pmc_in *in, pmc_enemy *e,
                    int (*segment_clear)(uint32_t world, pmc_v3 from, pmc_v3 to, void *u), void *u);
void pmc_target_choose(const pmc_in *in, pmc_out *out);
void pmc_heartbeat(const pmc_in *in, pmc_out *out);
void pmc_radio(const pmc_in *in, float nearest_dist, pmc_out *out);
/* The three in the game's order (heartbeat, target, radio) once the sight items are done. */
void pmc_decide(const pmc_in *in, pmc_out *out);

/* Game side (player_mc_game.c, Vita only): snapshot (every class answer is known: see the .c);
 * plain C entries pmc_heart_update / pmc_target_update / pmc_radio_update (player_mc2.h). */
int pmc_gather(uint32_t player, float dt, pmc_in *in);
#endif
