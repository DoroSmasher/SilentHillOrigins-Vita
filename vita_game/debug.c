/* P21: the port's guest-context frame hook is wrapped below (weapons page). */
#define origins_debug_frame origins_debug_frame_port
#include "debug-port.inc"
#undef origins_debug_frame
#include <psp2/ctrl.h>
#include <psp2/kernel/sysmem.h>
#include <ctype.h>
#include "game.h"
/* L+R+Select opens the main menu; Circle goes back one page (closes from the
 * main page). Pages: main, automatic run, teleport list, the game's own cheat
 * table. A running automatic run shows one status line over the game. */
enum {PAGE_MAIN,PAGE_TELEPORT,PAGE_CHEATS,PAGE_RUN,PAGE_ITEMS,PAGE_EXTRA};
#ifdef SHO_BENCH
/* EXTRA (bench builds): what the retail boot-menu catalogue (gpu/debug_zones.inc)
 * does not reach, kept apart so the working teleport list and its command path
 * stay as they are. Rows of kind 'Z': a zone entry through the same retail
 * preset routine (088F7014: zone, filter, DATA) as the teleport list, entry
 * filters taken from the zones' own CPlayerSpawner records. Rows of kind 'C': an
 * in-engine cutscene, started by sending the message its root (volume, pickup,
 * spawner, puzzle) sends in the zone data, so the zone's relays, gates, borders
 * and lights run as in play (igc_table.txt); only in that zone.
 * Rows of kind 'M' (MONSTERS, one per monster type; `message` is the type
 * after "CEnemyBehaviour."): outside the zone, the entry that creates a
 * spawner of that type -- the teleport list's own entry with this zone and
 * filter when it has one (same command, same DATA), else this row's preset --
 * then, once the zone is in, one spawn of the type in front of the player
 * (sho_bench.c sho_bench_monster_spawn: the zone's own spawner, moved, made
 * aware). In the zone, Cross = one more. A type can only come from a zone
 * that has a spawner of it: the spawner precaches the type's assets
 * (0884D2DC -> 0890D070). Rows of kind 'B' (bosses): Cross enters the arena
 * entry; in the arena Cross queues the boss from its own spawner where the
 * designer put it (a second boss if one is already there). Zones and filters
 * picked: catalogue entries whose filter
 * creates the type's generic spawners, fewest other types. */
typedef struct {char kind;const char *group,*label,*zone,*filter,*message;const char *flag;uint32_t value;} extra_row;
static const extra_row extra_rows[]={
 {'Z',"Extra Zones","HO_E_Hallway1","HO_E_Hallway1","HO_E_Lobby",0,0,0},
 {'Z',"Extra Zones","HO_E_Hallway2","HO_E_Hallway2","HO_E_Hallway1",0,0,0},
 {'Z',"Extra Zones","MO_1_Alley3","MO_1_Alley3","MO_1_Alley2",0,0,0},
 {'Z',"Extra Zones","SA_1_WestCorridor","SA_1_WestCorridor","SA_1_Mezzanine",0,"startedHospital",1},
 {'Z',"Extra Zones","TH_1_EastLobby","TH_1_EastLobby","TH_1_EastCorridor",0,0,0},
 {'Z',"Extra Zones","DH_1_Exterior collapse (IGC 5)","DH_1_Exterior","DH_1_Hallway",0,0,0},
 /* the game's own boot-menu entries for these give no player: their filters are
  * stale (no CPlayerSpawner accepts them; bench7d look_no_player); the entries
  * below use a filter the zone's spawners and doors do accept */
 {'Z',"Extra Zones","SA_1_FemaleDorm5 (near door)","SA_1_FemaleDorm5","SA_1_FemaleDormCorridor_NR",0,0,0},
 {'Z',"Extra Zones","SA_1_Mezzanine_D","SA_1_Mezzanine_D","SA_1_EastCorridor_D",0,0,0},
 {'Z',"Extra Zones","TH_1_EastCorridor_D","TH_1_EastCorridor_D","TH_1_EastLobby_D",0,0,0},
 {'C',"Cutscenes","IGC DH stairs","DH_1_Hallway",0,"relayIGCStairs",0,0},
 {'C',"Cutscenes","IGC DH fire cool down 1","DH_1_Room",0,"relayFireCoolDown1Start",0,0},
 {'C',"Cutscenes","IGC DH fire cool down 2","DH_1_Room",0,"relayFireCoolDown2Start",0,0},
 {'C',"Cutscenes","IGC 4 Alessa pickup","DH_2_Shrine",0,"relayIGC4",0,0},
 {'C',"Cutscenes","IGC DH floor (zone change)","DH_2_Shrine",0,"relayIGCFloor",0,0},
 {'C',"Cutscenes","IGC 7 Kauffman","HO_1_Hallway2",0,"startIGC7",0,0},
 {'C',"Cutscenes","IGC 11 pass out (zone change)","HO_1_KauffmansOffice_D",0,"startIGC11",0,0},
 {'C',"Cutscenes","IGC 9a mirror","HO_2_Room205",0,"testIGC9a",0,0},
 {'C',"Cutscenes","IGC 9b mirror (after 9a, zone change)","HO_2_Room205",0,"ensureIGC9b",0,0},
 {'C',"Cutscenes","IGC 29a pickup","HO_B_StoreRoom",0,"relayIGC29A",0,0},
 {'C',"Cutscenes","IGC 29b Alessa","HO_B_StoreRoom",0,"startIGC29B",0,0},
 {'C',"Cutscenes","IGC 25 door","MO_1_Alley1_D",0,"relayIGC25",0,0},
 {'C',"Cutscenes","IGC Butcher death","MO_1_Kitchen",0,"relayIGCBD",0,0},
 {'C',"Cutscenes","IGC 27 Alessa (zone change)","MO_1_Room500_D",0,"relayIGC27",0,0},
 {'C',"Cutscenes","IGC 16 pass out (zone change)","SA_1_MommasRoom_D",0,"relayIGC16",0,0},
 {'C',"Cutscenes","IGC key flush","SA_2_FemaleHydrotherapy",0,"flushKeyToFirstFloor",0,0},
 {'C',"Cutscenes","IGC 18 Lisa","TH_1_AuditoriumClosed",0,"relayIGC18",0,0},
 {'C',"Cutscenes","IGC Ariel","TH_1_BackstageCorridor",0,"relayIGCAriel",0,0},
 {'C',"Cutscenes","IGC 20 Alessa (zone change)","TH_1_Cave_D",0,"relayIGC20",0,0},
 {'C',"Cutscenes","IGC 21b key","TH_E_Lobby",0,"relayIGC21B",0,0},
 {'C',"Cutscenes","IGC stage front back","TH_1_Stage",0,"activateFBack",0,0},
 {'C',"Cutscenes","IGC stage front centre","TH_1_Stage",0,"activateFCentre",0,0},
 {'C',"Cutscenes","IGC stage left back","TH_1_Stage",0,"activateLBack",0,0},
 {'C',"Cutscenes","IGC stage left centre","TH_1_Stage",0,"activateLCentre",0,0},
 {'C',"Cutscenes","IGC stage centre back","TH_1_Stage",0,"activateCBack",0,0},
 {'C',"Cutscenes","IGC stage Caliban","TH_1_Stage",0,"activateCaliban",0,0},
 {'C',"Cutscenes","IGC hole","EG_Shop",0,"startIGC",0,0},
 {'C',"Cutscenes","IGC Flauros death (ending FMV)","EG_Cult",0,"startFlaurosDeath",0,0},
 {'M',"Monsters","StraightJacket","MO_2_Walkway3","MO_1_DoubleBays","StraightJacket",0,0},
 {'M',"Monsters","StraightJacketAlt","TH_1_EastLobby_D","TH_1_EastCorridor_D","StraightJacketAlt",0,0},
 {'M',"Monsters","PsychoNurse","HO_1_Hallway1_D","HO_1_Lobby_D","PsychoNurse",0,0},
 {'M',"Monsters","PsychoNurseSan","SA_1_SmallCorridor","SA_1_EastCorridor","PsychoNurseSan",0,0},
 {'M',"Monsters","InvisibleMan","SA_B_EastCorridor_D","SA_B_CharnelHouse_D","InvisibleMan",0,0},
 {'M',"Monsters","Carrion","SA_B_WestCorridor_D","SA_B_WestTunnel1_D","Carrion",0,0},
 {'M',"Monsters","CarrionMother (street recycler)","TO_MO","TO_Store","CarrionMother",0,0},
 {'M',"Monsters","Ariel","TH_2_UpperBackstage","TH_2_UpperEastCorridor","Ariel",0,0},
 {'M',"Monsters","Caliban","MO_1_Alley2","MO_1_MaintenanceRoom","Caliban",0,0},
 {'M',"Monsters","2Back","MO_1_ManagersOffice","MO_1_Reception","2Back",0,0},
 {'M',"Monsters","2BackNoTNF","MO_1_Room102","","2BackNoTNF",0,0},
 {'B',"Bosses","StraightJacketBoss","HO_1_KauffmansOffice_D","HO_1_ExamRoom_D","StraightJacketBoss",0,0},
 {'B',"Bosses","Momma","SA_1_MommasRoom_D","SA_1_FemaleSeclusion_D","Momma",0,0},
 {'B',"Bosses","CalibanBoss","TH_1_Cave_D","TH_1_Stage","CalibanBoss",0,0},
 {'B',"Bosses","SadDaddy","MO_1_Room500_D","MO_1_Room500Stairs_D","SadDaddy",0,0},
 {'B',"Bosses","Butcher","MO_1_Kitchen","MO_1_SingleBays","Butcher",0,0},
 {'B',"Bosses","Flauros","EG_Cult","EG_Church","Flauros",0,0},
 /* last row (UP from the first row): the recorders while playing by hand (sho_bench.c REC row): OFF -> ALL -> F1 ONLY */
 {'R',"Record","REC OFF>ALL>F1 ONLY",0,0,0,0,0}};
#define EXTRA_COUNT (int)(sizeof extra_rows/sizeof extra_rows[0])
static int extra_selection;
static _Atomic int extra_pending;   /* 1+row: a zone row to enter or a cutscene message to send, on the game thread */
static char extra_msg[100];
int bench_message(const char *name);   /* sho_bench_io.c: send a game message by name */
/* sho_bench.c: MONSTERS rows (spawn from the zone's own spawner, then in front of the player) */
int sho_bench_monster_spawn(const char *type,int n,int place,char *msg,size_t msgn);int sho_bench_monster_frame(char *msg,size_t msgn);
/* sho_bench.c: REC row (the F1 recorder by hand, one frame a second, run/rec/M*.shrec) */
int sho_bench_rec_manual_toggle(char *msg,size_t msgn);int sho_bench_rec_manual_frame(int menu_open,char *status,size_t statusn);
int sho_bench_rec_manual_on(void);unsigned sho_bench_rec_manual_frames(void);
static int monster_after;            /* 1+row: a MONSTERS row whose zone is loading; spawn once it is in */
static uint64_t monster_after_at;
const char *game_debug_location(char *out,size_t n);
enum {RUNMENU_FULL,RUNMENU_FROM,RUNMENU_STRESS,RUNMENU_QUICK,RUNMENU_SKIP,RUNMENU_STOP,RUNMENU_BENCH_FROM,RUNMENU_BENCH,RUNMENU_BENCH_STOP,RUNMENU_COUNT};
static const char *const run_items[RUNMENU_COUNT]={
 "FULL RUN   ALL LOCATIONS ONCE","FULL RUN   FROM ROOM","STRESS RUN ALL LOCATIONS 3 LAPS","QUICK STRESS 12 POINTS 5 LAPS","SKIP CURRENT POINT","STOP RUN",
 "BENCH FROM ROOM","BENCH SCENARIO RUN.TXT","STOP BENCH"};
/* sho_bench.c: started on the game thread (origins_debug_frame), as items are given.
 * "BENCH FROM ROOM": run.txt from the room chosen with LEFT/RIGHT (the same room
 * as FULL RUN FROM ROOM), not from its start. */
int sho_bench_start(char *msg,size_t n);int sho_bench_start_from(int zone,char *msg,size_t n);void sho_bench_stop(void);int sho_bench_running(void);
static _Atomic int bench_request;   /* 1 start, 2 stop, 3 start from the selected room */
static char bench_msg[100];
#else
enum {RUNMENU_FULL,RUNMENU_FROM,RUNMENU_STRESS,RUNMENU_QUICK,RUNMENU_SKIP,RUNMENU_STOP,RUNMENU_COUNT};
static const char *const run_items[RUNMENU_COUNT]={
 "FULL RUN   ALL LOCATIONS ONCE","FULL RUN   FROM ROOM","STRESS RUN ALL LOCATIONS 3 LAPS","QUICK STRESS 12 POINTS 5 LAPS","SKIP CURRENT POINT","STOP RUN"};
#endif
static int run_selection;
int origins_run_active(void);void origins_run_start(int mode);void origins_run_start_from(int zone);void origins_run_skip(void);void origins_run_stop(void);
const char *origins_run_status(char *out,size_t n);
static int smoke_skip_now(void){extern volatile int sho_debug_smoke_skip;return sho_debug_smoke_skip;}   /* vrw188o */
static int pmc2_on_now(void){extern volatile int sho_pmc2_on __attribute__((weak));return &sho_pmc2_on&&sho_pmc2_on!=0;}   /* vrw188k */
#ifdef SHO_BENCH
enum {MAIN_RUN,MAIN_TELEPORT,MAIN_CHEATS,MAIN_ITEMS,MAIN_EXTRA,MAIN_FOG,MAIN_PFX,MAIN_TRAVIS,MAIN_OTHER,MAIN_FIGHT,MAIN_VQ,MAIN_SPLIT,MAIN_PMC2,MAIN_SMOKE,MAIN_MSAA,MAIN_COUNT};
static const char *const main_items[MAIN_COUNT]={
 "AUTO RUN ALL LOCATIONS","TELEPORT TO LOCATION","CHEATS","ITEMS AND WEAPONS","EXTRA ZONES, CUTSCENES, MONSTERS","FOG","POSTFX","TRAVIS","OTHER MODELS","FIGHT TEST","DRIVER QUEUE","CORE SPLIT","PLAYER NATIVE","DEATH SMOKE","MSAA"};
#else
enum {MAIN_RUN,MAIN_TELEPORT,MAIN_CHEATS,MAIN_ITEMS,MAIN_FOG,MAIN_PFX,MAIN_TRAVIS,MAIN_OTHER,MAIN_FIGHT,MAIN_VQ,MAIN_SPLIT,MAIN_PMC2,MAIN_SMOKE,MAIN_MSAA,MAIN_COUNT};
static const char *const main_items[MAIN_COUNT]={
 "AUTO RUN ALL LOCATIONS","TELEPORT TO LOCATION","CHEATS","ITEMS AND WEAPONS","FOG","POSTFX","TRAVIS","OTHER MODELS","FIGHT TEST","DRIVER QUEUE","CORE SPLIT","PLAYER NATIVE","DEATH SMOKE","MSAA"};
#endif
/* Release (SHO_RELEASE, the players' build): the menu keeps TELEPORT TO LOCATION, CHEATS and
 * ITEMS AND WEAPONS only; no auto run from the teleport list, no technical status line. */
#ifdef SHO_RELEASE
#define DEBUG_RELEASE 1
static int main_shown(int i){return i==MAIN_TELEPORT||i==MAIN_CHEATS||i==MAIN_ITEMS;}
#else
#define DEBUG_RELEASE 0
static int main_shown(int i){(void)i;return 1;}
#endif
/* vrw153d (diagnostic): FIGHT TEST on the main page, CROSS steps it. What is switched off, to see in a fight
 * which work brings the frame rate back (read by stage_diag.c, physics/g2_pipeline.c, monster/monster_native.inc
 * through a weak reference): 0 all on; 1 effects off (the effect manager's messages 0886A1AC and the sorted
 * transparent list 088E1034 skipped); 2 only the transparent list's drawing off; 3 monsters frozen (no update of
 * natively updated monsters); 4 physics step off; 5 = 1 + 3 + 4. The frame time per mode goes to the log
 * (FIGHT TEST lines, every 2 s while the game runs). The fog has its own switch (FOG). */
volatile int sho_debug_fight_mode;
static int visible;   /* the menu is open (its full declaration below): frames with the menu open are not counted */
#define FIGHT_MODES 10   /* vrw162: 6-8 end one effect at its first tick (fx_native.c); vrw200: 9 the point lights off (vrw/vrw_draw.c) */
static const char *const fight_mode_names[FIGHT_MODES]={": ALL ON",": EFFECTS OFF",": TRANSPARENT DRAW OFF",": MONSTERS FROZEN",": PHYSICS OFF",": EFFECTS+MONSTERS+PHYSICS OFF",": MUZZLE FLASH OFF",": BLOOD OFF",": FLASH+BLOOD OFF",": GUN LIGHT OFF"};
extern volatile int vrw_debug_msaa_off;   /* 2026-11-25: vrw_gxm/vrw_gxm_render.c */
extern volatile int vrw_debug_point_off; extern volatile uint32_t vrw_debug_point_sets;   /* vrw200: vrw/vrw_draw.c */
static void fight_test_frame(void){   /* every shown frame (game_debug_draw) */
 static uint64_t last,report,sum[FIGHT_MODES],n[FIGHT_MODES],worst[FIGHT_MODES],over25[FIGHT_MODES];static int shown_mode=-1;
 static uint64_t lsum[FIGHT_MODES],ln[FIGHT_MODES],lover18[FIGHT_MODES],cover18[FIGHT_MODES];static uint32_t seen_sets;static int lit_prev;   /* vrw200 */
 const uint64_t now=sceKernelGetProcessTimeWide();const int m=sho_debug_fight_mode%FIGHT_MODES;
 vrw_debug_point_off=(m==9);
 const uint32_t ps=vrw_debug_point_sets;const int lit_now=ps!=seen_sets;seen_sets=ps;
 const int lit=lit_now||lit_prev;lit_prev=lit_now;   /* a point light drawn in this frame or the one before: its cost lands in one of them */
 if(m!=shown_mode){fprintf(stderr,"FIGHT TEST switch t=%u mode=%d%s\n",(unsigned)(now/1000u),m,fight_mode_names[m]);shown_mode=m;last=0;}
 if(last&&!visible){const uint64_t d=now-last;if(d<500000u){sum[m]+=d;n[m]++;if(d>worst[m])worst[m]=d;if(d>25000u)over25[m]++;
  if(lit){lsum[m]+=d;ln[m]++;if(d>18000u)lover18[m]++;}else if(d>18000u)cover18[m]++;}}
 last=now;
 {/* REL MINUTE, one line a minute for the players' bug reports (kept by the release log) */
  static uint64_t mstart,mlast,mframes,msum,mworst,mover25,mmenu;
  const uint64_t d=mlast&&now>mlast?now-mlast:0;mlast=now;
  if(d&&d<2000000u){if(visible)mmenu++;else{mframes++;msum+=d;if(d>mworst)mworst=d;if(d>25000u)mover25++;}}   /* menu-open frames not counted */
  if(!mstart)mstart=now;
  else if(now-mstart>=60000000u){
   SceKernelFreeMemorySizeInfo mem={.size=sizeof mem};const int mrc=sceKernelGetFreeMemorySize(&mem);
   fprintf(stderr,"REL MINUTE t_s=%u frames=%llu fps=%.1f worst_ms=%.1f over25ms=%llu menu_frames=%llu free_user_kb=%u free_cdram_kb=%u rc=%d\n",
    (unsigned)(now/1000000u),(unsigned long long)mframes,msum?mframes*1e6/(double)msum:0.0,mworst/1000.0,(unsigned long long)mover25,
    (unsigned long long)mmenu,mrc?0u:(unsigned)(mem.size_user>>10),mrc?0u:(unsigned)(mem.size_cdram>>10),mrc);
   mstart=now;mframes=msum=mworst=mover25=mmenu=0;
  }}
 if(!report)report=now;
 if(now-report<2000000u)return;
 report=now;
 for(int i=0;i<FIGHT_MODES;i++)if(n[i]){
  fprintf(stderr,"FIGHT TEST t=%u mode=%d%s frames=%llu avg_ms=%.2f fps=%.1f worst_ms=%.1f over25ms=%llu gunlit_frames=%llu gunlit_avg_ms=%.2f gunlit_over18=%llu calm_frames=%llu calm_avg_ms=%.2f calm_over18=%llu\n",(unsigned)(now/1000u),i,fight_mode_names[i],
          (unsigned long long)n[i],sum[i]/1000.0/n[i],1e6*n[i]/(double)sum[i],worst[i]/1000.0,(unsigned long long)over25[i],
          (unsigned long long)ln[i],ln[i]?lsum[i]/1000.0/ln[i]:0.0,(unsigned long long)lover18[i],(unsigned long long)(n[i]-ln[i]),n[i]>ln[i]?(sum[i]-lsum[i])/1000.0/(n[i]-ln[i]):0.0,(unsigned long long)cover18[i]);
  sum[i]=n[i]=worst[i]=over25[i]=lsum[i]=ln[i]=lover18[i]=cover18[i]=0;
 }
}
/* selection: the room of the teleport list, shared with "full run from room". */
static int visible,page,selection,main_selection,cheat_selection,confirm=-1;
/* vrw96: FOG on the main page (a test switch, CROSS steps it): 0 on, 1 all off, 2 distance fog off,
 * 3 the street fog layer off, 4 its composite off, 5 its lamp-lit puffs off, 6 auto (0..5 in turn,
 * 300 frames each); read by the driver boundary (vrw_game_fog.inc); no game memory involved. */
volatile int sho_debug_fog_mode;
/* vrw100: POSTFX on the main page (a test switch, CROSS steps it): 0 on (the new grain), 1 the old grain,
 * 2 all off, 3 auto (0..2 in turn, 300 frames each); read by vrw_game_postfx.inc */
volatile int sho_debug_pfx_mode;
static int split_on_now(void){ extern volatile int sho_split_on; return sho_split_on; }
volatile int sho_debug_vq_off = 1;   /* vrw171: the driver queue (vrw/vrw_mesh.c) off; vrw173: off from the start */
/* vrw105: TRAVIS on the main page: 0 the PS2 model (when ux0:data/sho_native/ps2/travis.bin is there), 1 the game's, 2 auto A/B */
volatile int sho_debug_travis_mode;
static const char *const travis_mode_names[3]={": PS2 MODEL",": PSP MODEL",": AUTO A/B, 10 S EACH"};
/* cam11: OTHER MODELS: the pack's monsters, bosses and cutscene characters, PS2 or the game's */
volatile int sho_debug_other_mode;
static const char *const other_mode_names[2]={": PS2 MODELS",": PSP MODELS"};
static const char *const pfx_mode_names[8]={": GRAIN 1 BYTE",": GRAIN 4 BYTES",": GRAIN 1 BYTE SWIZZLED",": GRAIN SHADER",": ALL OFF",": AUTO A/B, 5 MODES 10 S EACH",": FIGHT FILM OFF",": GRAIN OFF (ALL GRAIN)"};   /* vrw168: 6 the fight film only, 7 every grain */   /* vrw104: 1 byte the default */
static const char *const fog_mode_names[10]={": ON",": ALL OFF",": DISTANCE OFF",": LAYER OFF",": COMPOSITE OFF",": LAMP PUFFS OFF",": AUTO A/B, 6 MODES 10 S EACH",": ON, NOT BY DEPTH",": BY DEPTH A/B 10 S EACH",": ON, LAYER A ON GAME THREAD"};   /* vrw169: 9 */   /* vrw110: 7, 8 */
/* P21 (Claude): ITEMS AND WEAPONS. The game's own give routine 088946F4
 * (inventory 089EF6E0, item def name, instance name, no pickup popup, not
 * equipped) -- the one its new-game setup uses for Radio, Torch and Fists.
 * Names are the CInventoryItemDef entries of Inventory.arc. A gun also gets
 * its ammo (given 5 times). Runs in the guest context (origins_debug_frame). */
static const char *const weapon_items[][2]={
 {"ALL WEAPONS",0},
 {"Katana",0},{"FireAxe",0},{"ButchersGreatSword",0},{"ButchersKnife",0},{"MeatCleaver",0},{"Hammer",0},
 {"CrowBar",0},{"Spear",0},{"PitchFork",0},{"Shovel",0},{"Poker",0},{"MonkeyWrench",0},{"Baton",0},
 {"Scalpel",0},{"CutThroatRazor",0},{"ScrewDriver",0},{"MeatHook",0},{"MeatGaff",0},{"PoolCue",0},
 {"LonelyMoonGauntlets",0},
 {"M1911Pistol","M1911PistolAmmo"},{"TargetPistol","TargetPistolAmmo"},{"Magnum","MagnumAmmo"},
 {"Shotgun","ShotgunAmmo"},{"Rifle","RifleAmmo"},{"AK47","AK47Ammo"},{"TeslaRifle",0},
 {"HealthKit",0},{"HealthDrink",0},{"EnergyDrink",0},{"Ampoule",0}};
#define WEAPON_COUNT (int)(sizeof weapon_items/sizeof weapon_items[0])
static int item_selection;static _Atomic int give_pending;
static void give_one(const char *name,unsigned times){
 const uint32_t inventory=psp_read32(0x089EF6E0u);
 if(inventory<PSP_RAM_BASE||inventory>=PSP_RAM_BASE+PSP_RAM_SIZE){fprintf(stderr,"DEBUG give %s: no inventory\n",name);return;}
 uint32_t cursor=arena+0x3000;const uint32_t str=put_string(&cursor,name);
 for(unsigned t=0;t<times;t++){uint32_t args[]={inventory,str,str,1,0};psp_call_guest(0x088946F4u,args,5);}
 fprintf(stderr,"DEBUG give %s x%u inventory=%08X\n",name,times,inventory);
}
static void give_item(int k){
 if(k<=0){for(int i=1;i<WEAPON_COUNT;i++)if(i<WEAPON_COUNT-4)give_item(i);return;}
 give_one(weapon_items[k][0],1);if(weapon_items[k][1])give_one(weapon_items[k][1],5);
}
/* The active zone's own name (zone manager +12 -> zone, +140 -> name), "" when none; REL ZONE uses it in every build. */
static void extra_zone_now(char *out,size_t n);
/* cam11: the zone's name for the free camera (frame_mc/cam3p.inc: Daddy's Room 500 is the game's view) */
void sho_zone_name_now(char *out,size_t n){extra_zone_now(out,n);}
static void extra_zone_now(char *out,size_t n){
 out[0]=0;const uint32_t m=psp_read32(0x089EF088u);if(!object(m,200))return;
 const uint32_t z=psp_read32(m+12);if(!object(z,160))return;
 const uint32_t name=psp_read32(z+140);if(!object(name,48))return;
 size_t k=0;for(;k+1<n;k++){const char c=(char)psp_read8(name+k);if(c<32||c>126)break;out[k]=c;}out[k]=0;
}
#ifdef SHO_BENCH
/* Bench stand (SHO_BENCH=1 builds; sho_bench.c, sho_bench_io.c): the menu's
 * own command path, catalogue and scene state for the bench adapters, and the
 * frame hook. Inert unless ux0:data/sho_native/bench/run.txt exists. */
extern int sho_bench_live;void sho_bench_init(void);void sho_bench_frame(void);void sho_bench_autostart(void);
/* Zone commands always take the boot preset (B25: plain 088D4F20 transitions fault). */
int sho_bench_debug_command(int command){
 if(command>=100)atomic_store(&preset_mode,1);
 int zero=0;return !atomic_load(&busy)&&atomic_compare_exchange_strong(&pending,&zero,command);
}
/* ready, busy, loading, cutscene, menu, autorun, flow: the same tests as the
 * location run (debug_host.c origins_debug_frame, auto_run.inc run_close_ui). */
void sho_bench_debug_scene(int out[7]){
 const uint32_t manager=psp_read32(0x089EF088u),flow=psp_read32(0x089EFEB0u);
 const int ok=object(manager,200)&&object(flow,340);int recenter;const int cls=run_camera(&recenter);
 out[0]=ok&&!origins_movie_active()&&psp_read32(flow+156)==0x1B&&!psp_read32(manager+24);
 out[1]=atomic_load(&busy)||atomic_load(&pending)||atomic_load(&extra_pending);
 out[2]=!object(manager,200)||psp_read32(manager+24)!=0;
 out[3]=cls==7||origins_movie_active();
 out[4]=visible;out[5]=origins_run_active();out[6]=object(flow,340)?(int)psp_read32(flow+156):0;
}
uint32_t sho_bench_debug_arena(void){return arena;}
int sho_bench_debug_zone_count(void){return (int)DEBUG_ZONE_COUNT;}
const char *sho_bench_debug_zone(int index,int group){return group?debug_zones[index].group:debug_zones[index].zone;}
/* EXTRA zone rows for the bench (catalogue indices go on after the teleport
 * list's: index DEBUG_ZONE_COUNT+i is zone row i). */
int sho_bench_debug_extra_count(void){int n=0;for(int i=0;i<EXTRA_COUNT;i++)n+=extra_rows[i].kind=='Z';return n;}
static int extra_zone_row(int z){for(int i=0;i<EXTRA_COUNT;i++)if(extra_rows[i].kind=='Z'&&!z--)return i;return -1;}
const char *sho_bench_debug_extra(int z,int group){const int i=extra_zone_row(z);return i<0?"-":group?extra_rows[i].group:extra_rows[i].zone;}
int sho_bench_debug_extra_command(int z){
 const int i=extra_zone_row(z),zero=0;if(i<0||atomic_load(&busy)||atomic_load(&pending))return 0;
 int expect=zero;return atomic_compare_exchange_strong(&extra_pending,&expect,i+1);
}
/* The menu's own command path is idle: the same conditions as debug_host.c
 * origins_debug_frame before a command. */
static int extra_idle(void){
 const uint32_t manager=psp_read32(0x089EF088u),flow=psp_read32(0x089EFEB0u);
 if(!object(manager,200)||!object(flow,340)||origins_movie_active()||psp_read32(flow+156)!=0x1B||psp_read32(manager+24))return 0;
 return !(atomic_load(&busy)||atomic_load(&pending)||running_command);
}
static int extra_plain(int k);
/* On the game thread, when the command path is idle. 1 = done (or refused for
 * good), 0 = try again next frame. */
static int extra_run(int k){
 const extra_row *r=&extra_rows[k];
 if(r->kind=='R'){void bench_status(const char *text);
  if(!sho_bench_rec_manual_toggle(extra_msg,sizeof extra_msg))bench_status(extra_msg);   /* the "* REC" line goes */
  fprintf(stderr,"DEBUG extra rec=%d\n",sho_bench_rec_manual_on());return 1;}
 if(!extra_idle())return 0;
 if(r->kind=='M'||r->kind=='B'){
  char here[64];extra_zone_now(here,sizeof here);
  if(!strcmp(here,r->zone)){
   const int q=sho_bench_monster_spawn(r->message,1,r->kind=='M',extra_msg,sizeof extra_msg);
   fprintf(stderr,"DEBUG extra monster=%s zone=%s queued=%d\n",r->message,here,q);
   return 1;
  }
  /* the teleport list's own entry for this zone and filter (its command, its DATA) */
  if(r->kind=='M'){monster_after=k+1;monster_after_at=sceKernelGetProcessTimeWide();}
  for(unsigned i=0;i<DEBUG_ZONE_COUNT;i++)if(!strcmp(debug_zones[i].zone,r->zone)&&!strcmp(debug_zones[i].filter,r->filter)){
   if(!sho_bench_debug_command(100+(int)i))return 0;
   fprintf(stderr,"DEBUG extra monster=%s enter=%u zone=%s filter=%s\n",r->message,i,r->zone,r->filter);
   snprintf(extra_msg,sizeof extra_msg,"LOADING %.30s (TELEPORT %03u)",r->zone,i);
   return 1;
  }
  return extra_plain(k);
 }
 return extra_plain(k);
}
/* MONSTERS row: once its zone is in and the 5 s guard is over, the first spawn. */
static void monster_after_arrival(void){
 if(!monster_after||!extra_idle())return;
 if(sho_bench_live){monster_after=0;return;}   /* a scenario took over */
 const extra_row *r=&extra_rows[monster_after-1];
 char here[64];extra_zone_now(here,sizeof here);
 if(!strcmp(here,r->zone))sho_bench_monster_spawn(r->message,1,1,extra_msg,sizeof extra_msg);
 else if(sceKernelGetProcessTimeWide()-monster_after_at<3000000ull)return;   /* the command may not have been taken yet */
 else snprintf(extra_msg,sizeof extra_msg,"ENTRY ENDED IN %.30s, NOT %.30s",here,r->zone);
 fprintf(stderr,"DEBUG extra monster=%s arrived zone=%s\n",r->message,here);
 monster_after=0;
}
/* A cutscene row, or a zone row (also a MONSTERS row the teleport list has no
 * entry for): its own preset. */
static int extra_plain(int k){
 const extra_row *r=&extra_rows[k];
 const uint32_t manager=psp_read32(0x089EF088u);
 if(r->kind=='C'){
  char here[64];extra_zone_now(here,sizeof here);
  if(strcmp(here,r->zone)){snprintf(extra_msg,sizeof extra_msg,"GO TO %.40s FIRST",r->zone);return 1;}
  const int sent=bench_message(r->message);
  snprintf(extra_msg,sizeof extra_msg,"%.40s %s",r->message,sent>0?"SENT":"NO LISTENER");
  fprintf(stderr,"DEBUG extra igc=%s zone=%s delivered=%d\n",r->message,here,sent);
  if(sent>0)visible=0;
  return 1;
 }
 /* The teleport list's preset entry (debug_host.c command 100+, preset on):
  * entry {+4 zone, +8 filter, +16 DATA pointers, +20 DATA count}. */
 running_command=1;
 uint32_t cursor=arena+0x1000;
 const uint32_t zone=put_string(&cursor,r->zone),filter=put_string(&cursor,r->filter),pointers=arena+0x100;
 const unsigned count=r->flag?1u:0u;
 if(count){const uint32_t name=put_string(&cursor,r->flag),record=arena+0x500;psp_write32(record,name);psp_write32(record+4,r->value);psp_write32(pointers,record);}
 fprintf(stderr,"DEBUG extra zone_request row=%d zone=%s filter=%s flags=%u manager=%08X\n",k,r->zone,r->filter,count,manager);
 for(int i=0;i<24;i+=4)psp_write32(arena+i,0);
 psp_write32(arena+4,zone);psp_write32(arena+8,filter);
 psp_write32(arena+16,pointers);psp_write32(arena+20,count);
 {uint32_t args[]={arena};psp_call_guest(0x088F7014,args,1);}
 origins_debug_initialize_story_conditions();
 sho_debug_map_arm();
 ready_after=(sceKernelGetProcessTimeWide()/1000)+5000;atomic_store(&busy,1);atomic_store(&result,1);
 snprintf(extra_msg,sizeof extra_msg,"LOADING %.40s",r->zone);
 running_command=0;return 1;
}
#endif
void origins_debug_frame(void){
 origins_debug_frame_port();
 {/* REL ZONE, the zone the player is in, a line at each change (checked once a second;
     kept by the release log for the players' bug reports) */
  static uint64_t zone_check;static char zone_was[64];const uint64_t now=sceKernelGetProcessTimeWide();
  if(now-zone_check>=1000000u){zone_check=now;char here[64];extra_zone_now(here,sizeof here);
   if(here[0]&&strcmp(here,zone_was)){fprintf(stderr,"REL ZONE %s t_s=%u was=%s\n",here,(unsigned)(now/1000000u),zone_was[0]?zone_was:"-");
    memcpy(zone_was,here,sizeof zone_was);}}}
 const int g=atomic_exchange(&give_pending,0);if(g)give_item(g-1);
#ifdef SHO_BENCH
 {const int b=atomic_exchange(&bench_request,0);
  if(b==1||b==3){if(origins_run_active())snprintf(bench_msg,sizeof bench_msg,"STOP THE AUTO RUN FIRST");
   else if(b==1)sho_bench_start(bench_msg,sizeof bench_msg);else sho_bench_start_from(selection<1?1:selection,bench_msg,sizeof bench_msg);}
  else if(b==2){sho_bench_stop();snprintf(bench_msg,sizeof bench_msg,"BENCH STOPPED");}}
 {const int x=atomic_load(&extra_pending);if(x&&extra_run(x-1))atomic_store(&extra_pending,0);}
 monster_after_arrival();
 /* a MONSTERS spawn's outcome; over the game too while the menu is closed */
 {void sho_f1_shadow_frame(void) __attribute__((weak));   /* F1 E5b shadow mode (sho_f1_shadow.c, SHO_BENCH_REC builds): before the recorder's own frame */
  if(sho_f1_shadow_frame)sho_f1_shadow_frame();}
 {void bench_status(const char *text);
  const int spawned=sho_bench_monster_frame(extra_msg,sizeof extra_msg);
  char rec[48];rec[0]=0;
  if(sho_bench_rec_manual_frame(visible,rec,sizeof rec)){
   /* recording: always on screen while the menu is closed, with the last menu outcome */
   if(!visible&&!sho_bench_live){char text[100];snprintf(text,sizeof text,"* %s  %.80s",rec,extra_msg);bench_status(text);}   /* anim1: a running scenario owns the one bottom bar (it says REC ALL itself) */
  }else if(rec[0]&&!sho_bench_live)bench_status(rec);   /* the recorder just turned itself off */
  else if(spawned&&!visible&&!sho_bench_live)bench_status(extra_msg);}
 if(sho_bench_live)sho_bench_frame();else sho_bench_autostart();   /* P0b: autostart.txt */
#endif
}
static uint32_t previous;
int origins_debug_cheat_state(unsigned k);
int game_debug_visible(void){return visible;}
void sho_heap_report(const char *tag) __attribute__((weak));
void game_debug_init(void){
 origins_debug_init();if(sho_heap_report)sho_heap_report("debug-init");
#ifdef SHO_BENCH
 sho_bench_init();   /* reads bench/run.txt once; without it the bench never runs */
#endif
}
static void queue_command(int n){int zero=0;if(!atomic_compare_exchange_strong(&pending,&zero,n))fprintf(stderr,"DEBUG command already pending\n");}
/* Cheats that end the session: the first Cross arms, the second sends. */
static int cheat_needs_confirm(unsigned k){return k==5||k==6;} /* Commit Suicide, Complete Game */
uint64_t run_platform_now_us(void);
/* Held list buttons repeat: the first repeat after 300 ms, then every 60 ms;
 * after 1.5 s of holding, UP/DOWN in a list move 5 rows per repeat. Cross,
 * Circle and Triangle never repeat (they act). */
#define REPEAT_DELAY_US 300000u
#define REPEAT_EVERY_US  60000u
#define REPEAT_FAST_US 1500000u
static uint32_t repeat_held;static uint64_t repeat_since,repeat_next;
static uint32_t repeat_mask(void){
 uint32_t m=SCE_CTRL_UP|SCE_CTRL_DOWN|SCE_CTRL_LEFT|SCE_CTRL_RIGHT;
 if(page==PAGE_RUN&&run_selection==RUNMENU_FROM)m|=SCE_CTRL_SQUARE|SCE_CTRL_TRIANGLE;
#ifdef SHO_BENCH
 if(page==PAGE_RUN&&run_selection==RUNMENU_BENCH_FROM)m|=SCE_CTRL_SQUARE|SCE_CTRL_TRIANGLE;
#endif
 return m;
}
/* Rows UP/DOWN move per press in a long list (teleport, run start room). */
static int list_step=1;
void game_debug_input(uint32_t buttons){
 uint32_t press=buttons&~previous;
 {const uint64_t now=run_platform_now_us();const uint32_t held=buttons&repeat_mask();list_step=1;
  if(!held||held!=repeat_held){repeat_held=held;repeat_since=now;repeat_next=now+REPEAT_DELAY_US;}
  else if(now>=repeat_next){press|=held;repeat_next=now+REPEAT_EVERY_US;if(now-repeat_since>=REPEAT_FAST_US)list_step=5;}}
 const uint32_t combo=SCE_CTRL_LTRIGGER|SCE_CTRL_RTRIGGER|SCE_CTRL_SELECT;
 if((buttons&combo)==combo && (previous&combo)!=combo){visible=!visible;page=PAGE_MAIN;confirm=-1;if(visible)atomic_store(&result,0);/* vrw236: a teleport sent with the menu closed at once (vrw192) left result 1, the next open closed the menu */fprintf(stderr,"DEBUG menu=%d\n",visible);
#ifdef SHO_BENCH
  {extern char sho_bench_status_text[100];if(!sho_bench_running())sho_bench_status_text[0]=0;}   /* the DONE line goes when the menu opens */
#endif
 }
 previous=buttons;if(!visible)return;
#ifndef SHO_RELEASE
 {/* a test crash, internal builds only: the menu open, L+R+START held 3 s -> the console's crash dump */
  static uint64_t crash_since;const uint32_t crash_combo=SCE_CTRL_LTRIGGER|SCE_CTRL_RTRIGGER|SCE_CTRL_START;
  const uint64_t now=run_platform_now_us();
  if((buttons&crash_combo)!=crash_combo)crash_since=0;
  else if(!crash_since)crash_since=now;
  else if(now-crash_since>=3000000u){extern void sho_crash_dump(const char*) __attribute__((noreturn));
   fprintf(stderr,"REL TEST CRASH from the debug menu (L+R+START 3 s)\n");sho_crash_dump("test crash from the debug menu");}}
#endif
 if(press&SCE_CTRL_CIRCLE){confirm=-1;if(page==PAGE_MAIN)visible=0;else page=PAGE_MAIN;return;}
 if(page==PAGE_MAIN){
  while(!main_shown(main_selection))main_selection=(main_selection+1)%MAIN_COUNT;
  if(press&SCE_CTRL_UP)do main_selection=(main_selection+MAIN_COUNT-1)%MAIN_COUNT;while(!main_shown(main_selection));
  if(press&SCE_CTRL_DOWN)do main_selection=(main_selection+1)%MAIN_COUNT;while(!main_shown(main_selection));
  if(press&SCE_CTRL_CROSS){
   if(main_selection==MAIN_FOG){sho_debug_fog_mode=(sho_debug_fog_mode+1)%10;return;}
   if(main_selection==MAIN_PFX){sho_debug_pfx_mode=(sho_debug_pfx_mode+1)%8;return;}
   if(main_selection==MAIN_MSAA){vrw_debug_msaa_off=!vrw_debug_msaa_off;fprintf(stderr,"DEBUG menu MSAA %s\n",vrw_debug_msaa_off?"off":"4x");return;}   /* for the video */
   if(main_selection==MAIN_TRAVIS){sho_debug_travis_mode=(sho_debug_travis_mode+1)%3;return;}
   if(main_selection==MAIN_OTHER){sho_debug_other_mode=!sho_debug_other_mode;fprintf(stderr,"DEBUG menu OTHER MODELS %s\n",sho_debug_other_mode?"psp":"ps2");return;}
   if(main_selection==MAIN_FIGHT){sho_debug_fight_mode=(sho_debug_fight_mode+1)%FIGHT_MODES;return;}
   if(main_selection==MAIN_SPLIT){extern volatile int sho_split_on;sho_split_on=!sho_split_on;return;}
   if(main_selection==MAIN_SMOKE){extern volatile int sho_debug_smoke_skip;sho_debug_smoke_skip=!sho_debug_smoke_skip;return;}   /* vrw189: 0 quarter size (the renderer's), 1 skipped */
   if(main_selection==MAIN_PMC2){extern volatile int sho_pmc2_on __attribute__((weak));if(&sho_pmc2_on)sho_pmc2_on=sho_pmc2_on==0;return;}   /* vrw188k: the player's native tick (player_mc2) or the game's, A/B in place */   /* core split (2026-11-20): the scene on CPU1 or all on the game thread, for an A/B in place */
   if(main_selection==MAIN_VQ){sho_debug_vq_off=!sho_debug_vq_off;{void vrw_queue_off(unsigned who,int off);vrw_queue_off(1u,sho_debug_vq_off);}return;}   /* vrw171 */
   if(main_selection==MAIN_RUN)page=PAGE_RUN;
   else if(main_selection==MAIN_TELEPORT)page=PAGE_TELEPORT;
   else if(main_selection==MAIN_CHEATS)page=PAGE_CHEATS;
#ifdef SHO_BENCH
   else if(main_selection==MAIN_EXTRA){page=PAGE_EXTRA;extra_msg[0]=0;}
#endif
   else page=PAGE_ITEMS;
  }
  return;
 }
#ifdef SHO_BENCH
 if(page==PAGE_EXTRA){
  if(press&SCE_CTRL_UP)extra_selection=(extra_selection+EXTRA_COUNT-list_step)%EXTRA_COUNT;
  if(press&SCE_CTRL_DOWN)extra_selection=(extra_selection+list_step)%EXTRA_COUNT;
  if(press&SCE_CTRL_CROSS){
   int zero=0;
   if(sho_bench_running())snprintf(extra_msg,sizeof extra_msg,"STOP THE BENCH FIRST");
   else if(!atomic_compare_exchange_strong(&extra_pending,&zero,extra_selection+1))snprintf(extra_msg,sizeof extra_msg,"BUSY");
  }
  return;
 }
#endif
 if(page==PAGE_RUN){
  if(press&SCE_CTRL_UP)run_selection=(run_selection+RUNMENU_COUNT-1)%RUNMENU_COUNT;
  if(press&SCE_CTRL_DOWN)run_selection=(run_selection+1)%RUNMENU_COUNT;
  /* The start room: LEFT RIGHT one room, SQUARE TRIANGLE ten (room 0 restarts the intro). */
  if(run_selection==RUNMENU_FROM
#ifdef SHO_BENCH
   ||run_selection==RUNMENU_BENCH_FROM
#endif
  ){
   int step=(press&SCE_CTRL_LEFT?-list_step:0)+(press&SCE_CTRL_RIGHT?list_step:0)+(press&SCE_CTRL_SQUARE?-10:0)+(press&SCE_CTRL_TRIANGLE?10:0);
   if(step){selection=(selection-1+step)%((int)DEBUG_ZONE_COUNT-1);if(selection<0)selection+=(int)DEBUG_ZONE_COUNT-1;selection++;}
   if(selection<1)selection=1;
  }
  if(press&SCE_CTRL_CROSS){
   if(run_selection==RUNMENU_FROM){if(!origins_run_active()){origins_run_start_from(selection);visible=0;}}
   else if(run_selection<=RUNMENU_QUICK&&!origins_run_active()
#ifdef SHO_BENCH
    &&!sho_bench_running()
#endif
   ){origins_run_start(run_selection==RUNMENU_FULL?0:run_selection-1);visible=0;}
   else if(run_selection==RUNMENU_SKIP)origins_run_skip();
   else if(run_selection==RUNMENU_STOP)origins_run_stop();
#ifdef SHO_BENCH
   else if(run_selection==RUNMENU_BENCH){atomic_store(&bench_request,1);visible=0;}
   else if(run_selection==RUNMENU_BENCH_FROM){atomic_store(&bench_request,3);visible=0;}
   else if(run_selection==RUNMENU_BENCH_STOP)atomic_store(&bench_request,2);
#endif
  }
  return;
 }
 if(page==PAGE_ITEMS){
  if(press&SCE_CTRL_UP)item_selection=(item_selection+WEAPON_COUNT-1)%WEAPON_COUNT;
  if(press&SCE_CTRL_DOWN)item_selection=(item_selection+1)%WEAPON_COUNT;
  if(press&SCE_CTRL_CROSS)atomic_store(&give_pending,item_selection+1);
  return;
 }
 if(page==PAGE_CHEATS){
  if(press&(SCE_CTRL_UP|SCE_CTRL_DOWN))confirm=-1;
  if(press&SCE_CTRL_UP)cheat_selection=(cheat_selection+DEBUG_CHEAT_COUNT-1)%DEBUG_CHEAT_COUNT;
  if(press&SCE_CTRL_DOWN)cheat_selection=(cheat_selection+1)%DEBUG_CHEAT_COUNT;
  if(press&SCE_CTRL_CROSS){
   if(cheat_needs_confirm((unsigned)cheat_selection)&&confirm!=cheat_selection)confirm=cheat_selection;
   else{confirm=-1;queue_command(10+cheat_selection);}
  }
  return;
 }
 if(press&SCE_CTRL_UP)selection=(selection+DEBUG_ZONE_COUNT-list_step)%DEBUG_ZONE_COUNT;
 if(press&SCE_CTRL_DOWN)selection=(selection+list_step)%DEBUG_ZONE_COUNT;
 if(press&SCE_CTRL_LEFT)selection=(selection+DEBUG_ZONE_COUNT-10)%DEBUG_ZONE_COUNT;
 if(press&SCE_CTRL_RIGHT)selection=(selection+10)%DEBUG_ZONE_COUNT;
 if(press&SCE_CTRL_CROSS){queue_command(100+selection);visible=0;}   /* vrw192: the menu closes at once (open, its panel cost CPU2 ~30 ms a flip all the load) */
 if(!DEBUG_RELEASE&&(press&SCE_CTRL_TRIANGLE)&&selection>=1&&!origins_run_active()){origins_run_start_from(selection);visible=0;}
 if(press&SCE_CTRL_START)atomic_store(&preset_mode,!atomic_load(&preset_mode));
}
static void line(int x,int y,const char *s){char up[116];unsigned i;for(i=0;s[i]&&i<sizeof up-1;i++)up[i]=(char)toupper((unsigned char)s[i]);up[i]=0;game_text(x,y,up);}
static void row(int i,int selected,const char *text){
 if(selected)game_panel(22,156+i*25,912,22);
 char info[112];snprintf(info,sizeof info,"%c %s",selected?'X':' ',text);line(28,162+i*25,info);
}
/* Cheat names come from the game's own table (record +0). */
static void cheat_name(unsigned k,char *out,size_t n){
 uint32_t name=psp_read32(DEBUG_CHEAT_TABLE+k*0x18);unsigned i=0;
 if(name>=PSP_RAM_BASE && name<PSP_RAM_BASE+PSP_RAM_SIZE-32)for(;i<n-1;i++){char c=(char)psp_read8(name+i);if(!c)break;out[i]=c;}
 if(!i)i=(unsigned)snprintf(out,n,"CHEAT %u",k);
 out[i<n?i:n-1]=0;
}
/* The current room for the top bar: zone manager (089EF088) +12 -> active zone
 * object, +140 -> its name. Desktop probe after teleports: SA_1_MommasRoom_D
 * and SA_1_DoctorsOffice there (+72/+76 hold the entry filter zone). The
 * catalogue adds the area. Empty while no zone is loaded. */
const char *game_debug_location(char *out,size_t n){
 static uint32_t cached_name;static char cached[96];
 out[0]=0;if(n<2)return out;
 #define IN_RAM(a) ((a)>=PSP_RAM_BASE&&(a)<PSP_RAM_BASE+PSP_RAM_SIZE-256u)
 const uint32_t m=psp_read32(0x089EF088u);if(!IN_RAM(m))return out;
 const uint32_t z=psp_read32(m+12);if(!IN_RAM(z))return out;
 const uint32_t name=psp_read32(z+140);if(!IN_RAM(name))return out;
 #undef IN_RAM
 char zone[48];unsigned k=0;
 for(;k<sizeof zone-1;k++){char c=(char)psp_read8(name+k);if(!c)break;if(c<32||c>126){k=0;break;}zone[k]=c;}
 zone[k]=0;if(k<3)return out;
 if(name!=cached_name||strncmp(cached,zone,k)){
  const char *group="";
  for(unsigned i=0;i<DEBUG_ZONE_COUNT;i++)if(!strcmp(debug_zones[i].zone,zone)){group=debug_zones[i].group;break;}
  snprintf(cached,sizeof cached,"%s%s%s",zone,group[0]?"  ":"",group);
  for(char *c=cached;*c;c++)*c=(char)toupper((unsigned char)*c);
  cached_name=name;
 }
 snprintf(out,n,"%s",cached);return out;
}
#ifdef SHO_BENCH
/* rec1: REC ALL coverage per character type seen (sho_rec_sim.c): clips seen/total, graph
 * states seen/total, over the game above the status line (its own block: the overlay build
 * rewrites the status block, prepare_overlay_native.py) */
static void rec_cov_draw(void){
 extern char sho_rec_cov_text[6][100] __attribute__((weak));
 if(!sho_rec_cov_text||sho_bench_rec_manual_on()!=1)return;
 int n=0;while(n<6&&sho_rec_cov_text[n][0])n++;
 for(int k=0;k<n;k++){game_panel(0,519-25*(n-k),960,25);line(12,526-25*(n-k),sho_rec_cov_text[k]);}
}
#endif
void game_debug_draw(void){
 char info[112];
 fight_test_frame();   /* vrw153d */
#ifdef SHO_BENCH
 (void)rec_cov_draw;   /* rec3: only the one top and one bottom bar over the game; coverage goes to the log (REC STAT / SREC close) */
#endif
 if(!visible){
  if(origins_run_status(info,sizeof info)[0]){game_panel(0,519,960,25);line(12,526,info);}
#ifdef SHO_BENCH
  else{extern char sho_bench_status_text[100];if(sho_bench_status_text[0]){game_panel(0,519,960,25);line(12,526,sho_bench_status_text);}}
#endif
  return;
 }
 game_panel(12,42,930,page==PAGE_MAIN&&!DEBUG_RELEASE?474:450);
 snprintf(info,sizeof info,"PENDING %d    LOADING %d    RESULT %d",atomic_load(&pending),atomic_load(&busy),atomic_load(&result));
 if(page==PAGE_MAIN){
  line(26,54,"SHO DEBUG    L R SELECT OR CIRCLE TO CLOSE");
  line(26,78,"DPAD SELECT   CROSS OPEN");if(!DEBUG_RELEASE)line(26,126,info);
  for(int i=0,shown=0;i<MAIN_COUNT;i++){
   if(!main_shown(i))continue;
   char text[96];snprintf(text,sizeof text,"%s%s",main_items[i],i==MAIN_RUN&&origins_run_active()?"   (RUNNING)":i==MAIN_FOG?fog_mode_names[sho_debug_fog_mode%10]:i==MAIN_PFX?pfx_mode_names[sho_debug_pfx_mode%8]:i==MAIN_TRAVIS?travis_mode_names[sho_debug_travis_mode%3]:i==MAIN_OTHER?other_mode_names[sho_debug_other_mode&1]:i==MAIN_FIGHT?fight_mode_names[sho_debug_fight_mode%FIGHT_MODES]:i==MAIN_VQ?(sho_debug_vq_off?": OFF (ALL ON THE GAME THREAD)":": ON (CPU1+2)"):i==MAIN_SPLIT?(split_on_now()?": ON (SCENE ON CPU1)":": OFF (ALL ON CPU0)"):i==MAIN_PMC2?(pmc2_on_now()?": ON (NATIVE)":": OFF (GAME CODE)"):i==MAIN_MSAA?(vrw_debug_msaa_off?": OFF":": 4X"):i==MAIN_SMOKE?(smoke_skip_now()?": SKIPPED":": QUARTER SIZE (NEW)"):"");
   row(shown++,i==main_selection,text);
  }
 }else if(page==PAGE_RUN){
  line(26,54,"AUTO RUN    CIRCLE BACK");
  int from_row=run_selection==RUNMENU_FROM;
#ifdef SHO_BENCH
  from_row|=run_selection==RUNMENU_BENCH_FROM;
#endif
  line(26,78,from_row?"ROOM  LEFT RIGHT 1   SQUARE TRIANGLE 10   CROSS START":"INVINCIBILITY ON   REPORT UX0 DATA SHO NATIVE RUN");
  char status[112];origins_run_status(status,sizeof status);
#ifdef SHO_BENCH
  if(!status[0]&&bench_msg[0])snprintf(status,sizeof status,"%.90s%s",bench_msg,sho_bench_running()?"   (BENCH RUNNING)":"");
#endif
  line(26,100,status[0]?status:"NOT RUNNING");if(!DEBUG_RELEASE)line(26,126,info);
  for(int i=0;i<RUNMENU_COUNT;i++){
   char text[96];
   int room_row=i==RUNMENU_FROM;
#ifdef SHO_BENCH
   room_row|=i==RUNMENU_BENCH_FROM;
#endif
   if(room_row){int z=selection<1?1:selection;snprintf(text,sizeof text,"%s %03d %s %s",run_items[i],z,debug_zones[z].group,debug_zones[z].label);}
   else snprintf(text,sizeof text,"%s",run_items[i]);
   row(i,i==run_selection,text);
  }
#ifdef SHO_BENCH
 }else if(page==PAGE_EXTRA){
  line(26,54,"EXTRA ZONES, CUTSCENES, MONSTERS    CIRCLE BACK");
  line(26,78,"CROSS: ZONE ENTER  IGC PLAY  MONSTER SPAWN  UP FROM TOP: REC MODE");
  line(26,100,extra_msg[0]?extra_msg:"NOT IN THE TELEPORT LIST");if(!DEBUG_RELEASE)line(26,126,info);
  int first=extra_selection-5;if(first<0)first=0;if(first+12>EXTRA_COUNT)first=EXTRA_COUNT-12;if(first<0)first=0;
  for(int i=0;i<12&&first+i<EXTRA_COUNT;i++){const extra_row *r=&extra_rows[first+i];char text[96];const int zr=r->kind!='C';
   if(r->kind=='R'){const int m=sho_bench_rec_manual_on();
    if(m)snprintf(text,sizeof text,"%s   NOW %s, %u FRAMES",r->label,m==1?"ALL (F1-F4)":m==3?"F2-F4 ONLY":"F1 ONLY",sho_bench_rec_manual_frames());
    else snprintf(text,sizeof text,"%s   NOW OFF",r->label);}
   else snprintf(text,sizeof text,"%s%.34s  %.26s%s%.20s",r->kind=='M'?"MONSTER ":r->kind=='B'?"BOSS ":"",r->label,r->zone,zr?" FROM ":"",zr?r->filter:"");
   row(i,first+i==extra_selection,text);}
#endif
 }else if(page==PAGE_ITEMS){
  line(26,54,"ITEMS AND WEAPONS    CIRCLE BACK");
  line(26,78,"DPAD SELECT   CROSS GIVE (GUNS COME WITH AMMO)");if(!DEBUG_RELEASE)line(26,126,info);
  int first=item_selection-5;if(first<0)first=0;if(first+12>WEAPON_COUNT)first=WEAPON_COUNT-12;if(first<0)first=0;
  for(int i=0;i<12&&first+i<WEAPON_COUNT;i++){const int k=first+i;char text[96];
   snprintf(text,sizeof text,"%s%s",weapon_items[k][0],weapon_items[k][1]?"   + AMMO":"");row(i,k==item_selection,text);}
 }else if(page==PAGE_CHEATS){
  line(26,54,"CHEATS    CIRCLE BACK");
  line(26,78,"DPAD SELECT   CROSS TOGGLE OR RUN");
  line(26,100,"SUICIDE AND COMPLETE GAME NEED CROSS TWICE");if(!DEBUG_RELEASE)line(26,126,info);
  for(unsigned k=0;k<DEBUG_CHEAT_COUNT;k++){
   char name[40],text[96];cheat_name(k,name,sizeof name);int state=origins_debug_cheat_state(k);
   snprintf(text,sizeof text,"%-24s %s",name,confirm==(int)k?"PRESS CROSS AGAIN":state<0?"ACTION":state?"ON":"OFF");
   row((int)k,(int)k==cheat_selection,text);
  }
 }else{
  line(26,54,"TELEPORT    CIRCLE BACK");
  line(26,78,"DPAD SELECT   LEFT RIGHT PAGE   CROSS TELEPORT   TRIANGLE FULL RUN FROM HERE");
  snprintf(info,sizeof info,"START PRESET %s    PENDING %d    LOADING %d    RESULT %d",atomic_load(&preset_mode)?"ON":"OFF",atomic_load(&pending),atomic_load(&busy),atomic_load(&result));if(!DEBUG_RELEASE)line(26,126,info);
  int first=selection-5;if(first<0)first=0;
  if(first+12>(int)DEBUG_ZONE_COUNT)first=(int)DEBUG_ZONE_COUNT-12;
  for(int i=0;i<12;i++){const debug_zone *z=&debug_zones[first+i];
   char text[96];snprintf(text,sizeof text,"%03d %s %s",first+i,z->group,z->label);row(i,first+i==selection,text);
  }
 }
 if(atomic_load(&result)==1){visible=0;atomic_store(&result,0);}
}

#ifndef SHO_DEBUG_TEST
/* Vita side of auto_run.inc. */
#include <malloc.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/sysmem.h>
uint64_t run_platform_now_us(void){return sceKernelGetProcessTimeWide();}
const char *run_platform_dir(void){static int made;if(!made){sceIoMkdir("ux0:data/sho_native/run",0777);made=1;}return "ux0:data/sho_native/run";}
void run_platform_snapshot(void){extern volatile int sho_snapshot_request;sho_snapshot_request=1;}
void run_platform_memory(uint32_t out[4]){
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};
 if(!sceKernelGetFreeMemorySize(&m)){out[0]=m.size_user;out[1]=m.size_cdram;out[2]=m.size_phycont;}
 out[3]=(uint32_t)mallinfo().uordblks;
}
unsigned run_platform_shader_compiles(void){extern unsigned sho_shader_compiles;return sho_shader_compiles;}
int run_platform_menu_visible(void){return visible;}
/* Heap accounting exists only in SHO_HEAPTRACK builds (heap_track.c). */
void sho_heap_report(const char *tag) __attribute__((weak));
void run_platform_point_report(const char *tag){if(sho_heap_report)sho_heap_report(tag);}
/* Buttons the automatic run presses (e.g. Circle to close a map left open),
 * merged into the pad state by game_input_tick until the deadline. */
static volatile uint32_t run_inject_buttons;static volatile uint64_t run_inject_until;
void run_platform_press(uint32_t buttons,unsigned ms){run_inject_until=sceKernelGetProcessTimeWide()+ms*1000ull;run_inject_buttons=buttons;}
/* Resets the auto-suspend, OLED-off and dimming timers (as a video player does). */
void run_platform_keep_awake(void){sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);}
uint32_t origins_run_inject_buttons(void){return sceKernelGetProcessTimeWide()<run_inject_until?run_inject_buttons:0;}
#endif
