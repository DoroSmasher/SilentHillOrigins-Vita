/* vrw274: the game's sceAtrac3plus calls (music) on atrac_track.c: the ATRAC3 bytes the game loads from the player's
 * image are decoded on the Vita. Replaces the PCM bridge (audio_hle.c + audio/NNNN.pcm, 1.59 GB in the package).
 * Same NIDs and the same stream accounting as the PCM bridge; the track's header, loop points and length come from
 * the RIFF header in the game's buffer (no table). */
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include "atrac_track.h"
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
static uint64_t now_us(void) { return sceKernelGetProcessTimeWide(); }
#else
#include <time.h>
static uint64_t now_us(void) { return (uint64_t)clock() * 1000000u / CLOCKS_PER_SEC; }
#endif

#define TRACKS 6u
static atrac_track tracks[TRACKS];
static uint32_t guest_buffer[TRACKS], used[TRACKS];
static uint64_t decoded_samples, decode_calls, decode_us, decode_max_us, errors;
uint64_t origins_audio_samples(void) { return decoded_samples; }

static atrac_track *current(uint32_t *id_out) {
    const uint32_t id = psp_arg(0);
    if (id >= TRACKS || !used[id]) return NULL;
    if (id_out) *id_out = id;
    return &tracks[id];
}

static void set_data(void) {
    const uint32_t buffer = psp_arg(0), size = psp_arg(1);
    const uint8_t *p = size >= 256 ? psp_mem_ptr(buffer, size) : NULL;
    if (!p) { psp_ret(0x80630008u); return; }
    for (uint32_t id = 0; id < TRACKS; id++) {
        if (used[id]) continue;
        const int rc = atrac_track_open(&tracks[id], p, size);
        if (rc) {
            fprintf(stderr, "ATRAC open failed rc=%d buffer=%08X bytes=%u prefix=", rc, (unsigned)buffer, (unsigned)size);
            for (unsigned j = 0; j < 32; j++) fprintf(stderr, "%02X", p[j]);
            fprintf(stderr, "\n");
            psp_ret(0x80630008u); return;
        }
        used[id] = 1; guest_buffer[id] = buffer;
        const atrac_track *t = &tracks[id];
        fprintf(stderr, "ATRAC open id=%u file=%u block=%u channels=%u samples=%u loop=%u..%u loaded=%u decoder=ffmpeg_atrac3\n",
                (unsigned)id, (unsigned)t->file_size, (unsigned)t->block, (unsigned)t->channels, (unsigned)t->samples,
                (unsigned)t->loop_start, (unsigned)t->loop_end, (unsigned)t->loaded);
        psp_ret(id); return;
    }
    psp_ret(0x80630003u);
}

static void release(void) {
    uint32_t id = 0; atrac_track *t = current(&id);
    if (!t) { psp_ret(0x80630005u); return; }
    fprintf(stderr, "ATRAC release id=%u samples=%u/%u loaded=%u/%u\n", (unsigned)id, (unsigned)t->position,
            (unsigned)t->samples, (unsigned)t->loaded, (unsigned)t->file_size);
    atrac_track_close(t); used[id] = 0; psp_ret(0);
}

static void stream_info(void) {
    uint32_t id = 0; atrac_track *t = current(&id);
    if (!t) { psp_ret(0x80630005u); return; }
    uint32_t bytes, offset; atrac_track_stream_info(t, &bytes, &offset);
    psp_write32(psp_arg(1), guest_buffer[id]); psp_write32(psp_arg(2), bytes); psp_write32(psp_arg(3), offset);
    psp_ret(0);
}

static void add_stream(void) {
    uint32_t id = 0; atrac_track *t = current(&id);
    if (!t) { psp_ret(0x80630005u); return; }
    const uint32_t n = psp_arg(1);
    const uint8_t *src = n ? psp_mem_ptr(guest_buffer[id], n) : NULL;
    if ((n && !src) || atrac_track_add(t, src, n) != 0) { psp_ret(0x80630018u); return; }
    psp_ret(0);
}

static void remain(void) {
    atrac_track *t = current(NULL);
    if (!t) { psp_ret(0x80630005u); return; }
    psp_write32(psp_arg(1), (uint32_t)atrac_track_remain(t)); psp_ret(0);
}

static void set_loop(void) {
    atrac_track *t = current(NULL);
    if (!t) { psp_ret(0x80630005u); return; }
    t->loops = (int32_t)psp_arg(1); psp_ret(0);
}

static void error_info(void) {
    if (!current(NULL)) { psp_ret(0x80630005u); return; }
    psp_write32(psp_arg(1), 0); psp_ret(0);
}

static void decode(void) {
    atrac_track *t = current(NULL);
    if (!t) { psp_ret(0x80630005u); return; }
    int16_t pcm[1024 * 2];
    uint32_t n = 0, end = 0;
    const uint64_t t0 = now_us();
    const uint32_t rc = atrac_track_decode(t, pcm, &n, &end);
    const uint64_t us = now_us() - t0;
    decode_calls++; decode_us += us; if (us > decode_max_us) decode_max_us = us;
    if (rc == 0x80630024u) {                         /* finished: clear the previous decode's outputs */
        psp_write32(psp_arg(2), 0); psp_write32(psp_arg(3), 1); psp_write32(psp_arg(4), (uint32_t)atrac_track_remain(t));
        psp_ret(rc); return;
    }
    if (rc) {
        if (rc != 0x80630023u && errors++ < 16) fprintf(stderr, "ATRAC decode rc=%08X position=%u loaded=%u/%u\n",
                                                        (unsigned)rc, (unsigned)t->position, (unsigned)t->loaded, (unsigned)t->file_size);
        psp_ret(rc); return;
    }
    if (psp_mem_write_block(psp_arg(1), pcm, n * 4)) { psp_ret(0x80630008u); return; }
    psp_write32(psp_arg(2), n); psp_write32(psp_arg(3), end); psp_write32(psp_arg(4), (uint32_t)atrac_track_remain(t));
    decoded_samples += n;
    if (decode_calls % 2000u == 0)
        fprintf(stderr, "ATRAC decode calls=%llu avg_us=%llu max_us=%llu errors=%llu\n", (unsigned long long)decode_calls,
                (unsigned long long)(decode_us / decode_calls), (unsigned long long)decode_max_us, (unsigned long long)errors);
    psp_ret(0);
}

void origins_audio_register(void) {
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID", set_data);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID", release);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo", stream_info);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData", add_stream);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame", remain);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum", set_loop);
    psp_hle_register(0xE88F759B, "sceAtrac3plus", "sceAtracGetInternalErrorInfo", error_info);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData", decode);
}
