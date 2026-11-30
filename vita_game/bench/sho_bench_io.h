/* Bench stand (S0-S2): the one boundary between the scenario executor
 * (vita_game/sho_bench.c) and the game.
 *
 * The executor never touches guest memory, guest functions or psp_* calls:
 * everything it needs from the game is one of the calls below. Today the
 * adapters (vita_game/sho_bench_io.c) call the game's own routines, as the
 * debug menu does (a debug-only tool); when a subsystem is native, its
 * adapter is repointed to the native subsystem and the executor does not
 * change. Host tests replace this whole file with a mock
 * (vita_game/tests/sho_bench_test.c) or run the real adapters over a fake
 * guest memory (vita_game/tests/sho_bench_io_test.c).
 *
 * This header lives in vita_game/bench/, outside the vita_game top-level
 * header glob that every native module's cache signature hashes (a header
 * there rebuilds ~140 modules): only native-sho_bench and
 * native-sho_bench_io depend on it (build.py adds it to their signature).
 *
 * Coordinates are the game's world units; positions are y-up, the ground is
 * the x/z plane. */
#ifndef SHO_BENCH_IO_H
#define SHO_BENCH_IO_H
#include <stdint.h>

/* ---- platform -------------------------------------------------------------- */
uint64_t bench_now_us(void);
/* Folder of run.txt (input) and of the logs (output). */
const char *bench_in_dir(void);    /* ux0:data/sho_native/bench */
const char *bench_out_dir(void);   /* ux0:data/sho_native/run (created) */
/* One text line to the boot log (stderr); no newline in `line`. */
void bench_log_line(const char *line);

/* ---- scene state, once per frame ------------------------------------------- */
typedef struct {
    int ready;        /* gameplay flow state 0x1B, managers present, loader queue empty, no FMV */
    int busy;         /* a debug-menu command is pending or its 5 s post-load guard runs */
    int loading;      /* zone manager has loader jobs */
    int cutscene;     /* in-game cutscene camera (IGC) or FMV */
    int fmv;          /* of those: an FMV movie (cutscene && !fmv = an in-engine cutscene) */
    int igc;          /* the game's own answer: an in-engine cutscene (CIGCTrigger) is playing */
    int menu;         /* the debug menu is open */
    int autorun;      /* the location auto-run (auto_run.inc) is active */
    uint32_t flow;    /* the flow state word, for logs */
} bench_scene;
void bench_scene_read(bench_scene *s);

/* ---- zones (the debug catalogue, gpu/debug_zones.inc, then the EXTRA page's
 * zone rows in debug.c: zones and entry filters the catalogue lacks) ---------- */
int bench_zone_count(void);
/* Index of the first entry whose zone is `zone` and whose group starts with
 * `group` (NULL/"" = any), else -1. */
int bench_zone_find(const char *zone, const char *group);
const char *bench_zone_name(int index);
const char *bench_zone_group(int index);
/* Retail preset entry of catalogue entry `index` (088F7014 through the debug
 * menu's command path, story defaults and map activation included).
 * 1 = queued, 0 = a command is already pending/busy. */
int bench_zone_enter(int index);
/* Name of the zone the game has active now ("" when none), whoever entered it. */
void bench_zone_active(char *out, int n);

/* ---- cheats (the game's CCheats table) -------------------------------------- */
#define BENCH_CHEAT_ONE_HIT_KILL 0
#define BENCH_CHEAT_INVINCIBLE   1
/* -1 not a toggle / not ready, else 0/1. */
int bench_cheat_get(int record);
/* Queue a toggle of `record` (the debug menu's command 10+record).
 * 1 = queued, 0 = busy. */
int bench_cheat_toggle(int record);

/* ---- random generators -------------------------------------------------------- */
/* Seed the libc rand, the RenderWare random table and restart the MT
 * generator at its fixed seed. */
void bench_seed(uint32_t seed);
uint32_t bench_rand_state(void);

/* ---- inventory ------------------------------------------------------------------ */
/* Give one item (inventory def name == instance name). `front`: head of its
 * list. 1 = given, 0 = no inventory. */
int bench_give(const char *item, int front);
/* Count field of the item (ammo rounds, uses), -1 when absent. */
int bench_item_count(const char *item);
/* Put the item in the player's hands (the inventory's own equip, as the item
 * menu does). 1 = it is the equipped item now, 0 = not in the inventory or
 * refused. Never un-equips (the game's equip toggles an item already held). */
int bench_equip(const char *item);
/* anim4: set the count field of an item (item +0x58: rounds, uses; a melee
 * weapon's uses left: 08895278 takes one per use and at < 1 sends
 * MsgWeaponBroken, whose player handler 08835CE4 enters WeaponBreak).
 * 1 = set, 0 = not in the inventory. */
int bench_item_set_count(const char *item, int count);
/* anim9b: the player class word 089EEA18 (0 Travis, 1 TravisWithAlessa: 08895088 refuses
 * every item while it is 1) and its write (sho_bench_io.c has the proof). */
int bench_player_class(void);
void bench_player_class_set(int cls);
/* anim9b: item +0x50 category, +0x54 type, +0x5C damage factor (0882F850); item NULL = the
 * equipped one (inv+0x54). 0 = no such item / empty hands (cat, type -1, dmg 1.0). */
int bench_item_info(const char *item, int *cat, int *type, float *dmg);
/* Name of the equipped item, "" when the hands are empty (fists). */
void bench_equipped(char *out, int n);
/* anim5: empty hands, the inventory's own call with no item (08895088(inv, 0):
 * inv+0x58 = the held item, inv+0x54 = 0; an item keeps its loaded rounds +0x64).
 * 1 = nothing held now. */
int bench_unequip(void);
/* anim8: a gun's loaded rounds (item +0x64; `magazine` gets +0x60), -1 = not in the inventory or
 * not a gun (+0x50 != 3). The game loads it only by its own reload: the PlayerReload clip event of
 * Travis's Reload state (08838E08 -> 088958B0: +0x64 += min(+0x60 - +0x64, ammo +0x58)), entered
 * from Combat_Idle_AllReleased (R held) by HasReloaded (D-pad down: player field 0x16 =
 * MSG_PAD_EQUIP -> controller field 8, +0x108, pad bit 0x40) -> Dummy -> (HasAmmo) Reload.
 * HasBullets = held +0x50 == 3 && +0x64 > 0 (088379D4). */
int bench_item_rounds(const char *item, int *magazine);

/* ---- story flags (DataTriggers) --------------------------------------------- */
/* -1 unknown, else the bool. */
int bench_flag_get(const char *name);
/* anim10: DataTriggers[name] = value as a DataTrigger object writes it (088702D0: 088F84F8,
 * 088F8004(root, "DataTriggers", 1), 088F7BB8(group, key, value)). 1 = written, -1 = no group. */
int bench_flag_set(const char *name, int value);

/* ---- game messages ---------------------------------------------------------------- */
/* By bench name: "aware" (MsgSetAllEnemiesAware), "pause_enemies"
 * (PauseEnemies). 1 = delivered to at least one listener, 0 = no listener,
 * -1 unknown name. */
int bench_send(const char *name);
/* Any game message by its own name, e.g. a cutscene's start relay
 * ("relayIGC25"): what the zone object that normally sends it would do.
 * 1 = delivered, 0 = nobody listens (other zone, object not created). */
int bench_message(const char *name);

/* ---- spawners and enemies ----------------------------------------------------- */
/* recycler: a CRecyclerSpawner (the streets' respawn-around-the-player
 * spawners; the only source of some types, e.g. CarrionMother), else a
 * CGenericSpawner (the designer's spawns). */
typedef struct { uint32_t id; char type[48]; int recycler; } bench_spawner;
/* Spawners of the active zone (generic and recycler), in the game's listener
 * order. A type can only be spawned where the zone has a spawner of it (the
 * spawner precaches its type's assets on ZonePreCache). */
int bench_spawners(bench_spawner *out, int max);
/* Queue one spawn of spawner `id` (the spawner class's own queue call); the
 * game creates it on one of its next updates, at the spawner's designer
 * placement. 1 = queued. */
int bench_spawn(uint32_t id);
/* Spawns queued and not yet created. */
int bench_spawn_pending(void);
/* life: the game's life state (0 new, 1 spawning, 2 alive, 3 dying, 4 gone);
 * alive = life 2. alert: 0/1 calm, 2/3 hunting. hidden: the monster's
 * "spawn without showing the body" flag (its body stays invisible). */
typedef struct { uint32_t id; float x, y, z; float health; int alive, life, alert, hidden; } bench_enemy;
/* Enemies registered with the AI (spawned and not dead). */
int bench_enemies(bench_enemy *out, int max);
/* vrw163: every enemy of the AI registry (as bench_enemies) gets health hp (E+0xB9C): the effects bench's immortal target */
void bench_enemies_set_health(float hp);
/* Move enemy `id` to (x,y,z) keeping its orientation; 1 = done (the position
 * reads back within 0.5), 0 = refused, -1 = not available in this build. */
int bench_enemy_place(uint32_t id, float x, float y, float z);
/* Show the body of an enemy that spawned hidden (`hidden`: its spawner's data
 * asks for a hidden spawn, e.g. Room500's SadDaddyTongue) with the game's own
 * show call, the one its spawn update makes for a visible spawn. 1 = shown,
 * 0 = not hidden / not an enemy. */
int bench_enemy_show(uint32_t id);

/* ---- player --------------------------------------------------------------------------- */
typedef struct { int valid; float x, y, z, fx, fz, health; int torch_on; } bench_player;
void bench_player_read(bench_player *p);
/* Turn the player on the spot to face the ground direction (fx, fz), position
 * kept (the game's own placement: the physics body and the facing follow).
 * 1 = done (the facing reads back within ~25 degrees), 0 = refused, -1 = not
 * available in this build. */
int bench_player_face(float fx, float fz);
/* P0b: the player to (x,y,z) facing (fx,fz); 1 = there, 0 = refused, -1 = not in this build */
int bench_player_place(float x, float y, float z, float fx, float fz);
/* Bench-only "no grab": the player's out-of-the-world flag (the one the
 * teleportOUT animation event sets) on/off. While it is set no monster starts
 * a grab on the player and no hit lands; the game has no cheat for grabs
 * (invincibility only stops damage). 1 = done, 0 = no player. */
int bench_player_nograb(int on);

/* ---- pad (the runtime's script lane) ---------------------------------------------- */
#define BENCH_BTN_UP       0x0010u
#define BENCH_BTN_RIGHT    0x0020u
#define BENCH_BTN_DOWN     0x0040u
#define BENCH_BTN_LEFT     0x0080u
#define BENCH_BTN_L        0x0100u
#define BENCH_BTN_R        0x0200u
#define BENCH_BTN_TRIANGLE 0x1000u
#define BENCH_BTN_CIRCLE   0x2000u
#define BENCH_BTN_CROSS    0x4000u
#define BENCH_BTN_SQUARE   0x8000u
#define BENCH_BTN_START    0x0008u
/* Pad polls the game made so far (the scripted-input timebase). */
uint32_t bench_input_polls(void);
/* Script lane: buttons OR the live pad; `stick` 1 = the stick is (ax, ay)
 * (0..255, 128 centre, ay 0 = forward), 0 = live stick. */
void bench_input(uint32_t buttons, int stick, uint8_t ax, uint8_t ay);

/* ---- effects ------------------------------------------------------------------------ */
/* Live particle sets (emitters) and particles of the particle subsystem;
 * 0/0 when it is not in this build. */
void bench_fx(unsigned *sets, unsigned *particles);

/* ---- memory and the stop ---------------------------------------------------------- */
/* The native heap: bytes in use, bytes free inside it (mallinfo), and the
 * system's free user memory; -1 where unknown. */
typedef struct { long used, free_in_heap, free_user; } bench_heap;
void bench_heap_read(bench_heap *h);
/* Stop the game with the port's FATAL (boot.log "FATAL FIRST ... reason=<why>"). */
void bench_fatal(const char *why);

/* ---- on-screen status ---------------------------------------------------------- */
/* One short line over the game while the bench runs ("" hides it). */
void bench_status(const char *text);

/* ---- F1 data recorder (sho_bench_rec.c; bench/SHO_REC_FORMAT.md) --------------------- */
/* Arm the recording of the next `frames` game frames (1..64) as view `view`
 * (a label) into run/rec/<file>.shrec: the file is opened at the first view
 * of a name and stays open for further views of the same name. 1 = armed,
 * 0 = refused (busy, file), -1 = not in this build (SHO_BENCH_REC=0),
 * -2 = no memory for the recorder's tables (the executor stops the game:
 * a run without recording is wasted). */
int bench_rec_begin(const char *file, const char *view, unsigned frames);
/* Once per frame while armed, at the frame hook (it closes the frame that
 * just ended and writes what the renderer has finished): 0 = still recording
 * or waiting for the renderer's output, 1 = this view is done, -1 = failed. */
int bench_rec_frame(void);
/* Close the file; `line` gets the inventory (the fields of BENCH REC), "" when
 * no file was open. */
void bench_rec_end(char *line, int n);

/* ---- recorder memory, the F2-F4 recorder (sho_rec_sim.c), statistics ------------------- */
/* Make (once per run) the recorders' memory block outside the heap: 1 = there,
 * 0 = no memory (the manual REC row shows "REC: NO MEMORY" and stays off),
 * -1 = no recorder in this build. */
int bench_rec_memory(void);
/* Open run/rec/<file>.shsim (F2 effects, F3 physics, F4 characters, every
 * substep; bench/SHO_REC_FORMAT.md "Simulation file"); a file already open is
 * closed first. 1 = recording, 0 = failed, -2 = no memory, -1 = not in this build. */
int bench_sim_begin(const char *file, const char *zone);
/* Ticks recorded in the open file (0 when none). */
unsigned bench_sim_ticks(void);
/* Close it; `line` gets its inventory ("" when none was open). */
void bench_sim_end(char *line, int n);
/* The REC STAT fields: memory block, ring, bytes queued/written, drops, heap. */
void bench_rec_stat(char *line, int n);
/* Clear the on-screen coverage lines (REC off). */
void bench_rec_coverage_clear(void);

/* ---- animation coverage (the anim step; anim1) ------------------------------------------
 * `who`: BENCH_WHO_PLAYER (Travis) or a bench_enemy id. A character has a clip
 * table (C+0xCC, entries of 0x60: name, clip +0x24 (length clip+0xC), sub layer
 * flag +0x5C; count C+0xD8) and an animation graph (C+0x2B8: definition +0x804,
 * states of 0x98 from def+8, name +4, count def+0; current state +0x80C). */
#define BENCH_WHO_PLAYER 0u
typedef struct {
    int valid, clips, states;   /* table sizes */
    int state;                  /* current graph state */
    int main_clip, sub_clip;    /* clip index on the main / sub layer (C+0x170 / C+0x178), -1 none */
    float clip_time;            /* main layer clip time (s) */
    int held;                   /* its graph is held by a clip playback */
} bench_anim;
void bench_anim_read(uint32_t who, bench_anim *a);
/* Name of graph state i / clip i ("" when out of range); clip: sub = plays on
 * the sub layer, len = length in seconds. 1 = ok. */
int bench_anim_state_name(uint32_t who, int i, char *out, int n);
int bench_anim_clip(uint32_t who, int i, char *out, int n, int *sub, float *len);
/* The game's own state entry by name (08821520 "go to state": graph state set,
 * entry parameters cleared, the state's clip played; the player's 0882FDE0
 * ends a grab first). The game's logic then runs on from that state.
 * 1 = the state is current now, 0 = refused, -1 = not in this build. */
int bench_anim_force_state(uint32_t who, int i);
/* anim3: may state i be forced in the context the stand gives right now?
 * 0 = yes, 1 = no (`why` says why), -1 = no graph. The context is read from
 * the game: the graph's own parameters (C+0x2B8, 64 slots {type, value,
 * name[0x14], hash}), the player's target C+0x1478 and the held item
 * (inventory +0x54, category item+0x50: 3 gun, 2 melee). The rule, from the
 * graph itself (definition +4 transitions of 0x3C: from +0x20, to +0x24,
 * conditions +0x34/+0x38 of 0x24: name, value +0x18/+0x1C, op +0x20; the
 * game's own test 088A56FC / 089D8F90):
 *  guard        a state with transitions into it must be reachable from the
 *               step's start state (`root`, and state 0) over transitions
 *               whose context conditions hold now (context = HeldWeaponClass,
 *               HasBullets, HasAmmo, EnableFinishingMove, StruggleWon,
 *               StruggleLost, ProgressState, FailState; every other parameter
 *               may take any value) -> why=guard:<first failing condition>;
 *  code_entered a state no transition enters is only entered by game code
 *               with its own context: skipped unless its name has a word of
 *               `entered` (a comma list, the scenario's entered=);
 *  events       every code event (record +0x24 bit 0; the others are sounds,
 *               088A5A28) of the state and of every state the graph can go on
 *               to from it in this context, by the handlers' code (player
 *               08838E08, generic 088257F4, monsters 08829900 / 0882D450 /
 *               0883D03C): partner events (GrabCameraStart: the anim1 crash,
 *               SyncGrabPositions, SetGrabSyncStage, CancelGrab, and the TNF
 *               prompts) need the player's target (a monster's partner only
 *               the grab test sets up) -> why=partner:event_<name>[@state];
 *               gun events (FireGun, Snd.Fire, Snd.Reload, Snd.Empty: 08893820
 *               on the held item without a check, the anim2 crash) need a held
 *               gun -> why=weapon:event_<name>[@state]; an event whose handler
 *               was not read -> why=event_unknown:<name>[@state];
 *  finish       a player finishing move (*_Finish*, Finish*) without a target
 *               -> why=partner:finish_no_target (anim2). */
int bench_anim_state_check(uint32_t who, int i, int root, const char *entered, char *why, int n);
/* The context the check reads, for the log: -1 = no such parameter. */
typedef struct {
    int player, target, held_category;   /* held_category: -1 nothing held */
    int weapon_class, bullets, ammo, finish;
    char held[32];
} bench_anim_ctx;
void bench_anim_ctx_read(uint32_t who, bench_anim_ctx *c);
/* anim5: what makes enemy E a finishing-move target. The player's search 08831494
 * (every player tick, 088379D4) takes the nearest enemy E with: C alive (char
 * vtable +0x19C = 08828900: health C+0xB6C > 0 and life C+0xEA4 < 3), E+0x2BE3
 * (property 0x48 of CEnemyBehaviour; StraightJacket -1 = yes), E vtable +0x7C
 * (08829CE4: E+0x2AA0, the graph's KnockDown) and +0x84 (08829CEC: E+0x2AA2, set by
 * the clip event GroundFlinchOn, cleared by GroundFlinchOff, 08829900), closer than
 * E+0x2C04 (property 0x4D: StraightJacket 1.2) and in front (direction . forward
 * >= E+0x2C08 = cos of property 0x4E: 45 deg); then EnableFinishingMove = 1.
 * KnockDown is set only by damage (08829D58): health/max <= E+0x2AA4 (property 0x34,
 * StraightJacket 0.5) with knockdowns left E+0x2AB4 (property 0x38, StraightJacket 3)
 * -> stun E+0x2ABC = property 0x36 (5 s); the first knockdown's damage is clamped to the
 * threshold (no death). 0882C4B4 counts the stun down and clears KnockDown (health back
 * to max x property 0x35). A forced FallenToGround leaves KnockDown 0: the graph goes
 * FallenToGround1 -> WrithingOnGround -> RaiseFromGround (KnockDown == 0), anim4b run1. */
typedef struct { int knock, flinch, finishable, downs_left, life; float hp, hp_max, stun, range, cos_max; } bench_down;
int bench_enemy_down(uint32_t id, bench_down *d);   /* 1 = read, 0 = not an enemy */
/* anim8: a graph parameter of `who` by name (C+0x2B8 slots), e.g. Ariel's StateMode (0 = on the
 * ropes: the *1 flinches; SetStateMode(1) in every FallenToGround*: the *2 ones). 1 = read. */
int bench_anim_param(uint32_t who, const char *name, float *v);
/* The player's finishing-move target C+0x1478 (an enemy E, 0 none). */
uint32_t bench_player_target(void);
/* anim6: the grab's quick-time event (the game's "TNF": one object at 08D8ACD8, REA
 * pseudocode, proven 2026-11-12). Two kinds, picked by the data:
 *  mash   (mode 1) a state with flag 0x10000 (state record +0x24) starts it: the player's
 *         entry (08820928, C+0x40 == 1) -> 0880C2E0 (+0x14 = player, progress +0x20 = 0,
 *         mode +0x3C = 1), the monster's -> 0880C2D0 (+0x10 = monster). Travis Grab_Struggle
 *         (PsychoNurse/San), Grab_Struggle1 (Ariel), Grab_Struggle7 (SadDaddyTongue); their
 *         EnableTNFDisplay(5, 1.5) (08838E08 -> 0880C4A4) sets decay +0x24 = 5 per second and
 *         gain +0x28 = 1.5 per press. Every player tick (088379D4): a press = the rising edge
 *         of the mash action (player field 0x13 = MSG_PAD_GRAB, Cross; last value C+0x1775,
 *         zeroed while C+0x1784 is clear) -> 0880C2A4: progress += +0x28 * +0x2C (+0x2C =
 *         1, or C+0x19D0 while C+0x19C4 > 0: 08833738); then 0880BED0: progress -= decay * dt,
 *         >= +0x38 (10) won, <= +0x34 (-10) lost. No input: lost after 2 s. Other buttons
 *         do nothing.
 *  prompt (mode 2) the event SetTNFButtonPrompt(limit) (08838E08 -> 0880C36C): button +0x04 =
 *         random 0..3, never the previous one, waiting +0x0C = 1, time +0x1C = 0. Travis
 *         Grabbed_StraightJacket1 (at 1.37 s, limit 0.7 s) and SJ_Attack3 (1.2 s, 0.8 s) for
 *         the StraightJacket types, Grab_Struggle3 (2.0 s, 0.8 s) for 2Back/2BackNoTNF,
 *         Grab_Struggle5 and 6 (0.8 s, 0.87 s) for Butcher. Every player tick each held face
 *         button k (player fields 0x1A..0x1D: MSG_PAD_GRAB, _CIRCLE, _HEAVY, _LIGHT = Cross,
 *         Circle, Triangle, Square by the controller 088990FC) goes to 0880C410 in the order
 *         0..3: while waiting, k == button -> correct +0x0D, else wrong +0x0E (the first held
 *         one decides: all four held = Cross). 0880C074: time past the limit -> grace +0x08 =
 *         3 ticks (a right press still counts), then wrong.
 * Won: 0880BED0 / 0880C074 call vtable +0x27C (08822BC8: StruggleWon = 1) on both
 * characters, lost: +0x284 (08822C1C: StruggleLost = 1); the graphs go to TNFWon* /
 * Grab_Win* / SJ_Win* or TNFLost* / Grab_Lose* / SJ_Lose*. 088982F8 swaps Cross and Circle
 * of the pad when 089F5A40 is set (the system's enter button): pad / mash_pad say what to
 * press on the pad the stand drives. */
typedef struct {
    int valid, mode;             /* mode 0 none, 1 mash, 2 prompt */
    int button;                  /* the prompt's button 0..3 */
    int waiting, grace, correct, wrong;
    float limit, elapsed;        /* the prompt's time limit and its time so far (s) */
    float progress, lose_at, win_at, decay, gain;
    int has_enemy, has_player;   /* +0x10 / +0x14 set */
    int mash_latch, input_on;    /* player C+0x1775 (the mash action at the last tick), C+0x1784 */
    int swap;                    /* 089F5A40: Cross and Circle swapped */
    int map_ok;                  /* the player's mash action is the prompt's button 0 (both MSG_PAD_GRAB) */
    uint32_t pad, mash_pad;      /* BENCH_BTN_* of the prompt's button now / of the mash action */
} bench_tnf;
int bench_tnf_read(bench_tnf *t);          /* 1 = read (a player exists) */
const char *bench_tnf_button_name(int i);  /* "Cross" "Circle" "Triangle" "Square", "-" */
/* anim7: the Flauros device page (flaurouspuzzle.xml, widget FLAUROS: ctor 088CEF24, input
 * 088CF33C, update 088CE3F0, REA pseudocode, 2026-11-12). The UI manager *089EFEB0 shows page
 * +0x9C (0x19 = this page; 0x0F = the other puzzles' page) with its widget at +0xA0 (088B4A60,
 * vtable +0x17C = 08D03B58). Four faces (W+0x2BC the one in front), a slot per face (W+0x2E0+4f:
 * the piece 1..4 on it, 6 = empty); piece k (W+0x1D8+0x28k): +0x08 its face, +0x0C placed,
 * +0x24 its turn in degrees (placed at 089F04C4[face]: 120,120,240,120; each turn +120).
 * Input (the page's codes = the action table 089EFE74 of 088B23D0: 0 Cross, 1 Triangle,
 * 2 Square, 3 Circle, 4..7 up/down/left/right, 8 Start, 10 L, 11 R; buttons by their edge,
 * the D-pad every frame while held, 088B63C0): mode 0 (W+0x2D8): L/R turn the device to the
 * previous/next face (088CECAC), Cross on an empty face opens the piece row (mode 1), Square
 * turns the face's piece +120, Circle takes it off; mode 1: a cursor (*(W+0x184): x +0, y +4,
 * moved by the D-pad 088BA8F0 up to 4.85 px a frame) over the four piece icons (rects
 * 089E30DC + 16(k-1): x, y, w, h), Cross puts piece k on the face (088CEDB8), Circle back.
 * Solved (088CDCA0, after a piece's turn ends): every piece placed on face 089E311C[k-1] with
 * turn 089E3120[k-1] (|d| < 1e-4): piece 1 face 3 240, 2 face 2 120, 3 face 1 0, 4 face 0 0;
 * then W+0x18C = 1, 1.9 s later the page closes with success (088B47E4(.., 1, 1)) and the
 * zone's PuzzleTrigger sends its field 1 (HO_B_StoreRoom: startIGC29B -> IGC_29B_Alessa).
 * Cross/Circle are swapped by the pad reader when 089F5A40 is set: sel_pad / back_pad. */
#define BENCH_PAGE_PUZZLE  0x0Fu
#define BENCH_PAGE_FLAUROS 0x19u
typedef struct {
    int valid;                   /* the page is open and its widget is the FLAUROS one */
    uint32_t page;               /* UI manager +0x9C */
    int face, mode, piece_on;    /* the face in front, 0 device / 1 piece row, the piece the page holds (W+0x2DC) */
    int slot[4];                 /* piece per face, 6 = empty */
    int placed[5], at_face[5];   /* per piece 1..4 */
    float turn[5];
    int turning, solved, closing, paused;   /* W+0x2AC|0x2C8, W+0x18C, W+0x18D, W+0x18E */
    float cx, cy;                /* the piece row's cursor */
    float rect[5][4];            /* per piece 1..4: its icon x, y, w, h */
    int want_face[5]; float want_turn[5];   /* the solution, from the game's own table */
    int swap;
    uint32_t sel_pad, back_pad;  /* BENCH_BTN_* of the page's Cross (select) and Circle (back) */
} bench_flauros;
int bench_flauros_read(bench_flauros *f);   /* 1 = the Flauros page is open (f->page always set) */
/* anim7: the game ends here as the port's FATAL path does (host.c): logs drained,
 * sceKernelExitProcess. The stand calls it after a planned death (Game Over). */
void bench_exit_game(void);
/* Clip playback: the graph update of `who` (088276E0) is skipped while held,
 * so nothing replaces the clip, and clip i plays once from its start on its
 * layer (main 08804B54, sub 08805BFC) at speed 1. The graph's timed events do
 * not fire meanwhile (no effects, no F4 transitions: pure clip data).
 * 1 = playing, 0 = refused, -1 = not in this build (no wrapper). */
int bench_anim_play_clip(uint32_t who, int i);
/* The graph runs again (the caller then forces a state). */
void bench_anim_release(void);
/* Turn an enemy to face the ground direction (fx, fz) (as bench_player_face). */
int bench_enemy_face(uint32_t id, float fx, float fz);
/* The recorder's coverage of the type of `who` (REC ALL on): clips/states seen
 * this session out of the type's totals; `line` gets "label=<type>" and the
 * names not seen yet. -1 = no recorder or not recording. */
int bench_anim_cover(uint32_t who, unsigned *clips_seen, unsigned *clips, unsigned *states_seen, unsigned *states, char *line, int n);
/* f1d2: a character's spawn type ("CPlayerBehaviour.Travis"), as the spawn queue 0887E264
 * named it; it needs no recorder memory (bench_anim_cover does: without a recording it has
 * no tables and the equip step could not tell Travis from TravisWithAlessa). `who` as
 * bench_anim_cover. 0 = out filled, -1 = unknown / not in this build. */
int bench_char_label(uint32_t who, char *out, int n);

/* anim4: the names the F2-F4 recorder saw for the first time since the last
 * call (a clip on a character's main or sub layer, a graph state), read from
 * that character's own tables the moment the row was sampled: one line each,
 * "<label> c|s <name>" and a newline (label = the recorder's type label, e.g.
 * "CEnemyBehaviour.StraightJacketA", cut to 31 characters). A name is noted
 * once per type and clip table (a zone with another table notes again).
 * Returns the bytes written to `out` (0 = nothing new, -1 = no recorder). */
int bench_anim_have_take(char *out, int n);
/* ---- A/B switches ------------------------------------------------------------------- */
/* An existing runtime switch by bench name ("leaf", "n1", "n2", "fpu68"),
 * a 32-bit word where 0 = off; NULL when it is not in this build. */
volatile uint32_t *bench_switch(const char *name);

#endif
