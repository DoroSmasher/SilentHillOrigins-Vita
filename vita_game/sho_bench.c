/* Bench stand S0-S2: scripted, unattended scenarios on the device.
 *
 * Start: debug menu, AUTO RUN page, "BENCH SCENARIO RUN.TXT" reads
 * ux0:data/sho_native/bench/run.txt (a scenario, one command per line) and
 * runs it; nothing runs at boot, and until then the only per-frame cost is
 * the test of sho_bench_live in debug.c. A status line over the game shows
 * the step, and "BENCH DONE" at the end. Results:
 * ux0:data/sho_native/run/bench.csv and bench.log (one BENCH PHASE row per
 * measured phase with frame times, hits, kills and the nearest enemy, BENCH
 * ENEMIES lines with every enemy's state and place, plus BENCH ZONE / WAVE /
 * ANOMALY / DONE lines, all also in boot.log). The existing PERF lines keep
 * coming from their subsystems.
 *
 * Everything this file needs from the game is in bench/sho_bench_io.h; no
 * guest address, guest call or psp_* runtime call appears here, so the
 * executor runs unchanged on the host (tests/sho_bench_test.c) and later on
 * native subsystems.
 *
 * Scenario commands ('#' starts a comment; key=value options):
 *   zone <ZoneName> [group=<prefix>]   retail preset entry of a catalogue entry
 *   reload                             the same entry again (fresh zone, no enemies left)
 *   wait <s>                           gameplay time, not measured
 *   seed <n>                           libc rand, RW random table, MT restart
 *   cheat invincible|onehitkill on|off kept across zone entries
 *   cheat nograb on|off                the bench's own: no monster can grab the player
 *                                      (and no hit lands); held every gameplay frame,
 *                                      off again at the end or stop
 *   give <Item> [ammo=<n>] [ammo_item=<Name>] [front=0|1]
 *   send aware|pause_enemies           game message (aware: MsgSetAllEnemiesAware)
 *   wave <Type|any> n=<N> [from=<k>] [place=spawner|ring] [r=<R>] [settle=<s>]
 *                                      the zone's generic spawners whose type contains
 *                                      <Type>; the street recyclers when it has none
 *   bot idle|melee|gun [near=<d>]      the bot (script-lane pad) for the next steps
 *   equip <Item>                       the item in the player's hands (the game's equip;
 *                                      a zone entry resets the inventory: give + equip again)
 *   torch on|off                       Circle until the player's torch state matches
 *   press <up|down|left|right|cross|circle|square|triangle|r|l|start> [times=<n>]
 *   ab <switch> off,live,off,live | ab none   A/B for the following measure steps
 *   measure <s> [name=<label>]         a measured phase (one row; per A/B mode one row)
 *   look [n=<N>] [sec=<s>] [settle=<s>] [name=<label>] [record=<frames>]
 *                                      look around on the spot: the player turns to
 *                                      N even directions from its facing (default 8),
 *                                      L recentres the camera behind it, one row per
 *                                      direction (<label>_a<degrees>), then BENCH LOOK
 *                                      with the worst direction. record=<frames> (0..64,
 *                                      default 0 = off): after each direction's measured
 *                                      window the F1 recorder records that many frames
 *                                      (never part of a window) into
 *                                      run/rec/L<index>_<zone>.shrec (with name=:
 *                                      L<index>_<zone>_<label>.shrec), then BENCH REC
 *   cutscene play|skip [record=<s>]    in-engine cutscenes (IGC): play them to the end
 *                                      (they show characters and effects gameplay never
 *                                      does) and record one frame every <s> seconds into
 *                                      L<index>_<zone>_igc<n>.shrec, or skip them (default);
 *                                      FMV movies are always skipped
 *   record <frames> [name=<label>]     the F1 recorder on the spot, frames 1..64, into
 *                                      run/rec/L<index>_<zone>_<label>.shrec; BENCH REC
 *   igc <message> [wait=<s>]           start an in-engine cutscene that no arrival starts:
 *                                      send the message its root (volume, pickup, spawner,
 *                                      puzzle) sends in the zone data (e.g. relayIGC25),
 *                                      then the cutscene plays (and records) as with
 *                                      `cutscene play`, which must be on; the step ends
 *                                      when it is over and gameplay is back (also after a
 *                                      zone change the cutscene's end makes). No start
 *                                      within <s> (default 15) -> BENCH ANOMALY
 *   rec all|off                        anim1: the REC row's ALL mode (F1 1/s + F2-F4 every
 *                                      substep) from the scenario; also before the first zone
 *   anim <Type|Travis> [clips=0|1] [states=0|1] [grab=0|1] [generic=0|1] [only=a,b] [skip=a,b]
 *        [sec=<s>] [tail=<s>] [clip_max=<s>] [clip_only=a,b] [entered=a,b]
 *                                      anim1: one character type through all its clips and
 *                                      graph states (and grab pairs) by itself; see "anim1"
 *                                      at the end of this file. anim2: clip_only= plays only
 *                                      the clips whose name has one of the words (zone-only
 *                                      clips); BENCH ANIM table logs what the type's tables
 *                                      hold that matches the filters. anim3: entered=a,b lets
 *                                      states no graph transition enters (game code enters
 *                                      them) be forced when their name has one of the words
 *   rec sim                            anim4: F2-F4 only (no F1 frames); the stand's mode
 *   duel <Type> hit|struck|finish|break|die|kill [side=front|left|right|back] [tries=<n>] [state=<name>]
 *        [hold=<button>] [fresh=0|1] [igc=<message>] [down=0|1]   anim9: kill = a boss beaten by damage, then its death cutscene
 *                                      anim10: kill without igc= ends 2 s after the kill (a boss whose death starts
 *                                      no cutscene by itself: CalibanBoss, its death sends startFlauros);
 *                                      hit down=1: before every try real hits until the game's KnockDown (the stung
 *                                      phase of Flauros: 08829D58 at 0.85 of its health), then the try's combo
 *   data <key> 0|1                     anim10: a DataTriggers value, written as a DataTrigger object writes it
 *                                      (088702D0: 088F84F8, 088F8004(root, "DataTriggers", 1), 088F7BB8); after a
 *                                      zone step (the preset 088F7014 clears the save data first, 088F854C)
 *                                      anim4: Travis and one monster of <Type> through a real
 *                                      game mechanic (see "anim4" at the end of this file)
 *   msg <message> [wait=<s>] [stick=up|down]  anim4: send a game message by its name, as the zone
 *                                      object that normally sends it would (a CFMAController's
 *                                      message plays its player state: EnterMirror, StepBack,
 *                                      GetUpFromFall, IGC_Stairs_End, Crawl_Idle); logs the
 *                                      player states that follow for <s> (default 5)
 *   walk <s> [run=0|1] [hold=<button>] [force=<state>]  anim4: the stick forward for <s> (run=1: Square held;
 *                                      anim9: hold= another button held with it, e.g. down)
 *   puzzle flauros [wait=<s>]          anim7: the Flauros device page (opened by the end of IGC_29A,
 *                                      after `igc relayIGC29A`) solved by the pad as a player does:
 *                                      each piece on its face and turn from the game's own table
 *                                      (bench_flauros in bench/sho_bench_io.h); then the page closes
 *                                      with success, the zone's PuzzleTrigger sends startIGC29B and
 *                                      IGC_29B_Alessa plays (`cutscene play`). BENCH PUZZLE lines;
 *                                      no page within <s> (default 30): BENCH ANOMALY puzzle_not_open
 *   floor [sec=<s>] [fallback=<index>] anim4: the player stands on a floor (valid, height
 *                                      steady for <s>, default 3); else the zone step before is
 *                                      entered again as catalogue entry <index>, and every later
 *                                      step for that zone too
 *   end
 *
 * zone takes index=<n> (catalogue entry; the name must match) where one zone
 * has several entries; bench/make_run_look.py writes run_look.txt this way.
 *
 * Repeatability: every input is keyed on the game's pad polls; spawns come
 * from the zone's own spawners (designer positions); seeds are explicit. The
 * game's frame time still follows the wall clock, so the state hash compares
 * runs of the same build, not across builds.
 *
 * Resume: run/bench-progress.txt names the step that was running. After a
 * crash or hang the next start from the menu logs BENCH ANOMALY crash_or_hang
 * and goes on from the next zone step; a finished or stopped scenario starts
 * over. anim7: a planned death (anim grab=lost, duel die) writes the next zone
 * step with in_step=0 and closes the game B_DEATH_TAIL_US after the death (the
 * Game Over page); the next start goes on there with the settings of the steps
 * before it (BENCH RESUME planned, no anomaly). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "bench/sho_bench_io.h"
#include "bench/sho_visual.h"
/* vrw139: each measured window is also the driver's point window (as the location tour's auto_run.inc): VRW POINT
 * (game code, driver by group, show wait; t0/t1 to match prof.log's windows) and VRW POINTGPU per row. Weak: the
 * host test and builds without the driver have none. */
extern void vrw_point_begin(void) __attribute__((weak));
extern void vrw_point_end(const char *label, unsigned zone) __attribute__((weak));
extern void vrwg_pace_report(const char *label) __attribute__((weak));   /* vrw214 */
extern void vrwg_pace_reset(void) __attribute__((weak));

int sho_bench_live;   /* debug.c: the frame hook runs only while this is set */

#define B_MAX_STEPS   512   /* run_look.txt: zone + look for every catalogue entry */
#define B_MAX_FRAMES  8192
#define B_MAX_AB      8
#define B_MAX_ENEMIES 64
#define B_MAX_SPAWNERS 64
#define B_LOAD_MAX_US     120000000ull
#define B_NOT_READY_MAX_US 90000000ull
#define B_SPAWN_WAIT_US    6000000ull
#define B_AB_SETTLE_US     1500000ull

enum { ST_ZONE, ST_RELOAD, ST_WAIT, ST_SEED, ST_CHEAT, ST_GIVE, ST_SEND, ST_WAVE, ST_BOT, ST_TORCH,
       ST_PRESS, ST_AB, ST_MEASURE, ST_LOOK, ST_EQUIP, ST_RECORD, ST_CUTSCENE, ST_IGC, ST_REC, ST_ANIM,
       ST_DUEL, ST_MSG, ST_FLOOR, ST_PUZZLE, ST_DATA, ST_F1, ST_VISUAL, ST_STAGE, ST_END };
static const char *const st_name[] = { "zone", "reload", "wait", "seed", "cheat", "give", "send", "wave", "bot",
                                       "torch", "press", "ab", "measure", "look", "equip", "record", "cutscene", "igc", "rec", "anim",
                                       "duel", "msg", "floor", "puzzle", "data", "f1", "visual", "stage", "end" };
#define B_REC_MAX_FRAMES 64
#define B_REC_MAX_US 60000000ull   /* one view's recording, renderer output included */
#define B_IGC_MAX_US 360000000ull  /* an in-engine cutscene played longer than this is skipped after all */
#define B_IGC_GONE_US 1000000ull   /* the cutscene camera must be gone this long before the cutscene counts as over */
enum { BOT_IDLE, BOT_MELEE, BOT_GUN, BOT_HOLD };   /* vrw205: hold = aim and fire held every poll (the Tesla rifle fires while Cross is held: the hardest load) */
#define CHEAT_NOGRAB 2   /* the bench's own, not a game cheat record */
#define CHEAT_FIGHT 3    /* vrw162: "fight <mode>", the FIGHT TEST mode of debug.c (0 all on .. 8), not a game cheat record */
extern volatile int sho_debug_fight_mode __attribute__((weak));
static void bench_fight_mode(int m){ if (&sho_debug_fight_mode) sho_debug_fight_mode = m; }
#define CHEAT_FREEZE 4   /* vrw162: "freeze on|off", every monster's update skipped (monster_native.inc) */
#define CHEAT_HIDE 5     /* vrw162: "hide on|off", the monsters (MatFX skinned atomics) not drawn (vrw_game.c) */
volatile int sho_bench_freeze, sho_bench_hide;
#define CHEAT_IMMORTAL 6 /* vrw163: "immortal on|off", the enemies' health set to 100000 every frame (bench_enemies_set_health) */
static int bench_immortal;
#define CHEAT_AIOFF 7    /* vrw165: "aioff on|off", the native AI director leaves every plain enemy standing (ai_director.inc: not eligible,
                         * speed 0); its update, damage and hit reactions run as usual */
volatile int sho_bench_aioff;
#define CHEAT_SKINENV 8  /* vrw166: "skinenv on|off", the skinned models' MatFX environment pass (vrw_game_matfx.inc), off = left out */
volatile int sho_bench_skinenv_off;
#define CHEAT_MESHCUT 9  /* vrw167: "meshcut on|off", A: vrw_game.c meshes() asks the driver's target first (off = the old way) */
volatile int sho_bench_meshcut_off;
#define CHEAT_MASKSKIP 10 /* vrw167: "maskskip on|off", B: the street's fog-mask sectors pass skipped (vrw_game_fog.inc; off = it runs) */
volatile int sho_bench_maskskip_off;
#define CHEAT_FOGASYNC 11 /* vrw169: "fogasync on|off", the fog's layer A built ahead on the worker (fog_native.inc; off = at the mask) */
volatile int sho_bench_fogasync_off;
#define CHEAT_FOGCPU1 12 /* vrw170: "fogcpu1 on|off", the fog worker may run on CPU1 too (off = CPU2 alone) */
volatile int sho_bench_fogcpu1_off;
#define CHEAT_VQ 13 /* vrw171: "vq on|off", the driver queue (vrw/vrw_mesh.c; off = all on the game thread) */
volatile int sho_bench_vq_off;
#define CHEAT_P0 14     /* P0 (core split, 2026-11-19): "p0rw on|off", the render half's write set (p0_rw.inc in stage_diag.c) */
#define CHEAT_P0ROLL 15 /* "p0roll on|off": its writes rolled back outside p0_keep.txt */
#define CHEAT_PIN 16    /* vrw201: "pin on|off", every live enemy put back each frame where it stood when pin went on (the hits bench:
                         * a hit's knock-back no longer carries the target out of the shot; damage, hit reactions, effects run as usual) */
static int bench_pin;
static struct { uint32_t id; float x, y, z; } pin_at[B_MAX_ENEMIES]; static int pin_n;
extern volatile int sho_bench_p0, sho_bench_p0roll;
void vrw_queue_off(unsigned who, int off);   /* vrw/vrw_driver.h */
static const char *const bot_name[] = { "idle", "melee", "gun", "hold" };
enum { PLACE_SPAWNER, PLACE_RING };

typedef struct {
    int kind, line;
    char name[48];     /* zone / item / message / spawner type / measure label / switch */
    char extra[48];    /* zone group / ammo item */
    int zone;          /* resolved catalogue index */
    int n, k, on;      /* counts, spawner start, cheat record / torch / front / bot mode */
    float sec, r, near;
    int place;
    uint32_t button;
    int ab_n; uint8_t ab[B_MAX_AB];   /* 0 off, 1 live */
    int rec;           /* look record=<frames>, record <frames> */
    char only[64], skip[96];   /* anim: state name filters (comma lists) */
    char clip_only[64];        /* anim2: clip name filter (comma list; empty = every clip) */
    char entered[64];          /* anim3: code-entered states allowed (comma list) */
    int grab_try;              /* anim7: anim grab=1 both tries, grab=won the input try only, grab=lost the no-input try only (a lethal loss: the game's death, Game Over, the game closes) */
    int arrival;               /* anim8: igc arrival=1: a cutscene that already played on arrival in this zone is the step's (done, no message) */
    int fresh;                 /* anim8: duel fresh=1: a monster from the zone's spawner, not one the zone already has (a never-knocked Ariel: StateMode 0) */
    float st[5];               /* P0b: stage x y z fx fz */
    uint32_t hold;             /* anim8: duel hold=<button>: held after each Cross of a hit try (the bulk attack stays out of BulkAttack_AR) */
    int down;                  /* anim10: duel hit down=1: the monster knocked down by real hits before every try (Flauros: the stung phase) */
} bench_step;

static struct {
    int nsteps;
    bench_step s[B_MAX_STEPS];
    uint32_t hash;           /* of the scenario text: progress belongs to it */
    char tag[24];            /* scenario tag for the rows */
} scen;

enum { BS_OFF, BS_WAIT_GAME, BS_RUN, BS_DONE };
static struct {
    int state, step, sub, phase_id, anomalies, resumed;
    uint64_t now, last_us, step_at, sub_at, notready_since, ui_at, cut_since, cut_at;
    unsigned ui_taps, cut_taps;
    uint32_t frame_dt;
    uint32_t dt_b[5], dt_jump, dt_prev;   /* vrw214: the frame interval the game measures (its clock is real time), per row */
    bench_scene sc;
    /* wanted state, re-asserted after each zone entry */
    int want_cheat[2];
    int nograb;        /* bench "no grab" (player out-of-world flag), held every gameplay frame */
    int cur_zone;
    /* bot */
    int bot; float bot_near; uint32_t bot_t0; char gun_ammo[48]; uint64_t ammo_at;
    int nearest; float nearest_d; unsigned frame_no;
    /* one tap at a time on the script lane */
    uint32_t tap_btn, tap_down_until, tap_free_at; int tap_queue; uint32_t tap_queue_btn;
    /* zone step */
    uint64_t cmd_at, load_us; int cheat_fix;
    /* wave */
    uint32_t before[B_MAX_ENEMIES]; int nbefore, wave_new, wave_queued;
    /* A/B */
    int ab_armed, ab_n; uint8_t ab[B_MAX_AB]; char ab_sw[48]; volatile uint32_t *ab_ptr; uint32_t ab_saved; int ab_torch;
    int ab_i;
    /* torch / press steps */
    int tries; int presses;
    /* measured window */
    uint32_t frame_us[B_MAX_FRAMES]; unsigned frames, over50, restarts; uint64_t sum_us; uint32_t max_us;
    int enemies_max; unsigned fx_sets_max, fx_part_max, ammo_regives;
    uint64_t win_at;
    /* combat in the window: health drops (hits) and deaths of the tracked enemies */
    struct { uint32_t id; float hp; int life; } trk[B_MAX_ENEMIES]; int ntrk;
    unsigned hits, kills, attack_frames, pinned; float damage, near_min;   /* vrw201: pinned = enemies put back by "pin" (frames x enemies) */
    /* look: the facing at the start, direction k, per-direction averages */
    float look_fx, look_fz; int look_k, look_fail; float look_avg[16], look_max[16];
    /* f1d3 visual: the phase (A1 new path, B old path, A2 new path), frames since the switch,
     * the ticket asked for, the three grids, F1 markers of each grabbed frame, the tally */
    int vis_ph, vis_ticket, vis_frames, vis_err, vis_pass, vis_fail, vis_bad;
    uint64_t vis_at; sho_vis_grid vis_g[3]; unsigned vis_mk[3]; unsigned long long vis_fr[3]; int vis_lit[3];
    /* F1 recorder: a view armed (driven every frame), the step's file open, views, failures */
    int rec_on, rec_open, rec_views, rec_fail, rec_stop; uint64_t rec_at;
    /* in-engine cutscenes (IGC): play (and record) or skip; FMV movies are always skipped */
    int cut_play; uint64_t cut_every_us;
    uint64_t igc_since, igc_last, igc_gone; int igc_frames, igc_seq, igc_long, igc_norec;
    int igc_seq_sent;   /* igc step: the cutscene count when its message went out */
    int zone_igc_seq;   /* anim8: the cutscene count when the last zone command went out (arrival cutscenes come after it) */
    uint64_t eq_at, eq_ok_at; int eq_tries, eq_class, eq_fixed;   /* anim9b: equip until it holds */
    uint64_t puzzle_since;   /* the game's puzzle page (flow state 0x0F) has been open since */
    uint64_t death_at;       /* anim7: a planned death (grab=lost, duel die): the game closes B_DEATH_TAIL_US after it */
    int alias_from, alias_to;   /* anim4 floor: catalogue entry alias_from is entered as alias_to (-1 none) */
} B;
#define B_FLOW_PUZZLE  0x0Fu        /* PuzzleTrigger 0887CDD4: FUN_088b4a60(flow, 0xF, trigger): the game paused on a puzzle */
#define B_FLOW_FLAUROS 0x19u        /* anim7: FlaurosTrigger 0887A81C: FUN_088b4a60(ui, 0x19, trigger): the Flauros device (the `puzzle flauros` step) */
#define B_DEATH_TAIL_US 8000000ull  /* anim7: a planned death plays this long (the death clip, Game Over) before the game closes */
#define B_PUZZLE_MAX_US 5000000ull  /* the bench cannot solve or leave it: stop instead of hanging */

static void rec_close(void);
static void b_emit(const char *line);
static void mr_off(const char *why);   /* EXTRA page REC row: off (a scenario takes the recorder) */
/* anim1: the anim step and the scenario's REC ALL (at the end of the file) */
#define ANIM_CLIPS 1
#define ANIM_STATES 2
#define ANIM_GRAB 4
#define ANIM_GENERIC 8
static void st_anim(const bench_step *s);
static void st_rec(const bench_step *s);
static void anim_not_playable(void);
static void anim_abort(const char *why);
static int rec_all_on(const char *why, int mode);
static uint32_t anim_buttons(uint8_t *ax);
static int anim_grabbing(void);
static int anim_resume_step(int crashed);
/* anim4 (at the end of the file) */
static void st_duel(const bench_step *s);
static void st_msg(const bench_step *s);
static void st_floor(const bench_step *s);
static int duel_not_playable(const bench_step *s);
static int duel_holds_nograb(void);
static int duel_hold_r(const bench_step *s);
static uint32_t duel_hold_extra(const bench_step *s);   /* anim8 */
static void hv_start(void);
static void hv_drain(void);
static void hv_note_seq(const char *seq, const char *mtype);   /* anim8 */
static int hv_has(const char *type, char kind, const char *name);
static int nhv, hv_new;   /* anim4 (tentative: the set itself is with hv_add) */
static int a_type_is(uint32_t id, const char *name);
static int zone_guard(const bench_step *s);   /* anim4b (at the end of the file) */
static int zone_guard_busy(void);
static void zone_guard_reset(void);
static void mt_load(int keep);   /* anim5 (at the end of the file) */
static void st_puzzle(const bench_step *s);   /* anim7 (at the end of the file) */
static int puzzle_next(void);
static uint32_t puzzle_hold(void);
static uint8_t puzzle_stick(void);
static void death_exit(void);
static int a_lethal_check(const bench_step *s, int force);
static int method_skip(const bench_step *s);
static void method_verdict(int m, int works, const char *result);
static void step_verdict(const bench_step *s, int works, const char *result);
/* The recorder found no memory for its tables: the rest of the run would record
 * nothing (bench7d lost L103-L225 this way), so the game stops here with the
 * port's FATAL; the progress file lets "BENCH SCENARIO FROM ROOM" go on later. */
static void rec_out_of_memory(void){
    bench_heap h; bench_heap_read(&h);
    char line[200];
    snprintf(line, sizeof line, "BENCH ANOMALY kind=rec_out_of_memory step=%d zone=%s heap_used=%ld heap_free=%ld free_user=%ld",
             B.step, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", h.used, h.free_in_heap, h.free_user);
    b_emit(line);
    bench_fatal("bench recorder out of memory");
}

/* ---- small helpers ------------------------------------------------------------ */
static void b_path(char *out, size_t n, const char *dir, const char *leaf){ snprintf(out, n, "%s/%s", dir, leaf); }
static void b_emit(const char *line){
    bench_log_line(line);
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "bench.log");
    FILE *f = fopen(path, "a");
    if (f) { fputs(line, f); fputc('\n', f); fclose(f); }
}
static void b_anomaly(const char *kind, long value){
    char line[256];
    B.anomalies++;
    const bench_step *s = B.step < scen.nsteps ? &scen.s[B.step] : 0;
    snprintf(line, sizeof line, "BENCH ANOMALY kind=%s value=%ld step=%d line=%d cmd=%s zone=%s", kind, value, B.step,
             s ? s->line : 0, s ? st_name[s->kind] : "-", B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-");
    b_emit(line);
}
static uint32_t fnv(uint32_t h, const void *p, size_t n){
    const unsigned char *c = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) { h ^= c[i]; h *= 16777619u; }
    return h;
}
static int streq_ci(const char *a, const char *b){
    for (; *a && *b; a++, b++) if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}
static int contains_ci(const char *hay, const char *needle){
    const size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return n == 0;
}
static uint32_t button_by_name(const char *s){
    static const struct { const char *n; uint32_t b; } t[] = {
        {"up", BENCH_BTN_UP}, {"down", BENCH_BTN_DOWN}, {"left", BENCH_BTN_LEFT}, {"right", BENCH_BTN_RIGHT},
        {"cross", BENCH_BTN_CROSS}, {"circle", BENCH_BTN_CIRCLE}, {"square", BENCH_BTN_SQUARE},
        {"triangle", BENCH_BTN_TRIANGLE}, {"r", BENCH_BTN_R}, {"l", BENCH_BTN_L}, {"start", BENCH_BTN_START}};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) if (streq_ci(s, t[i].n)) return t[i].b;
    return 0;
}
/* ---- parser ------------------------------------------------------------------------ */
/* Option `key` of a command line ("key=value"), or NULL. */
static const char *opt(char **tok, int nt, const char *key){
    const size_t n = strlen(key);
    for (int i = 1; i < nt; i++) if (!strncmp(tok[i], key, n) && tok[i][n] == '=') return tok[i] + n + 1;
    return NULL;
}
static int known_opts(char **tok, int nt, int first, const char *const *keys, char *err, size_t errn, int line){
    for (int i = first; i < nt; i++) {
        const char *eq = strchr(tok[i], '=');
        if (!eq) { snprintf(err, errn, "line %d: unexpected word '%s'", line, tok[i]); return 0; }
        int ok = 0;
        for (const char *const *k = keys; *k; k++) if (strlen(*k) == (size_t)(eq - tok[i]) && !strncmp(*k, tok[i], (size_t)(eq - tok[i]))) ok = 1;
        if (!ok) { snprintf(err, errn, "line %d: unknown option '%s'", line, tok[i]); return 0; }
    }
    return 1;
}
static int num_ok(const char *v, double lo, double hi, double *out){
    if (!v || !*v) return 0;
    char *end; const double d = strtod(v, &end);
    if (*end || d < lo || d > hi) return 0;
    *out = d; return 1;
}
/* One scenario line into `s`; 0 = empty/comment, 1 = a step, -1 = error. */
static int parse_line(char *text, int line, bench_step *s, char *err, size_t errn){
    char *hash = strchr(text, '#'); if (hash) *hash = 0;
    char *tok[16]; int nt = 0;
    for (char *p = text; *p && nt < 16; ) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        tok[nt++] = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        if (*p) *p++ = 0;
    }
    if (!nt) return 0;
    memset(s, 0, sizeof *s);
    s->line = line; s->zone = -1; s->near = 2.0f;
    const char *c = tok[0]; double d;
#define NEED(cond, msg) do { if (!(cond)) { snprintf(err, errn, "line %d: %s", line, msg); return -1; } } while (0)
#define NAME(src) snprintf(s->name, sizeof s->name, "%s", src)
    if (streq_ci(c, "zone") && nt == 2 && streq_ci(tok[1], "here")) {   /* vrw165: no entry, the zone the player is in (he walks there himself) */
        s->kind = ST_ZONE; NAME(tok[1]); s->zone = -2;
    } else if (streq_ci(c, "zone")) {
        static const char *const k[] = {"group", "preset", "index", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "zone needs a zone name");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        const char *pr = opt(tok, nt, "preset");
        NEED(!pr || !strcmp(pr, "1"), "only preset=1 entries are allowed (B25: plain 088D4F20 transitions fault)");
        s->kind = ST_ZONE; NAME(tok[1]);
        const char *g = opt(tok, nt, "group"), *ix = opt(tok, nt, "index"); snprintf(s->extra, sizeof s->extra, "%s", g ? g : "");
        NEED(!(g && ix), "zone: group= or index=, not both");
        if (ix) {
            NEED(num_ok(ix, 0, bench_zone_count() - 1, &d), "zone index=<catalogue entry>");
            s->zone = (int)d;
            if (strcmp(bench_zone_name(s->zone), s->name)) { snprintf(err, errn, "line %d: catalogue entry %d is '%s', not '%s'", line, s->zone, bench_zone_name(s->zone), s->name); return -1; }
        } else s->zone = bench_zone_find(s->name, s->extra);
        if (s->zone < 0) { snprintf(err, errn, "line %d: zone '%s' group '%s' is not in the catalogue", line, s->name, s->extra); return -1; }
    } else if (streq_ci(c, "reload")) {
        NEED(nt == 1, "reload takes no options"); s->kind = ST_RELOAD;
    } else if (streq_ci(c, "wait") || streq_ci(c, "settle")) {
        NEED((nt == 2 || nt == 3) && num_ok(tok[1], 0, 600, &d), "wait <seconds 0..600> [until=f1_index]"); s->kind = ST_WAIT; s->sec = (float)d;
        if (nt == 3) { NEED(streq_ci(tok[2], "until=f1_index"), "wait <seconds> until=f1_index"); s->k = 1; }   /* E5c: ends when the F1 worker has its index */
    } else if (streq_ci(c, "stage")) {   /* P0b: the player at a fixed spot and facing, every live enemy on an arc in front of him */
        static const char *const k[] = {"r", "arc", "n", 0};
        NEED(nt >= 6, "stage <x> <y> <z> <fx> <fz> [r=<m>] [arc=<deg>] [n=<enemies>]");
        for (int q = 0; q < 5; q++) { NEED(num_ok(tok[1 + q], -100000, 100000, &d), "stage: x y z fx fz are numbers"); s->st[q] = (float)d; }
        if (!known_opts(tok, nt, 6, k, err, errn, line)) return -1;
        s->kind = ST_STAGE; NAME("stage"); s->r = 4.5f; s->near = 40.0f;
        const char *sr = opt(tok, nt, "r"), *sa = opt(tok, nt, "arc");
        if (sr) { NEED(num_ok(sr, 1, 30, &d), "stage r=<1..30>"); s->r = (float)d; }
        if (sa) { NEED(num_ok(sa, 0, 180, &d), "stage arc=<0..180>"); s->near = (float)d; }
        const char *sn = opt(tok, nt, "n"); s->n = 2;   /* P0d: the nearest n live enemies only (vrw177d moved a third one from 10 m away) */
        if (sn) { NEED(num_ok(sn, 1, 16, &d), "stage n=<1..16>"); s->n = (int)d; }
    } else if (streq_ci(c, "seed")) {
        NEED(nt == 2 && num_ok(tok[1], 0, 4294967295.0, &d), "seed <0..4294967295>"); s->kind = ST_SEED; s->n = (int)(uint32_t)d;
    } else if (streq_ci(c, "freeze") || streq_ci(c, "hide") || streq_ci(c, "immortal") || streq_ci(c, "aioff") || streq_ci(c, "skinenv") || streq_ci(c, "meshcut") || streq_ci(c, "maskskip") || streq_ci(c, "fogasync") || streq_ci(c, "fogcpu1") || streq_ci(c, "vq") || streq_ci(c, "p0rw") || streq_ci(c, "p0roll") || streq_ci(c, "pin")) {   /* vrw162/163: the effects bench (run_fx.txt) */
        NEED(nt == 2 && (streq_ci(tok[1], "on") || streq_ci(tok[1], "off")), "freeze|hide|immortal|aioff|skinenv|meshcut|maskskip|fogasync|fogcpu1|vq|p0rw|p0roll on|off");
        s->kind = ST_CHEAT; s->k = streq_ci(c, "freeze") ? CHEAT_FREEZE : streq_ci(c, "hide") ? CHEAT_HIDE : streq_ci(c, "aioff") ? CHEAT_AIOFF : streq_ci(c, "skinenv") ? CHEAT_SKINENV : streq_ci(c, "meshcut") ? CHEAT_MESHCUT : streq_ci(c, "maskskip") ? CHEAT_MASKSKIP : streq_ci(c, "fogasync") ? CHEAT_FOGASYNC : streq_ci(c, "fogcpu1") ? CHEAT_FOGCPU1 : streq_ci(c, "vq") ? CHEAT_VQ : streq_ci(c, "p0rw") ? CHEAT_P0 : streq_ci(c, "p0roll") ? CHEAT_P0ROLL : streq_ci(c, "pin") ? CHEAT_PIN : CHEAT_IMMORTAL; s->on = streq_ci(tok[1], "on");
    } else if (streq_ci(c, "fight")) {   /* vrw162: the FIGHT TEST mode (debug.c) from here on */
        NEED(nt == 2, "fight <0..8>");
        double fm; NEED(num_ok(tok[1], 0, 8, &fm), "fight <0..8>");
        s->kind = ST_CHEAT; s->k = CHEAT_FIGHT; s->n = (int)fm;
    } else if (streq_ci(c, "cheat")) {
        NEED(nt == 3, "cheat invincible|onehitkill|nograb on|off");
        s->kind = ST_CHEAT;
        if (streq_ci(tok[1], "invincible") || streq_ci(tok[1], "invincibility")) s->k = BENCH_CHEAT_INVINCIBLE;
        else if (streq_ci(tok[1], "onehitkill")) s->k = BENCH_CHEAT_ONE_HIT_KILL;
        else if (streq_ci(tok[1], "nograb")) s->k = CHEAT_NOGRAB;
        else NEED(0, "cheat invincible|onehitkill|nograb");
        NEED(streq_ci(tok[2], "on") || streq_ci(tok[2], "off"), "cheat ... on|off");
        s->on = streq_ci(tok[2], "on");
    } else if (streq_ci(c, "give")) {
        static const char *const k[] = {"ammo", "ammo_item", "front", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "give needs an item name");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_GIVE; NAME(tok[1]);
        const char *a = opt(tok, nt, "ammo"), *ai = opt(tok, nt, "ammo_item"), *fr = opt(tok, nt, "front");
        if (a) { NEED(num_ok(a, 0, 50, &d), "ammo=<0..50 gives>"); s->n = (int)d; }
        if (ai) snprintf(s->extra, sizeof s->extra, "%s", ai);
        else if (s->n) snprintf(s->extra, sizeof s->extra, "%.40sAmmo", tok[1]);
        if (fr) { NEED(!strcmp(fr, "0") || !strcmp(fr, "1"), "front=0|1"); s->on = fr[0] == '1'; }
    } else if (streq_ci(c, "send") || streq_ci(c, "aware")) {
        s->kind = ST_SEND;
        if (streq_ci(c, "aware")) { NEED(nt == 1, "aware takes no options"); NAME("aware"); }
        else { NEED(nt == 2 && (streq_ci(tok[1], "aware") || streq_ci(tok[1], "pause_enemies")), "send aware|pause_enemies"); NAME(tok[1]); }
    } else if (streq_ci(c, "wave")) {
        static const char *const k[] = {"n", "from", "place", "r", "settle", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "wave <Type|any> n=<N>");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_WAVE; NAME(tok[1]);
        NEED(num_ok(opt(tok, nt, "n"), 1, 16, &d), "wave n=<1..16>"); s->n = (int)d;
        const char *f = opt(tok, nt, "from"), *pl = opt(tok, nt, "place"), *r = opt(tok, nt, "r"), *st = opt(tok, nt, "settle");
        if (f) { NEED(num_ok(f, 0, 63, &d), "from=<0..63>"); s->k = (int)d; }
        s->place = PLACE_SPAWNER; s->r = 4.0f; s->sec = 3.0f;
        if (pl) { NEED(streq_ci(pl, "spawner") || streq_ci(pl, "ring"), "place=spawner|ring"); s->place = streq_ci(pl, "ring") ? PLACE_RING : PLACE_SPAWNER; }
        if (r) { NEED(num_ok(r, 0.5, 50, &d), "r=<0.5..50>"); s->r = (float)d; }
        if (st) { NEED(num_ok(st, 0, 60, &d), "settle=<0..60>"); s->sec = (float)d; }
    } else if (streq_ci(c, "bot")) {
        static const char *const k[] = {"near", "target", "torch", 0};
        NEED(nt >= 2, "bot idle|melee|gun");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_BOT;
        if (streq_ci(tok[1], "idle")) s->on = BOT_IDLE; else if (streq_ci(tok[1], "melee")) s->on = BOT_MELEE;
        else if (streq_ci(tok[1], "gun")) s->on = BOT_GUN; else if (streq_ci(tok[1], "hold")) s->on = BOT_HOLD; else NEED(0, "bot idle|melee|gun|hold");
        const char *nr = opt(tok, nt, "near"), *tg = opt(tok, nt, "target");
        if (nr) { NEED(num_ok(nr, 0.2, 30, &d), "near=<0.2..30>"); s->near = (float)d; }
        NEED(!tg || streq_ci(tg, "nearest"), "target=nearest is the only target rule");
        const char *tc = opt(tok, nt, "torch");
        NEED(!tc, "use a separate 'torch on|off' step");
    } else if (streq_ci(c, "f1")) {   /* E5c: the F1 shadow mode while running (sho_f1_shadow_control) */
        NEED(nt == 2 || nt == 3, "f1 on|off|every=<1..60> | f1 draw on|off"); s->kind = ST_F1;
        if (nt == 3) {   /* E5d: F1 draws the world sectors (on) or the old path does (off), on the fly */
            NEED(streq_ci(tok[1], "draw") && (streq_ci(tok[2], "on") || streq_ci(tok[2], "off")), "f1 draw on|off");
            s->k = 2; s->n = streq_ci(tok[2], "on");
        }
        else if (streq_ci(tok[1], "on")) s->n = 1;
        else if (streq_ci(tok[1], "off")) s->n = 0;
        else { NEED((tok[1][0] == 'e' || tok[1][0] == 'E') && strlen(tok[1]) > 6 && !strncmp(tok[1] + 1, "very=", 5) && num_ok(tok[1] + 6, 1, 60, &d), "f1 on|off|every=<1..60>"); s->n = (int)d; }
    } else if (streq_ci(c, "visual")) {   /* f1d3: F1 drawing on / off / on per direction, the frame grids compared (bench/sho_visual.h) */
        static const char *const k[] = {"n", "settle", "name", "record", "wait", 0};
        if (!known_opts(tok, nt, 1, k, err, errn, line)) return -1;
        s->kind = ST_VISUAL; s->n = 4; s->r = 1.0f; s->k = 15; NAME("visual");
        const char *n = opt(tok, nt, "n"), *st = opt(tok, nt, "settle"), *nm = opt(tok, nt, "name"), *rc = opt(tok, nt, "record"), *w = opt(tok, nt, "wait");
        if (n) { NEED(num_ok(n, 1, 8, &d) && d == (int)d, "visual n=<1..8>"); s->n = (int)d; }
        if (st) { NEED(num_ok(st, 0, 10, &d), "visual settle=<0..10>"); s->r = (float)d; }
        if (w) { NEED(num_ok(w, 8, 120, &d) && d == (int)d, "visual wait=<frames 8..120>"); s->k = (int)d; }
        if (nm) {
            NEED(strlen(nm) <= 24, "visual name: at most 24 characters");
            for (const char *q = nm; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_' || *q == '-', "visual name: letters, digits, _ and -");
            NAME(nm);
        }
        if (rc) { NEED(num_ok(rc, 0, B_REC_MAX_FRAMES, &d) && d == (int)d, "visual record=<frames 0..64>"); s->rec = (int)d; }
    } else if (streq_ci(c, "torch")) {
        NEED(nt == 2 && (streq_ci(tok[1], "on") || streq_ci(tok[1], "off")), "torch on|off");
        s->kind = ST_TORCH; s->on = streq_ci(tok[1], "on");
    } else if (streq_ci(c, "equip") && nt == 2 && !streq_ci(tok[1], "gun") && !streq_ci(tok[1], "melee")) {
        NEED(!strchr(tok[1], '='), "equip <Item>");
        s->kind = ST_EQUIP; NAME(tok[1]);
    } else if (streq_ci(c, "press") || streq_ci(c, "equip")) {
        s->kind = ST_PRESS; s->n = 1;
        if (streq_ci(c, "equip")) {   /* D-pad up switches the weapon type (melee <-> firearm) */
            NEED(nt == 2 && (streq_ci(tok[1], "gun") || streq_ci(tok[1], "melee")), "equip gun|melee|<Item>");
            s->button = BENCH_BTN_UP; NAME("up");
        } else {
            static const char *const k[] = {"times", 0};
            NEED(nt >= 2, "press <button>");
            if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
            s->button = button_by_name(tok[1]); NEED(s->button, "press: unknown button"); NAME(tok[1]);
            const char *t = opt(tok, nt, "times");
            if (t) { NEED(num_ok(t, 1, 20, &d), "times=<1..20>"); s->n = (int)d; }
        }
    } else if (streq_ci(c, "ab")) {
        NEED(nt >= 2, "ab <switch> off,live,... | ab none");
        s->kind = ST_AB; NAME(tok[1]);
        if (!streq_ci(tok[1], "none")) {
            NEED(nt == 3, "ab <switch> <pattern>");
            char pat[64]; snprintf(pat, sizeof pat, "%s", tok[2]);
            for (char *p = strtok(pat, ","); p; p = strtok(NULL, ",")) {
                NEED(s->ab_n < B_MAX_AB, "ab: at most 8 modes");
                if (streq_ci(p, "off")) s->ab[s->ab_n++] = 0;
                else if (streq_ci(p, "live") || streq_ci(p, "on")) s->ab[s->ab_n++] = 1;
                else NEED(0, "ab modes are off and live");
            }
            NEED(s->ab_n >= 1, "ab: empty pattern");
        } else NEED(nt == 2, "ab none takes no pattern");
    } else if (streq_ci(c, "measure")) {
        static const char *const k[] = {"name", 0};
        NEED(nt >= 2 && num_ok(tok[1], 1, 300, &d), "measure <seconds 1..300>");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_MEASURE; s->sec = (float)d;
        const char *nm = opt(tok, nt, "name");
        if (nm) NAME(nm); else snprintf(s->name, sizeof s->name, "line%d", line);
    } else if (streq_ci(c, "look")) {
        static const char *const k[] = {"n", "sec", "settle", "name", "record", 0};
        if (!known_opts(tok, nt, 1, k, err, errn, line)) return -1;
        s->kind = ST_LOOK; s->n = 8; s->sec = 1.5f; s->r = 1.0f; NAME("look");
        const char *n = opt(tok, nt, "n"), *sc = opt(tok, nt, "sec"), *st = opt(tok, nt, "settle"), *nm = opt(tok, nt, "name");
        const char *rc = opt(tok, nt, "record");
        if (n) { NEED(num_ok(n, 1, 16, &d), "look n=<1..16>"); s->n = (int)d; }
        if (sc) { NEED(num_ok(sc, 0.5, 60, &d), "look sec=<0.5..60>"); s->sec = (float)d; }
        if (st) { NEED(num_ok(st, 0, 10, &d), "look settle=<0..10>"); s->r = (float)d; }
        if (nm) { NEED(strlen(nm) <= 36, "look name: at most 36 characters"); NAME(nm); }
        if (rc) { NEED(num_ok(rc, 0, B_REC_MAX_FRAMES, &d) && d == (int)d, "look record=<frames 0..64>"); s->rec = (int)d; }
    } else if (streq_ci(c, "record")) {
        static const char *const k[] = {"name", 0};
        NEED(nt >= 2 && num_ok(tok[1], 1, B_REC_MAX_FRAMES, &d) && d == (int)d, "record <frames 1..64>");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_RECORD; s->rec = (int)d; NAME("rec");
        const char *nm = opt(tok, nt, "name");
        if (nm) {
            NEED(strlen(nm) <= 24, "record name: at most 24 characters");
            for (const char *q = nm; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_' || *q == '-', "record name: letters, digits, _ and -");
            NAME(nm);
        }
    } else if (streq_ci(c, "cutscene")) {
        static const char *const k[] = {"record", 0};
        NEED(nt >= 2 && (streq_ci(tok[1], "play") || streq_ci(tok[1], "skip")), "cutscene play|skip [record=<seconds>]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_CUTSCENE; s->on = streq_ci(tok[1], "play"); NAME(tok[1]);
        const char *rc = opt(tok, nt, "record");
        if (rc) { NEED(s->on, "cutscene skip takes no record="); NEED(num_ok(rc, 0.5, 60, &d), "cutscene record=<seconds 0.5..60>"); s->sec = (float)d; }
    } else if (streq_ci(c, "igc")) {
        static const char *const k[] = {"wait", "arrival", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "igc <message> [wait=<seconds>] [arrival=0|1]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        NEED(strlen(tok[1]) <= 40, "igc message: at most 40 characters");
        for (const char *q = tok[1]; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_', "igc message: letters, digits and _");
        s->kind = ST_IGC; NAME(tok[1]); s->sec = 15.0f;
        const char *w = opt(tok, nt, "wait");
        if (w) { NEED(num_ok(w, 1, 120, &d), "igc wait=<seconds 1..120>"); s->sec = (float)d; }
        const char *ar = opt(tok, nt, "arrival");   /* anim8 */
        if (ar) { NEED(!strcmp(ar, "0") || !strcmp(ar, "1"), "igc arrival=0|1"); s->arrival = ar[0] == '1'; }
    } else if (streq_ci(c, "rec")) {
        NEED(nt == 2 && (streq_ci(tok[1], "all") || streq_ci(tok[1], "sim") || streq_ci(tok[1], "off")), "rec all|sim|off");
        s->kind = ST_REC; s->on = streq_ci(tok[1], "all") ? 1 : streq_ci(tok[1], "sim") ? 3 : 0; NAME(tok[1]);   /* anim4: 3 = F2-F4 only */
    } else if (streq_ci(c, "duel")) {
        static const char *const k[] = {"side", "tries", "state", "hold", "fresh", "igc", "down", 0};
        static const char *const acts[] = {"hit", "struck", "finish", "break", "die", "kill", 0};
        NEED(nt >= 3 && !strchr(tok[1], '=') && !strchr(tok[2], '='), "duel <Type> hit|struck|finish|break|die|kill [side=front|left|right|back] [tries=<n>] [state=<name>] [hold=<button>] [fresh=0|1] [igc=<message>]");
        if (!known_opts(tok, nt, 3, k, err, errn, line)) return -1;
        NEED(strlen(tok[1]) <= 40, "duel type: at most 40 characters");
        s->kind = ST_DUEL; NAME(tok[1]); s->k = -1;
        for (int a = 0; acts[a]; a++) if (streq_ci(tok[2], acts[a])) s->k = a;
        NEED(s->k >= 0, "duel act: hit|struck|finish|break|die|kill");
        const char *sd = opt(tok, nt, "side"), *tr = opt(tok, nt, "tries"), *st = opt(tok, nt, "state");
        s->on = 0; s->n = s->k == 4 ? 20 : s->k == 2 ? 3 : s->k == 5 ? 1 : 6;   /* die, finish, kill, the rest */   /* anim5: tries (a try: one combo, one knockdown, one 6 s window); two in a row with nothing new end it anyway */
        const char *ig = opt(tok, nt, "igc");   /* anim9: kill: the death cutscene's start message, sent only if the game's own does not come */
        if (ig) {
            NEED(s->k == 5 && !st, "duel igc= is for kill (and not with state=)");
            NEED(strlen(ig) < sizeof s->extra, "duel igc=: at most 47 characters");
            for (const char *q = ig; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_', "duel igc=: letters, digits and _");
            snprintf(s->extra, sizeof s->extra, "%s", ig);
        }
        if (sd) {
            static const char *const sides[] = {"front", "left", "right", "back", 0};
            s->on = -1; for (int a = 0; sides[a]; a++) if (streq_ci(sd, sides[a])) s->on = a;
            NEED(s->on >= 0, "duel side=front|left|right|back");
            NEED(s->k != 5, "duel kill takes no side=");
        }
        if (tr) { NEED(num_ok(tr, 1, 100, &d), "duel tries=<1..100>"); s->n = (int)d; }
        if (st) { NEED(strlen(st) < sizeof s->extra, "duel state=: at most 47 characters"); snprintf(s->extra, sizeof s->extra, "%s", st); }
        const char *ho = opt(tok, nt, "hold"), *fr = opt(tok, nt, "fresh");   /* anim8 */
        if (ho) { s->hold = button_by_name(ho); NEED(s->hold && s->hold != BENCH_BTN_CROSS, "duel hold=<button other than cross>"); NEED(s->k == 0, "duel hold= is for hit"); }
        if (fr) { NEED(!strcmp(fr, "0") || !strcmp(fr, "1"), "duel fresh=0|1"); s->fresh = fr[0] == '1'; }
        const char *dn = opt(tok, nt, "down");   /* anim10 */
        if (dn) { NEED(!strcmp(dn, "0") || !strcmp(dn, "1"), "duel down=0|1"); s->down = dn[0] == '1'; NEED(!s->down || (s->k == 0 && !s->hold), "duel down=1 is for hit (not with hold=)"); }
    } else if (streq_ci(c, "data")) {   /* anim10: data <DataTriggers key> 0|1 */
        NEED(nt == 3 && !strchr(tok[1], '=') && (!strcmp(tok[2], "0") || !strcmp(tok[2], "1")), "data <key> 0|1");
        NEED(strlen(tok[1]) <= 40, "data key: at most 40 characters");
        for (const char *q = tok[1]; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_', "data key: letters, digits and _");
        s->kind = ST_DATA; NAME(tok[1]); s->on = tok[2][0] == '1';
    } else if (streq_ci(c, "msg")) {
        static const char *const k[] = {"wait", "stick", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "msg <message> [wait=<seconds>] [stick=up|down]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        NEED(strlen(tok[1]) <= 40, "msg: at most 40 characters");
        for (const char *q = tok[1]; *q; q++) NEED(isalnum((unsigned char)*q) || *q == '_', "msg: letters, digits and _");
        s->kind = ST_MSG; NAME(tok[1]); s->sec = 5.0f;
        const char *w = opt(tok, nt, "wait");
        if (w) { NEED(num_ok(w, 0.5, 120, &d), "msg wait=<seconds 0.5..120>"); s->sec = (float)d; }
        const char *sk = opt(tok, nt, "stick");
        if (sk) { NEED(streq_ci(sk, "up") || streq_ci(sk, "down"), "msg stick=up|down"); s->on = streq_ci(sk, "up") ? 1 : 2; }
    } else if (streq_ci(c, "walk")) {   /* anim4: the stick forward for <s> seconds (run=1: Square held too) */
        static const char *const k[] = {"run", "force", "hold", 0};
        NEED(nt >= 2 && num_ok(tok[1], 0.5, 60, &d), "walk <seconds 0.5..60> [run=0|1] [hold=<button>] [force=<state>]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        s->kind = ST_MSG; NAME("-"); s->sec = (float)d; s->on = 1;
        const char *rn = opt(tok, nt, "run");
        if (rn) { NEED(!strcmp(rn, "0") || !strcmp(rn, "1"), "walk run=0|1"); s->n = rn[0] == '1'; }
        const char *ho = opt(tok, nt, "hold");   /* anim9: a button held with the stick (down = HasReloaded: out of the AR family, no HasRun) */
        if (ho) { s->hold = button_by_name(ho); NEED(s->hold && s->hold != BENCH_BTN_CROSS && s->hold != BENCH_BTN_SQUARE, "walk hold=<button other than cross and square>"); }
        const char *fo = opt(tok, nt, "force");   /* anim8: the player's state entry (08821520) once the buttons are held */
        if (fo) { NEED((s->n || s->hold) && strlen(fo) < 32, "walk force=<state> needs run=1 or hold= (a button held: the non-released family)"); snprintf(s->extra, sizeof s->extra, "%s", fo); }
    } else if (streq_ci(c, "floor")) {
        static const char *const k[] = {"sec", "fallback", 0};
        if (!known_opts(tok, nt, 1, k, err, errn, line)) return -1;
        s->kind = ST_FLOOR; NAME("floor"); s->sec = 3.0f; s->n = -1;
        const char *sc = opt(tok, nt, "sec"), *fb = opt(tok, nt, "fallback");
        if (sc) { NEED(num_ok(sc, 1, 30, &d), "floor sec=<1..30>"); s->sec = (float)d; }
        if (fb) { NEED(num_ok(fb, 0, bench_zone_count() - 1, &d), "floor fallback=<catalogue entry>"); s->n = (int)d; }
    } else if (streq_ci(c, "anim")) {
        static const char *const k[] = {"clips", "states", "grab", "generic", "only", "skip", "sec", "tail", "clip_max", "clip_only", "entered", "qte", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "anim <Type|Travis> [clips=0|1] [states=0|1] [grab=0|1] [generic=0|1] [only=a,b] [skip=a,b] [sec=<s>] [tail=<s>] [clip_max=<s>] [clip_only=a,b] [entered=a,b] [qte=mash|prompt]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        NEED(strlen(tok[1]) <= 40, "anim type: at most 40 characters");
        s->kind = ST_ANIM; NAME(tok[1]);
        s->n = ANIM_CLIPS | ANIM_STATES | ANIM_GRAB | ANIM_GENERIC; s->sec = 4.0f; s->r = 0.6f;
        s->near = 60.0f;   /* anim4: every clip to its end (anim3's 6 s cut the 36 s and 14.8 s IGC clips) */
        static const char *const fl[] = {"clips", "states", "grab", "generic"};
        for (int f = 0; f < 4; f++) {
            const char *v = opt(tok, nt, fl[f]);
            if (!v) continue;
            if (f == 2 && (!strcmp(v, "won") || !strcmp(v, "lost"))) { s->n |= ANIM_GRAB; s->grab_try = v[0] == 'w' ? 1 : 2; continue; }   /* anim7 */
            NEED(!strcmp(v, "0") || !strcmp(v, "1"), "anim clips|states|generic=0|1, grab=0|1|won|lost");
            if (v[0] == '1') s->n |= 1 << f; else s->n &= ~(1 << f);
        }
        const char *on = opt(tok, nt, "only"), *sk = opt(tok, nt, "skip"), *sc = opt(tok, nt, "sec"), *tl = opt(tok, nt, "tail"), *cm = opt(tok, nt, "clip_max");
        if (on) { NEED(strlen(on) < sizeof s->only, "anim only=: at most 63 characters"); snprintf(s->only, sizeof s->only, "%s", on); }
        if (sk) { NEED(strlen(sk) < sizeof s->skip, "anim skip=: at most 95 characters"); snprintf(s->skip, sizeof s->skip, "%s", sk); }
        if (sc) { NEED(num_ok(sc, 0.5, 30, &d), "anim sec=<0.5..30>"); s->sec = (float)d; }
        if (tl) { NEED(num_ok(tl, 0, 10, &d), "anim tail=<0..10>"); s->r = (float)d; }
        if (cm) { NEED(num_ok(cm, 0.5, 60, &d), "anim clip_max=<0.5..60>"); s->near = (float)d; }
        const char *co = opt(tok, nt, "clip_only");
        if (co) { NEED(strlen(co) < sizeof s->clip_only, "anim clip_only=: at most 63 characters"); snprintf(s->clip_only, sizeof s->clip_only, "%s", co); }
        const char *en = opt(tok, nt, "entered");
        if (en) { NEED(strlen(en) < sizeof s->entered, "anim entered=: at most 63 characters"); snprintf(s->entered, sizeof s->entered, "%s", en); }
        NEED(s->n & (ANIM_CLIPS | ANIM_STATES | ANIM_GRAB), "anim: clips, states and grab all off");
        const char *qt = opt(tok, nt, "qte");   /* anim6: the grab's QTE kind (its way: grab_mash / grab_prompt) */
        if (qt) { NEED(!strcmp(qt, "mash") || !strcmp(qt, "prompt"), "anim qte=mash|prompt"); s->k = qt[0] == 'm' ? 1 : 2; }
    } else if (streq_ci(c, "puzzle")) {   /* anim7 */
        static const char *const k[] = {"wait", 0};
        NEED(nt >= 2 && !strchr(tok[1], '='), "puzzle <name> [wait=<seconds>]");
        if (!known_opts(tok, nt, 2, k, err, errn, line)) return -1;
        NEED(streq_ci(tok[1], "flauros"), "puzzle: only flauros (the one page a cutscene's end opens on the stand's path)");
        s->kind = ST_PUZZLE; NAME("flauros"); s->sec = 30.0f;
        const char *w = opt(tok, nt, "wait");
        if (w) { NEED(num_ok(w, 1, 120, &d), "puzzle wait=<seconds 1..120>"); s->sec = (float)d; }
    } else if (streq_ci(c, "end")) {
        NEED(nt == 1, "end takes no options"); s->kind = ST_END;
    } else {
        snprintf(err, errn, "line %d: unknown command '%s'", line, c); return -1;
    }
#undef NEED
#undef NAME
    return 1;
}
/* Scenario text -> steps. 0 = ok; else `err` says which line. The first step
 * must enter a zone (a scenario always starts from a known place). */
int sho_bench_parse(const char *text, char *err, size_t errn){
    memset(&scen, 0, sizeof scen);
    scen.hash = fnv(2166136261u, text, strlen(text));
    int line = 0;
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n');
        const size_t n = e ? (size_t)(e - p) : strlen(p);
        char buf[256];
        line++;
        if (n >= sizeof buf) { snprintf(err, errn, "line %d: longer than 255 characters", line); return -1; }
        memcpy(buf, p, n); buf[n] = 0;
        for (char *q = buf; *q; q++) if (*q == '\r') *q = 0;
        if (scen.nsteps >= B_MAX_STEPS) { snprintf(err, errn, "more than %d steps", B_MAX_STEPS); return -1; }
        const int r = parse_line(buf, line, &scen.s[scen.nsteps], err, errn);
        if (r < 0) return -1;
        if (r) scen.nsteps++;
        p += n; if (*p) p++;
    }
    if (!scen.nsteps) { snprintf(err, errn, "no steps"); return -1; }
    /* settings (seed, cheats, cutscene mode) may come first: an arrival cutscene of
     * the first zone is then already played, not skipped (bench10d: IGC_5, IGC_6) */
    {   int f = 0;
        while (f < scen.nsteps && (scen.s[f].kind == ST_SEED || scen.s[f].kind == ST_CHEAT || scen.s[f].kind == ST_CUTSCENE || scen.s[f].kind == ST_REC)) f++;
        if (f >= scen.nsteps || scen.s[f].kind != ST_ZONE) { snprintf(err, errn, "line %d: the first step after the settings must be 'zone'", f < scen.nsteps ? scen.s[f].line : line); return -1; } }
    if (scen.s[scen.nsteps - 1].kind != ST_END) {
        if (scen.nsteps >= B_MAX_STEPS) { snprintf(err, errn, "no room for the final end"); return -1; }
        memset(&scen.s[scen.nsteps], 0, sizeof scen.s[0]); scen.s[scen.nsteps].kind = ST_END; scen.s[scen.nsteps].line = line + 1; scen.nsteps++;
    }
    snprintf(scen.tag, sizeof scen.tag, "%08X", (unsigned)scen.hash);
    return 0;
}
int sho_bench_step_count(void){ return scen.nsteps; }
const char *sho_bench_step_kind(int i){ return i >= 0 && i < scen.nsteps ? st_name[scen.s[i].kind] : ""; }
/* ---- progress / resume -------------------------------------------------------- */
static void progress_write(int in_step, int done){
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "bench-progress.txt");
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "SHO_BENCH 1 hash=%08X step=%d phase=%d in_step=%d done=%d anomalies=%d\n",
            (unsigned)scen.hash, B.step, B.phase_id, in_step, done, B.anomalies);
    fclose(f);
}
/* 0 = fresh start, 1 = resume at B.step, 2 = this scenario already finished. */
static int progress_read(void){
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "bench-progress.txt");
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    unsigned hash = 0; int step = 0, phase = 0, in_step = 0, done = 0, anomalies = 0;
    const int ok = fscanf(f, "SHO_BENCH 1 hash=%X step=%d phase=%d in_step=%d done=%d anomalies=%d",
                          &hash, &step, &phase, &in_step, &done, &anomalies) == 6;
    fclose(f);
    if (!ok || hash != scen.hash || step < 0 || step >= scen.nsteps) return 0;
    if (done) return 2;
    B.phase_id = phase; B.anomalies = anomalies; B.step = step;
    if (in_step) {
        B.resumed = 1;
        b_anomaly("crash_or_hang", step);
        const int a = anim_resume_step(step);   /* anim2: an anim step goes on from its next item, the crashed one blacklisted */
        if (a >= 0) { B.step = a; return 1; }
        int z = step + 1;
        while (z < scen.nsteps && scen.s[z].kind != ST_ZONE && scen.s[z].kind != ST_END) z++;
        B.step = z;
    } else {   /* anim7: a planned exit (the game's death): on from this step, no anomaly */
        B.resumed = 2;
        char line[160]; snprintf(line, sizeof line, "BENCH RESUME planned step=%d (after a planned death; the settings of the steps before it apply)", step);
        b_emit(line);
    }
    return 1;
}

/* ---- the measured window ---------------------------------------------------------- */
static int cmp_u32(const void *a, const void *b){ const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static int count_alive(bench_enemy *e, int n){ int a = 0; for (int i = 0; i < n; i++) a += e[i].alive != 0; return a; }
static float b_sqrt(float d){ if (d <= 0.0f) return 0.0f; float r = d > 1.0f ? d : 1.0f; for (int k = 0; k < 20; k++) r = 0.5f * (r + d / r); return r; }
/* Ground direction (fx, fz) turned by `a` radians (0..2pi): cos/sin from a
 * series on [-pi, pi]; a zero direction becomes +z. */
static void b_turn(float fx, float fz, float a, float *ox, float *oz){
    const float l = fx * fx + fz * fz;
    if (l < 1e-6f) { fx = 0.0f; fz = 1.0f; } else { const float r = b_sqrt(l); fx /= r; fz /= r; }
    const float t = a > 3.14159265f ? a - 6.2831853f : a, t2 = t * t;
    const float sn = t * (1.0f - t2 / 6.0f * (1.0f - t2 / 20.0f * (1.0f - t2 / 42.0f * (1.0f - t2 / 72.0f))));
    const float cs = 1.0f - t2 / 2.0f * (1.0f - t2 / 12.0f * (1.0f - t2 / 30.0f * (1.0f - t2 / 56.0f * (1.0f - t2 / 90.0f))));
    *ox = fx * cs + fz * sn; *oz = fz * cs - fx * sn;
}
/* Ground distance from the player to the nearest live enemy, -1 without one. */
static float nearest_live(const bench_enemy *e, int n, const bench_player *p){
    float best = -1.0f;
    for (int i = 0; p->valid && i < n; i++) if (e[i].alive) {
        const float dx = e[i].x - p->x, dz = e[i].z - p->z, d = b_sqrt(dx * dx + dz * dz);
        if (best < 0.0f || d < best) best = d;
    }
    return best;
}
/* Hits and kills: compare the enemy list with the previous sample. An enemy
 * that leaves the AI list or reaches life state 3/4 died (the game
 * unregisters a monster when it starts dying). */
static void combat_sample(const bench_enemy *e, int n){
    for (int t = 0; t < B.ntrk; t++) {
        int found = -1;
        for (int i = 0; i < n; i++) if (e[i].id == B.trk[t].id) { found = i; break; }
        const int was_live = B.trk[t].life <= 2;
        if (found < 0 || e[found].life >= 3) { if (was_live) B.kills++; B.trk[t].life = 4; continue; }
        if (e[found].health < B.trk[t].hp - 0.001f) { B.hits++; B.damage += B.trk[t].hp - e[found].health; }
        B.trk[t].hp = e[found].health; B.trk[t].life = e[found].life;
    }
    for (int i = 0; i < n; i++) {
        int known = 0;
        for (int t = 0; t < B.ntrk; t++) if (B.trk[t].id == e[i].id) { known = 1; break; }
        if (!known && B.ntrk < B_MAX_ENEMIES) { B.trk[B.ntrk].id = e[i].id; B.trk[B.ntrk].hp = e[i].health; B.trk[B.ntrk].life = e[i].life; B.ntrk++; }
    }
}
static void win_reset(void){
    memset(B.dt_b, 0, sizeof B.dt_b); B.dt_jump = 0; B.dt_prev = 0; if (vrwg_pace_reset) vrwg_pace_reset();   /* vrw214 */
    B.frames = B.over50 = 0; B.sum_us = 0; B.max_us = 0; B.enemies_max = 0; B.fx_sets_max = B.fx_part_max = B.ammo_regives = 0;
    B.win_at = B.now;
    if (vrw_point_begin) vrw_point_begin();   /* vrw139 */
    B.ntrk = 0; B.hits = B.kills = B.attack_frames = B.pinned = 0; B.damage = 0.0f; B.near_min = -1.0f;
    bench_enemy e[B_MAX_ENEMIES]; combat_sample(e, bench_enemies(e, B_MAX_ENEMIES));
}
/* Every enemy the AI knows: id, life state, alert, hidden body, health,
 * position and ground distance to the player. */
static void log_enemies(const char *at){
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    bench_player p; bench_player_read(&p);
    char line[2048];
    int o = snprintf(line, sizeof line, "BENCH ENEMIES step=%d at=%s n=%d alive=%d player=(%.2f,%.2f,%.2f)", B.step, at, n, count_alive(e, n), p.x, p.y, p.z);
    for (int i = 0; i < n && o > 0 && o < (int)sizeof line - 120; i++) {
        const float dx = e[i].x - p.x, dz = e[i].z - p.z;
        o += snprintf(line + o, sizeof line - (size_t)o, " [%08X life=%d alert=%d hidden=%d hp=%.1f at=(%.2f,%.2f,%.2f) d=%.1f]",
                      (unsigned)e[i].id, e[i].life, e[i].alert, e[i].hidden, e[i].health, e[i].x, e[i].y, e[i].z,
                      p.valid ? b_sqrt(dx * dx + dz * dz) : -1.0f);
    }
    b_emit(line);
}
static uint32_t state_hash(int *alive_out){
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    bench_player p; bench_player_read(&p);
    uint32_t h = 2166136261u;
    const uint32_t r = bench_rand_state(); h = fnv(h, &r, sizeof r);
    const int alive = count_alive(e, n); h = fnv(h, &alive, sizeof alive);
    int32_t q[3] = { (int32_t)(p.x * 4.0f), (int32_t)(p.y * 4.0f), (int32_t)(p.z * 4.0f) };
    if (p.valid) h = fnv(h, q, sizeof q);
    /* enemy positions, order-free: sum and xor of quantised coordinates */
    int32_t sx = 0, sz = 0; uint32_t x = 0;
    for (int i = 0; i < n; i++) if (e[i].alive) {
        const int32_t ex = (int32_t)(e[i].x * 2.0f), ez = (int32_t)(e[i].z * 2.0f);
        sx += ex; sz += ez; x ^= (uint32_t)ex * 2654435761u ^ (uint32_t)ez;
    }
    h = fnv(h, &sx, sizeof sx); h = fnv(h, &sz, sizeof sz); h = fnv(h, &x, sizeof x);
    if (alive_out) *alive_out = alive;
    return h;
}
static void win_frame(void){
    const uint32_t us = B.frame_dt;
    if (!us) return;
    if (B.frames < B_MAX_FRAMES) B.frame_us[B.frames] = us;
    B.frames++; B.sum_us += us;
    if (us > B.max_us) B.max_us = us;
    if (us > 50000u) B.over50++;
    B.dt_b[us <= 17500u ? 0 : us <= 20000u ? 1 : us <= 25000u ? 2 : us <= 34000u ? 3 : 4]++;   /* vrw214 */
    if (B.dt_prev && (us > B.dt_prev + 4000u || B.dt_prev > us + 4000u)) B.dt_jump++;
    B.dt_prev = us;
    if ((B.frame_no & 7u) == 0) {
        unsigned sets, parts; bench_fx(&sets, &parts);
        if (sets > B.fx_sets_max) B.fx_sets_max = sets;
        if (parts > B.fx_part_max) B.fx_part_max = parts;
        bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES), a = count_alive(e, n);
        if (a > B.enemies_max) B.enemies_max = a;
        combat_sample(e, n);
        bench_player p; bench_player_read(&p);
        const float d = nearest_live(e, n, &p);
        if (d >= 0.0f && (B.near_min < 0.0f || d < B.near_min)) B.near_min = d;
    }
}
static void win_row(const char *label, const char *ab, int enemies_line){
    const unsigned n = B.frames < B_MAX_FRAMES ? B.frames : B_MAX_FRAMES;
    qsort(B.frame_us, n, sizeof B.frame_us[0], cmp_u32);
#define PCT(p) (n ? B.frame_us[(unsigned)((n - 1) * (p) / 100)] / 1000.0 : 0.0)
    unsigned sets, parts; bench_fx(&sets, &parts);
    { bench_enemy e[B_MAX_ENEMIES]; combat_sample(e, bench_enemies(e, B_MAX_ENEMIES)); }
    int alive = 0; const uint32_t h = state_hash(&alive);
    if (alive > B.enemies_max) B.enemies_max = alive;
    const int ammo = B.gun_ammo[0] ? bench_item_count(B.gun_ammo) : -1;
    const char *zone = B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-";
    char weapon[48]; bench_equipped(weapon, sizeof weapon);
    if (!weapon[0]) snprintf(weapon, sizeof weapon, "fists");
    B.phase_id++;
    char line[700];
    snprintf(line, sizeof line,
             "BENCH PHASE id=%d scen=%s step=%d name=%s zone=%s ab=%s bot=%s weapon=%s frames=%u avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f "
             "over50=%u enemies=%d enemies_max=%d fx_live=%u fx_max=%u particles=%u particles_max=%u ammo=%d ammo_given=%u restarts=%u "
             "hits=%u kills=%u damage=%.1f near_min=%.1f attack_frames=%u pinned=%u hash=%08X",
             B.phase_id, scen.tag, B.step, label, zone, ab, bot_name[B.bot], weapon, B.frames, B.frames ? B.sum_us / 1000.0 / B.frames : 0.0,
             PCT(50), PCT(95), PCT(99), B.max_us / 1000.0, B.over50, alive, B.enemies_max, sets, B.fx_sets_max, parts, B.fx_part_max,
             ammo, B.ammo_regives, B.restarts, B.hits, B.kills, B.damage, B.near_min, B.attack_frames, B.pinned, (unsigned)h);
    b_emit(line);
    if (vrw_point_end) vrw_point_end(label, B.cur_zone >= 0 ? (unsigned)B.cur_zone : 0u);   /* vrw139: the row's VRW POINT */
    {   /* vrw214: the frame intervals of this row, and the way to the screen */
        char dl[220];
        snprintf(dl, sizeof dl, "BENCH DT name=%s le17_5=%u le20=%u le25=%u le34=%u gt34=%u jump4ms=%u",
                 label, B.dt_b[0], B.dt_b[1], B.dt_b[2], B.dt_b[3], B.dt_b[4], B.dt_jump);
        b_emit(dl);
        memset(B.dt_b, 0, sizeof B.dt_b); B.dt_jump = 0;
        if (vrwg_pace_report) vrwg_pace_report(label);
    }
    if (enemies_line) log_enemies(label);
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "bench.csv");
    FILE *f = fopen(path, "r"); const int header = !f; if (f) fclose(f);
    f = fopen(path, "a");
    if (f) {
        if (header) fputs("id,scen,step,name,zone,ab,bot,weapon,frames,avg_ms,p50_ms,p95_ms,p99_ms,max_ms,over50,enemies,enemies_max,fx_live,fx_max,particles,particles_max,ammo,ammo_given,restarts,hits,kills,damage,near_min,attack_frames,hash\n", f);
        fprintf(f, "%d,%s,%d,%s,%s,%s,%s,%s,%u,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%d,%d,%u,%u,%u,%u,%d,%u,%u,%u,%u,%.1f,%.1f,%u,%08X\n",
                B.phase_id, scen.tag, B.step, label, zone, ab, bot_name[B.bot], weapon, B.frames, B.frames ? B.sum_us / 1000.0 / B.frames : 0.0,
                PCT(50), PCT(95), PCT(99), B.max_us / 1000.0, B.over50, alive, B.enemies_max, sets, B.fx_sets_max, parts, B.fx_part_max,
                ammo, B.ammo_regives, B.restarts, B.hits, B.kills, B.damage, B.near_min, B.attack_frames, (unsigned)h);
        fclose(f);
    }
#undef PCT
}

/* ---- the script lane: one tap at a time, keyed on pad polls --------------------- */
#define TAP_DOWN_POLLS 4u
#define TAP_GAP_POLLS  6u
static int tap(uint32_t btn){
    const uint32_t polls = bench_input_polls();
    if (B.tap_btn || polls < B.tap_free_at) return 0;
    B.tap_btn = btn; B.tap_down_until = polls + TAP_DOWN_POLLS; return 1;
}
static uint32_t tap_buttons(void){
    if (!B.tap_btn) return 0;
    const uint32_t polls = bench_input_polls();
    if (polls >= B.tap_down_until) { B.tap_btn = 0; B.tap_free_at = polls + TAP_GAP_POLLS; return 0; }
    return B.tap_btn;
}
static int tap_idle(void){ return !B.tap_btn && bench_input_polls() >= B.tap_free_at; }
/* ---- the bot ----------------------------------------------------------------------- */
/* melee: lock on (R held), walk at the nearest live enemy until it is within
 * `near`, then attack (Cross 4 polls of every 14). gun: aim (R) and fire
 * (Cross 4 polls of every 24), every 8th shot a reload (D-pad down); the
 * remembered ammo item is given again whenever fewer than 8 rounds are left
 * (checked every 10 s). With no enemy the gun fires into the air. */
static void bot_drive(uint32_t *buttons, uint8_t *sy){
    if (B.bot == BOT_IDLE) return;
    if ((B.frame_no & 3u) == 0) {
        bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
        bench_player p; bench_player_read(&p);
        B.nearest = 0; B.nearest_d = 1e30f;
        for (int i = 0; p.valid && i < n; i++) if (e[i].alive) {
            const float dx = e[i].x - p.x, dz = e[i].z - p.z, d2 = dx * dx + dz * dz;
            if (d2 < B.nearest_d) { B.nearest_d = d2; B.nearest = 1; }
        }
        if (B.nearest) { float d = B.nearest_d, r = d > 1.0f ? d : 1.0f; for (int k = 0; k < 12; k++) r = 0.5f * (r + d / r); B.nearest_d = r; }
    }
    const uint32_t ph = bench_input_polls() - B.bot_t0;
    if (B.bot == BOT_MELEE) {
        if (!B.nearest) return;
        *buttons |= BENCH_BTN_R;
        if (B.nearest_d > B.bot_near) *sy = 40;
        else if (ph % 14u < 4u) { *buttons |= BENCH_BTN_CROSS; B.attack_frames++; }
        return;
    }
    *buttons |= BENCH_BTN_R;
    if (B.bot == BOT_HOLD) { *buttons |= BENCH_BTN_CROSS; B.attack_frames++; return; }   /* vrw205: no pauses, no reload */
    if (ph % 24u < 4u) {
        const int reload = (ph / 24u) % 8u == 7u;
        *buttons |= reload ? BENCH_BTN_DOWN : BENCH_BTN_CROSS;
        if (!reload) B.attack_frames++;
    }
    if (B.gun_ammo[0] && B.now - B.ammo_at > 10000000ull) {
        B.ammo_at = B.now;
        if (bench_item_count(B.gun_ammo) < 8 && bench_give(B.gun_ammo, 0)) B.ammo_regives++;
    }
}

/* ---- steps ---------------------------------------------------------------------------- */
static int playable(void){ return B.sc.ready && !B.sc.cutscene && !B.sc.busy; }
static void step_start(void){
    B.sub = 0; B.step_at = B.sub_at = B.now; B.tries = B.presses = 0; B.notready_since = 0;
    B.cheat_fix = 0; B.ab_i = 0; B.restarts = 0; B.ui_at = 0;
    progress_write(1, 0);
    char line[160];
    const bench_step *s = &scen.s[B.step];
    snprintf(line, sizeof line, "BENCH STEP %d line=%d %s %s", B.step, s->line, st_name[s->kind], s->name);
    bench_log_line(line);
    snprintf(line, sizeof line, "BENCH STEP %d/%d  %s %s", B.step + 1, scen.nsteps, st_name[s->kind], s->name);
    bench_status(line);
}
static void next_step(void){ if (B.step < scen.nsteps - 1) B.step++; step_start(); }
static void skip_to_next_zone(void){
    rec_close();
    int z = B.step + 1;
    while (z < scen.nsteps - 1 && scen.s[z].kind != ST_ZONE) z++;
    if (z > scen.nsteps - 1) z = scen.nsteps - 1;
    B.step = z; step_start();
}
void sho_f1_shadow_finish(void) __attribute__((weak));
static void finish(void){
    rec_close();
    anim_abort("done");
    if (sho_f1_shadow_finish) sho_f1_shadow_finish();   /* E5c: the last zone's F1 report (final=1) */
    char line[160];
    snprintf(line, sizeof line, "BENCH DONE scen=%s phases=%d anomalies=%d resumed=%d", scen.tag, B.phase_id, B.anomalies, B.resumed);
    b_emit(line);
    progress_write(0, 1);
    B.state = BS_DONE;
    if (B.nograb) { bench_player_nograb(0); B.nograb = 0; }
    snprintf(line, sizeof line, "BENCH DONE  %d PHASES  %d ANOMALIES  YOU CAN EXIT THE GAME", B.phase_id, B.anomalies);
    bench_status(line);
}
/* An in-engine cutscene with `cutscene play`: let it run (it shows characters
 * and effects gameplay never does) and, with record=<s>, record one frame
 * every <s> seconds into L<index>_<zone>_igc<n>.shrec. Not while a look's
 * file is open (one recorder file at a time; arrival cutscenes come before the
 * look records). 1 = handled; 0 = skip it after all (too long). */
static int igc_play(void){
    char line[200];
    static char igc_zone[48];   /* the zone it plays in (a cutscene's end can change the zone) */
    if (!B.igc_since) {
        B.igc_since = B.now; B.igc_last = 0; B.igc_frames = 0; B.igc_seq++; B.igc_norec = B.rec_open;
        bench_zone_active(igc_zone, sizeof igc_zone);
        if (!igc_zone[0]) snprintf(igc_zone, sizeof igc_zone, "%s", B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "nozone");
        snprintf(line, sizeof line, "BENCH IGC start step=%d zone=%s index=%d seq=%d record=%s", B.step,
                 igc_zone, B.cur_zone, B.igc_seq, !B.cut_every_us ? "off" : B.igc_norec ? "busy" : "on");
        b_emit(line);
    }
    B.igc_gone = 0;
    if (B.now - B.igc_since > B_IGC_MAX_US) {
        if (!B.igc_long) { B.igc_long = 1; b_anomaly("igc_too_long_ms", (long)((B.now - B.igc_since) / 1000)); }
        return 0;
    }
    B.notready_since = B.now; B.cut_since = 0;   /* playing it is the plan, not a stall */
    if (B.rec_on && B.now - B.rec_at > B_REC_MAX_US) { b_anomaly("rec_timeout_ms", (long)((B.now - B.rec_at) / 1000)); B.rec_on = 0; B.igc_norec = 1; }
    if (B.cut_every_us && !B.igc_norec && !B.rec_on && B.now - B.igc_last >= B.cut_every_us) {
        char file[96], view[32];
        snprintf(file, sizeof file, "L%03d_%.40s_igc%d", B.cur_zone, igc_zone, B.igc_seq);
        snprintf(view, sizeof view, "igc_%d", B.igc_frames + 1);
        const int r = bench_rec_begin(file, view, 1u);
        B.igc_last = B.now;
        if (r == 1) { B.rec_on = 1; B.rec_open = 1; B.rec_views++; B.rec_at = B.now; B.igc_frames++; }
        else if (r == -2) rec_out_of_memory();
        else if (r < 0) { if (!B.rec_fail++) b_anomaly("rec_unavailable", 0); B.igc_norec = 1; }
        else b_anomaly("rec_refused", 0);
    }
    return 1;
}
/* The cutscene camera has been gone for a second: the cutscene is over. */
static void igc_check_end(void){
    if (!B.igc_since) return;
    if (B.sc.cutscene && !B.sc.fmv) { B.igc_gone = 0; return; }
    if (!B.igc_gone) { B.igc_gone = B.now; return; }
    if (B.now - B.igc_gone < B_IGC_GONE_US) return;
    char line[200];
    snprintf(line, sizeof line, "BENCH IGC end step=%d zone=%s seq=%d ms=%.0f frames=%d skipped=%d", B.step,
             B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", B.igc_seq, (B.igc_gone - B.igc_since) / 1000.0, B.igc_frames, B.igc_long);
    b_emit(line);
    if (!B.igc_norec && B.rec_open) rec_close();
    B.igc_since = 0; B.igc_long = 0; B.igc_gone = 0;
}
/* Not in gameplay: skip a cutscene (Start, then Circle: the game's own skip),
 * close a map or menu left open (Circle), as the location run does. An
 * in-engine cutscene plays instead with `cutscene play`. */
static void not_ready_help(void){
    if (B.sc.cutscene && !B.sc.fmv && B.cut_play && igc_play()) return;
    /* an FMV is skipped even while the zone still counts as loading (bench6d:
     * IntroRoad's movie ran through the whole 33 s "load" untouched) */
    if ((B.sc.loading || B.sc.busy) && !B.sc.fmv) { B.cut_since = 0; B.notready_since = 0; return; }
    if (B.sc.cutscene) {
        if (!B.cut_since) { B.cut_since = B.now; B.cut_taps = 0; }
        if (B.now - B.cut_since > 4000000ull && B.now - B.cut_at > 1500000ull && B.cut_taps < 8u) {
            if (tap(B.cut_taps % 2u ? BENCH_BTN_CIRCLE : BENCH_BTN_START)) {
                B.cut_at = B.now;
                if (!B.cut_taps) b_emit("BENCH NOTE cutscene: Start then Circle to skip");
                B.cut_taps++;
            }
        }
        return;
    }
    B.cut_since = 0;
    if (B.sc.ready) return;
    if (B.sc.flow == B_FLOW_PUZZLE || B.sc.flow == B_FLOW_FLAUROS) { B.ui_at = 0; return; }   /* anim7: Circle on the Flauros page is MsgUiSelectFail (anim6 run1: one every 3 s, 90 s) */
    if (!B.ui_at) B.ui_at = B.now;
    if (B.now - B.ui_at > 10000000ull && tap(BENCH_BTN_CIRCLE)) { B.ui_at = B.now - 7000000ull; B.ui_taps++; }
}
static void log_zone_arrival(const bench_step *s){
    bench_spawner sp[B_MAX_SPAWNERS]; const int ns = bench_spawners(sp, B_MAX_SPAWNERS);
    bench_enemy e[B_MAX_ENEMIES]; const int ne = bench_enemies(e, B_MAX_ENEMIES);
    bench_player p; bench_player_read(&p);
    char line[600];
    bench_heap h; bench_heap_read(&h);
    int o = snprintf(line, sizeof line, "BENCH ZONE step=%d zone=%s group=%s index=%d load_ms=%.0f enemies=%d spawners=%d player=(%.2f,%.2f,%.2f) torch=%d flow=%08X "
                     "heap_used=%ld heap_free=%ld free_user=%ld types=",
                     B.step, bench_zone_name(B.cur_zone), bench_zone_group(B.cur_zone), B.cur_zone, B.load_us / 1000.0,
                     count_alive(e, ne), ns, p.x, p.y, p.z, p.torch_on, (unsigned)B.sc.flow, h.used, h.free_in_heap, h.free_user);
    for (int i = 0; i < ns && o > 0 && o < (int)sizeof line - 40; i++) o += snprintf(line + o, sizeof line - (size_t)o, "%s%s", i ? "," : "", sp[i].type);
    (void)s;
    b_emit(line);
    log_enemies("zone");
}
static void st_zone(const bench_step *s){
    if (s->kind == ST_ZONE && s->zone == -2) {   /* vrw165: "zone here": the player is already where he wants, no entry */
        if (!playable()) return;
        B.cur_zone = -1; B.load_us = 0;
        log_zone_arrival(s);
        next_step(); return;
    }
    int index = s->kind == ST_RELOAD ? B.cur_zone : s->zone;
    if (index < 0) { b_anomaly("reload_without_zone", 0); next_step(); return; }
    if (s->kind == ST_ZONE && B.alias_to >= 0 && index == B.alias_from) index = B.alias_to;   /* anim4 floor: no floor there */
    switch (B.sub) {
    case 0:   /* queue the preset entry when the menu's command path is free */
        if (B.sc.ready && !B.sc.busy && !B.sc.cutscene && bench_zone_enter(index)) { B.cur_zone = index; B.zone_igc_seq = B.igc_seq; B.cmd_at = B.now; B.load_us = 0; B.sub = 1; B.sub_at = B.now; return; }
        if (B.now - B.step_at > B_LOAD_MAX_US) { b_anomaly("zone_command_not_taken_ms", (long)((B.now - B.step_at) / 1000)); skip_to_next_zone(); }
        return;
    case 1:   /* loading; the load ends when the loader drains (ready), then the 5 s guard */
        if (!B.load_us && B.sc.busy && B.sc.ready && B.now - B.cmd_at > 100000ull) B.load_us = B.now - B.cmd_at;
        if (B.now - B.cmd_at > B_LOAD_MAX_US) { b_anomaly("load_timeout_ms", (long)((B.now - B.cmd_at) / 1000)); skip_to_next_zone(); return; }
        if (B.now - B.cmd_at < 300000ull || B.sc.busy || !B.sc.ready) return;
        if (!B.load_us) B.load_us = B.now - B.cmd_at;
        B.sub = 2; B.sub_at = B.now; return;
    case 2:   /* wanted cheats again (the preset resets level state) */
        for (int r = 0; r < 2; r++) {
            if (B.want_cheat[r] < 0) continue;
            const int st = bench_cheat_get(r);
            if (st < 0 || st == B.want_cheat[r]) continue;
            if (B.sc.busy) return;
            if (++B.cheat_fix > 6) { b_anomaly("cheat_not_applied", r); B.want_cheat[r] = -1; continue; }
            bench_cheat_toggle(r); return;
        }
        log_zone_arrival(s);
        next_step(); return;
    }
}
/* The active zone's spawners of `name` ("any", a part of the type, or with
 * `exact` the type after "CEnemyBehaviour."): the generic (designer) spawners,
 * and only when there is none of them the streets' recyclers. Returns how
 * many; `*all` = spawners in the zone. */
static int pick_spawners(const char *name, int exact, bench_spawner *pick, int *all){
    bench_spawner sp[B_MAX_SPAWNERS]; const int ns = bench_spawners(sp, B_MAX_SPAWNERS);
    int np = 0;
    if (all) *all = ns;
    for (int pass = 0; pass < 2 && !np; pass++)
        for (int i = 0; i < ns; i++) {
            if (sp[i].recycler != pass) continue;
            const char *t = strchr(sp[i].type, '.');
            if (exact ? streq_ci(t ? t + 1 : sp[i].type, name) : streq_ci(name, "any") || contains_ci(sp[i].type, name)) pick[np++] = sp[i];
        }
    return np;
}
static void st_wave(const bench_step *s){
    bench_enemy e[B_MAX_ENEMIES];
    switch (B.sub) {
    case 0: {
        bench_spawner pick[B_MAX_SPAWNERS]; int ns;
        const int np = pick_spawners(s->name, 0, pick, &ns);
        if (!np) { b_anomaly("wave_no_spawner", ns); next_step(); return; }
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        B.nbefore = 0;
        for (int i = 0; i < n; i++) B.before[B.nbefore++] = e[i].id;
        B.wave_queued = 0;
        for (int i = 0; i < s->n; i++) B.wave_queued += bench_spawn(pick[(s->k + i) % np].id);
        char line[200];
        snprintf(line, sizeof line, "BENCH WAVE_QUEUE step=%d type=%s n=%d queued=%d spawners=%d first=%s", B.step, s->name, s->n, B.wave_queued, np, pick[s->k % np].type);
        b_emit(line);
        if (!B.wave_queued) { b_anomaly("wave_queue_refused", 0); next_step(); return; }
        B.sub = 1; B.sub_at = B.now; return; }
    case 1: {   /* wait for the game to create them */
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        int fresh = 0;
        for (int i = 0; i < n; i++) {
            int old = 0;
            for (int j = 0; j < B.nbefore; j++) if (B.before[j] == e[i].id) old = 1;
            fresh += !old && e[i].alive;
        }
        B.wave_new = fresh;
        if (fresh >= B.wave_queued && !bench_spawn_pending()) { B.sub = 2; B.sub_at = B.now; return; }
        if (B.now - B.sub_at > B_SPAWN_WAIT_US) {
            b_anomaly("wave_short", fresh);
            char line[160]; snprintf(line, sizeof line, "BENCH NOTE wave got=%d want=%d pending=%d", fresh, B.wave_queued, bench_spawn_pending());
            b_emit(line);
            B.sub = 2; B.sub_at = B.now;
        }
        return; }
    case 2: {   /* placement and the positions for the record */
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        bench_player p; bench_player_read(&p);
        char line[512];
        int o = snprintf(line, sizeof line, "BENCH WAVE step=%d type=%s new=%d alive=%d place=%s at=", B.step, s->name, B.wave_new,
                         count_alive(e, n), s->place == PLACE_RING ? "ring" : "spawner");
        int k = 0;
        for (int i = 0; i < n; i++) {
            int old = 0;
            for (int j = 0; j < B.nbefore; j++) if (B.before[j] == e[i].id) old = 1;
            if (old || !e[i].alive) continue;
            if (s->place == PLACE_RING && p.valid) {
                /* even angles from the player's facing, radius r */
                const float a = 6.2831853f * (float)k / (float)(B.wave_new > 0 ? B.wave_new : 1);
                float dx, dz; b_turn(p.fx, p.fz, a, &dx, &dz);
                const int r = bench_enemy_place(e[i].id, p.x + dx * s->r, p.y, p.z + dz * s->r);
                if (r <= 0) b_anomaly(r < 0 ? "place_unavailable" : "place_failed", k);
                if (r < 0) { /* not in this build: leave the rest where they spawned */ }
            }
            k++;
            if (o > 0 && o < (int)sizeof line - 48) o += snprintf(line + o, sizeof line - (size_t)o, "(%.2f,%.2f,%.2f)", e[i].x, e[i].y, e[i].z);
        }
        b_emit(line);
        B.sub = 3; B.sub_at = B.now; return; }
    case 3:
        if (B.now - B.sub_at >= (uint64_t)(s->sec * 1e6f)) { log_enemies("wave"); next_step(); }
        return;
    }
}
/* Torch to `want` with Circle taps, checked against the player's torch state
 * 45 polls after each tap; 1 = done (matched or given up). */
int sho_f1_torch_lit(void) __attribute__((weak));   /* sho_f1_shadow.c */
/* f1d3b: the torch is on when the player's bytes say so OR the renderer drew its lamp pass /
 * torch section (the bytes alone missed the beam in MO_1_Room500_D after its cutscene) */
static int b_lit(void){ return sho_f1_torch_lit ? sho_f1_torch_lit() : -1; }
static int torch_now(const bench_player *p){ return p->torch_on || b_lit() == 1; }
/* f1d6: Circle until the renderer draws no torch light (1 = done or given up after 4 taps) */
static int lit_off(void){
    if (b_lit() != 1 && tap_idle()) return 1;
    if (B.tap_btn || bench_input_polls() < B.tap_free_at + 45u * (B.tries > 0)) return 0;
    if (b_lit() != 1) return 1;
    if (B.tries >= 4) { b_anomaly("visual_torch_failed", 1); return 1; }
    if (tap(BENCH_BTN_CIRCLE)) B.tries++;
    return 0;
}
static int torch_to(int want, const char *why){
    bench_player p; bench_player_read(&p);
    if (!p.valid) { if (B.now - B.sub_at > 5000000ull) { b_anomaly("torch_no_player", 0); return 1; } return 0; }
    if (torch_now(&p) == want && tap_idle()) return 1;
    if (B.tap_btn || bench_input_polls() < B.tap_free_at + 45u * (B.tries > 0)) return 0;
    if (torch_now(&p) == want) return 1;
    if (B.tries >= 4) { b_anomaly(why, want); return 1; }
    if (tap(BENCH_BTN_CIRCLE)) B.tries++;
    return 0;
}
static void st_measure(const bench_step *s){
    const int modes = B.ab_armed ? B.ab_n : 1;
    char ab[64];
    if (B.ab_armed) snprintf(ab, sizeof ab, "%s:%s", B.ab_sw, B.ab[B.ab_i] ? "live" : "off");
    else snprintf(ab, sizeof ab, "-");
    switch (B.sub) {
    case 0:   /* apply this mode */
        if (B.ab_armed) {
            if (B.ab_torch) { if (!torch_to(B.ab[B.ab_i], "ab_torch_failed")) return; }
            else if (B.ab_ptr) *B.ab_ptr = B.ab[B.ab_i] ? B.ab_saved : 0u;
        }
        B.sub = 1; B.sub_at = B.now; B.tries = 0; return;
    case 1:   /* settle after a switch (none without A/B) */
        if (B.ab_armed && B.now - B.sub_at < B_AB_SETTLE_US) return;
        win_reset(); B.sub = 2; return;
    case 2:
        if (!playable()) {   /* a menu, map or cutscene: this window does not describe gameplay */
            if (B.frames) { B.restarts++; }
            win_reset(); return;
        }
        win_frame();
        if (B.now - B.win_at < (uint64_t)(s->sec * 1e6f)) return;
        win_row(s->name, ab, 1);
        if (++B.ab_i < modes) { B.sub = 0; B.sub_at = B.now; return; }
        if (B.ab_armed && !B.ab_torch && B.ab_ptr) *B.ab_ptr = B.ab_saved;   /* live again between steps */
        next_step(); return;
    }
}
/* ---- F1 recorder (bench_rec_*: sho_bench_rec.c) -------------------------------------
 * A view is armed here and then driven from sho_bench_frame every frame, also
 * when the frame is not gameplay, so every recorded frame is closed on time;
 * the step only waits. One file per look step (all its directions) or per
 * record step; BENCH REC carries the file's inventory when it is closed. */
static int rec_start(const bench_step *s, const char *view){
    char file[96];
    const char *zone = B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "nozone";
    /* f1rec2: a look with its own name= gets its own file too (f1rec's second look in a zone,
     * torch on then off, reopened L<index>_<zone>.shrec and overwrote the first one) */
    if (s->kind == ST_RECORD || s->kind == ST_VISUAL || (s->kind == ST_LOOK && strcmp(s->name, "look")))
        snprintf(file, sizeof file, "L%03d_%.40s_%.24s", B.cur_zone, zone, s->name);
    else snprintf(file, sizeof file, "L%03d_%.40s", B.cur_zone, zone);
    const int r = bench_rec_begin(file, view, (unsigned)s->rec);
    if (r == 1) { B.rec_on = 1; B.rec_open = 1; B.rec_views++; B.rec_at = B.now; return 1; }
    if (r == -2) { rec_out_of_memory(); return 0; }
    if (r < 0) { if (!B.rec_fail++) b_anomaly("rec_unavailable", 0); }   /* once per run: not in this build */
    else b_anomaly("rec_refused", 0);
    return 0;
}
/* 1 when the armed view is over (or overdue: the rest of the step records nothing) */
static int rec_wait(void){
    if (!B.rec_on) return 1;
    if (B.now - B.rec_at <= B_REC_MAX_US) return 0;
    b_anomaly("rec_timeout_ms", (long)((B.now - B.rec_at) / 1000));
    B.rec_on = 0; B.rec_stop = 1;
    return 1;
}
static void rec_close(void){
    B.rec_on = 0;
    if (!B.rec_open) return;
    B.rec_open = 0;
    static char inv[2400], line[2600];
    bench_rec_end(inv, (int)sizeof inv);
    snprintf(line, sizeof line, "BENCH REC step=%d zone=%s index=%d views=%d %s", B.step, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-",
             B.cur_zone, B.rec_views, inv[0] ? inv : "empty");
    b_emit(line);
    B.rec_views = 0;
}
/* Look around on the spot: turn, L (the follow cameras recentre behind the
 * player; fixed cameras ignore it), settle, measure; per direction. */
static void st_look(const bench_step *s){
    char line[200];
    switch (B.sub) {
    case 0: {
        bench_player p; bench_player_read(&p);
        if (!p.valid) { if (B.now - B.step_at > 5000000ull) { b_anomaly("look_no_player", 0); next_step(); } return; }
        B.look_fx = p.fx; B.look_fz = p.fz; B.look_k = 0; B.look_fail = 0; B.rec_stop = 0;
        B.sub = 1; return; }
    case 1: {   /* turn to direction k */
        float fx, fz;
        b_turn(B.look_fx, B.look_fz, 6.2831853f * (float)B.look_k / (float)s->n, &fx, &fz);
        const int r = bench_player_face(fx, fz);
        if (r < 0) { b_anomaly("look_unavailable", 0); next_step(); return; }
        if (r == 0) { B.look_fail++; b_anomaly("look_turn_failed", B.look_k); }
        snprintf(line, sizeof line, "BENCH STEP %d/%d  look %s  %d/%d", B.step + 1, scen.nsteps,
                 B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", B.look_k + 1, s->n);
        bench_status(line);
        B.sub = 2; return; }
    case 2:     /* L: recentre the camera */
        if (tap(BENCH_BTN_L)) { B.sub = 3; B.sub_at = B.now; }
        return;
    case 3:
        if (!tap_idle() || B.now - B.sub_at < (uint64_t)(s->r * 1e6f)) return;
        win_reset(); B.sub = 4; return;
    case 4: {
        if (!playable()) { if (B.frames) B.restarts++; win_reset(); return; }
        win_frame();
        if (B.now - B.win_at < (uint64_t)(s->sec * 1e6f)) return;
        const int k = B.look_k;
        B.look_avg[k] = B.frames ? (float)(B.sum_us / 1000.0 / B.frames) : 0.0f;
        B.look_max[k] = B.max_us / 1000.0f;
        char label[48]; snprintf(label, sizeof label, "%.36s_a%d", s->name, 360 * k / s->n);
        win_row(label, "-", 0);
        B.sub = 5; return; }
    case 5:     /* F1 recorder: after the window, never inside one */
        if (s->rec && !B.rec_stop) {
            char label[48]; snprintf(label, sizeof label, "%.36s_a%d", s->name, 360 * B.look_k / s->n);
            if (rec_start(s, label)) { B.sub = 6; return; }
            B.rec_stop = 1;
        }
        break;
    case 6:
        if (!rec_wait()) return;
        break;
    default:
        return;
    }
    /* the next direction, or the end of the look */
    if (++B.look_k < s->n) { B.sub = 1; return; }
    int w = 0, b = 0;
    for (int i = 1; i < s->n; i++) { if (B.look_avg[i] > B.look_avg[w]) w = i; if (B.look_avg[i] < B.look_avg[b]) b = i; }
    snprintf(line, sizeof line, "BENCH LOOK step=%d zone=%s index=%d n=%d worst=a%d worst_avg=%.2f worst_max=%.2f best=a%d best_avg=%.2f turn_failed=%d",
             B.step, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", B.cur_zone, s->n, 360 * w / s->n, B.look_avg[w], B.look_max[w],
             360 * b / s->n, B.look_avg[b], B.look_fail);
    b_emit(line);
    rec_close();
    next_step();
}
/* igc <message>: send the cutscene's start message in gameplay, then wait for
 * a cutscene to start and end (igc_play / igc_check_end do the playing and
 * recording while the scene is not gameplay); this runs only in gameplay. */
static void st_igc(const bench_step *s){
    char line[200], here[64];
    switch (B.sub) {
    case 0: {
        if (!B.cut_play) { b_anomaly("igc_needs_cutscene_play", 0); next_step(); return; }
        if (B.igc_since) return;   /* the previous cutscene is still closing */
        /* anim8: anim7b run1 steps 62/65/68/71: IGC_3_HouseBurn, IGC_30_Town, IGC_8_Nurse and
         * IGC_NurseDeath played by themselves on arrival in their zone (collected), so the message
         * sent afterwards had no listener or started nothing: four false anomalies. arrival=1: a
         * cutscene that started after this zone's command is the step's own; it is done. */
        if (s->arrival && B.igc_seq != B.zone_igc_seq) {
            bench_zone_active(here, sizeof here);
            snprintf(line, sizeof line, "BENCH IGC arrival step=%d msg=%s zone=%s played=%d (on arrival in this zone: done, no message)", B.step, s->name,
                     here[0] ? here : "-", B.igc_seq - B.zone_igc_seq);
            b_emit(line); hv_drain(); next_step(); return;
        }
        const int r = bench_message(s->name);
        bench_zone_active(here, sizeof here);
        snprintf(line, sizeof line, "BENCH IGC send step=%d msg=%s zone=%s delivered=%d", B.step, s->name, here[0] ? here : "-", r);
        b_emit(line);
        if (r <= 0) { b_anomaly("igc_no_listener", r); step_verdict(s, 0, "no_listener"); next_step(); return; }
        B.igc_seq_sent = B.igc_seq; B.sub = 1; B.sub_at = B.now; return; }
    case 1:
        if (B.igc_seq != B.igc_seq_sent) {
            if (!B.tries) { B.tries = 1; step_verdict(s, 1, "started"); }   /* anim5: the way answered */
            if (!B.igc_since) { hv_drain(); next_step(); }
            return;
        }
        if (B.now - B.sub_at > (uint64_t)(s->sec * 1e6f)) { b_anomaly("igc_not_started_ms", (long)((B.now - B.sub_at) / 1000)); step_verdict(s, 0, "not_started"); next_step(); }
        return;
    }
}
/* record <frames>: the F1 recorder on the spot, one view */
static void st_record(const bench_step *s){
    switch (B.sub) {
    case 0:
        B.rec_stop = 0;
        if (rec_start(s, s->name)) { B.sub = 1; return; }
        rec_close(); next_step(); return;
    case 1:
        if (!rec_wait()) return;
        rec_close(); next_step(); return;
    }
}
int sho_f1_shadow_control(int every) __attribute__((weak));
int sho_f1_draw_control(int on) __attribute__((weak));
int sho_f1_shadow_index_ready(void) __attribute__((weak));
void sho_f1_shadow_finish(void) __attribute__((weak));
/* f1d3 VISUAL: the renderer's frame grid (ngx_visual.inc; absent: the step logs why) */
int sho_visual_request(void) __attribute__((weak));
int sho_visual_take(int ticket, float *rgb, unsigned *f1_markers, unsigned long long *frame) __attribute__((weak));
#define B_VIS_MIN_US 400000ull      /* a switch is on screen after `wait` frames and at least this long (render lag 1-6 frames) */
#define B_VIS_TAKE_US 3000000ull    /* a grid not handed over by then: the view is an error */
/* visual: per direction, on the same camera, F1 draws the world (A1), the old path does (B,
 * recorded with record=<frames> into L<zone>_<zone>_<name>.shrec: the stand's data of that
 * view), F1 again (A2); the grids are compared (sho_vis_compare) and one VISUAL line logged.
 * Success in the log: pass=1 path_ok=1 on every line (path_ok: F1 drew in A1 and A2, not in B). */
static void vis_line(const bench_step *s){
    char line[460], view[48];
    snprintf(view, sizeof view, "%.30s_a%d", s->name, 360 * B.look_k / s->n);
    if (B.vis_err) {
        snprintf(line, sizeof line, "VISUAL view=%s zone=%s pass=-1 error=%s", view, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-",
                 B.vis_err == 1 ? "f1_unavailable" : B.vis_err == 2 ? "grid_unavailable" : B.vis_err == 3 ? "grid_unreadable" : "grid_timeout");
        B.vis_bad++; b_emit(line); return;
    }
    sho_vis_result r; sho_vis_compare(&B.vis_g[0], &B.vis_g[1], &B.vis_g[2], &r);
    float la = 0, lb = 0;
    for (int i = 0; i < SHO_VIS_CELLS; i++) { float a[3]; for (int c = 0; c < 3; c++) a[c] = 0.5f * (B.vis_g[0].rgb[i][c] + B.vis_g[2].rgb[i][c]); la += sho_vis_luma(a); lb += sho_vis_luma(B.vis_g[1].rgb[i]); }
    la /= (float)SHO_VIS_CELLS; lb /= (float)SHO_VIS_CELLS;
    const int path_ok = B.vis_mk[0] > 0 && B.vis_mk[2] > 0 && B.vis_mk[1] == 0;
    const int lit = B.vis_lit[0] == 1 || B.vis_lit[1] == 1 || B.vis_lit[2] == 1;
    snprintf(line, sizeof line, "VISUAL view=%s zone=%s max_dl=%.2f mean_dl=%.2f max_dc=%.2f noise=%.2f max_ex=%.2f mean_ex=%.2f worst_cell=%d,%d luma_f1=%.1f luma_old=%.1f f1_markers=%u/%u/%u pass=%d path_ok=%d torch_lit=%d/%d/%d%s",
             view, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", r.max_dl, r.mean_dl, r.max_dc, r.noise, r.max_ex, r.mean_ex, r.worst % SHO_VIS_W, r.worst / SHO_VIS_W,
             la, lb, B.vis_mk[0], B.vis_mk[1], B.vis_mk[2], r.pass && !lit, path_ok, B.vis_lit[0], B.vis_lit[1], B.vis_lit[2], lit ? " error=torch_lit" : "");
    /* f1d3b: a view drawn with the torch's light is no dark-room check: an error, not a pass */
    if (lit) B.vis_bad++; else if (r.pass && path_ok) B.vis_pass++; else B.vis_fail++;
    b_emit(line);
}
static void st_visual(const bench_step *s){
    char line[200];
    switch (B.sub) {
    case 0: {
        bench_player p; bench_player_read(&p);
        if (!p.valid) { if (B.now - B.step_at > 5000000ull) { b_anomaly("visual_no_player", 0); next_step(); } return; }
        B.look_fx = p.fx; B.look_fz = p.fz; B.look_k = 0; B.look_fail = 0; B.rec_stop = 0; B.vis_pass = B.vis_fail = B.vis_bad = 0;
        B.sub = 1; return; }
    case 1: {   /* turn to direction k */
        float fx, fz;
        b_turn(B.look_fx, B.look_fz, 6.2831853f * (float)B.look_k / (float)s->n, &fx, &fz);
        const int r = bench_player_face(fx, fz);
        if (r < 0) { b_anomaly("visual_unavailable", 0); next_step(); return; }
        if (r == 0) { B.look_fail++; b_anomaly("look_turn_failed", B.look_k); }
        snprintf(line, sizeof line, "BENCH STEP %d/%d  visual %s  %d/%d", B.step + 1, scen.nsteps, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", B.look_k + 1, s->n);
        bench_status(line);
        B.sub = 2; return; }
    case 2:     /* L: recentre the camera */
        if (tap(BENCH_BTN_L)) { B.sub = 3; B.sub_at = B.now; }
        return;
    case 3:
        if (!tap_idle() || B.now - B.sub_at < (uint64_t)(s->r * 1e6f)) return;
        B.sub = 4; B.sub_at = B.now; B.tries = 0; return;
    case 4:     /* f1d3b: a dark view is checked with the torch off; f1d6: by the renderer alone (the
                 * bright town keeps the player's torch bytes at 1 with no torch drawn: 4 taps, anomaly) */
        if (!lit_off()) return;
        B.vis_ph = 0; B.vis_err = 0; B.sub = 10; return;
    case 10: {  /* the phase's path: F1 draws in A1 and A2, the old path in B */
        const int r = sho_f1_draw_control ? sho_f1_draw_control(B.vis_ph != 1) : -2;
        if (r < 0) { B.vis_err = 1; B.sub = 20; return; }
        B.vis_frames = 0; B.vis_at = B.now; B.sub = 11; return; }
    case 11:    /* until the switch is on the screen */
        if (++B.vis_frames < s->k || B.now - B.vis_at < B_VIS_MIN_US) return;
        if (!sho_visual_request || !sho_visual_take) { B.vis_err = 2; B.sub = 20; return; }
        B.vis_ticket = sho_visual_request(); B.vis_at = B.now; B.sub = 12; return;
    case 12: {
        const int r = sho_visual_take(B.vis_ticket, &B.vis_g[B.vis_ph].rgb[0][0], &B.vis_mk[B.vis_ph], &B.vis_fr[B.vis_ph]);
        if (r == 0) { if (B.now - B.vis_at > B_VIS_TAKE_US) { B.vis_err = 4; B.sub = 20; } return; }
        if (r < 0) { B.vis_err = 3; B.sub = 20; return; }
        B.vis_lit[B.vis_ph] = b_lit();
        if (B.vis_ph == 1 && s->rec && !B.rec_stop) {   /* the old path's view, recorded for the stand */
            char label[48]; snprintf(label, sizeof label, "%.30s_a%d", s->name, 360 * B.look_k / s->n);
            if (rec_start(s, label)) { B.sub = 13; return; }
            B.rec_stop = 1;
        }
        if (++B.vis_ph < 3) { B.sub = 10; return; }
        B.sub = 20; return; }
    case 13:
        if (!rec_wait()) return;
        B.vis_ph = 2; B.sub = 10; return;
    case 20:
        vis_line(s);
        break;
    default:
        return;
    }
    if (sho_f1_draw_control) sho_f1_draw_control(1);   /* F1 draws again after every direction */
    if (++B.look_k < s->n) { B.sub = 1; return; }
    snprintf(line, sizeof line, "BENCH VISUAL step=%d zone=%s index=%d views=%d passed=%d failed=%d errors=%d turn_failed=%d",
             B.step, B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", B.cur_zone, s->n, B.vis_pass, B.vis_fail, B.vis_bad, B.look_fail);
    b_emit(line);
    rec_close();
    next_step();
}
static void st_simple(const bench_step *s){
    char line[400];   /* anim9b: BENCH EQUIP carries class/category/type/damage */
    switch (s->kind) {
    case ST_WAIT:
        if (B.sub == 0) { B.sub = 1; B.sub_at = B.now; win_reset(); }
        if (playable()) win_frame();
        if (s->k == 1) {   /* until=f1_index: no F1 in this build, or the index is there */
            const int ready = sho_f1_shadow_index_ready ? sho_f1_shadow_index_ready() : -1;
            const int over = B.now - B.sub_at >= (uint64_t)(s->sec * 1e6f);
            if (ready || over) {
                snprintf(line, sizeof line, "BENCH WAIT step=%d until=f1_index ready=%d waited_s=%.1f max_s=%.0f", B.step, ready, (B.now - B.sub_at) / 1e6, s->sec);
                b_emit(line); next_step();
            }
            return;
        }
        if (B.now - B.sub_at >= (uint64_t)(s->sec * 1e6f)) next_step();
        return;
    case ST_SEED:
        bench_seed((uint32_t)s->n);
        snprintf(line, sizeof line, "BENCH SEED step=%d seed=%u rand_state=%08X", B.step, (unsigned)s->n, (unsigned)bench_rand_state());
        b_emit(line); next_step(); return;
    case ST_CHEAT:
        if (s->k == CHEAT_FREEZE || s->k == CHEAT_HIDE || s->k == CHEAT_IMMORTAL || s->k == CHEAT_AIOFF || s->k == CHEAT_SKINENV || s->k == CHEAT_MESHCUT || s->k == CHEAT_MASKSKIP || s->k == CHEAT_FOGASYNC || s->k == CHEAT_FOGCPU1 || s->k == CHEAT_VQ || s->k == CHEAT_P0 || s->k == CHEAT_P0ROLL || s->k == CHEAT_PIN) {
            if (s->k == CHEAT_FREEZE) sho_bench_freeze = s->on; else if (s->k == CHEAT_HIDE) sho_bench_hide = s->on; else if (s->k == CHEAT_AIOFF) sho_bench_aioff = s->on; else if (s->k == CHEAT_SKINENV) sho_bench_skinenv_off = !s->on; else if (s->k == CHEAT_MESHCUT) sho_bench_meshcut_off = !s->on; else if (s->k == CHEAT_MASKSKIP) sho_bench_maskskip_off = !s->on; else if (s->k == CHEAT_FOGASYNC) sho_bench_fogasync_off = !s->on; else if (s->k == CHEAT_FOGCPU1) sho_bench_fogcpu1_off = !s->on; else if (s->k == CHEAT_VQ) { sho_bench_vq_off = !s->on; vrw_queue_off(2u, sho_bench_vq_off); } else if (s->k == CHEAT_P0) sho_bench_p0 = s->on; else if (s->k == CHEAT_P0ROLL) sho_bench_p0roll = s->on; else if (s->k == CHEAT_PIN) { bench_pin = s->on; pin_n = -1; } else bench_immortal = s->on;
            snprintf(line, sizeof line, "BENCH %s step=%d on=%d", s->k == CHEAT_FREEZE ? "FREEZE" : s->k == CHEAT_HIDE ? "HIDE" : s->k == CHEAT_AIOFF ? "AIOFF" : s->k == CHEAT_SKINENV ? "SKINENV" : s->k == CHEAT_MESHCUT ? "MESHCUT" : s->k == CHEAT_MASKSKIP ? "MASKSKIP" : s->k == CHEAT_FOGASYNC ? "FOGASYNC" : s->k == CHEAT_FOGCPU1 ? "FOGCPU1" : s->k == CHEAT_VQ ? "VQ" : s->k == CHEAT_P0 ? "P0RW" : s->k == CHEAT_P0ROLL ? "P0ROLL" : "IMMORTAL", B.step, s->on);
            b_emit(line); next_step(); return;
        }
        if (s->k == CHEAT_FIGHT) {
            bench_fight_mode((int)s->n);
            snprintf(line, sizeof line, "BENCH FIGHT step=%d mode=%d", B.step, (int)s->n);
            b_emit(line); next_step(); return;
        }
        if (s->k == CHEAT_NOGRAB) {
            B.nograb = s->on;
            const int r = bench_player_nograb(s->on);
            snprintf(line, sizeof line, "BENCH NOGRAB step=%d on=%d ok=%d", B.step, s->on, r);
            b_emit(line); next_step(); return;
        }
        B.want_cheat[s->k] = s->on;
        if (B.sub == 0) {
            const int st = bench_cheat_get(s->k);
            if (st == s->on) { next_step(); return; }
            if (st < 0) { b_anomaly("cheat_not_toggle", s->k); next_step(); return; }
            if (bench_cheat_toggle(s->k)) { B.sub = 1; B.sub_at = B.now; }
            return;
        }
        if (bench_cheat_get(s->k) == s->on) { next_step(); return; }
        if (B.now - B.sub_at > 5000000ull) { b_anomaly("cheat_failed", s->k); next_step(); }
        return;
    case ST_GIVE: {
        const int ok = bench_give(s->name, s->on);
        int ammo_ok = 0;
        for (int i = 0; i < s->n; i++) ammo_ok += bench_give(s->extra, 0);
        if (!ok) b_anomaly("give_failed", 0);
        if (s->n) snprintf(B.gun_ammo, sizeof B.gun_ammo, "%s", s->extra);
        snprintf(line, sizeof line, "BENCH GIVE step=%d item=%s ok=%d ammo_item=%s gives=%d count=%d", B.step, s->name, ok,
                 s->n ? s->extra : "-", ammo_ok, s->n ? bench_item_count(s->extra) : bench_item_count(s->name));
        b_emit(line); next_step(); return; }
    case ST_EQUIP: {
        /* anim9b: in gameplay only, after the arrival cutscene is closed: the player's IGCStart handler
         * (08835CE4) puts the held item away (08895088(inv, 0): inv+0x58 = it) and IGCEnd takes inv+0x58
         * again, so an item equipped inside the cutscene is dropped at its end. The class word 089EEA18
         * still 1 (TravisWithAlessa) from an earlier zone with a CPlayerBehaviour.Travis spawned makes
         * 08895088 refuse every item (anim9 run1 step 20): it is put back to the spawned player's class 0.
         * The game's own equip (as the item menu 088BFCF4) every 0.5 s until the item stays in inv+0x54
         * for 0.5 s; 20 s at most. */
        if (B.igc_since) return;
        if (B.sub == 0) { B.sub = 1; B.sub_at = B.now; B.eq_at = B.eq_ok_at = 0; B.eq_tries = 0; B.eq_class = bench_player_class(); B.eq_fixed = 0; }
        char held[48]; bench_equipped(held, sizeof held);
        const int holds = !strcmp(held, s->name);
        if (holds && !B.eq_ok_at) B.eq_ok_at = B.now;
        if (!holds) B.eq_ok_at = 0;
        const int done = holds && B.now - B.eq_ok_at >= 500000ull, gave_up = !done && B.now - B.sub_at > 20000000ull;
        if (done || gave_up) {
            int cat, type; float dmg; const int have = bench_item_info(s->name, &cat, &type, &dmg);
            if (gave_up) b_anomaly("equip_failed", bench_player_class());
            snprintf(line, sizeof line, "BENCH EQUIP step=%d item=%s ok=%d held=%s tries=%d ms=%d class=%d->%d fixed=%d in_inv=%d cat=%d type=%d dmg=%.1f slot=inv+0x54",
                     B.step, s->name, done, held[0] ? held : "fists", B.eq_tries, (int)((B.now - B.sub_at) / 1000u), B.eq_class, bench_player_class(), B.eq_fixed,
                     have, cat, type, (double)dmg);
            b_emit(line); next_step(); return;
        }
        if (holds || (B.eq_at && B.now - B.eq_at < 500000ull)) return;
        B.eq_at = B.now; B.eq_tries++;
        if (bench_player_class() == 1 && a_type_is(BENCH_WHO_PLAYER, "Travis")) { bench_player_class_set(0); B.eq_fixed++; }
        bench_equip(s->name);
        return; }
    case ST_SEND: {
        const int r = bench_send(s->name);
        if (r <= 0) b_anomaly(r < 0 ? "send_unknown" : "send_no_listener", r);
        snprintf(line, sizeof line, "BENCH SEND step=%d msg=%s delivered=%d", B.step, s->name, r);
        b_emit(line); next_step(); return; }
    case ST_BOT:
        B.bot = s->on; B.bot_near = s->near; B.bot_t0 = bench_input_polls(); B.nearest = 0; B.ammo_at = B.now;
        next_step(); return;
    case ST_TORCH:
        if (torch_to(s->on, "torch_failed")) {
            bench_player p; bench_player_read(&p);
            snprintf(line, sizeof line, "BENCH TORCH step=%d want=%d now=%d taps=%d bytes=%d lit=%d", B.step, s->on, torch_now(&p), B.tries, p.torch_on, b_lit());
            b_emit(line); next_step();
        }
        return;
    case ST_PRESS:
        if (B.presses < s->n) { if (tap(s->button)) B.presses++; return; }
        if (tap_idle()) next_step();
        return;
    case ST_AB:
        if (streq_ci(s->name, "none")) { B.ab_armed = 0; next_step(); return; }
        B.ab_torch = streq_ci(s->name, "torch");
        B.ab_ptr = B.ab_torch ? NULL : bench_switch(s->name);
        if (!B.ab_torch && !B.ab_ptr) { b_anomaly("ab_switch_missing", 0); B.ab_armed = 0; next_step(); return; }
        B.ab_armed = 1; B.ab_n = s->ab_n; memcpy(B.ab, s->ab, sizeof B.ab);
        snprintf(B.ab_sw, sizeof B.ab_sw, "%s", s->name);
        B.ab_saved = B.ab_ptr ? *B.ab_ptr : 1u;
        if (!B.ab_saved && B.ab_ptr) { b_anomaly("ab_switch_already_off", 0); B.ab_saved = 1u; }
        next_step(); return;
    case ST_DATA: {   /* anim10: as a DataTrigger object (088702D0) writes its key; read back by the game's own getter */
        const int before = bench_flag_get(s->name), r = bench_flag_set(s->name, s->on), after = bench_flag_get(s->name);
        if (r <= 0 || after != s->on) b_anomaly("data_not_set", after);
        snprintf(line, sizeof line, "BENCH DATA step=%d key=%s value=%d before=%d after=%d ok=%d", B.step, s->name, s->on, before, after, r > 0 && after == s->on);
        b_emit(line); next_step(); return; }
    case ST_CUTSCENE:
        B.cut_play = s->on; B.cut_every_us = (uint64_t)(s->sec * 1e6f);
        snprintf(line, sizeof line, "BENCH CUTSCENE step=%d mode=%s record_every_s=%.1f", B.step, s->on ? "play" : "skip", s->sec);
        b_emit(line); next_step(); return;
    case ST_F1: {
        if (s->k == 2) {   /* E5d */
            const int r = sho_f1_draw_control ? sho_f1_draw_control(s->n) : -2;
            snprintf(line, sizeof line, "BENCH F1 step=%d draw=%d was=%d (-1 F1 cannot draw in this run, -2 not in this build)", B.step, s->n, r);
            b_emit(line); next_step(); return;
        }
        const int r = sho_f1_shadow_control ? sho_f1_shadow_control(s->n) : -2;
        snprintf(line, sizeof line, "BENCH F1 step=%d every=%d was=%d (0 off; -1 F1 off, -2 not in this build)", B.step, s->n, r);
        b_emit(line); next_step(); return; }
    case ST_END:
        finish(); return;
    default:
        next_step(); return;
    }
}
/* P0b: the player to the step's spot and facing; every live enemy on an arc of `arc` degrees (s->near) in front of him at
 * s->r metres, facing him: the same picture in every run, all of them in the camera's view */
volatile uint32_t sho_bench_frozen[4];   /* P0e: monster_native.inc skips these enemies' update */
static void st_stage(const bench_step *s){
    char line[640];
    const int pr = bench_player_place(s->st[0], s->st[1], s->st[2], s->st[3], s->st[4]);
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    int alive = 0, k = 0, placed = 0;
    /* the nearest s->n live ones to the spot; the rest stay where they are (marked not alive here) */
    for (int i = 0; i < n; i++) if (e[i].alive) {
        const float di = (e[i].x - s->st[0]) * (e[i].x - s->st[0]) + (e[i].z - s->st[2]) * (e[i].z - s->st[2]);
        int nearer = 0;
        for (int j = 0; j < n; j++) if (j != i && e[j].alive) {
            const float dj = (e[j].x - s->st[0]) * (e[j].x - s->st[0]) + (e[j].z - s->st[2]) * (e[j].z - s->st[2]);
            if (dj < di || (dj == di && j < i)) nearer++;
        }
        if (nearer >= s->n) e[i].life = -1;
    }
    /* P0e: the others 40 m behind the spot and frozen (vrw178d: a third one ran in and attacked) */
    int nf = 0;
    for (int q = 0; q < 4; q++) sho_bench_frozen[q] = 0;
    for (int i = 0; i < n; i++) if (e[i].alive && e[i].life == -1) {
        bench_enemy_place(e[i].id, s->st[0] - s->st[3] * 40.0f, s->st[1], s->st[2] - s->st[4] * 40.0f + (float)nf * 3.0f);
        if (nf < 4) sho_bench_frozen[nf] = e[i].id;
        nf++;
    }
    for (int i = 0; i < n; i++) if (e[i].alive && e[i].life != -1) alive++; else e[i].alive = 0;
    int o = snprintf(line, sizeof line, "BENCH STAGE step=%d player=%d at=(%.2f,%.2f,%.2f) face=(%.2f,%.2f) r=%.1f arc=%.0f enemies=%d at=", B.step, pr,
                     (double)s->st[0], (double)s->st[1], (double)s->st[2], (double)s->st[3], (double)s->st[4], (double)s->r, (double)s->near, alive);
    for (int i = 0; i < n; i++) {
        if (!e[i].alive) continue;
        const float a = alive > 1 ? (-0.5f + (float)k / (float)(alive - 1)) * s->near * 0.017453293f : 0.0f;
        float dx, dz; b_turn(s->st[3], s->st[4], a, &dx, &dz);
        const float x = s->st[0] + dx * s->r, z = s->st[2] + dz * s->r;
        if (bench_enemy_place(e[i].id, x, s->st[1], z) > 0) placed++;
        bench_enemy_face(e[i].id, -dx, -dz);
        k++;
        if (o > 0 && o < (int)sizeof line - 40) o += snprintf(line + o, sizeof line - (size_t)o, "(%.2f,%.2f)", (double)x, (double)z);
    }
    if (o > 0 && o < (int)sizeof line - 24) snprintf(line + o, sizeof line - (size_t)o, " placed=%d", placed);
    b_emit(line);
    if (pr <= 0) b_anomaly(pr < 0 ? "stage_unavailable" : "stage_player", pr);
    next_step();
}
static void run_step(void){
    const bench_step *s = &scen.s[B.step];
    if (s->kind == ST_ZONE || s->kind == ST_RELOAD) {
        /* an arrival cutscene starts during the post-load guard (busy): play/record it from its first second */
        /* before the command too: a cutscene the previous step's zone change started
         * (an arrival cutscene of the next zone) plays out first, never cut by a preset */
        if (B.cut_play && B.sc.cutscene && !B.sc.fmv && !B.sc.loading) igc_play();
        else if (!B.sc.ready || B.sc.fmv || (B.sub == 0 && B.sc.cutscene)) not_ready_help(); else B.ui_at = 0;
        st_zone(s); return;
    }
    if (s->kind == ST_END) { st_simple(s); return; }
    if (s->kind == ST_SEED || s->kind == ST_BOT || s->kind == ST_AB || s->kind == ST_CUTSCENE || s->kind == ST_F1) { st_simple(s); return; }   /* no game state needed */
    if (s->kind == ST_REC) { st_rec(s); return; }
    if (B.sub == 0 && method_skip(s)) return;   /* anim5: a way that gave nothing on its first try is off */
    if (s->kind == ST_PUZZLE) { st_puzzle(s); return; }   /* anim7: the page is not gameplay */
    if (s->kind == ST_IGC && B.sub == 1 && B.sc.flow == B_FLOW_FLAUROS && puzzle_next()) { st_igc(s); return; }   /* anim7: IGC_29A's end opened the device */
    if (!playable()) {
        if (!B.notready_since) B.notready_since = B.now;
        not_ready_help();
        /* not_ready_help clears notready_since while the game loads (a zone change
         * a cutscene's end makes): a load is not a stall */
        if (B.notready_since && B.now - B.notready_since > B_NOT_READY_MAX_US) { b_anomaly("not_gameplay_ms", (long)((B.now - B.notready_since) / 1000)); skip_to_next_zone(); return; }
        if (s->kind == ST_MEASURE && B.sub == 2) st_measure(s);   /* counts the restart */
        if (s->kind == ST_LOOK && B.sub == 4) st_look(s);
        if (s->kind == ST_VISUAL && B.sub == 13) st_visual(s);   /* a recording runs to its end */
        if (s->kind == ST_ANIM && !a_lethal_check(s, B.now - B.notready_since > 3000000ull)) anim_not_playable();   /* anim7: the death may come with the game leaving gameplay */
        if (s->kind == ST_DUEL) duel_not_playable(s);
        return;
    }
    B.notready_since = 0; B.ui_at = 0;
    /* anim4b: an action step runs only in its own zone (the game can change it under the step) */
    if ((zone_guard_busy() || s->kind == ST_ANIM || s->kind == ST_DUEL || s->kind == ST_MSG) && zone_guard(s)) return;
    if (s->kind == ST_WAVE) st_wave(s);
    else if (s->kind == ST_MEASURE) st_measure(s);
    else if (s->kind == ST_LOOK) st_look(s);
    else if (s->kind == ST_VISUAL) st_visual(s);
    else if (s->kind == ST_RECORD) st_record(s);
    else if (s->kind == ST_IGC) st_igc(s);
    else if (s->kind == ST_ANIM) st_anim(s);
    else if (s->kind == ST_DUEL) st_duel(s);
    else if (s->kind == ST_MSG) st_msg(s);
    else if (s->kind == ST_FLOOR) st_floor(s);
    else if (s->kind == ST_STAGE) st_stage(s);
    else st_simple(s);
}

/* ---- entry points (debug.c) -------------------------------------------------------- */
/* Boot: nothing runs; the scenario starts from the debug menu (AUTO RUN page,
 * sho_bench_start). */
void sho_bench_init(void){}
/* Debug menu: read run.txt and start it. A scenario cut short by a crash or
 * hang (bench-progress.txt in_step=1) goes on from its next zone step; any
 * other start begins at step 0 with a fresh bench.csv. `msg` says what
 * happened (shown in the menu). 1 = started. */
/* "From room": the first zone step of catalogue entry `zone` (else the first one
 * after it in the scenario's order), with the settings the scenario made before
 * it (cheats, no grab, cutscene mode, bot) applied as if it had run up to there.
 * bench.csv and bench.log are kept (appended). -1 = no such zone step. */
static void settings_before(int at){
    int rec = -1;
    for (int i = 0; i < at; i++) {
        const bench_step *s = &scen.s[i];
        if (s->kind == ST_CHEAT) { if (s->k == CHEAT_FIGHT) bench_fight_mode((int)s->n); else if (s->k == CHEAT_FREEZE) sho_bench_freeze = s->on; else if (s->k == CHEAT_HIDE) sho_bench_hide = s->on; else if (s->k == CHEAT_IMMORTAL) bench_immortal = s->on; else if (s->k == CHEAT_AIOFF) sho_bench_aioff = s->on; else if (s->k == CHEAT_SKINENV) sho_bench_skinenv_off = !s->on; else if (s->k == CHEAT_MESHCUT) sho_bench_meshcut_off = !s->on; else if (s->k == CHEAT_MASKSKIP) sho_bench_maskskip_off = !s->on; else if (s->k == CHEAT_FOGASYNC) sho_bench_fogasync_off = !s->on; else if (s->k == CHEAT_FOGCPU1) sho_bench_fogcpu1_off = !s->on; else if (s->k == CHEAT_VQ) { sho_bench_vq_off = !s->on; vrw_queue_off(2u, sho_bench_vq_off); } else if (s->k == CHEAT_P0) sho_bench_p0 = s->on; else if (s->k == CHEAT_P0ROLL) sho_bench_p0roll = s->on; else if (s->k == CHEAT_PIN) { bench_pin = s->on; pin_n = -1; } else if (s->k == CHEAT_NOGRAB) B.nograb = s->on; else B.want_cheat[s->k] = s->on; }
        else if (s->kind == ST_CUTSCENE) { B.cut_play = s->on; B.cut_every_us = (uint64_t)(s->sec * 1e6f); }
        else if (s->kind == ST_BOT) { B.bot = s->on; B.bot_near = s->near; }
        else if (s->kind == ST_SEED) bench_seed((uint32_t)s->n);
        else if (s->kind == ST_REC) rec = s->on;
    }
    if (rec > 0) rec_all_on("resume", rec);   /* anim1: the scenario's REC ALL (anim4: or SIM) from here on too */
}
static int start_from(int zone){
    int at = -1;
    for (int i = 0; i < scen.nsteps && at < 0; i++) if (scen.s[i].kind == ST_ZONE && scen.s[i].zone == zone) at = i;
    for (int i = 0; i < scen.nsteps && at < 0; i++) if (scen.s[i].kind == ST_ZONE && scen.s[i].zone > zone) at = i;
    if (at < 0) return -1;
    settings_before(at);
    B.step = at;
    return at;
}
static int start_at(char *msg, size_t msgn, int from_zone);
int sho_bench_start(char *msg, size_t msgn){ return start_at(msg, msgn, -1); }
int sho_bench_start_from(int zone, char *msg, size_t msgn){ return start_at(msg, msgn, zone < 0 ? 0 : zone); }
static int start_at(char *msg, size_t msgn, int from_zone){
    if (sho_bench_live) { snprintf(msg, msgn, "BENCH ALREADY RUNNING"); return 0; }
    mr_off("bench_start");   /* one recorder file at a time: the scenario's */
    char path[256]; b_path(path, sizeof path, bench_in_dir(), "run.txt");
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, msgn, "NO RUN.TXT IN DATA/SHO_NATIVE/BENCH"); return 0; }
    static char text[32768];
    const size_t n = fread(text, 1, sizeof text - 1, f);
    const int whole = feof(f) != 0;
    fclose(f);
    text[n] = 0;
    char err[200], line[512];
    memset(&B, 0, sizeof B);
    if (!whole) { snprintf(line, sizeof line, "BENCH ERROR %s is larger than %u bytes", path, (unsigned)sizeof text - 1); b_emit(line); snprintf(msg, msgn, "RUN.TXT TOO LARGE"); return 0; }
    if (sho_bench_parse(text, err, sizeof err)) { snprintf(line, sizeof line, "BENCH ERROR %s: %s", path, err); b_emit(line); snprintf(msg, msgn, "RUN.TXT %s", err); return 0; }
    B.cur_zone = -1; B.want_cheat[0] = B.want_cheat[1] = -1;
    zone_guard_reset();
    B.alias_from = B.alias_to = -1;
    hv_start();   /* anim4: what is recorded already */
    if (from_zone >= 0) {
        if (start_from(from_zone) < 0) { snprintf(msg, msgn, "RUN.TXT HAS NO ROOM %d OR LATER", from_zone); return 0; }
    } else {
        const int r = progress_read();
        if (r != 1) { char csv[256]; b_path(csv, sizeof csv, bench_out_dir(), "bench.csv"); remove(csv); B.step = 0; B.phase_id = 0; B.anomalies = 0; B.resumed = 0; }
        else if (B.resumed) settings_before(B.step);   /* anim1: cheats, no grab, cutscene mode, bot, REC as if run up to there */
    }
    mt_load(from_zone >= 0 || B.resumed);   /* anim5: the ways' verdicts stay over a resume */
    snprintf(line, sizeof line, "BENCH START scen=%s steps=%d resume_step=%d resumed=%d from_room=%d", scen.tag, scen.nsteps, B.step, B.resumed, from_zone);
    b_emit(line);
    snprintf(msg, msgn, "BENCH STARTED %s STEP %d/%d", B.resumed ? "(RESUMED)" : from_zone >= 0 ? "(FROM ROOM)" : "", B.step + 1, scen.nsteps);
    bench_status(msg);
    B.state = BS_WAIT_GAME;
    sho_bench_live = 1;
    return 1;
}
/* Debug menu: stop now; the pad goes back to the player. */
void sho_bench_stop(void){
    if (!sho_bench_live) return;
    rec_close();
    char line[160];
    snprintf(line, sizeof line, "BENCH STOPPED step=%d phases=%d (menu)", B.step, B.phase_id);
    b_emit(line);
    anim_abort("stop");
    progress_write(0, 1);   /* a stopped scenario starts over next time */
    B.state = BS_DONE;
    if (B.nograb) { bench_player_nograb(0); B.nograb = 0; }
    bench_input(0, 0, 128, 128);
    bench_status("");
    sho_bench_live = 0;
}
int sho_bench_running(void){ return sho_bench_live; }
/* anim3: the port's FATAL while a scenario runs (host.c game_fatal, first fatal,
 * any thread). The progress files are on the card already (bench-progress.txt at
 * the step's start, anim-progress.txt before every forced item; bench.log is
 * opened and closed per line), so the stand only notes it and host.c ends the
 * process at once: no join of the guest threads, no CIRCLE wait (anim2 run1 sat
 * there after "DRAIN live=0" as if hung). 1 = a scenario runs, end the process. */
int sho_bench_fatal_exit(const char *what){
    if (!sho_bench_live || B.state != BS_RUN) return 0;
    char line[200];
    snprintf(line, sizeof line, "BENCH FATAL_EXIT step=%d reason=%.80s (the game closes; BENCH SCENARIO resumes it)", B.step, what ? what : "-");
    b_emit(line);
    return 1;
}
/* P0b (no debug menu for a bench): ux0:data/sho_native/bench/autostart.txt present at boot -> run.txt
 * starts by itself, fresh (no resume), once gameplay has been on for 3 s; once per boot. debug.c calls it while no
 * scenario runs. */
void sho_bench_autostart(void){
    static int state; static uint64_t since;   /* 0 not looked, 1 waiting for gameplay, 2 done or no file */
    if (state == 2) return;
    if (!state) {
        char path[256]; b_path(path, sizeof path, bench_in_dir(), "autostart.txt");
        FILE *f = fopen(path, "rb");
        state = f ? 1 : 2;
        if (f) fclose(f);
        if (state == 2) return;
    }
    bench_scene sc; bench_scene_read(&sc);
    const uint64_t now = bench_now_us();
    if (!sc.ready || sc.busy || sc.loading || sc.cutscene || sc.menu || sc.autorun) { since = 0; return; }
    if (!since) { since = now; return; }
    if (now - since < 3000000ull) return;
    state = 2;
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "bench-progress.txt");
    remove(path);   /* a fresh run, never the resume of a crashed one */
    char msg[120]; const int ok = sho_bench_start(msg, sizeof msg);
    char line[200]; snprintf(line, sizeof line, "BENCH AUTOSTART ok=%d %s", ok, msg);
    b_emit(line);
}
/* Once per guest frame, after the debug menu's command path ran. */
void sho_bench_frame(void){
    if (!sho_bench_live) return;
    B.now = bench_now_us();
    B.frame_dt = B.last_us ? (uint32_t)(B.now - B.last_us) : 0u;
    B.last_us = B.now; B.frame_no++;
    if (bench_immortal) {   /* vrw163: the effects bench's targets never die */
        /* vrw165: the hits first (the health is set back every frame, so the window's sampler never sees a drop): a target
         * already held at 100000 (> 50000) that lost health was hit since the last frame */
        bench_enemy he[B_MAX_ENEMIES]; const int hn = bench_enemies(he, B_MAX_ENEMIES);
        for (int i = 0; i < hn; i++) if (he[i].alive && he[i].health > 50000.0f && he[i].health < 99999.9f) { B.hits++; B.damage += 100000.0f - he[i].health; }
        bench_enemies_set_health(100000.0f);
    }
    if (bench_pin) {   /* vrw201: the places taken at the first frame after "pin on" */
        bench_enemy pe[B_MAX_ENEMIES]; const int pn = bench_enemies(pe, B_MAX_ENEMIES);
        if (pin_n < 0) {
            pin_n = 0;
            for (int i = 0; i < pn; i++) if (pe[i].alive) { pin_at[pin_n].id = pe[i].id; pin_at[pin_n].x = pe[i].x; pin_at[pin_n].y = pe[i].y; pin_at[pin_n].z = pe[i].z; pin_n++; }
            char line[96]; snprintf(line, sizeof line, "BENCH PIN step=%d enemies=%d", B.step, pin_n); b_emit(line);
        }
        for (int i = 0; i < pn; i++) for (int j = 0; j < pin_n; j++) if (pe[i].id == pin_at[j].id && pe[i].alive) {
            const float dx = pe[i].x - pin_at[j].x, dz = pe[i].z - pin_at[j].z;
            if (dx * dx + dz * dz > 0.01f && bench_enemy_place(pe[i].id, pin_at[j].x, pin_at[j].y, pin_at[j].z) > 0) B.pinned++;
        }
    }
    bench_scene_read(&B.sc);
    if (B.state == BS_RUN) igc_check_end();
    /* A puzzle page (bench10d: the Flauros device after IGC_29A) pauses the game
     * until it is solved; the bench has no way out of it yet, so after 5 s it says
     * so and stops instead of hanging (start again with BENCH FROM ROOM). */
    if (B.state == BS_RUN && B.death_at && B.now - B.death_at >= B_DEATH_TAIL_US) { death_exit(); return; }   /* anim7: Game Over shown, the game closes */
    const int our_page = B.sc.flow == B_FLOW_FLAUROS && (scen.s[B.step].kind == ST_PUZZLE || (scen.s[B.step].kind == ST_IGC && puzzle_next()));
    if (B.state == BS_RUN && (B.sc.flow == B_FLOW_PUZZLE || B.sc.flow == B_FLOW_FLAUROS) && !our_page) {
        if (!B.puzzle_since) B.puzzle_since = B.now;
        else if (B.now - B.puzzle_since > B_PUZZLE_MAX_US) {
            b_anomaly("puzzle_open_ms", (long)((B.now - B.puzzle_since) / 1000));
            char line[160];
            snprintf(line, sizeof line, "BENCH STOPPED step=%d phases=%d (puzzle open, the bench cannot leave it)", B.step, B.phase_id);
            b_emit(line);
            progress_write(0, 1);
            rec_close();
            anim_abort("puzzle");
            if (B.nograb) { bench_player_nograb(0); B.nograb = 0; }
            B.state = BS_DONE;
            bench_status("BENCH STOPPED: A PUZZLE IS OPEN (SOLVE OR QUIT IT)");
            bench_input(0, 0, 128, 128); sho_bench_live = 0;
            return;
        }
    } else B.puzzle_since = 0;
    if (B.rec_on) {   /* F1 recorder: the frame that just ended, every frame (gameplay or not) */
        const int r = bench_rec_frame();
        if (r) { B.rec_on = 0; if (r < 0) { B.rec_stop = 1; b_anomaly("rec_failed", 0); } }
    }
    if (B.state == BS_WAIT_GAME) {
        if (B.sc.autorun || !B.sc.ready || B.sc.busy) { bench_input(tap_buttons(), 0, 128, 128); return; }
        B.state = BS_RUN; step_start();
    }
    if (B.state == BS_RUN) run_step();
    if (B.state == BS_RUN && B.nograb && playable() && !anim_grabbing() && !duel_holds_nograb()) bench_player_nograb(1);
    if (B.state == BS_RUN) hv_drain();   /* anim4: new names to run/anim-have.txt */   /* a new zone's player starts with it clear */
    uint32_t buttons = 0; uint8_t sy = 128, sx = 128;
    const int kind = scen.s[B.step].kind;
    if (B.state == BS_RUN && playable() && kind != ST_ZONE && kind != ST_RELOAD) bot_drive(&buttons, &sy);
    if (B.state == BS_RUN && kind == ST_ANIM) buttons |= anim_buttons(&sx);   /* the grab test's struggle */
    if (B.state == BS_RUN && kind == ST_MSG && scen.s[B.step].on && playable()) {   /* anim4: msg stick=up|down (the crawl's StrafeForwardValue), walk */
        sy = scen.s[B.step].on == 1 ? 0 : 255;
        if (scen.s[B.step].n) buttons |= BENCH_BTN_SQUARE;
        buttons |= scen.s[B.step].hold;   /* anim9: walk hold= (msg steps leave it 0) */
    }
    if (B.state == BS_RUN && kind == ST_DUEL && playable() && duel_hold_r(&scen.s[B.step])) buttons |= BENCH_BTN_R;
    if (B.state == BS_RUN && kind == ST_DUEL && playable()) buttons |= duel_hold_extra(&scen.s[B.step]);   /* anim8: hit hold= */
    if (B.state == BS_RUN && kind == ST_PUZZLE) { buttons |= puzzle_hold(); sx = puzzle_stick(); }   /* anim7: the D-pad (or the stick) held moves the piece row's cursor */   /* anim4: hit/break in stance (R), as the bot's melee: attacks start from Combat_Idle; anim5: the finish's knockdown too, never while it waits for its target */
    buttons |= tap_buttons();
    if (B.state == BS_DONE) { bench_input(0, 0, 128, 128); sho_bench_live = 0; return; }   /* the DONE line stays on screen */
    bench_input(buttons, 1, sx, sy);
}

/* ---- debug menu, EXTRA page, MONSTERS rows (debug.c): one type in front of the player ----
 * Not a scenario step: the player fights by hand. The spawn comes from one of
 * the active zone's own spawners of that exact type (generic first, else a
 * street recycler; the next press takes the next spawner), the game creates
 * it at the designer's spot, and once it is alive it is moved in front of the
 * player (BM_R along the facing, more than one fanned out), its body shown if
 * its spawner hid it, and every enemy is made aware of the player (the game's
 * MsgSetAllEnemiesAware) so it comes at once. place = 0 leaves it at the
 * spawner and sends nothing (boss rows). Game thread (origins_debug_frame). */
#define BM_R 3.0f
static struct {
    int armed, place, queued, k;
    char type[48];
    uint64_t at;
    uint32_t before[B_MAX_ENEMIES]; int nbefore;
} BM;
/* 0 = no spawner of that type in this zone (msg says so), else spawns queued. */
int sho_bench_monster_spawn(const char *type, int n, int place, char *msg, size_t msgn){
    bench_spawner pick[B_MAX_SPAWNERS]; int ns;
    const int np = pick_spawners(type, 1, pick, &ns);
    char zone[64]; bench_zone_active(zone, sizeof zone);
    char line[200];
    if (!np) {
        snprintf(msg, msgn, "NO %.30s SPAWNER IN %.30s (%d SPAWNERS)", type, zone, ns);
        snprintf(line, sizeof line, "BENCH MONSTER type=%s zone=%s no_spawner spawners=%d", type, zone, ns);
        bench_log_line(line);
        return 0;
    }
    if (!BM.armed) {   /* a press while the last one is still coming adds to it */
        bench_enemy e[B_MAX_ENEMIES]; const int ne = bench_enemies(e, B_MAX_ENEMIES);
        BM.nbefore = 0; BM.queued = 0;
        for (int i = 0; i < ne; i++) BM.before[BM.nbefore++] = e[i].id;
    }
    int q = 0;
    for (int i = 0; i < n; i++) q += bench_spawn(pick[(BM.k + i) % np].id);
    BM.k += n;
    snprintf(BM.type, sizeof BM.type, "%s", type);
    BM.queued += q; BM.place = place; BM.at = bench_now_us(); BM.armed = q > 0 || BM.armed;
    if (q) snprintf(msg, msgn, "%.30s: %d QUEUED (%s %d OF %d)", type, q, pick[0].recycler ? "RECYCLER" : "SPAWNER", np, ns);
    else snprintf(msg, msgn, "%.30s: SPAWN REFUSED", type);
    snprintf(line, sizeof line, "BENCH MONSTER_QUEUE type=%s zone=%s queued=%d spawners=%d of=%d recycler=%d", type, zone, q, np, ns, pick[0].recycler);
    bench_log_line(line);
    return q;
}
/* Every frame from debug.c; 1 = done, `msg` has the outcome. */
int sho_bench_monster_frame(char *msg, size_t msgn){
    if (!BM.armed) return 0;
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    int fresh[B_MAX_ENEMIES], nf = 0;
    for (int i = 0; i < n; i++) {
        int old = 0;
        for (int j = 0; j < BM.nbefore; j++) if (BM.before[j] == e[i].id) old = 1;
        if (!old && e[i].alive) fresh[nf++] = i;
    }
    const uint64_t now = bench_now_us();
    if (BM.place && nf < BM.queued && now - BM.at < B_SPAWN_WAIT_US) return 0;
    if (!BM.place && now - BM.at < 1000000ull) return 0;   /* boss rows: just report what came */
    bench_player p; bench_player_read(&p);
    int placed = 0, shown = 0;
    char line[512];
    int o = snprintf(line, sizeof line, "BENCH MONSTER type=%s queued=%d new=%d", BM.type, BM.queued, nf);
    for (int k = 0; k < nf; k++) {
        bench_enemy *m = &e[fresh[k]];
        if (m->hidden && bench_enemy_show(m->id) > 0) shown++;
        if (BM.place && p.valid) {
            /* 0, +0.45, -0.45, +0.9 ... radians from the facing */
            const float a = 0.45f * (float)((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f);
            float dx, dz; b_turn(p.fx, p.fz, a < 0.0f ? a + 6.2831853f : a, &dx, &dz);
            if (bench_enemy_place(m->id, p.x + dx * BM_R, p.y, p.z + dz * BM_R) > 0) placed++;
        }
        if (o > 0 && o < (int)sizeof line - 64)
            o += snprintf(line + o, sizeof line - (size_t)o, " [%08X life=%d alert=%d hidden=%d hp=%.1f spawned_at=(%.2f,%.2f,%.2f)]",
                          (unsigned)m->id, m->life, m->alert, m->hidden, m->health, m->x, m->y, m->z);
    }
    const int aware = BM.place && nf ? bench_send("aware") : 0;
    if (o > 0 && o < (int)sizeof line - 48) snprintf(line + o, sizeof line - (size_t)o, " placed=%d shown=%d aware=%d", placed, shown, aware);
    bench_log_line(line);
    if (!BM.place) snprintf(msg, msgn, "%.30s: %d QUEUED AT ITS SPAWNER (%d NEW IN THE AI LIST)", BM.type, BM.queued, nf);
    else if (!nf) snprintf(msg, msgn, "%.30s: NOT CREATED IN %.0f S (%d PENDING)", BM.type, B_SPAWN_WAIT_US / 1e6, bench_spawn_pending());
    else snprintf(msg, msgn, "%.30s: %d IN FRONT%s%s  CROSS: ONE MORE", BM.type, placed, placed < nf ? " (SOME NOT MOVED)" : "", shown ? " SHOWN" : "");
    BM.armed = 0;
    return 1;
}

/* ---- debug menu, EXTRA page, REC row: the recorders while the player plays by hand ----
 * Not a scenario step (bench12d: a whole fight with every weapon went unrecorded,
 * the recorder only ran from scenario steps). The row cycles OFF -> ALL -> F1 ONLY -> OFF.
 *  F1 (both modes): one frame every MR_EVERY_US of whatever is on screen (gameplay,
 *    combat, cutscenes; not while the debug menu is open) into
 *    run/rec/M<start>_<zone>_<part>.shrec, a new file per zone and every MR_VIEWS views.
 *  ALL: also F2 effects, F3 physics, F4 characters every substep (sho_rec_sim.c) into
 *    run/rec/S<start>_<zone>_<part>.shsim, a new file per zone and every MR_SIM_TICKS ticks.
 * rec1: no memory for the recorders' block is never FATAL here: "REC: NO MEMORY" and
 * the game goes on. REC STAT every MR_STAT_US and at off. Game thread. */
#define MR_EVERY_US 1000000ull
#define MR_VIEWS 120
#define MR_SIM_TICKS 3000u
#define MR_STAT_US 10000000ull
enum { MR_OFF = 0, MR_ALL = 1, MR_F1 = 2, MR_SIM = 3 };   /* anim4: SIM = F2-F4 only, no F1 frames */
static struct {
    int on, busy, part, views, spart;
    unsigned frames, files, fails, sfiles, sfails;
    uint64_t last, busy_at, stat_at;
    unsigned long stamp;   /* wall clock at REC ON: file names never repeat across boots */
    char zone[48], file[96], szone[48], sfile[96];
    char tag[40];   /* anim1: the anim step's type, in the file names (one file per type) */
    int scen;       /* anim1: turned on by the scenario's `rec all` */
} MR;
static const char *mr_mode(void){ return MR.on == MR_ALL ? "all" : MR.on == MR_F1 ? "f1" : MR.on == MR_SIM ? "sim" : "off"; }
static void mr_close(void){
    if (!MR.file[0]) return;
    static char inv[2400], line[2600];
    bench_rec_end(inv, (int)sizeof inv);
    snprintf(line, sizeof line, "BENCH MREC close views=%d %s", MR.views, inv[0] ? inv : "empty");
    b_emit(line);
    MR.file[0] = 0; MR.views = 0; MR.busy = 0;
}
static void mr_sim_close(void){
    if (!MR.sfile[0]) return;
    static char inv[2000], line[2200];
    bench_sim_end(inv, (int)sizeof inv);
    snprintf(line, sizeof line, "BENCH SREC close %s", inv[0] ? inv : "empty");
    b_emit(line);
    MR.sfile[0] = 0;
}
static void mr_stat(const char *why){
    char s[700], line[900];
    bench_rec_stat(s, sizeof s);
    snprintf(line, sizeof line, "REC STAT mode=%s why=%s f1_frames=%u f1_files=%u f1_fails=%u sim_files=%u sim_fails=%u sim_ticks=%u %s",
             mr_mode(), why, MR.frames, MR.files, MR.fails, MR.sfiles, MR.sfails, bench_sim_ticks(), s);
    b_emit(line);
}
static void mr_off(const char *why){
    if (!MR.on) return;
    mr_close();
    mr_sim_close();
    mr_stat(why);
    MR.on = MR_OFF;
    bench_rec_coverage_clear();
    char line[200];
    snprintf(line, sizeof line, "BENCH MREC off frames=%u files=%u fails=%u sim_files=%u reason=%s", MR.frames, MR.files, MR.fails, MR.sfiles, why);
    b_emit(line);
}
static void mr_atexit(void){ mr_off("exit"); }
/* REC ALL on (the REC row, or the scenario's `rec all`): 1 = on, 0 = no memory
 * for the recorders' block (never FATAL), -1 = no recorder in this build. */
static int mr_start(const char *by, int mode){
    char line[200];
    const int mem = bench_rec_memory();
    if (mem < 0) return -1;
    if (!mem) {
        bench_heap h; bench_heap_read(&h);
        snprintf(line, sizeof line, "BENCH MREC no_memory heap_used=%ld heap_free=%ld free_user=%ld", h.used, h.free_in_heap, h.free_user);
        b_emit(line);
        return 0;
    }
    static int registered;
    if (!registered) { registered = 1; atexit(mr_atexit); }
    memset(&MR, 0, sizeof MR);
    MR.on = mode == MR_SIM ? MR_SIM : MR_ALL; MR.stamp = (unsigned long)time(NULL); MR.stat_at = bench_now_us();
    snprintf(line, sizeof line, "BENCH MREC on mode=%s every_ms=%u stamp=%lu by=%s", mr_mode(), (unsigned)(MR_EVERY_US / 1000), MR.stamp, by);
    b_emit(line);
    mr_stat("on");
    return 1;
}
/* anim1: close both files now (the next frame opens new ones named after `tag`). */
static void mr_split(const char *tag){
    if (!MR.on) return;
    mr_close(); mr_sim_close();
    snprintf(MR.tag, sizeof MR.tag, "%s", tag ? tag : "");
}
/* debug.c: 0 off, 1 ALL, 2 F1 ONLY */
int sho_bench_rec_manual_on(void){ return MR.on; }
unsigned sho_bench_rec_manual_frames(void){ return MR.frames; }
/* REC row: the next mode. msg: the outcome for the menu. Returns the new mode. */
int sho_bench_rec_manual_toggle(char *msg, size_t msgn){
    char line[300];
    if (MR.on == MR_ALL) {
        mr_sim_close();
        MR.on = MR_F1;
        snprintf(line, sizeof line, "BENCH MREC mode=f1 frames=%u sim_files=%u", MR.frames, MR.sfiles);
        b_emit(line);
        bench_rec_coverage_clear();
        snprintf(msg, msgn, "REC F1 ONLY: 1 FRAME A SECOND (ROW AGAIN: OFF)");
        return MR_F1;
    }
    if (MR.on == MR_F1) {
        mr_off("menu");
        snprintf(msg, msgn, "REC OFF: %u FRAMES IN %u FILES, %u SIM FILES", MR.frames, MR.files, MR.sfiles);
        return MR_OFF;
    }
    if (sho_bench_live) { snprintf(msg, msgn, "STOP THE BENCH FIRST"); return MR_OFF; }
    const int r = mr_start("menu", MR_ALL);
    if (r < 0) { snprintf(msg, msgn, "REC OFF: NO RECORDER IN THIS BUILD"); return MR_OFF; }
    if (!r) { snprintf(msg, msgn, "REC: NO MEMORY"); return MR_OFF; }
    snprintf(msg, msgn, "REC ALL: F1 1/S + F2-F4 EVERY STEP (ROW AGAIN: F1 ONLY)");
    return MR_ALL;
}
static int mr_no_memory(char *status, size_t statusn){
    mr_off("no_memory");
    snprintf(status, statusn, "REC: NO MEMORY");
    return 0;
}
/* Every frame from debug.c. menu_open: start no new F1 frame (the menu would be in it).
 * status: "REC ..." while on. Returns 1 while on. */
int sho_bench_rec_manual_frame(int menu_open, char *status, size_t statusn){
    if (!MR.on) return 0;
    const uint64_t now = bench_now_us();
    char zone[48]; bench_zone_active(zone, sizeof zone);
    /* F2-F4: one file per zone (a load in between keeps it: the load's ticks are in it) */
    if ((MR.on == MR_ALL || MR.on == MR_SIM) && zone[0]) {
        if (MR.sfile[0] && (strcmp(zone, MR.szone) || bench_sim_ticks() >= MR_SIM_TICKS)) mr_sim_close();
        if (!MR.sfile[0]) {
            if (strcmp(zone, MR.szone)) MR.spart = 0;
            snprintf(MR.szone, sizeof MR.szone, "%s", zone);
            if (MR.tag[0]) snprintf(MR.sfile, sizeof MR.sfile, "S%08lX_%.30s_%.30s_%d", MR.stamp, MR.szone, MR.tag, ++MR.spart);
            else snprintf(MR.sfile, sizeof MR.sfile, "S%08lX_%.40s_%d", MR.stamp, MR.szone, ++MR.spart);
            const int r = bench_sim_begin(MR.sfile, MR.szone);
            char line[200];
            if (r == 1) { MR.sfiles++; snprintf(line, sizeof line, "BENCH SREC open file=%s.shsim zone=%s", MR.sfile, MR.szone); b_emit(line); }
            else if (r == -2) return mr_no_memory(status, statusn);
            else { MR.sfails++; snprintf(line, sizeof line, "BENCH SREC open_failed file=%s r=%d", MR.sfile, r); b_emit(line); MR.sfile[0] = 0; }
        }
    }
    if (MR.busy) {   /* the frame that just ended belongs to the armed view */
        const int r = bench_rec_frame();
        if (r) {
            MR.busy = 0;
            if (r < 0) {
                MR.fails++;
                char line[160]; snprintf(line, sizeof line, "BENCH MREC failed file=%s fails=%u", MR.file, MR.fails); b_emit(line);
                mr_close();   /* a failed file takes nothing more; the next frame opens a new one */
            }
        } else if (now - MR.busy_at > B_REC_MAX_US) { MR.fails++; mr_close(); }
    } else if (MR.on != MR_SIM && !menu_open && now - MR.last >= MR_EVERY_US) {   /* anim4: SIM takes no F1 frame */
        if (zone[0]) {   /* no zone: loading, nothing to record */
            if (MR.file[0] && (strcmp(zone, MR.zone) || MR.views >= MR_VIEWS)) mr_close();
            if (!MR.file[0]) {
                if (strcmp(zone, MR.zone)) MR.part = 0;
                snprintf(MR.zone, sizeof MR.zone, "%s", zone);
                if (MR.tag[0]) snprintf(MR.file, sizeof MR.file, "M%08lX_%.30s_%.30s_%d", MR.stamp, MR.zone, MR.tag, ++MR.part);
                else snprintf(MR.file, sizeof MR.file, "M%08lX_%.40s_%d", MR.stamp, MR.zone, ++MR.part);
                MR.files++;
            }
            char view[32]; snprintf(view, sizeof view, "m_%u", MR.frames + 1);
            const int r = bench_rec_begin(MR.file, view, 1u);
            MR.last = now;
            if (r == 1) { MR.busy = 1; MR.busy_at = now; MR.views++; MR.frames++; }
            else if (r == -2) return mr_no_memory(status, statusn);
            else if (r < 0) {
                MR.on = MR_OFF; MR.file[0] = 0;
                b_emit("BENCH MREC off reason=recorder_unavailable");
                snprintf(status, statusn, "REC OFF: NO RECORDER IN THIS BUILD");
                return 0;
            }
        }
    }
    if (now - MR.stat_at >= MR_STAT_US) { MR.stat_at = now; mr_stat("periodic"); }
    if (MR.on == MR_ALL) snprintf(status, statusn, "REC ALL %u F1, %u SIM T", MR.frames, bench_sim_ticks());
    else if (MR.on == MR_SIM) snprintf(status, statusn, "REC SIM %u T", bench_sim_ticks());
    else snprintf(status, statusn, "REC F1 %u", MR.frames);
    return 1;
}

/* ---- anim1: the animation coverage step ------------------------------------------------------
 * `rec all|off`: the REC row's ALL mode from the scenario (F1 one frame a second,
 * F2-F4 every substep, sho_bench_rec_manual_frame keeps driving it from debug.c);
 * the anim step splits the files per type (S<stamp>_<zone>_<type>_<part>.shsim).
 *
 * `anim <Type|Travis> ...`: drives one character type through its animation data
 * by itself, so the recordings reach every clip and graph state:
 *  find    a monster: one from the zone's own spawner of that exact type (as the
 *          MONSTERS rows), moved 3 units in front of the player, shown, made
 *          aware; Travis: the player, with what the scenario put in his hands.
 *  clips   (clips=1) every clip of the type's table once on its own layer, for
 *          its full length (capped by clip_max), with the graph update held
 *          (bench_anim_play_clip): animation/skin data for F1, nothing for F4.
 *  states  (states=1) every graph state in turn through the game's own state
 *          entry (bench_anim_force_state); the game's logic then runs on: the
 *          step waits until the graph leaves the state by itself plus `tail`
 *          seconds of what follows, at most `sec`: transitions for F4, effects
 *          for F2, the clips each state chooses. Filters: only=<words> keeps the
 *          states whose name has one of them (plus, with generic=1, the states
 *          naming no weapon family), skip=<words> drops them; deaths go last.
 *  grab    (grab=1, a type with a GrabStart state) twice as a pair with the
 *          player: no grab off, the monster 1 unit in front facing him, GrabStart
 *          entered; once with no input (the monster wins), once struggling
 *          (all face buttons and the stick); then no grab on again.
 * A target that dies or disappears (forced deaths) is replaced from the spawner
 * (up to 4 times). Travis: the held weapon is given and equipped again when a
 * state breaks it, its ammo given again under 8 rounds. Per type: BENCH ANIM
 * COVER (the recorder's seen/total before and after) and BENCH ANIM MISSING.
 *
 * anim2 (anim1 died on the device at FinishMoveJunction, a finishing move with
 * no target: see bench_anim_state_partner):
 *  - a state that needs a partner the stand does not give is not forced
 *    (BENCH ANIM skip ... why=partner:<rule>);
 *  - every forced item (clip, state, grab try) has a line before it (BENCH ANIM
 *    do: phase, position, index, name) and its result after (BENCH ANIM done:
 *    played / refused / left_to=<state> / timeout_in=<state> / target_lost, ms);
 *  - run/anim-progress.txt holds the step's position and the item in progress;
 *    after a crash the scenario resumes at the type's own zone entry and the step
 *    goes on from the next item, the crashed one blacklisted for the step
 *    (BENCH ANIM crashed / resume / skip why=crashed_before), at most
 *    AP_MAX_CRASHES times per step (then the next zone, as before).
 *
 * anim3 (anim2 died at DecideWhatToDo and Reload with bare hands: their gun
 * events take the held item, NULL with fists; the class is "a state forced
 * outside the context the graph enters it in"): before a state is forced,
 * bench_anim_state_check (sho_bench_io.c) reads the graph and the context from
 * the game (held item, target, the graph's context parameters) and skips the
 * state with why=guard:<condition> (no transition from the step's start state
 * reaches it in this context), why=code_entered (only game code enters it;
 * entered= lets named ones through), why=partner:/weapon:event_<name>[@state]
 * (a code event of it or of a state it goes on to needs a partner / a held
 * gun) or why=event_unknown:<name> (a handler not read). BENCH ANIM ctx logs
 * the context per type, BENCH ANIM plan the step's decisions up front;
 * bench/anim_graph.py computes the same table offline from SH.ARC. */
enum { AP_FIND, AP_CLIPS, AP_STATES, AP_GRAB, AP_DONE };
#define A_MAX_ORDER 512
#define A_RESPAWNS 4
#define A_FIND_US 8000000ull
#define A_SETTLE_US 1000000ull
#define A_GRAB_US 20000000ull   /* anim4: 20 s (8 s never reached Ariel's TNFLost nor the second Straightjacket round, GT2Idle) */
static const char *const a_family[] = { "Bat", "Sword", "Fist", "Knife", "Spear", "Bulk", "Pistol", "Handgun", "Shotgun", "Rifle", "FireAuto" };
static struct {
    int active, phase, sub, resume_phase;
    uint32_t who; int player;
    char tag[40], weapon[48], ammo[56];
    int i, k, norder; short order[A_MAX_ORDER];
    int clips, states, grab_state;
    uint64_t at, left_at, status_at;
    float len;
    int respawns, nbefore; uint32_t before[B_MAX_ENEMIES];
    int forced, refused, natural, timeouts, played, play_refused, gone, regives, ammo_gives, no_hold;
    int grab_k, grabbing, mash, grab_seen[2];
    unsigned c0, s0;
    int partner, crashed_skips, crashes, left_to; uint64_t item_at;   /* anim2 */
    int root, guarded, weapon_skips, code_skips, unknown_skips;          /* anim3 */
    int have_skips; uint32_t reuse; uint64_t reuse_at;                   /* anim4 */
    int hv0;                                                             /* anim5: hv_new at the step's start */
    /* anim6: the grab try's QTE (bench_tnf): what the game showed, what the stand pressed, the
     * Won/Lost states both graphs entered */
    uint32_t press, press_prev;
    int g_qte, g_qte_mixed, g_prompt, g_nprompt, g_presses, g_pw, g_pl, g_mw, g_ml, g_pst, g_mst, g_map_bad, g_swap, g_verdict;
    float g_pmin, g_pmax;
    uint64_t g_out_at;
    char g_shown[160], g_pressed[200], g_states[640];
    char g_res[2][12];                                                   /* the result of each try */
} A;
/* anim2: the step's progress on the card, written before and after every
 * forced item (kind 'c' clip, 's' state, 'g' grab try; pos = the position in
 * its phase, idx = the clip / state index); bad = the items that crashed. */
#define AP_MAX_BAD 64
#define AP_MAX_CRASHES 8
static struct {
    int step, phase, pos, pending, idx, crashes, nbad;
    char kind, name[48], badk[AP_MAX_BAD]; short badi[AP_MAX_BAD];
} AP;
static const char *const ap_phase_name[] = { "find", "clip", "state", "grab", "done" };
static void ap_path(char *p, size_t n){ b_path(p, n, bench_out_dir(), "anim-progress.txt"); }
static void ap_write(void){
    char path[256], bad[AP_MAX_BAD * 8]; size_t o = 0;
    bad[0] = 0;
    for (int i = 0; i < AP.nbad && o + 9 < sizeof bad; i++) o += (size_t)snprintf(bad + o, sizeof bad - o, "%s%c%d", i ? "," : "", AP.badk[i], AP.badi[i]);
    ap_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "SHO_ANIM 1 hash=%08X step=%d phase=%d pos=%d pending=%d kind=%c idx=%d crashes=%d name=%s bad=%s\n",
            (unsigned)scen.hash, AP.step, AP.phase, AP.pos, AP.pending, AP.kind ? AP.kind : '-', AP.idx, AP.crashes,
            AP.name[0] ? AP.name : "-", AP.nbad ? bad : "-");
    fclose(f);
}
static int ap_read(void){
    char path[256], name[48], bad[512], kind = '-'; unsigned hash = 0;
    memset(&AP, 0, sizeof AP);
    ap_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    const int ok = fscanf(f, "SHO_ANIM 1 hash=%X step=%d phase=%d pos=%d pending=%d kind=%c idx=%d crashes=%d name=%47s bad=%511s",
                          &hash, &AP.step, &AP.phase, &AP.pos, &AP.pending, &kind, &AP.idx, &AP.crashes, name, bad) == 10;
    fclose(f);
    if (!ok || hash != scen.hash || AP.phase < AP_FIND || AP.phase > AP_DONE || AP.pos < 0) { memset(&AP, 0, sizeof AP); return 0; }
    AP.kind = kind == '-' ? 0 : kind;
    snprintf(AP.name, sizeof AP.name, "%s", strcmp(name, "-") ? name : "");
    for (char *q = bad; strcmp(bad, "-") && *q && AP.nbad < AP_MAX_BAD; ) {
        AP.badk[AP.nbad] = *q++; AP.badi[AP.nbad++] = (short)strtol(q, &q, 10);
        if (*q != ',') break;
        q++;
    }
    return 1;
}
static int ap_bad(char kind, int idx){ for (int i = 0; i < AP.nbad; i++) if (AP.badk[i] == kind && AP.badi[i] == idx) return 1; return 0; }
/* Before a forced item: its line in the logs, then the card file says it is in progress. */
static void ap_item(const bench_step *s, char kind, int pos, int n, int idx, const char *name, const char *extra){
    size_t j = 0;
    for (const char *q = name ? name : ""; *q && j + 1 < sizeof AP.name; q++) AP.name[j++] = *q == ' ' ? '_' : *q;
    AP.name[j] = 0;
    AP.phase = A.phase; AP.pos = pos; AP.pending = 1; AP.kind = kind; AP.idx = idx;
    char line[260];
    snprintf(line, sizeof line, "BENCH ANIM do step=%d type=%s %s %d/%d idx=%d name=%s%s", B.step, s->name, ap_phase_name[A.phase], pos + 1, n, idx,
             AP.name[0] ? AP.name : "-", extra ? extra : "");
    b_emit(line);
    ap_write();
    A.item_at = B.now;
}
/* After it: the result line; the card file moves on to position `next`. */
static void ap_done(const bench_step *s, const char *result, int next){
    if (!AP.pending) return;
    char line[300];
    snprintf(line, sizeof line, "BENCH ANIM done step=%d type=%s %s idx=%d name=%s result=%s ms=%d", B.step, s->name, ap_phase_name[AP.phase], AP.idx,
             AP.name[0] ? AP.name : "-", result, (int)((B.now - A.item_at) / 1000u));
    b_emit(line);
    AP.pending = 0; AP.pos = next;
    ap_write();
}
static void ap_skip(const bench_step *s, int pos, int n, int idx, const char *name, const char *why){
    char line[300];
    snprintf(line, sizeof line, "BENCH ANIM skip step=%d type=%s %s %d/%d idx=%d name=%s why=%s", B.step, s->name, ap_phase_name[A.phase], pos + 1, n, idx,
             name && name[0] ? name : "-", why);
    b_emit(line);
}
/* After a crash or hang in step `crashed`: an anim step resumes at its type's
 * zone entry (the settings, give and equip run again) with the item that was in
 * progress blacklisted. -1 = not an anim step / no progress / too many crashes. */
static int anim_resume_step(int crashed){
    if (crashed < 0 || crashed >= scen.nsteps || scen.s[crashed].kind != ST_ANIM) return -1;
    if (!ap_read() || AP.step != crashed || AP.phase == AP_DONE) return -1;
    const bench_step *s = &scen.s[crashed];
    char line[300];
    if (AP.crashes >= AP_MAX_CRASHES) {
        snprintf(line, sizeof line, "BENCH ANIM give_up step=%d type=%s crashes=%d (the next zone)", crashed, s->name, AP.crashes); b_emit(line);
        return -1;
    }
    int z = crashed;
    while (z > 0 && scen.s[z].kind != ST_ZONE) z--;
    if (scen.s[z].kind != ST_ZONE) return -1;
    AP.crashes++;
    if (AP.pending) {
        if (AP.nbad < AP_MAX_BAD && !ap_bad(AP.kind, AP.idx)) { AP.badk[AP.nbad] = AP.kind; AP.badi[AP.nbad++] = (short)AP.idx; }
        snprintf(line, sizeof line, "BENCH ANIM crashed step=%d type=%s %s pos=%d idx=%d name=%s crashes=%d (blacklisted; the step goes on after it from step %d)",
                 crashed, s->name, ap_phase_name[AP.phase], AP.pos + 1, AP.idx, AP.name[0] ? AP.name : "-", AP.crashes, z);
        b_emit(line);
        b_anomaly("anim_item_crash", AP.idx);
        AP.pending = 0; AP.pos++;
    } else {
        snprintf(line, sizeof line, "BENCH ANIM crashed step=%d type=%s %s pos=%d outside an item crashes=%d (again from step %d)",
                 crashed, s->name, ap_phase_name[AP.phase], AP.pos + 1, AP.crashes, z);
        b_emit(line);
    }
    ap_write();
    return z;
}
static int a_word(const char *list, const char *name){   /* a comma list word inside name (no case) */
    char w[48];
    for (const char *p = list; p && *p; ) {
        const char *e = strchr(p, ',');
        const size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n && n < sizeof w) { memcpy(w, p, n); w[n] = 0; if (contains_ci(name, w)) return 1; }
        p = e ? e + 1 : NULL;
    }
    return 0;
}
static int a_generic(const char *name){
    for (unsigned f = 0; f < sizeof a_family / sizeof a_family[0]; f++) if (contains_ci(name, a_family[f])) return 0;
    return 1;
}
static int a_deadly(const char *name){ return contains_ci(name, "dead") || contains_ci(name, "death") || contains_ci(name, "killed"); }
static int anim_grabbing(void){ return A.active && A.grabbing; }
/* anim6: the input try presses what the game asks for, as a player does (a_grab_drive):
 * mash = the mash button, down until the player's tick has seen it down, up until it has
 * seen it up (every press a rising edge); prompt = the shown button once it is shown, held
 * until the game decided. Nothing else, no stick (anim1-5 held all four face buttons: the
 * prompt takes the first held one, Cross, so it won only when Cross was shown). */
static uint32_t anim_buttons(uint8_t *ax){
    (void)ax;
    return A.active && A.grabbing && A.mash ? A.press : 0u;
}
static void a_status(const bench_step *s, const char *what, int i, int n){
    if (B.now - A.status_at < 500000ull) return;
    A.status_at = B.now;
    char line[100];
    snprintf(line, sizeof line, "ANIM %.24s %s %d/%d  STEP %d/%d  %s", s->name, what, i, n, B.step + 1, scen.nsteps,
             MR.on == MR_ALL ? "REC ALL" : MR.on == MR_SIM ? "REC SIM" : "NO REC");
    bench_status(line);
}
static int a_alive(void){
    if (A.player) { bench_anim a; bench_anim_read(BENCH_WHO_PLAYER, &a); return a.valid; }
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    for (int i = 0; i < n; i++) if (e[i].id == A.who) return e[i].alive;
    return 0;
}
static void a_cover(const char *when, const bench_step *s){
    static char miss[1800], line[2200];
    unsigned cs, ct, ss, st;
    const int r = bench_anim_cover(A.player ? BENCH_WHO_PLAYER : A.who, &cs, &ct, &ss, &st, miss, (int)sizeof miss);
    if (!strcmp(when, "before")) { A.c0 = cs; A.s0 = ss; return; }
    char held[48]; held[0] = 0; if (A.player) bench_equipped(held, sizeof held);
    snprintf(line, sizeof line, "BENCH ANIM COVER step=%d type=%s who=%08X held=%s rec=%d clips=%u/%u (+%u) states=%u/%u (+%u) played=%d play_refused=%d "
             "forced=%d refused=%d left=%d timeouts=%d respawns=%d gone=%d grab_no_input=%s grab_input=%s regives=%d ammo_gives=%d no_hold=%d "
             "partner_skips=%d crashed_skips=%d crashes=%d why=%s guard_skips=%d weapon_skips=%d code_skips=%d unknown_skips=%d have_skips=%d have_new=%d have_total=%d",
             B.step, s->name, (unsigned)A.who, A.player ? (held[0] ? held : "fists") : "-", r, cs, ct, cs - (cs >= A.c0 ? A.c0 : cs), ss, st,
             ss - (ss >= A.s0 ? A.s0 : ss), A.played, A.play_refused, A.forced, A.refused, A.natural, A.timeouts, A.respawns, A.gone,
             A.g_res[0][0] ? A.g_res[0] : "-", A.g_res[1][0] ? A.g_res[1] : "-", A.regives, A.ammo_gives, A.no_hold, A.partner, A.crashed_skips, A.crashes, when,
             A.guarded, A.weapon_skips, A.code_skips, A.unknown_skips, A.have_skips, hv_new - A.hv0, nhv);
    b_emit(line);
    if (r == 0) { snprintf(line, sizeof line, "BENCH ANIM MISSING step=%d %s", B.step, miss); b_emit(line); }
}
static void a_order(const bench_step *s){
    A.norder = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < A.states && A.norder < A_MAX_ORDER; i++) {
            char nm[48];
            if (!bench_anim_state_name(A.player ? BENCH_WHO_PLAYER : A.who, i, nm, sizeof nm)) continue;
            if (a_deadly(nm) != pass) continue;
            if (s->only[0] && !a_word(s->only, nm) && !((s->n & ANIM_GENERIC) && a_generic(nm))) continue;
            if (s->skip[0] && a_word(s->skip, nm)) continue;
            A.order[A.norder++] = (short)i;
        }
}
static void a_weapon_check(void){
    if (!A.player) return;
    if (A.weapon[0]) {
        char held[48]; bench_equipped(held, sizeof held);
        if (strcmp(held, A.weapon)) { bench_give(A.weapon, 1); bench_equip(A.weapon); A.regives++; }   /* a breakable broke (Katana ~14 hits) */
    }
    if (A.ammo[0]) { const int c = bench_item_count(A.ammo); if (c >= 0 && c < 8 && bench_give(A.ammo, 0)) A.ammo_gives++; }
}
static void a_done(const bench_step *s, const char *why){
    ap_done(s, why, AP.pos + 1);
    AP.phase = AP_DONE; ap_write();
    bench_anim_release();
    if (A.grabbing) { A.grabbing = 0; A.mash = 0; if (B.nograb) bench_player_nograb(1); }
    if (!A.player && A.who) bench_anim_force_state(A.who, 0);
    a_cover(why, s);
    mr_split("");
    hv_drain();   /* anim5: the step's new names are in run/anim-have.txt before the next step */
    if (A.grab_state > 0 && !A.g_verdict && strcmp(why, "zone_changed")) step_verdict(s, 0, A.grab_seen[0] || A.grab_seen[1] ? "no_input_try" : "not_grabbed");   /* anim6: the input try gives it */
    A.active = 0;
    next_step();
}
static void anim_abort(const char *why){
    if (A.active) {
        bench_anim_release();
        if (A.grabbing && B.nograb) bench_player_nograb(1);
        A.active = 0; A.grabbing = 0; A.mash = 0;
    }
    if (MR.scen && MR.on) { mr_off(why); MR.scen = 0; }
}
/* Not in gameplay (cutscene, menu, load): no clip held over it; the clip starts again after. */
static void anim_not_playable(void){
    if (!A.active) return;
    bench_anim_release();
    A.press = 0;   /* anim6: the try's input resumes with the game */
    if (A.phase == AP_CLIPS) A.sub = 0;
}
static void a_begin(const bench_step *s){
    memset(&A, 0, sizeof A);
    A.hv0 = hv_new;
    A.active = 1; A.player = !strncmp(s->name, "Travis", 6) || streq_ci(s->name, "player");   /* anim4: TravisWithAlessa is a player type too */
    A.phase = AP_FIND; A.norder = -1; A.resume_phase = (s->n & ANIM_CLIPS) ? AP_CLIPS : (s->n & ANIM_STATES) ? AP_STATES : AP_GRAB;
    if (A.player) {
        bench_equipped(A.weapon, sizeof A.weapon);
        if (A.weapon[0]) { snprintf(A.ammo, sizeof A.ammo, "%.48sAmmo", A.weapon); if (bench_item_count(A.ammo) < 0) A.ammo[0] = 0; }
        snprintf(A.tag, sizeof A.tag, "Travis_%.30s", A.weapon[0] ? A.weapon : "Fists");
    } else snprintf(A.tag, sizeof A.tag, "%.38s", s->name);
    mr_split(A.tag);
    /* anim2: after a crash in this step, go on where it was (the crashed item is blacklisted) */
    const int again = B.resumed && ap_read() && AP.step == B.step && AP.crashes > 0 && AP.phase != AP_DONE;
    if (!again) { memset(&AP, 0, sizeof AP); AP.step = B.step; }
    else if (AP.phase == AP_CLIPS || AP.phase == AP_STATES || AP.phase == AP_GRAB) {
        A.resume_phase = AP.phase;
        if (AP.phase == AP_CLIPS) A.i = AP.pos; else if (AP.phase == AP_STATES) A.k = AP.pos; else A.grab_k = AP.pos;
    }
    A.crashes = again ? AP.crashes : 0;
    AP.phase = again ? AP.phase : AP_FIND; AP.pending = 0;
    ap_write();
    char line[1024];   /* anim4b: -Werror=format-truncation once the guard changed the inlining */
    snprintf(line, sizeof line, "BENCH ANIM start step=%d type=%s flags=%d only=%s skip=%s sec=%.1f tail=%.1f held=%s resume=%s pos=%d crashes=%d blacklisted=%d",
             B.step, s->name, s->n, s->only[0] ? s->only : "-", s->skip[0] ? s->skip : "-", s->sec, s->r, A.player ? (A.weapon[0] ? A.weapon : "fists") : "-",
             again ? ap_phase_name[AP.phase] : "no", again ? AP.pos + 1 : 0, A.crashes, again ? AP.nbad : 0);
    b_emit(line);
}
/* The recorder's type label of a candidate (the spawn queue's type, 0887E264;
 * "CEnemyBehaviour.<Type>" cut to 31 characters): a street recycler or an arrival
 * spawner of another type must not be taken for the wanted one (TO_MO makes
 * Carrions all the time). An unknown label (no recorder, not seen spawning) passes. */
static int a_type_ok(uint32_t id, const char *name){
    static char line[1800];
    unsigned a, b, c, d;
    if (bench_anim_cover(id, &a, &b, &c, &d, line, (int)sizeof line) < 0 || strncmp(line, "type=", 5)) return 1;
    char label[48]; size_t n = 0;
    for (const char *q = line + 5; *q && *q != ' ' && n + 1 < sizeof label; q++) label[n++] = *q;
    label[n] = 0;
    const char *t = strchr(label, '.');
    if (!t) return 1;   /* "Enemy_<def>": not labelled */
    t++;
    if (n >= 31) return !strncmp(t, name, strlen(t));   /* cut label: a prefix of the name */
    return !strcmp(t, name);
}
/* anim3: the context the state check reads, and its decisions for this step up front
 * (the check runs again before each state: the held item or ammo may change). */
static void a_ctx(const bench_step *s){
    bench_anim_ctx x; bench_anim_ctx_read(A.who, &x);
    char line[512], rn[48];
    if (!bench_anim_state_name(A.who, A.root, rn, sizeof rn)) snprintf(rn, sizeof rn, "%d", A.root);
    snprintf(line, sizeof line, "BENCH ANIM ctx step=%d type=%s root=%s held=%s category=%d target=%d HeldWeaponClass=%d HasBullets=%d HasAmmo=%d "
             "EnableFinishingMove=%d entered=%s", B.step, s->name, rn, x.held[0] ? x.held : "-", x.held_category, x.target, x.weapon_class,
             x.bullets, x.ammo, x.finish, s->entered[0] ? s->entered : "-");
    b_emit(line);
}
static void a_plan(const bench_step *s){
    static char line[1800];
    int nf = 0, ng = 0, nw = 0, np = 0, nc = 0, nu = 0, nh = 0, first = 1;
    size_t o = (size_t)snprintf(line, sizeof line, "BENCH ANIM plan step=%d type=%s skip=", B.step, s->name);
    for (int k = 0; k < A.norder; k++) {
        char why[96], nm[48];
        if (bench_anim_state_name(A.who, A.order[k], nm, sizeof nm) && hv_has(s->name, 's', nm)) { nh++; continue; }   /* anim4 */
        if (bench_anim_state_check(A.who, A.order[k], A.root, s->entered, why, sizeof why) <= 0) { nf++; continue; }
        if (!strncmp(why, "guard", 5)) ng++; else if (!strncmp(why, "weapon", 6)) nw++; else if (!strncmp(why, "partner", 7)) np++;
        else if (!strncmp(why, "code", 4)) nc++; else nu++;
        bench_anim_state_name(A.who, A.order[k], nm, sizeof nm);
        if (o + 200 < sizeof line) { o += (size_t)snprintf(line + o, sizeof line - o, "%s%s#%d", first ? "" : ",", nm, A.order[k]); first = 0; }
    }
    if (first && o + 4 < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "-");
    if (o + 100 < sizeof line)
        snprintf(line + o, sizeof line - o, " force=%d guard=%d weapon=%d partner=%d code_entered=%d unknown=%d have=%d", nf, ng, nw, np, nc, nu, nh);
    b_emit(line);
}
/* anim2: what the type's tables hold for this step's filters (clip_only= for the clips,
 * only=/skip=/generic= for the states), so a zone-only run shows what it found there. */
static void a_table(const bench_step *s){
    static char line[1600];
    char nm[48]; int sub, nc = 0; float len; size_t o;
    o = (size_t)snprintf(line, sizeof line, "BENCH ANIM table step=%d type=%s zone=%s clips=%d states=%d clip_only=%s found_clips=", B.step, s->name,
                         B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", A.clips, A.states, s->clip_only[0] ? s->clip_only : "-");
    for (int i = 0; i < A.clips; i++) {
        if (!bench_anim_clip(A.who, i, nm, sizeof nm, &sub, &len) || (s->clip_only[0] && !a_word(s->clip_only, nm))) continue;
        nc++;
        if (s->clip_only[0] && o + 60 < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "%s%s#%d", nc > 1 ? "," : "", nm, i);
    }
    if (!s->clip_only[0] && o + 16 < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "all");
    a_order(s);
    if (o + 32 < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, " n_clips=%d found_states=", nc);
    for (int k = 0; k < A.norder; k++)
        if (bench_anim_state_name(A.who, A.order[k], nm, sizeof nm) && o + 60 < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "%s%s#%d", k ? "," : "", nm, A.order[k]);
    if (o + 32 < sizeof line) snprintf(line + o, sizeof line - o, " n_states=%d", A.norder);
    b_emit(line);
    if ((s->clip_only[0] || s->only[0]) && !((s->n & ANIM_CLIPS) && nc) && !A.norder) b_anomaly("anim_none_found", B.cur_zone);
    a_plan(s);
    A.norder = -1;
}
static void a_find(const bench_step *s){
    char line[300];
    if (A.player) {
        bench_anim a; bench_anim_read(BENCH_WHO_PLAYER, &a);
        if (!a.valid) { b_anomaly("anim_no_player", 0); a_done(s, "no_player"); return; }
        if (strcmp(s->name, "Travis") && strcmp(s->name, "player") && !a_type_is(BENCH_WHO_PLAYER, s->name)) {   /* anim4: the player's behaviour is not the wanted one here */
            b_anomaly("anim_wrong_player_type", 0); a_done(s, "wrong_player_type"); return;
        }
        A.who = BENCH_WHO_PLAYER; A.clips = a.clips; A.states = a.states; A.root = a.state;
        a_cover("before", s);
        a_ctx(s);
        a_table(s);
        A.phase = A.resume_phase; A.sub = 0; return;
    }
    bench_enemy e[B_MAX_ENEMIES];
    if (A.sub == 0) {
        bench_spawner pick[B_MAX_SPAWNERS]; int ns;
        const int np = pick_spawners(s->name, 1, pick, &ns);
        int n = bench_enemies(e, B_MAX_ENEMIES);
        A.nbefore = 0;
        for (int i = 0; i < n; i++) A.before[A.nbefore++] = e[i].id;
        /* anim4: a monster of the type the zone already has (a boss arena's own boss, also
         * while it waits for its arrival cutscene: Butcher life=1) is taken, none spawned */
        A.reuse = 0;
        for (int i = 0; i < n && !A.reuse && !A.reuse_at; i++) if (e[i].life <= 2 && e[i].id != A.who && a_type_is(e[i].id, s->name)) A.reuse = e[i].id;
        if (A.reuse) {
            snprintf(line, sizeof line, "BENCH ANIM reuse step=%d type=%s who=%08X (the zone's own; no spawn)", B.step, s->name, (unsigned)A.reuse); b_emit(line);
            A.sub = 1; A.at = B.now; return;
        }
        if (!np) {
            snprintf(line, sizeof line, "BENCH ANIM no_spawner type=%s spawners=%d", s->name, ns); b_emit(line);
            b_anomaly("anim_no_spawner", ns); a_done(s, "no_spawner"); return;
        }
        if (!bench_spawn(pick[A.respawns % np].id)) { b_anomaly("anim_spawn_refused", 0); a_done(s, "spawn_refused"); return; }
        A.sub = 1; A.at = B.now; return;
    }
    if (A.sub == 2) {
        if (B.now - A.at < A_SETTLE_US) return;   /* the spawn's own entry first */
        { bench_anim a; bench_anim_read(A.who, &a); A.root = a.state; }   /* anim3: the state the spawn left it in */
        if (!A.respawns) { a_cover("before", s); a_ctx(s); a_table(s); }
        A.phase = A.resume_phase; A.sub = 0; return;
    }
    const int n = bench_enemies(e, B_MAX_ENEMIES);
    int got = -1;
    if (A.reuse) {   /* anim4: the zone's own monster, once it is alive (its cutscene first) */
        for (int i = 0; i < n; i++) if (e[i].id == A.reuse && e[i].alive) got = i;
        if (got < 0 && B.now - A.at > 60000000ull) { b_anomaly("anim_reuse_never_alive", 0); A.reuse = 0; A.reuse_at = B.now; A.sub = 0; }   /* then spawn one */
        if (got < 0) return;
    }
    for (int i = 0; i < n && got < 0; i++) {
        if (!e[i].alive) continue;
        int old = 0;
        for (int j = 0; j < A.nbefore; j++) old |= A.before[j] == e[i].id;
        if (old) continue;
        if (a_type_ok(e[i].id, s->name)) got = i;
        else if (A.nbefore < B_MAX_ENEMIES) A.before[A.nbefore++] = e[i].id;   /* another type: never again */
    }
    const int fallback = got < 0 && B.now - A.at > A_FIND_US;
    if (fallback) for (int i = 0; i < n && got < 0; i++) if (e[i].alive && e[i].id != A.who && a_type_ok(e[i].id, s->name)) got = i;   /* a boss already in its arena */
    if (got < 0) {
        if (B.now - A.at > A_FIND_US) { b_anomaly("anim_no_target_ms", (long)((B.now - A.at) / 1000)); a_done(s, "no_target"); }
        return;
    }
    {
        A.who = e[got].id;
        if (e[got].hidden) bench_enemy_show(A.who);
        bench_player p; bench_player_read(&p);
        if (p.valid) bench_enemy_place(A.who, p.x + p.fx * 3.0f, p.y, p.z + p.fz * 3.0f);
        const int aware = bench_send("aware");
        bench_anim a; bench_anim_read(A.who, &a);
        A.clips = a.clips; A.states = a.states;
        snprintf(line, sizeof line, "BENCH ANIM target step=%d type=%s who=%08X fallback=%d clips=%d states=%d aware=%d respawn=%d",
                 B.step, s->name, (unsigned)A.who, fallback, a.clips, a.states, aware, A.respawns);
        b_emit(line);
        if (!a.valid) { b_anomaly("anim_target_no_graph", 0); a_done(s, "no_graph"); return; }
        A.sub = 2; A.at = B.now;
    }
}
static void a_lost(const bench_step *s){
    A.gone++;
    ap_done(s, "target_lost", AP.pos + 1);
    bench_anim_release();
    if (A.grabbing) { A.grabbing = 0; A.mash = 0; if (B.nograb) bench_player_nograb(1); }
    if (A.player || A.respawns >= A_RESPAWNS) { b_anomaly("anim_target_lost", A.gone); a_done(s, "target_lost"); return; }
    A.respawns++;
    A.resume_phase = A.phase;
    if (A.phase == AP_CLIPS) A.i++; else if (A.phase == AP_STATES) A.k++;   /* the one that killed it is not tried again */
    A.phase = AP_FIND; A.sub = 0;
}
static void a_clips(const bench_step *s){
    if (A.sub == 0) {
        if (A.i >= A.clips) {
            bench_anim_release();
            bench_anim_force_state(A.who, 0);
            A.phase = (s->n & ANIM_STATES) ? AP_STATES : AP_GRAB; A.sub = 0; A.k = 0; A.norder = -1; return;
        }
        char nm[48], extra[48]; int sub; float len;
        bench_anim_clip(A.who, A.i, nm, sizeof nm, &sub, &len);
        if (s->clip_only[0] && !a_word(s->clip_only, nm)) { A.i++; return; }   /* anim2: not this zone's clips (BENCH ANIM table lists the kept ones) */
        if (ap_bad('c', A.i)) { ap_skip(s, A.i, A.clips, A.i, nm, "crashed_before"); A.crashed_skips++; A.i++; return; }
        if (hv_has(s->name, 'c', nm)) { ap_skip(s, A.i, A.clips, A.i, nm, "have"); A.have_skips++; A.i++; return; }   /* anim4: recorded already */
        snprintf(extra, sizeof extra, " layer=%s len=%.2f", sub ? "sub" : "main", (double)len);
        ap_item(s, 'c', A.i, A.clips, A.i, nm, extra);
        const int r = bench_anim_play_clip(A.who, A.i);
        if (r < 0) { A.no_hold = 1; b_anomaly("anim_no_clip_hold", 0); A.i = A.clips; ap_done(s, "no_hold", A.i); return; }
        if (!r) { A.play_refused++; A.i++; ap_done(s, "refused", A.i); return; }
        A.played++;
        if (len < 0.2f) len = 0.2f;
        if (len > s->near) len = s->near;
        A.len = len + 0.15f; A.at = B.now; A.sub = 1;
        return;
    }
    a_status(s, "CLIPS", A.i + 1, A.clips);
    if ((float)(B.now - A.at) >= A.len * 1e6f) { A.i++; A.sub = 0; ap_done(s, "played", A.i); }
}
static void a_states(const bench_step *s){
    if (A.norder < 0) { a_order(s); A.k = A.k < 0 ? 0 : A.k; }
    if (A.sub == 0) {
        if (A.k >= A.norder) {
            A.phase = (s->n & ANIM_GRAB) && !A.player ? AP_GRAB : AP_DONE; A.sub = 0; return;
        }
        a_weapon_check();
        const int i = A.order[A.k];
        char nm[48], why[96];
        bench_anim_state_name(A.who, i, nm, sizeof nm);
        if (ap_bad('s', i)) { ap_skip(s, A.k, A.norder, i, nm, "crashed_before"); A.crashed_skips++; A.k++; return; }
        if (hv_has(s->name, 's', nm)) { ap_skip(s, A.k, A.norder, i, nm, "have"); A.have_skips++; A.k++; return; }   /* anim4: recorded already */
        if (bench_anim_state_check(A.who, i, A.root, s->entered, why, sizeof why) != 0) {   /* anim3: not in this context (anim1/anim2 crashes) */
            if (!why[0]) snprintf(why, sizeof why, "no_graph");
            if (!strncmp(why, "partner", 7)) A.partner++; else if (!strncmp(why, "guard", 5)) A.guarded++;
            else if (!strncmp(why, "weapon", 6)) A.weapon_skips++; else if (!strncmp(why, "code", 4)) A.code_skips++; else A.unknown_skips++;
            ap_skip(s, A.k, A.norder, i, nm, why); A.k++; return;
        }
        ap_item(s, 's', A.k, A.norder, i, nm, NULL);
        if (!bench_anim_force_state(A.who, i)) { A.refused++; A.k++; ap_done(s, "refused", A.k); return; }
        A.forced++; A.i = i; A.at = B.now; A.left_at = 0; A.left_to = -1; A.sub = 1;
        return;
    }
    a_status(s, "STATES", A.k + 1, A.norder);
    bench_anim a; bench_anim_read(A.who, &a);
    if (!A.left_at && a.state != A.i && B.now - A.at >= 300000ull) { A.left_at = B.now; A.natural++; A.left_to = a.state; }
    char res[96], nm[48];
    if (A.left_at && (float)(B.now - A.left_at) >= s->r * 1e6f) {
        A.k++; A.sub = 0;
        if (!bench_anim_state_name(A.who, A.left_to, nm, sizeof nm)) snprintf(nm, sizeof nm, "%d", A.left_to);
        snprintf(res, sizeof res, "left_to=%s@%dms", nm, (int)((A.left_at - A.at) / 1000u)); ap_done(s, res, A.k);
        return;
    }
    if ((float)(B.now - A.at) >= s->sec * 1e6f) {
        if (!A.left_at) A.timeouts++;
        A.k++; A.sub = 0;
        if (!bench_anim_state_name(A.who, a.state, nm, sizeof nm)) snprintf(nm, sizeof nm, "%d", a.state);
        snprintf(res, sizeof res, "%s=%s", A.left_at ? "left_now_in" : "timeout_in", nm); ap_done(s, res, A.k);
    }
}
/* anim6: the grab try. Its result is the Won/Lost state both graphs enter (the game's own
 * 08822BC8 / 08822C1C set StruggleWon / StruggleLost, the transitions take them): Travis
 * Grab_Win* / SJ_Win* or Grab_Lose* / SJ_Lose*, the monster TNFWon* or TNFLost*. A try ends
 * A_GRAB_TAIL_US after both left their grab states once a result was seen (the StraightJacket
 * has two rounds, Butcher two prompts), else at A_GRAB_US; nobody grabbed by A_GRAB_NONE_US
 * ends it too. One BENCH GRAB line per try: the kind the game ran, the buttons it showed and
 * when, what the stand pressed and when, the rounds won / lost, the states in order. */
#define A_GRAB_TAIL_US 1500000ull
#define A_GRAB_NONE_US 6000000ull
static int a_grab_state(const char *nm, int player){
    if (player) return contains_ci(nm, "Grab") || !strncmp(nm, "SJ_", 3);
    return contains_ci(nm, "Grab") || contains_ci(nm, "TNF") || !strncmp(nm, "GT2", 3);
}
static int a_grab_outcome(const char *nm, int player){   /* 1 won, -1 lost, 0 neither */
    if (player) return !strncmp(nm, "Grab_Win", 8) || !strncmp(nm, "SJ_Win", 6) ? 1 : !strncmp(nm, "Grab_Lose", 9) || !strncmp(nm, "SJ_Lose", 7) ? -1 : 0;
    return !strncmp(nm, "TNFWon", 6) ? 1 : !strncmp(nm, "TNFLost", 7) ? -1 : 0;
}
static void a_cat(char *buf, size_t n, const char *add){
    const size_t o = strlen(buf), k = strlen(add);
    if (o + k + 2 >= n) { if (o + 4 < n && (o < 3 || strcmp(buf + o - 3, "..."))) snprintf(buf + o, n - o, "..."); return; }
    snprintf(buf + o, n - o, "%s%s", o ? "," : "", add);
}
static void a_grab_reset(void){
    A.press = A.press_prev = 0;
    A.g_qte = A.g_qte_mixed = A.g_prompt = A.g_nprompt = A.g_presses = A.g_pw = A.g_pl = A.g_mw = A.g_ml = A.g_map_bad = A.g_swap = 0;
    A.g_pst = A.g_mst = -1; A.g_pmin = 1e9f; A.g_pmax = -1e9f; A.g_out_at = 0;
    A.g_shown[0] = A.g_pressed[0] = A.g_states[0] = 0;
}
static const char *a_qte_name(int q){ return q == 1 ? "mash" : q == 2 ? "prompt" : "none"; }
/* one frame of a try: what both graphs entered, what the game asks, what to press */
static void a_grab_drive(void){
    char nm[48], item[80];
    const int ms = (int)((B.now - A.at) / 1000u);
    bench_anim pa, ma; bench_anim_read(BENCH_WHO_PLAYER, &pa); bench_anim_read(A.who, &ma);
    if (pa.valid && pa.state != A.g_pst && bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, nm, sizeof nm)) {
        A.g_pst = pa.state;
        snprintf(item, sizeof item, "P:%s@%d", nm, ms); a_cat(A.g_states, sizeof A.g_states, item);
        const int o = a_grab_outcome(nm, 1); if (o > 0) A.g_pw++; else if (o < 0) A.g_pl++;
        if (a_grab_state(nm, 1)) A.grab_seen[A.grab_k] = 1;
    }
    if (ma.valid && ma.state != A.g_mst && bench_anim_state_name(A.who, ma.state, nm, sizeof nm)) {
        A.g_mst = ma.state;
        snprintf(item, sizeof item, "M:%s@%d", nm, ms); a_cat(A.g_states, sizeof A.g_states, item);
        const int o = a_grab_outcome(nm, 0); if (o > 0) A.g_mw++; else if (o < 0) A.g_ml++;
    }
    bench_tnf t;
    A.press = 0;
    if (!bench_tnf_read(&t)) return;
    if (t.mode > 0) { if (!A.g_qte) A.g_qte = t.mode; else if (A.g_qte != t.mode) A.g_qte_mixed = 1; }
    if (t.mode > 0 && !t.map_ok) A.g_map_bad = 1;
    A.g_swap = t.swap;
    if (t.mode == 1) { if (t.progress < A.g_pmin) A.g_pmin = t.progress; if (t.progress > A.g_pmax) A.g_pmax = t.progress; }
    const int asking = t.mode == 2 && (t.waiting || t.grace > 0);
    if (asking && !A.g_prompt) {   /* a new prompt: the button the game shows */
        A.g_prompt = 1; A.g_nprompt++;
        snprintf(item, sizeof item, "%s@%d/%.2fs", bench_tnf_button_name(t.button), ms, (double)t.limit); a_cat(A.g_shown, sizeof A.g_shown, item);
    } else if (!asking) A.g_prompt = 0;
    if (A.grab_k != 1 || !t.input_on) return;   /* the no-input try presses nothing */
    if (t.mode == 1) A.press = t.mash_latch ? 0u : t.mash_pad;   /* down until the tick saw it down, up until it saw it up */
    else if (asking) A.press = t.pad;
    if (A.press && !A.press_prev) {
        A.g_presses++;
        if (t.mode == 2) { snprintf(item, sizeof item, "%s@%d", bench_tnf_button_name(t.button), ms); a_cat(A.g_pressed, sizeof A.g_pressed, item); }
    }
    A.press_prev = A.press;
}
static void a_grab_result(const bench_step *s){
    const int wins = A.g_pw > A.g_mw ? A.g_pw : A.g_mw, losses = A.g_pl > A.g_ml ? A.g_pl : A.g_ml;
    const char *res = !A.grab_seen[A.grab_k] ? "not_grabbed" : wins && !losses ? "won" : losses && !wins ? "lost" : wins ? "mixed" : "none";
    snprintf(A.g_res[A.grab_k], sizeof A.g_res[A.grab_k], "%s", res);
    char pressed[220];
    if (A.g_qte == 1 && A.grab_k == 1) snprintf(pressed, sizeof pressed, "%s*%d", bench_tnf_button_name(A.g_swap ? 1 : 0), A.g_presses);
    else snprintf(pressed, sizeof pressed, "%s", A.g_pressed[0] ? A.g_pressed : "-");
    static char line[1400];
    snprintf(line, sizeof line, "BENCH GRAB qte=%s button=%s result=%s step=%d type=%s try=%s declared=%s pressed=%s presses=%d prompts=%d "
             "wins=%d losses=%d progress=%.1f..%.1f map_ok=%d swap=%d ms=%d inv=%d states=%s",
             a_qte_name(A.g_qte), A.g_qte == 1 ? "Cross(mash)" : A.g_shown[0] ? A.g_shown : "-", res, B.step, s->name, A.grab_k ? "input" : "no_input",
             a_qte_name(s->k), pressed, A.g_presses, A.g_nprompt, wins, losses, A.g_qte == 1 ? (double)A.g_pmin : 0.0, A.g_qte == 1 ? (double)A.g_pmax : 0.0,
             !A.g_map_bad, A.g_swap, (int)((B.now - A.at) / 1000u), bench_cheat_get(BENCH_CHEAT_INVINCIBLE), A.g_states[0] ? A.g_states : "-");
    b_emit(line);
    if (A.g_states[0]) hv_note_seq(A.g_states, s->name);   /* anim8 */
    if (A.g_qte_mixed || (s->k && A.g_qte && s->k != A.g_qte)) b_anomaly("grab_qte_kind", A.g_qte);
    if (A.g_map_bad) b_anomaly("grab_qte_map", 0);
    if (s->grab_try == 2 && bench_cheat_get(BENCH_CHEAT_INVINCIBLE) == 1) b_anomaly("lethal_grab_invincible", 0);   /* anim7: such a record is not a reference */
    ap_done(s, res, A.grab_k + 1);
    if (A.grab_k == 1) {   /* the way's verdict: the input try won (every round) */
        char why[420];
        snprintf(why, sizeof why, "%s;qte=%s;shown=%s;pressed=%s", res, a_qte_name(A.g_qte), A.g_qte == 1 ? "Cross(mash)" : A.g_shown[0] ? A.g_shown : "-", pressed);
        A.g_verdict = 1;
        step_verdict(s, !strcmp(res, "won"), why);
    }
}
/* anim7: the lethal try (grab=lost) ends with the game's own death after the loss (Travis's graph:
 * Grab_Lose1 -> GrabFinished3 -> Dead (Ariel), Grab_Lose5 -> GrabFinished6 -> Dead (Butcher's second
 * round), Grab_Lose6 -> BeenKilledLarge -> Dead (SadDaddyTongue): no condition on health; the
 * GiveDamageNoFlinch of those states is 500 / 750.3 / 500). force = a loss was seen and the game
 * left gameplay (the game-over page) before the stand saw the state. 1 = the death is noted. */
static int a_lethal_check(const bench_step *s, int force){
    if (!A.active || s->kind != ST_ANIM || s->grab_try != 2 || A.phase != AP_GRAB || A.sub != 1) return 0;
    char pn[48]; pn[0] = 0; bench_anim pa; bench_anim_read(BENCH_WHO_PLAYER, &pa);
    const int dead = pa.valid && bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, pn, sizeof pn) && (contains_ci(pn, "Killed") || streq_ci(pn, "Dead"));
    if (!dead && !(force && (A.g_pl > 0 || A.g_ml > 0))) return 0;
    if (dead) { char item[64]; snprintf(item, sizeof item, "P:%s@%d", pn, (int)((B.now - A.at) / 1000u)); if (!strstr(A.g_states, item)) a_cat(A.g_states, sizeof A.g_states, item); }
    a_grab_result(s);
    char line[240];
    snprintf(line, sizeof line, "BENCH DEATH step=%d type=%s state=%s ms=%d inv=%d (the game's death; the game closes %d s after it, BENCH SCENARIO goes on)",
             B.step, s->name, dead ? pn : "game_over_page", (int)((B.now - A.at) / 1000u), bench_cheat_get(BENCH_CHEAT_INVINCIBLE), (int)(B_DEATH_TAIL_US / 1000000u));
    b_emit(line);
    step_verdict(s, 1, dead ? "dead" : "game_over_page");
    hv_drain();
    B.death_at = B.now; A.mash = 0; A.press = 0; A.sub = 9;
    return 1;
}
static void a_grab(const bench_step *s){
    if (A.sub == 0 && A.grab_k == 0 && !A.grab_state) {   /* the type's GrabStart state, else no grab test */
        A.grab_state = -1;
        for (int i = 0; i < A.states; i++) { char nm[48]; if (bench_anim_state_name(A.who, i, nm, sizeof nm) && !strcmp(nm, "GrabStart")) { A.grab_state = i + 1; break; } }
        if (s->grab_try == 1) A.grab_k = 1;   /* anim7: grab=won, the input try alone */
    }
    if (A.sub == 9) return;   /* anim7: the lethal loss's death plays; sho_bench_frame closes the game */
    if (A.grab_state < 0 || A.grab_k >= (s->grab_try == 2 ? 1 : 2)) {
        if (s->grab_try == 2 && A.grab_state < 0) step_verdict(s, 0, "no_grab_state");
        A.phase = AP_DONE; return;
    }
    bench_player p; bench_player_read(&p);
    switch (A.sub) {
    case 0:
        if (!p.valid) { A.phase = AP_DONE; return; }
        if (ap_bad('g', A.grab_k)) { ap_skip(s, A.grab_k, 2, A.grab_state - 1, A.grab_k ? "input" : "no_input", "crashed_before"); A.crashed_skips++; A.grab_k++; return; }
        ap_item(s, 'g', A.grab_k, 2, A.grab_k, "GrabStart", A.grab_k ? " try=input" : " try=no_input");
        A.grabbing = 1; bench_player_nograb(0);
        a_grab_reset(); A.grab_seen[A.grab_k] = 0;
        bench_enemy_place(A.who, p.x + p.fx * 1.0f, p.y, p.z + p.fz * 1.0f);
        bench_enemy_face(A.who, -p.fx, -p.fz);
        bench_anim_force_state(A.who, A.grab_state - 1);
        A.mash = A.grab_k == 1; A.at = B.now; A.sub = 1;
        return;
    case 1: {
        a_grab_drive();
        a_status(s, A.grab_k ? (A.g_qte == 1 ? "GRAB MASH" : A.g_qte == 2 ? "GRAB PROMPT" : "GRAB INPUT") : s->grab_try == 2 ? "GRAB LETHAL" : "GRAB NO INPUT", A.grab_k + 1, 2);
        const int result = A.g_pw || A.g_pl || A.g_mw || A.g_ml;
        if (a_lethal_check(s, 0)) return;   /* anim7 */
        char pn[48], mn[48]; bench_anim pa, ma; bench_anim_read(BENCH_WHO_PLAYER, &pa); bench_anim_read(A.who, &ma);
        const int held = (pa.valid && bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, pn, sizeof pn) && a_grab_state(pn, 1)) ||
                         (ma.valid && bench_anim_state_name(A.who, ma.state, mn, sizeof mn) && a_grab_state(mn, 0));
        if (result && !held) { if (!A.g_out_at) A.g_out_at = B.now; } else A.g_out_at = 0;
        if ((A.g_out_at && B.now - A.g_out_at >= A_GRAB_TAIL_US) || B.now - A.at >= A_GRAB_US ||
            (!A.grab_seen[A.grab_k] && B.now - A.at >= A_GRAB_NONE_US)) { A.mash = 0; A.press = 0; A.sub = 2; }
        return; }
    default:
        if (A.sub == 2) {
            a_grab_result(s);
            if (s->grab_try == 2) { char why[160]; snprintf(why, sizeof why, "no_death:%s", A.g_res[A.grab_k]); step_verdict(s, 0, why); }   /* anim7: the loss did not kill */
            bench_anim_force_state(BENCH_WHO_PLAYER, 0);   /* the player's state entry ends a grab first (0882FDE0) */
            bench_anim_force_state(A.who, 0);
            A.grabbing = 0; if (B.nograb) bench_player_nograb(1);
            A.sub = 3; A.at = B.now; return;
        }
        if (B.now - A.at >= A_SETTLE_US) { A.grab_k++; A.sub = 0; }
        return;
    }
}
static void st_anim(const bench_step *s){
    if (B.sub == 0) { a_begin(s); B.sub = 1; }
    if (!A.active) return;
    if (A.phase != AP_FIND && A.phase != AP_DONE && !a_alive()) { a_lost(s); return; }
    switch (A.phase) {
    case AP_FIND: a_find(s); return;
    case AP_CLIPS: a_clips(s); return;
    case AP_STATES: a_states(s); return;
    case AP_GRAB: a_grab(s); return;
    default: a_done(s, "done"); return;
    }
}
static int rec_all_on(const char *why, int mode){
    if (MR.on == mode) { MR.scen = 1; return 1; }
    if (MR.on) mr_off(why);
    const int r = mr_start(why, mode);
    if (r == 1) MR.scen = 1;
    return r;
}
static void st_rec(const bench_step *s){
    char line[160];
    if (!s->on) {
        mr_off("scenario"); MR.scen = 0;
        snprintf(line, sizeof line, "BENCH RECSTEP step=%d off", B.step); b_emit(line);
        next_step(); return;
    }
    const int r = rec_all_on("scenario", s->on);
    snprintf(line, sizeof line, "BENCH RECSTEP step=%d %s r=%d", B.step, mr_mode(), r); b_emit(line);
    if (r != 1) {   /* a data run without its recorder is wasted: stop here */
        b_anomaly(r < 0 ? "rec_unavailable" : "rec_no_memory", r);
        finish();
        bench_status(r < 0 ? "BENCH STOPPED: NO RECORDER IN THIS BUILD" : "BENCH STOPPED: REC NO MEMORY");
        return;
    }
    next_step();
}

/* ---- anim4: what is already recorded, real game mechanics ----------------------------------
 * Coverage file (the "have" set): bench/anim-have.txt (made on the PC from every earlier
 * recording, bench/anim_cover.py) and run/anim-have.txt (this console's own, appended
 * after every frame that saw a new name, so it survives crashes, restarts and new
 * scenarios). One line per name: "<Type> c|s <name>" (c clip, s graph state). The anim
 * step skips a clip or state already in the set (BENCH ANIM skip why=have), so a second
 * run takes only what is missing. The recorder's labels are cut to 31 characters
 * ("CEnemyBehaviour.StraightJacketA"): a cut type name matches the full one by prefix.
 *
 * duel <Type> <act>: Travis and one monster of the type, through the game's own code:
 *  hit     Travis's attack (Cross, no lock-on) on the monster placed 1.3 in front of him
 *          and turned by side= (front: facing him, back: its back to him, left/right:
 *          its side); the hit code (08822380) picks BeenHitGround / Left / Right / Back.
 *  struck  the monster's own attack state (state= or its first "Attack" state the anim3
 *          check allows) 1.1 in front of Travis (side=back: behind him); no-grab is off
 *          for the step so the hit lands (invincibility stays: no damage); Travis's
 *          BeenHit* comes from the game's damage code.
 *  finish  the monster's down state (state= or FallenToGround / OnGround) in front of
 *          Travis: the player's own search (08831494: a downed monster in range and in
 *          front) sets the target and EnableFinishingMove, then Cross: the graph goes
 *          Idle_AllReleased -> FinishMoveJunction -> <held weapon class>_Finish.
 *  break   the held melee weapon's uses set to 1 (item +0x58), then hits as `hit`:
 *          08895278 takes the last use and sends MsgWeaponBroken, the player's handler
 *          enters WeaponBreak; the weapon is given and equipped again after.
 *  die     as struck with invincibility off (the scenario's `cheat invincible off`
 *          before): the game's death (BeenKilledSmall, Dead); the step ends 8 s after
 *          the death even when the game shows its game-over page. Last in a scenario.
 * Every act logs BENCH DUEL start / done (result, tries, the player's and the monster's
 * states in order). */
#define HV_MAX 4096
static struct { char type[24]; char kind; char name[32]; } HV[HV_MAX];
static int nhv, hv_new, hv_dropped;
static void hv_type(const char *label, char *out, size_t n){
    const char *t = strchr(label, '.');
    t = t ? t + 1 : label;
    if (!strcmp(t, "Player")) t = "Travis";
    snprintf(out, n, "%s", t);
}
/* a stored type (maybe cut by the recorder's 31-character label) is the wanted one.
 * anim9: only a type of exactly the cut length is a prefix: "CEnemyBehaviour." + 15 and
 * "CPlayerBehaviour." + 14 characters. anim8 run1 step 19 had want=- for StraightJacketAlt: the
 * whole name "StraightJacket" (14, StraightJacket's own BeenHitGroundBack) passed as its prefix. */
static int hv_match(const char *stored, const char *want){
    if (streq_ci(stored, want)) return 1;
    const size_t n = strlen(stored);
    const int cut = n == 15 || (n == 14 && !strncmp(want, "Travis", 6));
    return cut && strlen(want) > n && !strncmp(stored, want, n);
}
int sho_bench_have_match(const char *stored, const char *want){ return hv_match(stored, want); }   /* host tests */
static int hv_has(const char *type, char kind, const char *name){
    for (int i = 0; i < nhv; i++)
        if (HV[i].kind == kind && !strncmp(HV[i].name, name, 31) && hv_match(HV[i].type, type)) return 1;
    return 0;
}
static int hv_add(const char *type, char kind, const char *name){
    if (!name[0] || hv_has(type, kind, name)) return 0;
    if (nhv >= HV_MAX) { hv_dropped++; return 0; }
    snprintf(HV[nhv].type, sizeof HV[nhv].type, "%s", type);
    HV[nhv].kind = kind;
    snprintf(HV[nhv].name, sizeof HV[nhv].name, "%.31s", name);
    nhv++;
    return 1;
}
static int hv_load(const char *dir){
    char path[256], ln[160];
    b_path(path, sizeof path, dir, "anim-have.txt");
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int n = 0;
    while (fgets(ln, sizeof ln, f)) {
        char type[40], kind[4], name[64];
        if (ln[0] == '#' || sscanf(ln, "%39s %3s %63s", type, kind, name) != 3 || (kind[0] != 'c' && kind[0] != 's') || kind[1]) continue;
        n += hv_add(type, kind[0], name);
    }
    fclose(f);
    return n;
}
static void hv_start(void){
    nhv = hv_new = hv_dropped = 0;
    const int a = hv_load(bench_in_dir()), b = hv_load(bench_out_dir());
    char line[160];
    snprintf(line, sizeof line, "BENCH HAVE loaded pc=%d console=%d total=%d", a, b, nhv);
    b_emit(line);
}
/* every frame while the recorder runs: the names it saw for the first time.
 * anim5: anim4b run1 left run/anim-have.txt byte for byte as anim4 run1 had it while
 * COVER said +8 clips +9 states: COVER counts the recorder's seen bits since boot, and
 * every one of those 17 StraightJacket names was in bench/anim-have.txt already (have.json:
 * 23/23 clips, 28/30 states), so nothing was new and nothing was written - but the log could
 * not show it, and a failed fopen dropped names silently (they went into the set first).
 * Now: a new name goes to a pending buffer, is logged (BENCH HAVE add), and joins the set only
 * once the append closed cleanly; a failed write keeps it pending for the next frame
 * (BENCH HAVE write_failed, once per failure run); COVER says have_new= (names this step
 * added to the file) next to its +N (names the recorder saw first since boot). */
static char hv_pend[8192];
static size_t hv_pendn;
static int hv_fail, hv_pend_drop;
static int hv_pending(const char *ln){
    for (const char *q = hv_pend; q && *q; ) {
        const char *e = strchr(q, '\n');
        const size_t n = e ? (size_t)(e - q) : strlen(q);
        if (n == strlen(ln) && !strncmp(q, ln, n)) return 1;
        q = e ? e + 1 : NULL;
    }
    return 0;
}
/* a name to the pending buffer (logged BENCH HAVE add), unless the set or the buffer has it */
static void hv_pend_name(const char *type, char kind, const char *name){
    char ln[120], line[200];
    snprintf(ln, sizeof ln, "%s %c %.31s", type, kind, name);
    if (!name[0] || hv_has(type, kind, name) || hv_pending(ln)) return;
    if (hv_pendn + strlen(ln) + 2 < sizeof hv_pend) {
        hv_pendn += (size_t)snprintf(hv_pend + hv_pendn, sizeof hv_pend - hv_pendn, "%s\n", ln);
        snprintf(line, sizeof line, "BENCH HAVE add step=%d %s", B.step, ln);
        b_emit(line);
    } else if (!hv_pend_drop++) b_anomaly("have_pending_full", (long)hv_pendn);
}
/* anim8: the states a duel or grab try saw (its "P:<name>[@ms],M:<name>[@ms]" list, read from the
 * characters' own graphs every frame). anim7b run1 step 41: StraightJacketBoss went TNFWon1 and
 * TNFWon3 (BENCH GRAB ... M:TNFWon1@3355,M:TNFWon3@6488) but no HAVE line came for them: the
 * recorder notes a name once per graph table, and the type shares StraightJacket's. */
static void hv_note_seq(const char *seq, const char *mtype){
    if (!MR.on) return;   /* recorded = the recorder ran while the stand saw it */
    for (const char *q = seq; q && *q; ) {
        const char *e = strchr(q, ',');
        const size_t n = e ? (size_t)(e - q) : strlen(q);
        if (n > 2 && n < 64 && q[1] == ':' && (q[0] == 'P' || q[0] == 'M')) {
            char nm[64]; memcpy(nm, q + 2, n - 2); nm[n - 2] = 0;
            char *at = strchr(nm, '@'); if (at) *at = 0;
            if (nm[0] && !isdigit((unsigned char)nm[0])) hv_pend_name(q[0] == 'P' ? "Travis" : mtype, 's', nm);
        }
        q = e ? e + 1 : NULL;
    }
}
static void hv_drain(void){
    static char buf[4096];
    char line[480];
    if (MR.on && bench_anim_have_take(buf, (int)sizeof buf) > 0) {
        for (char *p = buf; *p; ) {
            char *e = strchr(p, '\n');
            if (e) *e = 0;
            char label[40], kind[4], name[64], type[40];
            if (sscanf(p, "%39s %3s %63s", label, kind, name) == 3 && (kind[0] == 'c' || kind[0] == 's') && !kind[1]) {
                hv_type(label, type, sizeof type);
                hv_pend_name(type, kind[0], name);
            }
            if (!e) break;
            p = e + 1;
        }
    }
    if (!hv_pendn) return;
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "anim-have.txt");
    FILE *f = fopen(path, "a");
    size_t w = 0; int bad = 1;
    if (f) { w = fwrite(hv_pend, 1, hv_pendn, f); bad = fclose(f) != 0 || w != hv_pendn; }
    if (bad) {
        if (!hv_fail++) {
            snprintf(line, sizeof line, "BENCH HAVE write_failed path=%s pending=%u written=%u", path, (unsigned)hv_pendn, (unsigned)w);
            b_emit(line); b_anomaly("have_write_failed", (long)hv_pendn);
        }
        if (w) hv_pendn = 0;   /* a partial append: the lines may be in the file; the set takes them below */
        else return;
    }
    int n = 0;
    for (char *p = hv_pend; *p; ) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        char type[40], kind[4], name[64];
        if (sscanf(p, "%39s %3s %63s", type, kind, name) == 3) n += hv_add(type, kind[0], name);
        if (!e) break;
        p = e + 1;
    }
    hv_new += n;
    if (hv_fail && !bad) { snprintf(line, sizeof line, "BENCH HAVE write_ok after_failures=%d added=%d", hv_fail, n); b_emit(line); hv_fail = 0; }
    hv_pendn = 0; hv_pend[0] = 0;
}
/* The recorder's label of enemy `id` is exactly the type (no unlabelled pass). */
static int a_type_is(uint32_t id, const char *name){
    static char line[1800];
    unsigned a, b, c, d;
    /* f1d2: the spawn type first (no recorder memory needed: f1d1's equip in BackstageCorridor
     * never fixed the class because bench_anim_cover has no tables without a recording) */
    { char l[48];
      if (!bench_char_label(id, l, (int)sizeof l) && strchr(l, '.')) { char type[40]; hv_type(l, type, sizeof type); return hv_match(type, name); } }
    if (bench_anim_cover(id, &a, &b, &c, &d, line, (int)sizeof line) < 0 || strncmp(line, "type=", 5)) return 0;
    char label[48], type[40]; size_t n = 0;
    for (const char *q = line + 5; *q && *q != ' ' && n + 1 < sizeof label; q++) label[n++] = *q;
    label[n] = 0;
    if (!strchr(label, '.')) return 0;
    hv_type(label, type, sizeof type);
    return hv_match(type, name);
}

enum { DU_HIT, DU_STRUCK, DU_FINISH, DU_BREAK, DU_DIE, DU_KILL };
static const char *const du_name[] = { "hit", "struck", "finish", "break", "die", "kill" };
static const char *const du_side[] = { "front", "left", "right", "back" };
/* ---- anim5: the duel acts, each through the game's own path (proofs in the step header) ------
 * hit     088253E0 (damage reaction, gate: life 2, C+0xEB5 clear, not blocking) asks the char
 *         vtable +0x194 (08829A60, every enemy class) for the state: BeenHitWhilstGround while
 *         E+0x2AA1, else the table 089EE4EC {BeenHitGround, Back, Left, Right} indexed by the
 *         hit direction C+0xD60 in the monster's frame (08822018, 08822074 with hit flag 0x200);
 *         the direction is the attack's own swing. full1 (manual play, Travis in front): combos
 *         gave Left 23, Right 29, Back 7, Ground 5 - every side from the front, so the act swings
 *         combos (three Cross taps, R held) from the front and counts what the game picks.
 *         A try = one combo; the act ends when every wanted name is had, or after two tries in
 *         a row with nothing new (anim5 rule), or after tries=.
 * struck  the monster's own attack (its AI, no forced state) with the player's no-grab flag
 * die     C+0xEB5 off (088253E0 skips the whole reaction while it is set); die: invincibility
 *         off, 0882ED6C picks BeenKilledSmall. A try = a 6 s window; two windows in a row
 *         without a hit end the act.
 * finish  08831494 needs KnockDown (E+0x2AA0) and GroundFlinchOn (E+0x2AA2): only damage sets
 *         KnockDown (08829D58), so Travis knocks the monster down with real hits (fists: the
 *         held item is put away first and taken again once the monster is down), then stands
 *         still (no R) with the monster within E+0x2C04 in front of him until the game sets
 *         his target C+0x1478 and EnableFinishingMove, then Cross. A try = one knockdown.
 * anim8   finish with a gun: FinishMoveJunction -> Handgun_Finish1 / Shotgun_Finish4 only with
 *         HasBullets == 1 (held +0x50 == 3 and loaded rounds +0x64 > 0, 088379D4), else
 *         Fist_Finish1 (anim7b run1: bullets=0, the ammo items were given, the gun never loaded).
 *         Before the knockdown the stand loads it by the game's own reload (FK_LOAD): R held
 *         (Combat_Idle_AllReleased), a D-pad down tap = HasReloaded (player field 0x16 MSG_PAD_EQUIP,
 *         controller +0x108 = pad 0x40) -> Dummy -> (HasAmmo) Reload, whose PlayerReload event runs
 *         088958B0 (+0x64 += min(+0x60 - +0x64, ammo +0x58)); BENCH DUEL load says the rounds.
 *         The unequip keeps them (08895088). The Cross for the move only from Idle_AllReleased (the
 *         one state FinishMoveJunction is entered from; anim7b pressed it in FistComboB_AllReleased).
 *         hit hold=<button>: held 0.3..2.8 s after a single Cross (bulk item: BulkAttack stays out of
 *         BulkAttack_AR while any of HasBlocked/HasAttacked/HasReloaded is 1, so the hit ends in
 *         BulkAttack_Hit1, the item given and equipped again before every try).
 *         hit side=left|right|back: the monster is placed and turned before every Cross (it turns
 *         to Travis between swings); 088253E0 takes BeenHitGroundBack (table 089EE4EC index 1)
 *         whenever the hit point lies behind it (direction . its forward < -0.7) before the swing.
 *         fresh=1: a monster from the zone's spawner, never one the zone has (Ariel: StateMode). */
#define DU_MAX_WANT 16
enum { FK_KNOCK, FK_EQUIP, FK_AIM, FK_CROSS, FK_LOAD };
static struct {
    int active, sub, tries, ok, nograb_off, state, pl_last, mo_last, nbefore;
    uint32_t who, before[B_MAX_ENEMIES];
    uint64_t at, act_at, ok_at, dead_at, place_at, ui_at, try_at;
    char weapon[48], seq[420];
    size_t seqn;
    /* anim5 */
    int any, got_try, idle_tries, taps, fk, knocks, crossed, equip_fail;
    int die_hit_last, nwant, ngot; char want[DU_MAX_WANT][32]; uint8_t got[DU_MAX_WANT];
    char with[48];   /* finish: the item to finish with (put away for the knockdown) */
    /* anim8 */
    int load_taps, regives; uint64_t load_at, hold_from, hold_until;
    /* anim9 */
    uint32_t hold_poll;              /* hit hold=: held from this pad poll (2 polls into the Cross) */
    float px, py, pz, ox, oz;        /* hit side=: where du_place put the monster and its facing */
    uint64_t pin_until; int pins;    /* hit side=: pinned there every frame until its BeenHit* (or 1.5 s) */
    int kk, igc0, igc_sent;          /* kill: phase, the cutscene count at the kill, the fallback message sent */
    uint64_t kill_at;
    uint64_t kn_at; int kn_taps;     /* anim10: hit down=1: the knock phase's start (0 = none running) and its taps */
} D;
enum { KK_HIT, KK_WAIT, KK_IGC };
static int duel_holds_nograb(void){ return D.active && D.nograb_off; }
/* R held (lock-on stance, the attacks start from Combat_Idle): hit/break swings, the
 * finish's knockdown; never while the finish waits for its target (Idle_AllReleased) */
static int duel_hold_r(const bench_step *s){
    if (!D.active || D.sub != 3) return 0;
    return s->k == DU_HIT || s->k == DU_BREAK || (s->k == DU_FINISH && (D.fk == FK_KNOCK || D.fk == FK_LOAD)) || (s->k == DU_KILL && D.kk == KK_HIT);
}
/* anim8: hit hold=<button>: held after the try's Cross until 2.8 s.
 * anim9: from the Cross's third pad poll on, while Cross is still down (anim8 began 0.3 s after
 * it: anim8 run1 step 13 went DecideWhichBulkMove -> BulkAttack_AR in one update). The graph:
 * DecideWhichBulkMove -> BulkAttack when HasAttacked == 0 (Cross let go), and BulkAttack ->
 * BulkAttack_AR in that same update when HasBlocked, HasAttacked and HasReloaded are all 0; the
 * player's tick (pseudocode 36250-36366) sets HasReloaded every tick from the pad message of
 * controller field +0x108 (088990FC: 1.0 while pad bit 0x40, D-pad down, is held): a level, so
 * down held when Cross is let go keeps BulkAttack, which ends in BulkAttack_Hit1 (AnimFinished,
 * HeldWeaponClass != 8 once the TV broke on the hit). DecideWhichBulkMove has no transition on
 * HasReloaded (its only ones: HasAttacked == 0, AnimTime >= 0.2). */
static uint32_t duel_hold_extra(const bench_step *s){
    if (!D.active || D.sub != 3 || !s->hold || !D.hold_until) return 0;
    return bench_input_polls() >= D.hold_poll && B.now < D.hold_until ? s->hold : 0u;
}
static void du_seq(char who, uint32_t id, int st, int *last){
    if (st == *last) return;
    *last = st;
    char nm[48];
    if (!bench_anim_state_name(id, st, nm, sizeof nm)) snprintf(nm, sizeof nm, "%d", st);
    if (D.seqn + strlen(nm) + 4 < sizeof D.seq) D.seqn += (size_t)snprintf(D.seq + D.seqn, sizeof D.seq - D.seqn, "%s%c:%s", D.seqn ? "," : "", who, nm);
}
static void method_verdict(int m, int works, const char *result);
static void step_verdict(const bench_step *s, int works, const char *result);
static int duel_method(int k);
static int step_method(const bench_step *s);
static void du_end(const bench_step *s, const char *result){
    static char line[1600];
    if (D.nograb_off) { D.nograb_off = 0; if (B.nograb) bench_player_nograb(1); }
    if (s->k == DU_BREAK && D.weapon[0]) { bench_give(D.weapon, 1); bench_equip(D.weapon); }
    if (s->k == DU_FINISH && D.with[0]) { char held[48]; bench_equipped(held, sizeof held); if (strcmp(held, D.with)) bench_equip(D.with); }
    char got[300]; size_t o = 0; got[0] = 0;
    for (int i = 0; i < D.nwant && o + 40 < sizeof got; i++) if (D.got[i]) o += (size_t)snprintf(got + o, sizeof got - o, "%s%s", o ? "," : "", D.want[i]);
    snprintf(line, sizeof line, "BENCH DUEL done step=%d type=%s act=%s side=%s who=%08X result=%s tries=%d ms=%d works=%d new=%d/%d got=%s knocks=%d states=%s",
             B.step, s->name, du_name[s->k], du_side[s->on], (unsigned)D.who, result, D.tries, (int)((B.now - D.at) / 1000u), D.any, D.ngot, D.nwant,
             got[0] ? got : "-", D.knocks, D.seqn ? D.seq : "-");
    b_emit(line);
    if (D.seqn) hv_note_seq(D.seq, s->name);   /* anim8: the states the act saw, from the graphs themselves */
    hv_drain();   /* anim5: what the act recorded is in run/anim-have.txt before the next item */
    /* the method's verdict: did the game's path answer at all (zone_changed, no target: no verdict) */
    if (!strcmp(result, "ok") || !strcmp(result, "ok_dead") || !strcmp(result, "no_new")) method_verdict(step_method(s), 1, result);   /* anim10: hit down=1 is its own way */
    else if (!strncmp(result, "no_result", 9) || !strcmp(result, "no_knockdown")) method_verdict(step_method(s), 0, result);
    D.active = 0;
    if (!strcmp(result, "ok_dead")) { death_exit(); return; }   /* anim7: the Game Over page is up already (8 s): close the game, the next start goes on */
    next_step();
}
/* the names the act is for: the monster's (hit) or Travis's (the rest) states not had yet */
static void du_wants(const bench_step *s){
    const int player = s->k == DU_HIT ? s->hold != 0 : s->k != DU_KILL;   /* anim9: hit hold= is for Travis's BulkAttack_Hit*, kill for the monster's IGC_* */
    const uint32_t id = player ? BENCH_WHO_PLAYER : D.who;
    const char *type = player ? "Travis" : s->name;
    bench_anim a; bench_anim_read(id, &a);
    D.nwant = 0;
    for (int i = 0; i < a.states && D.nwant < DU_MAX_WANT; i++) {
        char nm[48];
        if (!bench_anim_state_name(id, i, nm, sizeof nm)) continue;
        const int fits = s->k == DU_HIT && s->hold ? !strncmp(nm, "BulkAttack_Hit", 14)
                       : s->k == DU_KILL ? !strncmp(nm, "IGC_", 4)
                       : s->k == DU_HIT ? !strncmp(nm, "BeenHit", 7) && !contains_ci(nm, "Fire")
                       : s->k == DU_STRUCK ? !strncmp(nm, "BeenHit", 7) && !contains_ci(nm, "Fire") && !contains_ci(nm, "Large")
                       : s->k == DU_FINISH ? contains_ci(nm, "_Finish")
                       : s->k == DU_BREAK ? streq_ci(nm, "WeaponBreak")
                       : contains_ci(nm, "Killed") || streq_ci(nm, "Dead");
        if (!fits || hv_has(type, 's', nm)) continue;
        snprintf(D.want[D.nwant], sizeof D.want[0], "%.31s", nm); D.got[D.nwant] = 0; D.nwant++;
    }
}
static void du_note(const char *nm){
    for (int i = 0; i < D.nwant; i++) if (!D.got[i] && streq_ci(D.want[i], nm)) { D.got[i] = 1; D.ngot++; D.got_try = 1; }
}
static void du_place(const bench_player *p, float dist){
    const float fx = p->fx, fz = p->fz;
    const int k = scen.s[B.step].k, side = scen.s[B.step].on;
    bench_enemy_place(D.who, p->x + fx * dist, p->y, p->z + fz * dist);
    float ox = -fx, oz = -fz;   /* facing Travis */
    if (k == DU_HIT || k == DU_BREAK)
        switch (side) { case 1: ox = fz; oz = -fx; break; case 2: ox = -fz; oz = fx; break; case 3: ox = fx; oz = fz; break; default: break; }
    bench_enemy_face(D.who, ox, oz);
    D.place_at = B.now;
    D.px = p->x + fx * dist; D.py = p->y; D.pz = p->z + fz * dist; D.ox = ox; D.oz = oz;
}
/* anim9: hit side=: the monster held where du_place put it, facing away, every frame from the
 * Cross until its hit reaction (or 1.5 s). anim8 run1 steps 19/21 placed it with its back to
 * Travis before each Cross, but it turned to him (TurnLeftBig1 / TurnRightBig) before the hit
 * landed. 088253E0 takes Back (089EE4EC index 1) from the frame at the hit only: (hit point -
 * 0883E200 position) . 0883E290 forward < -0.7; the pin writes that frame alone (the same placement
 * as du_place, sho_char_place_frame: position and axes), so the turn's clip cannot carry it round
 * while the reaction itself is untouched: 088253E0's gates are life (C+0xEA4 == 2), C+0xEB5, the
 * state's flag 0x400 (vtable +0x1F4; no StraightJacketAlt / PsychoNurse state has it) and C+0xC0B
 * (property 0x0D, 0 for both), then vtable +0xB4 enters the state 08829A60 names. */
static void du_pin(void){
    bench_enemy_place(D.who, D.px, D.py, D.pz);
    bench_enemy_face(D.who, D.ox, D.oz);
    D.pins++;
}
static int du_alive(void){
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    for (int i = 0; i < n; i++) if (e[i].id == D.who) return e[i].alive;
    return 0;
}
static float du_dist2(const bench_player *p){   /* squared ground distance to the duel's monster */
    bench_enemy e[B_MAX_ENEMIES]; const int n = bench_enemies(e, B_MAX_ENEMIES);
    for (int i = 0; i < n; i++) if (e[i].id == D.who) { const float dx = e[i].x - p->x, dz = e[i].z - p->z; return dx * dx + dz * dz; }
    return 1e30f;
}
/* one try is over: two in a row with nothing new end the act (anim5) */
static int du_try_end(const bench_step *s){
    D.tries++;
    if (D.got_try) D.idle_tries = 0; else D.idle_tries++;
    D.got_try = 0;
    char line[200];
    snprintf(line, sizeof line, "BENCH DUEL try step=%d act=%s try=%d works=%d new=%d/%d idle=%d pinned=%d", B.step, du_name[s->k], D.tries, D.any, D.ngot, D.nwant, D.idle_tries, D.pins);
    D.pins = 0;
    b_emit(line);
    if (D.nwant && D.ngot == D.nwant) { du_end(s, "ok"); return 1; }
    if (D.idle_tries >= 2 || D.tries >= s->n) { du_end(s, !D.any ? "no_result" : D.ngot ? "ok" : "no_new"); return 1; }
    return 0;
}
static void du_finish(const bench_step *s, const bench_player *p, const char *pn){
    bench_down d; bench_enemy_down(D.who, &d);
    char line[400];
    switch (D.fk) {
    case FK_KNOCK:   /* a combo at the monster in front of Travis until the game knocks it down */
        if (d.knock) {
            D.knocks++;
            snprintf(line, sizeof line, "BENCH DUEL down step=%d who=%08X hp=%.1f/%.1f downs_left=%d stun=%.1f flinch=%d finishable=%d range=%.2f cos=%.2f try=%d",
                     B.step, (unsigned)D.who, d.hp, d.hp_max, d.downs_left, d.stun, d.flinch, d.finishable, d.range, d.cos_max, D.tries + 1);
            b_emit(line);
            D.fk = D.with[0] ? FK_EQUIP : FK_AIM; D.act_at = B.now; D.crossed = 0; return;
        }
        if (B.now - D.try_at > 12000000ull) {   /* no knockdown in 12 s of hits: this try is lost */
            snprintf(line, sizeof line, "BENCH DUEL nodown step=%d who=%08X hp=%.1f/%.1f downs_left=%d try=%d", B.step, (unsigned)D.who, d.hp, d.hp_max, d.downs_left, D.tries + 1);
            b_emit(line);
            D.try_at = B.now;
            if (du_try_end(s)) return;
            return;
        }
        if (tap_idle() && B.now - D.act_at >= 450000ull) {
            if (D.taps % 3 == 0 && du_dist2(p) > 2.56f) du_place(p, 1.2f);
            if (tap(BENCH_BTN_CROSS)) { D.taps++; D.act_at = B.now; }
        }
        return;
    case FK_LOAD: {   /* anim8: the gun loaded by the game's own reload before the knockdown */
        int mag = -1; const int r = bench_item_rounds(D.with, &mag);
        if (r > 0 || B.now - D.load_at > 12000000ull) {
            bench_anim_ctx x; bench_anim_ctx_read(BENCH_WHO_PLAYER, &x);
            snprintf(line, sizeof line, "BENCH DUEL load step=%d item=%s rounds=%d/%d bullets=%d ammo=%d taps=%d ms=%d ok=%d player=%s",
                     B.step, D.with, r, mag, x.bullets, x.ammo, D.load_taps, (int)((B.now - D.load_at) / 1000u), r > 0, pn);
            b_emit(line);
            if (r <= 0) b_anomaly("duel_load_failed", r);
            bench_unequip();   /* the knockdown with fists; the rounds stay in the gun */
            D.fk = FK_KNOCK; D.try_at = B.now; D.act_at = B.now; D.taps = 0;
            return;
        }
        if (tap_idle() && streq_ci(pn, "Combat_Idle_AllReleased") && (!D.load_taps || B.now - D.act_at >= 2500000ull)) {
            if (tap(BENCH_BTN_DOWN)) { D.load_taps++; D.act_at = B.now; }
        }
        return; }
    case FK_EQUIP: {   /* the finishing item back in hand while the monster is down */
        char held[48]; bench_equipped(held, sizeof held);
        if (!strcmp(held, D.with)) { D.fk = FK_AIM; D.act_at = B.now; return; }
        if (B.now - D.act_at < 300000ull) return;
        if (!bench_equip(D.with) && B.now - D.act_at > 2000000ull) { D.equip_fail++; b_anomaly("duel_equip_failed", D.equip_fail); D.fk = FK_AIM; D.act_at = B.now; }
        return; }
    case FK_AIM: {   /* no R: Idle_AllReleased; the monster in reach in front; the game's own search */
        if (!d.knock) {   /* it stood up before the move: the next try knocks it down again */
            snprintf(line, sizeof line, "BENCH DUEL rose step=%d who=%08X target=%08X player=%s try=%d", B.step, (unsigned)D.who, (unsigned)bench_player_target(), pn, D.tries + 1);
            b_emit(line);
            D.try_at = B.now; D.fk = FK_KNOCK; D.taps = 0;
            if (D.with[0]) bench_unequip();
            du_try_end(s);
            return;
        }
        if (B.now - D.place_at > 1500000ull && du_dist2(p) > 0.81f) du_place(p, 0.8f);
        bench_anim_ctx x; bench_anim_ctx_read(BENCH_WHO_PLAYER, &x);
        const uint32_t t = bench_player_target();
        if (t == D.who && x.finish == 1 && streq_ci(pn, "Idle_AllReleased") && tap_idle()) {   /* anim8: FinishMoveJunction's only source */
            snprintf(line, sizeof line, "BENCH DUEL target step=%d who=%08X finish=%d held=%s class=%d bullets=%d player=%s flinch=%d stun=%.1f",
                     B.step, (unsigned)D.who, x.finish, x.held[0] ? x.held : "fists", x.weapon_class, x.bullets, pn, d.flinch, d.stun);
            b_emit(line);
            if (tap(BENCH_BTN_CROSS)) { D.crossed++; D.fk = FK_CROSS; D.act_at = B.now; }
        }
        return; }
    default:   /* Cross given: the graph's FinishMoveJunction -> <class>_Finish, else again while it is down */
        if (B.now - D.act_at > 1500000ull) D.fk = FK_AIM;
        return;
    }
}
/* ---- anim9: duel <Boss> kill [igc=<message>] (the Butcher) ----
 * IGC_SwordOff <- IGCState needs KnockDown == 1, and only damage sets it: 08829D58 (the enemy's
 * damage, vtable +0x36C, the first call of 088253E0 whatever the hit reaction) takes health
 * E+0xB9C down by the damage; at health/max <= E+0x2AA4 (property 0x34: Butcher 0.10 of 375) with
 * no knockdowns left (E+0x2AB4 = property 0x38: Butcher 0) it sets KnockDown (E+0x2AA0) and health
 * 0, and 0882C4B4 clears KnockDown again only while health > 0: the beaten Butcher keeps it. The
 * Butcher graph then goes FallenToGround1 (KnockDown == 1) -> NOT_DEAD, and at the death cutscene
 * IGCState -> IGC_SwordOff. Travis's damage is 0882F850: the state's damage window (graph +0x74
 * records {from, to, damage}: FistACombo 5, FistComboB 7.5) x C+0xEAC (1.0, the one-hit-kill cheat
 * 10000) x the held item's +0x5C, copied from its definition's property 0x11 (088944A8); fists hold
 * no item (x 1.0). LonelyMoonGauntlets (the NG+ gauntlets: item +0x50 = 2 melee, +0x54 = 0x10; 0x11 is Fists, which un-equips; uses
 * 999999): property 0x11 = 50, so a combo does 250 + 375 against the Butcher's 375 (08823474: x his
 * C+0xEB0 = 1.0). His hits never reach Travis: 088253E0 skips its whole damage and reaction while
 * the target's C+0xEB5 is set (the stand's no-grab flag; 0 of 60 monster attacks in the anim5..8
 * duels gave Travis a BeenHit*, the struck act with it off: BeenHitGround), invincibility (C+0xEB4,
 * 08823474) stays on as well. The death: 08823474 at health <= 0 and 08829D58's knockdown both send
 * the character's death message (C+0xB80); MO_1_Kitchen's Butcher spawner (MO_1_K_E_Butcher1)
 * names relayIGCBD, the start of IGC_ButcherDeath. The act waits 15 s for the game's own start and
 * only then sends igc= itself (BENCH DUEL igc_fallback). The act ends when the cutscene is over. */
/* anim9b: anim9 run1 step 21 (fists, the gauntlets refused): 375 -> 112.5 in 60 s, 128 taps; the knockdown
 * needs 337.5 (to 0.10 of 375): ~80 s with fists, one combo with the gauntlets (x50). The act hits on until
 * the death whatever is held (honest damage, nothing written to the boss); the held item of the start is taken
 * again (the game's equip, the class word as in ST_EQUIP) whenever it left the hands. */
#define KK_HIT_MAX_US 300000000ull
#define KN_MAX_US      20000000ull   /* anim10: hit down=1: no knockdown in this long: the try is lost */
#define KK_WAIT_US     15000000ull
#define KK_NOIGC_US     2000000ull   /* anim10: kill without igc=: the act ends this long after the kill */
#define KK_IGC_MAX_US 120000000ull
static void du_kill_hit(const bench_step *s, const bench_player *p){
    bench_down d; const int rd = bench_enemy_down(D.who, &d);
    char line[400], held[48]; bench_equipped(held, sizeof held);
    if (D.weapon[0] && strcmp(held, D.weapon) && B.now - D.load_at >= 2000000ull) {   /* anim9b: the start's item again */
        D.load_at = B.now; D.regives++;
        if (bench_player_class() == 1 && a_type_is(BENCH_WHO_PLAYER, "Travis")) bench_player_class_set(0);
        bench_equip(D.weapon);
        snprintf(line, sizeof line, "BENCH DUEL reequip step=%d item=%s held_before=%s ok=%d n=%d", B.step, D.weapon, held[0] ? held : "fists",
                 (bench_equipped(held, sizeof held), !strcmp(held, D.weapon)), D.regives);
        b_emit(line);
    }
    if (rd && (d.knock || d.hp <= 0.0f)) {
        int cat, type; float dmg; bench_item_info(NULL, &cat, &type, &dmg);
        /* the cutscene may have come in the update of the kill already (played out of gameplay): then it is over now */
        D.knocks++; D.any = 1; D.kk = B.igc_seq != D.igc0 ? KK_IGC : KK_WAIT; D.kill_at = B.now;
        snprintf(line, sizeof line, "BENCH DUEL down step=%d who=%08X hp=%.1f/%.1f knock=%d downs_left=%d life=%d taps=%d ms=%d held=%s dmg_mul=%.1f reequips=%d",
                 B.step, (unsigned)D.who, d.hp, d.hp_max, d.knock, d.downs_left, d.life, D.taps, (int)((B.now - D.at) / 1000u), held[0] ? held : "fists",
                 (double)dmg, D.regives);
        b_emit(line);
        return;
    }
    if (B.now - D.try_at > KK_HIT_MAX_US) {
        snprintf(line, sizeof line, "BENCH DUEL nodown step=%d who=%08X hp=%.1f/%.1f downs_left=%d taps=%d held=%s", B.step, (unsigned)D.who, d.hp, d.hp_max, d.downs_left, D.taps,
                 held[0] ? held : "fists");
        b_emit(line);
        D.tries++;
        du_end(s, "no_result_no_kill");
        return;
    }
    if (tap_idle() && B.now - D.act_at >= 450000ull) {
        if (D.taps % 3 == 0 && du_dist2(p) > 2.56f) du_place(p, 1.2f);
        if (tap(BENCH_BTN_CROSS)) { D.taps++; D.act_at = B.now; }
    }
}
/* after the kill, in gameplay: the death cutscene's start (the game's, else igc=), then its end */
static void du_kill_after(const bench_step *s){
    char line[300];
    if (D.kk == KK_WAIT) {
        if (B.igc_seq != D.igc0) { D.kk = KK_IGC; return; }
        if (!s->extra[0]) {   /* anim10: no death cutscene to wait for (CalibanBoss: startFlauros, 7 s later the Flauros piece) */
            if (B.now - D.kill_at < KK_NOIGC_US) return;
            snprintf(line, sizeof line, "BENCH DUEL kill_done step=%d who=%08X ms=%d (no igc=: the kill is the act)", B.step, (unsigned)D.who, (int)((B.now - D.kill_at) / 1000u));
            b_emit(line);
            D.tries++; du_end(s, D.ngot ? "ok" : "no_new"); return;
        }
        if (B.now - D.kill_at < KK_WAIT_US) return;
        int r = 0;
        if (s->extra[0] && !D.igc_sent) { r = bench_message(s->extra); D.igc_sent = 1; }
        snprintf(line, sizeof line, "BENCH DUEL igc_fallback step=%d msg=%s delivered=%d waited_ms=%d", B.step, s->extra[0] ? s->extra : "-", r,
                 (int)((B.now - D.kill_at) / 1000u));
        b_emit(line);
        if (!s->extra[0] || r <= 0) { b_anomaly("duel_kill_no_igc", r); D.tries++; du_end(s, D.ngot ? "ok" : "no_new"); return; }
        D.kk = KK_IGC; D.kill_at = B.now;
        return;
    }
    /* KK_IGC: gameplay again after the cutscene (igc_check_end closed it) */
    if (B.igc_seq != D.igc0 && !B.igc_since) {
        snprintf(line, sizeof line, "BENCH DUEL igc_done step=%d own=%d seq=%d ms=%d", B.step, !D.igc_sent, B.igc_seq, (int)((B.now - D.kill_at) / 1000u));
        b_emit(line);
        D.tries++;
        du_end(s, D.ngot ? "ok" : "no_new");
        return;
    }
    if (B.now - D.kill_at > KK_IGC_MAX_US) { b_anomaly("duel_kill_igc_timeout", 0); D.tries++; du_end(s, D.ngot ? "ok" : "no_new"); }
}
static void st_duel(const bench_step *s){
    static char line[1000];
    bench_enemy e[B_MAX_ENEMIES];
    if (B.sub == 0) { memset(&D, 0, sizeof D); D.active = 1; D.state = -1; D.pl_last = D.mo_last = -2; D.die_hit_last = -2; D.at = B.now; B.sub = 1; }
    switch (D.sub) {
    case 0: {   /* the type's monster: one the zone has, else one from its spawner */
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        for (int i = 0; i < n && !D.who && !s->fresh; i++) if (e[i].alive && a_type_is(e[i].id, s->name)) D.who = e[i].id;   /* anim8: fresh=1 takes a new one */
        if (D.who) { D.sub = 2; return; }
        bench_spawner pick[B_MAX_SPAWNERS]; int ns;
        const int np = pick_spawners(s->name, 1, pick, &ns);
        D.nbefore = 0;
        for (int i = 0; i < n; i++) D.before[D.nbefore++] = e[i].id;
        if (!np || !bench_spawn(pick[0].id)) { b_anomaly("duel_no_spawner", ns); du_end(s, "no_spawner"); return; }
        D.sub = 1; D.at = B.now; return; }
    case 1: {
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        for (int i = 0; i < n && !D.who; i++) {
            if (!e[i].alive) continue;
            int old = 0;
            for (int j = 0; j < D.nbefore; j++) old |= D.before[j] == e[i].id;
            if (!old && a_type_ok(e[i].id, s->name)) D.who = e[i].id;
        }
        if (D.who) { D.sub = 2; return; }
        if (B.now - D.at > 10000000ull) { b_anomaly("duel_no_target", 0); du_end(s, "no_target"); }
        return; }
    case 2: {   /* set up the act */
        const int n = bench_enemies(e, B_MAX_ENEMIES);
        for (int i = 0; i < n; i++) if (e[i].id == D.who && e[i].hidden) bench_enemy_show(D.who);
        du_wants(s);
        if (s->k == DU_STRUCK || s->k == DU_DIE) { D.nograb_off = 1; bench_player_nograb(0); }
        if (s->k == DU_BREAK) {
            bench_equipped(D.weapon, sizeof D.weapon);
            if (!D.weapon[0] || !bench_item_set_count(D.weapon, 1)) { b_anomaly("duel_no_weapon", 0); du_end(s, "no_weapon"); return; }
        }
        int load = 0;
        if (s->k == DU_FINISH) {   /* the knockdown with fists: a bulk item breaks on its first hit, a gun would spend its rounds */
            bench_equipped(D.with, sizeof D.with);
            load = D.with[0] && bench_item_rounds(D.with, NULL) == 0;   /* anim8: an empty gun is loaded first (FK_LOAD), then put away */
            if (D.with[0] && !load && !bench_unequip()) { b_anomaly("duel_unequip_failed", 0); D.with[0] = 0; }
        }
        if (s->k == DU_HIT && s->hold) bench_equipped(D.weapon, sizeof D.weapon);   /* anim8: the bulk item, given again before every try */
        if (s->k == DU_KILL) bench_equipped(D.weapon, sizeof D.weapon);   /* anim9b: kept in hand through the act */
        char held[48]; bench_equipped(held, sizeof held);
        int hcat, htype; float hdmg; bench_item_info(NULL, &hcat, &htype, &hdmg);   /* anim9b: what 0882F850 multiplies by (inv+0x54 +0x5C, 1.0 empty) */
        bench_down d; bench_enemy_down(D.who, &d);
        char wl[300]; size_t o = 0; wl[0] = 0;
        for (int i = 0; i < D.nwant && o + 40 < sizeof wl; i++) o += (size_t)snprintf(wl + o, sizeof wl - o, "%s%s", o ? "," : "", D.want[i]);
        float sm = -1.0f; const int smv = bench_anim_param(D.who, "StateMode", &sm);
        snprintf(line, sizeof line, "BENCH DUEL start step=%d type=%s act=%s side=%s who=%08X held=%s with=%s tries=%d hp=%.1f/%.1f downs_left=%d finishable=%d want=%s"
                 " state_mode=%d fresh=%d hold=%s load=%d held_cat=%d held_type=%d dmg_mul=%.1f class=%d",
                 B.step, s->name, du_name[s->k], du_side[s->on], (unsigned)D.who, held[0] ? held : "fists", D.with[0] ? D.with : "-", s->n,
                 d.hp, d.hp_max, d.downs_left, d.finishable, wl[0] ? wl : "-", smv ? (int)sm : -1, s->fresh, s->hold ? "yes" : "-", load,
                 hcat, htype, (double)hdmg, bench_player_class());
        b_emit(line);
        D.sub = 3; D.at = D.try_at = B.now; D.act_at = 0; D.fk = load ? FK_LOAD : FK_KNOCK; D.load_at = B.now; D.igc0 = B.igc_seq; return; }
    default: break;
    }
    /* the act */
    bench_anim pa, ma; bench_anim_read(BENCH_WHO_PLAYER, &pa); bench_anim_read(D.who, &ma);
    du_seq('P', BENCH_WHO_PLAYER, pa.state, &D.pl_last);
    if (ma.valid) du_seq('M', D.who, ma.state, &D.mo_last);
    char pn[48], mn[48]; pn[0] = mn[0] = 0;
    bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, pn, sizeof pn);
    if (ma.valid) bench_anim_state_name(D.who, ma.state, mn, sizeof mn);
    snprintf(line, sizeof line, "DUEL %.20s %s %d/%d NEW %d/%d", s->name, du_name[s->k], D.tries + 1, s->n, D.ngot, D.nwant);
    if (B.now - D.ui_at > 500000ull) { D.ui_at = B.now; bench_status(line); }
    /* what the game answered with: the act's kind of state (works) and the wanted ones (new) */
    const char *mine = (s->k == DU_HIT && !s->hold) || s->k == DU_KILL ? mn : pn;
    int answer = 0;
    switch (s->k) {
    case DU_HIT: answer = s->hold ? !strncmp(pn, "BulkAttack_", 11) : !strncmp(mn, "BeenHit", 7); break;   /* anim9: hold= answers with the throw's end */
    case DU_KILL: answer = !strncmp(mn, "IGC", 3); break;
    case DU_STRUCK: answer = !strncmp(pn, "BeenHit", 7); break;
    case DU_FINISH: answer = contains_ci(pn, "_Finish"); break;
    case DU_BREAK: answer = streq_ci(pn, "WeaponBreak"); break;
    default: answer = contains_ci(pn, "Killed") || streq_ci(pn, "Dead"); break;
    }
    if (s->k == DU_DIE && !strncmp(pn, "BeenHit", 7) && pa.state != D.die_hit_last) { D.any = 1; D.got_try = 1; }   /* die: a hit that landed is progress */
    if (s->k == DU_DIE) D.die_hit_last = pa.state;
    if (answer) { D.any = 1; du_note(mine); if (!D.ok) { D.ok = 1; D.ok_at = B.now; } if (s->k == DU_DIE && !D.dead_at) D.dead_at = B.now; }
    if (s->k == DU_FINISH && D.ok) {   /* the move plays to its end, then the act is over */
        if (B.now - D.ok_at >= 4000000ull) du_end(s, D.ngot ? "ok" : "no_new");
        return;
    }
    if (s->k == DU_DIE && D.dead_at) { if (B.now - D.dead_at >= 8000000ull) du_end(s, "ok_dead"); return; }   /* 8 s of the death (the game-over page: duel_not_playable) */
    if (s->k == DU_HIT && D.pin_until && (!strncmp(mn, "BeenHit", 7) || B.now >= D.pin_until)) D.pin_until = 0;   /* anim9: the reaction came: free */
    if (s->k == DU_HIT && D.pin_until) du_pin();
    if (s->k == DU_KILL) {   /* anim9: no alive test: the beaten boss has health 0 (it may leave the AI registry); KK_HIT_MAX_US ends a lost one */
        if (D.kk != KK_HIT) { du_kill_after(s); return; }
        bench_player kp; bench_player_read(&kp);
        if (kp.valid) du_kill_hit(s, &kp);
        return;
    }
    if (!du_alive()) { du_end(s, D.any ? (D.ngot ? "ok" : "no_new") : D.tries || D.taps ? "no_result_target_died" : "target_lost"); return; }   /* died under the act with no answer: the way gave nothing */
    bench_player p; bench_player_read(&p);
    if (!p.valid) return;
    switch (s->k) {
    case DU_HIT: case DU_BREAK: {   /* one combo per try: placed in front, three Cross taps, 3 s */
        if (s->down && D.taps == 0) {   /* anim10: the knock phase (see "anim10" at the end of this file) */
            bench_down kd; bench_enemy_down(D.who, &kd);
            char kl[300];
            if (!kd.knock) {
                if (!D.kn_at) { D.kn_at = B.now; D.kn_taps = 0; }
                if (B.now - D.kn_at > KN_MAX_US) {
                    snprintf(kl, sizeof kl, "BENCH DUEL nodown step=%d who=%08X hp=%.1f/%.1f downs_left=%d taps=%d try=%d", B.step, (unsigned)D.who, kd.hp, kd.hp_max, kd.downs_left, D.kn_taps, D.tries + 1);
                    b_emit(kl);
                    D.kn_at = 0; du_try_end(s); return;
                }
                if (tap_idle() && B.now - D.act_at >= 450000ull) {
                    if (D.kn_taps % 3 == 0 && du_dist2(&p) > 2.56f) du_place(&p, 1.2f);
                    if (tap(BENCH_BTN_CROSS)) { D.kn_taps++; D.act_at = B.now; }
                }
                return;
            }
            if (D.kn_at) {   /* down now: the try's combo next (088253E0 reacts while KnockDown, 0882D568) */
                D.knocks++;
                snprintf(kl, sizeof kl, "BENCH DUEL down step=%d who=%08X hp=%.1f/%.1f knock=1 downs_left=%d stun=%.1f taps=%d ms=%d try=%d", B.step, (unsigned)D.who,
                         kd.hp, kd.hp_max, kd.downs_left, kd.stun, D.kn_taps, (int)((B.now - D.kn_at) / 1000u), D.tries + 1);
                b_emit(kl);
                D.kn_at = 0; D.act_at = B.now; return;
            }
        }
        const int ntaps = s->hold ? 1 : 3;   /* anim8: hold=: one swing, the button held through it */
        if (D.taps == 0 && s->hold && D.weapon[0]) {   /* anim8: the bulk item breaks on a hit: again in hand */
            char held[48]; bench_equipped(held, sizeof held);
            if (strcmp(held, D.weapon)) { bench_give(D.weapon, 1); bench_equip(D.weapon); D.regives++; D.act_at = B.now; return; }
        }
        if (D.taps == 0 && tap_idle()) du_place(&p, 1.3f);
        if (D.taps < ntaps && tap_idle() && B.now - D.act_at >= 350000ull) {
            if (D.taps && s->on) du_place(&p, 1.3f);   /* anim8: it turns back to Travis between swings */
            if (tap(BENCH_BTN_CROSS)) {
                D.taps++; D.act_at = B.now;
                if (s->hold) { D.hold_poll = bench_input_polls() + 2u; D.hold_until = B.now + 2800000ull; }   /* anim9: into the Cross */
                if (s->on) D.pin_until = B.now + 1500000ull;   /* anim9: held there, facing away, until it reacts */
            }
            return;
        }
        if (D.taps >= ntaps && B.now - D.act_at >= (s->hold ? 3200000ull : 2500000ull)) { D.taps = 0; D.hold_until = 0; du_try_end(s); }
        return; }
    case DU_STRUCK: case DU_DIE:   /* the monster's own attacks: in reach in front of Travis, a 6 s window per try */
        if (B.now - D.place_at > 3000000ull && du_dist2(&p) > 3.24f) du_place(&p, 1.1f);
        if (B.now - D.try_at >= 6000000ull) {
            D.try_at = B.now;
            du_try_end(s);
        }
        return;
    default:
        du_finish(s, &p, pn);
        return;
    }
}
/* Out of gameplay in a duel: the death's game-over page ends `die` 8 s after the death.
 * anim9: kill: the death cutscene plays out of gameplay; the boss's states go on into the act's
 * list (IGCState, IGC_SwordOff are only there). */
static int duel_not_playable(const bench_step *s){
    if (!D.active) return 0;
    if (s->k == DU_KILL && D.sub == 3) {
        bench_anim ma; bench_anim_read(D.who, &ma);
        if (ma.valid) {
            du_seq('M', D.who, ma.state, &D.mo_last);
            char mn[48]; mn[0] = 0; bench_anim_state_name(D.who, ma.state, mn, sizeof mn);
            if (!strncmp(mn, "IGC", 3)) { D.any = 1; du_note(mn); }
        }
        return 0;
    }
    if (s->k == DU_DIE && D.dead_at && B.now - D.dead_at >= 8000000ull) { du_end(s, "ok_dead"); return 1; }
    return 0;
}

static struct { int last, forced; uint64_t at; char seq[420]; size_t n; float y0, ymin, ymax; } M;
/* anim8: walk force=<state>. TravisWithAlessa's graph has two families: Idle (state 0) -> Walking ->
 * (HasRun) Walking1 -> (StateTime 0.3) Running1, and the *_AR ones; Idle goes to Idle_AllReleased
 * as soon as HasBlocked, HasAttacked and HasReloaded are all 0, and nothing leads back from the AR
 * family to Idle except Walking -> Idle. anim7b run1 walked from Idle_AllReleased: Walking_AR,
 * Walking_AR1, Running_AR1 only. Square is HasBlocked (player field 0xE = MSG_PAD_LIGHT) and HasRun
 * (field 0xF, the same message): with Square and the stick held, the player's state entry
 * (08821520, the anim step's forced entry) into Idle stays out of the AR family and the graph's own
 * transitions go Idle -> Walking -> Walking1 -> Running1. */
static void walk_force(const bench_step *s){
    char line[200], nm[48], from[48]; from[0] = 0;
    bench_anim a; bench_anim_read(BENCH_WHO_PLAYER, &a);
    bench_anim_state_name(BENCH_WHO_PLAYER, a.state, from, sizeof from);
    int idx = -1, ok = 0;
    for (int i = 0; i < a.states && idx < 0; i++) if (bench_anim_state_name(BENCH_WHO_PLAYER, i, nm, sizeof nm) && streq_ci(nm, s->extra)) idx = i;
    if (idx >= 0) ok = bench_anim_force_state(BENCH_WHO_PLAYER, idx) == 1;
    snprintf(line, sizeof line, "BENCH WALK force=%s idx=%d ok=%d from=%s step=%d", s->extra, idx, ok, from[0] ? from : "-", B.step);
    b_emit(line);
    if (!ok) b_anomaly("walk_force_refused", idx);
    M.forced = 1;
}
static void st_msg(const bench_step *s){
    char line[600];
    bench_anim pa; bench_anim_read(BENCH_WHO_PLAYER, &pa);
    if (B.sub == 0) {
        const int r = s->name[0] == '-' ? 1 : bench_message(s->name);   /* walk: no message */
        memset(&M, 0, sizeof M); M.last = -2; M.at = B.now;
        if (r <= 0) b_anomaly("msg_no_listener", r);
        snprintf(line, sizeof line, "BENCH MSG sent step=%d msg=%s delivered=%d", B.step, s->name, r);
        b_emit(line);
        B.sub = 1;
    }
    if (s->extra[0] && !M.forced && B.now - M.at >= 600000ull) walk_force(s);   /* anim8: Square and the stick held for 0.6 s first */
    if (pa.valid && pa.state != M.last) {
        char nm[48]; M.last = pa.state;
        if (!bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, nm, sizeof nm)) snprintf(nm, sizeof nm, "%d", pa.state);
        if (M.n + strlen(nm) + 2 < sizeof M.seq) M.n += (size_t)snprintf(M.seq + M.n, sizeof M.seq - M.n, "%s%s", M.n ? "," : "", nm);
    }
    if ((float)(B.now - M.at) >= s->sec * 1e6f) {
        snprintf(line, sizeof line, "BENCH MSG done step=%d msg=%s states=%s", B.step, s->name, M.n ? M.seq : "-");
        b_emit(line);
        hv_drain();
        if (s->name[0] == '-')   /* anim5: walk answered when the graph took a movement state (MovementValue >= 0.25 -> Walking*) */
            step_verdict(s, contains_ci(M.seq, "Walk") || contains_ci(M.seq, "Run") || contains_ci(M.seq, "Strafe"), M.n ? "states" : "no_states");
        next_step();
    }
}
static void st_floor(const bench_step *s){
    bench_player p; bench_player_read(&p);
    if (B.sub == 0) { memset(&M, 0, sizeof M); M.at = B.now; M.y0 = M.ymin = M.ymax = p.y; B.sub = 1; }
    if (p.valid) { if (p.y < M.ymin) M.ymin = p.y; if (p.y > M.ymax) M.ymax = p.y; }
    if ((float)(B.now - M.at) < s->sec * 1e6f) return;
    bench_anim pa; bench_anim_read(BENCH_WHO_PLAYER, &pa);
    char nm[48]; nm[0] = 0; bench_anim_state_name(BENCH_WHO_PLAYER, pa.state, nm, sizeof nm);
    const int ok = p.valid && pa.valid && M.ymax - M.ymin < 0.25f && M.ymin == M.ymin && !contains_ci(nm, "Fall") && !contains_ci(nm, "IGC");
    char line[300];
    snprintf(line, sizeof line, "BENCH FLOOR step=%d zone=%s ok=%d valid=%d y=%.2f..%.2f state=%s fallback=%d", B.step,
             B.cur_zone >= 0 ? bench_zone_name(B.cur_zone) : "-", ok, p.valid, M.ymin, M.ymax, nm[0] ? nm : "-", s->n);
    b_emit(line);
    if (!ok && s->n >= 0 && B.alias_to < 0 && B.cur_zone >= 0) {
        b_anomaly("floor_bad", B.cur_zone);
        B.alias_from = B.cur_zone; B.alias_to = s->n;
        int z = B.step;
        while (z > 0 && scen.s[z].kind != ST_ZONE) z--;
        B.step = z; step_start(); return;
    }
    next_step();
}

/* ---- anim4b: the step's zone ---------------------------------------------------------------
 * anim4 run1 (MO_2_Walkway3, StraightJacket grab, no input): the monster dragged Travis into
 * the AreaTriggerBox "zoneDoubleBays" (Enter sends its message with the body, 08877F40), the
 * ZoneTrigger loaded MO_1_DoubleBays, the step lost its target and took a new monster of the
 * type in the other zone; Walkway3 <-> DoubleBays for 10-13 s a try, until it was stopped.
 * The scenario's zones are chosen with no walk-in exit (bench/zone_exits.py); this is the
 * guard for what the data cannot show: an action step (anim, duel, msg/walk) runs only while
 * the active zone is the step's own. When the game changed it under an item, the stand goes
 * back (the step zone's catalogue entry again, its cheats again) and tries the item once more;
 * the second change on the same item skips it (BENCH ANIM skip / BENCH DUEL done / BENCH MSG
 * skip ... why=zone_changed), more than ZG_MAX_STEP changes end the step. Every change is an
 * anomaly (zone_changed) with a BENCH ZONEGUARD line; no monster of the other zone is taken. */
#define ZG_MAX_STEP 4
static struct { int step, item, tries, total, back; uint64_t at; char was[64]; } ZG = { -1, -1, 0, 0, 0, 0, "" };
static int zone_guard_busy(void){ return ZG.back != 0; }
static void zone_guard_reset(void){ memset(&ZG, 0, sizeof ZG); ZG.step = ZG.item = -1; }
static int zg_item(const bench_step *s){
    if (s->kind != ST_ANIM || !A.active) return 0;
    return A.phase * 1000 + (A.phase == AP_CLIPS ? A.i : A.phase == AP_STATES ? A.k : A.phase == AP_GRAB ? A.grab_k : 0);
}
/* the item in progress when the zone changed: once more (skip = 0) or skipped */
static void zg_anim(const bench_step *s, int skip, int end){
    bench_anim_release();
    if (A.grabbing) { A.grabbing = 0; A.mash = 0; if (B.nograb) bench_player_nograb(1); }
    if (AP.pending) ap_done(s, skip ? "zone_changed" : "zone_changed_again", skip ? AP.pos + 1 : AP.pos);
    if (skip && A.phase != AP_FIND && A.phase != AP_DONE) {
        const int pos = A.phase == AP_CLIPS ? A.i : A.phase == AP_STATES ? A.k : A.grab_k;
        const int n = A.phase == AP_CLIPS ? A.clips : A.phase == AP_STATES ? A.norder : 2;
        ap_skip(s, pos, n, A.phase == AP_STATES && pos < A.norder && pos >= 0 ? A.order[pos] : pos, AP.name, "zone_changed");
        if (A.phase == AP_CLIPS) A.i++; else if (A.phase == AP_STATES) A.k++; else if (A.phase == AP_GRAB) A.grab_k++;
    }
    if (end) { a_done(s, "zone_changed"); return; }
    if (A.phase != AP_FIND && A.phase != AP_DONE) A.resume_phase = A.phase;
    A.phase = AP_FIND; A.sub = 0; A.who = 0; A.reuse = 0; A.reuse_at = 0; A.nbefore = 0;   /* the step's zone gives the target again */
}
static int zone_guard(const bench_step *s){
    if (B.cur_zone < 0) return 0;
    char now[64]; bench_zone_active(now, sizeof now);
    const char *want = bench_zone_name(B.cur_zone);
    char line[600];
    if (ZG.back) {   /* on the way back to the step's zone */
        const int there = now[0] && streq_ci(now, want);
        if (ZG.back == 1) {
            if (bench_zone_enter(B.cur_zone)) { ZG.back = 2; ZG.at = B.now; }
            else if (B.now - ZG.at > B_LOAD_MAX_US) goto lost;
            return 1;
        }
        if (!there || B.now - ZG.at < 300000ull) { if (B.now - ZG.at > B_LOAD_MAX_US) goto lost; return 1; }
        for (int r = 0; r < 2; r++) {   /* the preset resets the level state: the scenario's cheats again */
            if (B.want_cheat[r] < 0) continue;
            const int st = bench_cheat_get(r);
            if (st < 0 || st == B.want_cheat[r]) continue;
            if (++B.cheat_fix > 6) { b_anomaly("cheat_not_applied", r); B.want_cheat[r] = -1; continue; }
            bench_cheat_toggle(r); return 1;
        }
        snprintf(line, sizeof line, "BENCH ZONEGUARD back step=%d zone=%s from=%s ms=%d", B.step, want, ZG.was, (int)((B.now - ZG.at) / 1000u));
        b_emit(line);
        ZG.back = 0;
        if (ZG.step != B.step) { ZG.step = B.step; ZG.item = -1; ZG.tries = ZG.total = 0; }
        return 0;
    lost:
        snprintf(line, sizeof line, "BENCH ZONEGUARD lost step=%d zone=%s now=%s", B.step, want, now[0] ? now : "-");
        b_emit(line);
        b_anomaly("zone_return_failed", 0);
        ZG.back = 0;
        if (s->kind == ST_ANIM && A.active) { anim_abort("zone_return_failed"); A.active = 0; }
        if (s->kind == ST_DUEL && D.active) { if (D.nograb_off) { D.nograb_off = 0; if (B.nograb) bench_player_nograb(1); } D.active = 0; }
        skip_to_next_zone();
        return 1;
    }
    if (!now[0] || streq_ci(now, want)) return 0;
    /* the game changed the zone under the step */
    if (ZG.step != B.step) { ZG.step = B.step; ZG.item = -1; ZG.tries = ZG.total = 0; }
    const int item = zg_item(s);
    if (item != ZG.item) { ZG.item = item; ZG.tries = 0; }
    ZG.tries++; ZG.total++;
    const int skip = ZG.tries >= 2, end = ZG.total > ZG_MAX_STEP;
    snprintf(ZG.was, sizeof ZG.was, "%s", now);
    snprintf(line, sizeof line, "BENCH ZONEGUARD changed step=%d line=%d %s %s zone=%s now=%s item=%s try=%d total=%d action=%s", B.step, s->line,
             st_name[s->kind], s->name, want, now, s->kind == ST_ANIM && AP.name[0] ? AP.name : "-", ZG.tries, ZG.total,
             end ? "end_step" : skip ? "skip_item" : "again");
    b_emit(line);
    b_anomaly("zone_changed", ZG.total);
    const int step0 = B.step;
    if (s->kind == ST_ANIM) zg_anim(s, skip || end, end);
    else if (s->kind == ST_DUEL) {
        if (D.nograb_off) { D.nograb_off = 0; if (B.nograb) bench_player_nograb(1); }
        if (skip || end) du_end(s, "zone_changed");   /* the step's done line, why=zone_changed */
        else { D.active = 0; B.sub = 0; }             /* the act again from its start (a monster of the step's zone) */
    } else if (s->kind == ST_MSG) {
        if (skip || end) {
            snprintf(line, sizeof line, "BENCH MSG skip step=%d msg=%s why=zone_changed", B.step, s->name);
            b_emit(line); next_step();
        } else B.sub = 0;
    }
    /* back to the zone, unless the scenario leaves it now anyway */
    const bench_step *n = &scen.s[B.step];
    if (B.step != step0 && (n->kind == ST_ZONE || n->kind == ST_END)) return 1;
    ZG.back = 1; ZG.at = B.now; B.cheat_fix = 0;
    if (bench_zone_enter(B.cur_zone)) ZG.back = 2;
    return 1;
}

/* ---- anim5: the ways (methods) and their first probe --------------------------------------
 * Every action step uses one of the stand's ways to reach a state: finish, hit, struck, break,
 * die (duel acts), grab (anim ... grab=1 alone), igc (a cutscene's start message), walk. The
 * scenario (bench/anim_cover.py gen) tries each way once in its first minutes. A way whose
 * first verdict says the game did not answer (no BeenHit* to a hit, no knockdown or no
 * *_Finish, no grab, no cutscene, no movement state) is off for the rest of the run: its
 * steps are skipped (BENCH METHOD skip ... why=method_off), after a BENCH METHOD off line.
 * die is struck with invincibility off: struck off turns die off too. The verdicts live in
 * run/anim-methods.txt (per scenario), so a crash resume or FROM ROOM keeps them; a fresh
 * start clears them. */
/* anim6: grab is two ways now, by the QTE the type's grab runs (the scenario's qte=, from the
 * graph data: bench/anim_cover.py QTE): grab_mash and grab_prompt; works = the input try won
 * every round (BENCH GRAB result=won); "grab" stays for a grab step without qte=. */
/* anim7: grab_lethal (anim grab=lost: the loss the game kills Travis for; works = the game's
 * death came) and puzzle (works = the page closed solved). */
enum { MT_FINISH, MT_HIT, MT_STRUCK, MT_BREAK, MT_DIE, MT_GRAB, MT_IGC, MT_WALK, MT_GRAB_MASH, MT_GRAB_PROMPT, MT_GRAB_LETHAL, MT_PUZZLE, MT_KILL, MT_HIT_DOWN, MT_N };
static const char *const mt_name[MT_N] = { "finish", "hit", "struck", "break", "die", "grab", "igc", "walk", "grab_mash", "grab_prompt", "grab_lethal", "puzzle", "kill", "hit_down" };
static struct { int tried[MT_N], works[MT_N], off[MT_N]; } MT;
static int duel_method(int k){
    static const int m[] = { MT_HIT, MT_STRUCK, MT_FINISH, MT_BREAK, MT_DIE, MT_KILL };   /* anim9: kill */
    return k >= 0 && k < 6 ? m[k] : -1;
}
static int step_method(const bench_step *s){
    if (s->kind == ST_DUEL) return s->k == 0 && s->down ? MT_HIT_DOWN : duel_method(s->k);   /* anim10: hit down=1 */
    if (s->kind == ST_IGC) return MT_IGC;
    if (s->kind == ST_MSG && s->name[0] == '-') return MT_WALK;
    if (s->kind == ST_PUZZLE) return MT_PUZZLE;
    if (s->kind == ST_ANIM && (s->n & ANIM_GRAB) && s->grab_try == 2) return MT_GRAB_LETHAL;
    if (s->kind == ST_ANIM && (s->n & ANIM_GRAB) && !(s->n & (ANIM_CLIPS | ANIM_STATES))) return s->k == 1 ? MT_GRAB_MASH : s->k == 2 ? MT_GRAB_PROMPT : MT_GRAB;
    return -1;
}
static void mt_write(void){
    char path[256]; b_path(path, sizeof path, bench_out_dir(), "anim-methods.txt");
    FILE *f = fopen(path, "w");
    if (!f) { b_anomaly("methods_write_failed", 0); return; }
    fprintf(f, "scen=%08X\n", (unsigned)scen.hash);
    for (int m = 0; m < MT_N; m++) fprintf(f, "%s %d %d %d\n", mt_name[m], MT.tried[m], MT.works[m], MT.off[m]);
    fclose(f);
}
static void mt_load(int keep){
    memset(&MT, 0, sizeof MT);
    char path[256], ln[96]; b_path(path, sizeof path, bench_out_dir(), "anim-methods.txt");
    FILE *f = keep ? fopen(path, "r") : NULL;
    unsigned hash = 0; int n = 0;
    if (f && fgets(ln, sizeof ln, f) && sscanf(ln, "scen=%x", &hash) == 1 && hash == (unsigned)scen.hash) {
        while (fgets(ln, sizeof ln, f)) {
            char nm[16]; int t, w, o;
            if (sscanf(ln, "%15s %d %d %d", nm, &t, &w, &o) != 4) continue;
            for (int m = 0; m < MT_N; m++) if (!strcmp(nm, mt_name[m])) { MT.tried[m] = t; MT.works[m] = w; MT.off[m] = o; n++; }
        }
    }
    if (f) fclose(f);
    if (!n) memset(&MT, 0, sizeof MT);
    char line[200]; size_t o = 0; line[0] = 0;
    for (int m = 0; m < MT_N; m++) if (MT.off[m]) o += (size_t)snprintf(line + o, sizeof line - o, "%s%s", o ? "," : "", mt_name[m]);
    char msg[320]; snprintf(msg, sizeof msg, "BENCH METHOD loaded kept=%d off=%s", n > 0, o ? line : "-");
    b_emit(msg);
    mt_write();
}
static void mt_off(int m, const char *why){
    if (MT.off[m]) return;
    MT.off[m] = 1;
    char line[600];
    snprintf(line, sizeof line, "BENCH METHOD off method=%s step=%d why=%s", mt_name[m], B.step, why);
    b_emit(line);
    b_anomaly("method_off", m);
}
static void method_verdict(int m, int works, const char *result){
    if (m < 0) return;
    const int first = MT.tried[m] == 0;
    MT.tried[m]++; if (works) MT.works[m]++;
    char line[600];
    snprintf(line, sizeof line, "BENCH METHOD verdict step=%d method=%s works=%d result=%s probe=%d", B.step, mt_name[m], works, result, first);
    b_emit(line);
    if (first && !works) {
        char why[520];   /* anim6: the try's own account (a grab: the button shown, the button pressed) */
        snprintf(why, sizeof why, "first_no_result:%s", result);
        mt_off(m, why);
        if (m == MT_STRUCK) mt_off(MT_DIE, "struck_off");   /* die is struck with invincibility off */
    }
    mt_write();
}
/* at a step's start: a way that is off skips its step */
static int method_skip(const bench_step *s){
    const int m = step_method(s);
    if (m < 0 || !MT.off[m]) return 0;
    char line[200];
    snprintf(line, sizeof line, "BENCH METHOD skip step=%d line=%d %s %s method=%s why=method_off", B.step, s->line, st_name[s->kind], s->name, mt_name[m]);
    b_emit(line);
    next_step();
    return 1;
}
static void step_verdict(const bench_step *s, int works, const char *result){ method_verdict(step_method(s), works, result); }

/* ---- anim7: the Flauros device page and the planned death ---------------------------------
 * anim6 run1 stopped at step 79 for 90 s: IGC_29A_Pickup's end (relay endIGC29A) sends
 * startFlaurosDevicePuzzle, the FlaurosTrigger opens UI page 0x19 (0887A81C) and the game
 * pauses (iMsgPausedTick) until the device is solved; the stand's Circle taps for a menu were
 * MsgUiSelectFail (code 3 on an empty face). The step solves it with the pad as a player does,
 * from the game's own tables (bench_flauros, sho_bench_io.h): per face in front, the piece the
 * table puts there (Cross on the empty face, the D-pad held to that piece's icon, Cross), its
 * turns (Square, +120 each) until the table's turn, R to the next face; a wrong piece comes
 * off (Circle). The game's own check (088CDCA0, after a turn) sets solved, the page closes
 * with success 1.9 s later, the PuzzleTrigger sends startIGC29B and IGC_29B_Alessa plays. */
#define PZ_SOLVE_US   120000000ull
#define PZ_AFTER_US   400000000ull
#define PZ_GAP_US     450000ull
static struct {
    int phase, taps, holds, fail, igc0, igc_seen, closed, solved, retries;
    uint64_t at, act_at, solved_at, closed_at, stuck_at, last_turn_at;
    uint32_t hold; float last_cx;
    int analog, flip, sx;     /* the stick instead of the D-pad (codes 12/13 also move the cursor, 088BA8F0), its sign learnt */
    float sx_from;
    char acts[400];
} PZ;
static int puzzle_next(void){ return B.step + 1 < scen.nsteps && scen.s[B.step + 1].kind == ST_PUZZLE; }
static uint32_t puzzle_hold(void){ return PZ.phase == 1 && !PZ.analog ? PZ.hold : 0u; }
static uint8_t puzzle_stick(void){ return PZ.phase == 1 && PZ.analog && PZ.hold && PZ.sx >= 0 ? (uint8_t)PZ.sx : 128; }
static void pz_act(uint32_t btn, const char *what){
    if (!tap(btn)) return;
    PZ.taps++; PZ.act_at = B.now;
    const size_t o = strlen(PZ.acts);
    if (o + 8 < sizeof PZ.acts) snprintf(PZ.acts + o, sizeof PZ.acts - o, "%s%s", o ? "," : "", what);
}
static float pz_turn_d(float a, float b){ float d = a - b; while (d < 0.0f) d += 360.0f; while (d >= 360.0f) d -= 360.0f; return d > 180.0f ? 360.0f - d : d; }
static void pz_end(const bench_step *s, const char *result){
    char line[700];
    snprintf(line, sizeof line, "BENCH PUZZLE done step=%d name=%s result=%s solved=%d closed=%d igc_after=%d taps=%d ms=%d acts=%s",
             B.step, s->name, result, PZ.solved, PZ.closed, PZ.igc_seen, PZ.taps, (int)((B.now - PZ.at) / 1000u), PZ.acts[0] ? PZ.acts : "-");
    b_emit(line);
    step_verdict(s, PZ.solved && PZ.closed, result);
    PZ.hold = 0; PZ.phase = 3;
    hv_drain();
    next_step();
}
/* one decision when the page is still: what a player presses next (none while a turn plays) */
static void pz_decide(const bench_flauros *f){
    const int F = f->face >= 0 && f->face < 4 ? f->face : 0;
    int P = 0;
    for (int k = 1; k <= 4; k++) if (f->want_face[k] == F) P = k;
    char line[200];
    if (f->paused) { pz_act(BENCH_BTN_START, "St"); return; }   /* 088CF33C: Start on the pause screen returns */
    if (!P) { b_anomaly("puzzle_no_piece_for_face", F); PZ.fail = 1; return; }
    if (f->mode == 1) {   /* the piece row: the cursor to piece P's icon, then Cross */
        if (f->placed[P]) { pz_act(f->back_pad, "O"); return; }
        const float *r = f->rect[P];
        const float x0 = r[0] + 10.0f, x1 = r[0] + r[2] - 10.0f, y0 = r[1] + 6.0f, y1 = r[1] + r[3] - 6.0f;
        const uint32_t dir = f->cx < x0 ? BENCH_BTN_RIGHT : f->cx > x1 ? BENCH_BTN_LEFT : f->cy < y0 ? BENCH_BTN_DOWN : f->cy > y1 ? BENCH_BTN_UP : 0u;
        if (dir && PZ.analog && (dir & (BENCH_BTN_LEFT | BENCH_BTN_RIGHT))) {   /* the stick: push, learn the sign from the cursor */
            const int want = dir == BENCH_BTN_RIGHT ? 1 : -1;
            if (PZ.sx >= 0 && f->cx != PZ.sx_from && ((f->cx > PZ.sx_from) ? 1 : -1) != want) PZ.flip = -PZ.flip;
            PZ.sx = want * PZ.flip > 0 ? 255 : 0; PZ.sx_from = f->cx;
        } else PZ.sx = -1;
        if (dir) {
            if (!PZ.stuck_at || f->cx != PZ.last_cx) { PZ.stuck_at = B.now; PZ.last_cx = f->cx; }
            else if (B.now - PZ.stuck_at > 1500000ull && !PZ.analog && (dir & (BENCH_BTN_LEFT | BENCH_BTN_RIGHT))) {
                snprintf(line, sizeof line, "BENCH PUZZLE dpad_stuck step=%d cursor=(%.1f,%.1f) piece=%d (the stick next)", B.step, (double)f->cx, (double)f->cy, P);
                b_emit(line); PZ.analog = 1; PZ.flip = 1; PZ.sx = -1; PZ.stuck_at = 0; PZ.hold = dir; return;
            }
            else if (B.now - PZ.stuck_at > 1500000ull) {
                snprintf(line, sizeof line, "BENCH PUZZLE stuck step=%d cursor=(%.1f,%.1f) piece=%d rect=%.0f,%.0f,%.0f,%.0f", B.step, (double)f->cx, (double)f->cy, P,
                         (double)r[0], (double)r[1], (double)r[2], (double)r[3]);
                b_emit(line); b_anomaly("puzzle_cursor_stuck", P); PZ.fail = 1; return;
            }
            if (!PZ.hold) PZ.holds++;
            PZ.hold = dir; PZ.act_at = B.now; return;
        }
        PZ.stuck_at = 0; PZ.sx = -1;
        if (B.now - PZ.act_at < PZ_GAP_US) return;   /* the D-pad up a while first: Cross alone on the poll */
        char what[16]; snprintf(what, sizeof what, "X%d", P); pz_act(f->sel_pad, what); return;
    }
    const int on = f->slot[F];
    if (on == 6 && f->placed[P]) { pz_act(BENCH_BTN_R, "R"); return; }   /* its piece is on another face: round to it, it comes off there */
    if (on == 6) { pz_act(f->sel_pad, "X"); return; }                 /* the empty face: the piece row */
    if (on != P) { pz_act(f->back_pad, "O"); return; }                /* another piece: off */
    if (pz_turn_d(f->turn[P], f->want_turn[P]) >= 1.0f) { pz_act(BENCH_BTN_SQUARE, "Sq"); PZ.last_turn_at = B.now; return; }
    int done = 0;
    for (int k = 1; k <= 4; k++) done += f->placed[k] && f->at_face[k] == f->want_face[k] && f->slot[f->want_face[k] & 3] == k && pz_turn_d(f->turn[k], f->want_turn[k]) < 1.0f;
    if (done < 4) { pz_act(BENCH_BTN_R, "R"); return; }             /* the next face (088CECAC: R = +1) */
    /* all in place but the game's check runs only when a turn ends (088CDEC8): turn again (3 = a full turn) */
    if (B.now - PZ.last_turn_at > 4000000ull && PZ.retries < 3) { PZ.retries++; pz_act(BENCH_BTN_SQUARE, "Sq*"); PZ.last_turn_at = B.now; }
}
static void st_puzzle(const bench_step *s){
    char line[600];
    bench_flauros f; const int open = bench_flauros_read(&f);
    if (B.sub == 0) { memset(&PZ, 0, sizeof PZ); PZ.sx = -1; PZ.at = B.now; PZ.igc0 = B.igc_seq; B.sub = 1; }
    if (PZ.phase == 0) {   /* the page */
        if (!open) {
            if (B.now - PZ.at > (uint64_t)(s->sec * 1e6f)) { b_anomaly("puzzle_not_open_ms", (long)((B.now - PZ.at) / 1000)); pz_end(s, "not_open"); return; }
            if (!playable()) not_ready_help();
            return;
        }
        size_t o = (size_t)snprintf(line, sizeof line, "BENCH PUZZLE open step=%d name=%s page=%02X swap=%d face=%d mode=%d slots=%d,%d,%d,%d cursor=(%.0f,%.0f) solution=",
                                    B.step, s->name, (unsigned)f.page, f.swap, f.face, f.mode, f.slot[0], f.slot[1], f.slot[2], f.slot[3], (double)f.cx, (double)f.cy);
        for (int k = 1; k <= 4 && o + 24 < sizeof line; k++) o += (size_t)snprintf(line + o, sizeof line - o, "%s%d:f%d/%.0f", k > 1 ? "," : "", k, f.want_face[k], (double)f.want_turn[k]);
        b_emit(line);
        PZ.phase = 1; PZ.at = PZ.act_at = B.now; return;
    }
    if (PZ.phase == 1) {   /* solving */
        if (!open) {   /* closed: solved (1.9 s after the check) or left */
            PZ.hold = 0; PZ.closed = 1; PZ.closed_at = B.now; PZ.phase = 2;
            snprintf(line, sizeof line, "BENCH PUZZLE closed step=%d solved=%d page=%02X ms=%d", B.step, PZ.solved, (unsigned)f.page, (int)((B.now - PZ.at) / 1000u));
            b_emit(line);
            if (!PZ.solved) { b_anomaly("puzzle_closed_unsolved", 0); pz_end(s, "closed_unsolved"); }
            return;
        }
        if (f.solved && !PZ.solved) {
            PZ.solved = 1; PZ.solved_at = B.now;
            snprintf(line, sizeof line, "BENCH PUZZLE solved step=%d ms=%d taps=%d holds=%d face=%d turns=%.0f,%.0f,%.0f,%.0f faces=%d,%d,%d,%d acts=%s", B.step,
                     (int)((B.now - PZ.at) / 1000u), PZ.taps, PZ.holds, f.face, (double)f.turn[1], (double)f.turn[2], (double)f.turn[3], (double)f.turn[4],
                     f.at_face[1], f.at_face[2], f.at_face[3], f.at_face[4], PZ.acts[0] ? PZ.acts : "-");
            b_emit(line);
        }
        if (PZ.solved) { PZ.hold = 0; return; }   /* the page closes itself */
        if (PZ.fail || B.now - PZ.at > PZ_SOLVE_US) { PZ.hold = 0; if (!PZ.fail) b_anomaly("puzzle_unsolved_ms", (long)((B.now - PZ.at) / 1000)); pz_end(s, PZ.fail ? "failed" : "unsolved"); return; }
        if (B.frame_no % 15u == 0) {
            snprintf(line, sizeof line, "PUZZLE FLAUROS face %d %s taps %d  STEP %d/%d", f.face, f.mode ? "row" : "device", PZ.taps, B.step + 1, scen.nsteps);
            bench_status(line);
        }
        if (f.turning || !tap_idle()) { PZ.hold = 0; return; }
        if (PZ.hold) { PZ.hold = 0; pz_decide(&f); return; }   /* steering the cursor: every frame while the D-pad is held */
        if (B.now - PZ.act_at < PZ_GAP_US) return;
        pz_decide(&f);
        return;
    }
    if (PZ.phase == 2) {   /* the game goes on: IGC_29B (startIGC29B from the PuzzleTrigger), then gameplay */
        if (B.igc_seq != PZ.igc0 && !PZ.igc_seen) {
            PZ.igc_seen = 1;
            snprintf(line, sizeof line, "BENCH PUZZLE igc step=%d seq=%d ms_after_close=%d", B.step, B.igc_seq, (int)((B.now - PZ.closed_at) / 1000u));
            b_emit(line);
        }
        if (!playable()) { not_ready_help(); if (B.now - PZ.closed_at > PZ_AFTER_US) pz_end(s, "solved_no_gameplay"); return; }
        if (B.igc_since) return;
        if (PZ.igc_seen || B.now - PZ.closed_at > 20000000ull) pz_end(s, PZ.igc_seen ? "solved" : "solved_no_igc");
    }
}
/* anim7: Game Over after a planned death: the game closes (bench_exit_game); the progress file
 * names the next zone step (in_step=0) so BENCH SCENARIO goes on there. Nothing after it that
 * needs the game: the scenario ends as before (the game-over page stays). */
static void death_exit(void){
    char line[300];
    int z = B.step + 1;
    while (z < scen.nsteps && scen.s[z].kind != ST_ZONE && scen.s[z].kind != ST_END) z++;
    B.death_at = 0;
    if (z >= scen.nsteps || scen.s[z].kind != ST_ZONE) {
        snprintf(line, sizeof line, "BENCH EXIT step=%d none (no zone step after the death: the scenario ends here)", B.step);
        b_emit(line); finish(); return;
    }
    hv_drain();
    rec_close();
    anim_abort("death_exit");
    snprintf(line, sizeof line, "BENCH EXIT step=%d next=%d line=%d reason=death (Game Over; the game closes now, BENCH SCENARIO goes on from step %d)",
             B.step, z, scen.s[z].line, z);
    b_emit(line);
    B.step = z;
    progress_write(0, 0);
    if (B.nograb) { bench_player_nograb(0); B.nograb = 0; }
    B.state = BS_DONE;
    bench_status("BENCH: GAME OVER, THE GAME CLOSES; START IT AGAIN AND RUN BENCH SCENARIO");
    bench_input(0, 0, 128, 128);
    sho_bench_live = 0;
    bench_exit_game();
}

/* ---- anim10: three ways for the last open names ---------------------------------------------
 * data <key> 0|1. anim5 run1 step 89 (IGC_20, TH_1_Cave_D) ended in FATAL write32 0x24 at
 * 08891DB0 (ra 08891DAC): IGC_20's end sends goZoneTH_E_Lobby; TH_E_Lobby's ZoneActivate relay
 * sends relayIGC21A, relayTestIGC21A (-> relayGiveMap, setMotelKeyNotDone, markSaveMap) and only
 * then (field 4) setFloorFirst. markSaveMap: the save point's CMapItem (08890880 -> 08891CFC, its
 * map name +0xB8 empty) asks the current map of the anchors (088910C0 -> 08890FAC: at least two
 * CMapAnchorPoints whose DataTrigger key, field 1, is true, 088903BC); TH_E_Lobby's four anchors
 * (Mp_TheatreR) need floorFirst or floorSecond. Neither key existed: the preset into TH_1_Cave_D
 * clears the save data (088F7014 -> 088F854C), so "Mp_Placeholder" -> 088910FC no map record ->
 * 088913B8 returns 0 -> the write to 0+0x24. In the game the theatre's first entry (TH_1_Lobby:
 * setInitialData -> setFloorData -> setFloorFirst; the stairwells setFloor1/2) sets them long
 * before IGC_20. TH_E_Lobby by its preset worked (anim6 run1 step 61) only because the debug
 * reset defers the map events until ZoneActivate is over (debug_map_activation.c), after
 * setFloorFirst. The scenario writes floorFirst 1 / floorSecond 0 after the Cave_D preset, as
 * TH_1_Lobby's DataTriggers do. Not the paper map: relayGiveMap / MapTrigger giveMapTheatreR runs
 * in the same relay before markSaveMap, and the map record is made by the anchors themselves.
 * IGC_20's StreamFail Skip: relayIGC20 went out while the arrival IGC_19 (Caliban) waited for its
 * stream; IGC_20 waited behind it and failed its stream start (GAMELOG StreamFail Skip -> IGCSkip ->
 * endIGC20). The scenario waits for IGC_19, beats CalibanBoss (duel kill, gauntlets; its death
 * message startFlauros, 7 s, the Flauros piece, PlayerMover) and sends the piece's pickup message
 * pickupFlauros (its CPointTrigger's field 0) -> relayIGC20.
 * duel <T> kill without igc=: the act ends KK_NOIGC_US after the kill.
 * duel Flauros hit down=1: Flauros reacts to a hit (088253E0 -> 08829A60, side by the swing, Back
 * by geometry) when its state lacks flag 0x400 (FallenToGround1, OnGround, LEAVESTUNG, BeenHit*)
 * or while KnockDown: its damage entry 0882D568 passes "react" = KnockDown (vtable +0x7C =
 * 0882D204: E+0x2AA0). KnockDown comes only from damage, 08829D58: health <= 0.85 x 5000
 * (property 0x34; 11 knockdowns = no limit, property 0x38; the first knockdown's damage clamped),
 * stun 25 s (0x36), up again at 0.93 (0x35) on ForceStandUp (every BeenHitGround* has it) or the
 * stun's end: the stung phase (into_Stung, Stung_Loop, out_of_Stung). So every try first hits
 * until KnockDown (KN_MAX_US), then its combo lands on the stung Flauros. */
