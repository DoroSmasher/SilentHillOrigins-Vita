/* Implementations behind sho_ffshim.h (written for this port). */
#include "sho_ffshim.h"

int ff_vlc_init_from_lengths(VLC *vlc, int nb_bits, int nb_codes, const int8_t *lens, int lens_wrap,
                             const void *symbols, int symbols_wrap, int symbols_size, int offset, int flags, void *logctx) {
    (void)flags; (void)logctx;
    const int size = 1 << nb_bits;
    if (!vlc->table || vlc->table_allocated < size) return AVERROR(EINVAL);
    for (int i = 0; i < size; i++) { vlc->table[i].sym = -1; vlc->table[i].len = 0; }
    uint64_t code = 0;                                   /* left-aligned in 32 bits, canonical in the listed order */
    const uint8_t *sym = symbols;
    for (int i = 0; i < nb_codes; i++, lens += lens_wrap) {
        int len = *lens;
        if (!len) continue;
        if (len > 0) {
            if (len > nb_bits) return AVERROR_INVALIDDATA;   /* would need a second level */
            int value = i;
            if (sym) {
                const uint8_t *p = sym + (size_t)i * symbols_wrap;
                value = symbols_size == 1 ? p[0] : symbols_size == 2 ? (int)*(const uint16_t *)p : (int)*(const uint32_t *)p;
            }
            value += offset;
            const unsigned first = (unsigned)(code >> (32 - nb_bits)), count = 1u << (nb_bits - len);
            for (unsigned j = 0; j < count; j++) { vlc->table[first + j].sym = (int16_t)value; vlc->table[first + j].len = (int16_t)len; }
        } else len = -len;
        code += 1ull << (32 - len);
        if (code > (1ull << 32)) return AVERROR_INVALIDDATA;
    }
    vlc->bits = nb_bits; vlc->table_size = size;
    return 0;
}

static void vector_fmul_c(float *dst, const float *a, const float *b, int len) {
    for (int i = 0; i < len; i++) dst[i] = a[i] * b[i];
}
static void vector_fmul_scalar_c(float *dst, const float *src, float mul, int len) {
    for (int i = 0; i < len; i++) dst[i] = src[i] * mul;
}
static void vector_fmac_scalar_c(float *dst, const float *src, float mul, int len) {
    for (int i = 0; i < len; i++) dst[i] += src[i] * mul;
}
static void vector_fmul_reverse_c(float *dst, const float *a, const float *b, int len) {
    b += len - 1;
    for (int i = 0; i < len; i++) dst[i] = a[i] * b[-i];
}
/* sine windows (FFmpeg sinewin): w[i] = sin((i + 0.5) * pi / (2 n)) */
float ff_sine_64[64], ff_sine_128[128];
void ff_init_ff_sine_windows(int index) {
    float *w = index == 6 ? ff_sine_64 : index == 7 ? ff_sine_128 : NULL;
    const int n = 1 << index;
    if (w) for (int i = 0; i < n; i++) w[i] = sinf((i + 0.5) * (M_PI / (2.0 * n)));
}
AVFloatDSPContext *avpriv_float_dsp_alloc(int bit_exact) {
    (void)bit_exact;
    AVFloatDSPContext *c = av_mallocz(sizeof *c);
    if (c) { c->vector_fmul = vector_fmul_c; c->vector_fmul_scalar = vector_fmul_scalar_c;
             c->vector_fmac_scalar = vector_fmac_scalar_c; c->vector_fmul_reverse = vector_fmul_reverse_c; }
    return c;
}

/* Inverse MDCT, full output (2N samples from N coefficients), FFmpeg's sign convention:
 *   out[n] = -scale * sum_k in[k] * cos(pi / N * (n + 1/2 + N/2) * (k + 1/2))
 * Computed with an N/2-point complex FFT (pre-twiddle, FFT, post-twiddle); SHO_TX_NAIVE builds the direct sum. */
struct AVTXContext { int n; float scale; float *tcos, *tsin, *wre, *wim; int *rev; float *cosines; };
#ifdef SHO_TX_NAIVE
static void imdct_naive(AVTXContext *s, void *out, void *in, ptrdiff_t stride) {
    const int n = s->n; float *o = out; const char *src = in;
    for (int i = 0; i < 2 * n; i++) {
        double acc = 0;
        for (int k = 0; k < n; k++) acc += *(const float *)(src + k * stride) * s->cosines[i * n + k];
        o[i] = (float)(-acc * s->scale);
    }
}
#endif
static void fft_inverse(AVTXContext *s, float *re, float *im, int m) {   /* unnormalized, exp(+2 pi i jk / m) */
    for (int i = 0; i < m; i++) { const int j = s->rev[i]; if (j > i) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
    for (int len = 2; len <= m; len <<= 1) {
        const int half = len >> 1, step = m / len;
        for (int b = 0; b < m; b += len)
            for (int j = 0; j < half; j++) {
                const float wr = s->wre[j * step], wi = s->wim[j * step];
                const int a = b + j, c = a + half;
                const float xr = re[c] * wr - im[c] * wi, xi = re[c] * wi + im[c] * wr;
                re[c] = re[a] - xr; im[c] = im[a] - xi; re[a] += xr; im[a] += xi;
            }
    }
}
static void imdct_full(AVTXContext *s, void *out, void *in, ptrdiff_t stride) {
    const int n2 = s->n, n = 2 * n2, n4 = n2 / 2, n8 = n4 / 2;
    float *o = out; const char *src = in;
    float re[512], im[512];
#define IN(k) (*(const float *)(src + (ptrdiff_t)(k) * stride))
    for (int k = 0; k < n4; k++) {                       /* pre-twiddle */
        const float a = IN(n2 - 1 - 2 * k), b = IN(2 * k);
        re[k] = a * s->tcos[k] - b * s->tsin[k];
        im[k] = a * s->tsin[k] + b * s->tcos[k];
    }
#undef IN
    fft_inverse(s, re, im, n4);
    float *z = o + n4;                                    /* the half output: n4 complex = n2 floats */
    for (int k = 0; k < n8; k++) {                        /* post-twiddle and reorder */
        const int a = n8 - k - 1, b = n8 + k;
        const float r0 = im[a] * s->tsin[a] - re[a] * s->tcos[a], i1 = im[a] * s->tcos[a] + re[a] * s->tsin[a];
        const float r1 = im[b] * s->tsin[b] - re[b] * s->tcos[b], i0 = im[b] * s->tcos[b] + re[b] * s->tsin[b];
        z[2 * a] = r0; z[2 * a + 1] = i0; z[2 * b] = r1; z[2 * b + 1] = i1;
    }
    for (int k = 0; k < n4; k++) { o[k] = -o[n2 - k - 1]; o[n - k - 1] = o[n2 + k]; }
}
/* Half output (FFmpeg's inverse MDCT without AV_TX_FULL_IMDCT, ATRAC3plus IPQF): the middle N of the full 2N. */
static void imdct_half(AVTXContext *s, void *out, void *in, ptrdiff_t stride) {
    float full[2048];
    imdct_full(s, full, in, stride);
    memcpy(out, full + s->n / 2, sizeof(float) * s->n);
}
int av_tx_init(AVTXContext **ctx, av_tx_fn *tx, enum AVTXType type, int inv, int len, const void *scale, uint64_t flags) {
    if (type != AV_TX_FLOAT_MDCT || !inv || len < 8 || len > 1024 || (len & (len - 1))) return AVERROR(EINVAL);
    AVTXContext *s = av_mallocz(sizeof *s);
    if (!s) return AVERROR(ENOMEM);
    const int n = 2 * len, n4 = len / 2;
    s->n = len; s->scale = scale ? *(const float *)scale : 1.0f;
    s->tcos = malloc(sizeof(float) * n4); s->tsin = malloc(sizeof(float) * n4);
    s->wre = malloc(sizeof(float) * n4); s->wim = malloc(sizeof(float) * n4); s->rev = malloc(sizeof(int) * n4);
    if (!s->tcos || !s->tsin || !s->wre || !s->wim || !s->rev) { av_tx_uninit(&s); return AVERROR(ENOMEM); }
    const double root = sqrt(fabs((double)s->scale)), theta = 1.0 / 8.0 + (s->scale < 0 ? n4 : 0);
    for (int i = 0; i < n4; i++) {
        const double alpha = 2 * M_PI * (i + theta) / n;
        s->tcos[i] = (float)(-cos(alpha) * root); s->tsin[i] = (float)(-sin(alpha) * root);
        s->wre[i] = (float)cos(2 * M_PI * i / n4); s->wim[i] = (float)sin(2 * M_PI * i / n4);
        int r = 0; for (int b = 1, v = i; b < n4; b <<= 1, v >>= 1) r = r << 1 | (v & 1);
        s->rev[i] = r;
    }
    *tx = (flags & AV_TX_FULL_IMDCT) ? imdct_full : imdct_half;
#ifdef SHO_TX_NAIVE
    s->cosines = malloc(sizeof(float) * 2 * len * len);
    for (int i = 0; i < 2 * len; i++)
        for (int k = 0; k < len; k++) s->cosines[i * len + k] = (float)cos(M_PI / len * (i + 0.5 + len / 2.0) * (k + 0.5));
    if (getenv("SHO_TX_NAIVE")) *tx = imdct_naive;
#endif
    *ctx = s;
    return 0;
}
void av_tx_uninit(AVTXContext **ctx) {
    AVTXContext *s = *ctx;
    if (!s) return;
    free(s->tcos); free(s->tsin); free(s->wre); free(s->wim); free(s->rev); free(s->cosines); free(s); *ctx = NULL;
}
