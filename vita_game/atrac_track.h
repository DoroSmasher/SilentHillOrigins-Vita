/* One streamed ATRAC3 music track, decoded from the bytes the game itself loads (vrw274).
 * Host pointers only (no guest memory): audio_atrac.c maps the game's sceAtrac calls onto it, and
 * builder/test_atrac_stream.c drives it on the PC the way the game's "ATRAC3 load thread" does. */
#ifndef SHO_ATRAC_TRACK_H
#define SHO_ATRAC_TRACK_H
#include <stdint.h>

typedef struct atrac_track {
    uint8_t *file;                     /* the whole RIFF file, filled as the game loads it */
    uint32_t file_size, data_offset, data_size, block, channels, samples, loop_start, loop_end;
    uint32_t capacity, loaded, consumed, position;    /* the game's buffer size; bytes loaded; the same accounting
                                                         the PCM bridge used (consumed grows a block per decode) */
    int loops;
    void *codec;                       /* FFmpeg ATRAC3 decoder state */
    int32_t cached_block, next_block;  /* block in pcm[], the block the decoder expects next (-1 = none) */
    float plane[2][1024];              /* the decoder's output (per track: tracks may decode on different threads) */
    int16_t pcm[1024 * 2];
} atrac_track;

/* first = the game's buffer at sceAtracSetDataAndGetID (header + first data), first_bytes of it valid */
int atrac_track_open(atrac_track *t, const uint8_t *first, uint32_t first_bytes);
void atrac_track_close(atrac_track *t);
/* sceAtracGetStreamDataInfo: bytes the game may load now and the file offset to load them from */
void atrac_track_stream_info(const atrac_track *t, uint32_t *bytes, uint32_t *file_offset);
/* sceAtracAddStreamData: the game loaded n bytes (at the offset stream_info named) into src */
int atrac_track_add(atrac_track *t, const uint8_t *src, uint32_t n);
/* sceAtracGetRemainFrame */
int32_t atrac_track_remain(const atrac_track *t);
/* sceAtracDecodeData: up to 1024 stereo samples into out; *samples, *end. Returns 0 or the sceAtrac error. */
uint32_t atrac_track_decode(atrac_track *t, int16_t *out, uint32_t *samples, uint32_t *end);
/* vrw275, sound309.c (the native sound engine): the bytes come from the player's image or the game's IStream.
 * append: n more bytes of the file (any thread; the decoding thread sees them once `loaded` moves).
 * pull: n stereo samples from t->position with sound309's loop rule (loop_end+1 -> loop_start, at most two jumps
 * per call); fewer when the next block has not been loaded yet (a stall, not the end); *ended at the end of a
 * track without a loop or on a decode error. */
uint32_t atrac_track_append(atrac_track *t, const uint8_t *src, uint32_t n);
uint32_t atrac_track_pull(atrac_track *t, int16_t *out, uint32_t n, int *ended);
int atrac_track_has_loop(const atrac_track *t);
#endif
