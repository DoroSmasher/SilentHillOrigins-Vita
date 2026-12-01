/* ULUS10285 desktop diagnostics. UI never reads or writes guest memory.
 * Commands are consumed by the guest owner at the native main-frame entry.
 * Addresses/ABI come from this project's BOOT.fixed.elf, not PS2 sources. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include "gpu/debug_host.h"
#include "gpu/desktop.h"

typedef struct {const char *name; int value;} debug_flag;
typedef struct {const char *group,*label,*zone,*filter;unsigned first,count;} debug_zone;
#include "gpu/debug_zones.inc"
static _Atomic int uncapped=1, pending, preset_mode=1, result, busy;
static HWND panel, list, groups, search, status, cap, presets, god;
static uint32_t arena;
static uint64_t ready_after;
static int running_command;
extern int origins_movie_active(void);
extern int origins_movie_finished_index(void);
extern void origins_camera_probe(int zone_index);

int origins_debug_uncapped(void){return atomic_load(&uncapped);}
extern void sho_original_delta_clamp(void);
void psp_func_088DAA94(void){
 /* Original clamps delta to [1/60, 0.1] seconds. Without removing its lower
  * bound, an uncapped renderer accelerates gameplay above 60 FPS. Retain the
  * upper bound and original register effects, restoring the real shorter dt. */
 uint32_t at=psp_arg(0);float dt=psp_read_f32(at);
 sho_original_delta_clamp();
 if(origins_debug_uncapped() && dt>0 && dt<1.0f/60.0f)psp_write_f32(at,dt);
}
static void queue(int command){
 int zero=0;
 if(atomic_load(&busy) || !atomic_compare_exchange_strong(&pending,&zero,command)) {
  if(status)SetWindowTextA(status,"A command is already queued/loading. Wait for the scene.");
 }else if(status)SetWindowTextA(status,"Queued: waiting for a completed frame outside a movie.");
}
static int panel_shortcut(UINT msg,WPARAM key,LPARAM detail){
 if(msg==WM_KEYDOWN && (key==VK_F1 || key==VK_F2)){
  if(detail & ((LPARAM)1<<30))return 1; /* Ignore held-key repeat. */
  origins_debug_key(key==VK_F1?SDLK_F1:SDLK_F2);return 1;
 }
 return 0;
}
static LRESULT CALLBACK control_proc(HWND win,UINT msg,WPARAM wp,LPARAM lp){
 WNDPROC original=(WNDPROC)GetPropA(win,"SHO_original_proc");
 if(panel_shortcut(msg,wp,lp))return 0;
 return CallWindowProcA(original,win,msg,wp,lp);
}
static HWND control(const char *cls,const char *text,DWORD style,int x,int y,int w,int h,int id){
 HWND v=CreateWindowExA(0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,panel,(HMENU)(INT_PTR)id,GetModuleHandleA(NULL),NULL);
 if(!v){fprintf(stderr,"STOP debug_control_create id=%d\n",id);exit(43);}
 WNDPROC original=(WNDPROC)GetWindowLongPtrA(v,GWLP_WNDPROC);
 if(!SetPropA(v,"SHO_original_proc",(HANDLE)original)){fprintf(stderr,"STOP debug_control_subclass\n");exit(43);}
 SetWindowLongPtrA(v,GWLP_WNDPROC,(LONG_PTR)control_proc);
 SendMessageA(v,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE);return v;
}
static int contains(const char *hay,const char *needle){
 char h[256],n[128];snprintf(h,sizeof h,"%s",hay);snprintf(n,sizeof n,"%s",needle);
 CharLowerBuffA(h,(DWORD)strlen(h));CharLowerBuffA(n,(DWORD)strlen(n));return strstr(h,n)!=NULL;
}
static void fill_list(void){
 char group[128],query[128];GetWindowTextA(groups,group,sizeof group);GetWindowTextA(search,query,sizeof query);
 SendMessageA(list,LB_RESETCONTENT,0,0);
 for(unsigned i=0;i<DEBUG_ZONE_COUNT;++i){
  const debug_zone *z=&debug_zones[i];char row[256];
  if(strcmp(group,"All groups") && strcmp(group,z->group))continue;
  snprintf(row,sizeof row,"%s | %s | %s [%s]",z->group,z->label,z->zone,z->filter);
  if(!contains(row,query))continue;
  LRESULT at=SendMessageA(list,LB_ADDSTRING,0,(LPARAM)row);
  if(at>=0)SendMessageA(list,LB_SETITEMDATA,at,i);
 }
 SendMessageA(list,LB_SETCURSEL,0,0);
}
static void choose_zone(void){
 LRESULT index=SendMessageA(list,LB_GETCURSEL,0,0);
 if(index==LB_ERR)return;
 LRESULT z=SendMessageA(list,LB_GETITEMDATA,index,0);
 if(z<0 || z>=DEBUG_ZONE_COUNT)return;
 atomic_store(&preset_mode,SendMessageA(presets,BM_GETCHECK,0,0)==BST_CHECKED);
 queue(100+(int)z);
}
static LRESULT CALLBACK panel_proc(HWND win,UINT msg,WPARAM wp,LPARAM lp){
 if(panel_shortcut(msg,wp,lp))return 0;
 if(msg==WM_CLOSE){ShowWindow(win,SW_HIDE);origins_desktop_focus_game();return 0;}
 if(msg==WM_COMMAND){
  int id=LOWORD(wp),notification=HIWORD(wp);
  if(id==10 && notification==CBN_SELCHANGE)fill_list();
  if(id==11 && notification==EN_CHANGE)fill_list();
  if(id==12 && notification==LBN_DBLCLK)choose_zone();
  if(id==13 && notification==BN_CLICKED)choose_zone();
  if(id==14 && notification==BN_CLICKED)queue(1);
  if(id==15 && notification==BN_CLICKED)queue(2);
  if(id==16 && notification==BN_CLICKED)atomic_store(&uncapped,SendMessageA(cap,BM_GETCHECK,0,0)!=BST_CHECKED);
  return 0;
 }
 return DefWindowProcA(win,msg,wp,lp);
}
static void show_panel(int visible){
 if(!panel){
  WNDCLASSA wc={0};wc.lpfnWndProc=panel_proc;wc.hInstance=GetModuleHandleA(NULL);wc.lpszClassName="SHO_debug_panel";wc.hCursor=LoadCursor(NULL,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
  if(!RegisterClassA(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
  panel=CreateWindowExA(WS_EX_TOOLWINDOW,wc.lpszClassName,"Origins debug | F1 menu | F2 FPS limit",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,100,100,820,610,NULL,NULL,wc.hInstance,NULL);
  if(!panel)return;
  control("STATIC","Group / search (zone name, room or entry filter)",0,12,12,770,22,0);
  groups=control("COMBOBOX","",CBS_DROPDOWNLIST|WS_VSCROLL,12,38,255,400,10);
  search=control("EDIT","",WS_BORDER|ES_AUTOHSCROLL,280,38,505,26,11);
  list=control("LISTBOX","",LBS_NOTIFY|WS_VSCROLL|WS_BORDER|LBS_NOINTEGRALHEIGHT,12,78,773,350,12);
  control("BUTTON","Load selected zone",BS_PUSHBUTTON,12,442,220,30,13);
  control("BUTTON","Restore health",BS_PUSHBUTTON,250,442,180,30,14);
  god=control("BUTTON","Toggle invincibility",BS_PUSHBUTTON,448,442,260,30,15);
  cap=control("BUTTON","Limit to 60 FPS (F2)",BS_AUTOCHECKBOX,12,483,240,26,16);
  presets=control("BUTTON","Apply original boot preset (resets story / inventory)",BS_AUTOCHECKBOX,265,483,515,26,17);
  SendMessageA(presets,BM_SETCHECK,BST_CHECKED,0);
  status=control("STATIC","Start/load a game first. Zone jumps are experimental; F8 captures diagnostics.",0,12,520,775,45,18);
  SendMessageA(groups,CB_ADDSTRING,0,(LPARAM)"All groups");
  const char *last="";
  for(unsigned i=0;i<DEBUG_ZONE_COUNT;++i)if(strcmp(last,debug_zones[i].group)){
   last=debug_zones[i].group;SendMessageA(groups,CB_ADDSTRING,0,(LPARAM)last);
  }
  SendMessageA(groups,CB_SETCURSEL,0,0);fill_list();
 }
 SendMessageA(cap,BM_SETCHECK,origins_debug_uncapped()?BST_UNCHECKED:BST_CHECKED,0);
 if(!visible)return;
 ShowWindow(panel,IsWindowVisible(panel)?SW_HIDE:SW_SHOW);
 if(IsWindowVisible(panel))SetForegroundWindow(panel);
 else origins_desktop_focus_game();
}
void origins_debug_key(int key){
 if(key==SDLK_F1)show_panel(1);
 if(key==SDLK_F2){atomic_fetch_xor(&uncapped,1);if(cap)SendMessageA(cap,BM_SETCHECK,origins_debug_uncapped()?BST_UNCHECKED:BST_CHECKED,0);fprintf(stderr,"DEBUG UI limit_requested=%s\n",origins_debug_uncapped()?"off":"60");}
}
void origins_debug_ui_tick(void){
 static int tested;
 if(!tested && getenv("SHO_DEBUG_UI_TEST")){
  tested=1;show_panel(0);
  int rows=panel?(int)SendMessageA(list,LB_GETCOUNT,0,0):0;
  fprintf(stderr,"DEBUG UI_TEST hidden=%d rows=%d groups=%d\n",panel?!IsWindowVisible(panel):0,rows,panel?(int)SendMessageA(groups,CB_GETCOUNT,0,0):0);
  if(rows!=DEBUG_ZONE_COUNT){fprintf(stderr,"STOP debug_ui_catalog\n");exit(42);}
 }
 if(!panel)return;
 MSG m;while(PeekMessageA(&m,panel,0,0,PM_REMOVE)){
  if(panel_shortcut(m.message,m.wParam,m.lParam))continue;
  TranslateMessage(&m);DispatchMessageA(&m);
 }
 int r=atomic_exchange(&result,0);
 if(r && status){
  SetWindowTextA(status,r==1?"Zone transition submitted. Wait for the scene; see DEBUG in the log.":r==2?"Native health message delivered.":r==3?"Invincibility enabled.":r==4?"Invincibility disabled.":"Command refused: game/zone manager or cheat listener is not ready.");
  if(r==3 || r==4)SetWindowTextA(god,r==3?"Invincibility ON - toggle":"Invincibility OFF - toggle");
  if(r==1){ShowWindow(panel,SW_HIDE);origins_desktop_focus_game();}
 }
}
static void debug_frame_entry(uint32_t address){(void)address;origins_debug_frame();}
void origins_debug_init(void){
 /* This tracked allocation is reserved for the lifetime of the test host.
  * Persistent strings stay valid while the native transition queue uses them. */
 arena=psp_sysmem_alloc(0x10000,0);
 if(!arena){fprintf(stderr,"STOP debug_arena_alloc\n");exit(40);}
 const char *limit=getenv("SHO_DEBUG_CAPPED");atomic_store(&uncapped,!(limit && atoi(limit)));
 psp_display_set_uncapped(origins_debug_uncapped());
 psp_trace_watch(0x088DBFCC, debug_frame_entry);
 fprintf(stderr,"DEBUG ready zones=%u arena=%08X uncapped=%d F1=menu F2=limit F8=capture\n",(unsigned)DEBUG_ZONE_COUNT,arena,origins_debug_uncapped());
}
static uint32_t put_string(uint32_t *cursor,const char *s){
 uint32_t at=*cursor;size_t n=strlen(s)+1;
 if(*cursor+n>=arena+0x8000){fprintf(stderr,"STOP debug_catalog_overflow\n");exit(41);}
 psp_mem_write_block(at,s,n);*cursor+=(uint32_t)n;return at;
}
static int object(uint32_t p,unsigned size){return p>=PSP_RAM_BASE && p<PSP_RAM_BASE+PSP_RAM_SIZE-size && psp_mem_ptr(p,size)!=NULL;}
/* CCheats records registered by 088831E8 (order of the game's own cheat menu). */
#define DEBUG_CHEAT_TABLE 0x089EF13Cu
#define DEBUG_CHEAT_COUNT 10u
int origins_debug_cheat_state(unsigned k){
 /* -1 not a toggle, else the enabled byte. */
 uint32_t record=DEBUG_CHEAT_TABLE+k*0x18;
 return k>=DEBUG_CHEAT_COUNT||psp_read32(record+4)?-1:psp_read8(record+8);
}
static int cheat(uint32_t slot){
 uint32_t event=psp_read32(slot);
 if(!object(event,56) || !psp_read32(event))return 0;
 uint32_t enabled=0;
 /* The game's cheat table (10 records of 0x18 bytes at 089EF13C): name,
  * one-shot flag (+4), enabled byte (+8), message slot (+12). Native CCheats
  * broadcasts a toggle record's enabled value each frame, so a toggle keeps
  * the record in sync; an isolated message would be overwritten next update. */
 for(unsigned k=0;k<DEBUG_CHEAT_COUNT;k++){
  uint32_t record=DEBUG_CHEAT_TABLE+k*0x18;
  if(psp_read32(record+12)==slot && !psp_read32(record+4)){enabled=!psp_read8(record+8);psp_write8(record+8,(uint8_t)enabled);}
 }
 psp_write32(arena,event);psp_write32(arena+4,enabled);
 uint32_t args[]={arena};uint32_t sent=psp_call_guest(0x0890D978,args,1);
 fprintf(stderr,"DEBUG cheat slot=%08X event=%08X value=%u delivered=%u\n",slot,event,enabled,sent);return sent!=0;
}
#ifdef SHO_DEBUG_HOST
/* Desktop side of auto_run.inc. */
uint64_t run_platform_now_us(void){LARGE_INTEGER f,c;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&c);return (uint64_t)(c.QuadPart*1000000.0/f.QuadPart);}
const char *run_platform_dir(void){CreateDirectoryA("bringup/run",NULL);return "bringup/run";}
void run_platform_snapshot(void){origins_desktop_request_capture();}
void run_platform_memory(uint32_t out[4]){out[0]=out[1]=out[2]=out[3]=0;}
unsigned run_platform_shader_compiles(void){return 0;}
int run_platform_menu_visible(void){return panel&&IsWindowVisible(panel);}
void run_platform_point_report(const char *tag){(void)tag;}
void run_platform_keep_awake(void){}
/* Pad buttons the run presses, merged by host_probe.c into the PSP pad state. */
static volatile uint32_t run_inject_buttons;static volatile uint64_t run_inject_until;
void run_platform_press(uint32_t buttons,unsigned ms){run_inject_until=GetTickCount64()+ms;run_inject_buttons=buttons;}
uint32_t origins_run_inject_buttons(void){return GetTickCount64()<run_inject_until?run_inject_buttons:0;}
#endif
#include "auto_run.inc"
void origins_debug_frame(void){
 if(running_command)return;
 static int last=-1;
 int unlimited=origins_debug_uncapped();
 if(unlimited!=last){psp_display_set_uncapped(unlimited);last=unlimited;fprintf(stderr,"DEBUG frame_limit=%s wall_clock=unchanged\n",unlimited?"off":"60");}
 /* Deterministic automation uses the same command path as the visible UI. */
 static int auto_done,auto_zone=-1;
#ifdef SHO_DEBUG_HOST
 origins_camera_probe(auto_zone); /* desktop research build only */
#endif
 const char *automatic=getenv("SHO_DEBUG_AUTO_ZONE");
 uint32_t manager=psp_read32(0x089EF088),flow=psp_read32(0x089EFEB0);
 auto_run_frame(object(manager,200)&&object(flow,340)&&!origins_movie_active()&&psp_read32(flow+156)==0x1B&&!psp_read32(manager+24));
 if(automatic){
  static uint64_t noted;uint64_t now=GetTickCount64();
  if(now-noted>=5000){noted=now;fprintf(stderr,"DEBUG status manager=%08X flow=%08X phase=%u movie=%d finished=%d\n",manager,flow,object(flow,340)?psp_read32(flow+156):0,origins_movie_active(),origins_movie_finished_index());}
 }
#ifdef SHO_DEBUG_HOST
 /* Research: while SHO_DUMP_TRIGGER names an existing file, dump guest RAM and
  * the module image (08800000..08C00000) to <its content>-ram.bin/-mod.bin,
  * take a capture, log flow/camera state and delete the trigger. */
 {static unsigned tick;const char *trig=getenv("SHO_DUMP_TRIGGER");
  if(trig&&++tick%20==0){FILE *t=fopen(trig,"rb");
   if(t){char tag[260]={0};if(!fgets(tag,sizeof tag-1,t))tag[0]=0;fclose(t);remove(trig);
    for(char *c=tag;*c;c++)if(*c=='\r'||*c=='\n')*c=0;
    char path[300];const void *ram=psp_mem_ptr(0x08000000u,0x02000000u);
    snprintf(path,sizeof path,"%s-ram.bin",tag);FILE *f=fopen(path,"wb");if(f&&ram)fwrite(ram,1,0x02000000u,f);if(f)fclose(f);
    snprintf(path,sizeof path,"%s-mod.bin",tag);f=fopen(path,"wb");
    if(f){for(uint32_t a=0x08800000u;a<0x08C00000u;a+=4){uint32_t w=psp_read32(a);fwrite(&w,4,1,f);}fclose(f);}
    fprintf(stderr,"DEBUG dump tag=%s flow_state=%08X manager_jobs=%u camera_index=%u\n",tag,object(flow,340)?psp_read32(flow+156):0,object(manager,200)?psp_read32(manager+24):0,psp_read32(0x089FD9A8u));
    origins_desktop_request_capture();
   }}}
#endif
 if(!object(manager,200) || !object(flow,340) || origins_movie_active() || psp_read32(flow+156)!=0x1B)return;
 /* 08881974 appends native loader jobs at manager+24 and increments +20.
  * Wait for that list to drain before allowing another transition or cheat. */
 if(psp_read32(manager+24))return;
 if(atomic_load(&busy)){
  if(GetTickCount64()<ready_after)return;
  atomic_store(&busy,0);fprintf(stderr,"DEBUG transition_queue_drained jobs=%u\n",psp_read32(manager+20));
  if(getenv("SHO_DEBUG_AUTO_CHECK"))origins_desktop_request_capture();
#ifdef SHO_DEBUG_HOST
  /* Research: SHO_ZONE_PROBE lists zone-like strings reachable from the zone
   * manager (fields, then one pointer deeper) after each drained transition. */
  if(getenv("SHO_ZONE_PROBE")){
   for(uint32_t off=0;off<1024;off+=4){uint32_t v=psp_read32(manager+off);
    for(int depth=0;depth<2;depth++){
     for(uint32_t o2=0;o2<(depth?256u:4u);o2+=4){uint32_t p=depth?psp_read32(v+o2):v;
      if(p<0x08800000u||p>=0x0A000000u)continue;char t[48];unsigned n=0;
      for(;n<47;n++){char c=(char)psp_read8(p+n);if(c<32||c>126)break;t[n]=c;}t[n]=0;
      if(n>=6&&strchr(t,'_')&&(depth==0||o2<256))fprintf(stderr,"ZONEPROBE zone=%d +%u%s%u %08X %s\n",auto_zone,off,depth?"->+":"",depth?o2:0,p,t);
     }
     if(v<0x08800000u||v>=0x0A000000u)break;
    }
   }
  }
  /* Research: SHO_RAM_DUMP=prefix writes guest RAM after each drained transition. */
  {const char *dump=getenv("SHO_RAM_DUMP");const void *ram=psp_mem_ptr(0x08000000u,0x02000000u);
   if(dump&&ram){char path[300];snprintf(path,sizeof path,"%s-zone%03d.bin",dump,auto_zone);FILE *f=fopen(path,"wb");if(f){fwrite(ram,1,0x02000000u,f);fclose(f);fprintf(stderr,"DEBUG ram_dump %s\n",path);}}}
#endif
 }
 if(automatic && auto_done && !atomic_load(&busy) && getenv("SHO_DEBUG_AUTO_CHECK")){
  static int checked;
  if(!checked){
   checked=1;running_command=1;
   int heal=cheat(0x08D8B240),on=cheat(0x08D8B230);
   unsigned flag=psp_read8(0x089EF15C);int off=cheat(0x08D8B230);
   fprintf(stderr,"DEBUG AUTO_CHECK heal=%d god_on=%d flag=%u god_off=%d final=%u\n",heal,on,flag,off,psp_read8(0x089EF15C));
   running_command=0;origins_desktop_request_capture();
  }
 }
 if(automatic && !auto_done && origins_movie_finished_index()==7){
  int index=atoi(automatic);
  if(index>=0 && index<DEBUG_ZONE_COUNT){atomic_store(&pending,100+index);auto_done=1;auto_zone=index;}
 }
 /* SHO_DEBUG_AUTO_ZONE may list several indices "a,b,c": after each
  * transition drains, stay SHO_DEBUG_AUTO_DWELL frames (default 600), then
  * request the next one. */
 if(automatic && auto_done && !atomic_load(&busy) && strchr(automatic,',')){
  static const char *next;static unsigned dwell;
  if(!next)next=strchr(automatic,',')+1;
  const char *d=getenv("SHO_DEBUG_AUTO_DWELL");
  if(*next && ++dwell>=(unsigned)(d?atoi(d):600)){
   int index=atoi(next);dwell=0;const char *c=strchr(next,',');next=c?c+1:next+strlen(next);
   if(index>=0 && index<DEBUG_ZONE_COUNT){atomic_store(&pending,100+index);auto_zone=index;}
  }
 }
 int command=atomic_exchange(&pending,0);if(!command)return;
 running_command=1;
 if(command==1 || command==2){
  /* CheatMsg_ReplenishHealth / CheatMsg_Invincibility registered by 088831E8. */
  int ok=cheat(command==1?0x08D8B240:0x08D8B230);atomic_store(&result,ok?(command==1?2:psp_read8(0x089EF15C)?3:4):-1);
 }else if(command>=10 && command<10+(int)DEBUG_CHEAT_COUNT){
  /* Any record of the game's cheat table: toggles report on/off, actions 2. */
  unsigned k=(unsigned)command-10;int ok=cheat(psp_read32(DEBUG_CHEAT_TABLE+k*0x18+12));
  int state=origins_debug_cheat_state(k);atomic_store(&result,!ok?-1:state<0?2:state?3:4);
 }else if(command>=100 && command<100+DEBUG_ZONE_COUNT){
  const debug_zone *z=&debug_zones[command-100];
  uint32_t cursor=arena+0x1000;
  uint32_t zone=put_string(&cursor,z->zone),filter=put_string(&cursor,z->filter);
  uint32_t pointers=arena+0x100;
  for(unsigned i=0;i<z->count;++i){
   const debug_flag *f=&debug_flags[z->first+i];uint32_t name=put_string(&cursor,f->name);
   uint32_t record=arena+0x500+i*8;
   psp_write32(record,name);psp_write32(record+4,f->value);psp_write32(pointers+i*4,record);
  }
  int preset=atomic_load(&preset_mode);
  fprintf(stderr,"DEBUG zone_request index=%d zone=%s filter=%s preset=%d flags=%u manager=%08X\n",command-100,z->zone,z->filter,preset,z->count,manager);
  if(preset){
   /* Retail boot-menu entry ABI: strings +4/+8, DATA pointer array +16,
    * DATA count +20. The original routine resets level state, sets triggers,
    * queues the full zone transition and enters the gameplay flow. */
   for(int i=0;i<24;i+=4)psp_write32(arena+i,0);
   psp_write32(arena+4,zone);psp_write32(arena+8,filter);
   psp_write32(arena+16,pointers);psp_write32(arena+20,z->count);
   uint32_t args[]={arena};psp_call_guest(0x088F7014,args,1);
  }else{
   uint32_t args[]={zone,filter};psp_call_guest(0x088D4F20,args,2);
   psp_write32(flow+156,0x1B); /* Same flow state as retail boot selection. */
  }
  ready_after=GetTickCount64()+5000;atomic_store(&busy,1);atomic_store(&result,1);
  if(getenv("SHO_DEBUG_AUTO_UNCAP"))atomic_store(&uncapped,1);
 }
 running_command=0;
}
