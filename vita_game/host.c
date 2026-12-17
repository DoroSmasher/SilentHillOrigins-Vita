#include <vitasdk.h>
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include "profiler.h"
#include <psprecomp/render.h>
#include <psprecomp/clock.h>
#include <psprecomp/sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <time.h>
#include "game.h"
#include "watch.h"
#include "wall44.h"
#include "memory_fast.h"
#include "thread183.h"
/* vita-elf-create records this variable in SCE process parameters.
 * The linker must retain it despite having no C references. */
const SceSize sceUserMainThreadStackSize=2*1024*1024;
extern void origins_hle_register(void),psp_recomp_register(void);
extern void origins_movie_note_open(uint32_t,int);extern void origins_movie_note_close(int);extern void origins_movie_note_seek(int,uint64_t,uint32_t,int64_t);
static const char *stage="startup";
static unsigned first_fatal,guest_running,module_exit_requested;
int sho_bench_fatal_exit(const char *what) __attribute__((weak));   /* anim3: sho_bench.c (SHO_BENCH builds) */
static uint32_t module_exit_status;
/* Bounded startup evidence. Read mapped guest RAM (including the separate
 * executable backing): never borrow VRAM or overwrite the debug frame hook. */
static unsigned startup_diagnostics=1,startup_formats,startup_snapshots;
static uint64_t startup_hle_calls;
static struct {uint32_t nid,pc,args[4],result;} startup_hle[16];
static void startup_string(const char *name,uint32_t addr){
 uint32_t at=addr&PSP_ADDR_MASK;
 fprintf(stderr,"BOOT_STRING %s=%08X text=\"",name,addr);
 if(psp_mem.ram&&at>=PSP_RAM_BASE&&at<PSP_RAM_BASE+PSP_RAM_SIZE){
  unsigned limit=PSP_RAM_BASE+PSP_RAM_SIZE-at;if(limit>96)limit=96;
  unsigned i;
  for(i=0;i<limit;i++){
   const unsigned char *p=psp_mem_read_ptr(addr+i,1);if(!p||!*p)break;
   unsigned c=*p;if(c>=32&&c<=126&&c!='"'&&c!='\\')fputc(c,stderr);
   else fprintf(stderr,"\\x%02X",c);
  }
  if(i==limit)fputs("...",stderr);
 }else fputs("<outside RAM>",stderr);
 fputs("\"\n",stderr);
}
static void startup_recent(unsigned count){
 fputs("BOOT_FUNCTION_HISTORY newest_first=",stderr);
 for(unsigned i=0;i<count;i++)fprintf(stderr," %08X",psp_trace_recent(i));
 fputc('\n',stderr);
}
static void startup_snapshot(uint32_t pc,uint64_t now){
 fprintf(stderr,"BOOT_SNAPSHOT n=%u time_us=%llu pc=%08X ra=%08X sp=%08X formats=%u hle=%llu io_bytes=%llu vblanks=%llu fb=%08X loop=%08X loop_hits=%llu\n",
  ++startup_snapshots,(unsigned long long)now,pc,psp_cpu.r[31],psp_cpu.r[29],startup_formats,
  (unsigned long long)startup_hle_calls,(unsigned long long)psp_io_bytes_read(),
  (unsigned long long)psp_display_vblanks(),psp_display_framebuffer(),psp_trace_loop_addr(),(unsigned long long)psp_trace_loop_hits());
 fputs("BOOT_REGISTERS",stderr);
 for(unsigned i=0;i<32;i++)fprintf(stderr," %s=%08X",psp_reg_names[i],psp_cpu.r[i]);
 fputc('\n',stderr);startup_recent(48);
 startup_string("a0",psp_cpu.r[4]);startup_string("a1",psp_cpu.r[5]);
 startup_string("s1",psp_cpu.r[17]);startup_string("s3",psp_cpu.r[19]);
 /* A small stack span supplies saved caller return addresses. Bounds checked
    without invoking memory fault hooks or scheduler callbacks. */
 uint32_t sp=psp_cpu.r[29]&PSP_ADDR_MASK;
 if(psp_mem.ram&&sp>=PSP_RAM_BASE&&sp<=PSP_RAM_BASE+PSP_RAM_SIZE-256){
  fputs("BOOT_STACK",stderr);
  for(unsigned i=0;i<256;i+=4){uint32_t value;const void *p=psp_mem_read_ptr(sp+i,4);if(!p)break;memcpy(&value,p,4);fprintf(stderr," %03X:%08X",i,value);}
  fputc('\n',stderr);
 }
 unsigned n=startup_hle_calls<16?(unsigned)startup_hle_calls:16;
 for(unsigned i=0;i<n;i++){
  unsigned at=(unsigned)(startup_hle_calls-1-i)&15;
  fprintf(stderr,"BOOT_HLE_RECENT nid=%08X pc=%08X a0=%08X a1=%08X a2=%08X a3=%08X result=%08X\n",
   startup_hle[at].nid,startup_hle[at].pc,startup_hle[at].args[0],startup_hle[at].args[1],startup_hle[at].args[2],startup_hle[at].args[3],startup_hle[at].result);
 }
 if(startup_snapshots==1||startup_snapshots==6)psp_hle_dump_calls(stderr,24);
}
static void wait_stopped(const char *message){
 game_status(message);
 SceCtrlData pad;do{sceCtrlPeekBufferPositive(0,&pad,1);sceKernelDelayThread(100000);}while(!(pad.buttons&SCE_CTRL_CIRCLE));
 sceKernelExitProcess(first_fatal?1:(int)module_exit_status);exit(first_fatal?1:(int)module_exit_status);
}
static void checkpoint(const char *s){stage=s;fprintf(stderr,"BOOT stage=%s time_us=%llu\n",s,(unsigned long long)sceKernelGetProcessTimeWide());SceKernelFreeMemorySizeInfo memory={.size=sizeof memory};int rc=sceKernelGetFreeMemorySize(&memory);if(!rc)fprintf(stderr,"MEMORY free_user=%u free_cdram=%u free_phycont=%u\n",memory.size_user,memory.size_cdram,memory.size_phycont);fflush(stderr);game_status(s);}
/* builder (2026-11-25): the player copies the image to ux0:data/sho_native/game.iso (no install: the VPK stays
 * small and an update never rewrites 800 MB); app0:/game.iso is the old place. "" = neither. */
const char *sho_game_iso(void){
 static const char *path;
 if(!path){SceIoStat st;path=sceIoGetstat("ux0:data/sho_native/game.iso",&st)>=0?"ux0:data/sho_native/game.iso":sceIoGetstat("app0:/game.iso",&st)>=0?"app0:/game.iso":"";}
 return path;
}
void game_fatal(const char *what,uint32_t code){
 if(!__atomic_exchange_n(&first_fatal,1,__ATOMIC_ACQ_REL)) {
  fprintf(stderr,"FATAL FIRST stage=%s reason=%s code=%08X pc=%08X ra=%08X dispatch=%llu bad=%llu native_tid=%08X\n",stage,what,code,psp_cpu.pc,psp_cpu.r[31],(unsigned long long)psp_dispatch_calls(),(unsigned long long)psp_mem_bad_access,(unsigned)sceKernelGetThreadId());
  psp_mem_dump_bad(stderr,8);fflush(stderr);
  {extern void sho_log_drain(void);sho_log_drain();}   /* Claude 126 */
  /* anim3: a bench scenario ends the process here (sho_bench.c sho_bench_fatal_exit):
     the stop below joins every guest thread and then waits for CIRCLE. */
  {if(sho_bench_fatal_exit&&sho_bench_fatal_exit(what)){fflush(stderr);{extern void sho_log_drain(void);sho_log_drain();}sceKernelExitProcess(1);exit(1);}}
  /* the console's own error instead of a stop screen: the system writes its crash dump
     (a .psp2dmp in ux0:data) with every thread. log126.c: the log reaches the card first. */
  {extern void sho_crash_dump(const char*) __attribute__((noreturn));sho_crash_dump(what);}
 }
 if(__atomic_load_n(&guest_running,__ATOMIC_ACQUIRE)) {
  /* A guest worker exits here. The main host gets its token back, joins the
     workers and displays the stop screen; a worker must not render that UI. */
  psp_sched_stop_all("host first fatal");
  psp_sched_join_all();
 }
 wait_stopped("STOPPED SEE UX0 DATA SHO NATIVE BOOT LOG");
}
void psp_unimplemented(uint32_t at,const char *what){game_fatal(what,at);}
void psp_syscall(uint32_t code){game_fatal("unknown syscall",code);}
static void missing(uint32_t at){game_fatal("missing dispatch",at);}
static void budget(void){game_fatal("dispatch budget",0);}
static void bad_memory(uint64_t nth,uint32_t at,int write,int width){fprintf(stderr,"BAD nth=%llu write=%d width=%d\n",(unsigned long long)nth,write,width);game_fatal("guest memory",at);}
static void halt_firmware(uint32_t nid){game_fatal("missing firmware",nid);}
static void stop_main_module(void){
 /* This host owns one executable guest module. Its unload ends the run;
    there is no success return into code belonging to that unloaded module.
    Keep its exit status rather than silently treating it as missing firmware. */
 module_exit_status=psp_arg(0);
 fprintf(stderr,"MODULE SELF STOP status=%08X args=%08X argp=%08X resultp=%08X options=%08X pc=%08X\n",
  module_exit_status,psp_arg(1),psp_arg(2),psp_arg(3),psp_arg(4),psp_cpu.pc);fflush(stderr);
 __atomic_store_n(&module_exit_requested,1,__ATOMIC_RELEASE);
 psp_sched_stop_all("guest main module requested unload");
 wait_stopped("GUEST MODULE STOPPED SEE BOOT LOG CIRCLE TO EXIT");
}
#include "missing_import_wrappers.h"
#include "loader.inc"
#include "save_dialog_vita.h"
void game_input_tick(void){
 /* Ordinary active gameplay needs the same keep-awake as the room tour. */
 {extern void run_platform_keep_awake(void);static uint64_t awake_at;
  const uint64_t now=sceKernelGetProcessTimeWide();
  if(now-awake_at>=1000000ull){awake_at=now;run_platform_keep_awake();}}

 static uint64_t last;uint64_t now=sceKernelGetProcessTimeWide();if(now-last<4000)return;last=now;
 SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);
 if(game_savedata_input_blocked(pad.buttons)){psp_ctrl_set(0,128,128);psp_ctrl_set_look(128,128);return;}
 game_debug_input(pad.buttons);
 uint32_t buttons=pad.buttons,combo=SCE_CTRL_LTRIGGER|SCE_CTRL_RTRIGGER|SCE_CTRL_SELECT;
 if((buttons&combo)==combo)buttons&=~combo;
 /* Claude 130: L+R+START asks the renderer for a snapshot and frame trace. */
 {extern volatile int sho_snapshot_request;static int held;const uint32_t snap=SCE_CTRL_LTRIGGER|SCE_CTRL_RTRIGGER|SCE_CTRL_START;
  const int now=(buttons&snap)==snap;if(now&&!held){sho_snapshot_request=1;fprintf(stderr,"SNAPSHOT130 request\n");}held=now;if(now)buttons&=~snap;}
 /* Claude 131: L+R+SQUARE switches the native particle leaves (claude_leaf.c)
  * against the original recompiled functions, for an in-place A/B. */
 {extern uint32_t sho_leaf_on;static int held;const uint32_t ab=SCE_CTRL_LTRIGGER|SCE_CTRL_RTRIGGER|SCE_CTRL_SQUARE;
  const int now=(buttons&ab)==ab&&!game_debug_visible();if(now&&!held){sho_leaf_on=!sho_leaf_on;fprintf(stderr,"LEAF131 toggle on=%u\n",sho_leaf_on);}held=now;if(now)buttons&=~ab;}
 {extern uint32_t origins_run_inject_buttons(void);buttons|=origins_run_inject_buttons();}   /* Claude 195: automatic run */
 psp_ctrl_set(game_debug_visible()?0:buttons,game_debug_visible()?128:pad.lx,game_debug_visible()?128:pad.ly);
 psp_ctrl_set_look(pad.rx,pad.ry);
}
/* 00.22: generated code no longer probes every label. An inline counter at
 * function entries and loop back-edges calls this once per 64 events, so the
 * periods below are in those batches rather than in labels. */
unsigned sho_probe_budget=1;
void origins_probe_tick(uint32_t pc);
void sho_probe_slow(uint32_t pc){sho_probe_budget=64;origins_probe_tick(pc);}
void origins_probe_tick(uint32_t pc){
 if(psp_sched_stopping())psp_sched_stop_all(psp_sched_stop_reason());
 static unsigned ticks;static uint64_t last;
 if((ticks&3)==0)game_watch_note(SHO_W_GUEST,pc,pc);
 if(startup_diagnostics&&pc==0x08901794u){
  ++startup_formats;
  if(startup_formats<=8){
   fprintf(stderr,"BOOT_FORMAT n=%u pc=%08X ra=%08X sp=%08X a0=%08X a1=%08X a2=%08X a3=%08X\n",startup_formats,pc,psp_cpu.r[31],psp_cpu.r[29],psp_arg(0),psp_arg(1),psp_arg(2),psp_arg(3));
   startup_string("format",psp_arg(2));startup_recent(16);
  }
 }
 if((++ticks&7)==0&&__atomic_load_n(&guest_running,__ATOMIC_RELAXED))game_input_tick();
 if((ticks&511)==0){
  uint64_t now=sceKernelGetProcessTimeWide();if(now-last>=2000000){
   last=now;fprintf(stderr,"CPU_PROGRESS time_us=%llu stage=%s pc=%08X dispatch=%llu bad=%llu\n",(unsigned long long)now,stage,pc,(unsigned long long)psp_dispatch_calls(),(unsigned long long)psp_mem_bad_access);
   if(startup_diagnostics){
    if(psp_display_framebuffer())startup_diagnostics=0;
    else if(startup_snapshots<6)startup_snapshot(pc,now);
   }
  }
 }
}
/* The host-work hook runs under the guest run token. Record bounded interval
 * wall costs without changing scheduling, guest flow or loader completion. */
static struct {uint32_t nid;uint64_t ns,calls,max_ns;} hle_profile[256];
static unsigned hle_profile_count;
static char io_paths[128][128];
static struct {uint64_t body_ns,park_ns,max_body_ns,max_park_ns,calls,bytes;uint32_t fd,requested,result,pc;char path[128];} io_profile;
void game_io_read_profile(uint32_t fd,uint32_t requested,uint32_t result,unsigned sectors,uint64_t body_ns,uint64_t park_ns){
 io_profile.body_ns+=body_ns;io_profile.park_ns+=park_ns;io_profile.calls++;
 if((int32_t)result>0)io_profile.bytes+=(uint64_t)result*(sectors?2048:1);
 if(body_ns>io_profile.max_body_ns)io_profile.max_body_ns=body_ns;
 if(park_ns>=io_profile.max_park_ns){
  io_profile.max_park_ns=park_ns;io_profile.fd=fd;io_profile.requested=requested;io_profile.result=result;io_profile.pc=psp_cpu.pc;
  snprintf(io_profile.path,sizeof io_profile.path,"%s",fd<128?io_paths[fd]:"<unknown fd>");
 }
}
/* vrw270 (diagnostic): the result of the last open, for the IO SLOW line. */
static uint32_t io_open_v0=0xFFFFFFFFu;
static void profile_open_path(uint32_t nid){
 if(nid!=0x109F50BCu&&nid!=0x89AA9906u)return;
 unsigned fd=psp_cpu.r[2];io_open_v0=fd;if(fd>=128)return;
 uint32_t address=psp_arg(0),a=address&PSP_ADDR_MASK;
 io_paths[fd][0]=0;
 if(a<PSP_RAM_BASE||a>=PSP_RAM_BASE+PSP_RAM_SIZE)return;
 unsigned limit=PSP_RAM_BASE+PSP_RAM_SIZE-a;if(limit>127)limit=127;
 unsigned i;for(i=0;i<limit;i++){
  const unsigned char *p=psp_mem_read_ptr(address+i,1);if(!p||!*p)break;
  io_paths[fd][i]=*p>=32&&*p<127&&*p!='"'?*p:'?';
 }
 io_paths[fd][i]=0;
}
static void profile_hle(uint32_t nid,uint64_t ns){
 unsigned i;for(i=0;i<hle_profile_count;i++)if(hle_profile[i].nid==nid)break;
 if(i==hle_profile_count){if(i==256)return;hle_profile_count++;hle_profile[i].nid=nid;}
 hle_profile[i].ns+=ns;hle_profile[i].calls++;if(ns>hle_profile[i].max_ns)hle_profile[i].max_ns=ns;
}
static int guest_word(uint32_t address,uint32_t *out){
 uint32_t a=address&PSP_ADDR_MASK;
 if(a<PSP_RAM_BASE||a>PSP_RAM_BASE+PSP_RAM_SIZE-4)return 0;
 const void *p=psp_mem_read_ptr(address,4);if(!p)return 0;memcpy(out,p,4);return 1;
}
static void profile_report(uint64_t now){
 uint32_t manager=0,flow=0,phase=UINT32_MAX,head=0,jobs=0;
 guest_word(0x089EF088u,&manager);guest_word(0x089EFEB0u,&flow);
 if(flow&&flow<=UINT32_MAX-156)guest_word(flow+156,&phase);
 if(manager&&manager<=UINT32_MAX-24){guest_word(manager+20,&jobs);guest_word(manager+24,&head);}
 extern int origins_movie_active(void),origins_movie_asset_index(void);
 extern unsigned origins_movie_local_frame(void);
 static uint64_t last_bytes,last_time;
 uint64_t bytes=psp_io_bytes_read();
 fprintf(stderr,"GAME STATE time_us=%llu interval_ms=%.3f manager=%08X phase=%08X flow=%08X loader_jobs_field=%u loader_head=%08X io_bytes=%llu io_delta=%llu movie_active=%d movie_asset=%d movie_frame=%u pc=%08X dispatch=%llu\n",(unsigned long long)now,(now-last_time)/1000.,manager,phase,flow,jobs,head,(unsigned long long)bytes,(unsigned long long)(bytes-last_bytes),origins_movie_active(),origins_movie_asset_index(),origins_movie_local_frame(),psp_cpu.pc,(unsigned long long)psp_dispatch_calls());
 last_bytes=bytes;last_time=now;
 {  /* P17 (Claude): the mirror transition never ends. 089F5930 = the loading-screen
     effect object (thread 088F4DAC, state +0x10, time +0, frames +8); 089EF590 = the
     stream demux read by 0888CCAC (buffer +4, bytes +8, channels 1-4 at i*0x24). */
  uint32_t tr=0,st=0,tt=0,tf=0,f0c=0,f14=0,sm=0,sb=0,sn=0;guest_word(0x089F5930u,&tr);
  if(tr){guest_word(tr+0x10,&st);guest_word(tr,&tt);guest_word(tr+8,&tf);guest_word(tr+0xC,&f0c);guest_word(tr+0x14,&f14);}
  guest_word(0x089EF590u,&sm);if(sm){guest_word(sm+4,&sb);guest_word(sm+8,&sn);}
  char ch[160]="";int o=0;
  for(unsigned i=1;i<5&&sm;i++){uint32_t f=0,id=0,rd=0,of=0;guest_word(sm+i*0x24+0x1c,&f);guest_word(sm+i*0x24+0x24,&id);guest_word(sm+i*0x24+0x28,&rd);guest_word(sm+i*0x24+0x2c,&of);
   o+=snprintf(ch+o,sizeof ch-o," ch%u=%02X/%X/%u/%u",i,f&0xFFu,id,rd,of);}
  {extern uint32_t sho_zq_obj;uint32_t q=sho_zq_obj,n=0,p=0;char zs[400];int zo=0;   /* P19: the zone-change queue head */
   if(q){guest_word(q+0x14,&n);guest_word(q+0x18,&p);}
   for(unsigned k=0;k<4&&p;k++){uint32_t ty=0,a=0,st=0,nx=0;guest_word(p+8,&ty);guest_word(p+0xC,&a);guest_word(p+0x14,&st);guest_word(p,&nx);
    char nm[33]="";for(unsigned c=0;c<32&&a;c++){uint32_t w=0;if(!guest_word((a+c)&~3u,&w))break;nm[c]=(char)(w>>(((a+c)&3u)*8));if(!nm[c])break;nm[c+1]=0;}
    for(char *z=nm;*z;z++)if(*z<32||*z>126)*z='?';
    zo+=snprintf(zs+zo,sizeof zs-zo," cmd%u=type%u/arg%08X/state%u/\"%s\"",k,ty,a,st,nm);if(zo>=(int)sizeof zs-80)break;p=nx;}
   fprintf(stderr,"GAME ZONEQ obj=%08X count=%u%s\n",q,n,zs);}
  fprintf(stderr,"GAME TRANSITION obj=%08X state=%d time=%08X frames=%08X drawn=%02X active=%02X stream=%08X buf=%08X bytes=%d%s\n",tr,(int)st,tt,tf,f0c&0xFFu,f14&0xFFu,sm,sb,(int)sn,ch);
 }
 game_memory_report();
 extern void game_inflate_report(void);game_inflate_report();
 game_scheduler_report();
 fprintf(stderr,"IO READ INTERVAL calls=%llu bytes=%llu body_ms=%.3f park_ms=%.3f max_body_ms=%.3f max_park_ms=%.3f worst_fd=%u requested=%u result=%08X pc=%08X path=\"%s\" body_includes_fread_guest_copy=1 park_includes_other_threads=1\n",(unsigned long long)io_profile.calls,(unsigned long long)io_profile.bytes,io_profile.body_ns/1000000.,io_profile.park_ns/1000000.,io_profile.max_body_ns/1000000.,io_profile.max_park_ns/1000000.,io_profile.fd,io_profile.requested,io_profile.result,io_profile.pc,io_profile.path);
 memset(&io_profile,0,sizeof io_profile);
 fprintf(stderr,"CLOCK RUNTIME time_us=%llu actual=%d/%d/%d/%d order=ARM/GPU/bus/xbar\n",(unsigned long long)now,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuXbarClockFrequency());
 /* Inclusive handler wall time can include guest callbacks and scheduling.
    These are not independent CPU execution times; do not sum with render. */
 unsigned picked[32];for(unsigned k=0;k<32;k++){   /* P17: 32 ranks (was 8) */
  unsigned best=UINT_MAX;
  for(unsigned i=0;i<hle_profile_count;i++){
   int used=0;for(unsigned j=0;j<k;j++)if(picked[j]==i)used=1;
   if(!used&&hle_profile[i].calls&&(best==UINT_MAX||hle_profile[i].ns>hle_profile[best].ns))best=i;
  }
  picked[k]=best;if(best==UINT_MAX)break;
  fprintf(stderr,"HLE WALL rank=%u nid=%08X calls=%llu inclusive_ms=%.3f max_ms=%.3f\n",k+1,hle_profile[best].nid,(unsigned long long)hle_profile[best].calls,hle_profile[best].ns/1000000.,hle_profile[best].max_ns/1000000.);
 }
 for(unsigned i=0;i<hle_profile_count;i++)hle_profile[i].ns=hle_profile[i].calls=hle_profile[i].max_ns=0;
 startup_recent(12);
 fflush(stderr);
}
static void profile_io_error(uint32_t nid){
 /* Only actual IO failures, not negative data from unrelated HLE functions.
    Async completion holds its result in guest RAM, not in the API return. */
 uint32_t code=psp_cpu.r[2];int io=0;
 switch(nid){
 case 0x109F50BCu:case 0x89AA9906u:case 0x6A638D83u:case 0xA0B5A7C2u:
 case 0x27EB27B8u:case 0x71B19E77u:case 0x68963324u:case 0x1B385D8Fu:io=1;break;
 case 0xE23EEC33u:case 0x35DBD746u:case 0x3251EA56u:case 0xCB05F8D6u:
  io=1;if(!code)guest_word(nid==0xCB05F8D6u?psp_arg(2):psp_arg(1),&code);break;
 }
 static unsigned errors;if(io&&(int32_t)code<0&&errors++<400){   /* P19: 64 -> 400, mid-game failures too */
  fprintf(stderr,"IO FAILURE n=%u nid=%08X result=%08X a0=%08X a1=%08X a2=%08X pc=%08X\n",errors,nid,code,psp_arg(0),psp_arg(1),psp_arg(2),psp_cpu.pc);
  if(nid==0x109F50BCu||nid==0x89AA9906u)startup_string("io_path",psp_arg(0));
 }
}
/* bug7g: every firmware call of 8 ms or more (inclusive: blocked time too),
 * kept in a ring; a guest frame of 150 ms or more lists the calls that
 * overlap it (wall44.c, PERF GUEST_SLOW_CALL), so a movie-change stall names
 * who waited on what, and when. Written and read under the guest run token. */
static struct {uint32_t nid,uid,pc,a0;uint64_t end_us,us;} slow_calls[128];static unsigned slow_call_head;
void sho_hle_slow_calls(FILE *out,uint64_t seq,uint64_t from_us,uint64_t to_us){
 const unsigned n=slow_call_head<128u?slow_call_head:128u;
 for(unsigned k=n;k>0;k--){
  const unsigned i=(slow_call_head-k)&127u;
  if(slow_calls[i].end_us<from_us||slow_calls[i].end_us-slow_calls[i].us>to_us)continue;
  fprintf(out,"PERF GUEST_SLOW_CALL seq=%llu nid=%08X uid=%08X ms=%.1f start_us=%llu end_us=%llu pc=%08X a0=%08X\n",(unsigned long long)seq,slow_calls[i].nid,slow_calls[i].uid,
   slow_calls[i].us/1000.0,(unsigned long long)(slow_calls[i].end_us-slow_calls[i].us),(unsigned long long)slow_calls[i].end_us,slow_calls[i].pc,slow_calls[i].a0);
 }
}
/* vrw270 (diagnostic): file and movie calls of 2 ms or more, each on its own boot.log line with the file
 * (the brightness menu's 280-1330 ms frame at its movie start: sceIoOpen max 452 ms, sceMpegDelete 120 ms). */
static int io_watch_nid(uint32_t nid){
 return nid==0x109F50BCu||nid==0x6A638D83u||nid==0xA0B5A7C2u||nid==0x27EB27B8u||nid==0x810C4BC3u||
        nid==0x606A4649u||nid==0x21FF80E4u||nid==0xB240A59Eu||nid==0x0E3C2E9Du||nid==0xD8C5F121u;
}
static unsigned io_slow_lines;
static void work(uint32_t nid,uint64_t elapsed){
 const int io_watch=elapsed>=2000000u&&io_watch_nid(nid)&&io_slow_lines<2000u;
 if(elapsed>=8000000u||io_watch){
  extern uint32_t psp_sched_current(void);
  const unsigned i=slow_call_head++&127u;
  slow_calls[i].nid=nid;slow_calls[i].uid=psp_sched_current();slow_calls[i].pc=psp_cpu.pc;slow_calls[i].a0=psp_cpu.r[4];
  slow_calls[i].end_us=sceKernelGetProcessTimeWide();slow_calls[i].us=elapsed/1000u;
 }
 profile_hle(nid,elapsed);profile_open_path(nid);profile_io_error(nid);
 if(io_watch){
  const unsigned i=(slow_call_head-1u)&127u,open=nid==0x109F50BCu;
  const uint32_t fd=open?io_open_v0:slow_calls[i].a0;io_slow_lines++;
  fprintf(stderr,"IO SLOW nid=%08X ms=%.2f end_us=%llu a0=%08X fd=%d path=\"%s\"\n",nid,elapsed/1000000.0,(unsigned long long)slow_calls[i].end_us,
   slow_calls[i].a0,(int)fd,fd<128u?io_paths[fd]:"");
 }
 if(nid==0x617F3FE6u)game_dmac_profile(elapsed);
 if(startup_diagnostics){
  unsigned at=(unsigned)startup_hle_calls++&15;
  startup_hle[at].nid=nid;startup_hle[at].pc=psp_cpu.pc;startup_hle[at].result=psp_cpu.r[2];
  for(unsigned i=0;i<4;i++)startup_hle[at].args[i]=psp_cpu.r[4+i];
 }
 if((nid==0x109F50BCu||nid==0x89AA9906u)&&(int32_t)psp_cpu.r[2]>=0)origins_movie_note_open(psp_arg(0),(int32_t)psp_cpu.r[2]);
 if(nid==0x810C4BC3u)origins_movie_note_close((int32_t)psp_arg(0));   /* bug7b: movie loop by seek */
 if(nid==0x27EB27B8u)origins_movie_note_seek((int32_t)psp_arg(0),(uint64_t)psp_arg(2)|((uint64_t)psp_arg(3)<<32),psp_arg(4),(int64_t)((uint64_t)psp_cpu.r[2]|((uint64_t)psp_cpu.r[3]<<32)));
 if(nid==0x68963324u)origins_movie_note_seek((int32_t)psp_arg(0),psp_arg(1),psp_arg(2),(int32_t)psp_cpu.r[2]);
 static unsigned polls;static uint64_t last_hle_report,last_profile_report;
 if((++polls&31)==0){
  game_input_tick();uint64_t now=sceKernelGetProcessTimeWide();
  if(now-last_profile_report>=5000000){last_profile_report=now;profile_report(now);}
  if(now-last_hle_report>=2000000){
   last_hle_report=now;
   fprintf(stderr,"HLE_PROGRESS time_us=%llu nid=%08X pc=%08X dispatch=%llu bad=%llu vblanks=%llu fb=%08X\n",
    (unsigned long long)now,nid,psp_cpu.pc,(unsigned long long)psp_dispatch_calls(),
    (unsigned long long)psp_mem_bad_access,(unsigned long long)psp_display_vblanks(),psp_display_framebuffer());fflush(stderr);
  }
 }
}
int main(void){
 sceIoMkdir("ux0:data/sho_native",0777);sceIoMkdir("ux0:data/sho_native/vfs",0777);sceIoMkdir("ux0:data/sho_native/vfs/ms",0777);
 static char log_buffer[65536];
 /* Claude 214: keep the previous run's logs (a stop screen is followed by a
    restart, which used to truncate the only evidence). Rename only. */
 /* anim7b: a stand run with planned restarts (deaths, FATAL exits) needs every
    earlier log, so the previous boot.log is archived as boot-<unix time hex>.log
    and no log is deleted. */
#ifdef SHO_RELEASE
 /* release: the last three runs, boot.log (this one), boot.1.log, boot.2.log; nothing piles up */
 sceIoRemove("ux0:data/sho_native/boot.2.log");sceIoRename("ux0:data/sho_native/boot.1.log","ux0:data/sho_native/boot.2.log");
 sceIoRename("ux0:data/sho_native/boot.log","ux0:data/sho_native/boot.1.log");
#else
 {char archived[96];snprintf(archived,sizeof archived,"ux0:data/sho_native/boot-%08lX.log",(unsigned long)time(NULL));
  sceIoRename("ux0:data/sho_native/boot.log",archived);}
 sceIoRemove("ux0:data/sho_native/boot-watch-prev.log");sceIoRename("ux0:data/sho_native/boot-watch.log","ux0:data/sho_native/boot-watch-prev.log");
#endif
 freopen("ux0:data/sho_native/boot.log","w",stderr);
 /* 00.28: full buffering. Line buffering cost one memory-card write per line;
    at <1 FPS the per-second PERF block alone took ~11% of a frame. Reports,
    progress lines, checkpoints and every fatal path flush explicitly. */
 int log_buffer_rc=setvbuf(stderr,log_buffer,_IOFBF,sizeof log_buffer);
 /* Claude 126: the card writes of this log on their own thread (log126.c). */
 {extern int sho_log_async(FILE*,const char*);extern void sho_log_drain(void);
  const int async_rc=sho_log_async(stderr,"ux0:data/sho_native/boot.log");atexit(sho_log_drain);
  fprintf(stderr,"Silent Hill Origins Vita " SHO_PORT_VERSION "\n");
  fprintf(stderr,"LOG126 async_writer=%d rc=%d\n",async_rc==0,async_rc);}
 fprintf(stderr,"SHO NATIVE FULL ARM GAME " SHO_GAME_VERSION " x2 proven-GXM24 CPU-packets cached-stream GE-sum32 R16 lean-codegen profiler GPU-model43 mixed-PRIM exact-early-clip exclusive-wall44 local-GPR87-fused-memory geometry88-pinned-prepared-retry90-auto-AB32 pinned-fused87-game-control resident-IntroRoad93-pinned lightH-normalized94 indexed-resident95 homogeneous-decoded96 independent-cull97 own-target-proof98 indexed-decoded99 Claude-c4-pinned100 early-static-clip-bypass101 record-replay102 refresh-original103 matrix-value-memo104 native-matrix-chains105 palette-branches106 whole-palette107 vertex-stage108 weighted-GPU-skin109 texture-versions110 weighted-batch111 eviction-versions112 weighted-1024-113 RW-native-record115 mesh-material117\n");
#ifdef SHO_IMAGE_CHANGED
 fprintf(stderr,"SHO NATIVE modified game image: " SHO_IMAGE_CHANGED "\n");
#endif
#ifdef SHO_BASELINE_P278
 #ifndef SHO_PROFILE_NAME
 #define SHO_PROFILE_NAME "base01"
 #endif
 fprintf(stderr,"BASELINE_PROFILE name=" SHO_PROFILE_NAME " base=p278 P229=1 P232=1 GE_async=0 CPU2_lease=0 P237=0 P244=0 F273=0 scale=2 skin238=1 palette277=1 morph278=1 deferred208=1\n");
#endif
 fprintf(stderr,"LOG full_buffer_bytes=%u rc=%d flushed_per_report=1\n",(unsigned)sizeof log_buffer,log_buffer_rc);fflush(stderr);
 if(sho_thread183_bind("guest_main",SCE_KERNEL_CPU_MASK_USER_0,1)<0)game_fatal("guest affinity183",0);
 /* Claude 231k (experiment builds only): leave the ARM clock to an external
  * overclock plugin (PSVshell manual profile); GPU/bus/xbar as always. */
 #ifdef SHO_KEEP_ARM_CLOCK
 int rc1=0x231;
 #else
 int rc1=scePowerSetArmClockFrequency(444);
 #endif
 int rc2=scePowerSetGpuClockFrequency(222),rc3=scePowerSetBusClockFrequency(222),rc4=scePowerSetGpuXbarClockFrequency(166);
 fprintf(stderr,"CLOCK requested=444/222/222/166 rc=%08X/%08X/%08X/%08X actual=%d/%d/%d/%d\n",rc1,rc2,rc3,rc4,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency(),scePowerGetGpuXbarClockFrequency());
 sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
 setenv("SHO_LIGHTING_EXPERIMENT","1",1);setenv("SHO_FORWARD","1",1);setenv("SHO_DEBUG_CAPPED","1",1);
 setenv("SHO_GPU_PRESKINNED","1",1);
 psp_cpu_reset();psp_dispatch_reset();if(psp_mem_init())game_fatal("guest RAM allocation",0);
 /* boot1: the CPU-code and OS proofs below are debug only (selftests.txt "1"):
    the same C runs on every console. Their only gate is EXPAND72 (on). */
 extern int sho_selftests_on(void);
 if(sho_selftests_on()&&!game_memory_selftest())game_fatal("native memory fill selftest",0);
 extern int game_inflate_selftest(void);if(sho_selftests_on()&&!game_inflate_selftest())game_fatal("inflate selftest",1);
 {extern void sho_membench271(void) __attribute__((weak));if(sho_membench271)sho_membench271();} /* Claude 271 (diagnostic) */
 {extern void sho_bench177(void) __attribute__((weak));if(sho_bench177)sho_bench177();} /* Claude 177 (diagnostic) */ /* 00.91: boot micro-benchmark 00.54 retired; bench.c kept for builds that call it. */ {extern void sho_expand72_selftest(void);extern int sho_expand72_ok;if(sho_selftests_on())sho_expand72_selftest();else sho_expand72_ok=1;} /* 00.72; boot1: known answer */
 psp_hle_init();origins_hle_register();
 game_scheduler_policy(50000);
 fprintf(stderr,"SCHED CONFIG policy=native-aging ready_threshold_us=50000 budget_us=2000 switches=HLE_boundaries strict_PSP_order=0 parallel_guest=0\n");
 psp_hle_register_unnamed(0x8F2DF740u,"ModuleMgrForUser",stop_main_module);
 register_missing_import_guards();psp_hle_set_host_work(work);
 checkpoint("INIT GXM");game_renderer_init();
 checkpoint("CHECK HOST THREADS");if(sho_selftests_on()&&game_thread_selftest())game_fatal("host thread selftest",0);
 checkpoint("INIT AUDIO");game_audio_init();
 checkpoint("LOAD GAME DATA");uint32_t entry;if(load_raw_module("app0:/boot.elf",&entry,1))game_fatal("load guest ELF",0);
 psp_recomp_register();psp_set_miss_handler(missing);psp_dispatch_set_budget(UINT64_MAX,budget);psp_mem_set_bad_hook(1,bad_memory);
#ifndef SHO_FIX_FXPOOL
#define SHO_FIX_FXPOOL 1   /* game/fxpool: the same value as in hot_c_native.c */
#endif
#if SHO_FIX_FXPOOL
 {extern void sho_fxpool_register(void);sho_fxpool_register();} /* 08948ECC / 0895A390 in the dispatch table */
#endif
 checkpoint("INIT DEBUG MENU");game_debug_init();
 uint32_t stack=psp_sysmem_alloc(0x8000,1);if(!stack)game_fatal("guest stack",0);
 psp_cpu.r[29]=stack+0x8000-0x180;psp_cpu.r[31]=0xFFFFFFFCu;psp_cpu.r[26]=stack+0x8000-256;
 const char args[]="disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";psp_cpu.r[4]=sizeof args;psp_cpu.r[5]=psp_cpu.r[29]+64;psp_mem_write_block(psp_cpu.r[5],args,sizeof args);
 psp_write32(psp_cpu.r[26]+0xC0,0x40000u);psp_write32(psp_cpu.r[26]+0xC8,stack);psp_write32(psp_cpu.r[26]+0xF8,0xFFFFFFFFu);psp_write32(psp_cpu.r[26]+0xFC,0xFFFFFFFFu);
 psp_io_set_root("ux0:data/sho_native/vfs");if(!sho_game_iso()[0]){   /* the player's setup, not a bug: a plain message, no crash dump */
  fprintf(stderr,"REL IMAGE missing: copy your game image to ux0:data/sho_native/game.iso\n");{extern void sho_log_drain(void);sho_log_drain();}
  wait_stopped("GAME ISO NOT FOUND  COPY YOUR GAME IMAGE TO UX0 DATA SHO NATIVE GAME ISO");}
 {SceIoStat is,st;const int iso_rc=sceIoGetstat(sho_game_iso(),&is),ps2=sceIoGetstat("ux0:data/sho_native/ps2/ps2pack.bin",&st)>=0?2:sceIoGetstat("ux0:data/sho_native/ps2/travis.bin",&st)>=0;   /* PS2 pack: 2 the pack, 1 travis.bin */
  SceKernelSystemSwVersion fw={.size=sizeof fw};const int fw_rc=sceKernelGetSystemSwVersion(&fw);
  fprintf(stderr,"REL IMAGE path=%s size=%llu rc=%d ps2_models=%d firmware=%s rc=%d\n",sho_game_iso(),(unsigned long long)is.st_size,iso_rc,ps2,
   fw_rc>=0?fw.versionString:"?",fw_rc);fflush(stderr);}
psp_io_set_umd_image(sho_game_iso());psp_clock_realtime(1);psp_display_set_present(game_present);
 if(game_savedata_init()<0)fprintf(stderr,"SAVE_SYSTEM unavailable; savedata dialogs remain cancelled\n");
 checkpoint("CHECK GAME FILES");
 uint64_t module_bytes=0;int module_dir=0;
 int module_rc=psp_io_path_info("disc0:/PSP_GAME/USRDIR/MODULES/LIBFONT.PRX",&module_bytes,&module_dir);
 fprintf(stderr,"BOOT FILE path=disc0:/PSP_GAME/USRDIR/MODULES/LIBFONT.PRX rc=%d bytes=%llu directory=%d\n",module_rc,(unsigned long long)module_bytes,module_dir);
 if(module_rc||module_dir||!module_bytes)game_fatal("LIBFONT.PRX missing from mounted ISO",0x80010002u);
 game_watch_start();sho_profiler_start();checkpoint("ENTER GAME");fprintf(stderr,"ENTER entry=%08X registered=%u\n",entry,psp_dispatch_count());
 int wall_on=1;FILE *wall_config=fopen("ux0:data/sho_native/wall_profile.txt","r");if(wall_config){if(fscanf(wall_config,"%d",&wall_on)!=1)wall_on=1;fclose(wall_config);}
 wall44_start(1);uint64_t wall_bench_at=sceKernelGetProcessTimeWide();
 for(unsigned k=0;k<512;k++){wall44_scope s=wall44_enter(W44_MOVIE_DECODE,0);wall44_leave(&s);}
 uint64_t wall_bench_us=sceKernelGetProcessTimeWide()-wall_bench_at;
 /* Break down the existing small startup timing probe, not a frame suite.
    Volatile sinks preserve the calls; startup results include loop overhead. */
 volatile uint64_t wall_clock_sink=0;volatile int wall_slot_sink=0;
 wall_bench_at=sceKernelGetProcessTimeWide();
 for(unsigned k=0;k<512;k++)wall_clock_sink=sceKernelGetProcessTimeWide();
 uint64_t wall_clock_us=sceKernelGetProcessTimeWide()-wall_bench_at;
 wall_bench_at=sceKernelGetProcessTimeWide();
 for(unsigned k=0;k<512;k++)wall_slot_sink=game_wall_slot();
 uint64_t wall_slot_us=sceKernelGetProcessTimeWide()-wall_bench_at;
 (void)wall_clock_sink;(void)wall_slot_sink;
 wall44_start(wall_on);fprintf(stderr,"WALL44 CONFIG enabled=%d single_guest_token=1 clocks=wall_us CPU_cycles=0 kernel_plugin=0 benchmark_pairs=512 benchmark_us=%llu benchmark_pair_us=%.3f clock_call_us=%.3f TLS_slot_call_us=%.3f direct_us_clock151=1 indexed_HLE151=1 identical_scope151=1\n",!!wall_on,(unsigned long long)wall_bench_us,wall_bench_us/512.,wall_clock_us/512.,wall_slot_us/512.);fflush(stderr);
 __atomic_store_n(&guest_running,1,__ATOMIC_RELEASE);
 psp_dispatch(entry);fprintf(stderr,"MODULE RETURN v0=%08X\n",psp_cpu.r[2]);
 int live=psp_sched_drain(86400);
 __atomic_store_n(&guest_running,0,__ATOMIC_RELEASE);
 fprintf(stderr,"DRAIN live=%d reason=%s\n",live,psp_sched_stop_reason()?psp_sched_stop_reason():"none");fflush(stderr);
 if(psp_sched_stopping())psp_sched_join_all();
 if(__atomic_load_n(&first_fatal,__ATOMIC_ACQUIRE))wait_stopped("STOPPED SEE UX0 DATA SHO NATIVE BOOT LOG");
 if(__atomic_load_n(&module_exit_requested,__ATOMIC_ACQUIRE))wait_stopped("GUEST MODULE STOPPED SEE BOOT LOG CIRCLE TO EXIT");
 sceKernelExitProcess(0);return 0;
}
