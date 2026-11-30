/* Menu movie composition at the game's live draw-queue argument. No cached
 * heap addresses, queue scans, guest PTS dereferences or display takeover. */
#include <psp2/kernel/processmgr.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/os.h>
#include <stdint.h>
#include <stdio.h>
#include <strings.h>
#include <string.h>
int sho_native_movie_exists(const char *path);
int sho_native_movie_pull_start(const char *path);
const uint32_t *sho_native_movie_pull(void);
void sho_native_movie_pull_stop(const char *why);
unsigned sho_native_movie_pull_count(void);
int psp_sched_delay(uint64_t usec);
void sho_original_movie_draw(void);
#if SHO_VRW
int vrw_game_movie_frame(uint32_t request);   /* vrw_game.c: the driver draws the frame */
#endif
static int active;
static uint64_t next_decode_ns;
static unsigned composed;
static uint64_t pace_t0;
/* vrw237: the hardware path's pace (one line a second while the menu movie plays): frames composed, frames the
 * player had none (NULL), the longest gap between composed frames, the player's start time */
static struct { uint64_t t_line, t_last, gap_max, start_us; unsigned ok, miss, lines; } MMS;
static void mms_note(int got){
 const uint64_t now=sceKernelGetProcessTimeWide()*1000ull;   /* the Vita's clock (us) in ns */
 if(got){ if(MMS.t_last&&now-MMS.t_last>MMS.gap_max)MMS.gap_max=now-MMS.t_last; MMS.t_last=now; MMS.ok++; } else MMS.miss++;
 if(!MMS.t_line)MMS.t_line=now;
 if(now-MMS.t_line>=1000000000ull&&MMS.lines<600u){
  MMS.lines++;
  fprintf(stderr,"MENU_MOVIE pace composed=%u missing=%u gap_max_ms=%.1f start_ms=%.1f pulled=%u\n",MMS.ok,MMS.miss,(double)MMS.gap_max/1e6,(double)MMS.start_us/1000.0,sho_native_movie_pull_count());
  MMS.t_line=now;MMS.ok=MMS.miss=0;MMS.gap_max=0;
 }
}
void sho_menu_movie_end(void){
 if(active)sho_native_movie_pull_stop("menu_close");
 active=0;next_decode_ns=0;composed=0;pace_t0=0;
}
/* Menu backgrounds: BGMOVIE (title menu) and BACK (bug7: the brightness /
 * subtitles screen before a new game). Both loop under the game's own A/V
 * gate, which shows a decoded frame only while it is within two frames of
 * the movie's real-time soundtrack. The game decodes at most one picture per
 * movie tick (REA 08888D8C); the menus tick at ~20/s here (PERF NATIVE_PATH
 * frame_ms 45-56 during BACK), so a 30 fps stream falls behind its audio and
 * almost every frame is dropped (BACK: 8-22 decoded, 1-5 copied per second,
 * PERF DMAC calls). The hardware frame composed at 08887F40 every tick does
 * not depend on that gate. Without the MP4 the JPEG path stays as it was. */
int sho_menu_movie_is_menu(const char *name){
 return !strcasecmp(name,"BGMOVIE.PMF")||!strcasecmp(name,"BACK.PMF");
}
void sho_menu_movie_begin(const char *name){
 sho_menu_movie_end();
 if(!sho_menu_movie_is_menu(name))return;
 const char *path=strcasecmp(name,"BACK.PMF")?"app0:/movies/BGMOVIE.mp4":"app0:/movies/BACK.mp4";
 const uint64_t t0=sceKernelGetProcessTimeWide();   /* vrw237 (us) */
 if(sho_native_movie_exists(path)&&!sho_native_movie_pull_start(path))active=1;
 memset(&MMS,0,sizeof MMS);MMS.start_us=sceKernelGetProcessTimeWide()-t0;
 fprintf(stderr,"MENU_MOVIE %s hardware=%d loop=1 composition=game_queue fallback=JPEG\n",name,active);
}
static int copy_frame(uint32_t dest,unsigned stride){
 if(!active||stride<480||stride>2048||!psp_mem_ptr(dest,stride*272u*4u))return 0;
 const uint32_t *frame=sho_native_movie_pull();mms_note(frame!=NULL);if(!frame)return 0;   /* vrw237 */
 for(unsigned y=0;y<272;y++)
  if(psp_mem_write_block(dest+y*stride*4u,frame+y*480,480*4u))return 0;
 return 1;
}
/* bug7c: the game asks for one picture per menu tick (~37 ms on BACK), so a
 * pulled stream fell behind real time (BACK: 360 frames in 14.4 s against a
 * 12.13 s soundtrack). The index of the frame just taken follows the clock
 * since the stream's first frame; skipped access units are only counted. */
unsigned sho_menu_movie_pace(unsigned frame,unsigned frames){
 const uint64_t now=psp_os_mono_ns();
 if(!frame||!pace_t0){pace_t0=now;return frame;}
 const uint64_t due=(now-pace_t0)/33366667u;
 if(due>frame)frame=due<frames?(unsigned)due:frames-1u;
 return frame;
}
/* Decoder AUs still consume the retail stream and retain its EOF/reopen
 * protocol. Pace them at 90000/3003 Hz; never spin through an entire movie
 * merely because the hardware API returns its last frame immediately. */
int sho_menu_movie_decode(uint32_t dest,unsigned stride){
 if(!active)return 0;
 uint64_t now=psp_os_mono_ns();
 if(next_decode_ns>now)psp_sched_delay((next_decode_ns-now+999u)/1000u);
 next_decode_ns=psp_os_mono_ns()+33366667u;
 return copy_frame(dest,stride);
}
void psp_func_08887F40(void){
 const uint32_t queue=psp_cpu.r[4];
 if(active&&psp_mem_ptr(queue,0x24)){
  const uint32_t dest=psp_read32(queue+0x20);
  /* Retail 08887F10 copies 0x88000 bytes; 08887F40 draws a 512x272
   * source. Both use this request's queue+0x20, never a stored address. */
  if(copy_frame(dest,512)&&++composed%300u==0)
   fprintf(stderr,"MENU_MOVIE composed=%u live_queue=1 pulled=%u\n",composed,sho_native_movie_pull_count());
 }
#if SHO_VRW
 /* the driver puts the frame on the screen (vrw_game.c); the PSP copy and its brightness pass
  * (08887F40's GE image copy, 088E7E90) are not run */
 psp_cpu.r[2]=0u;
 vrw_game_movie_frame(queue);
#else
 sho_original_movie_draw();
#endif
}
/* fmv2: the story movie's A/V gate. REA 0888838C, once per game frame:
 * mode = 08887BBC(player); 1 = DMA the queue head into the display buffer
 * (08888318 -> 08887F10, sceDmacMemcpy 0x88000 to queue+0x20), 2 = drop it
 * (video late), 3 = hold it (video early); then 08887F40 draws queue+0x20.
 * 08887BBC: audio clock = PTS of the ATRAC buffer being played
 * (audio+0x10 [audio+0x18]), video = PTS of the queue head (queue+8
 * [queue+0x10]); |audio - video| <= 2 * 08D06360 (2 * 3003) shows it.
 * With AvPlayer the frames come at hardware pace (decode_avc waits for
 * shown > frame), started three frames into the movie plus the player's
 * start-up, while the silenced ATRAC path runs in real time from frame 0:
 * audio stays more than two frames ahead, every frame is mode 2, nothing
 * reaches 099330D0 and the game draws a black picture (fab49 SCENE01:
 * PERF DMAC calls=0 in every interval while game_frame ran to 230).
 * AvPlayer keeps picture and soundtrack in step itself, so while it plays
 * the game shows each frame it decoded. Story movies and logos only; the
 * menu movie (pull mode) composes at 08887F40 and keeps its retail gate. */
unsigned sho_native_movie_story(void);
void sho_original_movie_sync(void);
static uint32_t sync_r32(uint32_t a){
 const uint8_t *p=psp_mem_ptr(a,4);uint32_t v=0;
 if(p)memcpy(&v,p,4);
 return v;
}
void psp_func_08887BBC(void){
 const uint32_t player=psp_cpu.r[4];
 sho_original_movie_sync();
 const unsigned story=sho_native_movie_story();
 if(!story)return;
 static unsigned serial,modes[4],total,lines;
 if(serial!=story){serial=story;modes[0]=modes[1]=modes[2]=modes[3]=0;total=0;lines=0;}
 const uint32_t mode=psp_cpu.r[2];
 modes[mode&3u]++;total++;
 if(lines<6||total%300u==0){
  lines++;
  const uint32_t q=sync_r32(player),audio=sync_r32(player+4u);
  const uint32_t vpts=q?sync_r32(sync_r32(q+8u)+sync_r32(q+0x10u)*4u):0u;
  const uint32_t apts=audio?sync_r32(sync_r32(audio+0x10u)+sync_r32(audio+0x18u)*4u):0u;
  fprintf(stderr,"MOVIE SYNC game_mode=%u shown=1 av_diff=%d tolerance=%d video_queued=%u audio_queued=%u modes=%u/%u/%u total=%u\n",
   (unsigned)mode,(int)(apts-vpts),(int)sync_r32(0x08D06360u)*2,q?sync_r32(q+0x14u):0u,audio?sync_r32(audio+0x1Cu):0u,
   modes[1],modes[2],modes[3],total);
 }
 psp_cpu.r[2]=1;
}
/* fmv1: the game's own movie pause and resume (REA 0x8887778 / 0x8887408:
 * player+0x19 = 1 / 0, then its movie threads suspended / resumed). The
 * native player follows them, so the picture under the game's pause menu
 * stands still and the soundtrack stops with it; resume continues both. */
void sho_native_movie_game_pause(int on,uint32_t object);
void sho_original_movie_pause(void);
void sho_original_movie_resume(void);
void psp_func_08887778(void){
 const uint32_t object=psp_cpu.r[4];
 sho_native_movie_game_pause(1,object);
 sho_original_movie_pause();
}
void psp_func_08887408(void){
 const uint32_t object=psp_cpu.r[4];
 sho_native_movie_game_pause(0,object);
 sho_original_movie_resume();
}
