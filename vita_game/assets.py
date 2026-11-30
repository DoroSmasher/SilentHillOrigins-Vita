"""Adapt host bridges and package every game asset without touching PC sources."""
from pathlib import Path
import concurrent.futures, json, os, re, struct, subprocess, hashlib

def movie_table_unit(gen):
    """builder (2026-11-25): the movie table as its own unit, movie_table.c, built on the player's PC from their image
    (movie-port.c ships prebuilt). Made from the paths-free movie_table.h that prepare_assets writes."""
    movies=(gen/'movie_table.h').read_text()
    head=re.search(r'static const struct \{[^}]*\} movie_assets\[\] =',movies);assert head
    write_changed(gen/'movie_table.c','#include <stdint.h>\n#include "movie_table_type.h"\n'+movies.replace(head[0],'const struct sho_movie_asset movie_assets[] =')
                  +'\nconst unsigned sho_movie_asset_count=sizeof movie_assets/sizeof movie_assets[0];\n')
def write_changed(path,text):
    if not path.exists() or path.read_text()!=text:path.write_text(text)

def buffered_audio_bridge(content):
    """Shared by Vita adapter generation and the desktop contract fixture."""
    edits = [
        ('#include "audio_table.h"\n', '#include "audio_table.h"\n#include "pcm_read_ahead.inc"\n'),
        ('typedef struct { FILE *pcm;', 'typedef struct { pcm_stream *pcm;'),
        ('t->pcm=fopen(audio_assets[i].path,"rb");',
         't->pcm=pcm_stream_open(audio_assets[i].path,(uint64_t)audio_assets[i].loop_start*4u,audio_assets[i].loop_end!=0);'),
        ('fclose(t->pcm); memset(t,0,sizeof *t);', 'pcm_stream_close(t->pcm); memset(t,0,sizeof *t);'),
        ('fseek(t->pcm,(long)t->position*4,SEEK_SET);', 'pcm_stream_seek(t->pcm,(uint64_t)t->position*4u);'),
        ('static void decode(void) {', 'static void decode_buffered(void) {'),
        ('uint32_t i=t->asset, limit=audio_assets[i].samples;',
         'uint32_t before_position=t->position; int before_loops=t->loops;\n    uint64_t before_cursor=t->pcm->pos;\n    uint32_t i=t->asset, limit=audio_assets[i].samples;'),
        ('if(fread(samples,4,n,t->pcm)!=n || psp_mem_write_block(psp_arg(1),samples,n*4)) {',
         '''size_t got=pcm_stream_read(t->pcm,samples,4,n);
    if(got==SIZE_MAX) {
        /* No bytes consumed: retry the exact loop boundary/limit next call. */
        t->position=before_position; t->loops=before_loops;
        pcm_stream_restore_cursor(t->pcm,before_cursor);
        psp_ret(0x80630023u); return;
    }
    if(got!=n || psp_mem_write_block(psp_arg(1),samples,n*4)) {'''),
        ('decoded_samples+=n;', 'decoded_samples+=n; pcm_decode_samples(n);'),
        ('void origins_audio_register(void) {',
         'static void decode(void) { pcm_decode_begin(); decode_buffered(); pcm_decode_report(0); }\nvoid origins_audio_register(void) {'),
    ]
    for old,new in edits:
        assert content.count(old)==1,old
        content=content.replace(old,new)
    return content

def prepare_bridges(root,out):
    """Refresh small host adapters without converting or packaging media."""
    gen=out/'generated';gen.mkdir(exist_ok=True)
    for name in ['font_hle','origins_hle']:   # vrw274: audio_hle replaced by audio_atrac.c
        content=(root/(name+'.c')).read_text(encoding='utf-8')
        if name=='font_hle':content=re.sub(r'"[A-Za-z]:[^"]*/psprecomp-check/bringup/fonts\.atlas"','"app0:/fonts.atlas"',content)   # any drive or folder (portable kit)
        if name=='audio_hle':
            content=content.replace('"bringup/unknown-atrac.bin"','"ux0:data/sho_native/unknown-atrac.bin"')
            content=buffered_audio_bridge(content)
        if re.search(r'"[A-Za-z]:[/\\]',content):
            raise RuntimeError('Desktop drive path in native adapter: '+name)
        write_changed(gen/(name+'.c'),content)

def movie_pack(ffmpeg,source,target,expected):
    stamp=target.with_suffix('.json')
    signature={'source_sha256':hashlib.file_digest(source.open('rb'),'sha256').hexdigest(),'frames':expected,'format':'MJPEG-q2-480x272-v1'}
    if target.exists() and stamp.exists() and json.loads(stamp.read_text())==signature:return
    partial=target.with_suffix('.partial');count=0;pending=b''
    with partial.open('wb') as out:
        process=subprocess.Popen([str(ffmpeg),'-nostdin','-hide_banner','-loglevel','error','-threads','1','-i',str(source),
            '-an','-vsync','0','-vf','scale=480:272,setpts=N/(30*TB)','-c:v','mjpeg','-threads','1','-q:v','2','-pix_fmt','yuvj420p','-f','image2pipe','pipe:1'],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        while True:
            chunk=process.stdout.read(65536)
            if not chunk:break
            pending+=chunk
            while True:
                end=pending.find(b'\xff\xd9')
                if end<0:break
                frame=pending[:end+2];pending=pending[end+2:]
                if not frame.startswith(b'\xff\xd8'):raise RuntimeError('Bad MJPEG frame boundary '+str(source))
                out.write(struct.pack('<I',len(frame)));out.write(frame);count+=1
        errors=process.stderr.read();rc=process.wait()
    if rc or pending or count!=expected:raise RuntimeError(f'{source.name}: frames {count}/{expected}, rc {rc}: {errors!r}')
    partial.replace(target);stamp.write_text(json.dumps(signature));print('Converted',source.name,count,target.stat().st_size,flush=True)

def movie_mp4(ffmpeg,source,target,pcm):
    """vrw244: a menu movie (BGMOVIE, BACK) for AvPlayer as native_movies.py made it when it played (bug7): the PMF's own
    H.264 stream copied (Sony's encoder; x264 re-encodes of vrw237-243 were never started by AvPlayer), video only (the game
    plays the menu music; pcm unused). menu_movie_native.c: app0:/movies/NAME.mp4 selects the hardware path."""
    _=pcm
    stamp=target.with_suffix('.json')
    signature={'video':hashlib.file_digest(source.open('rb'),'sha256').hexdigest(),'audio':None,'recipe':'copy-h264+aac48k-v1'}
    if target.exists() and stamp.exists() and json.loads(stamp.read_text())==signature:return
    partial=target.with_name(target.stem+'.partial.mp4')
    subprocess.run([str(ffmpeg),'-nostdin','-hide_banner','-loglevel','error','-y','-fflags','+genpts','-i',str(source),'-map','0:v:0',
                    '-c:v','copy','-avoid_negative_ts','make_zero','-movflags','+faststart',str(partial)],check=True)
    partial.replace(target);stamp.write_text(json.dumps(signature))

def prepare_movie_bridge(root,out):
    gen=out/'generated';gen.mkdir(exist_ok=True)
    content=(root/'movie_hle.c').read_text()
    content=content.replace('#define WIN32_LEAN_AND_MEAN\n#include <windows.h>\n#include <io.h>\n#include <fcntl.h>', '#include <strings.h>\n#define _stricmp strcasecmp\n#define STB_IMAGE_IMPLEMENTATION\n#define STBI_ONLY_JPEG\n#define STBI_NO_SIMD\n#include "third_party/stb_image.h"')
    content=content.replace('static HANDLE decoder_process;','')
    start=content.index('static void close_video(void)');end=content.index('int origins_movie_asset_index(void)',start)
    content=content[:start]+'''static void close_video(void){if(movie.video){fclose(movie.video);movie.video=NULL;}}
static FILE *open_video(const char *path){return fopen(path,"rb");}
'''+content[end:]
    start=content.index('    unsigned char row[480*4];');end=content.index('    ++movie.frame;',start)
    content=content[:start]+'''    uint64_t profile_start=sceKernelGetProcessTimeWide();
    unsigned char header[4];
    if(fread(header,1,4,movie.video)!=4){psp_ret(0x80628002u);return;}
    uint32_t bytes=header[0]|((uint32_t)header[1]<<8)|((uint32_t)header[2]<<16)|((uint32_t)header[3]<<24);
    if(!bytes||bytes>1024*1024){psp_unimplemented(psp_trace_last(),"movie frame size");return;}
    unsigned char *jpeg=malloc(bytes);if(!jpeg){psp_unimplemented(psp_trace_last(),"movie allocation");return;}
    if(fread(jpeg,1,bytes,movie.video)!=bytes){free(jpeg);psp_ret(0x80628002u);return;}
    uint64_t read_done=sceKernelGetProcessTimeWide();
    unsigned char *jpeg_check_data=jpeg;unsigned jpeg_check_bytes=bytes;
    int width,height,channels;unsigned char *rgba=stbi_load_from_memory(jpeg,bytes,&width,&height,&channels,4);
    if(!rgba||width!=480||height!=272){stbi_image_free(rgba);psp_unimplemented(psp_trace_last(),"movie JPEG decode");return;}
    uint64_t decode_done=sceKernelGetProcessTimeWide();
    for(unsigned y=0;y<272;++y)psp_mem_write_block(dest+y*stride*4,rgba+y*480*4,480*4);
    uint64_t write_done=sceKernelGetProcessTimeWide();
    game_movie_profile(read_done-profile_start,decode_done-read_done,write_done-decode_done,(const uint32_t*)rgba,(unsigned)video_frames+1);
    stbi_image_free(rgba);
'''+content[end:]
    content=content.replace('#define STBI_NO_SIMD','#define STBI_NEON')
    content=content.replace('static int initialized;', 'static int initialized,neon_failed;')
    content=content.replace('stbi_load_from_memory(jpeg,bytes,&width,&height,&channels,4)',
        '(neon_failed?(width=480,height=272,game_jpeg_reference(jpeg,bytes)):stbi_load_from_memory(jpeg,bytes,&width,&height,&channels,4))')
    content=content.replace('static void init(void) { initialized=1; psp_ret(0); }',
        'static void init(void) { initialized=1; fprintf(stderr,"MOVIE codec=MJPEG decoder=stb_image NEON=1 hardware_AVC=0\\n"); psp_ret(0); }')
    content=content.replace('    uint64_t decode_done=sceKernelGetProcessTimeWide();', '''    uint64_t decode_done=sceKernelGetProcessTimeWide();
    /* Compare independent scalar and NEON executions on two frames per movie.
       Comparison is outside decode timing. Preserve the scalar result if an
       implementation/ABI discrepancy appears rather than changing the image. */
    if(SHO_JPEG_VERIFY&&!neon_failed&&(movie.frame==0||movie.frame==59)){
        uint64_t verify_start=sceKernelGetProcessTimeWide();
        unsigned char *reference=game_jpeg_reference(jpeg_check_data,jpeg_check_bytes);
        uint64_t scalar_done=sceKernelGetProcessTimeWide();
        if(!reference){free(jpeg_check_data);stbi_image_free(rgba);psp_unimplemented(psp_trace_last(),"movie scalar verification");return;}
        unsigned mismatch=0;for(unsigned j=0;j<480*272*4;j++)if(rgba[j]!=reference[j])mismatch++;
        fprintf(stderr,"MOVIE JPEG VERIFY asset=%d frame=%u mismatched_bytes=%u neon_ms=%.3f scalar_ms=%.3f outside_decode_profile=1\\n",asset_index,movie.frame+1,mismatch,(decode_done-read_done)/1000.,(scalar_done-verify_start)/1000.);
        if(mismatch){neon_failed=1;stbi_image_free(rgba);rgba=reference;fputs("MOVIE NEON DISABLED scalar fallback selected\\n",stderr);}else free(reference);
    }
    free(jpeg_check_data);
    uint64_t verification_done=sceKernelGetProcessTimeWide();''')
    content=content.replace('stbi_image_free(rgba);psp_unimplemented(psp_trace_last(),"movie JPEG decode")',
                            'free(jpeg_check_data);stbi_image_free(rgba);psp_unimplemented(psp_trace_last(),"movie JPEG decode")')
    content=content.replace('write_done-decode_done,(const uint32_t*)rgba',
                            'write_done-verification_done,(const uint32_t*)rgba')
    # 00.24: Cross skips the KONAMI/CLIMAX logo movies. The skip moves both
    # streams to their end, so the game takes its normal end-of-stream path
    # (get_avc_au reports no more access units). A fresh press is required:
    # Cross must be seen released during the logo first.
    before='static void get_avc_au(void) {'
    assert content.count(before)==1
    content=content.replace(before,'''static int logo_skip_armed;
static void logo_skip_poll(void){
    if(!movie.selected||movie.frame>=movie.frames)return;
    if(strcasecmp(opened_movie,"KONAMI.PMF")&&strcasecmp(opened_movie,"CLIMAX.PMF")){logo_skip_armed=0;return;}
    SceCtrlData pad={0};sceCtrlPeekBufferPositive(0,&pad,1);
    if(!(pad.buttons&SCE_CTRL_CROSS)){logo_skip_armed=1;return;}
    if(!logo_skip_armed)return;
    logo_skip_armed=0;
    fprintf(stderr,"MOVIE SKIP %s frame=%u/%u audio=%u/%u\\n",opened_movie,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames);
    movie.frame=movie.frames;movie.audio_frame=movie.audio_frames;
}
static void get_avc_au(void) {
    logo_skip_poll();''')
    # The game ends playback only after its reader reaches the PMF's end. Each
    # decoded frame normally releases ring packets; after a skip nothing is
    # decoded, the ring stays full and the reader stalls forever (00.24 white
    # screen). Once all frames are out, treat queued packets as consumed.
    before='static void ring_available(void) {'
    assert content.count(before)==1
    content=content.replace(before,'''static void drain_finished(void){
    if(movie.selected&&movie.frame>=movie.frames&&ring.queued){ring.queued=0;if(ring.address)psp_write32(ring.address+12,0);}
}
static void ring_available(void) {
    drain_finished();''')
    before='static void ring_put(void) {\n'
    assert content.count(before)==1
    content=content.replace(before,before+'    drain_finished();\n')
    # 00.70: a skip from the video thread's get_avc_au can land between the
    # audio thread's successful get_atrac_au and its decode_atrac. The old
    # decode then answered "no AU" for an AU the game already holds, and the
    # game's audio thread never finished (white screen, CLIMAX skipped at
    # frame 1, device-run54). Decode such an AU as silence and report the end
    # on the next get. The first returns after a skip are logged.
    before='static int initialized,neon_failed;'
    assert content.count(before)==1
    content=content.replace(before,before+'''
static int audio_au_pending,after_skip_log;
static void movie_after_skip(const char *where,uint32_t ret){
    if(after_skip_log>0){after_skip_log--;fprintf(stderr,"MOVIE AFTER_SKIP %s ret=%08X video=%u/%u audio=%u/%u ring=%u\\n",where,(unsigned)ret,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames,ring.queued);}
}''')
    assert content.count('{ psp_ret(0x80618001u); return; }')==4
    content=content.replace('{ psp_ret(0x80618001u); return; }','{ movie_after_skip(__func__,0x80618001u); psp_ret(0x80618001u); return; }')
    assert content.count('memset(&movie,0,sizeof movie)')==2
    content=content.replace('memset(&movie,0,sizeof movie)','memset(&movie,0,sizeof movie),audio_au_pending=0')
    before='    psp_write32(p+20,2112); if(psp_arg(3)) psp_write32(psp_arg(3),0); psp_ret(0);'
    assert content.count(before)==1
    content=content.replace(before,'    psp_write32(p+20,2112); if(psp_arg(3)) psp_write32(psp_arg(3),0); audio_au_pending=1; psp_ret(0);')
    before='static void decode_atrac(void) {\n'
    assert content.count(before)==1
    content=content.replace(before,before+'''    if(audio_au_pending && valid_handle() && movie.audio && movie.audio_frame>=movie.audio_frames && movie.frame>=movie.frames) {
        static const unsigned char silence[8192];audio_au_pending=0;
        uint32_t r=psp_mem_write_block(psp_arg(2),silence,sizeof silence)?0x80628002u:0u;
        fprintf(stderr,"MOVIE SKIP held audio AU decoded as silence ret=%08X\\n",(unsigned)r);
        psp_ret(r); return;
    }
    audio_au_pending=0;
''')
    before='    fprintf(stderr,"MOVIE SKIP %s frame=%u/%u audio=%u/%u\\n",opened_movie,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames);'
    assert content.count(before)==1
    content=content.replace(before,'    fprintf(stderr,"MOVIE SKIP %s frame=%u/%u audio=%u/%u audio_au_held=%d\\n",opened_movie,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames,audio_au_pending);after_skip_log=12;')
    # 00.78: both white-screen hangs after the 00.24 fix skipped CLIMAX at
    # decoded frame 1 (device-run54, device-run77); skips at frames 2..120
    # (about 90 in the logs) all continued. The game's player apparently
    # needs more than one decoded frame before it can take the end of the
    # stream. A press is latched at once and applied from frame 3 on.
    before="""    if(!(pad.buttons&SCE_CTRL_CROSS)){logo_skip_armed=1;return;}
    if(!logo_skip_armed)return;
    logo_skip_armed=0;
"""
    assert content.count(before)==1
    content=content.replace(before,"""    if(!logo_skip_requested){
        if(!(pad.buttons&SCE_CTRL_CROSS)){logo_skip_armed=1;return;}
        if(!logo_skip_armed)return;
        logo_skip_armed=0;logo_skip_requested=1;
    }
    if(movie.frame<3)return;
    logo_skip_requested=0;
""")
    before='static int logo_skip_armed;'
    assert content.count(before)==1
    content=content.replace(before,'static int logo_skip_armed,logo_skip_requested;')
    before='{logo_skip_armed=0;return;}'
    assert content.count(before)==1
    content=content.replace(before,'{logo_skip_armed=0;logo_skip_requested=0;return;}')
    # 00.79/00.82: native playback. At decoded frame 3 (the game's player has
    # taken its first frames, see 00.78), a movie with app0:/movies/NAME.mp4
    # is started on sceAvPlayer (native_movie.c), which shows it on its own
    # threads. The game keeps running: decode_avc waits (psp_sched_delay, other
    # guest threads run) until the native frame of the same index is shown,
    # then accounts the frame without decoding. When the native movie ends or
    # is skipped -- or the game deletes the movie -- playback stops and both
    # streams are put at their end, as a skip does. A failed start keeps the
    # emulated path. Logos skip with Cross or Start, other movies with Start.
    before='static void get_avc_au(void) {\n    logo_skip_poll();'
    assert content.count(before)==1
    content=content.replace(before,"""extern int sho_native_movie_exists(const char *path);
extern int sho_native_movie_start(const char *path,unsigned skip_buttons);
extern unsigned sho_native_movie_shown(void);
extern int sho_native_movie_state(void);
extern int sho_native_movie_paused(void);
extern const uint32_t *sho_native_movie_take(unsigned index,unsigned *native_index);
extern void sho_overlay_diag(const char *why);
extern void sho_native_movie_finish(void);
extern void sho_native_movie_note_frame(unsigned index);
extern void sho_native_movie_go_live(unsigned game_index,unsigned jpeg_frames);
extern int psp_sched_delay(uint64_t usec);
static void native_end(const char *why){
    if(!native_active)return;
    sho_native_movie_finish();native_active=0;native_live=0;native_jpeg_frames=0;
    /* bug7e: why= skipped (port skip button on a logo), delete (the game ended
     * it: its own skip or its end), ended (player inactive: end of stream or
     * an early stop, see PLAYER_INACTIVE), stalled, game_end (game's stream end);
     * the pad state tells a button skip from a natural end. */
    SceCtrlData end_pad={0};sceCtrlPeekBufferPositive(0,&end_pad,1);
    fprintf(stderr,"MOVIE NATIVE END %s t_us=%llu why=%s game_frame=%u/%u audio=%u/%u native_shown=%u buttons=%08X\\n",opened_movie,(unsigned long long)sceKernelGetProcessTimeWide(),why,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames,sho_native_movie_shown(),(unsigned)end_pad.buttons);
    movie.frame=movie.frames;movie.audio_frame=movie.audio_frames;
}
static void native_poll(void){
    if(native_active){if(sho_native_movie_state()){const int st=sho_native_movie_state();native_end(st==2?"skipped":st==3?"stalled":"ended");}else if(movie.frame>=movie.frames)native_end("game_end");return;}
    if(!movie.selected||native_tried||movie.frame<3||movie.frame>=movie.frames)return;
    native_tried=1;
    char base[sizeof opened_movie];memcpy(base,opened_movie,sizeof base);base[sizeof base-1]=0;char *dot=strrchr(base,'.');if(dot)*dot=0;
    char path[sizeof base+24];snprintf(path,sizeof path,"app0:/movies/%s.mp4",base);
    if(!sho_native_movie_exists(path))return;
    const int logo=!strcasecmp(opened_movie,"KONAMI.PMF")||!strcasecmp(opened_movie,"CLIMAX.PMF");
    /* fmv1: the game composites the movie (its own frame, menus and subtitles
     * on top); only the logos keep the port's skip. Story movies: Start opens
     * the game's own pause menu, whose skip deletes the movie. */
    const int r=sho_native_movie_start(path,logo?(SCE_CTRL_CROSS|SCE_CTRL_START):0u);
    fprintf(stderr,"MOVIE NATIVE START %s result=%d at_frame=%u/%u audio=%u/%u\\n",opened_movie,r,movie.frame,movie.frames,movie.audio_frame,movie.audio_frames);
    if(!r){native_active=1;native_live=0;native_jpeg_frames=0;}
}
static void get_avc_au(void) {
    native_poll();
    logo_skip_poll();""")
    before='if(!valid_handle() || !movie.video || movie.frame>=movie.frames) { movie_after_skip(__func__,0x80618001u); psp_ret(0x80618001u); return; }'
    assert content.count(before)==1
    content=content.replace(before,before+"""
    /* bug7g: while the native player is behind the game's frame, the game
     * keeps decoding its own JPEG frames (the code below this block) instead
     * of waiting for the player's start-up (bug7f: 240-322 ms per movie). */
    if(native_active&&!native_live){
        sho_native_movie_note_frame(movie.frame);
        if(!sho_native_movie_state()&&sho_native_movie_shown()>movie.frame){native_live=1;sho_native_movie_go_live(movie.frame,native_jpeg_frames);}
        else native_jpeg_frames++;
    }
    if(native_active&&native_live){
        /* fmv1: the game's decoder output is the newest hardware-decoded
         * frame; the game draws it, then its subtitles and menus over it. */
        const uint64_t wait_from=sceKernelGetProcessTimeWide();
        while(native_active&&!sho_native_movie_state()&&sho_native_movie_shown()<=movie.frame){
            if(sceKernelGetProcessTimeWide()-wait_from>5000000u){
                fprintf(stderr,"MOVIE NATIVE WAIT_TIMEOUT %s game_frame=%u shown=%u paused=%d\\n",opened_movie,movie.frame,sho_native_movie_shown(),sho_native_movie_paused());break;}
            psp_sched_delay(4000);
        }
        {
            const uint32_t stride=psp_arg(2),dest=psp_arg(3)?psp_read32(psp_arg(3)):0u;unsigned native_index=0;
            const uint32_t *frame=sho_native_movie_take(movie.frame,&native_index);
            static unsigned composed,refused;
            if(frame&&stride>=480&&stride<=2048&&movie.format==3&&psp_mem_ptr(dest,stride*272u*4u)){
                for(unsigned y=0;y<272;y++)psp_mem_write_block(dest+y*stride*4u,frame+y*480u,480u*4u);
                if(++composed<=3||composed%300u==0)fprintf(stderr,"MOVIE COMPOSITE %s game_frame=%u native_frame=%u dest=%08X stride=%u composed=%u\\n",opened_movie,movie.frame,native_index,dest,stride,composed);
                if(movie.frame==63)sho_overlay_diag("movie_running");
            }else if(refused++<8)fprintf(stderr,"MOVIE COMPOSITE refused %s frame=%d dest=%08X stride=%u format=%u\\n",opened_movie,frame!=NULL,dest,stride,movie.format);
        }
        const uint32_t native_status=psp_arg(4);
        ++movie.frame;++video_frames;if(native_status)psp_write32(native_status,1);
        uint32_t consumed=(uint32_t)((uint64_t)movie.frame*(movie.size/2048)/movie.frames);
        uint32_t delta=consumed-movie.packets_consumed;movie.packets_consumed=consumed;
        ring.queued=delta<ring.queued?ring.queued-delta:0;if(ring.address)psp_write32(ring.address+12,ring.queued);
        psp_ret(0);return;
    }""")
    # 00.83: the soundtrack comes from AvPlayer through the game's mixer;
    # the game's own ATRAC path for the same movie decodes silence meanwhile.
    before='    audio_au_pending=0;\n'
    assert content.count(before)==1
    content=content.replace(before,before+"""    if(native_active&&native_live&&valid_handle()&&movie.audio&&movie.audio_frame<movie.audio_frames){
        static const unsigned char native_silence[8192];
        if(psp_mem_write_block(psp_arg(2),native_silence,sizeof native_silence)){psp_ret(0x80628002u);return;}
        ++movie.audio_frame;psp_ret(0);return;
    }
""")
    before='static void delete_movie(void) {\n'
    assert content.count(before)==1
    content=content.replace(before,before+'    native_end("delete");\n')
    content=content.replace('static int audio_au_pending,after_skip_log;','static int audio_au_pending,after_skip_log,native_tried,native_active,native_live;static unsigned native_jpeg_frames;static void native_end(const char *why);')
    before='movie.frames=movie_assets[i].frames; movie.frame=0; movie.selected=1;'
    assert content.count(before)==1
    content=content.replace(before,before+' native_tried=0;')
    # The P100/P101 queue probe keeps a heap address across movie reopen and
    # dereferences a stale PTS table (savevit3 crash at 08887DF0). Keep the
    # established game-composited JPEG path for the menu background. Story
    # MP4 playback and its NEON conversion remain enabled.
    # bug7b: a story movie on AvPlayer is never rewound by a seek.
    before='static void movie_rewind(void) {\n'
    assert content.count(before)==1
    content=content.replace(before,before+'    if(native_active)return;\n')
    before='    native_tried=1;\n'
    assert content.count(before)==1
    # bug7: BACK (brightness / subtitles screen) is a menu background like
    # BGMOVIE: its MP4 is pulled at 08887F40, never played as a story movie.
    content=content.replace(before,before+'    if(!strcasecmp(opened_movie,"BGMOVIE.PMF")||!strcasecmp(opened_movie,"BACK.PMF"))return;\n')
    # Native menu frames pass through the live retail queue draw argument.
    # Keep the original JPEG/audio/EOF paths as fallback and story playback.
    content = content.replace('extern int sho_native_movie_exists',
        '#ifdef SHO_NATIVE_SAVEDATA\nextern void sho_menu_movie_begin(const char *name);\nextern void sho_menu_movie_end(void);\nextern int sho_menu_movie_decode(uint32_t dest,unsigned stride);\n#endif\nextern int sho_native_movie_exists',1)
    before='movie.frames=movie_assets[i].frames; movie.frame=0; movie.selected=1; native_tried=0;'
    assert content.count(before)==1
    content=content.replace(before,before+'\n#ifdef SHO_NATIVE_SAVEDATA\n    sho_menu_movie_begin(opened_movie);\n#endif\n')
    # bug7d: a story movie's player is opened on the worker when the game
    # selects its PMF (native_poll starts it three frames later); a movie
    # deleted before that gives the prepared player up.
    before='static void native_poll(void){\n'
    assert content.count(before)==1
    content=content.replace(before,'''static void native_prepare(void){
    if(!strcasecmp(opened_movie,"BGMOVIE.PMF")||!strcasecmp(opened_movie,"BACK.PMF"))return;
    char base[sizeof opened_movie];memcpy(base,opened_movie,sizeof base);base[sizeof base-1]=0;char *dot=strrchr(base,'.');if(dot)*dot=0;
    char path[sizeof base+24];snprintf(path,sizeof path,"app0:/movies/%s.mp4",base);
    if(sho_native_movie_exists(path))sho_native_movie_prepare(path);
}
'''+before)
    before='movie.frames=movie_assets[i].frames; movie.frame=0; movie.selected=1; native_tried=0;'
    assert content.count(before)==1
    content=content.replace(before,before+' native_prepare();')
    before='    native_end("delete");\n'
    assert content.count(before)==1
    content=content.replace(before,before+'    sho_native_movie_unprepare();\n')
    content='extern int sho_native_movie_exists(const char *path);\nextern void sho_native_movie_prepare(const char *path);\nextern void sho_native_movie_unprepare(void);\nstatic void native_prepare(void);\n'+content
    # Declare before select_movie, not only before get_avc_au.
    declaration='#ifdef SHO_NATIVE_SAVEDATA\nextern void sho_menu_movie_begin(const char *name);\nextern void sho_menu_movie_end(void);\nextern int sho_menu_movie_decode(uint32_t dest,unsigned stride);\n#endif\n'
    content=content.replace(declaration,'',1)
    content=declaration+content
    before='    native_end("delete");\n'
    assert content.count(before)==1
    content=content.replace(before,before+'#ifdef SHO_NATIVE_SAVEDATA\n    sho_menu_movie_end();\n#endif\n')
    start=content.index('    uint64_t profile_start=sceKernelGetProcessTimeWide();')
    end=content.index('    ++movie.frame;',start)
    # bug7c: a pulled menu frame keeps the stream index at real time
    # (sho_menu_movie_pace skips access units when the menu ticks slower than
    # 30/s), so the picture does not end after its soundtrack.
    content=content[:start]+'#ifdef SHO_NATIVE_SAVEDATA\n    if(sho_menu_movie_decode(dest,stride))movie.frame=sho_menu_movie_pace(movie.frame,movie.frames);\n    else\n#endif\n    {\n'+content[start:end]+'    }\n'+content[end:]
    content='#ifdef SHO_NATIVE_SAVEDATA\nextern unsigned sho_menu_movie_pace(unsigned frame,unsigned frames);\n#endif\n'+content
    movie_wall=[('static void decode_avc(void) {','static void decode_avc(void) {\n    wall44_scope wall_movie __attribute__((cleanup(wall44_leave)))=wall44_enter(W44_MOVIE_READ,0);'),
                ('    uint64_t read_done=sceKernelGetProcessTimeWide();','    uint64_t read_done=sceKernelGetProcessTimeWide();\n    wall44_leave(&wall_movie);wall_movie=wall44_enter(W44_MOVIE_DECODE,0);'),
                ('    if(SHO_JPEG_VERIFY&&!neon_failed&&(movie.frame==0||movie.frame==59)){','    if(SHO_JPEG_VERIFY&&!neon_failed&&(movie.frame==0||movie.frame==59)){\n        WALL44_SCOPE(W44_REPORT,0);'),
                ('    uint64_t verification_done=sceKernelGetProcessTimeWide();','    uint64_t verification_done=sceKernelGetProcessTimeWide();\n    wall44_leave(&wall_movie);wall_movie=wall44_enter(W44_MOVIE_WRITE,0);')]
    for before,after in movie_wall:
        assert content.count(before)==1,before
        content=content.replace(before,after)
    # Fable M3 (2026-11-01): the game's movie loop (REA 08888D8C) feeds the ring
    # and asks for a video AU inside one call, leaving it only on a picture or
    # when video AND audio both answer NO_DATA. A movie without audio (SHO_GD,
    # the ending) skipped mid-stream answered NO_DATA for ever: the game hung in
    # that call (191903 GetAvcAu, fab10). Ended without audio, answer an error:
    # the loop leaves, the next frames feed the rest, the ring drains, and the
    # game's own end check (all fed, 0x60 free) closes the movie.
    before='    if(!valid_handle() || !movie.selected || movie.frame>=movie.frames || !ring.queued) { movie_after_skip(__func__,0x80618001u); psp_ret(0x80618001u); return; }'
    assert content.count(before)==1
    content=content.replace(before,'    if(valid_handle() && movie.selected && movie.frame>=movie.frames && !movie.audio) { movie_after_skip(__func__,0x806101FEu); psp_ret(0x806101FEu); return; }'+chr(10)+before)
    # bug7g: the scalar JPEG check (30-36 ms, every movie's first frame) sat in
    # the movie-change stall (diagnostics_us 35-48 ms in GUEST_FRAME seq 174/330/
    # 520/830); 10 of 10 checks in run-bug7f-watch had mismatched_bytes=0.
    content=at3p_bridge(avc_bridge(content))
    # builder (2026-11-25): the movie table (from the player's image) is its own unit, movie_table.c, built on the
    # player's PC; this file sees only the type and the count (movie_table_type.h), so it can ship prebuilt.
    assert content.count('#include "movie_table.h"')==1
    content=content.replace('#include "movie_table.h"','#include "movie_table_type.h"')
    content=content.replace('sizeof movie_assets/sizeof movie_assets[0]','sho_movie_asset_count')
    assert 'sizeof movie_assets' not in content
    write_changed(gen/'movie-port.c','#ifndef SHO_JPEG_VERIFY\n#define SHO_JPEG_VERIFY 0\n#endif\n#include <psp2/kernel/processmgr.h>\n#include <psp2/ctrl.h>\n#include "game.h"\n#include "wall44.h"\n'+content)

def at3p_bridge(content):
    """vrw282 (size step 3): the movie sound from the game's own stream, decoded on the Vita (movie_at3p.c, FFmpeg's
    ATRAC3plus), instead of the converted copies (movies/NN.pcm, 400 MB). movie.audio only marks a movie with sound;
    sceMpegGetAtracAu answers NO_DATA until a whole frame is demuxed from the ring; sceMpegAtracDecode gives the
    decoded frame (8192 bytes, the old PCM block)."""
    def once(old,new,count=1):
        nonlocal content
        assert content.count(old)==count,old[:80]
        content=content.replace(old,new)
    once('static uint32_t ring_read;   /* vrw266: next unread packet */\n',
         'static uint32_t ring_read;   /* vrw266: next unread packet */\n'
         'extern void sho_at3p_reset(void);\nextern int sho_at3p_wait(int (*pull)(void));\nextern int sho_at3p_movie_block(void *out,int (*pull)(void));\n'
         'static int at3p_open_marker;   /* vrw282: movie.audio marks a movie with sound */\n')
    once('fopen(movie_assets[i].audio,"rb")','(sho_at3p_reset(),(FILE*)&at3p_open_marker)')
    once('fclose(movie.audio)','(sho_at3p_reset(),movie.audio=NULL)',3)
    once('if(movie.audio) fseek(movie.audio,0,SEEK_SET);','if(movie.audio) sho_at3p_reset();   /* vrw282: the loop starts the sound stream over */')
    once('(!valid_handle() || !movie.audio || movie.audio_frame>=movie.audio_frames);',
         '(!valid_handle() || !movie.audio || movie.audio_frame>=movie.audio_frames || !sho_at3p_wait(avc_pull));   /* vrw282 */')
    once('if(fread(samples,1,sizeof samples,movie.audio)!=sizeof samples ||','if(sho_at3p_movie_block(samples,avc_pull)!=0 ||   /* vrw282 */')
    return content

def avc_bridge(content):
    """vrw266: the movie picture from the game's own stream, decoded by the Vita's H.264 hardware (movie_avc.c),
    instead of the MJPEG copies (movies/NN.mjpg, 965 MB). The sceMpeg ring becomes a real ring: packets are
    written after the unread ones (wrapping), and sceMpegGetAvcAu demuxes them until one whole picture is
    buffered; packets are freed as they are demuxed (no more frame-proportional release)."""
    def once(old,new):
        nonlocal content
        assert content.count(old)==1,old[:80]
        content=content.replace(old,new)
    once('static struct { uint32_t address, packets, data, callback, user, queued; } ring;',
         'static struct { uint32_t address, packets, data, callback, user, queued; } ring;\nstatic uint32_t ring_read;   /* vrw266: next unread packet */\n'
         'extern void sho_avc_reset(void);\nextern void sho_avc_feed(const uint8_t *pack);\nextern int sho_avc_au_ready(int last);\nextern int sho_avc_decode(uint32_t *rgba,unsigned frames);\nextern int sho_avc_ready(unsigned frames);\nextern int sho_avc_wants_packets(void);\n'
         'extern void sho_avc_set_pull(int (*pull)(void));\n'
         'extern void sho_avc_prefetch(unsigned frames);\nextern void sho_avc_boot(void);\n'
         '/* vrw268: one ring packet to the demuxer (movie_avc.c); 0 = the ring is empty. Used by sceMpegGetAvcAu and\n'
         ' * by the decoder itself, which decodes ahead (the Vita decoder gives a picture back three AUs late). */\n'
         'static int avc_pull(void){\n'
         '    if(!ring.queued) return 0;\n'
         '    sho_avc_feed((const uint8_t*)psp_mem_ptr(ring.data+ring_read*2048u,2048));\n'
         '    ring_read=(ring_read+1)%ring.packets; ring.queued--;\n'
         '    if(ring.address) psp_write32(ring.address+12,ring.queued);\n'
         '    return 1;\n'
         '}')
    once('static void close_video(void){if(movie.video){fclose(movie.video);movie.video=NULL;}}\nstatic FILE *open_video(const char *path){return fopen(path,"rb");}',
         '/* vrw266: movie.video only marks an open movie; the picture comes from the ring (movie_avc.c). */\n'
         'static int avc_open_marker;\nstatic void close_video(void){movie.video=NULL;}\n'
         'extern void sho_avc_hd_select(const char *name);   /* hd1: the PS2 picture of this movie, if the player made it */\n'
         'static FILE *open_video(const char *path){(void)path;sho_avc_set_pull(avc_pull);sho_avc_hd_select(opened_movie);sho_avc_reset();return (FILE*)&avc_open_marker;}')
    once('fprintf(stderr,"MOVIE codec=MJPEG decoder=stb_image NEON=1 hardware_AVC=0\\n");',
         'fprintf(stderr,"MOVIE codec=H264 decoder=sceAvcdec source=game_ring\\n");sho_avc_boot();')   # vrw271: the decoder thread starts here
    once('ring.callback=psp_arg(4); ring.user=psp_arg(5); ring.queued=0;','ring.callback=psp_arg(4); ring.user=psp_arg(5); ring.queued=0; ring_read=0;')
    once('static void ring_destruct(void) { memset(&ring,0,sizeof ring); psp_ret(0); }','static void ring_destruct(void) { memset(&ring,0,sizeof ring); ring_read=0; psp_ret(0); }')
    once("""    psp_cpu_state saved=psp_cpu;
    psp_cpu.r[PSP_REG_A0]=ring.data; psp_cpu.r[PSP_REG_A1]=n;
    psp_cpu.r[PSP_REG_A2]=ring.user; psp_cpu.r[PSP_REG_RA]=0xFFFFFFFCu;
    psp_dispatch(ring.callback); int32_t count=(int32_t)psp_cpu.r[PSP_REG_V0]; psp_cpu=saved;
    if(count>0) { if((uint32_t)count>n) count=(int32_t)n; ring.queued+=(uint32_t)count; psp_write32(ring.address+12,ring.queued); }
    psp_ret((uint32_t)count);""","""    /* vrw266: packets go after the unread ones, wrapping at the ring's end (two
     * callback reads, as the PSP's sceMpegRingbufferPut does). */
    int32_t total=0;
    while(n){
        const uint32_t write=(ring_read+ring.queued)%ring.packets;
        uint32_t chunk=ring.packets-write; if(chunk>n) chunk=n;
        psp_cpu_state saved=psp_cpu;
        psp_cpu.r[PSP_REG_A0]=ring.data+write*2048u; psp_cpu.r[PSP_REG_A1]=chunk;
        psp_cpu.r[PSP_REG_A2]=ring.user; psp_cpu.r[PSP_REG_RA]=0xFFFFFFFCu;
        psp_dispatch(ring.callback); int32_t count=(int32_t)psp_cpu.r[PSP_REG_V0]; psp_cpu=saved;
        if(count<=0) { if(!total) total=count; break; }
        if((uint32_t)count>chunk) count=(int32_t)chunk;
        ring.queued+=(uint32_t)count; total+=count; n-=(uint32_t)count;
        psp_write32(ring.address+12,ring.queued);
        if((uint32_t)count<chunk) break;
    }
    sho_avc_prefetch(movie.frames);   /* vrw271: the decoder thread starts on the new packets at once */
    psp_ret((uint32_t)total);""")
    # vrw271: when the game deletes a movie, the decoder thread makes the decoder new in the background at once,
    # not when the next movie opens (vrw270: 50-57 ms inside sceMpegQueryStreamOffset at every menu movie start).
    once('static void delete_movie(void) {\n    native_end("delete");',
         'static void delete_movie(void) {\n    sho_avc_reset();\n    native_end("delete");')
    once('    if(!valid_handle() || !movie.selected || movie.frame>=movie.frames || !ring.queued) { movie_after_skip(__func__,0x80618001u); psp_ret(0x80618001u); return; }',
         """    if(!valid_handle() || !movie.selected || movie.frame>=movie.frames) { movie_after_skip(__func__,0x80618001u); psp_ret(0x80618001u); return; }
    {   /* vrw266: demux ring packets until one whole picture (AU) is buffered;
         * the last picture is the rest of the stream once the ring is empty. */
        while(!sho_avc_ready(movie.frames)&&sho_avc_wants_packets()&&avc_pull()){}   /* vrw277: never past the AU queue */
        if(!sho_avc_ready(movie.frames)) { psp_ret(0x80618001u); return; }   /* vrw269: only when a picture can come out */
    }""")
    start=content.index('    uint64_t profile_start=sceKernelGetProcessTimeWide();')
    end=content.index('    stbi_image_free(rgba);\n',start)+len('    stbi_image_free(rgba);\n')
    content=content[:start]+"""    {   /* vrw266: the next picture of the game's own stream on the Vita's H.264 hardware */
        static uint32_t avc_rgba[480*272] __attribute__((aligned(16)));
        wall44_leave(&wall_movie);wall_movie=wall44_enter(W44_MOVIE_DECODE,0);
        const int got=sho_avc_decode(avc_rgba,movie.frames);   /* vrw269: the stream's end by its picture count */
        if(got!=0){   /* vrw267: a picture, or black on an error (never the old buffer contents) */
            wall44_leave(&wall_movie);wall_movie=wall44_enter(W44_MOVIE_WRITE,0);
            for(unsigned y=0;y<272;++y)psp_mem_write_block(dest+y*stride*4,avc_rgba+y*480,480*4);
        }else{static unsigned missed;if(missed++<8)fprintf(stderr,"MOVIE AVC no picture %s frame=%u/%u rc=%d\\n",opened_movie,movie.frame,movie.frames,got);}
    }
"""+content[end:]
    once("""    uint32_t consumed=(uint32_t)((uint64_t)movie.frame*(movie.size/2048)/movie.frames);
    uint32_t delta=consumed-movie.packets_consumed; movie.packets_consumed=consumed;
    ring.queued=delta<ring.queued ? ring.queued-delta : 0;
    if(ring.address) psp_write32(ring.address+12,ring.queued);
""","""    /* vrw266: packets are freed as sceMpegGetAvcAu demuxes them. */
""")
    return content

def prepare_assets(root,out):
    gen=out/'generated';gen.mkdir(exist_ok=True)
    data=out/'assets';data.mkdir(exist_ok=True)
    if os.environ.get('SHO_BUILDER')=='1':
        # the player's builder: their own image, the boot.elf and movie table made from it (builder/), no fonts.atlas
        # (the system font comes from ScePgf since vrw259; the atlas is never opened)
        # the image is not in the VPK: the player copies it to ux0:data/sho_native/game.iso (host.c sho_game_iso)
        entries=[(Path(os.environ['SHO_BOOT_ELF']),'boot.elf')]
    else:
        ours=(root/'inputs/our_image.txt').read_text(encoding='utf-8').splitlines()   # our PC only (never packed): our image, fonts.atlas
        entries=[(Path(ours[0].strip()),'game.iso'),
                 (root/'inputs/BOOT.fixed.elf','boot.elf'),(root/ours[1].strip(),'fonts.atlas')]
    # vrw274: no audio/*.pcm: the music is decoded on the Vita from the game's own ATRAC3 stream (audio_atrac.c)
    movies=Path(os.environ.get('SHO_MOVIE_TABLE',str(root/'movie_table.h'))).read_text();ffmpeg=Path(re.search(r'SHO_MOVIE_FFMPEG "([^"]*)"',movies)[1])
    jobs=[];mp4_jobs=[]
    for i,match in enumerate(re.finditer(r'\{0x[0-9A-F]+u,(\d+)u,(\d+)u,"([^"]+)","([^"]*)","([^"]*)"\}',movies)):
        # vrw266: no picture files: the game's own stream is decoded on the Vita's H.264 hardware (movie_avc.c)
        if match[4]:movies=movies.replace('"'+match[4]+'"','""')
        # vrw282: no movies/NN.pcm: the movie sound is decoded on the Vita from the game's own stream (movie_at3p.c)
        if match[5]:movies=movies.replace('"'+match[5]+'"','""')
    write_changed(gen/'movie_table.h',movies)
    movie_table_unit(gen)
    prepare_bridges(root,out)
    prepare_movie_bridge(root,out)
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for future in concurrent.futures.as_completed([pool.submit(movie_pack,*j) for j in jobs]+[pool.submit(movie_mp4,*j) for j in mp4_jobs]):future.result()
    entries.append((root/'vita_game/third_party/LICENSE','licenses/stb.txt'))
    entries.append((root/'vita_game/third_party/ffmpeg_atrac/COPYING.LGPLv2.1','licenses/ffmpeg-lgpl-2.1.txt'))   # vrw274: FFmpeg ATRAC3 decoder
    entries.append((root/'repo/LICENSE','licenses/psprecomp.txt'))
    entries.append((root/'gpu/LICENSE.last-raven','licenses/last-raven.txt'))
    entries.append((root/'gpu/PROVENANCE.md','licenses/gpu-provenance.txt'))
    if os.environ.get('SHO_RELEASE')!='1' and (root/'vita_game/README.md').is_file():entries.append((root/'vita_game/README.md','README.txt'))   # our internal journal: never in the release candidate (a players' README comes later)
    for path,name in entries:
        if not path.is_file():raise FileNotFoundError(path)
    (out/'assets-manifest.json').write_text(json.dumps([{'source':str(p),'path':n,'bytes':p.stat().st_size} for p,n in entries],indent=2))
    print('Assets ready',len(entries),sum(p.stat().st_size for p,n in entries),'bytes',flush=True)
    return entries
if __name__=='__main__':
    root=Path(__file__).resolve().parents[1];prepare_assets(root,root/'bringup/vita-game')
