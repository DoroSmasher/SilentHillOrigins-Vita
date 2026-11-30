/* vrw282 (size step 3): the movie sound decoded on the Vita from the game's own stream (replaces movies/NN.pcm,
 * 400 MB in the package).
 *
 * The game reads its PMF into the sceMpeg ring itself; movie_avc.c walks each ring pack and hands the audio PES
 * (stream 0xBD) payload here. After a 4-byte private header the payload is the ATRAC3plus stream: frames of an
 * 8-byte header (0F D0, block size code) and a block (744 bytes in every PMF of the USA image), 2048 stereo samples
 * each, the same unit as one 8192-byte block of the old PCM files. A frame is decoded by FFmpeg 7.1's ATRAC3plus
 * decoder (third_party/ffmpeg_atrac, LGPL 2.1, unmodified) into 16-bit stereo as FFmpeg converts it.
 *
 * Offline (builder/atrac3p_movie_test.c): all 29 PMFs with sound, the frame count of each equals the movie table's,
 * every sample within 1 LSB of the shipped PCM (KONAMI, CLIMAX bit-exact).
 *
 * Fed from the game's threads (sceMpegGetAvcAu / sceMpegGetAtracAu pulls), decoded by the movie's sound thread:
 * the buffer is behind a mutex. Nothing of the game is stored. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include "third_party/ffmpeg_atrac/sho_ffshim.h"

extern const FFCodec ff_atrac3p_decoder;

#define AT3P_ES_CAP (64u * 1024u)
#define AT3P_SAMPLES 2048

static uint8_t *a_es;                  /* the movie's ATRAC3plus stream, frames from a_head */
static unsigned a_head, a_len;     /* a_len counts from 0; a_head = first unread byte */
static SceUID a_mtx = -1;
static AVCodecContext a_codec;
static unsigned a_block;               /* the decoder's block size (0 = not set up for this movie) */
static float a_plane[2][AT3P_SAMPLES];
static uint64_t stat_frames, stat_us, stat_max_us, stat_dropped, stat_bad;
static unsigned movies_logged;

static void a_lock(void) {
    if (a_mtx < 0) a_mtx = sceKernelCreateMutex("sho_at3p", 0, 0, NULL);
    if (a_mtx >= 0) sceKernelLockMutex(a_mtx, 1, NULL);
}
static void a_unlock(void) { if (a_mtx >= 0) sceKernelUnlockMutex(a_mtx, 1); }

static void a_report(const char *why) {
    if (!stat_frames && !stat_bad) return;
    if (movies_logged++ < 64)
        fprintf(stderr, "MOVIE AT3P %s frames=%llu avg_us=%llu max_us=%llu dropped_bytes=%llu bad=%llu\n", why,
                (unsigned long long)stat_frames, (unsigned long long)(stat_frames ? stat_us / stat_frames : 0),
                (unsigned long long)stat_max_us, (unsigned long long)stat_dropped, (unsigned long long)stat_bad);
    stat_frames = stat_us = stat_max_us = stat_dropped = stat_bad = 0;
}

/* A new movie, a loop back to the stream start, or the movie's end: the buffer and the decoder start over. */
void sho_at3p_reset(void) {
    a_lock();
    a_report("movie");
    a_head = a_len = 0;
    if (a_codec.priv_data) { ff_atrac3p_decoder.close(&a_codec); free(a_codec.priv_data); }
    memset(&a_codec, 0, sizeof a_codec);
    a_block = 0;
    a_unlock();
}

/* One audio PES payload (movie_avc.c, stream 0xBD), the 4-byte private header included. */
void sho_at3p_feed(const uint8_t *payload, unsigned n) {
    if (n <= 4) return;
    payload += 4; n -= 4;
    a_lock();
    if (!a_es) a_es = malloc(AT3P_ES_CAP);
    if (a_es) {
        if (a_head && a_len + n > AT3P_ES_CAP) {        /* move the unread bytes to the front */
            memmove(a_es, a_es + a_head, a_len - a_head); a_len -= a_head; a_head = 0;
        }
        if (a_len + n <= AT3P_ES_CAP) { memcpy(a_es + a_len, payload, n); a_len += n; }
        else stat_dropped += n;
    }
    a_unlock();
}

/* Size of the next whole frame (header + a_block), 0 if not all of it is buffered. Under the lock. */
static unsigned next_frame(void) {
    while (a_len - a_head >= 8u && (a_es[a_head] != 0x0F || a_es[a_head + 1] != 0xD0)) { a_head++; stat_bad++; }
    if (a_len - a_head < 8u) return 0;
    const unsigned b = (((unsigned)a_es[a_head + 2] & 3u) << 8 | a_es[a_head + 3]) * 8u + 8u;
    return a_len - a_head >= 8u + b ? 8u + b : 0;
}

int sho_at3p_ready(void) { a_lock(); const int r = a_es && next_frame() != 0; a_unlock(); return r; }

/* The next frame as 2048 stereo 16-bit samples (8192 bytes). 1 = decoded, 0 = no whole frame buffered, <0 = the
 * frame could not be decoded (out is silence, the frame is used up). */
int sho_at3p_decode(int16_t *out) {
    a_lock();
    const unsigned n = a_es ? next_frame() : 0;
    if (!n) { a_unlock(); return 0; }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const unsigned b = n - 8u;
    int rc = 1;
    if (a_block != b) {
        if (a_codec.priv_data) { ff_atrac3p_decoder.close(&a_codec); free(a_codec.priv_data); }
        memset(&a_codec, 0, sizeof a_codec);
        a_codec.ch_layout.nb_channels = 2; a_codec.codec_id = AV_CODEC_ID_ATRAC3P; a_codec.block_align = (int)b;
        a_codec.priv_data = calloc(1, ff_atrac3p_decoder.priv_data_size);
        a_block = a_codec.priv_data && ff_atrac3p_decoder.init(&a_codec) >= 0 ? b : 0;
    }
    uint8_t *planes[2] = { (uint8_t *)a_plane[0], (uint8_t *)a_plane[1] };
    AVFrame frame = { 0, AT3P_SAMPLES, planes };
    AVPacket pkt = { a_es + a_head + 8u, (int)b };
    int got = 0;
    if (!a_block || ff_atrac3p_decoder.decode(&a_codec, &frame, &got, &pkt) < 0 || !got || frame.nb_samples != AT3P_SAMPLES) {
        memset(out, 0, AT3P_SAMPLES * 4u); stat_bad++; rc = -1;
    } else {
        const int mono = a_codec.ch_layout.nb_channels == 1;
        for (int i = 0; i < AT3P_SAMPLES; i++)
            for (int ch = 0; ch < 2; ch++) {
                long v = lrintf(a_plane[mono ? 0 : ch][i] * 32768.0f);
                out[i * 2 + ch] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
    }
    a_head += n;
    const uint64_t us = sceKernelGetProcessTimeWide() - t0;
    stat_frames++; stat_us += us; if (us > stat_max_us) stat_max_us = us;
    a_unlock();
    return rc;
}

/* sceMpegGetAtracAu (movie-port.c): demux ring packets until one whole frame is buffered; 0 = none (the ring is
 * empty: NO_DATA to the game, as the PSP answers). Guest threads run one at a time, so the movie's sound thread
 * may pull the ring as the game thread does for the picture. */
int sho_at3p_wait(int (*pull)(void)) {
    while (!sho_at3p_ready() && pull && pull()) {}
    return sho_at3p_ready();
}

/* sceMpegAtracDecode (movie-port.c): the next 8192-byte a_block, silence when no frame is there. Always 0. */
int sho_at3p_movie_block(void *out, int (*pull)(void)) {
    (void)sho_at3p_wait(pull);
    if (sho_at3p_decode((int16_t *)out) == 0) memset(out, 0, AT3P_SAMPLES * 4u);
    return 0;
}
