/* vrw266: the game's movies decoded by the Vita's H.264 hardware, from the
 * game's own stream.
 *
 * The game reads its PMF file from the disc image into the sceMpeg ring
 * buffer itself (sceMpegRingbufferPut calls its read callback, movie-port.c).
 * Each ring packet is one 2048-byte MPEG-PS pack. sho_avc_feed() walks the
 * pack's PES packets and keeps the video elementary stream (stream 0xE0,
 * H.264 Annex B); the audio (0xBD) goes to movie_at3p.c (vrw282), the other streams (padding, headers) are
 * skipped. Every access unit starts with an access unit delimiter (NAL type
 * 9); sho_avc_au_ready() tells whether one whole AU is buffered (the next
 * delimiter has arrived, or the stream's last AU when the caller says so).
 * sho_avc_decode() gives that AU to sceAvcdec and returns the 480x272
 * picture as RGBA (byte order R,G,B,A = the PSP's pixel format 3).
 *
 * Checked offline against every PMF of the USA image (builder/avc_demux_test.c):
 * the AU count equals the frame count of every movie. All movies are H.264
 * Main profile, 480x272, I and P slices only, one reference frame,
 * pic_order_cnt_type 2: pictures come out in decode order, one per AU.
 *
 * Nothing of the game is stored: the bytes come from the player's image
 * through the game's own reads. Replaces the MJPEG copies (movies/NN.mjpg). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AVC_W 480u
#define AVC_H 272u
#define AVC_ES_CAP (1024u * 1024u)
#define AVC_AU_CAP (512u * 1024u)

static uint8_t *es;
static unsigned es_len;
static uint64_t fed_packets, fed_video_bytes, bad_packets, dropped_bytes;
static unsigned avc_held;          /* vrw268: pictures still inside the decoder or queued (Vita part) */
static int (*pull_fn)(void);       /* vrw268: demuxes one more ring packet (movie-port.c), 0 = ring empty */
#ifdef __vita__
static void avc_drop(void);
#endif

void sho_avc_set_pull(int (*pull)(void)) { pull_fn = pull; }
/* vrw282: the movie sound (movie_at3p.c); absent in the offline video tests */
void sho_at3p_feed(const uint8_t *payload, unsigned n) __attribute__((weak));

void sho_avc_reset(void) {
    es_len = 0;
#ifdef __vita__
    avc_drop();                    /* vrw268: nothing of the previous movie may come out of the decoder */
#endif
}

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

static void es_append(const uint8_t *p, unsigned n) {
    if (!es) { es = malloc(AVC_ES_CAP); if (!es) return; }
    if (n > AVC_ES_CAP - es_len) { dropped_bytes += n; return; }
    memcpy(es + es_len, p, n); es_len += n; fed_video_bytes += n;
}

/* One 2048-byte MPEG-PS pack from the ring. */
void sho_avc_feed(const uint8_t *pack) {
    if (!pack) return;
    fed_packets++;
    unsigned i = 0;
    while (i + 6 <= 2048u) {
        if (pack[i] || pack[i + 1] || pack[i + 2] != 1) { if (i == 0) bad_packets++; return; }
        const unsigned sid = pack[i + 3];
        if (sid == 0xBA) {                         /* MPEG-2 pack header: 14 bytes + stuffing */
            if (i + 14 > 2048u) return;
            i += 14u + (pack[i + 13] & 7u);
            continue;
        }
        const unsigned len = be16(pack + i + 4);
        const unsigned body = i + 6u;
        if (body + len > 2048u) { bad_packets++; return; }
        if (sid == 0xE0 && len >= 3) {             /* video PES: flags(2) header_data_length(1) header payload */
            const unsigned header = 3u + pack[body + 2];
            if (header <= len) es_append(pack + body + header, len - header);
        } else if (sid == 0xBD && len >= 3 && sho_at3p_feed) {   /* vrw282: audio PES: the same header layout */
            const unsigned header = 3u + pack[body + 2];
            if (header <= len) sho_at3p_feed(pack + body + header, len - header);
        }
        i = body + len;
    }
}

/* Offset of the next access unit delimiter after the one at the start of the
 * buffer (its leading zero byte included), or 0 if none is buffered yet. */
static unsigned next_au(void) {
    for (unsigned k = 4; k + 4 <= es_len; k++)
        if (es[k] == 0 && es[k + 1] == 0 && es[k + 2] == 1 && (es[k + 3] & 31u) == 9u)
            return es[k - 1] == 0 ? k - 1 : k;
    return 0;
}

int sho_avc_au_ready(int last) {
    if (avc_held) return 1;        /* vrw268: a picture is still to come out of the decoder */
    if (!es_len) return 0;
    return next_au() != 0 || last;
}

/* Take the buffered AU (the whole rest of the buffer when it is the last). */
unsigned sho_avc_take_au(uint8_t *out, unsigned cap, int last) {
    unsigned n = next_au();
    if (!n) { if (!last) return 0; n = es_len; }
    if (n > cap) { dropped_bytes += n; memmove(es, es + n, es_len - n); es_len -= n; return 0; }
    memcpy(out, es, n);
    memmove(es, es + n, es_len - n); es_len -= n;
    return n;
}

void sho_avc_stats(uint64_t *packets, uint64_t *video_bytes, uint64_t *bad, uint64_t *dropped) {
    *packets = fed_packets; *video_bytes = fed_video_bytes; *bad = bad_packets; *dropped = dropped_bytes;
}

#ifdef __vita__
/* ---- vrw272: the hardware decoder on its own thread -------------------------------------------------------------
 * vrw270 log (brightness menu): the decoder on the game thread cost one 300-475 ms frame per entry. vrw271 moved it
 * to a worker thread; its log showed the device decoder holding 4-5 AUs (switch flush held=4/5), the end-of-stream
 * NAL refused (decode rc=80620002 bytes=5), and the game thread waiting 200 ms two or three times per menu entry
 * (ready_waits=24 wait_max_us=200912, iMsgRenderScene 440 ms): the worker reserved output room for every AU inside
 * the decoder and stopped. The copy out of the decoder's uncached memory cost the game thread ~6 ms a frame
 * (IO SLOW nid=0E3C2E9D ms=5.6-6.3).
 *
 * Now: the worker (CPU2) decodes into one uncached output picture and copies each finished picture into a ring of
 * cached ones; room is needed only for what one decode gives back. A movie switch makes the decoder new in the
 * background when it still holds pictures (no end-of-stream NAL). The game thread copies a cached picture; at a
 * movie's start it waits at most 40 ms once per game frame for the first one. */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>
#include "thread183.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/gxm.h>
#include "vrw/vrw_driver.h"

#define AQ 8u                        /* queued AUs */
#define AU_SLOT (256u * 1024u)
#define PQ 6u                        /* finished pictures, cached memory */
#define NC_OUT 1u                    /* the decoder's output picture, uncached (phycont); the device refuses an
                                      * output array of more than one (vrw272: decode rc=80620002 from the first AU) */
#define PICTURE_BYTES (AVC_W * AVC_H * 4u)
#define FIRST_WAIT_US 40000u         /* the longest wait for a movie's first picture in one game frame */

static SceUID mtx = -1, wake = -1;
static int worker_up, state;          /* state (worker): 0 not tried, 1 ready, -1 failed */
static SceAvcdecCtrl decoder;
static SceAvcdecQueryDecoderInfo query = { AVC_W, AVC_H, 2 };
static uint8_t *au_mem, *au_buf, *nc_pics[NC_OUT], *pics[PQ];
/* shared under mtx */
static unsigned gen;                  /* the movie (game thread bumps it) */
static unsigned aq_head, aq_n, aq_bytes[AQ];
static unsigned pq_head, pq_n;
static unsigned in_decoder;           /* AUs given to the decoder without a picture back yet (worker) */
static unsigned need_remake;          /* worker: a decode was refused; make the decoder new at the next movie */
static unsigned worker_busy;          /* the worker is decoding or making the decoder new */
static uint64_t gen_us;               /* when the game bumped gen */
static uint64_t first_out_us;         /* when the worker published this movie's first picture (0 = none yet) */
static unsigned held_max;             /* the most AUs the decoder held in this movie */
static unsigned last_remake_ms;
/* game thread, per movie */
static unsigned g_frames, au_queued, pictures_taken, movie_waits;
static uint64_t movie_wait_us, last_wait_end_us;
/* vrw278: no picture pacing here. vrw276/277 held the pictures to 29.97 a second; the game (REA 08887bbc) skips
 * pictures that are behind its audio clock and decodes one a tick, so after a stall (KONAMI: VRW GAP 4237 ms) the
 * video never caught up and every picture was skipped (white/frozen screen). The game's 30 a second during FMV is
 * the frame cap in prepare_fmv_cap.py, released while the game reports the video behind. */
/* statistics */
static uint64_t decoded, outputs, errors, recreated, recreate_us, decode_us, copy_us, ready_waits, ready_wait_us,
                max_wait_us, dropped_au, taken, first_logs;

static void lock(void) { sceKernelLockMutex(mtx, 1, NULL); }
static void unlock(void) { sceKernelUnlockMutex(mtx, 1); }

static void *alloc_block(const char *name, int type, unsigned size) {
    size = (size + 0xFFFFFu) & ~0xFFFFFu;
    const SceUID uid = sceKernelAllocMemBlock(name, type, size, NULL);
    if (uid < 0) { fprintf(stderr, "MOVIE AVC alloc %s size=%u rc=%08X\n", name, size, (unsigned)uid); return NULL; }
    void *p = NULL;
    if (sceKernelGetMemBlockBase(uid, &p) < 0) return NULL;
    return p;
}

static void picture_init(SceAvcdecPicture *pic, uint8_t *buf) {
    memset(pic, 0, sizeof *pic);
    pic->size = sizeof *pic;
    pic->frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
    pic->frame.framePitch = AVC_W; pic->frame.frameWidth = AVC_W; pic->frame.frameHeight = AVC_H;
    pic->frame.opt.rgba.alpha = 0xFF;
    pic->frame.pPicture[0] = buf;
}

/* ---- hd1/hd2 (2026-11-29): a movie's larger picture (the PS2 version's, made from the player's PS2 image) ----------
 * ux0:data/sho_native/movies_hd/NAME.h264 (NAME = the PMF's name without .PMF): H.264 Annex B, 960 x 544, one access unit
 * delimiter per picture, exactly as many pictures as the PMF, in display order (no B pictures, pic_order_cnt_type 2).
 * hd2: the device takes one decoder stream only (hd1: numOfStreams 2 -> sceVideodecInitLibrary 80620802, every movie
 * black). So the one decoder is made at 960 x 544 for a movie that has the file and decodes the HD stream in place of
 * the PMF's (the PMF's AUs are still taken from the game's ring in step, one for one, and dropped). Each HD picture is
 * kept (HD ring) and its half-size copy is what the game gets as its 480 x 272 picture; when the driver puts that
 * picture on the screen (vrw_screen_picture) the hook finds which one it is by a hash of its pixels and gives the HD
 * picture. A miss draws the game's picture. Without the file (every movie but the converted ones) all is as before.
 * hd3: hd2 copied each 2 MB picture out of the decoder's uncached memory (~37 ms: the 0.5 MB PMF picture's copy took
 * 9.2 ms, hd2 log copy_avg_us=9168), so the video fell behind the sound, the game skipped every picture and the screen
 * stayed on the first one. Now the decoder writes each HD picture into a ring slot the GPU reads directly (mapped to
 * GXM, no copy); the game's picture is every 2nd pixel of every 2nd row read from it; the decoder stays at most 2
 * pictures ahead of the game's take, so a slot is written again only 8 pictures later (taken and drawn by then). */
#define HD_W 960u
#define HD_H 544u
#define HD_BYTES (HD_W * HD_H * 4u)
#define HN 8u                        /* HD pictures kept at most: the decoder's output ring, uncached, GPU-mapped (hd3)
                                      * hd4: one 2 MB block a slot (hd3b: one 16 MB block was refused, rc 80024302,
                                      * with 27 MB free: no single piece that large); at least HN_MIN of them */
#define HN_MIN 5u
/* hd3: finished pictures the game has not taken yet, at most (hd4: 1 with fewer than 8 slots: a slot is written again
 * only hd_n - ahead pictures after the game took it) */
static unsigned hd_n;
static unsigned hd_ahead(void) { return hd_n >= HN ? 2u : 1u; }
#define HD_RD (512u * 1024u)         /* file read buffer */
#define HT 16u                       /* hashes of the pictures the game took */
static int hd_present;                /* the movies_hd folder exists (read at the library's init) */
static int hd_mem;                    /* worker: 0 not made, 1 ready, -1 failed */
static int cur_hd;                    /* worker: the decoder is made at 960 x 544 */
static uint8_t *hd_slot[HN], *hd_rd;   /* hd_n slots held (HN_MIN..HN) */
static uint32_t hd_tag[HN];           /* picture index + 1 held in each slot (0 = none); under mtx */
static SceUID hd_fd = -1;
static unsigned hd_rd_len, hd_rd_eof, hd_out, hd_on;
static char hd_pending[64], hd_name[64];   /* the game thread sets pending; avc_drop hands it to the worker (under mtx) */
static uint64_t hd_decoded, hd_outputs, hd_errors, hd_hits, hd_miss_hash, hd_miss_slot, hd_scale_us;

static int hd_dir_present(void) {
    SceIoStat st;
    return sceIoGetstat("ux0:data/sho_native/movies_hd", &st) >= 0;
}
static int hd_alloc(void) {           /* worker: the HD output picture, the ring and the read buffer, once */
    if (hd_mem) return hd_mem;
    hd_mem = -1;
    const unsigned bytes = (HD_BYTES + 0xFFFFFu) & ~0xFFFFFu;
    hd_rd = malloc(HD_RD);
    if (!hd_rd) { fprintf(stderr, "MOVIE HD memory refused (read buffer)\n"); return hd_mem; }
    for (hd_n = 0; hd_n < HN; hd_n++) {
        uint8_t *q = alloc_block("sho_hd_slot", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, bytes);
        if (!q) break;
        const int m = sceGxmMapMemory(q, bytes, SCE_GXM_MEMORY_ATTRIB_READ);   /* hd3: the driver draws from it */
        if (m < 0) { fprintf(stderr, "MOVIE HD gxm map rc=%08X\n", (unsigned)m); break; }
        hd_slot[hd_n] = q;
    }
    if (hd_n < HN_MIN) { fprintf(stderr, "MOVIE HD memory refused slots=%u\n", hd_n); return hd_mem; }   /* kept: tried once */
    hd_mem = 1;
    fprintf(stderr, "MOVIE HD memory slots=%u ahead=%u\n", hd_n, hd_ahead());
    return hd_mem;
}
/* worker, at a movie switch (no lock held): close the old file, open this movie's (hd_fd >= 0 = an HD movie) */
static void hd_switch(const char *name) {
    if (hd_fd >= 0) { sceIoClose(hd_fd); hd_fd = -1; }
    hd_rd_len = 0; hd_rd_eof = 0; hd_out = 0;
    if (!name[0] || !hd_present) return;
    char path[128]; unsigned n = 0;
    while (name[n] && name[n] != '.' && n < 60u) n++;
    snprintf(path, sizeof path, "ux0:data/sho_native/movies_hd/%.*s.h264", (int)n, name);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    /* hd9: only the English HD file ships. A language version (SCENE01FRE/GER/ITA/SPA) has the same
     * pictures and count except a few title cards, so it plays the English HD picture under its own sound */
    static const char *const lang[] = { "FRE", "GER", "ITA", "SPA" };
    for (unsigned k = 0; fd < 0 && n > 3u && k < 4u; k++)
        if (!strncmp(name + n - 3u, lang[k], 3)) {
            snprintf(path, sizeof path, "ux0:data/sho_native/movies_hd/%.*s.h264", (int)(n - 3u), name);
            fd = sceIoOpen(path, SCE_O_RDONLY, 0);
        }
    if (fd < 0) return;
    if (hd_alloc() != 1) { sceIoClose(fd); return; }
    hd_fd = fd;
    fprintf(stderr, "MOVIE HD open %s\n", path);
}
/* worker: the next AU of the HD file into out (its length, 0 = none left) */
static unsigned hd_next_au(uint8_t *out) {
    if (hd_fd < 0) return 0;
    for (;;) {
        for (unsigned k = 4; k + 4 <= hd_rd_len; k++)   /* the next delimiter after the one at the start */
            if (hd_rd[k] == 0 && hd_rd[k + 1] == 0 && hd_rd[k + 2] == 1 && (hd_rd[k + 3] & 31u) == 9u) {
                const unsigned n = hd_rd[k - 1] == 0 ? k - 1 : k;
                if (n > AU_SLOT) { hd_errors++; return 0; }
                memcpy(out, hd_rd, n); memmove(hd_rd, hd_rd + n, hd_rd_len - n); hd_rd_len -= n;
                return n;
            }
        if (hd_rd_eof || hd_rd_len == HD_RD) {          /* the last AU: the rest */
            const unsigned n = hd_rd_len;
            if (!n || n > AU_SLOT) return 0;
            memcpy(out, hd_rd, n); hd_rd_len = 0;
            return n;
        }
        const int r = sceIoRead(hd_fd, hd_rd + hd_rd_len, HD_RD - hd_rd_len);
        if (r <= 0) hd_rd_eof = 1; else hd_rd_len += (unsigned)r;
    }
}
/* hd5: the game's 480 x 272 picture of an HD movie is black with the picture's number in its first pixels (MAGIC, n,
 * ~n): the driver reads the number back where the game puts the picture on the screen and draws HD picture n. hd4 read
 * a half-size copy out of the decoder's uncached slot (130 000 single reads a picture) and the game's movie frame took
 * 30-90 ms (08887584/iMsgRenderScene): the video fell behind the sound and the game skipped its pictures. The game only
 * copies and shows this picture (08887F10 / 08887F40), it never looks at it. */
#define HD_MAGIC 0xFF5A4448u
static uint64_t hd_decode_us, hd_last_log;
static void hd_publish(uint8_t *to) {
    const unsigned slot = hd_out % hd_n;
    uint32_t *o = (uint32_t *)(void *)to;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    for (unsigned i = 0; i < AVC_W * AVC_H; i++) o[i] = 0xFF000000u;
    o[0] = HD_MAGIC; o[1] = 0xFF000000u | (hd_out & 0xFFFFFFu); o[2] = 0xFF000000u | (~hd_out & 0xFFFFFFu);
    hd_scale_us += sceKernelGetProcessTimeWide() - t0;
    lock(); hd_tag[slot] = hd_out + 1u; unlock();
    hd_out++; hd_outputs++;
    if (hd_outputs - hd_last_log >= 60u) {   /* hd5: every 60 pictures (hd4 logged every 300 and the movie was skipped at 120) */
        hd_last_log = hd_outputs;
        fprintf(stderr, "MOVIE HD60 out=%llu decoded=%llu decode_avg_us=%llu fill_avg_us=%llu hits=%llu miss_mark=%llu miss_slot=%llu errors=%llu pq=%u aq=%u\n",
            (unsigned long long)hd_outputs, (unsigned long long)hd_decoded, (unsigned long long)(hd_decoded ? hd_decode_us / hd_decoded : 0),
            (unsigned long long)(hd_outputs ? hd_scale_us / hd_outputs : 0), (unsigned long long)hd_hits, (unsigned long long)hd_miss_hash,
            (unsigned long long)hd_miss_slot, (unsigned long long)hd_errors, pq_n, aq_n);
    }
}
/* the driver's hook (vrw_draw.c, game thread): the HD picture whose number the game's picture carries */
static int hd_hook(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t stride, const uint8_t **texels, uint32_t *ow, uint32_t *oh) {
    (void)stride;
    if (!hd_on || hd_mem != 1 || w != AVC_W || h != AVC_H) return 0;
    uint32_t px[3]; memcpy(px, rgba, sizeof px);
    if (px[0] != HD_MAGIC || ((px[1] ^ px[2]) & 0xFFFFFFu) != 0xFFFFFFu) { hd_miss_hash++; return 0; }
    const unsigned low = px[1] & 0xFFFFFFu;
    lock();
    const unsigned index = (hd_out & ~0xFFFFFFu) | low;   /* 24 bits: 4846 pictures fit many times */
    unsigned slot = index % hd_n;
    int got = hd_tag[slot] == index + 1u;
    if (!got) {   /* hd7: the picture's slot was written again (6 slots): the nearest picture still held, never black
                   * (hd6: 31 misses a movie drew the game's black marker picture) */
        unsigned best = 0xFFFFFFFFu;
        for (unsigned k = 0; k < hd_n; k++) if (hd_tag[k]) {
            const unsigned t = hd_tag[k] - 1u, d = t > index ? t - index : index - t;
            if (d < best) { best = d; slot = k; }
        }
        got = best != 0xFFFFFFFFu;
        hd_miss_slot++;
    }
    unlock();
    if (!got) return 0;
    hd_hits++; *texels = hd_slot[slot]; *ow = HD_W; *oh = HD_H;
    return 1;
}
/* game thread, when the game opens a movie (before the open's reset): the movie whose HD file to look for */
void sho_avc_hd_select(const char *name) {
    unsigned n = 0;
    while (name && name[n] && n + 1u < sizeof hd_pending) { hd_pending[n] = name[n]; n++; }
    hd_pending[n] = 0;
}

static int avc_init(void) {
    /* vrw267: sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC) = 805A1000 on the device; the library is imported by
     * the eboot and sceVideodecInitLibrary = 0 without it. The AvPlayer module + retry stays as the fallback. */
    int rc = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
    fprintf(stderr, "MOVIE AVC module AVCDEC rc=%08X\n", (unsigned)rc);
    SceVideodecQueryInitInfoHwAvcdec init;
    memset(&init, 0, sizeof init);
    hd_present = hd_dir_present();   /* hd2: the library's limits must cover the 960 x 544 decoder; one stream */
    init.size = sizeof init; init.horizontal = hd_present ? HD_W : AVC_W; init.vertical = hd_present ? HD_H : AVC_H;
    init.numOfRefFrames = 2; init.numOfStreams = 1;
    rc = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
    fprintf(stderr, "MOVIE AVC init_library rc=%08X hd_dir=%d\n", (unsigned)rc, hd_present);
    if (rc < 0) {
        const int m = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        rc = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
        fprintf(stderr, "MOVIE AVC module AVPLAYER rc=%08X init_library rc=%08X\n", (unsigned)m, (unsigned)rc);
        if (rc < 0 && hd_present) {                     /* hd2: never lose the movies for the HD ones */
            hd_present = 0; init.horizontal = AVC_W; init.vertical = AVC_H;
            rc = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
            fprintf(stderr, "MOVIE AVC init_library 480x272 rc=%08X (HD off)\n", (unsigned)rc);
        }
        if (rc < 0) return -1;
    }
    SceAvcdecDecoderInfo info;
    memset(&info, 0, sizeof info);
    SceAvcdecQueryDecoderInfo big = { hd_present ? HD_W : AVC_W, hd_present ? HD_H : AVC_H, 2 };   /* frame memory for the larger */
    rc = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &big, &info);
    if (rc < 0) { fprintf(stderr, "MOVIE AVC query rc=%08X\n", (unsigned)rc); return -1; }
    memset(&decoder, 0, sizeof decoder);
    decoder.frameBuf.size = (info.frameMemSize + 0xFFFFFu) & ~0xFFFFFu;
    decoder.frameBuf.pBuf = alloc_block("sho_avc_frames", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, info.frameMemSize);
    uint8_t *io = alloc_block("sho_avc_io", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, NC_OUT * PICTURE_BYTES + AU_SLOT);
    uint8_t *ring = alloc_block("sho_avc_pics", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, PQ * PICTURE_BYTES);
    if (!decoder.frameBuf.pBuf || !io || !ring) return -1;
    au_buf = io;                                      /* the AU first, at the block's start (as aligned as it gets) */
    for (unsigned i = 0; i < NC_OUT; i++) nc_pics[i] = io + AU_SLOT + i * PICTURE_BYTES;
    for (unsigned i = 0; i < PQ; i++) pics[i] = ring + i * PICTURE_BYTES;
    query.horizontal = AVC_W; query.vertical = AVC_H; cur_hd = 0;
    rc = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &decoder, &query);
    if (rc < 0) { fprintf(stderr, "MOVIE AVC create rc=%08X\n", (unsigned)rc); return -1; }
    fprintf(stderr, "MOVIE AVC ready frame_mem=%u decoder=%08X worker=2 hd_dir=%d\n", (unsigned)info.frameMemSize, (unsigned)decoder.handle, hd_present);
    return 1;
}

/* One AU to the decoder; the pictures it gives back land in the uncached output pictures (hd2: or in the HD output
 * picture, at 960 x 544). Worker thread only. */
static int decode_into(const uint8_t *bytes, unsigned n, unsigned outs, unsigned *returned) {
    SceAvcdecAu au;
    memset(&au, 0, sizeof au);
    au.pts.upper = au.pts.lower = au.dts.upper = au.dts.lower = 0xFFFFFFFFu;
    au.es.pBuf = (void *)bytes; au.es.size = n;
    SceAvcdecPicture pic[NC_OUT];
    SceAvcdecPicture *list[NC_OUT];
    for (unsigned i = 0; i < outs; i++) {
        picture_init(&pic[i], cur_hd ? hd_slot[hd_out % hd_n] : nc_pics[i]);   /* hd3: straight into its slot */
        if (cur_hd) { pic[i].frame.framePitch = HD_W; pic[i].frame.frameWidth = HD_W; pic[i].frame.frameHeight = HD_H; }
        list[i] = &pic[i];
    }
    SceAvcdecArrayPicture array = { 0, outs, list };
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const int rc = sceAvcdecDecode(&decoder, &au, &array);
    decode_us += sceKernelGetProcessTimeWide() - t0;
    if (cur_hd) hd_decode_us += sceKernelGetProcessTimeWide() - t0;
    decoded++;
    *returned = rc < 0 ? 0u : array.numOfOutput;
    if (*returned > outs) *returned = outs;
    if (rc < 0 && errors++ < 16) fprintf(stderr, "MOVIE AVC decode rc=%08X au=%llu bytes=%u hd=%d\n", (unsigned)rc, (unsigned long long)decoded, n, cur_hd);
    return rc;
}

/* worker: Delete + Create, at the size this movie needs (hd2); 0 = ready */
static int remake_decoder(int want_hd) {
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    sceAvcdecDeleteDecoder(&decoder);
    decoder.handle = 0;
    query.horizontal = want_hd ? HD_W : AVC_W; query.vertical = want_hd ? HD_H : AVC_H;
    int c = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &decoder, &query);
    if (c < 0 && want_hd) {                            /* hd2: the HD decoder refused: this movie as before */
        fprintf(stderr, "MOVIE HD create rc=%08X: the PMF picture\n", (unsigned)c);
        if (hd_fd >= 0) { sceIoClose(hd_fd); hd_fd = -1; }
        want_hd = 0; query.horizontal = AVC_W; query.vertical = AVC_H;
        c = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &decoder, &query);
    }
    cur_hd = want_hd && c >= 0;
    const uint64_t us = sceKernelGetProcessTimeWide() - t0;
    recreated++; recreate_us += us; last_remake_ms = (unsigned)(us / 1000u);
    if (c < 0) fprintf(stderr, "MOVIE AVC recreate rc=%08X\n", (unsigned)c);
    return c;
}

static int worker(SceSize args, void *argp) {
    (void)args; (void)argp;
    sho_thread183_bind("sho_avc", SCE_KERNEL_CPU_MASK_USER_2, 1);
    state = avc_init();
    unsigned my_gen = 0;
    for (;;) {
        lock();
        if (my_gen != gen) {                               /* a new movie: the decoder's leftovers are the old one's */
            char name[64]; memcpy(name, hd_name, sizeof name);
            const unsigned dirty = in_decoder || need_remake;
            my_gen = gen; in_decoder = 0; need_remake = 0;
            worker_busy = 1; unlock();
            hd_switch(name);                                   /* hd2: this movie's HD file, if any */
            const int want_hd = hd_fd >= 0;
            /* The device refuses the end-of-stream NAL (vrw271: rc=80620002), so pictures still inside belong to
             * the old movie: Delete + Create (50-64 ms) here, off the game thread. An empty decoder of the right
             * size is kept. */
            if (state == 1 && (dirty || want_hd != cur_hd) && remake_decoder(want_hd) < 0) state = -1;
            if (state == 1 && want_hd && !cur_hd) hd_switch("");   /* refused: no HD for this movie */
            lock(); worker_busy = 0; unlock();
            continue;
        }
        /* An AU to decode, with room for what it may give back. */
        if (state == 1 && aq_n && pq_n < (cur_hd ? hd_ahead() : PQ)) {
            const unsigned slot = aq_head, first = (pq_head + pq_n) % PQ;
            unsigned n = aq_bytes[slot];
            unsigned outs = PQ - pq_n; if (outs > NC_OUT) outs = NC_OUT;
            if (!cur_hd) memcpy(au_buf, au_mem + slot * AU_SLOT, n);   /* under the lock: a new movie may refill the slot */
            worker_busy = 1; unlock();
            if (cur_hd) {                                  /* hd2: the HD AU in place of the PMF's */
                n = hd_next_au(au_buf); if (n) hd_decoded++;
                lock(); hd_tag[hd_out % hd_n] = 0; unlock();   /* hd3: the slot it may write into is no longer given out */
            }
            unsigned returned = 0;
            int rc = -1;
            if (n) rc = decode_into(au_buf, n, outs, &returned);
            if (rc < 0) need_remake = 1;                  /* a refused AU: a fresh decoder for the next movie */
            const uint64_t c0 = sceKernelGetProcessTimeWide();
            if (cur_hd) { if (returned) hd_publish(pics[first]); }
            else for (unsigned i = 0; i < returned; i++) memcpy(pics[(first + i) % PQ], nc_pics[i], PICTURE_BYTES);
            copy_us += sceKernelGetProcessTimeWide() - c0;
            lock();
            worker_busy = 0;
            if (my_gen == gen) {                           /* still the same movie: publish (a new one cleared the queues) */
                aq_head = (aq_head + 1u) % AQ; aq_n--;
                if (rc >= 0) in_decoder++;
                in_decoder = in_decoder > returned ? in_decoder - returned : 0u;
                if (in_decoder > held_max) held_max = in_decoder;
                if (returned && !first_out_us) first_out_us = sceKernelGetProcessTimeWide();
                pq_n += returned; outputs += returned;
            }
            unlock();
            continue;
        }
        if (state != 1 && aq_n) { aq_head = (aq_head + aq_n) % AQ; aq_n = 0; }   /* no decoder: AUs are dropped */
        unlock();
        sceKernelWaitSema(wake, 1, NULL);
    }
    return 0;
}

static int worker_start(void);
void sho_avc_boot(void) { (void)worker_start(); }   /* sceMpegInit: decoder ready before the first movie */
static int worker_start(void) {
    if (worker_up) return worker_up;
    worker_up = -1;
    mtx = sceKernelCreateMutex("sho_avc_queues", 0, 0, NULL);
    wake = sceKernelCreateSema("sho_avc_wake", 0, 0, 1 << 20, NULL);
    au_mem = malloc(AQ * AU_SLOT);
    if (mtx < 0 || wake < 0 || !au_mem) { fprintf(stderr, "MOVIE AVC worker resources mtx=%08X sema=%08X\n", (unsigned)mtx, (unsigned)wake); return worker_up; }
    vrw_picture_hd = hd_hook;                              /* hd1 */
    const SceUID tid = sho_thread183_create("sho_avc", worker, 0x10000100, 0x4000, SCE_KERNEL_CPU_MASK_USER_2);
    if (tid < 0) return worker_up;
    sceKernelStartThread(tid, 0, NULL);
    worker_up = 1;
    return worker_up;
}
static void poke(void) { if (worker_up == 1) sceKernelSignalSema(wake, 1); }

/* A new movie (or the loop of one): the queues and finished pictures belong to the old one; the worker makes
 * the decoder new in the background. Called when the game opens and deletes a movie. */
static void avc_drop(void) {
    if (worker_up != 1) return;
    lock();
    gen++; aq_head = (aq_head + aq_n) % AQ; aq_n = 0; pq_head = pq_n = 0;
    memcpy(hd_name, hd_pending, sizeof hd_name); hd_pending[0] = 0;   /* hd1: a delete (no pending name) ends the HD twin */
    hd_on = hd_present && hd_name[0];
    for (unsigned i = 0; i < HN; i++) hd_tag[i] = 0;
    gen_us = sceKernelGetProcessTimeWide(); first_out_us = 0; held_max = 0;
    unlock();
    g_frames = 0; au_queued = pictures_taken = movie_waits = 0; movie_wait_us = 0;
    poke();
}

/* Demux ring packets into the AU queue (game thread). The stream's last AU has no next delimiter: it is the rest
 * of the buffer once the ring is empty and all but it were queued (frames = the movie's picture count). */
static void top_up(unsigned frames) {
    if (worker_up != 1 || !frames) return;
    g_frames = frames;
    unsigned added = 0;
    for (;;) {
        lock(); const unsigned room = AQ - aq_n, tail = (aq_head + aq_n) % AQ; unlock();
        if (!room || au_queued >= frames) break;
        unsigned n = 0;
        if (next_au()) n = sho_avc_take_au(au_mem + tail * AU_SLOT, AU_SLOT, 0);
        else if (pull_fn && pull_fn()) continue;
        else if (au_queued + 1u >= frames && es_len) n = sho_avc_take_au(au_mem + tail * AU_SLOT, AU_SLOT, 1);
        else break;
        au_queued++;
        if (!n) { dropped_au++; continue; }                /* larger than a slot: skipped (counted) */
        lock(); aq_bytes[tail] = n; aq_n++; unlock();
        added++;
    }
    if (added) poke();
}

void sho_avc_prefetch(unsigned frames) { top_up(frames); }

/* vrw277: may sceMpegGetAvcAu take more ring packets while it waits for a picture? Only while the AU queue has room.
 * The game (REA 08888d8c) puts and asks again in one tick while the video has no AU, and takes "whole file put and
 * ring empty" as the movie's end: draining the ring past the queue ended KONAMI after its first picture once the
 * disc reads were fast (vrw276; offline: GAME_ENDS_MOVIE at frame 0-1). The packets now wait in the ring, as the
 * PSP keeps them until their AU is taken. Without the decoder thread the old demux path takes them as before. */
int sho_avc_wants_packets(void) {
    if (worker_up != 1) return 1;
    lock(); const unsigned room = AQ - aq_n; unlock();
    return room && au_queued < g_frames;
}

/* sceMpegGetAvcAu's answer: ready when a finished picture is there, or (after the first picture) when nothing more
 * will come (the pictures the decoder keeps at a movie's end; sceMpegAvcDecode then repeats the last one). Before a
 * movie's first picture it waits for it at most FIRST_WAIT_US, once per game frame. */
int sho_avc_ready(unsigned frames) {
    if (worker_start() != 1) return sho_avc_au_ready(frames && es_len);
    top_up(frames);
    lock();
    unsigned have = pq_n;
    const unsigned fed_all = au_queued >= g_frames && !aq_n && !worker_busy;
    const unsigned coming = aq_n || in_decoder || worker_busy;
    unlock();
    if (have || (pictures_taken && (fed_all || !coming))) return 1;
    if (pictures_taken || !coming || state < 0) return state < 0 ? (au_queued > pictures_taken) : 0;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    if (t0 - last_wait_end_us < 15000u) return 0;     /* this game frame already waited */
    while (sceKernelGetProcessTimeWide() - t0 < FIRST_WAIT_US) {
        sceKernelDelayThread(500);
        lock(); have = pq_n; unlock();
        if (have) break;
    }
    last_wait_end_us = sceKernelGetProcessTimeWide();
    const uint64_t us = last_wait_end_us - t0;
    ready_waits++; ready_wait_us += us; if (us > max_wait_us) max_wait_us = us;
    movie_waits++; movie_wait_us += us;
    return have != 0;
}

/* The next finished picture into rgba (480x272). 1 = a picture; 0 = none (the game keeps its last picture);
 * <0 = no picture yet in this movie: black (never the game's old buffer). */
static int black(uint32_t *rgba, int code) {
    for (unsigned i = 0; i < AVC_W * AVC_H; i++) rgba[i] = 0xFF000000u;
    return code;
}
int sho_avc_decode(uint32_t *rgba, unsigned frames) {
    if (worker_start() != 1 || state < 0) {
        static uint8_t skip[AU_SLOT];
        if (next_au()) (void)sho_avc_take_au(skip, AU_SLOT, 0);
        return black(rgba, -1);
    }
    lock(); const unsigned have = pq_n, slot = pq_head; unlock();
    int r;
    if (have) {
        memcpy(rgba, pics[slot], PICTURE_BYTES);
        lock(); pq_head = (pq_head + 1u) % PQ; pq_n--; unlock();
        if (!pictures_taken && first_logs++ < 24) {
            const uint64_t now = sceKernelGetProcessTimeWide();
            lock(); const uint64_t g = gen_us, f = first_out_us; const unsigned h = held_max, rm = last_remake_ms; unlock();
            fprintf(stderr, "MOVIE AVC first_picture open_to_ready_ms=%llu open_to_shown_ms=%llu waits=%u wait_ms=%llu held_max=%u last_remake_ms=%u\n",
                (unsigned long long)(f > g ? (f - g) / 1000u : 0), (unsigned long long)((now - g) / 1000u), movie_waits,
                (unsigned long long)(movie_wait_us / 1000u), h, rm);
        }
        pictures_taken++; taken++;
        r = 1;
    } else r = pictures_taken ? 0 : black(rgba, -2);
    top_up(frames);
    poke();
    if (taken && taken % 300u == 0 && r == 1) {
        uint64_t p, v, b, d; sho_avc_stats(&p, &v, &b, &d);
        fprintf(stderr, "MOVIE AVC frames=%llu outputs=%llu errors=%llu decode_avg_us=%llu copy_avg_us=%llu recreated=%llu recreate_avg_us=%llu ready_waits=%llu wait_avg_us=%llu wait_max_us=%llu dropped_au=%llu packets=%llu video_bytes=%llu bad_packets=%llu dropped=%llu worker=2\n",
            (unsigned long long)decoded, (unsigned long long)outputs, (unsigned long long)errors,
            (unsigned long long)(decoded ? decode_us / decoded : 0), (unsigned long long)(outputs ? copy_us / outputs : 0),
            (unsigned long long)recreated, (unsigned long long)(recreated ? recreate_us / recreated : 0),
            (unsigned long long)ready_waits, (unsigned long long)(ready_waits ? ready_wait_us / ready_waits : 0),
            (unsigned long long)max_wait_us, (unsigned long long)dropped_au,
            (unsigned long long)p, (unsigned long long)v, (unsigned long long)b, (unsigned long long)d);
        if (hd_on) { uint32_t dr = 0, ms = 0; vrw_picture_hd_counts(&dr, &ms);
            fprintf(stderr, "MOVIE HD decoded=%llu outputs=%llu errors=%llu scale_avg_us=%llu hits=%llu miss_hash=%llu miss_slot=%llu drawn=%u missed=%u\n",
                (unsigned long long)hd_decoded, (unsigned long long)hd_outputs, (unsigned long long)hd_errors,
                (unsigned long long)(hd_outputs ? hd_scale_us / hd_outputs : 0), (unsigned long long)hd_hits,
                (unsigned long long)hd_miss_hash, (unsigned long long)hd_miss_slot, (unsigned)dr, (unsigned)ms); }
    }
    return r;
}
#endif
