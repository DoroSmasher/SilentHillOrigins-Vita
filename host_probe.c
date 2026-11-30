/* Origins headless execution probe on Sifayne runtime. */
#include "sho_funcs.h"
#include <psprecomp/hle.h>
#include <psprecomp/sched.h>
#include <psprecomp/render.h>
#include <psprecomp/clock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef SHO_DEBUG_HOST
#include "gpu/debug_host.h"
#endif
#ifdef HAVE_SHO_GPU
int origins_gpu_init(void);
void origins_gpu_report(void);
int origins_gpu_quit(void);
#endif
static uint64_t deadline_ms;
static int scripted_input,quick_boot,post_intro_input,interactive;
static const char *control_file;
#ifdef SHO_REFERENCE_TRACE
#include "reference_trace/native_trace.h"
#endif
extern int origins_movie_asset_index(void),origins_movie_active(void);
extern int origins_movie_finished_index(void);
extern unsigned origins_movie_local_frame(void);
extern void origins_movie_note_open(uint32_t,int);
extern uint64_t origins_movie_frames(void),origins_audio_samples(void);
static void completed_frame(uint32_t addr,uint32_t stride,uint32_t fmt) {
#ifdef SHO_REFERENCE_TRACE
 static int reference_scene_saved;
 const char *reference_image=getenv("SHO_REFERENCE_IMAGE");
 if(reference_image && !reference_scene_saved && reference_count==reference_limit) {
  int result=psp_display_capture(reference_image);
  fprintf(stderr,"REFERENCE_SCENE result=%d vblank=%llu poll=%u file=%s\n",result,(unsigned long long)psp_display_vblanks(),psp_ctrl_polls(),reference_image);
  if(!result)reference_scene_saved=1;
 }
#endif
 static uint32_t last_poll;static unsigned shots;
 uint32_t polls=psp_ctrl_polls();
 if(interactive || getenv("SHO_NO_CAPTURE") || origins_movie_finished_index()!=7 || polls-last_poll<60 || shots>=200)return;
 last_poll=polls;
 char path[120];snprintf(path,sizeof path,"bringup/game-frame-%06u.ppm",polls);
 int result=psp_display_capture(path);
 fprintf(stderr,"PRESENT_CAPTURE poll=%u vblank=%llu addr=%08X stride=%u fmt=%u result=%d file=%s\n",polls,(unsigned long long)psp_display_vblanks(),addr,stride,fmt,result,path);
 ++shots;
}
static void report(void) {
 FILE *ram=fopen("bringup/ram.bin","wb");
 if(ram){void *ptr=psp_mem_ptr(PSP_RAM_BASE,PSP_RAM_SIZE);if(ptr)fwrite(ptr,1,PSP_RAM_SIZE,ram);fclose(ram);}
 fprintf(stderr,"STATE pc=%08X fn=%08X sp=%08X ra=%08X bad_memory=%llu\n",psp_cpu.pc,psp_trace_last(),psp_cpu.r[29],psp_cpu.r[31],(unsigned long long)psp_mem_bad_access);
 fprintf(stderr,"STATS io_bytes=%llu vblanks=%llu dispatch=%llu pixels=%llu\n",(unsigned long long)psp_io_bytes_read(),(unsigned long long)psp_display_vblanks(),(unsigned long long)psp_dispatch_calls(),(unsigned long long)psp_render_pixels());
 fprintf(stderr,"CAPTURE result=%d\n",psp_display_capture("bringup/frame.ppm"));
 fprintf(stderr,"MEDIA movie_frames=%llu audio_samples=%llu\n",(unsigned long long)origins_movie_frames(),(unsigned long long)origins_audio_samples());
 fprintf(stderr,"DISPLAY addr=%08X stride=%u format=%u ge_target=%08X\n",psp_display_framebuffer(),psp_display_stride(),psp_display_format(),psp_ge_target());
 FILE *vram=fopen("bringup/vram.bin","wb");
 if(vram){fwrite(psp_mem_ptr(PSP_VRAM_BASE,PSP_VRAM_SIZE),1,PSP_VRAM_SIZE,vram);fclose(vram);}
 psp_ge_dump_stats(stderr);
#ifdef HAVE_SHO_GPU
 origins_gpu_report();
#endif
 psp_trace_dump(); psp_hle_dump_recent(stderr); psp_hle_dump_calls(stderr,20); psp_sched_dump_threads(stderr); psp_sp_dump(stderr,10);
}
void origins_probe_tick(uint32_t pc) {
#ifdef SHO_REFERENCE_TRACE
 reference_tick(pc);
#endif
 static uint64_t story_end;
 static unsigned story_capture;
 static unsigned count;
 /* Gameplay calls this at guest HLE completions. Window/deadline checks
  * only need the existing 16384-block sampling interval; do not poll movie
  * state and diagnostic counters on every call between those checks. */
 if(interactive) {if(++count<16384)return;count=0;}
 if(!story_end && origins_movie_finished_index()==7) {
  story_end=psp_display_vblanks();
  fprintf(stderr,"STORY_END vblank=%llu pc=%08X\n",(unsigned long long)story_end,pc);
  psp_ge_dump_stats(stderr);
 }
 if(story_end && !interactive && !getenv("SHO_NO_CAPTURE")) {
  static const unsigned checkpoints[]={60,360,900,1800};
  uint64_t elapsed=psp_display_vblanks()-story_end;
  if(story_capture<4 && elapsed>=checkpoints[story_capture]) {
   char path[100];snprintf(path,sizeof path,"bringup/post-intro-%u.ppm",checkpoints[story_capture]);
   fprintf(stderr,"STORY_CHECK elapsed=%llu capture=%s result=%d\n",(unsigned long long)elapsed,path,psp_display_capture(path));
   psp_ge_dump_stats(stderr);++story_capture;
  }
 }
 if(scripted_input && (origins_movie_frames()>=2205 || (quick_boot && origins_movie_asset_index()>=5))) {
  static uint64_t origin; static int last=-1;
  uint64_t frame=psp_display_vblanks();if(!origin)origin=frame;
  uint64_t n=frame-origin;uint32_t buttons=0;
  const struct {unsigned lo,hi;uint32_t buttons;} actions[]={
   {60,84,8},{180,204,0x40},{300,324,0x40},{420,444,0x4000},
   {600,624,0x4000},{780,804,0x4000},{960,984,8}};
  int active=-1;
  for(unsigned i=0;i<sizeof actions/sizeof actions[0];++i)
   if(n>=actions[i].lo&&n<actions[i].hi){buttons=actions[i].buttons;active=i;}
  if(active!=last){fprintf(stderr,"INPUT virtual_frame=%llu action=%d buttons=%08X\n",(unsigned long long)n,active,buttons);last=active;}
  if(quick_boot && origins_movie_asset_index()>=7 && origins_movie_active()) {
   /* The first story cinematic responds to Start by pausing. Leave it alone;
    * quick boot only shortens the wait before selecting New Game. */
   buttons=0;
  }
  unsigned lx=128,ly=128;
  if(story_end && post_intro_input) {
   uint64_t elapsed=frame-story_end;
   buttons=(elapsed>=180 && elapsed<204)||(elapsed>=420 && elapsed<444)?0x4000:0;
   if((elapsed>=600 && elapsed<1200) || (elapsed>=2400 && elapsed<6600))ly=0;
   static int previous=-1;int action=buttons?1:ly==0?2:0;
   if(action!=previous){fprintf(stderr,"STORY_INPUT elapsed=%llu buttons=%08X ly=%u\n",(unsigned long long)elapsed,buttons,ly);previous=action;}
  }
  if(story_end && control_file) {
   static uint64_t checked;static unsigned live_lx=128,live_ly=128;static uint32_t live_buttons;
   if(frame-checked>=10) {
    checked=frame;FILE *f=fopen(control_file,"rb");unsigned x,y,b;
    if(f){if(fscanf(f,"%u %u %x",&x,&y,&b)==3 && x<=255 && y<=255 && b<=0xFFFF) {
      if(x!=live_lx || y!=live_ly || b!=live_buttons)
       fprintf(stderr,"LIVE_INPUT elapsed=%llu lx=%u ly=%u buttons=%04X\n",(unsigned long long)(frame-story_end),x,y,b);
      live_lx=x;live_ly=y;live_buttons=b;
    }fclose(f);}
   }
   lx=live_lx;ly=live_ly;buttons=live_buttons;
  }
  {extern uint32_t origins_run_inject_buttons(void) __attribute__((weak));if(origins_run_inject_buttons)buttons|=origins_run_inject_buttons();}   /* automatic run (debug host) */
  psp_ctrl_set(buttons,lx,ly);
 }
 if(!interactive) {if(++count<16384)return;count=0;}
#ifdef HAVE_SHO_GPU
 if(interactive && origins_gpu_quit()){fprintf(stderr,"STOP window_closed\n");report();exit(0);}
#endif
 if(deadline_ms && GetTickCount64()>=deadline_ms) {fprintf(stderr,"STOP wall_time_limit pc=%08X\n",pc);report();exit(26);}
}
void psp_unimplemented(uint32_t address,const char *what) {fprintf(stderr,"STOP instruction %08X %s\n",address,what);report();exit(21);}
void psp_syscall(uint32_t code) {fprintf(stderr,"STOP syscall %08X\n",code);report();exit(24);}
static void missing(uint32_t address) {fprintf(stderr,"STOP dispatch_missing %08X\n",address);report();exit(20);}
static void budget(void) {fprintf(stderr,"STOP dispatch_budget\n");report();exit(22);}
static void bad_memory(uint64_t nth,uint32_t addr,int write,int width) {fprintf(stderr,"STOP bad_memory #%llu %08X write=%d width=%d\n",(unsigned long long)nth,addr,write,width);report();exit(25);}
static uint32_t u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static unsigned u16(const unsigned char *p) { return p[0] | ((unsigned)p[1] << 8); }
static int load_raw_module(const char *path, uint32_t *entry, int fixed) {
    FILE *file = fopen(path, "rb"); if (!file) return -1;
    fseek(file, 0, SEEK_END); long length = ftell(file); rewind(file);
    if (length < 52) { fclose(file); return -1; }
    unsigned char *blob = (unsigned char *)malloc((size_t)length);
    if (!blob) { fclose(file); return -1; }
    size_t got = fread(blob, 1, (size_t)length, file); fclose(file);
    if (got != (size_t)length || memcmp(blob, "\177ELF\1\1\1", 7) ||
        u16(blob + 18) != 8) { free(blob); return -1; }
    uint32_t phoff = u32(blob + 28); unsigned stride = u16(blob + 42);
    unsigned count = u16(blob + 44); uint32_t end = 0, start = 0xFFFFFFFFu;
    if (stride < 32 || (uint64_t)phoff + (uint64_t)stride * count > got) {
        free(blob); return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char *ph = blob + phoff + i * stride;
        if (u32(ph) != 1) continue;
        uint32_t addr = u32(ph + 8), memsz = u32(ph + 20);
        if ((uint64_t)addr + memsz > (fixed ? 0x0A000000u : 0x01000000u)) { free(blob); return -1; }
        if (addr < start) start = addr;
        if (addr + memsz > end) end = addr + memsz;
    }
    if (!end || psp_mem_map_module(start, end - start)) { free(blob); return -1; }
    if (fixed) psp_sysmem_reserve_module(start, end);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char *ph = blob + phoff + i * stride;
        if (u32(ph) != 1) continue;
        uint32_t off = u32(ph + 4), addr = u32(ph + 8), size = u32(ph + 16);
        if ((uint64_t)off + size > got || psp_mem_write_block(addr, blob + off, size)) {
            free(blob); return -1;
        }
    }
    *entry = u32(blob + 24); free(blob); return 0;
}

static void halt_firmware(uint32_t nid) {fprintf(stderr,"STOP firmware_missing %08X a0=%08X a1=%08X a2=%08X a3=%08X\n",nid,psp_arg(0),psp_arg(1),psp_arg(2),psp_arg(3));report();exit(23);}
#include "missing_import_wrappers.h"
void origins_hle_register(void);
static void work(uint32_t nid,uint64_t elapsed) {
 if((nid==0x109F50BCu || nid==0x89AA9906u) && (int32_t)psp_cpu.r[2]>=0)origins_movie_note_open(psp_arg(0),(int32_t)psp_cpu.r[2]);
 origins_probe_tick(psp_cpu.pc);
 static int count;
 if(nid==0x2D53F36Eu && count++<8)fprintf(stderr,"AUDIO args=%08X/%08X result=%08X\n",psp_arg(0),psp_arg(1),psp_cpu.r[2]);
}
int main(int argc,char **argv) {
 setvbuf(stdout,NULL,_IONBF,0);setvbuf(stderr,NULL,_IONBF,0);
 if(argc!=2)return 2;
 psp_cpu_reset();psp_dispatch_reset();if(psp_mem_init())return 3;psp_hle_init();origins_hle_register();register_missing_import_guards();psp_hle_set_host_work(work);psp_display_set_present(completed_frame);
#ifdef HAVE_SHO_GPU
 interactive=getenv("SHO_INTERACTIVE")!=NULL;
 if(origins_gpu_init())return 30;
 if(interactive || getenv("SHO_REALTIME"))psp_clock_realtime(1);
#endif
 uint32_t entry;
 if(load_raw_module(argv[1],&entry,1))return 4;
#ifdef SHO_REFERENCE_TRACE
 reference_init();
#endif
 psp_recomp_register();psp_set_miss_handler(missing);psp_dispatch_set_budget(interactive?UINT64_MAX:50000000,budget);psp_mem_set_bad_hook(1,bad_memory);
#ifdef SHO_DEBUG_HOST
 origins_debug_init();
#endif
 uint32_t stack=psp_sysmem_alloc(0x8000,1);
 if(!stack)return 5;
 psp_cpu.r[29]=stack+0x8000-0x180;psp_cpu.r[31]=0xFFFFFFFCu;psp_cpu.r[26]=stack+0x8000-256;
 const char args[]="disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";
 psp_cpu.r[4]=sizeof args;psp_cpu.r[5]=psp_cpu.r[29]+64;
 psp_mem_write_block(psp_cpu.r[5],args,sizeof args);
 psp_write32(psp_cpu.r[26]+0xC0,0x40000u);psp_write32(psp_cpu.r[26]+0xC8,stack);
 psp_write32(psp_cpu.r[26]+0xF8,0xFFFFFFFFu);psp_write32(psp_cpu.r[26]+0xFC,0xFFFFFFFFu);
 psp_io_set_root(getenv("SHO_VFS_ROOT")?getenv("SHO_VFS_ROOT"):"bringup/vfs");
 psp_io_set_umd_image(getenv("SHO_GAME_ISO") ? getenv("SHO_GAME_ISO") : "game.iso");
 scripted_input=getenv("SHO_AUTOINPUT")!=NULL;quick_boot=getenv("SHO_QUICK_BOOT")!=NULL;unsigned seconds=getenv("SHO_SECONDS")?(unsigned)atoi(getenv("SHO_SECONDS")):(interactive?0:50);
 control_file=getenv("SHO_CONTROL_FILE");
 post_intro_input=getenv("SHO_POST_INTRO_INPUT")!=NULL;
 if(seconds>86400 || (!interactive && (seconds<1 || seconds>600)))return 6;
 deadline_ms=seconds?GetTickCount64()+(uint64_t)seconds*1000:0;
 fprintf(stderr,"ENTER entry=%08X dispatch_entries=%u\n",entry,psp_dispatch_count());
 psp_dispatch(entry);
 fprintf(stderr,"MODULE_RETURN v0=%08X\n",psp_cpu.r[2]);
 int live=psp_sched_drain(seconds?seconds+5:86400);fprintf(stderr,"DRAIN live=%d stop=%s\n",live,psp_sched_stop_reason()?psp_sched_stop_reason():"none");
 report();return live?27:0;
}
