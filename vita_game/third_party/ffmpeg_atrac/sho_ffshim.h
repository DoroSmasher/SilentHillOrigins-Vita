/* The few FFmpeg internals the unmodified FFmpeg ATRAC3 decoder files (atrac.c, atrac3.c) use, written for this
 * port: no libavcodec/libavutil. Every FFmpeg header those files include maps here. */
#ifndef SHO_FFSHIM_H
#define SHO_FFSHIM_H
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define av_cold
#define av_always_inline inline __attribute__((always_inline))
#define av_unused __attribute__((unused))
#define DECLARE_ALIGNED(n, t, v) t __attribute__((aligned(n))) v
#define FFALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))
#define FFMAX(a, b) ((a) > (b) ? (a) : (b))
#define FFMIN(a, b) ((a) > (b) ? (b) : (a))
#define FFSWAP(type, a, b) do { type SWAP_tmp = b; b = a; a = SWAP_tmp; } while (0)
#define av_assert1(cond) ((void)0)
#define AVERROR(e) (-(e))
#define AVERROR_INVALIDDATA (-0x41444E49)
#define AV_LOG_ERROR 16
#define AV_LOG_DEBUG 48
#define av_assert0(cond) ((void)0)
#define AVERROR_PATCHWELCOME (-0x45574150)
#include <inttypes.h>
#define FFABS(a) ((a) >= 0 ? (a) : (-(a)))
static inline int sign_extend(int val, unsigned bits) { const unsigned s = 32 - bits; return (int)((unsigned)val << s) >> s; }
static inline void avpriv_report_missing_feature(void *ctx, const char *fmt, ...) { (void)ctx; (void)fmt; }
#define LOCAL_ALIGNED(a, t, v, s) DECLARE_ALIGNED(a, t, v) s
#define LOCAL_ALIGNED_32(t, v, s) DECLARE_ALIGNED(32, t, v) s
#define LOCAL_ALIGNED_16(t, v, s) DECLARE_ALIGNED(16, t, v) s
#define FF_ARRAY_ELEMS(a) (sizeof(a) / sizeof((a)[0]))
static inline int av_log2(unsigned v) { return v ? 31 - __builtin_clz(v) : 0; }
static inline unsigned av_zero_extend(unsigned a, unsigned p) { return a & ((1U << p) - 1); }
/* functions, not macros: atrac3.c reads its extradata inside av_log arguments */
static inline void av_log(void *ctx, int level, const char *fmt, ...) { (void)ctx; (void)level; (void)fmt; }
static inline void avpriv_request_sample(void *ctx, const char *fmt, ...) { (void)ctx; (void)fmt; }
#define AV_INPUT_BUFFER_PADDING_SIZE 64
#define AV_CODEC_FLAG_BITEXACT (1 << 23)
#define AV_CODEC_CAP_DR1 (1 << 1)
#define AV_CODEC_CAP_SUBFRAMES (1 << 8)
#define FF_API_SUBFRAMES 0
#define FF_CODEC_CAP_INIT_CLEANUP (1 << 1)

static inline uint32_t av_be2ne32(uint32_t x) {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return __builtin_bswap32(x);
#else
    return x;
#endif
}

/* memory */
static inline void *av_mallocz(size_t n) { return calloc(1, n ? n : 1); }
static inline void *av_calloc(size_t n, size_t s) { return calloc(n ? n : 1, s ? s : 1); }
static inline void av_free(void *p) { free(p); }
static inline void av_freep(void *pp) { void **p = (void **)pp; free(*p); *p = NULL; }

/* once: the decoder is set up from one thread */
typedef int AVOnce;
#define AV_ONCE_INIT 0
static inline int ff_thread_once(AVOnce *once, void (*fn)(void)) { if (!*once) { *once = 1; fn(); } return 0; }

/* codec context, frame, packet */
enum AVCodecID { AV_CODEC_ID_NONE, AV_CODEC_ID_ATRAC3, AV_CODEC_ID_ATRAC3AL, AV_CODEC_ID_ATRAC3P, AV_CODEC_ID_ATRAC3PAL };
enum AVSampleFormat { AV_SAMPLE_FMT_NONE = -1, AV_SAMPLE_FMT_FLTP = 8 };
enum AVMediaType { AVMEDIA_TYPE_AUDIO = 1 };
typedef struct { int nb_channels; } AVChannelLayout;
/* ATRAC3plus (movie sound): only the channel count is used */
#define AV_CHANNEL_LAYOUT_MONO { 1 }
#define AV_CHANNEL_LAYOUT_STEREO { 2 }
#define AV_CHANNEL_LAYOUT_SURROUND { 3 }
#define AV_CHANNEL_LAYOUT_4POINT0 { 4 }
#define AV_CHANNEL_LAYOUT_5POINT1_BACK { 6 }
#define AV_CHANNEL_LAYOUT_6POINT1_BACK { 7 }
#define AV_CHANNEL_LAYOUT_7POINT1 { 8 }
static inline void av_channel_layout_uninit(AVChannelLayout *l) { l->nb_channels = 0; }
typedef struct AVCodecContext {
    void *priv_data;
    AVChannelLayout ch_layout;
    int block_align, extradata_size, flags;
    int64_t frame_num;
    const uint8_t *extradata;
    enum AVCodecID codec_id;
    enum AVSampleFormat sample_fmt;
} AVCodecContext;
typedef struct AVFrame {
    int nb_samples, capacity;          /* capacity: samples per plane the caller's planes hold */
    uint8_t **extended_data;           /* the caller's planes (float) */
} AVFrame;
typedef struct AVPacket { const uint8_t *data; int size; } AVPacket;
static inline int ff_get_buffer(AVCodecContext *avctx, AVFrame *frame, int flags) {
    (void)avctx; (void)flags;
    return frame->extended_data && frame->nb_samples <= frame->capacity ? 0 : AVERROR(ENOMEM);
}
typedef struct FFCodec {
    struct { const char *name, *long_name; enum AVMediaType type; enum AVCodecID id; int capabilities;
             const enum AVSampleFormat *sample_fmts; } p;
    int priv_data_size, caps_internal;
    int (*init)(AVCodecContext *);
    int (*close)(AVCodecContext *);
    int (*decode)(AVCodecContext *, AVFrame *, int *, AVPacket *);
} FFCodec;
#define CODEC_LONG_NAME(str) .p.long_name = (str)
#define FF_CODEC_DECODE_CB(func) .decode = (func)

/* bytestream */
static inline unsigned bytestream_get_le16(const uint8_t **p) { unsigned v = (*p)[0] | (*p)[1] << 8; *p += 2; return v; }
static inline unsigned bytestream_get_be16(const uint8_t **p) { unsigned v = (*p)[0] << 8 | (*p)[1]; *p += 2; return v; }
static inline unsigned bytestream_get_be32(const uint8_t **p) {
    unsigned v = (unsigned)(*p)[0] << 24 | (*p)[1] << 16 | (*p)[2] << 8 | (*p)[3]; *p += 4; return v;
}

/* bit reader: MSB first, reads past the end give zeros */
typedef struct GetBitContext { const uint8_t *buffer; int index, size_in_bits; } GetBitContext;
static inline int init_get_bits(GetBitContext *s, const uint8_t *buffer, int bit_size) {
    if (bit_size < 0 || !buffer) { s->buffer = NULL; s->index = s->size_in_bits = 0; return AVERROR_INVALIDDATA; }
    s->buffer = buffer; s->index = 0; s->size_in_bits = bit_size; return 0;
}
static inline int init_get_bits8(GetBitContext *s, const uint8_t *buffer, int byte_size) {
    return init_get_bits(s, buffer, byte_size < 0 ? -1 : byte_size * 8);
}
static inline unsigned show_bits(const GetBitContext *s, int n) {   /* n <= 25 */
    if (n <= 0) return 0;
    const int bytes = (s->size_in_bits + 7) >> 3, first = s->index >> 3;
    uint32_t w = 0;
    for (int i = 0; i < 4; i++) w = w << 8 | (first + i < bytes ? s->buffer[first + i] : 0u);
    return (w << (s->index & 7)) >> (32 - n);
}
static inline void skip_bits(GetBitContext *s, int n) { s->index += n; }
static inline unsigned get_bits(GetBitContext *s, int n) { const unsigned v = show_bits(s, n); s->index += n; return v; }
static inline unsigned get_bits1(GetBitContext *s) { return get_bits(s, 1); }
static inline unsigned get_bitsz(GetBitContext *s, int n) { return n ? get_bits(s, n) : 0; }
static inline int get_sbits(GetBitContext *s, int n) { const int v = (int)(get_bits(s, n) << (32 - n)); return v >> (32 - n); }
static inline int get_bits_left(const GetBitContext *s) { return s->size_in_bits - s->index; }

/* VLC: single-level tables (ATRAC3 codes are at most 8 bits; longer ones are refused at init) */
typedef struct VLCElem { int16_t sym, len; } VLCElem;
typedef struct VLC { int bits; VLCElem *table; int table_size, table_allocated; } VLC;
#define VLC_INIT_USE_STATIC 1
int ff_vlc_init_from_lengths(VLC *vlc, int nb_bits, int nb_codes, const int8_t *lens, int lens_wrap,
                             const void *symbols, int symbols_wrap, int symbols_size, int offset, int flags, void *logctx);
static inline int get_vlc2(GetBitContext *s, const VLCElem *table, int bits, int max_depth) {
    (void)max_depth;
    const VLCElem e = table[show_bits(s, bits)];
    s->index += e.len > 0 ? e.len : 0;
    return e.sym;
}

/* float DSP */
typedef struct AVFloatDSPContext {
    void (*vector_fmul)(float *dst, const float *a, const float *b, int len);
    void (*vector_fmul_scalar)(float *dst, const float *src, float mul, int len);          /* ATRAC3plus */
    void (*vector_fmac_scalar)(float *dst, const float *src, float mul, int len);
    void (*vector_fmul_reverse)(float *dst, const float *a, const float *b, int len);
} AVFloatDSPContext;
AVFloatDSPContext *avpriv_float_dsp_alloc(int bit_exact);

/* transform: the float inverse MDCT only */
typedef struct AVTXContext AVTXContext;
typedef void (*av_tx_fn)(AVTXContext *s, void *out, void *in, ptrdiff_t stride);
enum AVTXType { AV_TX_FLOAT_MDCT = 1 };
#define AV_TX_FULL_IMDCT (1ULL << 2)
int av_tx_init(AVTXContext **ctx, av_tx_fn *tx, enum AVTXType type, int inv, int len, const void *scale, uint64_t flags);
void av_tx_uninit(AVTXContext **ctx);
#endif
