/* vrw274: ATRAC3 music decoded on the Vita from the game's own stream (replaces audio/NNNN.pcm).
 *
 * The game's "ATRAC3 load thread" puts the first 128 KB of a track (RIFF header + data) into its buffer, calls
 * sceAtracSetDataAndGetID and sets an endless loop; when sceAtracGetRemainFrame falls to half, it asks
 * sceAtracGetStreamDataInfo where to read, seeks its file to the offset it is given, reads asynchronously into the
 * pointer it is given and reports the bytes with sceAtracAddStreamData. Every byte the game loads is copied into
 * this track's copy of the file, so decoding never depends on what the game's buffer holds later. The stream
 * accounting (loaded, consumed, remain, stream info) is the one the PCM bridge (audio_hle.c) used with the game.
 *
 * Decoder: FFmpeg's ATRAC3 decoder (third_party/ffmpeg_atrac, LGPL 2.1, files unmodified) through sho_ffshim.
 * PC check (builder/test_atrac3.c): the 107 tracks of the image equal the PCM made by FFmpeg 7.1 within 1 LSB.
 * Loop points lie inside blocks: on a jump the decoder is made new and two blocks before the loop block are decoded
 * and dropped (builder/test_loop.c: equal to a straight decode on all 61 looping tracks). */
#include "atrac_track.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "third_party/ffmpeg_atrac/sho_ffshim.h"

extern const FFCodec ff_atrac3_decoder;

#define ATRAC_ERR_NO_DATA 0x80630023u      /* not enough data loaded yet */
#define ATRAC_ERR_END 0x80630024u          /* all samples decoded */
#define ATRAC_ERR_BAD 0x80630008u
#define PREROLL_BLOCKS 2u

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

static int codec_start(atrac_track *t) {
    AVCodecContext *c = t->codec;
    if (c->priv_data) { ff_atrac3_decoder.close(c); free(c->priv_data); }
    c->priv_data = calloc(1, ff_atrac3_decoder.priv_data_size);
    if (!c->priv_data) return -1;
    t->next_block = 0; t->cached_block = -1;
    return ff_atrac3_decoder.init(c) < 0 ? -1 : 0;
}

int atrac_track_open(atrac_track *t, const uint8_t *first, uint32_t first_bytes) {
    memset(t, 0, sizeof *t);
    t->cached_block = t->next_block = -1;
    if (first_bytes < 12 || memcmp(first, "RIFF", 4) || memcmp(first + 8, "WAVE", 4)) return -1;
    const uint8_t *fmt = NULL, *smpl = NULL; uint32_t fmt_size = 0;
    for (uint32_t pos = 12; pos + 8 <= first_bytes;) {
        const uint32_t size = le32(first + pos + 4);
        if (!memcmp(first + pos, "fmt ", 4) && pos + 8 + size <= first_bytes) { fmt = first + pos + 8; fmt_size = size; }
        if (!memcmp(first + pos, "smpl", 4) && pos + 8 + 52 <= first_bytes) smpl = first + pos + 8;
        if (!memcmp(first + pos, "data", 4)) { t->data_offset = pos + 8; t->data_size = size; break; }
        pos += 8 + size + (size & 1);
    }
    if (!fmt || fmt_size < 18 || le16(fmt) != 0x270 || !t->data_offset) return -1;
    t->channels = le16(fmt + 2); t->block = le16(fmt + 12);
    if (t->channels < 1 || t->channels > 2 || !t->block || le16(fmt + 16) + 18u > fmt_size) return -1;
    t->file_size = le32(first + 4) + 8;
    if (t->file_size < t->data_offset + t->data_size) t->file_size = t->data_offset + t->data_size;
    t->samples = t->data_size / t->block * 1024u;
    if (smpl && le32(smpl + 28)) { t->loop_start = le32(smpl + 44); t->loop_end = le32(smpl + 48); }
    if (t->loop_end >= t->samples || t->loop_start > t->loop_end) t->loop_start = t->loop_end = 0;
    t->file = malloc(t->file_size);
    AVCodecContext *c = calloc(1, sizeof *c);
    uint8_t *extradata = malloc(le16(fmt + 16));
    if (!t->file || !c || !extradata) { free(c); free(extradata); atrac_track_close(t); return -2; }
    memcpy(extradata, fmt + 18, le16(fmt + 16));
    c->ch_layout.nb_channels = (int)t->channels; c->block_align = (int)t->block; c->codec_id = AV_CODEC_ID_ATRAC3;
    c->extradata = extradata; c->extradata_size = (int)le16(fmt + 16);
    t->codec = c;
    if (codec_start(t) < 0) { atrac_track_close(t); return -3; }
    t->capacity = first_bytes;
    t->loaded = first_bytes < t->file_size ? first_bytes : t->file_size;
    memcpy(t->file, first, t->loaded);
    t->consumed = t->data_offset;
    return 0;
}

void atrac_track_close(atrac_track *t) {
    AVCodecContext *c = t->codec;
    if (c) {
        if (c->priv_data) { ff_atrac3_decoder.close(c); free(c->priv_data); }
        free((void *)c->extradata); free(c);
    }
    free(t->file);
    memset(t, 0, sizeof *t);
}

int32_t atrac_track_remain(const atrac_track *t) {
    if (t->loaded >= t->file_size) return -1;
    return t->loaded > t->consumed ? (int32_t)((t->loaded - t->consumed) / t->block) : 0;
}

void atrac_track_stream_info(const atrac_track *t, uint32_t *bytes, uint32_t *file_offset) {
    uint32_t n = t->file_size - t->loaded;
    const uint32_t occupied = t->loaded > t->consumed ? t->loaded - t->consumed : 0;
    const uint32_t available = occupied < t->capacity ? t->capacity - occupied : 0;
    *bytes = n > available ? available : n;
    *file_offset = t->loaded;
}

int atrac_track_add(atrac_track *t, const uint8_t *src, uint32_t n) {
    const uint32_t occupied = t->loaded > t->consumed ? t->loaded - t->consumed : 0;
    const uint32_t free_space = occupied < t->capacity ? t->capacity - occupied : 0;
    if (n > free_space || n > t->file_size - t->loaded) return -1;
    memcpy(t->file + t->loaded, src, n);
    t->loaded += n;
    return 0;
}

/* Decode block b into t->pcm (interleaved s16), from the copy of the file. 0, or -1 if not loaded yet / error. */
static int decode_block(atrac_track *t, uint32_t b) {
    if (t->cached_block == (int32_t)b) return 0;
    if ((uint64_t)t->data_offset + (uint64_t)(b + 1) * t->block > *(volatile uint32_t *)&t->loaded) return -1;
    __sync_synchronize();                                /* the block's bytes were written before `loaded` moved */
    if (t->next_block != (int32_t)b) {               /* a jump (loop): a fresh decoder warmed up on earlier blocks */
        if (codec_start(t) < 0) return -2;
        t->next_block = (int32_t)(b > PREROLL_BLOCKS ? b - PREROLL_BLOCKS : 0);
    }
    AVCodecContext *c = t->codec;
    uint8_t *planes[2] = { (uint8_t *)t->plane[0], (uint8_t *)t->plane[1] };
    while (t->next_block <= (int32_t)b) {
        AVFrame frame = { 0, 1024, planes };
        AVPacket pkt = { t->file + t->data_offset + (uint32_t)t->next_block * t->block, (int)t->block };
        int got = 0;
        if (ff_atrac3_decoder.decode(c, &frame, &got, &pkt) < 0 || !got) { t->next_block = -1; return -2; }
        t->next_block++;
    }
    for (uint32_t i = 0; i < 1024; i++)
        for (uint32_t ch = 0; ch < 2; ch++) {
            long v = lrintf(t->plane[t->channels == 2 ? ch : 0][i] * 32768.0f);
            t->pcm[i * 2 + ch] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    t->cached_block = (int32_t)b;
    return 0;
}

uint32_t atrac_track_decode(atrac_track *t, int16_t *out, uint32_t *samples, uint32_t *end) {
    uint32_t limit = t->samples;
    if (t->loops && t->loop_end) limit = t->loop_end + 1;
    if (t->position >= limit) {
        if (t->loops && t->loop_end) {
            t->position = t->loop_start;
            if (t->loops > 0) --t->loops;
        } else { *samples = 0; *end = 1; return ATRAC_ERR_END; }
    }
    if (atrac_track_remain(t) == 0) return ATRAC_ERR_NO_DATA;
    uint32_t n = limit - t->position; if (n > 1024) n = 1024;
    for (uint32_t done = 0; done < n;) {
        const uint32_t pos = t->position + done, b = pos / 1024u, at = pos % 1024u;
        if (decode_block(t, b) < 0) return t->loaded < t->file_size ? ATRAC_ERR_NO_DATA : ATRAC_ERR_BAD;
        uint32_t take = 1024u - at; if (take > n - done) take = n - done;
        memcpy(out + done * 2, t->pcm + at * 2, take * 4);
        done += take;
    }
    t->position += n; t->consumed += t->block;
    if (t->consumed > t->file_size) t->consumed = t->file_size;
    *samples = n; *end = t->position >= limit && !t->loops;
    return 0;
}

uint32_t atrac_track_append(atrac_track *t, const uint8_t *src, uint32_t n) {
    const uint32_t at = *(volatile uint32_t *)&t->loaded;
    if (!t->file || at >= t->file_size) return 0;
    if (n > t->file_size - at) n = t->file_size - at;
    memcpy(t->file + at, src, n);
    __sync_synchronize();
    *(volatile uint32_t *)&t->loaded = at + n;
    return n;
}

int atrac_track_has_loop(const atrac_track *t) {
    return t->loop_end != 0 && t->loop_start < t->loop_end && t->loop_end < t->samples;
}

uint32_t atrac_track_pull(atrac_track *t, int16_t *out, uint32_t n, int *ended) {
    uint32_t got = 0, jumps = 0;
    const int loop = atrac_track_has_loop(t);
    const uint32_t limit = loop ? t->loop_end + 1u : t->samples;
    while (got < n && !*ended) {
        if (t->position >= limit) {
            if (loop && jumps++ < 2) { t->position = t->loop_start; continue; }
            *ended = 1; break;
        }
        const uint32_t b = t->position / 1024u, at = t->position % 1024u;
        const int r = decode_block(t, b);
        if (r == -1) break;                              /* not loaded yet */
        if (r < 0) { *ended = 1; break; }
        uint32_t k = 1024u - at;
        if (k > n - got) k = n - got;
        if (k > limit - t->position) k = limit - t->position;
        memcpy(out + got * 2, t->pcm + at * 2, k * 4);
        got += k; t->position += k;
    }
    return got;
}
