/* Experimental native movie asset bridge. PSP APIs and callbacks still run
 * in the recompiled game; H.264 is decoded by FFmpeg during asset conversion.
 * Original PMF video streams use an FFmpeg child; prepared PCM supplies audio.
 * References: PSPSDK pspmpeg.h; PPSSPP Core/HLE/sceMpeg.cpp. */
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include "movie_table.h"
extern void psp_unimplemented(uint32_t, const char *);
static struct { uint32_t address, packets, data, callback, user, queued; } ring;
static struct { uint32_t address, handle, frame, frames, format, pts, es, offset, size, packets_consumed;
    FILE *video, *audio; uint32_t audio_frame, audio_frames; int selected; } movie;
static int initialized;
static int asset_index=-1;
static int finished_index=-1;
static HANDLE decoder_process;
static char opened_movie[128];
/* Header identities collide across language variants and credits. Capture the
 * real filename from successful guest opens instead of picking the first hash. */
static int pmf_fds[4]={-1,-1,-1,-1};
static unsigned pmf_fd_next;
void origins_movie_note_open(uint32_t address,int fd) {
 char path[512];unsigned n;
 for(n=0;n+1<sizeof path;++n){path[n]=(char)psp_read8(address+n);if(!path[n])break;}
 path[n]=0;const char *base=strrchr(path,'/');base=base?base+1:path;
 const char *back=strrchr(base,'\\');if(back)base=back+1;
 size_t len=strlen(base);
 if(len>4 && !_stricmp(base+len-4,".PMF") && len<sizeof opened_movie) {
  strcpy(opened_movie,base);fprintf(stderr,"MOVIE guest_open=%s\n",opened_movie);
  pmf_fds[pmf_fd_next++&3]=fd;
 }
}
void origins_movie_note_close(int fd) {
 for(unsigned i=0;i<4;++i)if(pmf_fds[i]==fd)pmf_fds[i]=-1;
}
static void close_video(void) {
 if(movie.video){fclose(movie.video);movie.video=NULL;}
 if(decoder_process){
  if(WaitForSingleObject(decoder_process,50)==WAIT_TIMEOUT)TerminateProcess(decoder_process,0);
  WaitForSingleObject(decoder_process,1000);CloseHandle(decoder_process);decoder_process=NULL;
 }
}
static FILE *open_video(const char *path) {
 /* CreateProcess directly, without a shell. Our generated asset paths may have
  * spaces but never quotes. Only the child's output end is inheritable. */
 if(strchr(path,'"') || strchr(SHO_MOVIE_FFMPEG,'"'))return NULL;
 HANDLE read_pipe,write_pipe;SECURITY_ATTRIBUTES sa={sizeof sa,NULL,TRUE};
 if(!CreatePipe(&read_pipe,&write_pipe,&sa,1024*1024))return NULL;
 SetHandleInformation(read_pipe,HANDLE_FLAG_INHERIT,0);
 HANDLE log=CreateFileA("bringup/logs/movie-decoder.log",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
 HANDLE input=CreateFileA("NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
 STARTUPINFOA startup={0};startup.cb=sizeof startup;startup.dwFlags=STARTF_USESTDHANDLES;
 startup.hStdOutput=write_pipe;startup.hStdError=log;startup.hStdInput=input;
 PROCESS_INFORMATION process={0};char command[4096];
 snprintf(command,sizeof command,"\"%s\" -nostdin -hide_banner -loglevel error -threads 1 -i \"%s\" -an -vsync 0 -vf scale=480:272 -pix_fmt rgba -f rawvideo pipe:1",SHO_MOVIE_FFMPEG,path);
 BOOL ok=CreateProcessA(SHO_MOVIE_FFMPEG,command,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,NULL,&startup,&process);
 CloseHandle(write_pipe);if(log!=INVALID_HANDLE_VALUE)CloseHandle(log);if(input!=INVALID_HANDLE_VALUE)CloseHandle(input);
 if(!ok){CloseHandle(read_pipe);fprintf(stderr,"MOVIE decoder spawn error=%lu\n",GetLastError());return NULL;}
 CloseHandle(process.hThread);decoder_process=process.hProcess;
 int fd=_open_osfhandle((intptr_t)read_pipe,_O_RDONLY|_O_BINARY);
 if(fd<0){CloseHandle(read_pipe);close_video();return NULL;}
 FILE *stream=_fdopen(fd,"rb");if(!stream){_close(fd);close_video();return NULL;}
 setvbuf(stream,NULL,_IOFBF,1024*1024);return stream;
}
int origins_movie_asset_index(void) { return asset_index; }
int origins_movie_finished_index(void) { return finished_index; }
unsigned origins_movie_local_frame(void) { return movie.frame; }
int origins_movie_active(void) { return movie.selected; }
static uint64_t video_frames;
uint64_t origins_movie_frames(void) { return video_frames; }
static uint32_t be32(uint32_t p) {
    return ((uint32_t)psp_read8(p)<<24)|((uint32_t)psp_read8(p+1)<<16)|
        ((uint32_t)psp_read8(p+2)<<8)|psp_read8(p+3);
}
static int valid_handle(void) { return movie.handle && psp_arg(0)==movie.address; }
/* bug7b: a looping movie (BACK.PMF behind the brightness / subtitles menu)
 * is not reopened. At the end of the stream the game's player (REA
 * 08888CD4) seeks its PMF file back to the stream start (sceIoLseek through
 * 0888A0F8), resets its own queues and reads the stream again through the
 * same sceMpeg handle. The streams then start over: the next access units
 * are the first picture and the first audio frame again. */
static unsigned audio_after_loop_log;
static void movie_rewind(void) {
    if(asset_index<0 || (unsigned)asset_index>=sizeof movie_assets/sizeof movie_assets[0]) return;
    static unsigned loops;
    fprintf(stderr,"MOVIE LOOP %s video=%u/%u audio=%u/%u loops=%u\n",opened_movie,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames,++loops);
    close_video(); movie.video=open_video(movie_assets[asset_index].path);
    if(movie.audio) fseek(movie.audio,0,SEEK_SET);
    movie.frame=0; movie.audio_frame=0; movie.packets_consumed=0;
    audio_after_loop_log=6;
}
void origins_movie_note_seek(int fd,uint64_t offset,uint32_t whence,int64_t result) {
    int pmf=0;
    for(unsigned i=0;i<4;++i)if(fd>=0&&pmf_fds[i]==fd)pmf=1;
    if(!pmf||whence!=0||result<0||!movie.selected) return;
    static unsigned logged;
    if(logged<8){logged++;fprintf(stderr,"MOVIE SEEK %s fd=%d offset=%llu stream_offset=%u video=%u/%u audio=%u/%u\n",opened_movie,fd,(unsigned long long)offset,movie.offset,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames);}
    if(offset<=movie.offset && movie.frame>=movie.frames) movie_rewind();
}
static void init(void) { initialized=1; psp_ret(0); }
static void finish(void) { initialized=0; psp_ret(0); }
static void query_mem(void) { psp_ret(0x10000); }
static void ring_query(void) { psp_ret(psp_arg(0)*(2048+104)); }
static void ring_construct(void) {
    uint32_t p=psp_arg(0),n=psp_arg(1),data=psp_arg(2);
    if(!n || n>0x10000 || psp_arg(3)<n*(2048+104) || !psp_mem_ptr(p,44) || !psp_mem_ptr(data,n*2048)) {
        psp_ret(0x80610022u); return;
    }
    ring.address=p; ring.packets=n; ring.data=data; ring.callback=psp_arg(4); ring.user=psp_arg(5); ring.queued=0;
    uint32_t words[11]={n,0,0,0,2048,data,ring.callback,ring.user,data+n*2048,0,0};
    for(int i=0;i<11;++i) psp_write32(p+i*4,words[i]);
    psp_ret(0);
}
static void ring_destruct(void) { memset(&ring,0,sizeof ring); psp_ret(0); }
static void ring_available(void) {
    psp_ret(psp_arg(0)==ring.address ? ring.packets-ring.queued : 0x806101FEu);
}
static void ring_put(void) {
    if(psp_arg(0)!=ring.address) { psp_ret(0x806101FEu); return; }
    uint32_t n=psp_arg(1); if(n>psp_arg(2)) n=psp_arg(2);
    if(n>ring.packets-ring.queued) n=ring.packets-ring.queued;
    if(!n) { psp_ret(0); return; }
    psp_cpu_state saved=psp_cpu;
    psp_cpu.r[PSP_REG_A0]=ring.data; psp_cpu.r[PSP_REG_A1]=n;
    psp_cpu.r[PSP_REG_A2]=ring.user; psp_cpu.r[PSP_REG_RA]=0xFFFFFFFCu;
    psp_dispatch(ring.callback); int32_t count=(int32_t)psp_cpu.r[PSP_REG_V0]; psp_cpu=saved;
    if(count>0) { if((uint32_t)count>n) count=(int32_t)n; ring.queued+=(uint32_t)count; psp_write32(ring.address+12,ring.queued); }
    psp_ret((uint32_t)count);
}
static void create(void) {
    if(!initialized || psp_arg(2)<0x10000 || psp_arg(3)!=ring.address || !psp_mem_ptr(psp_arg(0),4)) {
        psp_ret(0x806101FEu); return;
    }
    close_video();
    if(movie.audio) fclose(movie.audio);
    memset(&movie,0,sizeof movie);
    movie.address=psp_arg(0); movie.handle=psp_arg(1); movie.format=3;
    psp_write32(movie.address,movie.handle);
    psp_write32(ring.address+40,movie.address); psp_ret(0);
}
static void delete_movie(void) {
    if(movie.selected && movie.frame>=movie.frames) finished_index=asset_index;
    close_video(); if(movie.audio) fclose(movie.audio);
    memset(&movie,0,sizeof movie); psp_ret(0);
}
static int select_movie(uint32_t header) {
    if(!psp_mem_ptr(header,2048) || be32(header)!=0x50534D46) return -1;
    uint32_t hash=2166136261u;
    for(uint32_t i=0;i<2048;++i) hash=(hash^psp_read8(header+i))*16777619u;
    unsigned matches=0;int chosen=-1;
    for(unsigned i=0;i<sizeof movie_assets/sizeof movie_assets[0];++i) if(hash==movie_assets[i].hash) {
        ++matches;chosen=(int)i;
        if(opened_movie[0] && !_stricmp(opened_movie,movie_assets[i].name)){chosen=(int)i;matches=1;break;}
    }
    if(matches>1){psp_unimplemented(psp_trace_last(),"ambiguous PMF header without matching guest filename");return -1;}
    if(chosen>=0) {
        unsigned i=(unsigned)chosen;
        close_video();
        if(movie.audio) fclose(movie.audio);
        movie.video=open_video(movie_assets[i].path);
        if(!movie.video) return -1;
        asset_index=(int)i;
        movie.frames=movie_assets[i].frames; movie.frame=0; movie.selected=1;
        movie.audio_frames=movie_assets[i].audio_frames; movie.audio_frame=0;
        movie.audio=movie.audio_frames ? fopen(movie_assets[i].audio,"rb") : NULL;
        if(movie.audio_frames && !movie.audio) return -1;
        movie.offset=be32(header+8); movie.size=be32(header+12);
        movie.pts=be32(header+0x56);
        fprintf(stderr,"MOVIE native PMF stream %s frames=%u pts=%u\n",movie_assets[i].name,movie.frames,movie.pts);
        return 0;
    }
    fprintf(stderr,"MOVIE missing header_hash=%08X\n",hash);
    psp_unimplemented(psp_trace_last(),"PMF movie not yet converted for the native host"); return -1;
}
static void query_offset(void) {
    if(!valid_handle() || select_movie(psp_arg(1))) { psp_ret(0x80610002u); return; }
    psp_write32(psp_arg(2),movie.offset); psp_ret(0);
}
static void query_size(void) {
    uint32_t header=psp_arg(0);
    if(!psp_mem_ptr(header,2048) || be32(header)!=0x50534D46) { psp_ret(0x80610002u); return; }
    psp_write32(psp_arg(1),be32(header+12)); psp_ret(0);
}
static void register_stream(void) {
    if(!valid_handle() || psp_arg(1)>1) { psp_ret(0x806101FEu); return; }
    psp_ret(0x90000u+psp_arg(1));
}
static void unregister_stream(void) { psp_ret(0); }
static void malloc_es(void) {
    if(!valid_handle()) { psp_ret(0); return; }
    /* PSP AVC ES buffers are handles 1 or 2, not ordinary guest addresses. */
    psp_ret(++movie.es);
}
static void free_es(void) { if(movie.es) --movie.es; psp_ret(0); }
static void atrac_size(void) { psp_write32(psp_arg(1),2112); psp_write32(psp_arg(2),8192); psp_ret(0); }
static void init_au(void) {
    uint32_t p=psp_arg(2);
    if(!valid_handle() || !psp_mem_ptr(p,24)) { psp_ret(0x806101FEu); return; }
    psp_write32(p,0xFFFFFFFF); psp_write32(p+4,0xFFFFFFFF);
    psp_write32(p+8,0xFFFFFFFF); psp_write32(p+12,0xFFFFFFFF);
    psp_write32(p+16,psp_arg(1)); psp_write32(p+20,0); psp_ret(0);
}
static void get_avc_au(void) {
    if(!valid_handle() || !movie.selected || movie.frame>=movie.frames || !ring.queued) { psp_ret(0x80618001u); return; }
    uint32_t p=psp_arg(2),pts=movie.pts+movie.frame*3003;
    psp_write32(p,0); psp_write32(p+4,pts); psp_write32(p+8,0); psp_write32(p+12,pts);
    psp_write32(p+20,2048);
    if(psp_arg(3)) psp_write32(psp_arg(3),1);
    psp_ret(0);
}
/* bug7c: audio past its end while the picture still plays is silence. The
 * game's sound thread (REA 08889CA4) exits once the end flag is set (08889B20,
 * when the reader has the whole stream) and its queue is empty; the loop
 * (08888CD4) does not start it again. When the soundtrack ran out early (a
 * picture slower than real time), the thread was gone before the loop and
 * every later pass was silent. With silence queued until the picture ends,
 * the thread outlives the end flag as on the PSP, where BACK's soundtrack
 * (12.13 s) is longer than its picture (12.01 s). */
static int audio_padding(void) {
    return movie.audio && movie.audio_frame>=movie.audio_frames && movie.frame<movie.frames;
}
static void audio_au_log(uint32_t code,uint32_t pts) {
    if(!audio_after_loop_log) return;
    audio_after_loop_log--;
    fprintf(stderr,"MOVIE AUDIO_AU after_loop %s ret=%08X pts=%u audio=%u/%u video=%u/%u padding=%d\n",opened_movie,(unsigned)code,(unsigned)pts,movie.audio_frame,movie.audio_frames,movie.frame,movie.frames,audio_padding());
}
static void get_atrac_au(void) {
    if(valid_handle() && audio_padding()) {
        static int padding_logged=-1;
        if(padding_logged!=asset_index){padding_logged=asset_index;fprintf(stderr,"MOVIE AUDIO_PAD %s audio=%u/%u video=%u/%u\n",opened_movie,movie.audio_frame,movie.audio_frames,movie.frame,movie.frames);}
    }
    const int no_au=!(valid_handle()&&audio_padding()) && (!valid_handle() || !movie.audio || movie.audio_frame>=movie.audio_frames);
    if(no_au) audio_au_log(0x80618001u,0);
    if(no_au) { psp_ret(0x80618001u); return; }
    uint32_t p=psp_arg(2),pts=movie.pts+movie.audio_frame*4180;
    audio_au_log(0,pts);
    psp_write32(p,0); psp_write32(p+4,pts); psp_write32(p+8,0); psp_write32(p+12,pts);
    psp_write32(p+20,2112); if(psp_arg(3)) psp_write32(psp_arg(3),0); psp_ret(0);
}
static void decode_atrac(void) {
    if(valid_handle() && audio_padding()) {
        static const unsigned char padding[8192];
        if(psp_mem_write_block(psp_arg(2),padding,sizeof padding)) { psp_ret(0x80628002u); return; }
        ++movie.audio_frame; psp_ret(0); return;
    }
    if(!valid_handle() || !movie.audio || movie.audio_frame>=movie.audio_frames) { psp_ret(0x80618001u); return; }
    unsigned char samples[8192];
    if(fread(samples,1,sizeof samples,movie.audio)!=sizeof samples ||
        psp_mem_write_block(psp_arg(2),samples,sizeof samples)) { psp_ret(0x80628002u); return; }
    ++movie.audio_frame; psp_ret(0);
}
static void decode_avc(void) {
    if(!valid_handle() || !movie.video || movie.frame>=movie.frames) { psp_ret(0x80618001u); return; }
    uint32_t stride=psp_arg(2),dest=psp_read32(psp_arg(3)),status=psp_arg(4);
    if(stride<480 || stride>2048 || movie.format!=3 || !psp_mem_ptr(dest,stride*272*4)) {
        psp_unimplemented(psp_trace_last(),"MPEG output buffer or pixel format"); return;
    }
    unsigned char row[480*4];
    for(unsigned y=0;y<272;++y) {
        if(fread(row,1,sizeof row,movie.video)!=sizeof row) { psp_ret(0x80628002u); return; }
        psp_mem_write_block(dest+y*stride*4,row,sizeof row);
    }
    ++movie.frame; ++video_frames; if(status) psp_write32(status,1);
    /* Preserve buffered-input lifetime. Releasing every packet after one AU
     * makes the game's reader reach EOF after two frames and abort playback.
     * Packet-to-frame mapping is approximate for the converted asset bridge. */
    uint32_t consumed=(uint32_t)((uint64_t)movie.frame*(movie.size/2048)/movie.frames);
    uint32_t delta=consumed-movie.packets_consumed; movie.packets_consumed=consumed;
    ring.queued=delta<ring.queued ? ring.queued-delta : 0;
    if(ring.address) psp_write32(ring.address+12,ring.queued);
    if(movie.frame<=3 || movie.frame%60==0)
        fprintf(stderr,"MOVIE decode frame=%u dest=%08X stride=%u\n",movie.frame,dest,stride);
    psp_ret(0);
}
static void decode_stop(void) { if(psp_arg(3)) psp_write32(psp_arg(3),0); psp_ret(0); }
static void format(void) { movie.format=psp_read32(psp_arg(1)+4); psp_ret(0); }
void origins_movie_register(void) {
#define API(nid,name,fn) psp_hle_register(nid,"sceMpeg",name,fn)
    API(0x682A619B,"sceMpegInit",init); API(0x874624D6,"sceMpegFinish",finish);
    API(0xC132E22F,"sceMpegQueryMemSize",query_mem);
    API(0xD7A29F46,"sceMpegRingbufferQueryMemSize",ring_query);
    API(0x37295ED8,"sceMpegRingbufferConstruct",ring_construct);
    API(0x13407F13,"sceMpegRingbufferDestruct",ring_destruct);
    API(0xB5F6DC87,"sceMpegRingbufferAvailableSize",ring_available);
    API(0xB240A59E,"sceMpegRingbufferPut",ring_put);
    API(0xD8C5F121,"sceMpegCreate",create); API(0x606A4649,"sceMpegDelete",delete_movie);
    API(0x21FF80E4,"sceMpegQueryStreamOffset",query_offset); API(0x611E9E11,"sceMpegQueryStreamSize",query_size);
    API(0x42560F23,"sceMpegRegistStream",register_stream); API(0x591A4AA2,"sceMpegUnRegistStream",unregister_stream);
    API(0xA780CF7E,"sceMpegMallocAvcEsBuf",malloc_es); API(0xCEB870B1,"sceMpegFreeAvcEsBuf",free_es);
    API(0xF8DCB679,"sceMpegQueryAtracEsSize",atrac_size); API(0x167AFD9E,"sceMpegInitAu",init_au);
    API(0xFE246728,"sceMpegGetAvcAu",get_avc_au); API(0xE1CE83A7,"sceMpegGetAtracAu",get_atrac_au);
    API(0x0E3C2E9D,"sceMpegAvcDecode",decode_avc); API(0x740FCCD1,"sceMpegAvcDecodeStop",decode_stop);
    API(0xA11C7026,"sceMpegAvcDecodeMode",format); API(0x800C44DF,"sceMpegAtracDecode",decode_atrac);
#undef API
}
