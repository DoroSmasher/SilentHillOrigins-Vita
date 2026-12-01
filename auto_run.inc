/* Automatic location run (shared by the desktop debug host and the Vita port;
 * included by debug_host.c just before origins_debug_frame).
 *
 * Every point of the debug zone catalogue is visited through the same command
 * path as the menu (pending = 100 + zone, original boot preset), lap after
 * lap. Per point the run records, separately: the load (command to drained
 * transition), the in-game cutscene time after arrival, and a steady
 * measurement window (frame times, slow-frame counts, the active camera and
 * whether L can recentre it, shaders compiled, memory). Rows go to a CSV,
 * one per point and lap, so a lap-to-lap comparison of the same point shows
 * resources that are not released by transitions.
 *
 * Anomalies (very slow frames, stalls, a shader compiled during the steady
 * window, a camera of unknown class, a load timeout) are logged as RUN
 * ANOMALY lines and, at most once per point and RUN_SNAPSHOT_LIMIT per run,
 * request a full render-target snapshot.
 *
 * progress.txt is rewritten when a point starts and when it ends. If the game
 * stops during a point, the next launch resumes the run after the intro and
 * records that point as crash_or_hang.
 *
 * Platform functions (desktop: debug_host.c, Vita: debug.c):
 *  run_platform_now_us, run_platform_dir, run_platform_snapshot,
 *  run_platform_memory (free user/cdram/phycont, native heap in use),
 *  run_platform_shader_compiles (cumulative real compiles, cache misses). */
uint64_t run_platform_now_us(void);
const char *run_platform_dir(void);
void run_platform_snapshot(void);
void run_platform_memory(uint32_t out[4]);
unsigned run_platform_shader_compiles(void);
int run_platform_menu_visible(void);
void run_platform_point_report(const char *tag);   /* e.g. heap accounting, may be empty */
void run_platform_press(uint32_t buttons,unsigned ms); /* inject pad buttons for ms */
void run_platform_keep_awake(void);   /* the console must not dim, sleep or suspend during a run */

#define RUN_SETTLE_US      1000000ull   /* after the load drained (vrw136: 1 s + the 9 s window = 10 s in a zone after its cutscene) */
#define RUN_IGC_MAX_US    90000000ull   /* cutscene after arrival, then measure anyway */
#define RUN_MEASURE_US     6000000ull   /* steady window, wall time (not frames) */
#define RUN_LOAD_MAX_US  120000000ull
/* A steady frame is slow above max(RUN_SLOW_MIN_US, 2.5 x the point's mean so
 * far) and a stall above max(RUN_STALL_US, 5 x mean): heavy places (e.g.
 * SA_1_Mezzanine, ~200 ms per ordinary frame) are not anomalies by themselves. */
#define RUN_SLOW_MIN_US     100000u
#define RUN_STALL_US       1000000u
#define RUN_JUDGE_FRAMES         8u   /* frames needed before the mean is used */
#define RUN_SNAPSHOT_LIMIT 10   /* each is every render target, tens of MB */
#define RUN_MAX_FRAMES     4096
#define RUN_QUICK_POINTS   12

enum {RUN_OFF,RUN_WAIT_GAME,RUN_TELEPORT,RUN_LOADING,RUN_SETTLE,RUN_MEASURE,RUN_DONE};
enum {RUN_MODE_FULL,RUN_MODE_STRESS,RUN_MODE_QUICK};
static const char *const run_phase_name[]={"OFF","WAIT GAME","TELEPORT","LOADING","SETTLE","MEASURE","DONE"};
static const char *const run_mode_name[]={"full","stress","quick"};
/* Representative points for the quick memory stress (outdoor, rooms, each area). */
static const int run_quick_points[RUN_QUICK_POINTS]={1,12,32,198,199,38,41,103,112,150,166,212};
static struct {
 int phase,mode,laps,lap,point,points,skip,stop,resumed;
 uint64_t phase_at,command_at,last_frame,load_us,igc_us;
 unsigned frames,igc_frames,over50,over100,slow,stalls,snapshots_point,snapshots_run,shaders_at_start,unknown_camera;
 uint32_t frame_us[RUN_MAX_FRAMES];uint64_t sum_us;uint32_t max_us;
 int camera_class,recenter,menu_seen;char status[24];
 uint64_t ui_since,ui_pressed_at;unsigned ui_presses,ui_logged;
 unsigned discard_frames,restarts;
 uint64_t notready_since;
} run;

int origins_run_active(void){return run.phase!=RUN_OFF&&run.phase!=RUN_DONE;}
/* Full/stress runs visit every catalogue zone from 1 (zone 0 restarts the
 * intro) except repeats of a place already measured: 198, 207 and 209 load
 * TO_HO (outside the hospital) with the same bench/map cutscene. */
static const int run_full_skip[]={198,207,209};
static int run_skipped(int zone){for(unsigned i=0;i<sizeof run_full_skip/sizeof *run_full_skip;i++)if(run_full_skip[i]==zone)return 1;return 0;}
static int run_full_zone(int point){int z=1;for(;z<(int)DEBUG_ZONE_COUNT;z++)if(!run_skipped(z)&&point--==0)break;return z;}
static int run_point_zone(int point){return run.mode==RUN_MODE_QUICK?run_quick_points[point]:run_full_zone(point);}
static int run_point_count(void){return run.mode==RUN_MODE_QUICK?RUN_QUICK_POINTS:(int)DEBUG_ZONE_COUNT-1-(int)(sizeof run_full_skip/sizeof *run_full_skip);}
static void run_path(char *out,size_t n,const char *leaf){snprintf(out,n,"%s/%s",run_platform_dir(),leaf);}
static void run_save_progress(int in_point){
 char path[256];run_path(path,sizeof path,"progress.txt");FILE *f=fopen(path,"w");if(!f)return;
 fprintf(f,"SHO_RUN 1 mode=%d laps=%d lap=%d point=%d in_point=%d snapshots=%u\n",run.mode,run.laps,run.lap,run.point,in_point,run.snapshots_run);fclose(f);
}
static void run_clear_progress(void){char path[256];run_path(path,sizeof path,"progress.txt");remove(path);}
/* Active camera: index word 089FD9A8 into the zone manager's list at 089FDA78;
 * class by the vtable at object+60. L recentres only a CConstraintCamera with
 * byte +660 set and word +588 clear (slot 13 body 08819BE0). */
static const struct {uint32_t vt;const char *name;} run_cameras[]={
 {0x08CF9958u,"base"},{0x08CF9B00u,"constraint"},{0x08CF9BD0u,"controller"},{0x08CF9D10u,"fma"},
 {0x08CF9DE0u,"follow"},{0x08CF9F70u,"static"},{0x08CFA038u,"tnf"},{0x08D00D08u,"igc"}};
static int run_camera(int *recenter){
 *recenter=0;uint32_t index=psp_read32(0x089FD9A8u);if(index>=64)return -1;
 uint32_t cam=psp_read32(0x089FDA78u+index*4);if(!object(cam,700))return -1;
 uint32_t vt=psp_read32(cam+60);
 for(int k=0;k<(int)(sizeof run_cameras/sizeof *run_cameras);k++)if(vt==run_cameras[k].vt){
  if(k==1)*recenter=psp_read8(cam+660)&&!psp_read32(cam+588);
  return k;
 }
 return -2;
}
static void run_anomaly(const char *kind,uint32_t value){
 int zone=run_point_zone(run.point);
 fprintf(stderr,"RUN ANOMALY kind=%s value=%u lap=%d point=%d zone=%d %s/%s\n",kind,value,run.lap,run.point,zone,debug_zones[zone].group,debug_zones[zone].label);
 if(!run.snapshots_point&&run.snapshots_run<RUN_SNAPSHOT_LIMIT){
  run.snapshots_point++;run.snapshots_run++;run_platform_snapshot();
  run.discard_frames=4;   /* the capture stalls the next frames: restart the steady window after them */
  fprintf(stderr,"RUN SNAPSHOT lap=%d point=%d zone=%d reason=%s n=%u\n",run.lap,run.point,zone,kind,run.snapshots_run);
 }
}
static int run_cmp(const void *a,const void *b){uint32_t x=*(const uint32_t *)a,y=*(const uint32_t *)b;return x<y?-1:x>y;}
/* vrw134: an in-engine cutscene is on from IGCStart to IGCEnd (prepare_msglog.py; at most RUN_IGC_MAX_US): the run
 * waits for its end (it used to see only the "igc" camera class, and after 10 s of another cutscene camera pressed
 * Circle, which ended the cutscene), then settles and measures. The frame breakdown of a point (VRW POINT) is the
 * driver's, over the measuring window. Weak: the desktop build has neither. */
extern volatile uint32_t sho_igc_on __attribute__((weak));
extern volatile uint64_t sho_igc_since __attribute__((weak));
extern void vrw_point_begin(void) __attribute__((weak));
extern void vrw_point_end(const char *label, unsigned zone) __attribute__((weak));
static int run_igc(uint64_t now){ return &sho_igc_on && &sho_igc_since && sho_igc_on && now - sho_igc_since < RUN_IGC_MAX_US; }
/* vrw134: a film (FMV) playing for 1.5 s is skipped as the player does: Start, then Circle 0.7 s later; still playing
 * 3 s after: again. In-engine cutscenes are not skipped (run_igc). */
static void run_skip_movie(uint64_t now){
 static uint64_t seen,pressed;static int step;
 if(!origins_movie_active()){seen=0;step=0;return;}
 if(!seen){seen=now;return;}
 if(now-seen<1500000ull)return;
 if(step==0){run_platform_press(0x0008u,150);step=1;pressed=now;fprintf(stderr,"RUN MOVIE_SKIP start\n");return;}   /* PSP_CTRL_START */
 if(step==1&&now-pressed>700000ull){run_platform_press(0x2000u,150);step=2;pressed=now;fprintf(stderr,"RUN MOVIE_SKIP circle\n");return;}
 if(step==2&&now-pressed>3000000ull){step=0;seen=now;}
}
static void run_write_row(const char *status){
 if(vrw_point_end&&!strcmp(status,"measured")){const int zz=run_point_zone(run.point);vrw_point_end(debug_zones[zz].label,(unsigned)zz);}   /* vrw134 */
 char path[256];run_path(path,sizeof path,"run.csv");
 FILE *f=fopen(path,"r");int header=!f;if(f)fclose(f);
 f=fopen(path,"a");if(!f)return;
 if(header)fprintf(f,"mode,lap,point,zone,group,label,zone_name,status,load_ms,igc_ms,frames,avg_ms,p50_ms,p95_ms,p99_ms,max_ms,over50,over100,slow,stalls,camera,recenter,shaders,snapshots,menu,free_user,free_cdram,free_phycont,heap_used,guest_free,window_restarts\n");
 int zone=run_point_zone(run.point);const debug_zone *z=&debug_zones[zone];
 unsigned n=run.frames<RUN_MAX_FRAMES?run.frames:RUN_MAX_FRAMES;
 qsort(run.frame_us,n,sizeof *run.frame_us,run_cmp);
 #define RUN_PCT(p) (n?run.frame_us[(unsigned)((n-1)*(p)/100)]/1000.:0.)
 uint32_t mem[4]={0};run_platform_memory(mem);
 fprintf(f,"%s,%d,%d,%d,%s,%s,%s,%s,%.1f,%.1f,%u,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%u,%u,%u,%s,%d,%u,%u,%d,%u,%u,%u,%u,%u,%u\n",
  run_mode_name[run.mode],run.lap+1,run.point,zone,z->group,z->label,z->zone,status,run.load_us/1000.,run.igc_us/1000.,run.frames,
  run.frames?run.sum_us/1000./run.frames:0.,RUN_PCT(50),RUN_PCT(95),RUN_PCT(99),run.max_us/1000.,run.over50,run.over100,run.slow,run.stalls,
  run.camera_class>=0?run_cameras[run.camera_class].name:run.camera_class==-2?"unknown":"none",run.recenter,
  run_platform_shader_compiles()-run.shaders_at_start,run.snapshots_point,run.menu_seen,mem[0],mem[1],mem[2],mem[3],psp_sysmem_free(),run.restarts);
 #undef RUN_PCT
 fclose(f);
 {char tag[96];snprintf(tag,sizeof tag,"lap%d-point%d-%s",run.lap+1,run.point,z->zone);run_platform_point_report(tag);}
 fprintf(stderr,"RUN POINT lap=%d point=%d zone=%d %s/%s status=%s load_ms=%.0f igc_ms=%.0f frames=%u avg_ms=%.2f max_ms=%.1f camera=%s recenter=%d free_user=%u free_cdram=%u heap_used=%u\n",
  run.lap+1,run.point,zone,z->group,z->label,status,run.load_us/1000.,run.igc_us/1000.,run.frames,run.frames?run.sum_us/1000./run.frames:0.,run.max_us/1000.,
  run.camera_class>=0?run_cameras[run.camera_class].name:"none",run.recenter,mem[0],mem[1],mem[3]);
}
static void run_next_point(void){
 if(++run.point>=run.points){run.point=0;if(++run.lap>=run.laps){run.phase=RUN_DONE;run_clear_progress();fprintf(stderr,"RUN DONE mode=%s laps=%d snapshots=%u\n",run_mode_name[run.mode],run.laps,run.snapshots_run);return;}}
 run.phase=RUN_TELEPORT;
}
/* Desktop test bounds (SHO_RUN_LAPS, SHO_RUN_POINTS); absent on the Vita. */
static void run_test_bounds(int laps_too){
 const char *l=getenv("SHO_RUN_LAPS"),*p=getenv("SHO_RUN_POINTS");
 if(laps_too&&l&&atoi(l)>0)run.laps=atoi(l);
 if(p&&atoi(p)>0&&atoi(p)<run.points)run.points=atoi(p);
}
void origins_run_start(int mode){
 if(origins_run_active())return;
 memset(&run,0,sizeof run);run.mode=mode;run.laps=mode==RUN_MODE_FULL?1:mode==RUN_MODE_STRESS?3:5;
 run.points=run_point_count();run.phase=RUN_WAIT_GAME;
 run_test_bounds(1);
 char path[256];run_path(path,sizeof path,"run.csv");remove(path);
 fprintf(stderr,"RUN START mode=%s laps=%d points=%d\n",run_mode_name[mode],run.laps,run.points);
}
/* A full run that starts at a chosen zone and goes to the last one (zones
 * before it are not visited); a skipped zone starts at the next one. */
void origins_run_start_from(int zone){
 if(origins_run_active())return;
 if(zone<1)zone=1;
 origins_run_start(RUN_MODE_FULL);if(zone-1>=run.points)return;
 int point=0;for(int z=1;z<zone;z++)if(!run_skipped(z))point++;
 run.point=point;
 fprintf(stderr,"RUN FROM zone=%d point=%d %s/%s\n",zone,run.point,debug_zones[zone].group,debug_zones[zone].label);
}
void origins_run_skip(void){if(origins_run_active())run.skip=1;}
void origins_run_stop(void){if(origins_run_active())run.stop=1;}
const char *origins_run_status(char *out,size_t n){
 if(run.phase==RUN_OFF){if(n)out[0]=0;return out;}
 if(run.phase==RUN_DONE){snprintf(out,n,"RUN DONE  %s  %d LAPS  %d POINTS  FINISHED  LOGS READY",run_mode_name[run.mode],run.laps,run.points);return out;}
 int zone=run_point_zone(run.point);
 snprintf(out,n,"RUN %s LAP %d/%d POINT %d/%d %s %s%s",run_mode_name[run.mode],run.lap+1,run.laps,run.point+1,run.points,debug_zones[zone].zone,run_phase_name[run.phase],run.resumed?" RESUMED":"");
 return out;
}
/* On the first frame: a progress file left by an interrupted run resumes it. */
static void run_resume_check(void){
 static int checked;if(checked)return;checked=1;
 char path[256];run_path(path,sizeof path,"progress.txt");FILE *f=fopen(path,"r");
 if(!f){const char *m=getenv("SHO_RUN_MODE");if(m)origins_run_start(atoi(m));return;} /* desktop automation */
 int mode,laps,lap,point,in_point;unsigned snaps;
 int ok=fscanf(f,"SHO_RUN 1 mode=%d laps=%d lap=%d point=%d in_point=%d snapshots=%u",&mode,&laps,&lap,&point,&in_point,&snaps)==6;fclose(f);
 if(!ok||mode<0||mode>2||laps<1||lap<0||lap>=laps||point<0)return;
 memset(&run,0,sizeof run);run.mode=mode;run.laps=laps;run.lap=lap;run.point=point;run.points=run_point_count();run.snapshots_run=snaps;run.resumed=1;
 run_test_bounds(0);
 if(run.point>=run.points)return;
 fprintf(stderr,"RUN RESUME mode=%s lap=%d point=%d interrupted=%d\n",run_mode_name[mode],lap+1,point,in_point);
 if(in_point){run.camera_class=-1;run_write_row("crash_or_hang");run_next_point();if(run.phase==RUN_DONE)return;}
 run.phase=RUN_WAIT_GAME;
}
/* A map or menu left open (e.g. the map pickup scene opens the map) keeps the
 * game out of its gameplay flow state 0x1B, so no teleport can start (desktop
 * probe at TO_HO: the cutscene map is flow state 2, the Select map state 1,
 * Circle returns to 0x1B). The map opens right after a load, while the debug
 * command is still busy, so this runs in every phase after the load drained,
 * not only between points. When
 * that lasts 10 s with the loader idle, no FMV and no cutscene camera, press
 * Circle (closes the map/menu in Origins) every 3 s and log it once. */
/* SETTLE/MEASURE outside gameplay: close what is open; after RUN_IGC_MAX_US
 * give the point up (row "not_gameplay") so a stuck screen cannot hang the run. */
static int run_not_gameplay(uint64_t now){
 if(!run.notready_since){run.notready_since=now;return 0;}
 if(now-run.notready_since<RUN_IGC_MAX_US)return 0;
 run_anomaly("not_gameplay_ms",(uint32_t)((now-run.notready_since)/1000));
 run_write_row("not_gameplay");run_save_progress(0);run_next_point();return 1;
}
static void run_close_ui(int game_ready,uint64_t now){
 uint32_t manager=psp_read32(0x089EF088u),flow=psp_read32(0x089EFEB0u);
 int recenter,cls=run_camera(&recenter);
 int loading=!object(manager,200)||psp_read32(manager+24)!=0;
 if(game_ready||loading||origins_movie_active()||cls==7||run_igc(now)||!object(flow,340)){run.ui_since=0;return;}
 if(!run.ui_since){run.ui_since=now;return;}
 if(now-run.ui_since<10000000ull||now-run.ui_pressed_at<3000000ull)return;
 if(!run.ui_logged){run.ui_logged=1;run_anomaly("ui_open_flow_state",psp_read32(flow+156));}
 run.ui_pressed_at=now;run.ui_presses++;run_platform_press(0x2000u,150);   /* PSP_CTRL_CIRCLE */
 fprintf(stderr,"RUN UI_CLOSE press=%u flow_state=%08X camera=%d\n",run.ui_presses,psp_read32(flow+156),cls);
}
/* Called once per guest frame (088DBFCC), before the menu's readiness checks. */
static void auto_run_frame(int game_ready){
 run_resume_check();
 if(!origins_run_active())return;
 const uint64_t now=run_platform_now_us();
 {static uint64_t awake;if(now-awake>1000000ull){awake=now;run_platform_keep_awake();}}
 const uint32_t frame_us=run.last_frame?(uint32_t)(now-run.last_frame):0;run.last_frame=now;
 if(run.stop){fprintf(stderr,"RUN STOP lap=%d point=%d\n",run.lap+1,run.point);run.phase=RUN_OFF;run_clear_progress();return;}
 if(run_platform_menu_visible())run.menu_seen=1;
 switch(run.phase){
 case RUN_WAIT_GAME:
  run_close_ui(game_ready,now);
  if(game_ready&&!atomic_load(&busy)){
   /* Invincibility for the whole run: the game's own cheat record 1. */
   if(origins_debug_cheat_state(1)==0){int zero=0;atomic_compare_exchange_strong(&pending,&zero,11);return;}
   run.phase=RUN_TELEPORT;
  }
  return;
 case RUN_TELEPORT:{
  if(!atomic_load(&busy))run_close_ui(game_ready,now);
  if(!game_ready||atomic_load(&busy)||atomic_load(&pending))return;
  run.ui_presses=run.ui_logged=0;run.ui_since=0;
  int zone=run_point_zone(run.point);
  run.load_us=run.igc_us=0;run.frames=run.igc_frames=run.over50=run.over100=run.slow=run.stalls=0;run.sum_us=0;run.max_us=0;
  run.snapshots_point=0;run.skip=0;run.menu_seen=0;run.discard_frames=run.restarts=0;run.notready_since=0;run.camera_class=-1;run.recenter=0;
  atomic_store(&preset_mode,1);int zero=0;
  if(!atomic_compare_exchange_strong(&pending,&zero,100+zone))return;
  run.command_at=run.phase_at=now;run.phase=RUN_LOADING;run_save_progress(1);
  fprintf(stderr,"RUN TELEPORT lap=%d point=%d zone=%d %s/%s\n",run.lap+1,run.point,zone,debug_zones[zone].group,debug_zones[zone].label);
  return;}
 case RUN_LOADING:
  if(now-run.command_at>RUN_LOAD_MAX_US){run_anomaly("load_timeout",(uint32_t)((now-run.command_at)/1000));run.load_us=now-run.command_at;run_write_row("load_timeout");run_save_progress(0);run_next_point();return;}
  /* The load ends when the game's loader queue drains (game_ready); the menu
   * then keeps busy for a fixed guard, which is not load time. Cutscene time
   * after arrival counts from the drain. */
  if(!run.load_us&&!atomic_load(&pending)&&atomic_load(&busy)&&game_ready&&now-run.command_at>100000)run.load_us=now-run.command_at;
  run_skip_movie(now);   /* vrw136: also before the load drained (a film plays while the loader is busy) */
  if(run.load_us){int recenter;if(run_camera(&recenter)==7||origins_movie_active()){run.igc_us+=frame_us;run.igc_frames++;}else run_close_ui(game_ready,now);}
  if(atomic_load(&pending)||atomic_load(&busy)||!game_ready)return;
  if(!run.load_us)run.load_us=now-run.command_at;
  run.phase=RUN_SETTLE;run.phase_at=now;
  if(origins_debug_cheat_state(1)==0){int zero=0;atomic_compare_exchange_strong(&pending,&zero,11);} /* the preset may reset it */
  return;
 case RUN_SETTLE:{
  int recenter,cls=run_camera(&recenter);
  run_skip_movie(now);   /* vrw134 */
  /* An arrival cutscene (IGC camera or FMV) is timed apart from the steady window. */
  if((cls==7||run_igc(now)||origins_movie_active())&&run.igc_us<RUN_IGC_MAX_US){run.igc_us+=frame_us;run.igc_frames++;run.phase_at=now;return;}
  if(run.skip){run_write_row("skipped");run_save_progress(0);run_next_point();return;}
  if(!game_ready){run_close_ui(game_ready,now);run.phase_at=now;run_not_gameplay(now);return;}   /* settle in gameplay only */
  run.notready_since=0;
  if(now-run.phase_at<RUN_SETTLE_US)return;
  run.phase=RUN_MEASURE;run.phase_at=now;run.shaders_at_start=run_platform_shader_compiles();run.last_frame=now;
  if(vrw_point_begin)vrw_point_begin();   /* vrw134 */
  run.camera_class=cls;run.recenter=recenter;
  if(cls==-2)run_anomaly("unknown_camera",psp_read32(psp_read32(0x089FDA78u+psp_read32(0x089FD9A8u)*4)+60));
  return;}
 case RUN_MEASURE:
  if(run.skip){run_write_row("skipped");run_save_progress(0);run_next_point();return;}
  /* A map or menu opened during the window: close it and measure again from
   * the start, so the row never describes a menu screen. */
  if(!game_ready){run_close_ui(game_ready,now);if(run.frames){run.frames=run.over50=run.over100=0;run.sum_us=0;run.max_us=0;run.restarts++;}run.phase_at=now;run_not_gameplay(now);return;}
  run.notready_since=0;
  if(run.discard_frames){
   if(--run.discard_frames==0){
    run.frames=run.over50=run.over100=0;run.sum_us=0;run.max_us=0;run.phase_at=now;run.restarts++;
    run.shaders_at_start=run_platform_shader_compiles();
   }
   return;
  }
  if(frame_us){
   const uint64_t mean=run.frames>=RUN_JUDGE_FRAMES?run.sum_us/run.frames:0;
   const uint64_t slow_us=mean*5/2>RUN_SLOW_MIN_US?mean*5/2:RUN_SLOW_MIN_US,stall_us=mean*5>RUN_STALL_US?mean*5:RUN_STALL_US;
   if(run.frames<RUN_MAX_FRAMES)run.frame_us[run.frames]=frame_us;
   run.frames++;run.sum_us+=frame_us;if(frame_us>run.max_us)run.max_us=frame_us;
   if(frame_us>50000)run.over50++;
   if(frame_us>100000)run.over100++;
   /* A snapshot itself stalls the next frame: it is not judged. */
   if(mean&&frame_us>stall_us){run.stalls++;run_anomaly("stall_ms",frame_us/1000);}
   else if(mean&&frame_us>slow_us){run.slow++;run_anomaly("slow_frame_ms",frame_us/1000);}
  }
  if(run_platform_shader_compiles()!=run.shaders_at_start&&!run.snapshots_point)run_anomaly("shader_compiled_in_steady_window",run_platform_shader_compiles()-run.shaders_at_start);
  {int recenter,cls=run_camera(&recenter);if(cls==7){run.igc_us+=frame_us;run.igc_frames++;}}
  /* vrw134: a cutscene started in the window: back to settling (it plays to its end, then 3 s, then the window again) */
  if(run_igc(now)&&run.igc_us<RUN_IGC_MAX_US){run.frames=run.over50=run.over100=0;run.sum_us=0;run.max_us=0;run.restarts++;run.phase=RUN_SETTLE;run.phase_at=now;return;}
  if(now-run.phase_at<RUN_MEASURE_US)return;
  run_write_row("measured");run_save_progress(0);run_next_point();
  return;
 }
}
