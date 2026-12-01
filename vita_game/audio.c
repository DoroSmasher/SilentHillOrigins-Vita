#include <psprecomp/hle.h>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <pthread.h>
#include <stdio.h>
#include "game.h"
#include "thread183.h"
#include <string.h>
int sho_sound309_pull(int16_t *out,unsigned n);
#define CAP 16384
typedef struct {int16_t samples[CAP*2];unsigned head,tail,count;int playing;} ring;
static ring channels[9];static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int port,audio_tid;
/* Claude 221: underruns (a playing channel ran dry), output blocks spent
   refilling after one, the largest real gap between guest pushes on a channel
   and the lowest queue a playing channel had before a block. */
static struct {unsigned underruns,refill_blocks,min_queue;uint64_t last_push_ns,max_gap_ns,pushes;} stats221[9];
static uint64_t blocks221;
static unsigned lead222[9];
/* Claude 223: the hardware port plays one 1024-frame block (21.3 ms) while
   the worker mixes the next; a worker that reaches sceAudioOutOutput more
   than a block after the previous return lets the port run dry (a click).
   It shared priority 0x10000100 with the guest and the render/SAS helpers on
   CPU0|CPU2; it now runs above them (it only mixes, about 0.1 ms a block). */
static struct {uint64_t blocks,late,max_ns,clipped,last_return_ns;} out223;
static uint64_t now221(void){return sceKernelGetProcessTimeWide()*1000ull;}
int game_audio_thread_id(void){return audio_tid;}
static int16_t clamp(int v){return v>32767?32767:v<-32768?-32768:v;}
static int64_t push(int ch,uint32_t n,uint32_t fmt,uint32_t buf,uint32_t lv,uint32_t rv){
 if(ch<0||ch>=9)return 0;
 const int16_t *p=psp_mem_ptr(buf,n*(fmt==0x10?2:4));if(!p)return 0;
 pthread_mutex_lock(&lock);ring *r=&channels[ch];
 /* Claude 222: the guest may run ahead of the output by `lead222` samples.
    A fixed 2048 (46 ms) emptied the ring whenever CPU0 kept the guest audio
    thread waiting longer than that (frames of 90-120 ms): 60-90 underruns per
    10 s, each a 46 ms refill silence, the music slowed to 75-96%. The lead
    follows the longest recent gap between pushes (x1.5, 2048..8192 samples,
    46..186 ms) and decays by 1/512 per push (half in about 4 s at 83/s). */
 uint64_t gap_ns=0;
 {const uint64_t t=now221();if(stats221[ch].last_push_ns){gap_ns=t-stats221[ch].last_push_ns;if(gap_ns>stats221[ch].max_gap_ns)stats221[ch].max_gap_ns=gap_ns;}stats221[ch].last_push_ns=t;stats221[ch].pushes++;}
 {const uint64_t want=gap_ns*44100u/1000000000u*3u/2u;unsigned *l=&lead222[ch];
  if(want>*l)*l=want>8192u?8192u:(unsigned)want;else *l-=*l/512u;if(*l<2048u)*l=2048u;}
 for(unsigned i=0;i<n;i++)if(r->count<CAP){r->samples[r->head*2]=clamp((int64_t)p[i*(fmt==0x10?1:2)]*lv/32768);r->samples[r->head*2+1]=clamp((int64_t)p[i*(fmt==0x10?1:2)+(fmt==0x10?0:1)]*rv/32768);r->head=(r->head+1)%CAP;r->count++;}
 unsigned queued=r->count,allow=n*2;if(allow<lead222[ch])allow=lead222[ch];pthread_mutex_unlock(&lock);
 return queued>allow?(int64_t)(queued-allow)*1000000/44100:0;
}
/* 00.81: native movie audio (48 kHz s16 stereo) mixed into the MAIN port
   by the worker, after the guest channels. */
#define MOVIE_CAP 16384
static int16_t movie_samples[MOVIE_CAP*2];static unsigned movie_head,movie_tail,movie_count;
unsigned game_audio_movie_push(const int16_t *pcm,unsigned frames){
 pthread_mutex_lock(&lock);unsigned n=0;
 for(;n<frames&&movie_count<MOVIE_CAP;n++){movie_samples[movie_head*2]=pcm[n*2];movie_samples[movie_head*2+1]=pcm[n*2+1];movie_head=(movie_head+1)%MOVIE_CAP;movie_count++;}
 pthread_mutex_unlock(&lock);return n;
}
unsigned game_audio_movie_pending(void){pthread_mutex_lock(&lock);unsigned n=movie_count;pthread_mutex_unlock(&lock);return n;}
static uint32_t pending(int ch){if(ch<0||ch>=9)return 0;pthread_mutex_lock(&lock);unsigned n=channels[ch].count;pthread_mutex_unlock(&lock);return n;}
static int worker(unsigned args,void *arg){
 (void)args;(void)arg;unsigned phase=0,next=0;
 /* Claude 225: the port's DMA reads the block it was given while that block
    plays; a single stack buffer was overwritten with the next block during
    playback (guest PCM and the mixed block were both clean, the speaker was
    not). Two aligned blocks, alternated: a block is rewritten only after the
    following Output call returned, i.e. after the port finished it. */
 static int16_t blocks225[2][1024*2] __attribute__((aligned(64)));
 /* Claude 309: the game's sound engine (sound309.c) renders here, on demand,
    at 44100 Hz; linear interpolation to the port's 48000 Hz. */
 static int16_t eng[1024*2],src309[1200*2];static unsigned src_n;static uint32_t frac309;
 for(;;){
  int16_t *output=blocks225[next];next^=1u;
  int live309=0;
  {const unsigned need=(unsigned)((1024ull*44100u+frac309)/48000u)+2u;
   if(src_n<need){live309=sho_sound309_pull(src309+src_n*2,need-src_n);if(live309)src_n=need;}else live309=1;
   if(live309){unsigned j=0;
    for(unsigned i=0;i<1024;i++){
     for(int c=0;c<2;c++){const int a=src309[j*2+c],b=src309[(j+1)*2+c];eng[i*2+c]=(int16_t)(a+(int)(((int64_t)(b-a)*frac309)/48000));}
     frac309+=44100;while(frac309>=48000){frac309-=48000;j++;}
    }
    memmove(src309,src309+j*2,(src_n-j)*4);src_n-=j;
   }else{src_n=0;frac309=0;}
  }
  pthread_mutex_lock(&lock);
  for(int c=0;c<9;c++){ring *q=&channels[c];if(!stats221[c].pushes)continue;if(q->playing){if(!stats221[c].min_queue||q->count<stats221[c].min_queue)stats221[c].min_queue=q->count?q->count:1;}else if(q->count||stats221[c].underruns)stats221[c].refill_blocks++;}
  if(++blocks221%470==0){   /* about 10 s of 1024-frame blocks at 48 kHz */
   for(int c=0;c<9;c++)if(stats221[c].pushes)fprintf(stderr,"PERF AUDIO221 block=%llu ch=%d pushes=%llu underruns=%u refill_blocks=%u min_queue=%u max_push_gap_ms=%.1f queue_now=%u lead222=%u\n",(unsigned long long)blocks221,c,(unsigned long long)stats221[c].pushes,stats221[c].underruns,stats221[c].refill_blocks,stats221[c].min_queue,stats221[c].max_gap_ns/1e6,channels[c].count,lead222[c]);
   for(int c=0;c<9;c++){const uint64_t last=stats221[c].last_push_ns;stats221[c]=(typeof(stats221[c])){0};stats221[c].last_push_ns=last;}
   fprintf(stderr,"PERF AUDIO223 blocks=%llu late_over_21ms=%llu max_return_to_output_ms=%.2f clipped_samples=%llu priority=0x60\n",(unsigned long long)out223.blocks,(unsigned long long)out223.late,out223.max_ns/1e6,(unsigned long long)out223.clipped);
   {const uint64_t last=out223.last_return_ns;out223=(typeof(out223)){0};out223.last_return_ns=last;}
  }
  /* PSP audio is 44100 Hz; MAIN output is 48000. Nearest resampling with
     an integer phase never repeats a stale whole buffer at a cutscene gap. */
  for(unsigned i=0;i<1024;i++){
   int l=0,r=0;phase+=44100;int consume=phase>=48000;if(consume)phase-=48000;
   for(int c=0;c<9;c++){ring *q=&channels[c];if(!q->playing&&q->count>=2048)q->playing=1;if(!q->playing)continue;if(!q->count){q->playing=0;stats221[c].underruns++;continue;}l+=q->samples[q->tail*2];r+=q->samples[q->tail*2+1];if(consume){q->tail=(q->tail+1)%CAP;q->count--;}}
   if(live309){l+=eng[i*2];r+=eng[i*2+1];}
   if(movie_count){l+=movie_samples[movie_tail*2];r+=movie_samples[movie_tail*2+1];movie_tail=(movie_tail+1)%MOVIE_CAP;movie_count--;}
   if(l>32767||l<-32768)out223.clipped++;if(r>32767||r<-32768)out223.clipped++;
   output[i*2]=clamp(l);output[i*2+1]=clamp(r);
  }
  pthread_mutex_unlock(&lock);
  {const uint64_t t=now221();out223.blocks++;if(out223.last_return_ns){const uint64_t g=t-out223.last_return_ns;if(g>out223.max_ns)out223.max_ns=g;if(g>21333333u)out223.late++;}}
  int rc=sceAudioOutOutput(port,output);out223.last_return_ns=now221();if(rc<0){fprintf(stderr,"AUDIO output %08X\n",rc);sceKernelDelayThread(20000);}
 }
 return 0;
}
void game_audio_init(void){
 port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,1024,48000,SCE_AUDIO_OUT_MODE_STEREO);
 if(port<0)game_fatal("audio port",port);
 int volumes[2]={SCE_AUDIO_VOLUME_0DB,SCE_AUDIO_VOLUME_0DB};sceAudioOutSetVolume(port,SCE_AUDIO_VOLUME_FLAG_L_CH|SCE_AUDIO_VOLUME_FLAG_R_CH,volumes);
 int id=sho_thread183_create("sho_audio",worker,0x60,64*1024,SCE_KERNEL_CPU_MASK_USER_2);   /* Claude 309: CPU2; it now also runs the sound engine */if(id<0)game_fatal("audio thread",id);
 audio_tid=id;
 sceKernelStartThread(id,0,NULL);psp_audio_set_output(push);psp_audio_set_pending(pending);
 fprintf(stderr,"AUDIO native output port=%d rate=48000 source=44100\n",port);
}
