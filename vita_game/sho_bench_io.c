/* Bench stand: adapters behind bench/sho_bench_io.h (debug builds with
 * SHO_BENCH=1 only).
 *
 * Each adapter is one game service. Today it is the game's own routine or
 * field, called/read the way the debug menu (debug_host.c, debug.c) and the
 * native monster boundary (monster/monster_io.inc) already do on the device;
 * the guest call sites are the evidence listed per adapter. Later each one is
 * repointed to the native subsystem that owns the service. Nothing outside
 * this file (and the small exports of debug.c it uses) knows a guest
 * address.
 *
 * Context: every adapter runs inside the debug frame hook (entry of the guest
 * frame 088DBFCC, game thread), where the debug menu's own guest calls run.
 * psp_call_guest saves and restores the whole guest CPU state (repo
 * src/hle/hle.c:68-77); the one boundary call that moves r_sp/r_ra
 * (sho_char_place_frame) is wrapped the same way.
 *
 * Guest scratch: the debug menu's arena (psp_sysmem_alloc 0x10000,
 * debug_host.c:163) at +0xC000; the menu uses +0..+0x8000, the story defaults
 * a short name at +0x8000. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#include <malloc.h>
#endif
#include "bench/sho_bench_io.h"
#include "monster/sho_monster_io.h"

/* The native monster boundary lives in a generated batch only while the
 * native monster update is built (SHO_MONSTER_NATIVE, default on): weak, with
 * the same field reads as the fallback where the boundary is a field read. */
#pragma weak sho_player
#pragma weak sho_char_pos
#pragma weak sho_char_fwd
#pragma weak sho_player_read
#pragma weak sho_char_frame_get
#pragma weak sho_char_place_frame
#pragma weak sho_char_visible
/* ptx_native.c (SHO_PTX_NATIVE, SHO_BENCH) */
void sho_ptx_bench_counts(unsigned *sets, unsigned *particles) __attribute__((weak));
/* A/B switches: existing runtime words read on every use (see bench_switch). */
extern uint32_t sho_leaf_on __attribute__((weak));
extern int sho_n1_on __attribute__((weak));
extern int sho_n2_on __attribute__((weak));
extern uint32_t sho_fpu68_on __attribute__((weak));

/* debug.c (SHO_BENCH): the menu's command path and catalogue. */
int sho_bench_debug_command(int command);
void sho_bench_debug_scene(int out[7]);
uint32_t sho_bench_debug_arena(void);
int sho_bench_debug_zone_count(void);
const char *sho_bench_debug_zone(int index, int group);
/* debug.c EXTRA page: zone rows the catalogue does not have (own preset path). */
int sho_bench_debug_extra_count(void);
const char *sho_bench_debug_extra(int z, int group);
int sho_bench_debug_extra_command(int z);
int origins_debug_cheat_state(unsigned k);
extern int origins_movie_active(void);

/* ---- guest addresses (evidence: decomp sho-rea-decomp/seeded/functions/0x<addr>.c) ---- */
#define G_INVENTORY      0x089EF6E0u   /* *: inventory (debug.c:40) */
#define F_GIVE           0x088946F4u   /* (inv, def, inst, no_popup, front) */
#define F_EQUIP          0x08895088u   /* (inv, item): equip (toggles an item already held) */
#define G_PLAYER_CLASS   0x089EEA18u   /* anim9b: the player class, 0 Travis / 1 TravisWithAlessa (089DD44C) */
#define G_REENT          0x089F5D54u   /* *: libc reent, +0x58 rand state (088FD98C) */
#define F_RW_SEED        0x0894FD1Cu   /* RW random table seed (seed) */
#define G_MT_INDEX       0x08CF8060u   /* MT index; < -1 reseeds at 0x1105 (0894F9EC) */
#define F_FLAGS_ROOT     0x088F84F8u   /* () -> root */
#define F_FLAGS_GROUP    0x088F8004u   /* (root, name, create) -> group */
#define F_FLAG_GET       0x088F7E44u   /* (group, key, out byte*) -> found */
#define F_FLAG_SET       0x088F7BB8u   /* (group, key, value byte): DataTrigger 088702D0, preset 088F7014 */
#define G_DATATRIGGERS   0x089EE9BCu   /* *: "DataTriggers" (0884CF58) */
#define F_MSG_SEND       0x0890D978u   /* (record {event, arg}) -> delivered */
#define G_MSG_NULL       0x08D8ACC0u   /* *: the null event (0890E37C) */
#define G_MSG_ZONEPRECACHE 0x08D8B5B0u /* "ZonePreCache" (0888046C); spawners listen at +0x30 (0884D094) */
#define G_MSG_AWARE      0x08D8BC88u   /* "MsgSetAllEnemiesAware" (088A7B5C) */
#define G_MSG_PAUSE      0x08D8B070u   /* "PauseEnemies" */
#define G_MSG_IGCACTIVE  0x08D8B2D0u   /* "IGCActive" (0888E054): playing CIGCTrigger answers 1 */
#define VT_SPAWNER       0x08CFE588u   /* CGenericSpawner at +0x3C (0884D094) */
#define F_SPAWN_QUEUE    0x0884D428u   /* (spawner): 0884CBD0(+0x50, +0x4C, +0x54, +0x58, 0) */
#define VT_RECYCLER      0x08CFE710u   /* CRecyclerSpawner at +0x3C (0884E898; type +0x50, 0884EEE0) */
#define F_RECYCLER_QUEUE 0x0884EB74u   /* (spawner): 0884CBD0(+0x50, +0x4C, 0884EF88, +0x54, 0) -- its own auto spawn (0884EBDC) */
#define F_CHAR_SHOW      0x0883D85Cu   /* (character, clump E+0xEC, on): the spawn update's show (0882A748) */
#define G_SPAWN_QUEUE    0x089EE9B8u   /* *: queued spawns, drained by 0884CD80 */
#define G_AI_LIST        0x089EF660u   /* *: registered enemies, count +0x100 (0888F0C8/0888F108) */
#define G_PLAYER         0x08D8BF54u   /* *: player character (monster_io.inc sho_player) */
/* CEnemyBehaviour: the AI registry also holds other agents (device bench2d,
 * TH_1_BackstageCorridor: 25 entries, ~20 of them not monsters, garbage in the
 * monster fields); a monster is the object whose three vtables are the enemy
 * class's (ai_director.inc:147, monster_native.inc:393) or one of its three
 * subclasses' (their constructors call the CEnemyBehaviour one, 08828B0C, then
 * set their own vtables; the fields read here are the base class's). bench12d:
 * Caliban and CarrionMother are CCalibanBehaviour (char vtable 08CFA418) and
 * were spawned but not listed. */
static const uint32_t vt_enemy[][3] = {   /* E+0x2C, E+0x6C (C+0x3C), E+0x74 */
    { 0x08CFACC8u, 0x08CFAFE0u, 0x08CFAE80u },   /* CEnemyBehaviour    08828B0C */
    { 0x08CFA100u, 0x08CFA418u, 0x08CFA2B8u },   /* CCalibanBehaviour  0881FBB4 (0x2C80) */
    { 0x08CFB360u, 0x08CFB680u, 0x08CFB520u },   /* CFlaurosBehaviour  0882D2C0 (0x2C50) */
    { 0x08CFBFB8u, 0x08CFC2D0u, 0x08CFC170u },   /* CSadDaddyBehaviour 0883C314 (0x2C80) */
};
static int enemy_class(uint32_t e){
    const uint32_t m = psp_read32(e + 0x2Cu), c = psp_read32(e + 0x6Cu), a = psp_read32(e + 0x74u);
    for (unsigned k = 0; k < sizeof vt_enemy / sizeof vt_enemy[0]; k++)
        if (m == vt_enemy[k][0] && c == vt_enemy[k][1] && a == vt_enemy[k][2]) return 1;
    return 0;
}

static int in_ram(uint32_t a, uint32_t n){
    return a >= PSP_RAM_BASE && (uint64_t)a + n <= (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE && psp_mem_ptr(a, n) != NULL;
}
static uint32_t scratch(void){ const uint32_t a = sho_bench_debug_arena(); return a ? a + 0xC000u : 0u; }
static uint32_t put(uint32_t at, const char *s, uint32_t cap){
    uint32_t n = (uint32_t)strlen(s) + 1u;
    if (n > cap) n = cap;
    psp_mem_write_block(at, s, n);
    psp_write8(at + n - 1u, 0);
    return at;
}
static void get_str(uint32_t a, char *out, size_t n){
    size_t i = 0;
    if (in_ram(a, 1)) for (; i + 1 < n && in_ram(a + i, 1); i++) { const char c = (char)psp_read8(a + i); if (c < 32 || c > 126) break; out[i] = c; }
    out[i] = 0;
}

/* ---- platform ---------------------------------------------------------------- */
#ifndef BENCH_IN_DIR   /* host tests point these at a work folder */
#define BENCH_IN_DIR "ux0:data/sho_native/bench"
#endif
#ifndef BENCH_OUT_DIR
#define BENCH_OUT_DIR "ux0:data/sho_native/run"
#endif
uint64_t bench_now_us(void){ return sceKernelGetProcessTimeWide(); }
const char *bench_in_dir(void){ return BENCH_IN_DIR; }
const char *bench_out_dir(void){
    static int made;
    if (!made) { sceIoMkdir(BENCH_OUT_DIR, 0777); made = 1; }
    return BENCH_OUT_DIR;
}
void bench_log_line(const char *line){ fprintf(stderr, "%s\n", line); }

/* ---- scene ------------------------------------------------------------------------ */
/* "IGCActive" (registered 0888E054 with a bool* argument): every CIGCTrigger
 * listens, and one that is playing (+0x58) sets the record's second word to 1
 * (handler before 0888E694; the game queries it the same way in its player
 * handler and in 08889xxx: record {event, 0}, send, read word 1). 0 without a
 * trigger in the zone. */
static int igc_active(void){
    const uint32_t event = psp_read32(G_MSG_IGCACTIVE), s = scratch();
    if (!s || event == psp_read32(G_MSG_NULL) || !in_ram(event, 56) || !psp_read32(event)) return 0;
    psp_write32(s + 0x88u, event); psp_write32(s + 0x8Cu, 0);
    const uint32_t args[] = { s + 0x88u };
    psp_call_guest(F_MSG_SEND, args, 1);
    return psp_read32(s + 0x8Cu) != 0;
}
void bench_scene_read(bench_scene *s){
    int v[7]; sho_bench_debug_scene(v);
    s->ready = v[0]; s->busy = v[1]; s->loading = v[2]; s->cutscene = v[3]; s->menu = v[4]; s->autorun = v[5]; s->flow = (uint32_t)v[6];
    s->fmv = s->cutscene && origins_movie_active();   /* else the active camera is CIGCCamera (debug.c run_camera class 7) */
    /* bench6d: IntroRoad's in-engine cutscene ran under another camera class, so
     * the camera test alone missed it and the look turned the player inside it.
     * Ask the game as it asks itself (08837xxx, 0888xxxx: IGCActive). */
    s->igc = !s->loading && igc_active();
    if (s->igc && !s->fmv) s->cutscene = 1;
}

/* ---- zones -------------------------------------------------------------------------- */
/* Catalogue entries first, then the EXTRA page's zone rows (debug.c). */
int bench_zone_count(void){ return sho_bench_debug_zone_count() + sho_bench_debug_extra_count(); }
static const char *zone_field(int i, int group){
    const int c = sho_bench_debug_zone_count();
    if (i < 0 || i >= bench_zone_count()) return "-";
    return i < c ? sho_bench_debug_zone(i, group) : sho_bench_debug_extra(i - c, group);
}
const char *bench_zone_name(int i){ return zone_field(i, 0); }
const char *bench_zone_group(int i){ return zone_field(i, 1); }
int bench_zone_find(const char *zone, const char *group){
    const size_t g = group ? strlen(group) : 0;
    for (int i = 0; i < bench_zone_count(); i++)
        if (!strcmp(zone_field(i, 0), zone) && (!g || !strncmp(zone_field(i, 1), group, g))) return i;
    return -1;
}
/* The menu's command 100+index with the boot preset (debug_host.c:312-336:
 * 088F7014 entry {+4 zone, +8 filter, +16 DATA pointers, +20 count}); an
 * EXTRA row through the same routine on the EXTRA page's path. */
int bench_zone_enter(int index){
    const int c = sho_bench_debug_zone_count();
    if (index < 0 || index >= bench_zone_count()) return 0;
    return index < c ? sho_bench_debug_command(100 + index) : sho_bench_debug_extra_command(index - c);
}

/* Zone manager 089EF088 +12 -> active zone, +140 -> its name (debug.c game_debug_location). */
#define G_ZONE_MANAGER   0x089EF088u
void bench_zone_active(char *out, int n){
    out[0] = 0;
    const uint32_t m = psp_read32(G_ZONE_MANAGER);
    if (!in_ram(m, 200)) return;
    const uint32_t z = psp_read32(m + 12u);
    if (!in_ram(z, 160)) return;
    get_str(psp_read32(z + 140u), out, (size_t)n);
}

/* ---- memory and the stop ------------------------------------------------------------ */
void psp_unimplemented(uint32_t at, const char *what);   /* host.c: game_fatal, FATAL FIRST */
void bench_heap_read(bench_heap *h){
    h->used = h->free_in_heap = h->free_user = -1;
#ifdef __vita__   /* host tests: unknown */
    const struct mallinfo mi = mallinfo();
    h->used = (long)mi.uordblks; h->free_in_heap = (long)mi.fordblks;
    SceKernelFreeMemorySizeInfo m; memset(&m, 0, sizeof m); m.size = sizeof m;
    if (!sceKernelGetFreeMemorySize(&m)) h->free_user = (long)m.size_user;
#endif
}
void bench_fatal(const char *why){
    char line[200]; snprintf(line, sizeof line, "BENCH FATAL %s", why); bench_log_line(line);
    psp_unimplemented(0, why);
}

/* ---- cheats ----------------------------------------------------------------------- */
int bench_cheat_get(int record){ return record < 0 ? -1 : origins_debug_cheat_state((unsigned)record); }
/* The menu's command 10+record: the cheat record's own message (debug_host.c:184-199, 308-311). */
int bench_cheat_toggle(int record){ return record >= 0 && record < 10 && sho_bench_debug_command(10 + record); }

/* ---- random generators ------------------------------------------------------- */
void bench_seed(uint32_t seed){
    const uint32_t reent = psp_read32(G_REENT);
    if (in_ram(reent + 0x58u, 4)) psp_write32(reent + 0x58u, seed);   /* srand: 088FD98C's state word */
    const uint32_t args[] = { seed };
    psp_call_guest(F_RW_SEED, args, 1);                                /* RW: fills its table from the seed */
    if (in_ram(G_MT_INDEX, 4)) psp_write32(G_MT_INDEX, 0xFFFFFFFEu);   /* MT: reseed at its fixed 0x1105 on next use */
}
uint32_t bench_rand_state(void){
    const uint32_t reent = psp_read32(G_REENT);
    return in_ram(reent + 0x58u, 4) ? psp_read32(reent + 0x58u) : 0u;
}

/* ---- inventory ------------------------------------------------------------------ */
int bench_give(const char *item, int front){
    const uint32_t inv = psp_read32(G_INVENTORY), s = scratch();
    if (!in_ram(inv, 0xA4) || !s) return 0;
    const uint32_t name = put(s, item, 0x40u);
    const uint32_t args[] = { inv, name, name, 1u, front ? 1u : 0u };
    psp_call_guest(F_GIVE, args, 5);
    return 1;
}
/* 08894074: six lists {count, head, tail} at inv+0x0C..+0x48, nodes {item,
 * next, prev}, item name at +0, count at +0x58 (088943E8). */
static uint32_t find_item(uint32_t inv, const char *item){
    static const uint32_t lists[] = { 0x0Cu, 0x18u, 0x24u, 0x30u, 0x3Cu, 0x48u };
    for (unsigned l = 0; l < sizeof lists / sizeof lists[0]; l++) {
        uint32_t node = psp_read32(inv + lists[l] + 4u);
        for (int guard = 0; node && guard < 256 && in_ram(node, 12); guard++) {
            const uint32_t it = psp_read32(node);
            if (in_ram(it, 0x6C)) { char n[40]; get_str(it, n, sizeof n); if (!strcmp(n, item)) return it; }
            node = psp_read32(node + 4u);
        }
    }
    return 0;
}
int bench_item_count(const char *item){
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return -1;
    const uint32_t it = find_item(inv, item);
    return it ? (int)psp_read32(it + 0x58u) : -1;
}
int bench_item_set_count(const char *item, int count){
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return 0;
    const uint32_t it = find_item(inv, item);
    if (!it) return 0;
    psp_write32(it + 0x58u, (uint32_t)count);
    return 1;
}
/* anim8: a gun's loaded rounds. 088958B0 (the reload, called by the player's PlayerReload clip
 * event, 08838E08) moves min(+0x60 - +0x64, the ammo item's +0x58) into the gun's +0x64; the
 * player's tick 088379D4 sets HasBullets = (held item +0x50 == 3 && +0x64 > 0). */
int bench_item_rounds(const char *item, int *magazine){
    if (magazine) *magazine = -1;
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return -1;
    const uint32_t it = find_item(inv, item);
    if (!it || !in_ram(it, 0x6C) || psp_read32(it + 0x50u) != 3u) return -1;
    if (magazine) *magazine = (int)psp_read32(it + 0x60u);
    return (int)psp_read32(it + 0x64u);
}
/* 08895088 (inv, item): the equip. inv+0x54 the equipped item, +0x58 the
 * previous, +0x5C last firearm, +0x60 last melee weapon (item +0x50: 3
 * gun, 2 melee: the rec C4_INV rows of full1, 088958B0 reloads category 3); ends with MsgItemEquipped, whose player handler takes the
 * weapon in hand (pseudocode 35389). The same item again un-equips it, so it
 * is only called when the item is not held. */
int bench_equip(const char *item){
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return 0;
    const uint32_t it = find_item(inv, item);
    if (!it) return 0;
    if (psp_read32(inv + 0x54u) == it) return 1;
    const uint32_t args[] = { inv, it };
    psp_call_guest(F_EQUIP, args, 2);
    return psp_read32(inv + 0x54u) == it;
}
/* anim9b: the player class DAT_089EEA18 (names 089DD44C: 0 "Travis", 1 "TravisWithAlessa").
 * 08895088 refuses every item while it is 1 (returns 0, inv+0x54 unchanged; the carry-Alessa
 * player has no weapon). Only the player spawner writes it: 0884DFAC (its spawn, iMsgFrameStart
 * after RespawnPlayer/FindPlayerSpawners) and 0884E1B4 (FindPlayerSpawners) store the spawner's
 * own class (+0x50) when its flag +0x54 is set, else 0883AABC, which reads PlayerData "Class"
 * (key 0 of 089DD598) and leaves the word unchanged when the key is absent; nothing writes that
 * key (the PlayerData writers 08832878/08832EC8/088D7C88 use keys 1..0xE), so after a zone whose
 * spawner named TravisWithAlessa (DH_2_Shrine) the word stays 1 in every later zone while the
 * spawn itself (0884DF08 with no class -> 0883AB48 -> 0) makes a CPlayerBehaviour.Travis.
 * anim9 run1 step 20: equip_failed in MO_1_Kitchen after DH_2_Shrine. */
int bench_player_class(void){ return (int)psp_read32(G_PLAYER_CLASS); }
void bench_player_class_set(int cls){ psp_write32(G_PLAYER_CLASS, (uint32_t)cls); }
/* anim9b: an item's category (+0x50: 2 melee, 3 gun, 5 key-like), type (+0x54: 0x11 Fists,
 * 0x10 LonelyMoonGauntlets) and damage factor (+0x5C: the definition's property 0x11, copied
 * by 088944A8; 0882F850 multiplies the state's damage window by it for the item in inv+0x54).
 * item NULL = the equipped one: 0 with empty hands (cat/type -1, dmg 1.0: 0882F850's default). */
int bench_item_info(const char *item, int *cat, int *type, float *dmg){
    *cat = *type = -1; *dmg = 1.0f;
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return 0;
    const uint32_t it = item ? find_item(inv, item) : psp_read32(inv + 0x54u);
    if (!it || !in_ram(it, 0x6C)) return 0;
    *cat = (int)psp_read32(it + 0x50u); *type = (int)psp_read32(it + 0x54u);
    const uint32_t d = psp_read32(it + 0x5Cu); memcpy(dmg, &d, 4);
    return 1;
}
/* anim5: 08895088 with no item (pseudocode: item 0 -> inv+0x58 = the held one, inv+0x54 = 0). */
int bench_unequip(void){
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return 0;
    if (!psp_read32(inv + 0x54u)) return 1;
    const uint32_t args[] = { inv, 0u };
    psp_call_guest(F_EQUIP, args, 2);
    return psp_read32(inv + 0x54u) == 0u;
}
void bench_equipped(char *out, int n){
    out[0] = 0;
    const uint32_t inv = psp_read32(G_INVENTORY);
    if (!in_ram(inv, 0xA4)) return;
    const uint32_t it = psp_read32(inv + 0x54u);
    if (in_ram(it, 0x6C)) get_str(it, out, (size_t)n);
}

/* ---- story flags ---------------------------------------------------------------- */
int bench_flag_get(const char *name){
    const uint32_t s = scratch();
    if (!s) return -1;
    const uint32_t root = psp_call_guest(F_FLAGS_ROOT, NULL, 0);
    if (!root) return -1;
    const uint32_t gargs[] = { root, psp_read32(G_DATATRIGGERS), 0u };
    const uint32_t group = psp_call_guest(F_FLAGS_GROUP, gargs, 3);
    if (!group) return -1;
    const uint32_t key = put(s + 0x40u, name, 0x40u), out = s + 0xA0u;
    psp_write8(out, 0);
    const uint32_t args[] = { group, key, out };
    return psp_call_guest(F_FLAG_GET, args, 3) ? psp_read8(out) != 0 : -1;
}

/* anim10: as the DataTrigger object's handler 088702D0 does (the group made if missing) */
int bench_flag_set(const char *name, int value){
    const uint32_t s = scratch();
    if (!s || !name[0]) return -1;
    const uint32_t root = psp_call_guest(F_FLAGS_ROOT, NULL, 0);
    if (!root) return -1;
    const uint32_t gargs[] = { root, psp_read32(G_DATATRIGGERS), 1u };
    const uint32_t group = psp_call_guest(F_FLAGS_GROUP, gargs, 3);
    if (!group) return -1;
    const uint32_t key = put(s + 0x40u, name, 0x40u);
    const uint32_t args[] = { group, key, value ? 1u : 0u };
    psp_call_guest(F_FLAG_SET, args, 3);
    return 1;
}

/* ---- messages ------------------------------------------------------------------- */
/* The sender as the cheat path and the monster boundary use it
 * (debug_host.c:196-197, monster_io.inc:181-186): record {event, arg}. */
int bench_send(const char *name){
    uint32_t slot = 0;
    if (!strcmp(name, "aware")) slot = G_MSG_AWARE;
    else if (!strcmp(name, "pause_enemies")) slot = G_MSG_PAUSE;
    if (!slot) return -1;
    const uint32_t event = psp_read32(slot), s = scratch();
    if (!s || event == psp_read32(G_MSG_NULL) || !in_ram(event, 56) || !psp_read32(event)) return 0;
    psp_write32(s + 0x80u, event); psp_write32(s + 0x84u, 0);
    const uint32_t args[] = { s + 0x80u };
    return psp_call_guest(F_MSG_SEND, args, 1) != 0;
}
/* Any message by its name, as zone objects bind theirs (a message slot {event,
 * short, short}: 0890D810 clears it, 0890DC9C(slot, name, 0) binds the named
 * event -- found in the hash table 089F67FC or created -- 0890E054 releases it
 * and frees an event nobody listens to). Record {event, 0} through the sender.
 * 1 = delivered, 0 = nobody listens (not in this zone / object filtered out). */
#define F_SLOT_INIT     0x0890D810u
#define F_SLOT_BIND     0x0890DC9Cu
#define F_SLOT_RELEASE  0x0890E054u
int bench_message(const char *name){
    const uint32_t s = scratch();
    if (!s || !name[0]) return 0;
    const uint32_t slot = s + 0x90u, rec = s + 0x98u, str = put(s + 0x100u, name, 0x40u);
    uint32_t a1[] = { slot };
    psp_call_guest(F_SLOT_INIT, a1, 1);
    const uint32_t a2[] = { slot, str, 0u };
    psp_call_guest(F_SLOT_BIND, a2, 3);
    const uint32_t event = psp_read32(slot);
    int sent = 0;
    if (event != psp_read32(G_MSG_NULL) && in_ram(event, 56) && psp_read32(event)) {
        psp_write32(rec, event); psp_write32(rec + 4u, 0);
        const uint32_t a3[] = { rec };
        sent = psp_call_guest(F_MSG_SEND, a3, 1) != 0;
    }
    psp_call_guest(F_SLOT_RELEASE, a1, 1);
    return sent;
}

/* ---- spawners and enemies -------------------------------------------------------- */
/* Every CGenericSpawner and CRecyclerSpawner listens to ZonePreCache with its
 * +0x30 part (0884D094 / 0884E898: 0890E37C(this+0x30, &ZonePreCache)) and
 * precaches its type on it (0884D2DC / 0884EE18 -> 0890D070(type)); the
 * event's listener nodes are {next, prev, listener, refs, priority}
 * (0890E1D8, 0890D978). Both keep the type string at +0x50. */
int bench_spawners(bench_spawner *out, int max){
    const uint32_t event = psp_read32(G_MSG_ZONEPRECACHE);
    if (event == psp_read32(G_MSG_NULL) || !in_ram(event, 56)) return 0;
    int n = 0;
    uint32_t node = psp_read32(event);
    for (int guard = 0; node && guard < 1024 && n < max && in_ram(node, 20); guard++) {
        const uint32_t sp = psp_read32(node + 8u) - 0x30u;
        const uint32_t vt = in_ram(sp, 0x68) ? psp_read32(sp + 0x3Cu) : 0u;
        if (vt == VT_SPAWNER || vt == VT_RECYCLER) {
            out[n].id = sp;
            out[n].recycler = vt == VT_RECYCLER;
            get_str(psp_read32(sp + 0x50u), out[n].type, sizeof out[n].type);
            if (!out[n].type[0]) snprintf(out[n].type, sizeof out[n].type, "unnamed");
            n++;
        }
        node = psp_read32(node);
    }
    return n;
}
/* 0884D428 / 0884EB74 are the spawners' own queue calls; 0884CD80 creates the
 * queued objects in the active zone (0887E264 -> 0890CFE0 -> 08912738, which
 * loads the object from the spawner's data +0x4C: the designer's placement).
 * A recycler's queue also hands the new monster to the recycler (0884EF88:
 * spawner +0x64), which removes it again once the player is far from it. */
int bench_spawn(uint32_t id){
    if (!in_ram(id, 0x68) || !psp_read32(id + 0x50u)) return 0;
    const uint32_t vt = psp_read32(id + 0x3Cu);
    if (vt != VT_SPAWNER && vt != VT_RECYCLER) return 0;
    const uint32_t args[] = { id };
    psp_call_guest(vt == VT_SPAWNER ? F_SPAWN_QUEUE : F_RECYCLER_QUEUE, args, 1);
    return 1;
}
int bench_spawn_pending(void){
    int n = 0;
    for (uint32_t q = psp_read32(G_SPAWN_QUEUE); q && n < 256 && in_ram(q, 24); q = psp_read32(q)) n++;
    return n;
}
static sho_v3 char_pos(uint32_t chr){
    if (sho_char_pos) return sho_char_pos(chr);
    const uint32_t f = psp_read32(chr + 0x38u);
    sho_v3 v = { 0, 0, 0 };
    if (in_ram(f, 0x50)) { v.x = psp_read_f32(f + 0x40u); v.y = psp_read_f32(f + 0x44u); v.z = psp_read_f32(f + 0x48u); }
    return v;
}
/* The AI's registry (sho_ai_register/unregister: 0888EAAC/0888EEE8 over
 * *089EF660, entries +0, count +0x100): a monster joins when it spawns and
 * leaves when it dies (monster_native.inc). Monster E, character E+0x30, life
 * state C+0xEA4 (2 = alive), health E+0xB9C. Only CEnemyBehaviour objects
 * and its subclasses (Caliban, Flauros, SadDaddy: vt_enemy) count; Momma and
 * Butcher are plain CEnemyBehaviour. */
void bench_enemies_set_health(float hp){   /* vrw163: the effects bench, "immortal on" */
    const uint32_t l = psp_read32(G_AI_LIST);
    if (!in_ram(l, 0x104)) return;
    uint32_t n = psp_read32(l + 0x100u);
    if (n > 64u) n = 64u;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t e = psp_read32(l + 4u * i), c = e + 0x30u;
        if (!in_ram(e, 0x2C50) || !in_ram(psp_read32(c + 0x38u), 0x50) || !enemy_class(e)) continue;
        psp_write_f32(e + 0xB9Cu, hp);
    }
}
int bench_enemies(bench_enemy *out, int max){
    const uint32_t l = psp_read32(G_AI_LIST);
    if (!in_ram(l, 0x104)) return 0;
    uint32_t n = psp_read32(l + 0x100u);
    if (n > 64u) n = 64u;
    int k = 0;
    for (uint32_t i = 0; i < n && k < max; i++) {
        const uint32_t e = psp_read32(l + 4u * i), c = e + 0x30u;
        if (!in_ram(e, 0x2C50) || !in_ram(psp_read32(c + 0x38u), 0x50)) continue;
        if (!enemy_class(e)) continue;
        const sho_v3 p = char_pos(c);
        out[k].id = e; out[k].x = p.x; out[k].y = p.y; out[k].z = p.z;
        out[k].health = psp_read_f32(e + 0xB9Cu);
        out[k].life = (int)psp_read32(c + 0xEA4u);
        out[k].alive = out[k].life == 2;
        out[k].alert = (int)psp_read32(e + 0x2764u);     /* monster_native.inc:335 */
        out[k].hidden = psp_read8(e + 0x2C3Cu) != 0;     /* spawn keeps the body hidden (monster_native.inc:179) */
        k++;
    }
    return k;
}
int bench_enemy_place(uint32_t id, float x, float y, float z){
    if (!sho_char_place_frame || !sho_char_frame_get) return -1;
    const uint32_t c = id + 0x30u;
    if (!in_ram(id, 0x2C50) || !in_ram(psp_read32(c + 0x38u), 0x50)) return 0;
    sho_frame f; sho_char_frame_get(c, &f);
    f.pos.x = x; f.pos.y = y; f.pos.z = z;
    const psp_cpu_state saved = psp_cpu;   /* the boundary call moves r_sp and r_ra (monster_io.inc:22-31) */
    sho_char_place_frame(c, &f);
    psp_cpu = saved;
    const sho_v3 p = char_pos(c);
    const float dx = p.x - x, dy = p.y - y, dz = p.z - z;
    return dx * dx + dy * dy + dz * dz < 0.25f;
}
/* E+0x2C3C: set from the spawner data (CGenericSpawner field 3 != 0, the
 * enemy's data reader before 0882BA8C, pseudocode 28225-28228, which hides
 * the clump E+0xEC); the spawn update 0882A748 shows the body only when it is
 * clear (pseudocode 27490, monster_native.inc mon_update_spawn). The show is
 * that same call. The byte stays as the data set it. */
int bench_enemy_show(uint32_t id){
    if (!in_ram(id, 0x2C50) || !enemy_class(id) || !psp_read8(id + 0x2C3Cu)) return 0;
    const uint32_t c = id + 0x30u, clump = psp_read32(id + 0xECu);
    if (!clump) return 0;
    if (sho_char_visible) {
        const psp_cpu_state saved = psp_cpu;   /* the boundary call moves r_sp and r_ra (monster_io.inc:117-129) */
        sho_char_visible(c, clump, 1);
        psp_cpu = saved;
    } else {
        const uint32_t args[] = { c, clump, 1u };
        psp_call_guest(F_CHAR_SHOW, args, 3);
    }
    return 1;
}

/* ---- player ------------------------------------------------------------------------ */
void bench_player_read(bench_player *p){
    memset(p, 0, sizeof *p);
    const uint32_t c = sho_player ? sho_player() : psp_read32(G_PLAYER);
    if (!in_ram(c, 0x1900) || !in_ram(psp_read32(c + 0x38u), 0x50)) return;
    const sho_v3 pos = char_pos(c);
    p->valid = 1; p->x = pos.x; p->y = pos.y; p->z = pos.z;
    if (sho_char_fwd) { const sho_v3 f = sho_char_fwd(c); p->fx = f.x; p->fz = f.z; }
    else { const uint32_t f = psp_read32(c + 0x38u); p->fx = psp_read_f32(f + 0x30u); p->fz = psp_read_f32(f + 0x38u); }
    if (sho_player_read) { const sho_player_info i = sho_player_read(c); p->health = i.health; p->torch_on = i.torch_on; }
    else { p->health = psp_read_f32(c + 0xB6Cu); p->torch_on = psp_read8(c + 0x188Fu) && !psp_read8(c + 0x1890u); }
}
/* Player C+0xEB5: set by the animation event "teleportOUT", cleared by
 * "teleportIN" and by the character constructor (pseudocode 24193-24197,
 * 23162). The grab target test 08828168 refuses a target with it set, the
 * damage entry skips it (pseudocode 25527, 23956). Invincibility is the
 * neighbour C+0xEB4 (CheatMsg_Invincibility, pseudocode 35559) and does not
 * stop grabs. */
int bench_player_nograb(int on){
    const uint32_t c = sho_player ? sho_player() : psp_read32(G_PLAYER);
    if (!in_ram(c, 0x1900)) return 0;
    psp_write8(c + 0xEB5u, on ? 1u : 0u);
    return 1;
}
/* Same placement as bench_enemy_place, with new axes: at = (fx,0,fz), right =
 * (fz,0,-fx) as the character controller builds them (charctl_native.inc
 * cc_side), up = y. */
/* P0b (2026-11-19): bench_player_face with a new position too (pos NULL: where he stands) */
static int player_frame(const float *pos, float fx, float fz);
int bench_player_face(float fx, float fz){ return player_frame(NULL, fx, fz); }
int bench_player_place(float x, float y, float z, float fx, float fz){ const float p[3] = { x, y, z }; return player_frame(p, fx, fz); }
static int player_frame(const float *pos, float fx, float fz){
    if (!sho_char_place_frame || !sho_char_frame_get) return -1;
    const uint32_t c = sho_player ? sho_player() : psp_read32(G_PLAYER);
    if (!in_ram(c, 0x1900) || !in_ram(psp_read32(c + 0x38u), 0x50)) return 0;
    const float l = fx * fx + fz * fz;
    if (l < 1e-6f) return 0;
    float r = l > 1.0f ? l : 1.0f;
    for (int k = 0; k < 16; k++) r = 0.5f * (r + l / r);
    fx /= r; fz /= r;
    sho_frame f; sho_char_frame_get(c, &f);
    f.at.x = fx; f.at.y = 0.0f; f.at.z = fz;
    f.right.x = fz; f.right.y = 0.0f; f.right.z = -fx;
    f.up.x = 0.0f; f.up.y = 1.0f; f.up.z = 0.0f;
    if (pos) { f.pos.x = pos[0]; f.pos.y = pos[1]; f.pos.z = pos[2]; }
    const psp_cpu_state saved = psp_cpu;   /* the boundary call moves r_sp and r_ra (monster_io.inc:22-31) */
    sho_char_place_frame(c, &f);
    psp_cpu = saved;
    bench_player p; bench_player_read(&p);
    if (pos) { const float dx = p.x - pos[0], dz = p.z - pos[2]; if (dx * dx + dz * dz > 0.25f) return 0; }
    return p.fx * fx + p.fz * fz > 0.9f;
}

int bench_enemy_face(uint32_t id, float fx, float fz){
    if (!sho_char_place_frame || !sho_char_frame_get) return -1;
    const uint32_t c = id + 0x30u;
    if (!in_ram(id, 0x2C50) || !enemy_class(id) || !in_ram(psp_read32(c + 0x38u), 0x50)) return 0;
    const float l = fx * fx + fz * fz;
    if (l < 1e-6f) return 0;
    float r = l > 1.0f ? l : 1.0f;
    for (int k = 0; k < 16; k++) r = 0.5f * (r + l / r);
    fx /= r; fz /= r;
    sho_frame f; sho_char_frame_get(c, &f);
    f.at.x = fx; f.at.y = 0.0f; f.at.z = fz;
    f.right.x = fz; f.right.y = 0.0f; f.right.z = -fx;
    f.up.x = 0.0f; f.up.y = 1.0f; f.up.z = 0.0f;
    const psp_cpu_state saved = psp_cpu;
    sho_char_place_frame(c, &f);
    psp_cpu = saved;
    return 1;
}

/* ---- animation coverage (anim1) ------------------------------------------------------- */
/* 08821520 (C, state name): 088A5898 finds the state by name hash (graph
 * +0x808) and name, 088A5680 makes it current (+0x80C, time 0, events
 * cleared), entry parameters cleared, the state's clip played through
 * 08820928 -- the game's own "go to state" (death 0882ED6C, spawn 0882A748).
 * 0882FDE0: the player's, which first ends a grab (+0x1A94). 08804B54 (C,
 * clip, loop, ...): the main layer's immediate play (C+0x170, clip pointer
 * C+0x168); 08805BFC (C, clip, loop): the sub layer's (C+0x178, +0x255 on). */
#define F_GOTO_STATE      0x08821520u
#define F_PLAYER_GOTO     0x0882FDE0u
#define F_PLAY_MAIN       0x08804B54u
#define F_PLAY_SUB        0x08805BFCu
uint32_t sho_bench_anim_hold;   /* C whose graph update 088276E0 is skipped (sho_rec_sim.c wraps it, SHO_BENCH_REC) */
static uint32_t who_chr(uint32_t who){
    uint32_t c;
    if (who == BENCH_WHO_PLAYER) c = sho_player ? sho_player() : psp_read32(G_PLAYER);
    else { if (!in_ram(who, 0x2C50) || !enemy_class(who)) return 0; c = who + 0x30u; }
    if (!in_ram(c, 0xEA8) || !in_ram(psp_read32(c + 0x38u), 0x50)) return 0;
    const uint32_t def = psp_read32(c + 0x2B8u + 0x804u);
    if (!in_ram(def, 12)) return 0;
    return c;
}
void bench_anim_read(uint32_t who, bench_anim *a){
    memset(a, 0, sizeof *a); a->main_clip = a->sub_clip = -1;
    const uint32_t c = who_chr(who);
    if (!c) return;
    const uint32_t def = psp_read32(c + 0x2B8u + 0x804u);
    a->valid = 1; a->clips = (int)psp_read32(c + 0xD8u); a->states = (int)psp_read32(def);
    a->state = (int)psp_read32(c + 0x2B8u + 0x80Cu);
    a->main_clip = (int)psp_read32(c + 0x170u);
    a->sub_clip = psp_read8(c + 0x255u) ? (int)psp_read32(c + 0x178u) : -1;
    const uint32_t ip = psp_read32(c + 0x168u);
    a->clip_time = in_ram(ip, 8) ? psp_read_f32(ip + 4u) : 0.0f;
    a->held = sho_bench_anim_hold == c;
}
int bench_anim_state_name(uint32_t who, int i, char *out, int n){
    out[0] = 0;
    const uint32_t c = who_chr(who);
    if (!c) return 0;
    const uint32_t def = psp_read32(c + 0x2B8u + 0x804u);
    if (i < 0 || (uint32_t)i >= psp_read32(def)) return 0;
    get_str(psp_read32(def + 8u) + 0x98u * (uint32_t)i + 4u, out, (size_t)n);
    return out[0] != 0;
}
int bench_anim_clip(uint32_t who, int i, char *out, int n, int *sub, float *len){
    out[0] = 0; *sub = 0; *len = 0.0f;
    const uint32_t c = who_chr(who);
    if (!c || i < 0 || (uint32_t)i >= psp_read32(c + 0xD8u)) return 0;
    const uint32_t e = psp_read32(c + 0xCCu) + 0x60u * (uint32_t)i, clip = psp_read32(e + 0x24u);
    if (!in_ram(e, 0x60)) return 0;
    get_str(e, out, (size_t)(n < 33 ? n : 33));
    *sub = psp_read8(e + 0x5Cu) != 0;
    *len = in_ram(clip, 16) ? psp_read_f32(clip + 0xCu) : 0.0f;
    return 1;
}
int bench_anim_force_state(uint32_t who, int i){
    const uint32_t c = who_chr(who);
    if (!c) return 0;
    const uint32_t g = c + 0x2B8u, def = psp_read32(g + 0x804u);
    if (i < 0 || (uint32_t)i >= psp_read32(def)) return 0;
    const uint32_t args[] = { c, psp_read32(def + 8u) + 0x98u * (uint32_t)i + 4u };
    psp_call_guest(who == BENCH_WHO_PLAYER ? F_PLAYER_GOTO : F_GOTO_STATE, args, 2);
    return (int)psp_read32(g + 0x80Cu) == i;
}
/* ---- anim3: may a state be forced here (see the header) --------------------------------
 * anim1 died at FinishMoveJunction (GrabCameraStart: CamMsgTnfStart with a NULL
 * camera Setup, listener 0884488C reads Setup+0x2C), anim2 at DecideWhatToDo and
 * Reload with bare hands (pc 08912334 in 08912318 called from 0890CF58 with the
 * type 08914DA4 could not load: Snd.Empty / Snd.Reload of 08838E08 pass the held
 * item *(inventory+0x54) = NULL to 08893820 -> 08893698 "CInventoryItemDef.%s").
 * Both are a state forced outside the context its graph enters it in. */
#define C_TARGET 0x1478u
#define A_MAX_ST 512
#define A_MAX_TR 2048
static const char *const ctx_param[] = { "HeldWeaponClass", "HasBullets", "HasAmmo", "EnableFinishingMove",
                                          "StruggleWon", "StruggleLost", "ProgressState", "FailState" };
static const char *const ev_partner[] = { "GrabCameraStart", "SyncGrabPositions", "SetGrabSyncStage", "CancelGrab",
                                          "SetTNFButtonPrompt", "EnableTNFDisplay" };
static const char *const ev_gun[] = { "FireGun", "Snd.Fire", "Snd.Reload", "Snd.Empty" };
/* Handlers read: they touch the character itself, flags, messages carrying values,
 * or check their pointer first (DamageEnemyTarget: target; ThrowWeapon, PlayerReload:
 * held item; WpnSwapNow: pending swap); SetAngle and GrabCameraStop have no handler. */
static const char *const ev_safe[] = { "SetSlowMo", "SetZoom", "SetTnfAngle", "SetTnfBias", "SetTnfZoom", "CameraShake",
    "IncrementAnger", "ResetAnger", "EnableEntCollision", "GrabCameraEnd", "GrabEnd", "GrabCameraStop", "SyncVEToEntity",
    "DisconnectSFX", "KillSfx", "teleportOUT", "teleportIN", "SetStateMode", "GiveDamageNoFlinch", "FootStep", "DoPickup",
    "DamageEnemyTarget", "ThrowWeapon", "PlayerReload", "WpnSwapNow", "SwitchWeapon", "ReduceStamina", "CancelBlock",
    "GroundFlinchOn", "GroundFlinchOff", "ForceStandUp", "EnableAttack", "StartFireRain", "StopFireRain", "VomitAttack",
    "SetAngle" };
static int in_list(const char *s, const char *const *l, unsigned n){ for (unsigned k = 0; k < n; k++) if (!strcmp(s, l[k])) return 1; return 0; }
#define IN_LIST(s, l) in_list((s), (l), (unsigned)(sizeof (l) / sizeof (l)[0]))
/* Graph parameter `name` (20 characters at most): slot type (1, 2 int, 3 float) and value. 0 = none. */
static int a_param(uint32_t g, const char *name, int *type, uint32_t *raw){
    for (uint32_t k = 0; k < 64u; k++) {
        const uint32_t sl = g + 0x20u * k;
        char nm[24]; get_str(sl + 8u, nm, 21);
        if (nm[0] && !strncmp(nm, name, 20)) { *type = (int)psp_read32(sl); *raw = psp_read32(sl + 4u); return 1; }
    }
    return 0;
}
/* 089D8F90 (int) / 089D9038 (float): parameter p, condition op with value(s) v, v2. */
static int a_cmp(unsigned op, double p, double v, double v2){
    switch (op) {
    case 0x3E3Cu: return v <= p && p <= v2;   /* "<>" */
    case 0x3D3Eu: return v <= p;              /* ">=" */
    case 0x3D3Du: return p == v;              /* "==" */
    case 0x3D3Cu: return p <= v;              /* "<=" */
    case 0x3D21u: return p != v;              /* "!=" */
    case 0x003Eu: return v < p;               /* ">"  */
    case 0x003Cu: return p < v;               /* "<"  */
    default: return 0;
    }
}
static const char *a_opname(unsigned op){
    switch (op) {
    case 0x3E3Cu: return "<>"; case 0x3D3Eu: return ">="; case 0x3D3Du: return "=="; case 0x3D3Cu: return "<=";
    case 0x3D21u: return "!="; case 0x003Eu: return ">"; case 0x003Cu: return "<"; default: return "?";
    }
}
/* The context parameters' slots, read once per check. */
typedef struct { int have, type; uint32_t raw; } a_ctxv;
static void a_ctx_values(uint32_t g, a_ctxv *v){
    for (unsigned k = 0; k < sizeof ctx_param / sizeof ctx_param[0]; k++) v[k].have = a_param(g, ctx_param[k], &v[k].type, &v[k].raw);
}
/* A transition's context conditions right now: 1 = they hold (or it has none), 0 = one
 * fails (`bad` gets it). A context parameter the graph lacks fails, as in the game
 * (088A55C8 finds no slot, 088A56FC keeps the condition false). */
static int a_trans_ok(const a_ctxv *cv, uint32_t t, char *bad, size_t nb){
    const uint32_t nc = psp_read32(t + 0x34u), cs = psp_read32(t + 0x38u);
    if (nc > 64u || (nc && !in_ram(cs, 0x24u * nc))) { if (bad) snprintf(bad, nb, "conditions_unread"); return 0; }
    for (uint32_t k = 0; k < nc; k++) {
        const uint32_t c = cs + 0x24u * k;
        char nm[24]; get_str(c, nm, 21);
        int pk = -1;
        for (unsigned k = 0; k < sizeof ctx_param / sizeof ctx_param[0] && pk < 0; k++) if (!strcmp(nm, ctx_param[k])) pk = (int)k;
        if (pk < 0) continue;
        const unsigned op = (unsigned)psp_read8(c + 0x20u) | (unsigned)psp_read8(c + 0x21u) << 8;
        float v, v2; uint32_t r = psp_read32(c + 0x18u); memcpy(&v, &r, 4); r = psp_read32(c + 0x1Cu); memcpy(&v2, &r, 4);
        const int type = cv[pk].type; const uint32_t raw = cv[pk].raw; int ok = 0;
        if (cv[pk].have) {
            if (type == 1 || type == 2) ok = a_cmp(op, (double)(int32_t)raw, (double)(int)v, (double)(int)v2);
            else if (type == 3) { float f; memcpy(&f, &raw, 4); ok = a_cmp(op, (double)f, (double)v, (double)v2); }
        }
        if (!ok) { if (bad) snprintf(bad, nb, "%s%s%g", nm, a_opname(op), (double)v); return 0; }
    }
    return 1;
}
/* seen[] grows over the transitions marked ok[] (from a seen state to another). */
static void a_reach(uint32_t trs, uint32_t nt, uint32_t ns, const uint8_t *ok, uint8_t *seen){
    for (int more = 1; more; ) {
        more = 0;
        for (uint32_t t = 0; t < nt; t++) {
            if (!ok[t]) continue;
            const uint32_t fr = psp_read32(trs + 0x3Cu * t + 0x20u), to = psp_read32(trs + 0x3Cu * t + 0x24u);
            if (fr < ns && to < ns && seen[fr] && !seen[to]) { seen[to] = 1; more = 1; }
        }
    }
}
static int a_word_ci(const char *list, const char *name){   /* a comma list word inside name (no case) */
    char w[48];
    for (const char *p = list; p && *p; ) {
        const char *e = strchr(p, ',');
        const size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n && n < sizeof w) {
            memcpy(w, p, n); w[n] = 0;
            for (const char *h = name; *h; h++) {
                size_t k = 0;
                while (w[k] && h[k] && (h[k] | 0x20) == (w[k] | 0x20)) k++;
                if (!w[k]) return 1;
            }
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}
void bench_anim_ctx_read(uint32_t who, bench_anim_ctx *x){
    memset(x, 0, sizeof *x);
    x->player = who == BENCH_WHO_PLAYER; x->held_category = -1;
    x->weapon_class = x->bullets = x->ammo = x->finish = -1;
    const uint32_t c = who_chr(who);
    if (!c) return;
    if (x->player) {
        const uint32_t t = psp_read32(c + C_TARGET);
        x->target = t && in_ram(t, 0x100);
        const uint32_t inv = psp_read32(G_INVENTORY);
        const uint32_t it = in_ram(inv, 0xA4) ? psp_read32(inv + 0x54u) : 0u;
        if (it && in_ram(it, 0x6C)) { x->held_category = (int)psp_read32(it + 0x50u); get_str(it, x->held, sizeof x->held); }
    }
    int type; uint32_t raw; const uint32_t g = c + 0x2B8u;
    if (a_param(g, "HeldWeaponClass", &type, &raw)) x->weapon_class = (int32_t)raw;
    if (a_param(g, "HasBullets", &type, &raw)) x->bullets = (int32_t)raw;
    if (a_param(g, "HasAmmo", &type, &raw)) x->ammo = (int32_t)raw;
    if (a_param(g, "EnableFinishingMove", &type, &raw)) x->finish = (int32_t)raw;
}
/* anim8: one graph parameter by name (int types 1/2, float type 3), for the logs */
int bench_anim_param(uint32_t who, const char *name, float *v){
    const uint32_t c = who_chr(who);
    if (!c) return 0;
    int type; uint32_t raw;
    if (!a_param(c + 0x2B8u, name, &type, &raw)) return 0;
    if (type == 3) memcpy(v, &raw, 4); else *v = (float)(int32_t)raw;
    return 1;
}
/* anim5: what makes enemy E a finishing-move target (REA 08831494, header) */
int bench_enemy_down(uint32_t id, bench_down *d){
    memset(d, 0, sizeof *d);
    if (!in_ram(id, 0x2C50) || !enemy_class(id)) return 0;
    d->knock = psp_read8(id + 0x2AA0u) != 0; d->flinch = psp_read8(id + 0x2AA2u) != 0; d->finishable = psp_read8(id + 0x2BE3u) != 0;
    d->downs_left = (int)psp_read32(id + 0x2AB4u); d->life = (int)psp_read32(id + 0x30u + 0xEA4u);
    d->hp = psp_read_f32(id + 0xB9Cu); d->hp_max = psp_read_f32(id + 0xB98u); d->stun = psp_read_f32(id + 0x2ABCu);
    d->range = psp_read_f32(id + 0x2C04u); d->cos_max = psp_read_f32(id + 0x2C08u);
    return 1;
}
uint32_t bench_player_target(void){
    const uint32_t c = who_chr(BENCH_WHO_PLAYER);
    return c ? psp_read32(c + C_TARGET) : 0u;
}
/* ---- anim6: the grab's quick-time event (see the header) ------------------------------- */
#define G_TNF        0x08D8ACD8u   /* the TNF object (0880C508 constructs it; 08838E08, 088379D4, 08820928, 08828308 use it) */
#define G_PAD_SWAP   0x089F5A40u   /* byte: 088F6F54; 088982F8 swaps pad 0x2000 and 0x4000 when set */
#define C_MASH_LAST  0x1775u       /* player: the mash action (index 0xD) at the last tick, 088379D4 */
#define C_INPUT_ON   0x1784u       /* player: index 0xD is zeroed while clear (IGC start clears it, 08835CE4) */
#define C_ACTIONS    0x156Cu       /* player: 0x12 action handles of 8 bytes (088379D4); 0xD = mash, 0xE..0x11 = prompt buttons 0..3 */
/* The prompt's button k -> its message (Travis's CPlayerBehaviour fields 0x1A..0x1D, 08834AFC)
 * -> the controller's pad bit (CPSPStndController fields 4/6/3/5 -> 088990FC). */
static const uint32_t tnf_pad[4] = { BENCH_BTN_CROSS, BENCH_BTN_CIRCLE, BENCH_BTN_TRIANGLE, BENCH_BTN_SQUARE };
static uint32_t tnf_swap(uint32_t b, int swap){
    if (!swap || !(b & (BENCH_BTN_CROSS | BENCH_BTN_CIRCLE))) return b;
    return (b & ~(BENCH_BTN_CROSS | BENCH_BTN_CIRCLE)) | ((b & BENCH_BTN_CROSS) ? BENCH_BTN_CIRCLE : 0u) | ((b & BENCH_BTN_CIRCLE) ? BENCH_BTN_CROSS : 0u);
}
const char *bench_tnf_button_name(int i){
    static const char *const n[4] = { "Cross", "Circle", "Triangle", "Square" };
    return i >= 0 && i < 4 ? n[i] : "-";
}
int bench_tnf_read(bench_tnf *t){
    memset(t, 0, sizeof *t);
    t->button = -1;
    const uint32_t c = who_chr(BENCH_WHO_PLAYER);
    if (!c || !in_ram(G_TNF, 0x40) || !in_ram(c, C_INPUT_ON + 1u)) return 0;
    t->valid = 1;
    const uint32_t mode = psp_read32(G_TNF + 0x3Cu);
    t->mode = mode <= 2u ? (int)mode : -1;
    t->button = (int)psp_read32(G_TNF + 0x04u);
    t->grace = (int)psp_read32(G_TNF + 0x08u);
    t->waiting = psp_read8(G_TNF + 0x0Cu) != 0; t->correct = psp_read8(G_TNF + 0x0Du) != 0; t->wrong = psp_read8(G_TNF + 0x0Eu) != 0;
    t->limit = psp_read_f32(G_TNF + 0x00u); t->elapsed = psp_read_f32(G_TNF + 0x1Cu);
    t->progress = psp_read_f32(G_TNF + 0x20u); t->decay = psp_read_f32(G_TNF + 0x24u);
    t->gain = psp_read_f32(G_TNF + 0x28u) * psp_read_f32(G_TNF + 0x2Cu);
    t->lose_at = psp_read_f32(G_TNF + 0x34u); t->win_at = psp_read_f32(G_TNF + 0x38u);
    t->has_enemy = psp_read32(G_TNF + 0x10u) != 0; t->has_player = psp_read32(G_TNF + 0x14u) != 0;
    t->mash_latch = psp_read8(c + C_MASH_LAST) != 0; t->input_on = psp_read8(c + C_INPUT_ON) != 0;
    t->swap = psp_read8(G_PAD_SWAP) != 0;
    t->map_ok = psp_read32(c + C_ACTIONS + 8u * 0xDu) != 0 && psp_read32(c + C_ACTIONS + 8u * 0xDu) == psp_read32(c + C_ACTIONS + 8u * 0xEu);
    t->mash_pad = tnf_swap(BENCH_BTN_CROSS, t->swap);
    t->pad = t->button >= 0 && t->button < 4 ? tnf_swap(tnf_pad[t->button], t->swap) : 0u;
    return 1;
}
/* ---- anim7: the Flauros device page (see the header) ----------------------------------- */
#define G_UI         0x089EFEB0u   /* *: the UI manager (088B4A60 / 088B47E4) */
#define VT_FLAUROS   0x08D03B58u   /* the FLAUROS widget's vtable, W+0x17C (088CEF24) */
#define T_FL_RECT    0x089E30DCu   /* piece k's icon rect {x, y, w, h} at +16(k-1) (088CF33C mode 1) */
#define T_FL_SOLVE   0x089E311Cu   /* piece k's {face, turn} at +8(k-1) (088CDCA0) */
int bench_flauros_read(bench_flauros *f){
    memset(f, 0, sizeof *f);
    const uint32_t ui = psp_read32(G_UI);
    if (!in_ram(ui, 0xA8)) return 0;
    f->page = psp_read32(ui + 0x9Cu);
    const uint32_t w = psp_read32(ui + 0xA0u);
    if (f->page != BENCH_PAGE_FLAUROS || !in_ram(w, 0x340) || psp_read32(w + 0x17Cu) != VT_FLAUROS) return 0;
    f->valid = 1;
    f->face = (int)psp_read32(w + 0x2BCu); f->mode = (int)psp_read32(w + 0x2D8u); f->piece_on = (int)psp_read32(w + 0x2DCu);
    for (int i = 0; i < 4; i++) f->slot[i] = (int)psp_read32(w + 0x2E0u + 4u * (uint32_t)i);
    for (int k = 1; k <= 4; k++) {
        const uint32_t p = w + 0x1D8u + 0x28u * (uint32_t)k;
        f->at_face[k] = (int)psp_read32(p + 0x08u); f->placed[k] = psp_read8(p + 0x0Cu) != 0; f->turn[k] = psp_read_f32(p + 0x24u);
        for (int j = 0; j < 4; j++) f->rect[k][j] = psp_read_f32(T_FL_RECT + 16u * (uint32_t)(k - 1) + 4u * (uint32_t)j);
        f->want_face[k] = (int)psp_read32(T_FL_SOLVE + 8u * (uint32_t)(k - 1)); f->want_turn[k] = psp_read_f32(T_FL_SOLVE + 8u * (uint32_t)(k - 1) + 4u);
    }
    f->turning = psp_read8(w + 0x2ACu) || psp_read8(w + 0x2C8u);
    f->solved = psp_read8(w + 0x18Cu) != 0; f->closing = psp_read8(w + 0x18Du) != 0; f->paused = psp_read8(w + 0x18Eu) != 0;
    const uint32_t cur = psp_read32(w + 0x184u);
    if (in_ram(cur, 8)) { f->cx = psp_read_f32(cur); f->cy = psp_read_f32(cur + 4u); }
    f->swap = psp_read8(G_PAD_SWAP) != 0;
    f->sel_pad = tnf_swap(BENCH_BTN_CROSS, f->swap); f->back_pad = tnf_swap(BENCH_BTN_CIRCLE, f->swap);
    return 1;
}
#ifdef __vita__
void sho_log_drain(void) __attribute__((weak));
void sho_native_movie_shutdown(const char *why) __attribute__((weak));
#endif
/* anim8: anim7b run1 left two Sony dumps: the Game Over movie's avPlayer "FileStreaming" thread
 * took a data abort when sceKernelExitProcess ran under it. Every movie player is stopped and
 * closed (synchronously) first. */
void bench_exit_game(void){
#ifdef __vita__
    if (sho_native_movie_shutdown) sho_native_movie_shutdown("bench_exit");
#endif
    fflush(stderr);
#ifdef __vita__
    if (sho_log_drain) sho_log_drain();
    sceKernelExitProcess(0);
#endif
}
int bench_anim_state_check(uint32_t who, int i, int root, const char *entered, char *why, int n){
    why[0] = 0;
    const uint32_t c = who_chr(who);
    if (!c) return -1;
    const uint32_t g = c + 0x2B8u, def = psp_read32(g + 0x804u);
    const uint32_t ns = psp_read32(def), nt = psp_read32(def + 4u), sts = psp_read32(def + 8u), trs = psp_read32(def + 0xCu);
    if (i < 0 || (uint32_t)i >= ns) return -1;
    if (ns > A_MAX_ST || nt > A_MAX_TR || !in_ram(sts, 0x98u * ns) || (nt && !in_ram(trs, 0x3Cu * nt))) { snprintf(why, (size_t)n, "graph_unread"); return 1; }
    bench_anim_ctx x; bench_anim_ctx_read(who, &x);
    static uint8_t ok[A_MAX_TR], seen[A_MAX_ST], from[A_MAX_ST], into[A_MAX_ST];
    a_ctxv cv[sizeof ctx_param / sizeof ctx_param[0]]; a_ctx_values(g, cv);
    memset(into, 0, ns);
    for (uint32_t t = 0; t < nt; t++) {
        ok[t] = (uint8_t)a_trans_ok(cv, trs + 0x3Cu * t, NULL, 0);
        const uint32_t fr = psp_read32(trs + 0x3Cu * t + 0x20u), to = psp_read32(trs + 0x3Cu * t + 0x24u);
        if (fr != to && to < ns) into[to] = 1;
    }
    char nm[48]; get_str(sts + 0x98u * (uint32_t)i + 4u, nm, sizeof nm);
    const int is_root = i == 0 || i == root;
    if (!is_root && !into[i]) {
        if (!entered || !entered[0] || !a_word_ci(entered, nm)) { snprintf(why, (size_t)n, "code_entered"); return 1; }
    } else if (!is_root) {
        memset(seen, 0, ns); seen[0] = 1;
        if (root >= 0 && (uint32_t)root < ns) seen[root] = 1;
        a_reach(trs, nt, ns, ok, seen);
        if (!seen[i]) {
            char bad[64]; bad[0] = 0;
            for (uint32_t t = 0; t < nt && !bad[0]; t++) {   /* the condition that stops a transition from a state reached */
                const uint32_t fr = psp_read32(trs + 0x3Cu * t + 0x20u);
                if (psp_read32(trs + 0x3Cu * t + 0x24u) == (uint32_t)i && fr != (uint32_t)i && fr < ns && seen[fr])
                    a_trans_ok(cv, trs + 0x3Cu * t, bad, sizeof bad);
            }
            snprintf(why, (size_t)n, "guard:%s", bad[0] ? bad : "unreachable");
            return 1;
        }
    }
    /* the code events of the state and of every state it can go on to here */
    memset(from, 0, ns); from[i] = 1;
    a_reach(trs, nt, ns, ok, from);
    const int gun = x.held_category == 3;
    for (uint32_t s = 0; s < ns; s++) {
        if (!from[s]) continue;
        const uint32_t st = sts + 0x98u * s, ne = psp_read32(st + 0x68u), recs = psp_read32(st + 0x80u);
        if (ne > 64u || (ne && !in_ram(recs, 0x28u * ne))) { snprintf(why, (size_t)n, "events_unread"); return 1; }
        for (uint32_t e = 0; e < ne; e++) {
            if (!(psp_read32(recs + 0x28u * e + 0x24u) & 1u)) continue;   /* a sound (088A5A28) */
            char ev[24], at[56]; get_str(recs + 0x28u * e, ev, 21);
            at[0] = 0;
            if (s != (uint32_t)i) { char sn[48]; get_str(st + 4u, sn, sizeof sn); snprintf(at, sizeof at, "@%s", sn); }
            if (IN_LIST(ev, ev_partner)) {
                if (!(x.player && x.target)) { snprintf(why, (size_t)n, "partner:event_%s%s", ev, at); return 1; }
            } else if (IN_LIST(ev, ev_gun)) {
                if (!(x.player && gun)) { snprintf(why, (size_t)n, "weapon:event_%s%s", ev, at); return 1; }
            } else if (!IN_LIST(ev, ev_safe) && strncmp(ev, "AtomicOn.", 9) && strncmp(ev, "AtomicOff.", 10)) {
                snprintf(why, (size_t)n, "event_unknown:%s%s", ev, at); return 1;
            }
        }
    }
    if (x.player && !x.target && (strstr(nm, "_Finish") || !strncmp(nm, "Finish", 6))) { snprintf(why, (size_t)n, "partner:finish_no_target"); return 1; }
    return 0;
}
int bench_anim_play_clip(uint32_t who, int i){
#ifndef SHO_BENCH_REC
    (void)who; (void)i; return -1;   /* the hold needs the 088276E0 wrapper (SHO_BENCH_REC builds) */
#else
    const uint32_t c = who_chr(who);
    if (!c || i < 0 || (uint32_t)i >= psp_read32(c + 0xD8u)) return 0;
    const uint32_t e = psp_read32(c + 0xCCu) + 0x60u * (uint32_t)i;
    if (!in_ram(e, 0x60) || !in_ram(psp_read32(e + 0x24u), 16)) return 0;
    const int sub = psp_read8(e + 0x5Cu) != 0;
    sho_bench_anim_hold = c;
    if (sub) {
        const uint32_t args[] = { c, (uint32_t)i, 0u };
        psp_call_guest(F_PLAY_SUB, args, 3);
        psp_write_f32(c + 0x194u, 1.0f); psp_write32(c + 0x19Cu, 1u);
        return (int)psp_read32(c + 0x178u) == i;
    }
    const uint32_t args[] = { c, (uint32_t)i, 0u, 0u, 0u, 0u, 0u };   /* once, no sub layer, no root motion */
    psp_call_guest(F_PLAY_MAIN, args, 7);
    psp_write_f32(c + 0x190u, 1.0f); psp_write32(c + 0x198u, 1u);
    return (int)psp_read32(c + 0x170u) == i;
#endif
}
void bench_anim_release(void){ sho_bench_anim_hold = 0; }

/* ---- pad: the runtime's script lane (repo include/psprecomp/hle.h:506-512) ---- */
uint32_t bench_input_polls(void){ return psp_ctrl_polls(); }
void bench_input(uint32_t buttons, int stick, uint8_t ax, uint8_t ay){ psp_ctrl_script_set(buttons, stick, ax, ay); }

/* ---- effects ------------------------------------------------------------------------ */
void bench_fx(unsigned *sets, unsigned *particles){
    *sets = *particles = 0;
    if (sho_ptx_bench_counts) sho_ptx_bench_counts(sets, particles);
}

/* ---- on-screen status: drawn by debug.c game_debug_draw (render side) ---------- */
/* The last byte stays 0, so a draw racing a write shows at worst a mixed line. */
char sho_bench_status_text[100];
void bench_status(const char *text){
    char tmp[sizeof sho_bench_status_text] = {0};
    snprintf(tmp, sizeof tmp, "%s", text);
    memcpy(sho_bench_status_text, tmp, sizeof tmp - 1);
}

/* ---- F1 data recorder: sho_bench_rec.c in SHO_BENCH_REC builds -------------------- */
#ifndef SHO_BENCH_REC
int bench_rec_begin(const char *file, const char *view, unsigned frames){ (void)file; (void)view; (void)frames; return -1; }
int bench_rec_frame(void){ return 1; }
void bench_rec_end(char *line, int n){ if (line && n > 0) line[0] = 0; }
/* the F2-F4 recorder and the recorder memory: sho_rec_sim.c / sho_rec_io.c */
int bench_rec_memory(void){ return -1; }
int bench_sim_begin(const char *file, const char *zone){ (void)file; (void)zone; return -1; }
unsigned bench_sim_ticks(void){ return 0; }
void bench_sim_end(char *line, int n){ if (line && n > 0) line[0] = 0; }
void bench_rec_stat(char *line, int n){ if (line && n > 0) line[0] = 0; }
void bench_rec_coverage_clear(void){}
int bench_anim_cover(uint32_t who, unsigned *cs, unsigned *ct, unsigned *ss, unsigned *st, char *line, int n){
    (void)who; *cs = *ct = *ss = *st = 0; if (line && n > 0) line[0] = 0; return -1;
}
int bench_anim_have_take(char *out, int n){ if (out && n > 0) out[0] = 0; return -1; }
int bench_char_label(uint32_t who, char *out, int n){ (void)who; if (out && n > 0) out[0] = 0; return -1; }
#endif

/* ---- A/B switches ----------------------------------------------------------------- */
/* Only words the game already reads on every use and that already change at
 * run time: leaf (host.c L+R+Square toggles it live), n1/n2 (rw189.c reads
 * them per call; the off path is the guest's, rw189_test.c), fpu68 (switches
 * itself off at run time on a mismatch, fpu_fast68.c). */
volatile uint32_t *bench_switch(const char *name){
    if (!strcmp(name, "leaf")) return &sho_leaf_on ? (volatile uint32_t *)&sho_leaf_on : NULL;
    if (!strcmp(name, "n1")) return &sho_n1_on ? (volatile uint32_t *)(void *)&sho_n1_on : NULL;
    if (!strcmp(name, "n2")) return &sho_n2_on ? (volatile uint32_t *)(void *)&sho_n2_on : NULL;
    if (!strcmp(name, "fpu68")) return &sho_fpu68_on ? (volatile uint32_t *)&sho_fpu68_on : NULL;
    return NULL;
}
