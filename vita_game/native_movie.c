/* 00.79/00.82: native movie playback with the Vita's hardware H.264 decoder.
 *
 * fmv1 (2026-11-03): the movie is no longer shown on display buffers of our
 * own. 00.82 took the display while a story movie played, so the game's own
 * drawing over the movie -- subtitles, the Start pause/skip menu -- never
 * reached the screen, and Start was taken by the video thread as "skip":
 * the player stopped presenting (black) while its audio thread kept the
 * soundtrack going, the game meanwhile paused its movie and opened a menu
 * nobody could see, and the forced end on the next frame request raced the
 * game's own pause/resume.
 *
 * Now AvPlayer decodes on its threads, the video thread converts each frame
 * (NEON, full-range BT.601, 480x272 RGBA) into a triple buffer, and the game
 * takes the newest frame as its sceMpegAvcDecode output (movie-port.c). The
 * game then draws its frame exactly as on the PSP: the movie picture (its
 * 0898B2BC image transfer, recorded by ngu and drawn by ngx on GXM), its
 * subtitles and its menus on top. The renderer keeps the display.
 *
 * Pause: the game's own movie pause/resume (08887778 / 08887408, REA: they
 * set the player's +0x19 flag and suspend/resume its movie threads) call
 * sho_native_movie_game_pause(); the video thread pauses/resumes AvPlayer,
 * so picture and soundtrack stop and continue together. As a safety net the
 * player also pauses when it runs more than 45 frames ahead of the frames the
 * game asks for, and declares a stall after 3 s without a new frame while
 * playing. Only the logo movies keep a port-side skip (Cross/Start); story
 * movies are skipped through the game's own menu (sceMpegDelete ends them).
 *
 * Soundtrack: AvPlayer audio is pulled (00.83) into the game's mixer, which
 * paces playback in real time; the game's ATRAC path decodes silence. */
#include <psp2/avplayer.h>
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <arm_neon.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "thread183.h"

enum { MAX_FRAMES = 16, MAX_SOURCE = 960 * 544 * 3 / 2, MW = 480, MH = 272 };

volatile int sho_native_display;          /* fmv1: always 0; the renderer keeps the display */
static volatile unsigned shown;           /* frames converted and published */
static volatile int state;                /* 0 playing, 1 ended, 2 skipped (logos), 3 stalled */
static volatile int run;
static struct { SceUID uid; void *base; } frames[MAX_FRAMES];
static SceAvPlayerHandle player;
static SceUID video_tid = -1, audio_tid = -1;
static unsigned skip_mask;
static char current[96];
static uint64_t started, copy_us, convert_us, audio_blocks;
static uint8_t source[MAX_SOURCE];
/* Triple buffer: the video thread owns `back`, the game thread `front`;
 * `middle` holds the newest finished frame, bit 4 set while not yet taken. */
static uint32_t composite[3][MW * MH] __attribute__((aligned(16)));
static int back = 0, front = 1, middle = 2;
static unsigned front_frame;              /* native index of the frame in front */
static volatile unsigned middle_frame;
/* Game side (written by the guest thread, read by the video thread). */
static volatile int game_paused;          /* the game paused its movie (08887778) */
static volatile unsigned game_frame;      /* the frame the game asked for last */
static volatile uint64_t game_asked_at;
static int paused, pause_lag;             /* video thread only */
static unsigned pauses, game_takes;
static unsigned story_starts;              /* fmv2: sho_native_movie_start calls that played */
static uint64_t paused_us, paused_at;
static int pace_have;                       /* bug7c: video-only movies on their timestamps */
static uint64_t pace_ts0, pace_wall0, pace_paused0, pace_last_ts;
/* bug7g: hand-over without a stall. bug7f's game thread waited at frame 3 for
 * native frame 4: AvPlayer's first frame comes 146-195 ms after the start
 * (PLAYER_INACTIVE since_start_ms minus the last frame's timestamp) and frames
 * 0-3 then ran at 30/s, so every movie start held the game 240-322 ms (GUEST_FRAME
 * seq 10/181/336/526 of run 1, 10/52/61 of run 2). Now the game keeps its own JPEG
 * frames while the player is behind (live = 0); the player runs through the
 * frames the game has shown (no-audio movies unpaced, audio movies by
 * discarding that stretch of their soundtrack, which the game's ATRAC path
 * plays), and the game takes the native frames once the player has the frame
 * it asks for (live = 1). */
static volatile int live;
static uint64_t first_frame_us;
static void *mem_alloc(void *arg, uint32_t align, uint32_t size) { (void)arg; void *r = memalign(align < 16 ? 16 : align, size); if (!r) fprintf(stderr, "NATIVE MOVIE mem_alloc refused size=%u align=%u\n", (unsigned)size, (unsigned)align); return r; }   /* vrw239: refusals logged */
static void mem_free(void *arg, void *p) { (void)arg; free(p); }
/* Decoder output must be physically contiguous: CDRAM blocks, 256 KiB units. */
static SceUID alloc_mutex = -1;   /* bug7d: a closing player (worker) and a new one share frames[] */
static void frames_lock(void) { if (alloc_mutex >= 0) sceKernelLockMutex(alloc_mutex, 1, NULL); }
static void frames_unlock(void) { if (alloc_mutex >= 0) sceKernelUnlockMutex(alloc_mutex, 1); }
static void *frame_alloc(void *arg, uint32_t align, uint32_t size) {
    (void)arg; (void)align;
    frames_lock();
    for (int i = 0; i < MAX_FRAMES; i++) if (!frames[i].base) {
        SceUID uid = sceKernelAllocMemBlock("sho_avplayer", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, (size + 0x3FFFFu) & ~0x3FFFFu, NULL);
        if (uid < 0) { frames_unlock(); fprintf(stderr, "NATIVE MOVIE frame_alloc refused size=%u align=%u err=%08X slot=%d\n", (unsigned)size, (unsigned)align, (unsigned)uid, i); return NULL; }   /* vrw239 */
        void *base = NULL; sceKernelGetMemBlockBase(uid, &base);
        frames[i].uid = uid; frames[i].base = base; frames_unlock(); return base;
    }
    frames_unlock();
    fprintf(stderr, "NATIVE MOVIE frame_alloc refused size=%u: all %d slots in use\n", (unsigned)size, MAX_FRAMES);   /* vrw239 */
    return NULL;
}
/* vrw244: the player is called as in bug7g again (vrw239-243 added an event callback, stream-info calls, autoStart=0 + a manual start: the menu movie never played) */
static void frame_free(void *arg, void *p) {
    (void)arg;
    frames_lock();
    for (int i = 0; i < MAX_FRAMES; i++) if (frames[i].base == p) { sceKernelFreeMemBlock(frames[i].uid); frames[i].base = NULL; break; }
    frames_unlock();
}

/* bug7d: AvPlayer open and close run on a worker thread, not on the game
 * thread. In bug7c every movie change stalled the game's frame: the start
 * (sceAvPlayerInit + AddSource inside the game's sceMpegGetAvcAu, WALL44
 * FE246728 58/59/107 ms at KONAMI/CLIMAX/WARN) and the end (Stop + Close in
 * sceMpegDelete, 606A4649 54/52/56 ms after WARN/RECC/the menu movies).
 * Story movies are opened when the game selects the PMF (prepare), three
 * frames before playback starts; the menu pull opens asynchronously and the
 * game keeps its JPEG frames until the first hardware frame. */
enum { SLOT_IDLE = 0, SLOT_OPENING = 1, SLOT_READY = 2, SLOT_DISCARDED = 3, SLOT_FAILED = 4 };
typedef struct {
    volatile int state;
    SceAvPlayerHandle handle;
    char path[96];
    int looping, priority, autostart;
    uint64_t asked_us, module_us, init_us, source_us;
} open_slot;
static open_slot slot_story, slot_pull;
enum { JOB_OPEN = 1, JOB_CLOSE = 2, JOB_MODULE = 3 };
typedef struct { int op; open_slot *slot; SceAvPlayerHandle handle; char what[96]; uint64_t asked_us; } movie_job;
static movie_job jobs[8];
static volatile unsigned job_head, job_tail, job_done;   /* anim8: job_done counts the jobs the worker finished */
static SceUID worker_tid = -1, worker_sema = -1;
static int module_state;   /* 0 not loaded, 1 loaded, -1 failed */
static void *mem_alloc(void *arg, uint32_t align, uint32_t size);
static void mem_free(void *arg, void *p);
/* 2 while loading (worker or game thread); the other caller waits. */
static int load_module(void) {
    int expected = 0;
    if (__atomic_compare_exchange_n(&module_state, &expected, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        const int m = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        __atomic_store_n(&module_state, m >= 0 ? 1 : -1, __ATOMIC_RELEASE);
        fprintf(stderr, "NATIVE MOVIE sysmodule AVPLAYER rc=%08X ms=%.1f\n", (unsigned)m, (sceKernelGetProcessTimeWide() - t0) / 1000.0);
    }
    for (unsigned i = 0; __atomic_load_n(&module_state, __ATOMIC_ACQUIRE) == 2 && i < 3000u; i++) sceKernelDelayThread(1000);
    return __atomic_load_n(&module_state, __ATOMIC_ACQUIRE);
}
static void close_player(SceAvPlayerHandle h, const char *what, uint64_t asked_us) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    sceAvPlayerStop(h); sceAvPlayerClose(h);
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    fprintf(stderr, "NATIVE MOVIE CLOSE %s t_us=%llu queued_ms=%.1f close_ms=%.1f thread=worker\n", what, (unsigned long long)t0, (t0 - asked_us) / 1000.0, (t1 - t0) / 1000.0);
}
static void open_player(open_slot *s) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    SceAvPlayerHandle h = 0;
    if (load_module() > 0) {
        const uint64_t t1 = sceKernelGetProcessTimeWide();
        SceAvPlayerInitData init;
        memset(&init, 0, sizeof init);
        init.memoryReplacement.allocate = mem_alloc; init.memoryReplacement.deallocate = mem_free;
        init.memoryReplacement.allocateTexture = frame_alloc; init.memoryReplacement.deallocateTexture = frame_free;
        init.basePriority = s->priority; init.numOutputVideoFrameBuffers = 2; init.autoStart = s->autostart; init.defaultLanguage = "ENG";
        h = sceAvPlayerInit(&init);
        const uint64_t t2 = sceKernelGetProcessTimeWide();
        if (!h || ((uint32_t)h & 0xFF000000u) == 0x80000000u) { fprintf(stderr, "NATIVE MOVIE init failed %08X\n", (unsigned)h); h = 0; }
        else if (sceAvPlayerAddSource(h, s->path) < 0 || (s->looping && sceAvPlayerSetLooping(h, 1) < 0)) {
            fprintf(stderr, "NATIVE MOVIE source %s failed\n", s->path); sceAvPlayerClose(h); h = 0;
        }
        const uint64_t t3 = sceKernelGetProcessTimeWide();
        s->module_us = t1 - t0; s->init_us = t2 - t1; s->source_us = t3 - t2;
    }
    s->handle = h;
    int expected = SLOT_OPENING;
    if (!__atomic_compare_exchange_n(&s->state, &expected, h ? SLOT_READY : SLOT_FAILED, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (h) close_player(h, s->path, sceKernelGetProcessTimeWide());   /* discarded while opening */
        __atomic_store_n(&s->state, SLOT_IDLE, __ATOMIC_RELEASE);
    }
    fprintf(stderr, "NATIVE MOVIE OPEN %s ok=%d queued_ms=%.1f module_ms=%.1f init_ms=%.1f source_ms=%.1f thread=worker\n", s->path, h != 0,
            (t0 - s->asked_us) / 1000.0, s->module_us / 1000.0, s->init_us / 1000.0, s->source_us / 1000.0);
}
static int movie_worker(SceSize args, void *argp) {
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(worker_sema, 1, NULL) < 0) { sceKernelDelayThread(10000); continue; }
        const unsigned t = __atomic_load_n(&job_tail, __ATOMIC_ACQUIRE);
        movie_job j = jobs[t & 7u];
        __atomic_store_n(&job_tail, t + 1u, __ATOMIC_RELEASE);
        if (j.op == JOB_OPEN) open_player(j.slot);
        else if (j.op == JOB_CLOSE) close_player(j.handle, j.what, j.asked_us);
        else if (j.op == JOB_MODULE) load_module();
        __atomic_store_n(&job_done, t + 1u, __ATOMIC_RELEASE);
    }
    return 0;
}
static int worker_ready(void) {
    if (worker_tid >= 0) return 1;
    if (alloc_mutex < 0) alloc_mutex = sceKernelCreateMutex("sho_avplayer_frames", 0, 0, NULL);
    worker_sema = sceKernelCreateSema("sho_movie_jobs", 0, 0, 8, NULL);
    if (worker_sema < 0 || alloc_mutex < 0) return 0;
    /* bug7f: lowest user priority, CPU2 only: bug7e closes took 205-309 ms on the worker at
     * CPU0/2 default priority beside the game thread (CLIMAX, RECC). */
    worker_tid = sho_thread183_create("sho_movie_worker", movie_worker, 191, 0x4000, SCE_KERNEL_CPU_MASK_USER_2);
    if (worker_tid < 0) return 0;
    sceKernelStartThread(worker_tid, 0, NULL);
    return 1;
}
/* Game thread only. Returns 0 when the job could not be queued (the caller then works synchronously). */
static int enqueue(int op, open_slot *slot, SceAvPlayerHandle handle, const char *what) {
    if (!worker_ready()) return 0;
    const unsigned h = job_head;
    for (int spins = 0; h - __atomic_load_n(&job_tail, __ATOMIC_ACQUIRE) >= 8u; spins++) { if (spins > 500) return 0; sceKernelDelayThread(1000); }
    movie_job *j = &jobs[h & 7u];
    j->op = op; j->slot = slot; j->handle = handle; j->asked_us = sceKernelGetProcessTimeWide();
    snprintf(j->what, sizeof j->what, "%s", what ? what : "");
    __atomic_store_n(&job_head, h + 1u, __ATOMIC_RELEASE);
    sceKernelSignalSema(worker_sema, 1);
    return 1;
}
static void close_async(SceAvPlayerHandle h, const char *what) {
    if (!h) return;
    if (!enqueue(JOB_CLOSE, NULL, h, what)) close_player(h, what, sceKernelGetProcessTimeWide());
}
static int open_async(open_slot *s, const char *path, int looping, int priority, int autostart) {
    s->looping = looping; s->priority = priority; s->autostart = autostart;
    snprintf(s->path, sizeof s->path, "%s", path);
    s->asked_us = sceKernelGetProcessTimeWide();
    __atomic_store_n(&s->state, SLOT_OPENING, __ATOMIC_RELEASE);
    if (enqueue(JOB_OPEN, s, 0, path)) return 1;
    __atomic_store_n(&s->state, SLOT_IDLE, __ATOMIC_RELEASE);
    return 0;
}
/* Give up a slot: an open still running closes its player itself. */
static void slot_release(open_slot *s) {
    int st = __atomic_load_n(&s->state, __ATOMIC_ACQUIRE);
    if (st == SLOT_OPENING) {
        int expected = SLOT_OPENING;
        if (__atomic_compare_exchange_n(&s->state, &expected, SLOT_DISCARDED, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
        st = expected;
    }
    if (st == SLOT_READY) close_async(s->handle, s->path);
    if (st == SLOT_READY || st == SLOT_FAILED) __atomic_store_n(&s->state, SLOT_IDLE, __ATOMIC_RELEASE);
}

static inline uint8_t clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }
static void convert_plain(uint32_t *dst, const uint8_t *src, unsigned w, unsigned h);
static void publish(unsigned index) {
    middle_frame = index;
    back = __atomic_exchange_n(&middle, back | 4, __ATOMIC_ACQ_REL) & 3;
}

/* 00.83: AvPlayer paces playback by how fast its audio is taken; discarding
   it (00.82) ran the movie at ~42 FPS. The soundtrack goes to the game's own
   mixer, which drains it in real time; the game's ATRAC path is silenced. */
extern unsigned game_audio_movie_push(const int16_t *pcm, unsigned frames);
extern unsigned game_audio_movie_pending(void);
static uint64_t audio_dropped, audio_discarded;
static int audio_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    while (run) {
        const int catching_up = !live;
        if (catching_up && (int)(shown - game_frame) > 0) { sceKernelDelayThread(1000); continue; }   /* bug7g: the player has the game's frame */
        if (!catching_up && game_audio_movie_pending() > 4096) { sceKernelDelayThread(2000); continue; }
        SceAvPlayerFrameInfo f;
        if (sceAvPlayerIsActive(player) && sceAvPlayerGetAudioData(player, &f) && f.pData) {
            audio_blocks++;
            if (catching_up) { audio_discarded++; continue; }   /* bug7g: the game's ATRAC path plays this stretch */
            if (f.details.audio.channelCount == 2 && f.details.audio.sampleRate == 48000) {
                const unsigned frames = f.details.audio.size / 4;
                audio_dropped += frames - game_audio_movie_push((const int16_t *)f.pData, frames);
            }
        } else sceKernelDelayThread(1000);
    }
    return 0;
}

static void pause_player(const char *why) {
    if (paused) return;
    const int rc = sceAvPlayerPause(player);
    paused = 1; paused_at = sceKernelGetProcessTimeWide(); pauses++;
    fprintf(stderr, "MOVIE NATIVE PAUSE %s why=%s rc=%08X shown=%u game_frame=%u t_ms=%llu\n", current, why, (unsigned)rc, shown, game_frame,
            (unsigned long long)((paused_at - started) / 1000u));
}
static void resume_player(const char *why) {
    if (!paused) return;
    const int rc = sceAvPlayerResume(player);
    const uint64_t now = sceKernelGetProcessTimeWide();
    paused = 0; pause_lag = 0; paused_us += now - paused_at;
    fprintf(stderr, "MOVIE NATIVE RESUME %s why=%s rc=%08X shown=%u game_frame=%u paused_ms=%llu\n", current, why, (unsigned)rc, shown, game_frame,
            (unsigned long long)((now - paused_at) / 1000u));
}
static int video_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int armed = 0, active_seen = 0, convert_checked = 0;
    uint64_t last_new = started;
    while (run) {
        const uint64_t now = sceKernelGetProcessTimeWide();
        /* The game's pause first; then the safety net: never run far ahead of
         * the frames the game takes (a game stuck elsewhere keeps A/V in step). */
        const int ahead = (int)(shown - game_frame);
        if (game_paused) { pause_lag = 0; pause_player("game_pause"); }
        else if (!paused && ahead > 45) { pause_lag = 1; pause_player("game_behind"); }
        else if (paused && (!pause_lag || ahead <= 15)) { resume_player(pause_lag ? "game_caught_up" : "game_resume"); last_new = now; }
        if (paused) { sceKernelDelayThread(4000); continue; }
        if (sceAvPlayerIsActive(player)) active_seen = 1;
        else if (active_seen || now - started > 3000000u) {
            fprintf(stderr, "MOVIE NATIVE PLAYER_INACTIVE %s shown=%u active_seen=%d since_start_ms=%.0f playing_ms=%.0f last_frame_ms=%llu\n", current, shown, active_seen,
                    (now - started) / 1000.0, (now - started - paused_us) / 1000.0, (unsigned long long)(pace_have ? pace_last_ts - pace_ts0 : 0));
            state = 1; break;
        }
        if (skip_mask) {   /* logos only: the port's own skip */
            SceCtrlData pad; memset(&pad, 0, sizeof pad); sceCtrlPeekBufferPositive(0, &pad, 1);
            if (!(pad.buttons & skip_mask)) armed = 1;
            else if (armed) { fprintf(stderr, "MOVIE NATIVE SKIP_BUTTON %s buttons=%08X shown=%u\n", current, (unsigned)pad.buttons, shown); state = 2; break; }
        }
        SceAvPlayerFrameInfo f;
        if (sceAvPlayerGetVideoData(player, &f) && f.pData) {
            const unsigned w = f.details.video.width, h = f.details.video.height, bytes = w * h * 3 / 2;
            if (w == MW && h == MH && bytes <= MAX_SOURCE) {
                /* bug7c: AvPlayer paces a movie by how fast its audio is taken;
                 * without an audio track (WARN/RECC, SHO_*) it hands out frames
                 * as fast as asked (bug7b WARN 49 fps, RECC 52 fps) until the
                 * 45-frame safety pause stops the picture for ~0.9 s. Such a
                 * movie is shown at its own timestamps, paused time excluded. */
                pace_last_ts = f.timeStamp;
                if (!first_frame_us) {
                    first_frame_us = sceKernelGetProcessTimeWide();
                    fprintf(stderr, "MOVIE NATIVE FIRST_FRAME %s t_us=%llu since_start_ms=%.1f game_frame=%u live=%d\n", current, (unsigned long long)first_frame_us,
                            (first_frame_us - started) / 1000.0, game_frame, live);
                }
                if (!audio_blocks && !live && (int)(shown - game_frame) <= 0) {
                    /* bug7g: the game has shown this frame already: no wait; pace on from here */
                    pace_have = 1; pace_ts0 = f.timeStamp; pace_wall0 = now; pace_paused0 = paused_us;
                } else if (!audio_blocks) {
                    if (!pace_have) { pace_have = 1; pace_ts0 = f.timeStamp; pace_wall0 = now; pace_paused0 = paused_us; }
                    else {
                        const uint64_t due = pace_wall0 + (paused_us - pace_paused0) + (f.timeStamp - pace_ts0) * 1000u;
                        for (uint64_t t = sceKernelGetProcessTimeWide(); run && !game_paused && t < due && due - t < 1000000u; t = sceKernelGetProcessTimeWide())
                            sceKernelDelayThread((SceUInt)(due - t > 4000u ? 4000u : due - t));
                    }
                }
                const uint64_t c0 = sceKernelGetProcessTimeWide();
                memcpy(source, f.pData, bytes);   /* one block: byte reads from CDRAM cost ~68 ms a frame */
                const uint64_t c1 = sceKernelGetProcessTimeWide();
                convert_plain(composite[back], source, w, h);
                const uint64_t c2 = sceKernelGetProcessTimeWide();
                if (!convert_checked) {   /* P95: once, a middle row against the scalar formula */
                    convert_checked = 1; int worst = 0;
                    const uint8_t *py = source + (h / 2) * w, *puv = source + w * h + (h / 4) * w; const uint32_t *row = composite[back] + (h / 2) * w;
                    for (unsigned k = 0; k < w; k++) {
                        const int c = py[k], d = puv[k & ~1u] - 128, e = puv[(k & ~1u) + 1] - 128;
                        const int ref[3] = { clamp8(c + ((359 * e) >> 8)), clamp8(c - ((88 * d + 183 * e) >> 8)), clamp8(c + ((454 * d) >> 8)) };
                        for (int ch = 0; ch < 3; ch++) { const int v = (int)(row[k] >> (8 * ch) & 255u) - ref[ch]; if (v > worst) worst = v; if (-v > worst) worst = -v; }
                    }
                    fprintf(stderr, "MOVIE NEON CHECK row=%u max_diff=%d\n", h / 2, worst);
                }
                copy_us += c1 - c0; convert_us += c2 - c1;
                publish(shown); shown++; last_new = c2;
                if (shown % 300u == 0)
                    fprintf(stderr, "MOVIE NATIVE PROGRESS %s shown=%u game_frame=%u ahead=%d taken=%u pauses=%u convert_ms=%.2f\n", current, shown, game_frame,
                            (int)(shown - game_frame), game_takes, pauses, convert_us / 1000.0 / shown);
            } else if (w != MW || h != MH) {
                static unsigned odd; if (odd++ < 4) fprintf(stderr, "MOVIE NATIVE odd frame size %ux%u skipped\n", w, h);
            }
        } else {
            if (shown && now - last_new > 3000000u) {   /* playing, but nothing new for 3 s */
                fprintf(stderr, "MOVIE NATIVE STALL %s shown=%u game_frame=%u active=%d\n", current, shown, game_frame, (int)sceAvPlayerIsActive(player));
                state = 3; break;
            }
            sceKernelDelayThread(2000);
        }
        if (now - started - paused_us > 30u * 60u * 1000000u) { state = 1; break; }
    }
    return 0;
}

/* P96: the menu's background movie under the game's own menu. The hardware
 * decodes it; the game takes each frame as its decoder output (480x272 RGBA)
 * instead of the 13 ms software JPEG decode, and draws the menu over it.
 * No display, no threads, no audio (the menu music is the game's). */
static int pull;
static uint32_t pull_rgba[480 * 272] __attribute__((aligned(16)));
static unsigned pull_have, pull_frames;
static void convert_plain(uint32_t *dst, const uint8_t *src, unsigned w, unsigned h) {
    const uint8_t *uv = src + w * h;
    const int16x8_t k128 = vdupq_n_s16(128), kr = vdupq_n_s16(180), kgu = vdupq_n_s16(44), kgv = vdupq_n_s16(92), kb = vdupq_n_s16(227);
    for (unsigned y = 0; y < h; y++) {
        const uint8_t *py = src + y * w, *puv = uv + (y / 2) * w; uint32_t *out = dst + y * w;
        for (unsigned x = 0; x + 16 <= w; x += 16) {
            const uint8x16_t yy = vld1q_u8(py + x);
            const uint8x8x2_t c = vld2_u8(puv + x);
            const int16x8_t d = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(c.val[0])), k128), e = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(c.val[1])), k128);
            const int16x8_t cr = vshrq_n_s16(vmulq_s16(e, kr), 7), cg = vshrq_n_s16(vaddq_s16(vmulq_s16(d, kgu), vmulq_s16(e, kgv)), 7), cb = vshrq_n_s16(vmulq_s16(d, kb), 7);
            const int16x8x2_t r2 = vzipq_s16(cr, cr), g2 = vzipq_s16(cg, cg), b2 = vzipq_s16(cb, cb);
            const int16x8_t ylo = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(yy))), yhi = vreinterpretq_s16_u16(vmovl_u8(vget_high_u8(yy)));
            const uint8x16x4_t px = {{ vcombine_u8(vqmovun_s16(vaddq_s16(ylo, r2.val[0])), vqmovun_s16(vaddq_s16(yhi, r2.val[1]))),
                                       vcombine_u8(vqmovun_s16(vsubq_s16(ylo, g2.val[0])), vqmovun_s16(vsubq_s16(yhi, g2.val[1]))),
                                       vcombine_u8(vqmovun_s16(vaddq_s16(ylo, b2.val[0])), vqmovun_s16(vaddq_s16(yhi, b2.val[1]))), vdupq_n_u8(255) }};
            vst4q_u8((uint8_t *)(out + x), px);
        }
    }
}
int sho_native_movie_pull_start(const char *path) {
    if (pull || run || slot_pull.state != SLOT_IDLE) return -1;
    /* P97: above the guest threads (159). At 0xA0 the decoder only ran when the
     * busy menu loop let it: the background stood still (P96). bug7d: opened
     * on the worker; until it is ready the game keeps its JPEG frames. */
    if (open_async(&slot_pull, path, 1, 0x60, 1)) {   /* vrw244: autoStart=1 as bug7g (bug7e: a video-only movie started by hand goes inactive) */
        snprintf(current, sizeof current, "%s", path);
        pull = 2; pull_have = 0; pull_frames = 0; started = sceKernelGetProcessTimeWide(); convert_us = 0;
        return 0;
    }
    if (load_module() < 0) return -1;
    SceAvPlayerInitData init;
    memset(&init, 0, sizeof init);
    init.memoryReplacement.allocate = mem_alloc; init.memoryReplacement.deallocate = mem_free;
    init.memoryReplacement.allocateTexture = frame_alloc; init.memoryReplacement.deallocateTexture = frame_free;
    /* P97: above the guest threads (159). At 0xA0 the decoder only ran when the
     * busy menu loop let it: the background stood still (P96). */
    init.basePriority = 0x60; init.numOutputVideoFrameBuffers = 2; init.autoStart = 1; init.defaultLanguage = "ENG";
    player = sceAvPlayerInit(&init);
    if (!player || ((uint32_t)player & 0xFF000000u) == 0x80000000u) return -2;
    if (sceAvPlayerAddSource(player, path) < 0) { sceAvPlayerClose(player); return -3; }
    /* Only the game-composited menu uses pull mode. The firmware clock
     * loops video independently; the original game continues its own audio. */
    if (sceAvPlayerSetLooping(player, 1) < 0) { sceAvPlayerStop(player); sceAvPlayerClose(player); return -4; }
    snprintf(current, sizeof current, "%s", path);
    pull = 1; pull_have = 0; pull_frames = 0; started = sceKernelGetProcessTimeWide(); convert_us = 0;
    return 0;
}
/* The newest decoded frame (480x272 RGBA), NULL before the first. */
/* vrw238 (diagnostic): the pulls of the last second by outcome (vrw237: the menu MP4s gave no frame at all) */
static struct { uint64_t t; unsigned calls, inactive, no_data, null_data, bad_size, ok, lines; unsigned w, h; } PWHY;
static void pwhy_line(void){
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (!PWHY.t) PWHY.t = now;
    if (now - PWHY.t < 1000000u || PWHY.lines >= 120u) return;
    PWHY.lines++;
    fprintf(stderr, "NATIVE MOVIE PULLWHY calls=%u ok=%u inactive=%u no_data=%u null_data=%u bad_size=%u last_w=%u last_h=%u\n",
            PWHY.calls, PWHY.ok, PWHY.inactive, PWHY.no_data, PWHY.null_data, PWHY.bad_size, PWHY.w, PWHY.h);
    const unsigned lines = PWHY.lines; memset(&PWHY, 0, sizeof PWHY); PWHY.lines = lines; PWHY.t = now;
}
const uint32_t *sho_native_movie_pull(void) {
    if (pull == 2) {
        const int st = __atomic_load_n(&slot_pull.state, __ATOMIC_ACQUIRE);
        if (st == SLOT_OPENING) return NULL;
        if (st != SLOT_READY) { slot_release(&slot_pull); pull = 0; fprintf(stderr, "NATIVE MOVIE PULL %s open failed, JPEG frames\n", current); return NULL; }
        player = slot_pull.handle; __atomic_store_n(&slot_pull.state, SLOT_IDLE, __ATOMIC_RELEASE);
        pull = 1;
        fprintf(stderr, "NATIVE MOVIE PULL %s ready_ms=%.1f\n", current, (sceKernelGetProcessTimeWide() - started) / 1000.0);
    }
    if (!pull) return NULL;
    SceAvPlayerFrameInfo discarded_audio;
    /* Drain unused decoder audio; the retail PCM path owns menu music. */
    sceAvPlayerGetAudioData(player, &discarded_audio);
    SceAvPlayerFrameInfo f;
    memset(&f, 0, sizeof f);
    PWHY.calls++;   /* vrw238: each condition counted on its own */
    if (!sceAvPlayerIsActive(player)) PWHY.inactive++;
    else if (!sceAvPlayerGetVideoData(player, &f)) PWHY.no_data++;
    else if (!f.pData) PWHY.null_data++;
    else if (f.details.video.width != 480 || f.details.video.height != 272) { PWHY.bad_size++; PWHY.w = f.details.video.width; PWHY.h = f.details.video.height; }
    else {
        PWHY.ok++; PWHY.w = f.details.video.width; PWHY.h = f.details.video.height;
        const uint64_t c0 = sceKernelGetProcessTimeWide();
        memcpy(source, f.pData, 480 * 272 * 3 / 2);
        convert_plain(pull_rgba, source, 480, 272);
        convert_us += sceKernelGetProcessTimeWide() - c0; pull_have = 1; pull_frames++;
    }
    pwhy_line();
    return pull_have ? pull_rgba : NULL;
}
unsigned sho_native_movie_pull_count(void) { return pull_frames; }
void sho_native_movie_pull_stop(const char *why) {
    if (!pull) return;
    if (pull == 2) slot_release(&slot_pull);
    else { close_async(player, current); player = 0; }
    pull = 0;
    const double seconds = (sceKernelGetProcessTimeWide() - started) / 1e6;
    fprintf(stderr, "NATIVE MOVIE PULL %s why=%s frames=%u seconds=%.2f fps=%.1f ms_per_frame=%.2f\n", current, why, pull_frames, seconds,
            pull_frames / (seconds > 0 ? seconds : 1), pull_frames ? convert_us / 1000.0 / pull_frames : 0.0);
}

int sho_native_movie_exists(const char *path) { SceIoStat st; return sceIoGetstat(path, &st) >= 0; }
unsigned sho_native_movie_shown(void) { return shown; }
/* bug7g: the game's decoder index while it still shows its own frames. */
void sho_native_movie_note_frame(unsigned index) { game_frame = index; game_asked_at = sceKernelGetProcessTimeWide(); }
/* bug7g: from now on the game takes the native frames and the soundtrack is AvPlayer's. */
void sho_native_movie_go_live(unsigned game_index, unsigned jpeg_frames) {
    if (live) return;
    live = 1;
    const uint64_t now = sceKernelGetProcessTimeWide();
    fprintf(stderr, "MOVIE NATIVE HANDOVER %s t_us=%llu since_start_ms=%.1f first_frame_ms=%.1f game_frame=%u shown=%u jpeg_frames=%u audio_discarded=%llu\n", current,
            (unsigned long long)now, (now - started) / 1000.0, first_frame_us ? (first_frame_us - started) / 1000.0 : -1.0, game_index, shown, jpeg_frames,
            (unsigned long long)audio_discarded);
}
int sho_native_movie_state(void) { return state; }
int sho_native_movie_paused(void) { return paused; }
/* fmv2: nonzero (this playback's serial) while a movie plays through
 * sho_native_movie_start (story movies, logos); 0 otherwise, also for the
 * menu's pull mode. menu_movie_native.c keys its A/V sync override on it. */
unsigned sho_native_movie_story(void) { return run ? story_starts : 0u; }

/* The game's movie pause/resume (menu_movie_native.c hooks 08887778/08887408). */
void sho_native_movie_game_pause(int on, uint32_t object) {
    if (game_paused == on) return;
    game_paused = on;
    extern void sho_overlay_diag(const char *why);
    if (on) sho_overlay_diag("movie_pause");
    fprintf(stderr, "MOVIE GAME %s object=%08X native=%d shown=%u game_frame=%u player_paused=%d\n", on ? "PAUSE" : "RESUME", (unsigned)object, run, shown, game_frame, paused);
}

/* The game asks for frame `index` (its decoder call). Returns the newest
 * native frame (480x272 RGBA, valid until the next call) or NULL before the
 * first one. Only the game's movie thread calls this. */
const uint32_t *sho_native_movie_take(unsigned index, unsigned *native_index) {
    game_frame = index; game_asked_at = sceKernelGetProcessTimeWide();
    if (__atomic_load_n(&middle, __ATOMIC_ACQUIRE) & 4) {
        const unsigned at = middle_frame;
        front = __atomic_exchange_n(&middle, front, __ATOMIC_ACQ_REL) & 3;
        front_frame = at;
    }
    if (!shown) return NULL;
    game_takes++;
    if (native_index) *native_index = front_frame;
    return composite[front];
}

/* 0 when playing has started (the caller then owns pacing and the end),
   negative when nothing was started: the emulated path continues. */
/* bug7d: open the movie's player ahead, on the worker (game thread: the
 * game has just selected the PMF; playback starts three frames later). */
/* bug7e: only the AvPlayer module is loaded ahead (51.6 ms, first movie).
 * bug7d also opened the player ahead with autoStart=0 and started it at frame
 * 3; WARN/RECC (no audio track) then went inactive after 9-17 frames
 * (state=1) although bug7c, opening at frame 3 with autoStart=1, played them
 * to the game's delete. Init + AddSource cost 2-9 ms (bug7d OPEN lines). */
void sho_native_movie_prepare(const char *path) {
    (void)path;
    if (!__atomic_load_n(&module_state, __ATOMIC_ACQUIRE)) enqueue(JOB_MODULE, NULL, 0, "module");
}
void sho_native_movie_unprepare(void) { slot_release(&slot_story); }
int sho_native_movie_start(const char *path, unsigned skip_buttons) {
    if (pull || run) { fprintf(stderr, "NATIVE MOVIE busy pull=%d run=%d\n", pull, run); return -1; }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    int prepared = 0;
    player = 0;
    if (slot_story.state != SLOT_IDLE && !strcmp(slot_story.path, path)) {
        for (unsigned i = 0; __atomic_load_n(&slot_story.state, __ATOMIC_ACQUIRE) == SLOT_OPENING && i < 3000u; i++) sceKernelDelayThread(1000);
        if (__atomic_load_n(&slot_story.state, __ATOMIC_ACQUIRE) == SLOT_READY) {
            player = slot_story.handle; prepared = 1;
            __atomic_store_n(&slot_story.state, SLOT_IDLE, __ATOMIC_RELEASE);
        } else slot_release(&slot_story);
    }
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    int start_rc = 0;
    if (prepared) start_rc = sceAvPlayerStart(player);
    else {   /* not prepared: open here, as before bug7d */
        if (load_module() < 0) return -5;
        SceAvPlayerInitData init;
        memset(&init, 0, sizeof init);
        init.memoryReplacement.allocate = mem_alloc; init.memoryReplacement.deallocate = mem_free;
        init.memoryReplacement.allocateTexture = frame_alloc; init.memoryReplacement.deallocateTexture = frame_free;
        init.basePriority = 0xA0; init.numOutputVideoFrameBuffers = 2; init.autoStart = 1; init.defaultLanguage = "ENG";
        player = sceAvPlayerInit(&init);
        /* A handle is an address-like value (0x86......); errors are 0x80...... */
        if (!player || ((uint32_t)player & 0xFF000000u) == 0x80000000u) { fprintf(stderr, "NATIVE MOVIE init failed %08X\n", (unsigned)player); return -2; }
        int rc = sceAvPlayerAddSource(player, path);
        if (rc < 0) { fprintf(stderr, "NATIVE MOVIE source %s failed %08X\n", path, (unsigned)rc); sceAvPlayerClose(player); return -3; }
    }
    fprintf(stderr, "NATIVE MOVIE START_TIMING %s t_us=%llu prepared=%d wait_ms=%.1f open_or_start_ms=%.1f start_rc=%08X\n", path, (unsigned long long)t0, prepared,
            (t1 - t0) / 1000.0, (sceKernelGetProcessTimeWide() - t1) / 1000.0, (unsigned)start_rc);
    snprintf(current, sizeof current, "%s", path);
    story_starts++;
    pace_have = 0;
    skip_mask = skip_buttons; shown = 0; state = 0; live = 0; first_frame_us = 0; run = 1; copy_us = convert_us = audio_blocks = audio_dropped = audio_discarded = 0;
    back = 0; front = 1; middle = 2; front_frame = middle_frame = 0;
    /* Started from the game's frame request, so its movie is running now. */
    if (game_paused) fprintf(stderr, "NATIVE MOVIE stale game pause cleared\n");
    game_paused = 0;
    paused = pause_lag = 0; pauses = game_takes = 0; paused_us = paused_at = 0; game_frame = 0;
    started = sceKernelGetProcessTimeWide(); game_asked_at = started;
    sho_native_display = 0;
    video_tid = sho_thread183_create("sho_movie_video", video_thread, 0x10000100, 0x10000, SHO_AUX183_MASK);
    audio_tid = sho_thread183_create("sho_movie_audio", audio_thread, 0x10000100, 0x4000, SHO_AUX183_MASK);
    if (video_tid < 0) { run = 0; sceAvPlayerClose(player); return -6; }
    sceKernelStartThread(video_tid, 0, NULL);
    if (audio_tid >= 0) sceKernelStartThread(audio_tid, 0, NULL);
    fprintf(stderr, "NATIVE MOVIE composite=game_frame display=renderer skip_buttons=%08X\n", skip_buttons);
    return 0;
}

/* Stop and release everything. */
void sho_native_movie_finish(void) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    run = 0;
    if (video_tid >= 0) { sceKernelWaitThreadEnd(video_tid, NULL, NULL); sceKernelDeleteThread(video_tid); video_tid = -1; }
    if (audio_tid >= 0) { sceKernelWaitThreadEnd(audio_tid, NULL, NULL); sceKernelDeleteThread(audio_tid); audio_tid = -1; }
    if (paused) { paused_us += sceKernelGetProcessTimeWide() - paused_at; paused = 0; }
    fprintf(stderr, "NATIVE MOVIE FINISH_TIMING %s join_ms=%.1f close=worker\n", current, (sceKernelGetProcessTimeWide() - t0) / 1000.0);
    close_async(player, current); player = 0;
    const double seconds = (sceKernelGetProcessTimeWide() - started) / 1e6, playing = seconds - paused_us / 1e6;
    fprintf(stderr, "NATIVE MOVIE %s shown=%u taken=%u seconds=%.2f playing_seconds=%.2f fps=%.1f pauses=%u paused_ms=%llu copy_ms_per_frame=%.2f convert_ms_per_frame=%.2f "
                    "audio_blocks=%llu audio_dropped=%llu audio_discarded=%llu live=%d state=%d\n",
            current, shown, game_takes, seconds, playing, shown / (playing > 0 ? playing : 1), pauses, (unsigned long long)(paused_us / 1000u),
            shown ? copy_us / 1000.0 / shown : 0.0, shown ? convert_us / 1000.0 / shown : 0.0,
            (unsigned long long)audio_blocks, (unsigned long long)audio_dropped, (unsigned long long)audio_discarded, live, state);
}

/* anim8: the bench stand closes the game (sceKernelExitProcess) after a planned death, while the
 * Game Over movie may still play: anim7b run1 left two Sony dumps, the avPlayer "FileStreaming"
 * thread took a data abort when the process exited under it. Stop every player and wait until the
 * worker has closed them (at most 3 s), then the caller exits. */
void sho_native_movie_shutdown(const char *why) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const int had_run = run, had_pull = pull;
    if (run) sho_native_movie_finish();
    if (pull) sho_native_movie_pull_stop(why);
    slot_release(&slot_story); slot_release(&slot_pull);
    unsigned waited = 0;
    if (worker_tid >= 0)
        for (; waited < 3000u && __atomic_load_n(&job_done, __ATOMIC_ACQUIRE) != job_head; waited++) sceKernelDelayThread(1000);
    fprintf(stderr, "NATIVE MOVIE SHUTDOWN why=%s run=%d pull=%d jobs=%u/%u wait_ms=%.1f\n", why ? why : "-", had_run, had_pull,
            __atomic_load_n(&job_done, __ATOMIC_ACQUIRE), job_head, (sceKernelGetProcessTimeWide() - t0) / 1000.0);
}
