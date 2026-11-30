/* Claude 309: the game's sound engine as a native Vita component.
 *
 * Silent Hill Origins makes all its sound in one guest thread (089409E8):
 * per 512-sample block it decodes the ATRAC3+ music stream into a ring,
 * mixes its effect voices into it (__sceSasCoreWithMix), updates the voice
 * engine (64 emitters at 08D4DB08, 24 voice slots at 08D4D7E0, 3D distance,
 * pan and doppler, reverb) and hands the block to sceAudioOutput2. Sharing
 * the emulated CPU with the game, that thread ran only between game frames,
 * so the output had to keep 60-80 ms queued and the sound came late.
 *
 * Here the same work runs inside the Vita audio worker (audio.c), block by
 * block as the hardware port asks for samples:
 *   - music: the track's RIFF (a disc file, or a cutscene's IStream from a
 *     ring the guest thread fills) is decoded here (vrw275: FFmpeg's ATRAC3
 *     decoder, atrac_track.c) and looped at the smpl chunk's points;
 *   - effects: a voice mixer for the game's VAG ADPCM samples with their
 *     ADSR envelopes, pitch, volumes and the reverb the game selects;
 *   - the engine's per-block logic (0893E864, 0893D804, 0893E218 and their
 *     helpers), as C on the game's own tables through direct pointers.
 * The game keeps its sound API: its "audio::voiceSemaphore" (taken through
 * 0893C164/0893C18C) becomes a Vita mutex, and the music requests, volumes
 * and status are the same game variables. The guest stream loader thread is
 * parked; the guest sound thread only feeds IStream bytes (prepare_sound309.py).
 *
 * The mixer's arithmetic (ADPCM recurrence, envelope curves, the reverb
 * presets) follows repo/src/hle/sascore.c, the measured behaviour of the
 * PSP library the game's sounds were authored for; none of the PSP library
 * interface (guest structs, error codes, register arguments) is kept. */
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int psp_io_locate(const char *guest, char *file, size_t cap, uint64_t *base, uint64_t *len);   /* io309.inc */

/* ---- the game's variables --------------------------------------------- */
#define G_MUSIC_ON      0x08D777E0u  /* u8: a track is loaded */
#define G_MUSIC_PAUSE   0x08D777E1u  /* u8: paused by the game */
#define G_MUSIC_REQ     0x08D777E2u  /* u8: a new track was requested */
#define G_MUSIC_PLAY    0x08D777E3u  /* u8: started */
#define G_MUSIC_DONE    0x08D777E4u  /* u8: reached its end */
#define G_MUSIC_LOAD    0x08D777E5u  /* u8: loading */
#define G_MUSIC_MIX     0x08D777E8u  /* float: music level under the effects */
#define G_MUSIC_OUT     0x08D777ECu  /* float: output level */
#define G_MUSIC_PATH    0x08D777F0u  /* char[]: the requested track */
#define G_MUSIC_CUR     0x08CF7E80u  /* char[]: the playing track */
#define G_MUSIC_RATE    0x08D778F0u  /* float 44100 */
#define G_MUSIC_TIME    0x08D778F4u  /* float: seconds played */
#define G_MUSIC_FADE    0x08D777D8u  /* int: fade speed (never set by the game) */
#define G_EMITTERS      0x08D4DB08u  /* 64 x 0x70 */
#define G_SLOTS         0x08D4D7E0u  /* 24 x 0x20 */
#define G_LISTENER      0x08D4D6CCu  /* pointer */
#define G_REVERB_OBJ    0x08D4D6D4u  /* pointer */
#define G_ROOT_TABLE    0x08CF7C00u  /* int16[]: the engine's square-root table */
#define G_END_ONESHOT   0x089EC2B8u  /* 16-byte VAG end block for one-shots */
#define G_END_LOOP      0x089EC2C8u  /* 16-byte VAG end block for loops */

static uint8_t *gp(uint32_t a, uint32_t n){return (uint8_t *)psp_mem_ptr(a, n);}
static uint32_t g32(uint32_t a){uint32_t v=0;const uint8_t *p=gp(a,4);if(p)memcpy(&v,p,4);return v;}
static float gf(uint32_t a){float v=0;const uint8_t *p=gp(a,4);if(p)memcpy(&v,p,4);return v;}
static uint8_t g8(uint32_t a){const uint8_t *p=gp(a,1);return p?*p:0;}
static int16_t g16(uint32_t a){int16_t v=0;const uint8_t *p=gp(a,2);if(p)memcpy(&v,p,2);return v;}
static void s32(uint32_t a,uint32_t v){uint8_t *p=gp(a,4);if(p){memcpy(p,&v,4);psp_mem_mark_write(a,4);}}
static void sf(uint32_t a,float v){uint32_t b;memcpy(&b,&v,4);s32(a,b);}
static void s8(uint32_t a,uint8_t v){uint8_t *p=gp(a,1);if(p){*p=v;psp_mem_mark_write(a,1);}}

uint64_t sho_sound309_stats[8];   /* blocks, music frames, keyons, tracks, track failures, lock waits, underruns, unknown paths */
int sho_sound309_on = 1;
static volatile int engine_live;   /* the guest started the sound thread */
static pthread_mutex_t voice_lock = PTHREAD_MUTEX_INITIALIZER;

/* ---- the voice mixer ---------------------------------------------------- */
#define VOICES 32
#define ENV_MAX 0x40000000
enum { ENV_OFF, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
enum { C_LIN_INC, C_LIN_DEC, C_BENT, C_EXP_REV, C_EXP, C_DIRECT };
static const int VAG_W[21] = { 0,60,115,98,122, 0,0,52,55,60, 0,0,0,2,125, 0,91,0,216,6,151 };

typedef struct {
    uint32_t addr, size; int loop;          /* the sample as set */
    uint32_t pos, loop_start; int end;      /* the playing stream */
    int hist1, hist2; int16_t dec[28]; int idx, have;
    int32_t cur, nxt; int cur_ok, nxt_state;
    uint32_t pitch, frac;
    int32_t vol[4];
    int env_state; int32_t env;
    int32_t ar, dr, sr, rr, sl; uint32_t ma, md, ms, mr;
    int playing, paused, on;
} voice;
static voice V[VOICES];

static int clamp16(int64_t v){return v>32767?32767:v<-32768?-32768:(int)v;}
static int64_t shr_floor(int64_t x,int n){return x>=0?(x>>n):-((-x-1)>>n)-1;}

static int decode_block(voice *v){
    if (v->end || v->pos + 16 > v->size) { v->end = 1; return 0; }
    const uint8_t *b = gp(v->addr + v->pos, 16);
    if (!b || b[1] == 7) { v->end = 1; return 0; }
    const int shift = b[0] & 15, f = (b[0] >> 4) & 15;
    for (int i = 0; i < 28; i++) {
        const int nib = (i & 1) ? (b[2 + i / 2] >> 4) : (b[2 + i / 2] & 15);
        int s = (int)((int16_t)(nib << 12)) >> shift;
        s = clamp16(s + ((VAG_W[f] * v->hist1 - VAG_W[f + 5] * v->hist2) >> 6));
        v->dec[i] = (int16_t)s; v->hist2 = v->hist1; v->hist1 = s;
    }
    if (b[1] == 6) v->loop_start = v->pos;
    v->pos += 16;
    if (b[1] == 3 && v->loop) v->pos = v->loop_start;
    v->have = 1; v->idx = 0;
    return 1;
}
static int stream_next(voice *v,int32_t *s){
    if (!v->have || v->idx >= 28) { if (!decode_block(v)) return 0; }
    *s = v->dec[v->idx++]; return 1;
}
static void read_nxt(voice *v){ if (!v->nxt_state) v->nxt_state = stream_next(v, &v->nxt) ? 1 : 2; }

static int64_t curve(uint32_t m,int64_t h,int32_t r){
    switch (m & 7u) {
    case C_LIN_INC: return h + r;
    case C_LIN_DEC: return h - r;
    case C_BENT:    return h + (h <= (ENV_MAX / 4) * 3 ? r : r >> 2);
    case C_EXP_REV: return h - ((h * (int64_t)r + 0xFFFFFFFFll) >> 32);
    case C_EXP:     return h + 0x4000 + shr_floor(((int64_t)ENV_MAX - h) * r, 32);
    case C_DIRECT:  return r;
    default:        return h;
    }
}
static void stop_voice(voice *v){ v->env_state = ENV_OFF; v->playing = 0; v->on = 0; }
static void step_env(voice *v){
    int64_t h;
    switch (v->env_state) {
    case ENV_ATTACK: h = curve(v->ma, v->env, v->ar); if (h >= ENV_MAX) { h = ENV_MAX; v->env_state = ENV_DECAY; } break;
    case ENV_DECAY:  h = curve(v->md, v->env, v->dr); if (h < 0) h = 0; if (h <= v->sl) v->env_state = ENV_SUSTAIN; break;
    case ENV_SUSTAIN: case ENV_RELEASE: {
        const int sus = v->env_state == ENV_SUSTAIN;
        h = curve(sus ? v->ms : v->mr, v->env, sus ? v->sr : v->rr);
        if (h > ENV_MAX) h = ENV_MAX;
        if (h <= 0) { v->env = 0; stop_voice(v); return; }
        break; }
    default: return;
    }
    v->env = (int32_t)h;
}

/* The game's reverb (sascore.c's measured presets and network). */
#define REV_BUF 4096u
#include "sound309_reverb.inc"
static struct { int32_t type; uint32_t delay, feedback, evol_l, evol_r; uint32_t t;
                int32_t line[2][2][REV_BUF]; int32_t apf1[2][REV_BUF], apf2[2][REV_BUF]; } R;
static void rev_clear(void){ memset(R.line,0,sizeof R.line); memset(R.apf1,0,sizeof R.apf1); memset(R.apf2,0,sizeof R.apf2); R.t=0; }
static int64_t rev_apf(int32_t *w,uint32_t t,int d,int32_t g,int64_t x){
    const int64_t r = w[(t - (uint32_t)d) & (REV_BUF - 1)], v = x - shr_floor(g * r, 15);
    w[t & (REV_BUF - 1)] = (int32_t)v; return shr_floor(g * v, 15) + r;
}
static int64_t rev_side(const rev_type *p,int s,int32_t send,uint32_t t){
    const uint32_t m = REV_BUF - 1; const int64_t in = shr_floor((int64_t)send * 7936, 15);
    for (int k = 0; k < p->nlines; k++) {
        int32_t *x = R.line[s][k];
        const int64_t acc = in + shr_floor((int64_t)x[(t - (uint32_t)p->line[s][k].wall) & m] * p->wall_gain, 15);
        const int64_t prev = x[(t - (uint32_t)p->line[s][k].prev) & m];
        x[t & m] = (int32_t)(shr_floor((acc - prev) * p->iir, 15) + prev);
    }
    int64_t sum = 0;
    for (int k = 0; k < p->ntaps; k++) { const rev_tap *tp = &p->tap[s][k]; sum += (int64_t)R.line[s][tp->line][(t - (uint32_t)tp->delay) & m] * p->tap_gain[tp->gain]; }
    int64_t y = rev_apf(R.apf1[s], t, p->d1[s], p->g1, shr_floor(sum, 15));
    if (p->d2) y = rev_apf(R.apf2[s], t, p->d2, p->g2, y);
    return y;
}
static rev_type rev_params(void){ return rev_preset(R.type, R.delay, R.feedback); }

/* The calls the engine makes (the game's SAS usage, nothing else). */
static void syn_init(void){
    memset(V, 0, sizeof V);
    for (int i = 0; i < VOICES; i++) {           /* 08942E38: pitch 0x1000, SetSimpleADSR(0xF, 0x5FC0), volume 0 */
        voice *v = &V[i]; v->pitch = 0x1000;
        v->ma = C_LIN_INC; v->md = C_EXP_REV; v->ms = C_LIN_DEC; v->mr = C_LIN_DEC;
        v->ar = 0; v->dr = 0x7FFFFFFF; v->sr = 0; v->rr = 0; v->sl = ENV_MAX;
    }
    R.type = 4; R.delay = R.feedback = 0; R.evol_l = R.evol_r = 0xC00; rev_clear();   /* 0893D850 */
}
static void syn_set_voice(int i,uint32_t addr,uint32_t size,int loop){ V[i].addr=addr; V[i].size=size; V[i].loop=loop?1:0; }
static void syn_set_adsr(int i,int32_t a,int32_t d,int32_t s,int32_t r){ V[i].ar=a; V[i].dr=d; V[i].sr=s; V[i].rr=r; }
static void syn_key_on(int i){
    voice *v = &V[i]; if (v->on || v->paused) return;
    v->on = 1; v->playing = 1; v->pos = 0; v->loop_start = 0; v->end = 0; v->hist1 = v->hist2 = 0; v->have = 0;
    v->cur = 0; v->cur_ok = 1; v->nxt_state = 0; v->frac = 0; v->env = 0; v->env_state = ENV_ATTACK;
    sho_sound309_stats[2]++;
}
static void syn_key_off(int i){ voice *v = &V[i]; if (!v->on || v->paused) return; v->on = 0; if (v->playing) v->env_state = ENV_RELEASE; }
static void syn_pause(uint32_t mask,int on){ for (int i = 0; i < VOICES; i++) if (mask & (1u << i)) V[i].paused = on; }
static uint32_t syn_pause_flags(void){ uint32_t f=0; for (int i=0;i<VOICES;i++) if (V[i].paused) f|=1u<<i; return f; }
static uint32_t syn_end_flags(void){ uint32_t f=0; for (int i=0;i<VOICES;i++) if (!V[i].playing) f|=1u<<i; return f; }
static void syn_pitch(int i,int32_t p){ if (p && (uint32_t)p <= 0x4000u) V[i].pitch = (uint32_t)p; }   /* above 0x4000 the library refuses it */
static void syn_volume(int i,int32_t l,int32_t r,int32_t el,int32_t er){ V[i].vol[0]=l; V[i].vol[1]=r; V[i].vol[2]=el; V[i].vol[3]=er; }

/* Effects mixed onto `buf` (512 stereo samples of music) whose level is mix/4096. */
static void syn_mix(int16_t *buf,unsigned n,int32_t mix){
    static int32_t L[512], Rr[512], EL[512], ER[512];
    memset(L,0,n*4); memset(Rr,0,n*4); memset(EL,0,n*4); memset(ER,0,n*4);
    for (int i = 0; i < VOICES; i++) {
        voice *v = &V[i];
        if (!v->playing || v->paused || !v->addr) continue;
        if ((v->env_state == ENV_SUSTAIN || v->env_state == ENV_RELEASE) && v->env < 0x8000) { v->env = 0; stop_voice(v); continue; }
        for (unsigned k = 0; k < n; k++) {
            if (!v->cur_ok) { stop_voice(v); break; }
            read_nxt(v);
            if (v->nxt_state != 1) { stop_voice(v); break; }
            const int32_t d = v->nxt - v->cur;
            int32_t s = v->cur + (int32_t)-shr_floor(-(int64_t)d * v->frac, 12);
            s = (s * (v->env >> 18)) >> 12;
            L[k]  += (int32_t)shr_floor((int64_t)s * v->vol[0], 12);
            Rr[k] += (int32_t)shr_floor((int64_t)s * v->vol[1], 12);
            EL[k] += (int32_t)shr_floor((int64_t)s * v->vol[2], 12);
            ER[k] += (int32_t)shr_floor((int64_t)s * v->vol[3], 12);
            step_env(v);
            if (!v->playing) break;
            v->frac += v->pitch;
            for (uint32_t m = v->frac >> 12; m && v->cur_ok; m--) {
                read_nxt(v); v->cur_ok = v->nxt_state == 1; v->cur = v->nxt; v->nxt_state = 0;
            }
            v->frac &= 0xFFFu;
        }
    }
    if (R.type >= 0) {
        const rev_type p = rev_params();
        for (unsigned k = 0; k + 1 < n; k += 2) {
            const uint32_t t = R.t++;
            const int64_t yl = rev_side(&p, 0, clamp16(EL[k + 1]), t), yr = rev_side(&p, 1, clamp16(ER[k + 1]), t);
            L[k]  += (int32_t)shr_floor(yl * 31 * (int64_t)R.evol_l, 16);
            Rr[k] += (int32_t)shr_floor(yr * 31 * (int64_t)R.evol_r, 16);
        }
    }
    for (unsigned k = 0; k < n; k++) {
        buf[k*2]   = (int16_t)clamp16(clamp16(L[k])  + ((buf[k*2]   * mix) >> 12));
        buf[k*2+1] = (int16_t)clamp16(clamp16(Rr[k]) + ((buf[k*2+1] * mix) >> 12));
    }
}

/* ---- the music stream ------------------------------------------------------ */
/* A track is one of the game's RIFF ATRAC3 files: a disc file, or for a
 * cutscene an "IStream:" name served by the game's IGC streamer.
 * vrw275: it is decoded here (atrac_track.c: FFmpeg's ATRAC3 decoder) from its
 * own bytes -- a disc file's from the player's image, read ahead by a loader
 * thread; an IStream's as the guest sound thread copies them into `ring`
 * (sho_sound309_pump). The header, length and loop points come from the RIFF.
 * The engine plays no further than the blocks that have arrived, and frees
 * IStream frames as it plays them, which keeps the IGC streamer moving as
 * before. (Until vrw274 every track was shipped decoded as app0:/audio/NNNN.pcm.) */
#include "atrac_track.h"
#define RING (1u << 18)
#define PUMP_CHUNK 0x4000u
#define G_ISTREAM_TABLE 0x08CF7FA4u  /* pointer to the game's IStream calls: open, close, read */
#define G_SCRATCH       0x08D4F780u  /* 0x20000: the parked loader's header buffer */
#define ATRAC_FRAME 1024u            /* samples per ATRAC3 frame */
#define HEAD_BYTES 4096u             /* read at a disc track's open: the RIFF header and the first frames */
static uint8_t ring[RING];
static volatile uint32_t ring_w, ring_r;          /* stream bytes written (guest) and freed (engine) */
static volatile uint32_t ring_gen, ring_base;     /* the guest serves request ring_gen from byte ring_base */
static volatile int ring_fail;                    /* ... or could not open it */
static volatile uint32_t req_gen; static volatile int req_open;   /* the engine's request */
static void stream_want(int open){ req_open = open; __sync_synchronize(); req_gen++; }

/* The disc loader: a disc track's compressed bytes from the player's image into the track, a chunk at a time. */
#define LOAD_CHUNK 65536u
static struct {
    SceUID fd;                                     /* the image, positioned by base */
    SceUID dead[4]; int ndead;                     /* closed by the thread, never mid-read */
    uint64_t base; uint32_t at, end, gen;          /* track bytes [at, end) are still to load */
    atrac_track *t;
} L = { .fd = -1 };
static pthread_mutex_t load_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t load_wake = PTHREAD_COND_INITIALIZER;
static int load_thread;
static uint8_t load_chunk[LOAD_CHUNK];
static void *load_main(void *arg){
    (void)arg;
    pthread_mutex_lock(&load_lock);
    for (;;) {
        while (L.ndead) sceIoClose(L.dead[--L.ndead]);
        if (L.fd < 0 || !L.t || L.at >= L.end) { pthread_cond_wait(&load_wake, &load_lock); continue; }
        const uint32_t at = L.at, gen = L.gen; const SceUID fd = L.fd; const uint64_t base = L.base;
        uint32_t len = LOAD_CHUNK; if (len > L.end - at) len = L.end - at;
        pthread_mutex_unlock(&load_lock);
        const int got = sceIoPread(fd, load_chunk, len, (SceOff)(base + at));
        pthread_mutex_lock(&load_lock);
        if (gen != L.gen || !L.t) continue;
        if (got <= 0) { L.end = at; fprintf(stderr, "SOUND309 load stopped at %u rc=%d\n", (unsigned)at, got); continue; }
        L.at += atrac_track_append(L.t, load_chunk, (uint32_t)got);
    }
    return NULL;
}
static void load_stop(void){   /* before the track's memory goes: the thread no longer writes into it */
    pthread_mutex_lock(&load_lock);
    if (L.fd >= 0) { if (L.ndead < 4) L.dead[L.ndead++] = L.fd; else sceIoClose(L.fd); }
    L.fd = -1; L.t = NULL; L.at = L.end = 0; L.gen++;
    pthread_cond_signal(&load_wake);
    pthread_mutex_unlock(&load_lock);
}
static void load_start(atrac_track *t, SceUID fd, uint64_t base){
    if (!load_thread) { pthread_t th; load_thread = pthread_create(&th, NULL, load_main, NULL) == 0; }
    pthread_mutex_lock(&load_lock);
    L.fd = fd; L.base = base; L.at = t->loaded; L.end = t->file_size; L.t = t; L.gen++;
    pthread_cond_signal(&load_wake);
    pthread_mutex_unlock(&load_lock);
}

typedef struct {
    int stream, synced, pending, fresh; uint32_t gen, waited;
    atrac_track a;                           /* the track's bytes, header and decoder */
    int open, ended;
} track;
static track T;

/* IStream bytes [off, off+n): 0 read, -1 the stream failed, 1 not arrived yet. */
static int ring_read(track *t,uint32_t off,void *dst,uint32_t n){
    if (ring_gen != t->gen) return 1;
    __sync_synchronize();
    if (ring_fail) return -1;
    const uint32_t b = ring_base;
    if (!t->synced) { ring_r = b; t->synced = 1; }   /* drop what an earlier track left */
    const uint32_t w = ring_w; __sync_synchronize();
    if (w - b < off + n) return 1;
    const uint32_t s = (b + off) & (RING - 1), first = RING - s < n ? RING - s : n;
    memcpy(dst, ring + s, first); memcpy((uint8_t *)dst + first, ring, n - first);
    return 0;
}
static uint32_t ring_arrived(const track *t){ return ring_gen == t->gen && t->synced ? ring_w - ring_base : 0; }
static void track_close(track *t){
    if (t->open) { load_stop(); atrac_track_close(&t->a); }
    if (t->stream) stream_want(0);
    memset(t, 0, sizeof *t);
}
/* The RIFF's header (the first n bytes of the file): the track's format, length and loop points. */
static int track_start(track *t,const uint8_t *h,uint32_t n){
    const int rc = atrac_track_open(&t->a, h, n);
    if (rc) {
        fprintf(stderr, "SOUND309 not an ATRAC3 track rc=%d prefix=", rc);
        for (unsigned j = 0; j < 32 && j < n; j++) fprintf(stderr, "%02X", h[j]);
        fprintf(stderr, "\n");
        return -1;
    }
    t->open = 1;
    return 0;
}
static uint8_t head[HEAD_BYTES];
static int track_open_file(track *t,const char *guest){
    track_close(t);
    char file[600]; uint64_t base, len;
    if (psp_io_locate(guest, file, sizeof file, &base, &len) != 0) return -1;
    const SceUID fd = sceIoOpen(file, SCE_O_RDONLY, 0);
    if (fd < 0) return -1;
    uint32_t want = HEAD_BYTES; if (len && len < want) want = (uint32_t)len;
    if (want < 256 || sceIoPread(fd, head, want, (SceOff)base) != (int)want || track_start(t, head, want)) { sceIoClose(fd); return -1; }
    if (t->a.loaded < t->a.file_size) load_start(&t->a, fd, base);   /* the loader owns fd now */
    else sceIoClose(fd);
    return 0;
}
static void track_open_stream(track *t,int fresh){
    track_close(t);
    t->stream = 1; t->pending = 1; t->fresh = fresh;
    stream_want(1); t->gen = req_gen;
}
/* A pending stream: 0 open, 1 still waiting for its header, -1 failed. */
static int track_poll(track *t){
    uint8_t h[256];
    if (++t->waited > 400) return -1;            /* ~4.6 s without a header */
    const int r = ring_read(t, 0, h, sizeof h);
    if (r) return r;
    if (track_start(t, h, sizeof h)) return -1;
    t->pending = 0;
    return 0;
}
/* n stereo samples of the track; fewer at its end, or while its next frames have not arrived. */
static uint8_t arrived_chunk[PUMP_CHUNK];
static unsigned track_pull(track *t,int16_t *out,unsigned n){
    if (!t->open || t->ended) return 0;
    if (t->stream) {   /* the IStream frames that arrived, into the track */
        const uint32_t a = ring_arrived(t);
        for (uint32_t have = t->a.loaded; have < a && have < t->a.file_size;) {
            uint32_t k = a - have; if (k > PUMP_CHUNK) k = PUMP_CHUNK; if (k > t->a.file_size - have) k = t->a.file_size - have;
            if (ring_read(t, have, arrived_chunk, k)) break;
            have += atrac_track_append(&t->a, arrived_chunk, k);
        }
    }
    const unsigned got = atrac_track_pull(&t->a, out, n, &t->ended);
    if (got) sho_sound309_stats[1]++;
    if (got < n && !t->ended) sho_sound309_stats[6]++;   /* frames late: the rest of the block is silence */
    if (t->stream) {   /* free the frames played */
        uint32_t done = t->a.data_offset + t->a.position / ATRAC_FRAME * t->a.block;
        const uint32_t a = ring_arrived(t); if (done > a) done = a;
        __sync_synchronize(); ring_r = ring_base + done;
    }
    return got;
}

/* The guest side of an IStream track, run by the parked guest sound thread
 * every few ms: open/close what the engine asks for through the game's own
 * IStream calls, and copy what has arrived into the ring. */
void sho_sound309_pump(uint32_t (*call)(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2)){
    static uint32_t gen; static int32_t h;
    const uint32_t want = req_gen; __sync_synchronize(); const int open = req_open;
    const uint32_t tbl = g32(G_ISTREAM_TABLE);
    if (want != gen) {
        if (h > 0 && tbl) call(g32(tbl + 4), (uint32_t)h, 0, 0);
        h = 0; gen = want;
        int32_t r = 0;
        if (open && tbl) { r = (int32_t)call(g32(tbl), G_MUSIC_CUR, 0, 0); if (r >= 1) h = r; }
        if (open) fprintf(stderr, "SOUND309 istream open %s -> %d (table %08X)\n", (const char *)gp(G_MUSIC_CUR, 1), (int)r, (unsigned)tbl);
        ring_base = ring_w; ring_fail = open && h <= 0; __sync_synchronize(); ring_gen = want;
    }
    while (h > 0 && tbl && req_gen == gen) {
        const uint32_t w = ring_w;
        if (RING - (w - ring_r) < PUMP_CHUNK) break;
        const int32_t n = (int32_t)call(g32(tbl + 8), (uint32_t)h, G_SCRATCH, PUMP_CHUNK);
        if (n <= 0 || n > (int32_t)PUMP_CHUNK) break;
        const uint8_t *src = gp(G_SCRATCH, (uint32_t)n);
        if (!src) break;
        const uint32_t s = w & (RING - 1), first = RING - s < (uint32_t)n ? RING - s : (uint32_t)n;
        memcpy(ring + s, src, first); memcpy(ring, src + first, (uint32_t)n - first);
        __sync_synchronize(); ring_w = w + (uint32_t)n;
        if ((uint32_t)n < PUMP_CHUNK) break;
    }
}

/* The loader thread's work (08940634), done here when the game asks. */
static void music_stop(void){ s8(G_MUSIC_ON, 0); track_close(&T); }   /* 08940460 */
static void music_started(int fresh){
    s32(G_MUSIC_FADE, 0);
    s8(G_MUSIC_ON, 1); if (fresh) { s8(G_MUSIC_PAUSE, 0); s8(G_MUSIC_PLAY, 1); s8(G_MUSIC_DONE, 0); }
    sho_sound309_stats[3]++;
    fprintf(stderr, "SOUND309 track %s%s decoder=ffmpeg_atrac3 bytes=%u samples=%u loop=%d %u..%u\n", T.stream ? "stream " : "",
            (const char *)gp(G_MUSIC_CUR, 1), (unsigned)T.a.file_size, (unsigned)T.a.samples, atrac_track_has_loop(&T.a),
            (unsigned)T.a.loop_start, (unsigned)T.a.loop_end);
}
static void music_failed(const char *why){
    sho_sound309_stats[4]++; fprintf(stderr, "SOUND309 track %s %s\n", why, (const char *)gp(G_MUSIC_CUR, 1));
}
static void music_load(int fresh){
    char path[256]; unsigned i = 0;
    for (; i + 1 < sizeof path; i++) { const char c = (char)g8(G_MUSIC_CUR + i); path[i] = c; if (!c) break; }
    path[i] = 0;
    if (fresh) {   /* what the loader thread resets for a new track */
        s8(G_MUSIC_ON, 0); s8(G_MUSIC_PAUSE, 0); s8(G_MUSIC_REQ, 0);
        sf(G_MUSIC_MIX, 1.0f); sf(G_MUSIC_OUT, 1.0f); sf(G_MUSIC_RATE, 44100.0f); sf(G_MUSIC_TIME, 0.0f);
    }
    if (!path[0]) { s8(G_MUSIC_LOAD, 0); return; }
    if (!strncmp(path, "IStream:", 8)) { track_open_stream(&T, fresh); return; }   /* loading until its header arrives */
    if (strncmp(path, "disc0:", 6) && strncmp(path, "host0:", 6) && strncmp(path, "ms0:", 4)) {
        sho_sound309_stats[7]++; music_failed("unsupported path");
    } else if (track_open_file(&T, path) == 0) music_started(fresh);
    else music_failed("open failed");
    s8(G_MUSIC_LOAD, 0);
}
static void music_poll(void){
    const int r = track_poll(&T);
    if (r > 0) return;
    if (r == 0) music_started(T.fresh);
    else { music_failed("stream failed"); track_close(&T); s8(G_MUSIC_ON, 0); }
    s8(G_MUSIC_LOAD, 0);
}

/* ---- the engine's per-block logic (0893E864, 0893D804, 0893E218) ------------ */
/* 0893D3EC: the engine's table square root of |v|^2. */
static float eng_len(uint32_t vec){
    const float x = gf(vec), y = gf(vec + 4), z = gf(vec + 8);
    float f = x * x + y * y + z * z;
    if (f == 0.0f) return f;
    uint32_t b; memcpy(&b, &f, 4);
    const int32_t e = (int32_t)(((b >> 23) - 0x7Fu) * 0x10000u);
    uint32_t m = b & 0x7FFFFFu;
    if ((e >> 16) & 1) m |= 0x800000u;
    const uint32_t r = ((uint32_t)(int32_t)g16(G_ROOT_TABLE + (m >> 16) * 2u) << 16) | (uint32_t)(((e >> 17) + 0x7F) * 0x800000);
    memcpy(&f, &r, 4); return f;
}
static float len_of(const float v[3]){   /* the same, for a vector in hand */
    float f = v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
    if (f == 0.0f) return f;
    uint32_t b; memcpy(&b, &f, 4);
    const int32_t e = (int32_t)(((b >> 23) - 0x7Fu) * 0x10000u);
    uint32_t m = b & 0x7FFFFFu;
    if ((e >> 16) & 1) m |= 0x800000u;
    const uint32_t r = ((uint32_t)(int32_t)g16(G_ROOT_TABLE + (m >> 16) * 2u) << 16) | (uint32_t)(((e >> 17) + 0x7F) * 0x800000);
    memcpy(&f, &r, 4); return f;
}
static int is_3d(uint32_t sound){ return (g32(sound + 0x54) & 2u) != 0; }   /* 0893F0FC */
static uint32_t free_slot(void){                                               /* 0893DD5C */
    for (uint32_t i = 0, s = G_SLOTS; i < 24; i++, s += 0x20)
        if (!g32(s + 8) && !g32(s + 0xC) && !g32(s + 0x14)) return s;
    return 0;
}
static void emitters(void){                                                    /* 0893E864 */
    for (uint32_t i = 0, e = G_EMITTERS; i < 64; i++, e += 0x70) {
        if (!g32(e)) continue;
        uint32_t x;
        if (!g32(e + 4)) x = g32(e + 8);
        else if (!g32(e + 8)) {
            /* 0893E7CC: the distance word, |listener| - |position| truncated */
            const float d = eng_len(g32(G_LISTENER)) - eng_len(e + 0x38);
            int32_t di = (int32_t)d; if (di < 0) di = -di;
            s32(e + 0x10, (uint32_t)di);
            int want = 1;
            if (is_3d(g32(e + 0x54)) && !((float)g32(e + 0x10) < gf(e + 0x2C))) want = 0;
            if (want) {
                if (!g32(e + 0x58)) {
                    const uint32_t s = free_slot();
                    if (s) {   /* 0893E7AC */
                        s32(s + 8, 0); s32(s + 0xC, 0); s32(s + 0x10, 0);
                        s32(s + 0x1C, e); s32(s + 0x18, g32(e + 0x54)); s32(e + 0x58, s);
                    } else if (!g8(e + 0x20)) s32(e + 4, 0);
                }
            } else if (!g8(e + 0x20)) s32(e + 4, 0);
            x = g32(e + 0x58);
            if (x) s32(x + 0xC, 1);
            x = g32(e + 8);
        } else x = g32(e + 8);
        if (x) {
            s32(e + 8, 0);
            const uint32_t s = g32(e + 0x58);
            if (s) { s32(s + 0x10, 1); s32(s + 0xC, 0); }
        }
    }
}
static void reverb(void){                                                      /* 0893D804 */
    const uint32_t o = g32(G_REVERB_OBJ);
    if (!o) return;
    const int32_t type = (int32_t)g32(o + 0x60);
    if (type >= -1 && type <= 8 && type != R.type) { R.type = type; rev_clear(); }
    const uint32_t d = g32(o + 0x70), f = g32(o + 0x74);
    if (d <= 127u && f <= 127u) { R.delay = d; R.feedback = f; }
    const int32_t l = g16(o + 0x64), r = g16(o + 0x66);
    if ((uint32_t)l <= 0x1000u && (uint32_t)r <= 0x1000u) { R.evol_l = (uint32_t)l; R.evol_r = (uint32_t)r; }
}
static void normalize(float v[3]){
    const float l = __builtin_sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    const float k = l > 0.0f ? 1.0f / l : l;
    v[0] *= k; v[1] *= k; v[2] *= k;
}
static float clamp01(float x){ return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
/* 0893E150 + 0893CBB4: distance gain, doppler and pan of a 3D emitter. */
static void spatial(uint32_t em){
    const uint32_t L = g32(G_LISTENER);
    float lp[18]; for (int k = 0; k < 18; k++) lp[k] = gf(L + 4u * k);
    float p[8]; for (int k = 0; k < 6; k++) p[k] = gf(em + 0x38 + 4u * k); p[6] = gf(em + 0x28); p[7] = gf(em + 0x2C);
    const float lv[3] = { lp[0] - lp[3], lp[1] - lp[4], lp[2] - lp[5] };
    const float ev[3] = { p[0] - p[3], p[1] - p[4], p[2] - p[5] };
    float rel_v[3] = { ev[0] - lv[0], ev[1] - lv[1], ev[2] - lv[2] };
    const float lrel = len_of(rel_v);
    float dir[3] = { p[0] - lp[0], p[1] - lp[1], p[2] - lp[2] };
    const float dist = len_of(dir);
    float closing = dist - lrel;
    if (closing > 150.0f) closing = 150.0f; else if (closing < -150.0f) closing = -150.0f;
    const float doppler = (lp[0x11] * 340.0f - lp[0x10] * closing) / (lp[0x11] * 340.0f);
    float gain;
    if (p[7] < dist) gain = 0.0f;
    else if (dist < p[6]) gain = 1.0f;
    else { const float a = dist - p[6], span = p[7] - p[6]; gain = (span - a) / (a * lp[0xF] + span); }
    if (dir[0] == 0.0f && dir[1] == 0.0f && dir[2] == 0.0f) { dir[0] = lp[9]; dir[1] = lp[10]; dir[2] = lp[11]; } else normalize(dir);
    const float pan = clamp01(0.5f - (dir[0] * lp[0xC] + dir[1] * lp[0xD] + dir[2] * lp[0xE]) * 0.5f);
    sf(em + 0x34, doppler); sf(em + 0x50, gain); sf(em + 0x68, pan);
}
static void slots(void){                                                       /* 0893E218 */
    const uint32_t ended = syn_end_flags();
    for (uint32_t i = 0, s = G_SLOTS; i < 24; i++, s += 0x20) {
        s32(s + 8, (ended & (1u << i)) == 0);
        const uint32_t em = g32(s + 0x1C);
        if (em) {
            const int idx = (int)(uint16_t)g16(s);
            if (!(g32(s + 0xC) == 0 && g32(s + 8) == 0 && g32(s + 0x14) == 0) && idx < VOICES) {
                const uint32_t snd = g32(s + 0x18);
                if (g32(s + 0xC)) {                                                /* 0893DEB4: start */
                    const uint32_t addr = g32(snd + 0x4C), size = g32(snd + 0x18);
                    const int loop = (int8_t)g8(em + 0x20) != 0;
                    syn_set_voice(idx, addr, size, loop);
                    if (!loop) syn_set_adsr(idx, 0x40000000, 100, 100, 0x10000000);
                    else syn_set_adsr(idx, 0x40000000, 0, 0, 0x20000000);
                    uint8_t *dst = gp(addr + size - 16u, 16); const uint8_t *tpl = gp(loop ? G_END_LOOP : G_END_ONESHOT, 16);
                    if (dst && tpl) { memcpy(dst, tpl, 16); psp_mem_mark_write(addr + size - 16u, 16); }
                    syn_key_on(idx);
                    s32(s + 0xC, 0); s32(s + 8, 1); s32(em + 4, 0);
                }
                if (g32(s + 8)) {                                                  /* 0893DFA4: pause */
                    if (!g32(em + 0xC)) { if (g32(s + 0x14)) { s32(s + 0x14, 0); syn_pause(1u << idx, 0); } }
                    else if (!g32(s + 0x14)) { s32(s + 0x14, 1); syn_pause(1u << idx, 1); }
                }
                const float rate_pitch = gf(em + 0x30) * 4096.0f;
                if (!is_3d(snd)) {
                    syn_pitch(idx, (int32_t)((rate_pitch * gf(em + 0x34)) / 44100.0f));   /* 0893DE14 */
                    const int32_t v = (int32_t)(gf(em + 0x5C) * 4096.0f), r = (int32_t)(gf(em + 0x6C) * 4096.0f);
                    syn_volume(idx, v, v, r, r);                                    /* 0893DE64 */
                } else {
                    spatial(em);
                    syn_pitch(idx, (int32_t)((rate_pitch * gf(em + 0x34)) / 44100.0f));
                    const float pan = gf(em + 0x68), l = (1.0f - pan) * 0.5f, r = (pan + 1.0f) * 0.5f;   /* 0893E098 */
                    const float v = (float)(int32_t)(gf(em + 0x5C) * 4096.0f * gf(em + 0x50));
                    const float w = (float)(int32_t)(gf(em + 0x6C) * 4096.0f * gf(em + 0x50));
                    syn_volume(idx, (int32_t)(v * l), (int32_t)(v * r), (int32_t)(w * l), (int32_t)(w * r));
                }
            }
            if (g32(s + 0x10) && idx < VOICES) {                                  /* 0893E01C: stop */
                const uint32_t e2 = g32(s + 0x1C);
                s32(s + 0x1C, 0);
                if (e2) s32(e2 + 0x58, 0);
                if (syn_pause_flags() & (1u << idx)) syn_pause(1u << idx, 0);
                syn_key_off(idx);
                s32(s + 0xC, 0); s32(s + 8, 0); s32(s + 0x10, 0); s32(s + 0x14, 0);
            }
            if (!g32(s + 8)) {
                const uint32_t e3 = g32(s + 0x1C);
                if (e3) s32(e3 + 0x58, 0);
                s32(s + 0x1C, 0); s32(s + 0x10, 0);
            }
        }
    }
}

/* ---- the block ----------------------------------------------------------- */
static int started;
static void block(int16_t *pcm){                     /* 089409E8, one 512-sample pass */
    sho_sound309_stats[0]++;
    unsigned got = 0;
    if (T.pending) music_poll();
    if (g8(G_MUSIC_ON) && !g8(G_MUSIC_LOAD) && !g8(G_MUSIC_PAUSE) && T.open && !T.ended) {
        got = track_pull(&T, pcm, 512);
        sf(G_MUSIC_TIME, gf(G_MUSIC_TIME) + (float)got / gf(G_MUSIC_RATE));
        if (T.ended) s8(G_MUSIC_DONE, 1);
    } else if (g8(G_MUSIC_ON) && T.ended) s8(G_MUSIC_DONE, 1);
    if (got < 512) memset(pcm + got * 2, 0, (512 - got) * 4);
    syn_mix(pcm, 512, (int32_t)(gf(G_MUSIC_MIX) * 4096.0f));
    if (pthread_mutex_trylock(&voice_lock)) { sho_sound309_stats[5]++; pthread_mutex_lock(&voice_lock); }
    emitters(); reverb(); slots();
    pthread_mutex_unlock(&voice_lock);
    if ((int32_t)g32(G_MUSIC_FADE) < 0) music_stop();
    if (g8(G_MUSIC_REQ)) {                                  /* 0894087C's request */
        s8(G_MUSIC_REQ, 0); s8(G_MUSIC_LOAD, 1); music_stop();
        char c; uint32_t i = 0;
        do { c = (char)g8(G_MUSIC_PATH + i); s8(G_MUSIC_CUR + i, (uint8_t)c); i++; } while (c && i < 255);
        music_load(1);
    }
}

/* Called by the audio worker: n stereo samples at 44100 Hz for the game's
 * sound, already at the output level. Returns 0 while the game's sound
 * thread has not started (the worker then plays nothing for it). */
static int16_t fifo[1024 * 2]; static unsigned fifo_n;
int sho_sound309_pull(int16_t *out, unsigned n){
    if (!engine_live) return 0;
    if (!started) { syn_init(); memset(&T, 0, sizeof T); if (g8(G_MUSIC_ON)) music_load(0); started = 1; }
    unsigned done = 0;
    while (done < n) {
        if (!fifo_n) { block(fifo); fifo_n = 512; }
        unsigned k = fifo_n < n - done ? fifo_n : n - done;
        memcpy(out + done * 2, fifo + (512 - fifo_n) * 2, k * 4);
        fifo_n -= k; done += k;
    }
    const int32_t vol = (int32_t)(gf(G_MUSIC_OUT) * 4111.0f * 14.0f);   /* sceAudioOutput2 level, 0x8000 = 1 */
    for (unsigned i = 0; i < n * 2; i++) out[i] = (int16_t)clamp16(((int64_t)out[i] * vol) >> 15);
    return 1;
}

/* The game side. */
void sho_sound309_voice_lock(void){ pthread_mutex_lock(&voice_lock); }      /* 0893C164 */
void sho_sound309_voice_unlock(void){ pthread_mutex_unlock(&voice_lock); }  /* 0893C18C */
void sho_sound309_start(void){ engine_live = 1; }                           /* the guest sound thread began */
int sho_sound309_live(void){ return engine_live; }
void sho_sound309_report(unsigned long long frame){
    fprintf(stderr, "PERF SOUND309 frame=%llu live=%d blocks=%llu music_pulls=%llu keyons=%llu tracks=%llu track_fail=%llu lock_waits=%llu waits=%llu unknown_paths=%llu\n",
        frame, engine_live, (unsigned long long)sho_sound309_stats[0], (unsigned long long)sho_sound309_stats[1], (unsigned long long)sho_sound309_stats[2],
        (unsigned long long)sho_sound309_stats[3], (unsigned long long)sho_sound309_stats[4], (unsigned long long)sho_sound309_stats[5], (unsigned long long)sho_sound309_stats[6], (unsigned long long)sho_sound309_stats[7]);
}
