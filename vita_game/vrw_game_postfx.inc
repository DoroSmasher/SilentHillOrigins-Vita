/* postfx (step 1): the frame's screen effects of the game's module 088E7740..088EA824 drawn by
 * the Vita RenderWare driver. Included at the end of vrw_game.c (inside SHO_VRW: its helpers
 * rd32 / wr32 / rdf / native). prepare_vrw.py POSTFX replaces each function below; the game's
 * own 088E7B68 (the end of the frame: its flag tests, the order) still calls them. Every one
 * reads the game's parameters (object fields, the module's globals) and draws with vrw_fx_*
 * (vrw29 passes, targets, programs; vrw_fx2.h draws, images, snapshots). No game code runs here,
 * nothing is read from the GE or the PSP's frame buffer: the frame is the driver's own picture.
 * Not drawn, counted (never drawn wrong): the RC15 label 088E79B8, the screen grab 088E910C,
 * the dust and scratches 0886DAC0 of the grain, the grain of the loading thread (no camera).
 *
 * What the game drew (REA pseudocode and the recompiled MIPS; POSTFX_RESEARCH_RU.md) and how it
 * is drawn here. GE blend codes: source 0 = destination colour, 2 = source alpha, 10 = fixed;
 * destination 0 = source colour, 3 = 1 - source alpha, 6 = 2 x source alpha, 10 = fixed;
 * FRAGMENT_2X doubles the fragment (vertex 0x80 = 1.0) and clamps. The screen sampled as a
 * texture is its colour (TCC RGB or a palette by one channel): here the picture or a snapshot.
 *
 *  088E9F20 tone: the screen through a palette by its green byte (T32 + CLUT shift 8), blended
 *    by the palette's alpha (2, 3), white vertices; palette 089F5624 (08D05F40, the game's grade
 *    object 08863028 writes it) or 08D8C7C0 (the shimmer, 088E74CC: computed here).
 *    -> a snapshot through LUT_CHANNEL (green), blend source alpha / 1 - source alpha.
 *  088E74CC shimmer step: phase += dt x 47; entry i = base[i] + wave[(phase + i) & 63]; base and
 *    wave are 088E72E8's tables (pow / sin of the entry): computed here once, kept here.
 *  088E99D0 colour multiply: untextured, 2X, blend (0, 0, 0) = 2 S D, colour = object +24.
 *    -> CONST untextured x 2, blend destination colour / source colour.
 *  088E9BC0 brightness: S = curve[c] x vertex colour (object +24), out = D (S + 2 S.a); the curve
 *    088E9AA0: min(255, x^g / x x 85); one pass (a1 != 0) indexes by green for all channels,
 *    else one pass a channel by its own value. -> one pass: a snapshot, two draws of
 *    LUT_CHANNEL (green) with blend 2 S D (a gain up to 3 is two gains up to 2 and 1.5); a pass
 *    a channel: LUT_RGB with the gain applied in the table (c x gain(c)), no blend.
 *  088E9DEC brightness on a rectangle (the settings' preview: scissor x, y, w, h): the same,
 *    one pass, only over that rectangle.
 *  088EA4D0 / 088EA824 grain (4D0: always; 824: while the strength +18 > 0): noise 128 x 128
 *    (16 greys 15 i, alpha the same) repeated, linear, at a random offset, vertex +14, 2X; blend
 *    S x 0x202020 + D x (+10); then, while the strength is > 0, S x s + D x (1 - s); s decays by
 *    dt x 0.75. With a2 (the frame's +10): 088EA1A4, the screen squashed to 152 rows and drawn
 *    back with a random crop, alpha 0xA0 (when the shake sum 0886E848 >= 0.01), and 0886DAC0
 *    (dust and scratches: not drawn, counted). -> the noise is an effect image made here;
 *    LUT_CHANNEL turns the noise into its colour (2X clamp, the fixed factor in the table) and
 *    gives the destination factor as alpha when it is grey (else one multiply draw first).
 *  088E9438 vignette: 16 x 16 radial alpha (088E931C, made here), frame of width 2..28 on all
 *    sides, colour (255, 0, 0, alpha 089F550C), blend (2, 3).
 *  088E8DB8 bloom: parameters 089F5638..565C (defaults, then the level's zones 08865950 /
 *    088656B0: ported here, they update the zones' fade fields), then: picture 2X into a half
 *    size target, a quarter of it, D x (+60) - min(1, 2 S) x (+58) (reverse subtract), its half
 *    (60 x 34), N copies of that at a radius R (2X, colour R W 2 pi / N), and back over the whole
 *    screen, tint (+68) x 2, blend (1 - D) S + D.
 *  088E7620 / 088E76D8 the wave's texture (088671AC / 0885B170 draw a 30 x 17 Im2D grid over the
 *    screen): the game set its 1 x 1 raster, then replaced the texture by the screen through the
 *    GE. -> the next Im2D draws sample a snapshot (colour only); the extent written to the
 *    object (+0, +4) is 1, 1 (the driver samples 0..1 over the picture), not the GE's 480, 272.
 *
 * Effect targets (VRW_FX_TARGET_COUNT 8, EDITS.md): 4, 5 snapshots (the picture's size), 6, 7
 * bloom (half and quarter of the picture). Effect images 0 vignette, 1 noise. */
#include <stdio.h>

#define PFX_PICTURE_W 960u                 /* the driver's picture target (vrw_gxm_render.c SCENE_W x SCENE_H) */
#define PFX_PICTURE_H 544u
#define PFX_GRAIN_TEXEL 4u                 /* vrw138: Vita pixels a grain noise texel, each way (the PSP: 2 of its pixels; see the grain) */
enum { PFX_IMG_VIGNETTE = 0, PFX_IMG_NOISE = 1, PFX_IMG_GRAIN = 2, PFX_IMG_GRAIN_P8 = 3, PFX_IMG_GRAIN_P8S = 4 };   /* vrw100: 2 = the noise with the grain table in it; vrw103: 3 / 4 the same 1 byte a texel (rows / swizzled) */
#define PFX_NOISE 256u   /* the grain image's side (2^n) */
/* the bloom's two effect targets (half and quarter picture), given out by the driver at the init */
static unsigned pfx_bloom_a = VRW_FX_TARGET_COUNT, pfx_bloom_b = VRW_FX_TARGET_COUNT;
#define PFX_GLOBALS 0x089F5600u            /* the module's globals: +10 label flag, +38..+5C bloom parameters */
#define PFX_SHIMMER 0x08D8C7C0u            /* 088E7B68 passes it to 088E9F20: the shimmer palette */
#define PFX_ZONES 0x089EEC58u              /* the bloom zones' list (sorted by +40), +4 its re-sort flag */
#define PFX_SHAKE 0x089EED20u              /* the shake list (+50 next, +70 amount), +4 the base amount */
#define PFX_DUST 0x089EED08u               /* the dust and scratches object (0886DAC0) */

static struct {
    uint64_t bloom, bloom_refused, zones, tone, tone_shimmer, tone_refused, shimmer, multiply, multiply_refused, bright, bright_channels,
             bright_area, bright_refused, grain, grain_static, grain_premul, grain_refused, grain_syncfx, jitter, jitter_refused, dust_refused,
             vignette, vignette_refused, wave, wave_refused, label_refused, grab_refused, init_failed;
} PFX;
static int pfx_ok;                         /* 1 ready, -1 failed */
static uint8_t pfx_filter = VRW_FXS_LINEAR, pfx_wrap = VRW_FXS_WRAP;   /* the GE's texture filter / wrap these functions leave (the vignette sets none) */
static uint8_t pfx_base[256][4], pfx_shimmer_lut[256][4];
static int8_t pfx_wave[64];
static float pfx_phase;
static uint32_t pfx_seed = 0x2545F491u;
static uint8_t pfx_noise_g[256u * 256u];   /* vrw100: the grain noise's levels (PFX_NOISE x PFX_NOISE) */
/* vrw100: the baked grain (pfx_grain_baked) */
static struct { int state; uint8_t lut[256][4]; uint64_t drawn, other_table; } PG;   /* state 0 not tried, 1 made, -1 refused */

static float pfx_rdf(uint32_t a){ return rdf(a); }
static void pfx_wrf(uint32_t a, float f){ uint32_t v; memcpy(&v, &f, 4); wr32(a, v); }
static uint32_t pfx_rand(void){ pfx_seed ^= pfx_seed << 13; pfx_seed ^= pfx_seed >> 17; pfx_seed ^= pfx_seed << 5; return pfx_seed >> 1; }
static uint8_t pfx_u8(float v){ return v <= 0.0f ? 0u : v >= 255.0f ? 255u : (uint8_t)(v + 0.5f); }
static int pfx_clampi(int v, int lo, int hi){ return v < lo ? lo : v > hi ? hi : v; }
static void pfx_colour(uint32_t w, uint8_t c[4]){ c[0] = (uint8_t)w; c[1] = (uint8_t)(w >> 8); c[2] = (uint8_t)(w >> 16); c[3] = (uint8_t)(w >> 24); }

/* once a frame at most: the counters every 300 frames */
/* vrw31 diagnostics: the grain's colours (+14 vertex, +10 destination) and its highest strength
 * (+18), the brightness preview's last rectangle (0..1 of the screen) and gamma; the dust */
static uint32_t pfx_diag_v, pfx_diag_d; static float pfx_diag_s, pfx_diag_g; static float pfx_diag_rect[4];
static uint64_t pfx_dust_quads, pfx_scratch_draws, pfx_dust_refused_draw;
static void pfx_tick(void){
    static uint64_t shown;
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f == shown) return;
    shown = f;
    fprintf(stderr, "VRW POSTFX bloom=%llu bloom_refused=%llu zones=%llu tone=%llu tone_shimmer=%llu tone_refused=%llu shimmer=%llu multiply=%llu "
            "multiply_refused=%llu bright=%llu bright_channels=%llu bright_area=%llu bright_refused=%llu grain=%llu grain_static=%llu grain_premul=%llu "
            "grain_refused=%llu grain_syncfx=%llu jitter=%llu jitter_refused=%llu dust_refused=%llu vignette=%llu vignette_refused=%llu wave=%llu "
            "wave_refused=%llu label_refused=%llu grab_refused=%llu init_failed=%llu\n",
            (unsigned long long)PFX.bloom, (unsigned long long)PFX.bloom_refused, (unsigned long long)PFX.zones, (unsigned long long)PFX.tone,
            (unsigned long long)PFX.tone_shimmer, (unsigned long long)PFX.tone_refused, (unsigned long long)PFX.shimmer, (unsigned long long)PFX.multiply,
            (unsigned long long)PFX.multiply_refused, (unsigned long long)PFX.bright, (unsigned long long)PFX.bright_channels, (unsigned long long)PFX.bright_area,
            (unsigned long long)PFX.bright_refused, (unsigned long long)PFX.grain, (unsigned long long)PFX.grain_static, (unsigned long long)PFX.grain_premul,
            (unsigned long long)PFX.grain_refused, (unsigned long long)PFX.grain_syncfx, (unsigned long long)PFX.jitter, (unsigned long long)PFX.jitter_refused,
            (unsigned long long)PFX.dust_refused, (unsigned long long)PFX.vignette, (unsigned long long)PFX.vignette_refused, (unsigned long long)PFX.wave,
            (unsigned long long)PFX.wave_refused, (unsigned long long)PFX.label_refused, (unsigned long long)PFX.grab_refused, (unsigned long long)PFX.init_failed);
    fprintf(stderr, "VRW POSTFX3 grain_baked=%d baked_draws=%llu other_table=%llu texel=%u\n", PG.state, (unsigned long long)PG.drawn,
            (unsigned long long)PG.other_table, PFX_GRAIN_TEXEL);   /* vrw100, vrw138 */
    fprintf(stderr, "VRW POSTFX2 dust_quads=%llu scratches=%llu dust_draw_refused=%llu grain_v=%08X grain_d=%08X grain_s_max=%.3f bright_rect=%.3f,%.3f-%.3f,%.3f bright_g=%.3f\n",
            (unsigned long long)pfx_dust_quads, (unsigned long long)pfx_scratch_draws, (unsigned long long)pfx_dust_refused_draw,
            (unsigned)pfx_diag_v, (unsigned)pfx_diag_d, (double)pfx_diag_s, (double)pfx_diag_rect[0], (double)pfx_diag_rect[1], (double)pfx_diag_rect[2],
            (double)pfx_diag_rect[3], (double)pfx_diag_g);
    pfx_diag_s = 0.0f;
}

/* the targets, the images and the shimmer's tables, once (088E931C, 088EA0BC, 088E72E8 made
 * the game's copies of the same data from the same formulas; those copies are not read) */
static int pfx_init(void){
    pfx_tick();
    if (pfx_ok) return pfx_ok > 0;
    pfx_ok = -1;
    if (pfx_bloom_a >= VRW_FX_TARGET_COUNT) pfx_bloom_a = vrw_fx_target_new(PFX_PICTURE_W / 2u, PFX_PICTURE_H / 2u);
    if (pfx_bloom_b >= VRW_FX_TARGET_COUNT) pfx_bloom_b = vrw_fx_target_new(PFX_PICTURE_W / 4u, PFX_PICTURE_H / 4u);
    if (!vrw_fx_snapshot_targets(PFX_PICTURE_W, PFX_PICTURE_H) || pfx_bloom_a >= VRW_FX_TARGET_COUNT || pfx_bloom_b >= VRW_FX_TARGET_COUNT) { PFX.init_failed++; fprintf(stderr, "VRW POSTFX targets refused\n"); return 0; }
    static uint8_t vig[16 * 16 * 4];
    for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) {   /* 088E931C: alpha = 256 x the distance from texel (8, 8) in eighths, less 32 */
        const float dx = (float)i * 0.125f - 1.0f, dy = (float)j * 0.125f - 1.0f;
        uint8_t *t = vig + 4 * (16 * j + i);
        t[0] = t[1] = t[2] = 255; t[3] = (uint8_t)pfx_clampi((int)(sqrtf(dx * dx + dy * dy) * 256.0f) - 32, 0, 255);
    }
    /* the grain: 16 random levels (15 i, as the game's palette), PFX_NOISE x PFX_NOISE, drawn one texel a
     * screen pixel (as the old renderer did); the game stretched 128 x 128 four pixels a texel */
    uint8_t *noise = malloc(PFX_NOISE * PFX_NOISE * 4u);
    if (!noise) { PFX.init_failed++; fprintf(stderr, "VRW POSTFX noise memory refused\n"); return 0; }
    for (unsigned k = 0; k < PFX_NOISE * PFX_NOISE; k++) {
        const uint8_t g = (uint8_t)(15u * (pfx_rand() & 15u));
        noise[4 * k] = noise[4 * k + 1] = noise[4 * k + 2] = noise[4 * k + 3] = g;
        pfx_noise_g[k] = g;   /* vrw100: kept for the baked grain */
    }
    const int images = vrw_fx_image(PFX_IMG_VIGNETTE, vig, 16, 16) && vrw_fx_image(PFX_IMG_NOISE, noise, PFX_NOISE, PFX_NOISE);
    free(noise);   /* the driver keeps its own copy */
    if (!images) { PFX.init_failed++; fprintf(stderr, "VRW POSTFX images refused\n"); return 0; }
    for (int i = 0; i < 256; i++) {   /* 088E72E8 */
        const float x = (float)i / 255.0f;
        const int rb = pfx_clampi((int)(powf(x, 0.8f) * 0.3f * 247.0f) + 4, 4, 251), g = pfx_clampi((int)(powf(x, 0.35f) * 247.0f) + 4, 4, 251);
        pfx_base[i][0] = (uint8_t)rb; pfx_base[i][1] = (uint8_t)g; pfx_base[i][2] = (uint8_t)rb; pfx_base[i][3] = 255;
    }
    for (int k = 0; k < 64; k++) pfx_wave[k] = (int8_t)(int)(sinf((float)k * 0.015625f * 3.1415927f * 2.0f) * 4.0f);
    memcpy(pfx_shimmer_lut, pfx_base, sizeof pfx_shimmer_lut);
    for (int i = 0; i < 256; i++) for (int c = 0; c < 3; c++) pfx_shimmer_lut[i][c] = (uint8_t)(pfx_base[i][c] + pfx_wave[i & 63]);
    pfx_ok = 1;
    fprintf(stderr, "VRW POSTFX ready\n");
    return 1;
}

static const uint8_t pfx_white[4] = { 255, 255, 255, 255 };
static vrw_fx_draw_state pfx_blend(unsigned src, unsigned dst, unsigned eq){ vrw_fx_draw_state s = { 1, (uint8_t)src, (uint8_t)dst, (uint8_t)eq, 0, 0, 0, 0, 0 }; return s; }
static const vrw_fx_draw_state pfx_opaque = { 0 };

/* ---- 088E74CC(dt): the shimmer palette's step ---- */
void vrw_game_pfx_shimmer(float dt){
    if (!pfx_init()) return;
    pfx_phase += dt * 47.0f;
    const int t = (int)pfx_phase;
    for (int i = 0; i < 256; i++) for (int c = 0; c < 3; c++) pfx_shimmer_lut[i][c] = (uint8_t)(pfx_base[i][c] + pfx_wave[(t + i) & 63]);
    PFX.shimmer++;
}

/* ---- 088E9F20(object, camera, palette): the tone ---- */
void vrw_game_pfx_tone(uint32_t obj, uint32_t cam, uint32_t palette){
    (void)obj; (void)cam;
    if (PFX_OFF_TONE(pfx_mode())) return;   /* vrw99 (diagnostic) */
    if (!pfx_init()) { PFX.tone_refused++; return; }
    const uint8_t (*lut)[4] = palette == PFX_SHIMMER ? (const uint8_t (*)[4])pfx_shimmer_lut : (const uint8_t (*)[4])native(palette, 1024u);
    unsigned src = 0;
    if (!lut || !vrw_fx_snapshot(&src)) { PFX.tone_refused++; return; }
    const vrw_fx_draw_state s = pfx_blend(VRW_FXB_SRC_ALPHA, VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_FXE_ADD);
    const int ok = vrw_fx_source(src, VRW_FXS_NEAREST, VRW_FXS_CLAMP, VRW_FXS_CLAMP) && vrw_fx_program(VRW_FXP_LUT_CHANNEL, lut, NULL, 1)
                   && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, pfx_white, &s);
    vrw_fx_plain();
    pfx_filter = VRW_FXS_NEAREST;   /* 08982CD4(0, 0) */
    if (!ok) { PFX.tone_refused++; return; }
    PFX.tone++; if (palette == PFX_SHIMMER) PFX.tone_shimmer++;
}

/* ---- 088E99D0(dt, object, camera): the colour multiply ---- */
void vrw_game_pfx_multiply(float dt, uint32_t obj, uint32_t cam){
    (void)dt; (void)cam;
    uint8_t c[4];
    if (PFX_OFF_ALL(pfx_mode())) return;   /* vrw99 (diagnostic) */
    if (!pfx_init() || !obj || !vrw_fx_on_screen()) { PFX.multiply_refused++; return; }
    pfx_colour(rd32(obj + 0x24u), c);
    static const float two[4] = { 2, 2, 2, 2 };   /* FRAGMENT_2X */
    const vrw_fx_draw_state s = pfx_blend(VRW_FXB_DST_COLOUR, VRW_FXB_SRC_COLOUR, VRW_FXE_ADD);
    vrw_fx_plain();
    const int ok = vrw_fx_program(VRW_FXP_CONST, NULL, two, 0) && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, c, &s);
    vrw_fx_plain();
    if (ok) PFX.multiply++; else PFX.multiply_refused++;
}

/* ---- 088E9BC0(g, object, one pass) / 088E9DEC(g, object, x, y, w, h): the brightness ---- */
static int pfx_curve(float g, uint8_t L[256]){
    static float last = -1.0f; static uint8_t cache[256];
    if (g != last) {   /* 088E9AA0 */
        for (int i = 0; i < 256; i++) {
            const float x = (float)i / 255.0f;
            const float v = x > 0.0f ? powf(x, g) / x * 85.0f : 8.5e7f;
            cache[i] = (uint8_t)pfx_clampi((int)v, 0, 255);
        }
        last = g;
    }
    memcpy(L, cache, 256);
    return 1;
}
/* the gain of a channel for curve entry l: S = l x c / 255, S.a = l x a / 255, out = D (S + 2 S.a) */
static float pfx_gain(uint8_t l, uint8_t c, uint8_t a){ return (float)l * ((float)c + 2.0f * (float)a) / (255.0f * 255.0f); }
static int pfx_bright(float g, uint32_t obj, int one_pass, float x0, float y0, float x1, float y1){
    if (!pfx_init() || !obj) return 0;
    uint8_t L[256], vc[4];
    pfx_curve(g, L); pfx_colour(rd32(obj + 0x24u), vc);
    unsigned src = 0;
    if (!vrw_fx_snapshot(&src) || !vrw_fx_source(src, VRW_FXS_NEAREST, VRW_FXS_CLAMP, VRW_FXS_CLAMP)) { vrw_fx_plain(); return 0; }
    static uint8_t lut[256][4], lut2[256][4];
    int ok;
    if (!one_pass) {   /* a channel by its own value: out = c x gain(c), the table holds it */
        for (int i = 0; i < 256; i++) { for (int c = 0; c < 3; c++) lut[i][c] = pfx_u8((float)i * pfx_gain(L[i], vc[c], vc[3])); lut[i][3] = 255; }
        ok = vrw_fx_program(VRW_FXP_LUT_RGB, lut, NULL, 0) && vrw_fx_quad(x0, y0, x1, y1, x0, y0, x1, y1, pfx_white, &pfx_opaque);
        if (ok) PFX.bright_channels++;
    } else {   /* every channel by green: gain = g1 g2 with g1 <= 2, g2 <= 1.5, each a 2 S D blend */
        int second = 0;
        for (int i = 0; i < 256; i++) {
            for (int c = 0; c < 3; c++) {
                const float f = pfx_gain(L[i], vc[c], vc[3]), g1 = f < 2.0f ? f : 2.0f, g2 = g1 > 0.0f ? f / g1 : 1.0f;
                lut[i][c] = pfx_u8(g1 * 127.5f); lut2[i][c] = pfx_u8(g2 * 127.5f);
                if (g2 > 1.0f) second = 1;
            }
            lut[i][3] = lut2[i][3] = 255;
        }
        const vrw_fx_draw_state s = pfx_blend(VRW_FXB_DST_COLOUR, VRW_FXB_SRC_COLOUR, VRW_FXE_ADD);
        ok = vrw_fx_program(VRW_FXP_LUT_CHANNEL, lut, NULL, 1) && vrw_fx_quad(x0, y0, x1, y1, x0, y0, x1, y1, pfx_white, &s);
        if (ok && second) ok = vrw_fx_program(VRW_FXP_LUT_CHANNEL, lut2, NULL, 1) && vrw_fx_quad(x0, y0, x1, y1, x0, y0, x1, y1, pfx_white, &s);
    }
    vrw_fx_plain();
    pfx_filter = VRW_FXS_LINEAR;   /* 08982CD4(1, 1) at its end */
    return ok;
}
void vrw_game_pfx_bright(float g, uint32_t obj, uint32_t one_pass){
    if (PFX_OFF_BRIGHT(pfx_mode())) return;   /* vrw99 (diagnostic) */
    if (pfx_bright(g, obj, (one_pass & 0xFFu) != 0, 0, 0, 1, 1)) PFX.bright++; else PFX.bright_refused++;
}
void vrw_game_pfx_bright_area(float g, uint32_t obj, uint32_t x, uint32_t y, uint32_t w, uint32_t h){
    const float x0 = (float)(int32_t)x / 480.0f, y0 = (float)(int32_t)y / 272.0f, x1 = (float)((int32_t)x + (int32_t)w) / 480.0f, y1 = (float)((int32_t)y + (int32_t)h) / 272.0f;
    pfx_diag_rect[0] = x0; pfx_diag_rect[1] = y0; pfx_diag_rect[2] = x1; pfx_diag_rect[3] = y1; pfx_diag_g = g;
    if (x1 > x0 && y1 > y0 && pfx_bright(g, obj, 1, x0, y0, x1, y1)) PFX.bright_area++; else PFX.bright_refused++;
}

/* ---- 088EA4D0 / 088EA824(dt, object, camera, shake): the grain ---- */
/* vrw138: the grain as the PSP showed it.
 * Size: the game stretched its 128 x 128 noise a texel over 2 x 2 PSP pixels, filtered (its grain draw: 16 texels over
 * 32 pixels, 136 over 272, linear): 4 x 4 pixels of the Vita's 960 x 544 picture, linear. vrw68-137 drew a texel a
 * Vita pixel, nearest: a quarter of the PSP's grain, averaged away by the eye (almost invisible).
 * Level: the PSP showed the finished 8888 picture from a 16-bit RGB565 display buffer (its display setup: format 0), the copy
 * dithered (matrix -4 0 -3 1 / 2 -2 3 -1 / -3 1 -4 0 / 3 -1 2 -2): about 3 levels darker and near black cut to
 * black, which kept most of the grain's +7 out of the shadows. Its mean is D - k (1 - D), k = 4/255 red and blue,
 * 2/255 green; the grain's table keeps it: each entry less k (not below 0), no pass of its own (vrw137's own
 * full-screen layer cost GPU at the truck). Offline on Adrenaline / vrw137d shots: the shadows as vrw137d's layer, ~1/255 off the PSP. */
/* the noise draw: S = min(1, 2 n v) per channel (n the filtered noise, v the vertex colour +14),
 * out = S x k / 255 + D x d / 255 (d per channel; one grey d is the table's alpha) */
static int pfx_grain_baked(const uint8_t lut[256][4], const vrw_fx_draw_state *blend, unsigned u0, unsigned v0);
static int pfx_noise(const uint8_t v[4], float k, const uint8_t d[4], unsigned u0, unsigned v0, int baked_ok, int out_offset){
    static const float out565[3] = { 4.0f, 2.0f, 4.0f };   /* vrw138: the PSP output's offset (above) */
    static uint8_t lut[256][4];
    const int grey = (d[0] == d[1] && d[1] == d[2]) || PFX_OFF_FIGHTFILM(pfx_mode());   /* vrw168: menu 6, no tint multiply */
    for (int i = 0; i < 256; i++) {
        for (int c = 0; c < 3; c++) { float s = 2.0f * (float)i * (float)v[c] / (255.0f * 255.0f); if (s > 1.0f) s = 1.0f; float q = s * k - (out_offset ? out565[c] : 0.0f); lut[i][c] = pfx_u8(q > 0.0f ? q : 0.0f); }
        lut[i][3] = grey ? (PFX_OFF_FIGHTFILM(pfx_mode()) ? 255 : d[0]) : 255;
    }
    if (!grey) {   /* D x d first (a multiply), then the noise added */
        const vrw_fx_draw_state m = pfx_blend(VRW_FXB_ZERO, VRW_FXB_SRC_COLOUR, VRW_FXE_ADD);
        const uint8_t dc[4] = { d[0], d[1], d[2], 255 };
        vrw_fx_plain();
        if (!vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, dc, &m)) return 0;
        PFX.grain_premul++;
    }
    vrw_fx_draw_state s = pfx_blend(VRW_FXB_ONE, grey ? VRW_FXB_SRC_ALPHA : VRW_FXB_ONE, VRW_FXE_ADD);
    if (baked_ok && !PFX_GRAIN_OLD(pfx_mode()) && pfx_grain_baked((const uint8_t (*)[4])lut, &s, u0, v0)) return 1;   /* vrw100 */
    s.image = PFX_IMG_NOISE + 1; s.filter = VRW_FXS_LINEAR; s.addr_u = s.addr_v = VRW_FXS_WRAP;
    vrw_fx_plain();
    /* a texel PFX_GRAIN_TEXEL x PFX_GRAIN_TEXEL screen pixels from (u0, v0), linear, the texture repeated (vrw138) */
    const float n = (float)PFX_NOISE, w = (float)(PFX_PICTURE_W / PFX_GRAIN_TEXEL), h = (float)(PFX_PICTURE_H / PFX_GRAIN_TEXEL);
    const int ok = vrw_fx_program(VRW_FXP_LUT_CHANNEL, lut, NULL, 0)
                   && vrw_fx_quad(0, 0, 1, 1, (float)u0 / n, (float)v0 / n, ((float)u0 + w) / n, ((float)v0 + h) / n, pfx_white, &s);
    vrw_fx_plain();
    return ok;
}
/* vrw100: the grain's noise with its table already applied (the effect image PFX_IMG_GRAIN, made once, the
 * driver's swizzled copy): drawn as a plain textured quad, no dependent read of the table per pixel (vrw99d at
 * the truck: the grain alone cost the frame 4.1 ms). The same texels as LUT_CHANNEL makes from the noise and
 * the table (nearest, one texel a pixel), so the same pixels. Made for the table of the first call; a call
 * with another table draws the old way (counted). */
/* vrw103 (diagnostic): the baked grain 1 byte a texel: the noise's levels as indices, the table as the palette
 * (the same texels); swz 0 rows (vrw_fx_image_lock), 1 the backend's swizzled order */
static int pfx_grain_p8(const uint8_t lut[256][4], int swz){
    static int st[2];
    if (st[swz] == 0) {
        st[swz] = -1;
        if (swz) st[swz] = vrw_fx_image_p8(PFX_IMG_GRAIN_P8S, pfx_noise_g, lut, PFX_NOISE, PFX_NOISE) ? 1 : -1;
        else {
            uint8_t *pal = NULL, *t = vrw_fx_image_lock(PFX_IMG_GRAIN_P8, VRW_FXI_P8, PFX_NOISE, PFX_NOISE, &pal);
            if (t && pal) { memcpy(pal, lut, 1024u); memcpy(t, pfx_noise_g, PFX_NOISE * PFX_NOISE); st[swz] = vrw_fx_image_unlock(PFX_IMG_GRAIN_P8) ? 1 : -1; }
        }
        fprintf(stderr, "VRW POSTFX grain p8 %s %s\n", swz ? "swizzled" : "rows", st[swz] > 0 ? "made" : "refused");
    }
    return st[swz] > 0;
}
static int pfx_grain_baked(const uint8_t lut[256][4], const vrw_fx_draw_state *blend, unsigned u0, unsigned v0){
    if (PG.state == 0) {
        PG.state = -1;
        uint8_t *img = malloc(PFX_NOISE * PFX_NOISE * 4u);
        if (!img) return 0;
        for (unsigned k = 0; k < PFX_NOISE * PFX_NOISE; k++) memcpy(img + 4u * k, lut[pfx_noise_g[k]], 4);   /* pfx_init's noise, kept */
        const int ok = vrw_fx_image(PFX_IMG_GRAIN, img, PFX_NOISE, PFX_NOISE);
        free(img);
        if (!ok) return 0;
        memcpy(PG.lut, lut, sizeof PG.lut); PG.state = 1;
        fprintf(stderr, "VRW POSTFX grain baked\n");
    }
    if (PG.state < 0) return 0;
    if (memcmp(PG.lut, lut, sizeof PG.lut) != 0) { PG.other_table++; return 0; }
    vrw_fx_draw_state s = *blend;
    /* vrw103 (diagnostic): a noise texel a screen pixel, nearest; 0 the 4-byte image, 1 / 2 the 1-byte image (rows /
     * swizzled), 3 no image read: the shader's own noise x the table's top entry (the table is linear: S x k) */
    const unsigned gk = pfx_mode() == 0u ? 0u : PFX_GRAIN_KIND(pfx_mode());   /* vrw138: the 4-byte image by default (filtered) */
    unsigned img = PFX_IMG_GRAIN;
    if ((gk == 1u || gk == 2u) && pfx_grain_p8(lut, gk == 2u)) img = gk == 2u ? PFX_IMG_GRAIN_P8S : PFX_IMG_GRAIN_P8;
    s.image = (uint8_t)(img + 1u); s.filter = VRW_FXS_LINEAR; s.addr_u = s.addr_v = VRW_FXS_WRAP;   /* vrw138: linear */
    vrw_fx_plain();
    const uint8_t *col = pfx_white;
    if (gk == 3u && vrw_fx_program(VRW_FXP_NOISE, NULL, NULL, 0)) col = lut[255];
    const float n = (float)PFX_NOISE, w = (float)(PFX_PICTURE_W / PFX_GRAIN_TEXEL), h = (float)(PFX_PICTURE_H / PFX_GRAIN_TEXEL);   /* vrw138 */
    const int ok = vrw_fx_quad(0, 0, 1, 1, (float)u0 / n, (float)v0 / n, ((float)u0 + w) / n, ((float)v0 + h) / n, col, &s);
    vrw_fx_plain();
    if (ok) PG.drawn++;
    return ok;
}
/* 088EA1A4: the shake (0886E848: the base amount + the list's, at most 1) */
static void pfx_jitter(void){
    float v = pfx_rdf(PFX_SHAKE + 4u);
    uint32_t n = rd32(PFX_SHAKE);
    for (unsigned guard = 0; n && guard < 256u; guard++, n = rd32(n + 0x50u)) v += pfx_rdf(n + 0x70u);
    if (v > 1.0f) v = 1.0f;
    if (!(v >= 0.01f)) return;
    const float r1 = (float)(pfx_rand() & 0x1FFu) * 0.0019569471f, r2 = (float)(pfx_rand() & 0x1FFu) * 0.0019569471f;
    const int top = (int16_t)(int)(v * 25.0f * powf(r1, 3.0f)), bot = 0x98 - (int16_t)(int)(v * 25.0f * powf(r2, 3.0f));
    unsigned src = 0;
    /* the screen squashed into 152 rows, then rows top..bot of that over the whole screen: the
     * screen's v = row / 152 (one draw; the PSP filtered twice) */
    const vrw_fx_draw_state s = pfx_blend(VRW_FXB_SRC_ALPHA, VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_FXE_ADD);
    static const uint8_t c[4] = { 255, 255, 255, 0xA0 };
    int ok = vrw_fx_snapshot(&src) && vrw_fx_source(src, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP);
    vrw_fx_alpha_one(1);   /* the screen's colour, the vertex alpha (TCC RGB) */
    ok = ok && vrw_fx_quad(0, 0, 1, 1, 0, (float)top / 152.0f, 1, (float)bot / 152.0f, c, &s);
    vrw_fx_plain();
    if (ok) PFX.jitter++; else PFX.jitter_refused++;
}
/* ---- 0886DAC0(dt, object): dust and scratches (vrw31). 0886E224 calls it with the object
 * *089EED08 when there is one; 088EA4D0 calls 0886E224 after the grain's first draw, with dt
 * when it shakes the screen, else with 0 (no new dust, the scratches drawn and not moved).
 * The object (the game's, PSP memory; read and written as the game does): +44 the raster (an
 * atlas: dust cells 8 x 8 at u 24..32, scratch columns 8 wide at u 0, 8, 16); +48 / +4C the
 * dust's rate from the global intensity 089EED0C, +50 the dust's size, +54 / +58 the scratches'
 * rate, +5C drift, +60 length, +64 width, +68 sway, +6C scroll speed, +70 sway speed, +74 / +78
 * the two rates' remainders, +7C six scratch slots of 0x24 (+0 on, +4 x, +8 x speed, +C column,
 * +10 grey, +14 length, +18 scroll, +1C / +20 sway phases). Grey of a quad: (64..191) x the
 * global 089EED10. Drawn: destination - source x destination (the GE's reverse subtract with
 * source factor "destination colour", fixed white for the destination), the texture by the
 * vertex colour doubled (the grain left FRAGMENT_2X on): here the vertex colour is doubled
 * (clamped: the same where the doubled grey stays below 1). No depth test. Own random numbers
 * (the game's 0894FDD8 is not moved). */
#define PFX_DUST_LEVEL 0x089EED0Cu   /* the global intensity */
#define PFX_DUST_GREY 0x089EED10u    /* the global brightness of the dust */
static uint8_t pfx_grey2(float g){ const float v = 2.0f * g; return (uint8_t)(v >= 255.0f ? 255.0f : v <= 0.0f ? 0.0f : v); }
static void pfx_dust(float dt, uint32_t o){
    if (!o) return;
    const float level = pfx_rdf(PFX_DUST_LEVEL), grey = pfx_rdf(PFX_DUST_GREY);
    float a = (level - pfx_rdf(o + 0x48u)) * pfx_rdf(o + 0x4Cu); if (a < 0.0f) a = 0.0f;
    a += pfx_rdf(o + 0x74u);
    float b = (level - pfx_rdf(o + 0x54u)) * pfx_rdf(o + 0x58u); if (b < 0.0f) b = 0.0f;
    int n = (int)a;
    pfx_wrf(o + 0x78u, pfx_rdf(o + 0x78u) + b * dt);
    pfx_wrf(o + 0x74u, a - (float)n);
    if (n > 8) n = 8;
    if (dt == 0.0f) n = 0;
    const uint32_t raster = rd32(o + 0x44u);
    const float tw = raster ? (float)rd32(raster + 0x0Cu) : 0.0f, th = raster ? (float)rd32(raster + 0x10u) : 0.0f;
    const int drawable = raster && tw > 0.0f && th > 0.0f;
    /* the render states the draws use, put back after */
    static const uint32_t rs[9] = { 1u, 3u, 4u, 6u, 8u, 9u, 10u, 11u, 12u };
    uint32_t saved[9];
    for (unsigned i = 0; i < 9u; i++) if (!vrw_state_get(rs[i], &saved[i])) saved[i] = 0;
    if (drawable) {
        vrw_fx_plain();
        (void)vrw_state_set(1u, raster); (void)vrw_state_set(6u, 0u); (void)vrw_state_set(8u, 0u); (void)vrw_state_set(9u, 2u);
        (void)vrw_state_set(10u, 9u); (void)vrw_state_set(11u, 2u); (void)vrw_state_set(12u, 1u);   /* DESTCOLOR, ONE */
        (void)vrw_blend_equation(VRW_BLEND_EQ_REVERSE_SUBTRACT);
    }
    if (n > 0 && drawable) {   /* the dust: n turned squares at random places */
        vrw_im2d_vertex v[32]; uint16_t ix[48];
        (void)vrw_state_set(3u, 1u); (void)vrw_state_set(4u, 1u);   /* wrap (08982CA8(0, 0)) */
        for (int i = 0; i < n; i++) {
            const float v0 = (float)((pfx_rand() & 15u) * 8u);
            const float x = (float)(pfx_rand() % 480u), y = (float)(pfx_rand() % 272u);
            const float r = (float)(pfx_rand() & 0xFFu) / 255.0f * pfx_rdf(o + 0x50u);
            const float ang = (float)(pfx_rand() & 0xFFu) * 0.024543693f, s = sinf(ang) * r, c = cosf(ang) * r;
            const uint8_t g = pfx_grey2((float)((pfx_rand() & 0x7Fu) + 0x40u) * grey);
            const float px[4] = { x + s, x + c, x - s, x - c }, py[4] = { y + c, y - s, y - c, y + s };
            const float pu[4] = { 24.0f, 32.0f, 32.0f, 24.0f }, pv[4] = { v0, v0, v0 + 8.0f, v0 + 8.0f };
            for (int k = 0; k < 4; k++) {
                vrw_im2d_vertex *q = &v[4 * i + k];
                q->u = pu[k] / tw; q->v = pv[k] / th; q->rgba[0] = q->rgba[1] = q->rgba[2] = q->rgba[3] = g;
                q->x = px[k]; q->y = py[k]; q->z = 0.0f;
            }
            const uint16_t b0 = (uint16_t)(4 * i);
            uint16_t *t = ix + 6 * i; t[0] = b0; t[1] = (uint16_t)(b0 + 1u); t[2] = (uint16_t)(b0 + 2u); t[3] = b0; t[4] = (uint16_t)(b0 + 2u); t[5] = (uint16_t)(b0 + 3u);
        }
        if (vrw_im2d(3u, v, (uint32_t)(4 * n), ix, (uint32_t)(6 * n), 0.0f, 1.0f)) pfx_dust_quads += (uint64_t)n; else pfx_dust_refused_draw++;
    }
    /* the scratches: move the live ones, draw them as full-height strips */
    vrw_im2d_vertex sv[24]; uint16_t six[36]; int live = 0;
    for (int k = 0; k < 6; k++) {
        const uint32_t s = o + 0x7Cu + 0x24u * (uint32_t)k;
        if (!rd8(s)) continue;
        const float sway = pfx_rdf(o + 0x70u), pos = pfx_rdf(s + 0x18u) + dt * pfx_rdf(o + 0x6Cu);
        pfx_wrf(s + 0x18u, pos);
        pfx_wrf(s + 0x1Cu, pfx_rdf(s + 0x1Cu) + dt * 6.7f * sway);
        pfx_wrf(s + 0x20u, pfx_rdf(s + 0x20u) + dt * 3.17f * sway);
        pfx_wrf(s + 0x04u, pfx_rdf(s + 0x04u) + pfx_rdf(s + 0x08u) * dt);
        if (pos >= 128.0f) { wr8(s, 0u); continue; }
        const float col = (float)(rd32(s + 0x0Cu) * 8u), xs = pfx_rdf(s + 0x04u) + sinf(pfx_rdf(s + 0x1Cu)) * sinf(pfx_rdf(s + 0x20u)) * pfx_rdf(o + 0x68u);
        const float half = pfx_rdf(o + 0x64u) * 0.5f, va = (float)(int)pos, vb = (float)(int)(pos + pfx_rdf(s + 0x14u));
        const uint8_t g = pfx_grey2((float)rd32(s + 0x10u));
        const float px[4] = { xs - half, xs + half, xs + half, xs - half }, py[4] = { 0.0f, 0.0f, 272.0f, 272.0f };
        const float pu[4] = { col, col + 8.0f, col + 8.0f, col }, pv[4] = { va, va, vb, vb };
        for (int j = 0; j < 4; j++) {
            vrw_im2d_vertex *q = &sv[4 * live + j];
            q->u = pu[j] / (tw > 0.0f ? tw : 1.0f); q->v = pv[j] / (th > 0.0f ? th : 1.0f); q->rgba[0] = q->rgba[1] = q->rgba[2] = q->rgba[3] = g;
            q->x = px[j]; q->y = py[j]; q->z = 0.0f;
        }
        const uint16_t b0 = (uint16_t)(4 * live);
        uint16_t *t = six + 6 * live; t[0] = b0; t[1] = (uint16_t)(b0 + 1u); t[2] = (uint16_t)(b0 + 2u); t[3] = b0; t[4] = (uint16_t)(b0 + 2u); t[5] = (uint16_t)(b0 + 3u);
        live++;
    }
    if (live && drawable) {
        (void)vrw_state_set(3u, 3u); (void)vrw_state_set(4u, 3u);   /* clamp (08982CA8(1, 1)) */
        if (vrw_im2d(3u, sv, (uint32_t)(4 * live), six, (uint32_t)(6 * live), 0.0f, 1.0f)) pfx_scratch_draws += (uint64_t)live; else pfx_dust_refused_draw++;
    }
    if (drawable) {
        (void)vrw_blend_equation(VRW_BLEND_EQ_ADD);
        for (unsigned i = 0; i < 9u; i++) (void)vrw_state_set(rs[i], saved[i]);
    }
    /* new scratches, one for each whole unit of the rate */
    for (float r = pfx_rdf(o + 0x78u); r > 1.0f; r = pfx_rdf(o + 0x78u)) {
        pfx_wrf(o + 0x78u, r - 1.0f);
        int free_slot = -1;
        for (int k = 0; k < 6 && free_slot < 0; k++) if (!rd8(o + 0x7Cu + 0x24u * (uint32_t)k)) free_slot = k;
        if (free_slot < 0) continue;
        const uint32_t s = o + 0x7Cu + 0x24u * (uint32_t)free_slot;
        const float len = pfx_rdf(o + 0x60u);
        wr8(s, 1u);
        pfx_wrf(s + 0x04u, (float)(pfx_rand() % 480u));
        pfx_wrf(s + 0x14u, len); pfx_wrf(s + 0x18u, -len);
        wr32(s + 0x0Cu, pfx_rand() % 3u);
        pfx_wrf(s + 0x1Cu, (float)(pfx_rand() & 0xFFu) * 0.024543693f);
        pfx_wrf(s + 0x20u, (float)(pfx_rand() & 0xFFu) * 0.024543693f);
        pfx_wrf(s + 0x08u, ((float)(pfx_rand() & 0xFFu) * 0.007843138f - 1.0f) * pfx_rdf(o + 0x5Cu));
        wr32(s + 0x10u, (uint32_t)(int)((float)((pfx_rand() & 0x7Fu) + 0x40u) * grey));
    }
}
static void pfx_grain(float dt, uint32_t obj, uint32_t cam, uint32_t shake, int always){
    if (!obj) return;
    float s = pfx_rdf(obj + 0x18u);
    if (!always && !(s > 0.0f)) return;
    if (PFX_OFF_GRAIN(pfx_mode())) return;   /* vrw99 (diagnostic): the strength's decay below not run either; vrw168: also menu 7 */
    if (!always && PFX_OFF_FIGHTFILM(pfx_mode())) return;   /* vrw168: menu 6, the static's own call (088EA824) */
    if (!pfx_init()) { PFX.grain_refused++; return; }
    if (!cam) PFX.grain_syncfx++;   /* the loading thread (088E7F8C): not in a frame of the driver */
    else {
        uint8_t v[4], d[4];
        pfx_colour(rd32(obj + 0x14u), v); pfx_colour(rd32(obj + 0x10u), d);
        pfx_diag_v = rd32(obj + 0x14u); pfx_diag_d = rd32(obj + 0x10u); if (s > pfx_diag_s) pfx_diag_s = s;
        const unsigned u0 = pfx_rand() & (PFX_NOISE - 1u), v0 = pfx_rand() & (PFX_NOISE - 1u);
        if (vrw_fx_on_screen() && pfx_noise(v, 32.0f, d, u0, v0, 1, 1)) PFX.grain++; else PFX.grain_refused++;
        if (shake & 0xFFu) pfx_jitter();
        pfx_dust((shake & 0xFFu) ? dt : 0.0f, rd32(PFX_DUST));   /* 0886E224 -> 0886DAC0 (vrw31) */
        s = pfx_rdf(obj + 0x18u);
        if (s > 0.0f && !PFX_OFF_FIGHTFILM(pfx_mode())) {   /* the static: S x s + D x (1 - s); vrw168: not in menu 6 */
            const uint32_t k = (uint32_t)(s * 255.0f);
            const uint8_t dk[4] = { (uint8_t)(255u - k), (uint8_t)(255u - k), (uint8_t)(255u - k), 255 };
            if (vrw_fx_on_screen() && pfx_noise(v, (float)k, dk, u0, v0, 0, 0)) PFX.grain_static++; else PFX.grain_refused++;
        }
        pfx_filter = VRW_FXS_LINEAR; pfx_wrap = VRW_FXS_WRAP;   /* 08982CD4(1, 1), 08982CA8(0, 0) */
    }
    s = pfx_rdf(obj + 0x18u) - dt * 0.75f;
    pfx_wrf(obj + 0x18u, s <= 0.0f ? 0.0f : s);
}
void vrw_game_pfx_grain_always(float dt, uint32_t obj, uint32_t cam, uint32_t shake){ pfx_grain(dt, obj, cam, shake, 1); }
void vrw_game_pfx_grain(float dt, uint32_t obj, uint32_t cam, uint32_t shake){ pfx_grain(dt, obj, cam, shake, 0); }

/* ---- 088E9438(object, camera, width, colour): the vignette ---- */
void vrw_game_pfx_vignette(uint32_t obj, uint32_t cam, uint32_t width, uint32_t colour){
    (void)obj; (void)cam;
    if (PFX_OFF_ALL(pfx_mode())) return;   /* vrw99 (diagnostic) */
    if (!pfx_init() || !vrw_fx_on_screen()) { PFX.vignette_refused++; return; }
    const float w = (float)(int16_t)width, ax = w / 480.0f, ay = w / 272.0f, bx = 1.0f - ax, by = 1.0f - ay;
    /* the game's 36 sprites as 8 rectangles: corners sample a quarter of the texture each,
     * the edges the texture's middle column / row (u or v = 8 of 16) */
    static const float h = 0.5f;
    const float r[8][8] = {
        { 0, 0, ax, ay, 0, 0, h, h }, { bx, 0, 1, ay, h, 0, 1, h }, { 0, by, ax, 1, 0, h, h, 1 }, { bx, by, 1, 1, h, h, 1, 1 },
        { ax, 0, bx, ay, h, 0, h, h }, { ax, by, bx, 1, h, h, h, 1 }, { 0, ay, ax, by, 0, h, h, h }, { bx, ay, 1, by, h, h, 1, h },
    };
    vrw_fx_vertex q[32]; uint16_t ix[48];
    uint8_t c[4]; pfx_colour(colour, c);
    for (unsigned k = 0; k < 8u; k++) {
        const float *e = r[k];
        const float p[4][4] = { { e[0], e[1], e[4], e[5] }, { e[2], e[1], e[6], e[5] }, { e[2], e[3], e[6], e[7] }, { e[0], e[3], e[4], e[7] } };
        for (unsigned j = 0; j < 4u; j++) { q[4 * k + j].x = p[j][0]; q[4 * k + j].y = p[j][1]; q[4 * k + j].u = p[j][2]; q[4 * k + j].v = p[j][3]; memcpy(q[4 * k + j].rgba, c, 4); }
        static const uint16_t qi[6] = { 0, 1, 2, 0, 2, 3 };
        for (unsigned j = 0; j < 6u; j++) ix[6 * k + j] = (uint16_t)(4u * k + qi[j]);
    }
    vrw_fx_draw_state s = pfx_blend(VRW_FXB_SRC_ALPHA, VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_FXE_ADD);
    s.image = PFX_IMG_VIGNETTE + 1; s.filter = pfx_filter; s.addr_u = s.addr_v = pfx_wrap;
    vrw_fx_plain();
    if (vrw_fx_draw(q, 32, ix, 48, &s)) PFX.vignette++; else PFX.vignette_refused++;
}

/* ---- 088E8DB8(dt, object, camera): the bloom ---- */
/* 088656B0(dt, zone, camera matrix): the zone's weight; fades +A8 (state) / +AC (amount) */
static float pfx_zone_weight(float dt, uint32_t z, uint32_t m){
    const int32_t state = (int32_t)rd32(z + 0xA8u);
    float w = 1.0f;
    if (state == 0) return 0.0f;
    if (state == 1 || state == 3) {
        const float rate = pfx_rdf(z + 0xA4u);
        float a = pfx_rdf(z + 0xACu) + (state == 1 ? dt * rate : -dt * rate);
        pfx_wrf(z + 0xACu, a);
        if (state == 1 && (a >= 1.0f || rate == 0.0f)) { a = 1.0f; pfx_wrf(z + 0xACu, a); wr32(z + 0xA8u, 2u); }
        if (state == 3 && (a <= 0.0f || rate == 0.0f)) { a = 0.0f; pfx_wrf(z + 0xACu, a); wr32(z + 0xA8u, 0u); }
        w = sinf(a * 3.14159f * 0.5f);
    } else if (state == 2 && rd32(z + 0xA0u)) { pfx_wrf(z + 0xACu, 1.0f); wr32(z + 0xA8u, 3u); }
    const uint32_t by_distance = rd32(z + 0x78u), by_view = rd32(z + 0x88u);
    float d[3] = { 0, 0, 0 };
    if (by_distance || by_view) {
        const uint32_t o = rd32(z + 0x38u);
        for (unsigned i = 0; i < 3u; i++) d[i] = pfx_rdf(o + 0x40u + 4u * i) - pfx_rdf(m + 0x30u + 4u * i);
    }
    if (by_distance) {
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (!(d2 < pfx_rdf(z + 0x80u))) return 0.0f;
        const float inner = pfx_rdf(z + 0x84u);
        w *= 1.0f - (sqrtf(d2) - inner) / (pfx_rdf(z + 0x7Cu) - inner);
    }
    if (by_view) {
        float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l > 0.0f) l = 1.0f / l;
        const float c = d[0] * l * pfx_rdf(m + 0x20u) + d[1] * l * pfx_rdf(m + 0x24u) + d[2] * l * pfx_rdf(m + 0x28u);
        if (c < 0.0f) return 0.0f;
        w *= powf(c, pfx_rdf(z + 0x8Cu));
    }
    return w;
}
/* 08865950(dt, camera matrix): the zones sorted by +40 when flagged (list link +B0), then each
 * zone that weighs moves the parameters towards its own (+44 threshold, +64 colour, +50 blur) */
static void pfx_zones(float dt, uint32_t m){
    if (rd8(PFX_ZONES + 4u)) {
        wr8(PFX_ZONES + 4u, 0);
        uint32_t z = rd32(PFX_ZONES), head = 0;
        for (unsigned guard = 0; z && guard < 1024u; guard++) {
            const uint32_t next = rd32(z + 0xB0u);
            if (!head || pfx_rdf(z + 0x40u) < pfx_rdf(head + 0x40u)) { wr32(z + 0xB0u, head); head = z; }
            else {
                uint32_t prev = head, at = rd32(head + 0xB0u);
                while (at && pfx_rdf(at + 0x40u) < pfx_rdf(z + 0x40u)) { prev = at; at = rd32(at + 0xB0u); }
                wr32(z + 0xB0u, at); wr32(prev + 0xB0u, z);
            }
            z = next;
        }
        wr32(PFX_ZONES, head);
    }
    static const struct { uint32_t on, from, to, n; } G[3] = { { 0x44u, 0x48u, 0x38u, 2u }, { 0x64u, 0x68u, 0x40u, 4u }, { 0x50u, 0x54u, 0x50u, 4u } };
    uint32_t z = rd32(PFX_ZONES);
    for (unsigned guard = 0; z && guard < 1024u; guard++, z = rd32(z + 0xB0u)) {
        const float w = pfx_zone_weight(dt, z, m);
        if (!(w > 0.0f)) continue;
        for (unsigned g = 0; g < 3u; g++) {
            if (!rd32(z + G[g].on)) continue;
            for (unsigned i = 0; i < G[g].n; i++) {
                const uint32_t p = PFX_GLOBALS + G[g].to + 4u * i;
                const float cur = pfx_rdf(p);
                pfx_wrf(p, (pfx_rdf(z + G[g].from + 4u * i) - cur) * w + cur);
            }
        }
        PFX.zones++;
    }
}
static uint8_t pfx_byte(float v){ const int i = (int)v; return (uint8_t)pfx_clampi(i, 0, 255); }
void vrw_game_pfx_bloom(float dt, uint32_t obj, uint32_t cam){
    (void)obj;
    if (!pfx_init() || !cam) { PFX.bloom_refused++; return; }
    /* the defaults: threshold 0.4, 0.3; colour 1, 1, 1; strength 1; 6 samples, weight 1, radius 1.5, turn 0 */
    static const float def[10] = { 0.4f, 0.3f, 1, 1, 1, 1, 6, 1, 1.5f, 0 };
    for (unsigned i = 0; i < 10u; i++) pfx_wrf(PFX_GLOBALS + 0x38u + 4u * i, def[i]);
    const uint32_t frame = rd32(cam + 4u);
    if (frame) pfx_zones(dt, frame + 0x10u);   /* the camera frame's matrix: at +20, position +30 */
    float P[10];
    for (unsigned i = 0; i < 10u; i++) P[i] = pfx_rdf(PFX_GLOBALS + 0x38u + 4u * i);
    if (P[6] < 1.0f) { P[6] = 1.0f; pfx_wrf(PFX_GLOBALS + 0x50u, 1.0f); }   /* 088E8AEC keeps the samples >= 1 */
    if (PFX_OFF_BLOOM(pfx_mode())) return;   /* vrw99 (diagnostic): the zones and parameters as always, nothing drawn */
    /* 088E814C's colours (x 128: vertex 0x80 is 1.0 under 2X) */
    const uint8_t fix_src = pfx_byte(P[0] * P[1] * 128.0f), fix_dst = pfx_byte(P[1] * 128.0f);
    const uint8_t tint[4] = { pfx_byte(P[2] * P[5] * 128.0f), pfx_byte(P[3] * P[5] * 128.0f), pfx_byte(P[4] * P[5] * 128.0f), 255 };
    const int n = (int)(P[6] + 0.5f);
    const uint8_t spoke = pfx_byte(P[8] * P[7] * 2.0f * 3.14159f / P[6] * 128.0f);
    static const float two[4] = { 2, 2, 2, 2 };
    unsigned src = VRW_FX_FROM_PICTURE;
    if (!vrw_fx_screen_source(&src)) { PFX.bloom_refused++; return; }   /* the picture, or what a screen pass before holds */
    int ok = 1;
    static uint8_t thr[256][4];
    for (int i = 0; i < 256; i++) { const float s = (float)i * 2.0f > 255.0f ? 255.0f : (float)i * 2.0f; for (int c = 0; c < 3; c++) thr[i][c] = pfx_u8(s * (float)fix_src / 255.0f); thr[i][3] = 255; }
    const uint8_t grey_dst[4] = { fix_dst, fix_dst, fix_dst, 255 }, black[4] = { 0, 0, 0, 255 };
    const vrw_fx_draw_state mul = pfx_blend(VRW_FXB_ZERO, VRW_FXB_SRC_COLOUR, VRW_FXE_ADD), rsub = pfx_blend(VRW_FXB_ONE, VRW_FXB_ONE, VRW_FXE_REVERSE_SUBTRACT),
                            add = pfx_blend(VRW_FXB_ONE, VRW_FXB_ONE, VRW_FXE_ADD), screen = pfx_blend(VRW_FXB_ONE_MINUS_DST_COLOUR, VRW_FXB_ONE, VRW_FXE_ADD);
    /* C (60 x 34 of the game, half of B) sits in A at 8, 8 inside a black frame: the PSP's guard bands */
    const float cx0 = 8.0f / 480.0f, cy0 = 8.0f / 272.0f, cx1 = 128.0f / 480.0f, cy1 = 76.0f / 272.0f;
    /* 1. A (half size) = min(1, 2 x the screen) */
    ok = ok && vrw_fx_begin(VRW_FX_TARGET0 + pfx_bloom_a, 0, NULL) && vrw_fx_source(src, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)
         && vrw_fx_program(VRW_FXP_CONST, NULL, two, 0) && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, pfx_white, &pfx_opaque);
    vrw_fx_plain();
    /* 2. B (quarter) = A, then B x (+60) - min(1, 2 A) x (+58) */
    ok = ok && vrw_fx_begin(VRW_FX_TARGET0 + pfx_bloom_b, 0, NULL) && vrw_fx_source(VRW_FX_TARGET0 + pfx_bloom_a, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)
         && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, pfx_white, &pfx_opaque);
    vrw_fx_plain();
    ok = ok && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, grey_dst, &mul);
    ok = ok && vrw_fx_source(VRW_FX_TARGET0 + pfx_bloom_a, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP) && vrw_fx_program(VRW_FXP_LUT_RGB, thr, NULL, 0)
         && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, pfx_white, &rsub);
    vrw_fx_plain();
    /* 3. C = B halved, in A */
    ok = ok && vrw_fx_begin(VRW_FX_TARGET0 + pfx_bloom_a, 0, NULL) && vrw_fx_quad(0, 0, cx1 + cx0, cy1 + cy0, 0, 0, 1, 1, black, &pfx_opaque)
         && vrw_fx_source(VRW_FX_TARGET0 + pfx_bloom_b, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP) && vrw_fx_quad(cx0, cy0, cx1, cy1, 0, 0, 1, 1, pfx_white, &pfx_opaque);
    vrw_fx_plain();
    /* 4. B += n copies of C at radius R (game pixels of B: 120 x 68), turned by +5C; colour x 2 */
    ok = ok && vrw_fx_begin(VRW_FX_TARGET0 + pfx_bloom_b, 0, NULL) && vrw_fx_source(VRW_FX_TARGET0 + pfx_bloom_a, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)
         && vrw_fx_program(VRW_FXP_CONST, NULL, two, 0);
    const uint8_t sc[4] = { spoke, spoke, spoke, 255 };
    float a = -(P[9] * 3.14159f * 2.0f + 0.1f);
    for (int k = 0; ok && k < n && k < 64; k++, a -= 6.28318f / P[6]) {
        const float dx = sinf(a) * P[8] / 120.0f, dy = cosf(a) * P[8] / 68.0f;
        ok = vrw_fx_quad(dx, dy, 1.0f + dx, 1.0f + dy, cx0, cy0, cx1, cy1, sc, &add);
    }
    vrw_fx_plain();
    /* 5. the screen: S (1 - D) + D with S = B x tint x 2 */
    ok = ok && vrw_fx_snapshot(NULL) && vrw_fx_source(VRW_FX_TARGET0 + pfx_bloom_b, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)
         && vrw_fx_program(VRW_FXP_CONST, NULL, two, 0) && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, tint, &screen);
    vrw_fx_plain();
    pfx_filter = VRW_FXS_LINEAR;   /* 08982CD4(1, 1) */
    if (ok) PFX.bloom++; else PFX.bloom_refused++;
}

/* ---- 088E7620(extent) / 088E76D8: the wave's texture (the grid itself is the game's Im2D) ---- */
void vrw_game_pfx_wave_begin(uint32_t extent){
    unsigned src = 0;
    if (!extent || !native(extent, 12u) || !pfx_init()) { PFX.wave_refused++; return; }
    (void)vrw_state_set(1u, rd32(extent + 8u));   /* RwRenderStateSet(TEXTURERASTER, its raster), as the game's code */
    pfx_wrf(extent, 1.0f); pfx_wrf(extent + 4u, 1.0f);   /* the texture's extent in the units the grid's u, v are given in */
    if (!vrw_fx_snapshot(&src) || !vrw_fx_source(src, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)) { vrw_fx_plain(); PFX.wave_refused++; return; }
    vrw_fx_alpha_one(1);   /* the screen's colour, the vertex alpha (TCC RGB) */
    PFX.wave++;
}
void vrw_game_pfx_wave_end(uint32_t extent){
    (void)extent;
    vrw_fx_plain();
    (void)vrw_state_set(1u, 0u);
}

/* ---- not drawn, counted ---- */
/* 088E79B8: the build label (its texture is the game's font output 0890E914; additive 0x0C) */
void vrw_game_pfx_label(uint32_t a){ (void)a; pfx_tick(); if (rd8(PFX_GLOBALS + 0x10u)) PFX.label_refused++; }
/* vrw50: 088E910C(obj, dst, w, h, stride), asked through the queue 088DC438 and
 * run at the frame's end (088DC508): the screen shrunk to w x h (a GE sprite into 0x04170000, bilinear,
 * alpha 255 by the stencil), then copied into dst, stride bytes a row. Two askers:
 *  - 088B4A2C: the inventory's status box, into the pixels of its raster (088B33CC: 128 x 64, 8888,
 *    the menu object +300). Under the driver the raster has no pixels in the game's memory (dst 0):
 *    stage_diag.c's 088B4A2C tells the raster (vrw_game_status_raster); the frame is shrunk into an
 *    effect target of twice the size and the raster shows it (vrw_texture_show_target). GPU only.
 *  - 088D9EBC: the save's picture, 144 x 80 into a buffer of the game (0xB400 bytes, 576 a row),
 *    written into the save later: the frame shrunk into an effect target of that size, its rows
 *    copied into the buffer once the GPU has drawn it (vrw_fx_target_read; written to the game, as
 *    it did).
 * The GE sprite and copy of 088E910C are not read or repeated. */
static uint32_t grab_status_raster;
static unsigned grab_status_target = VRW_FX_TARGET_COUNT, grab_save_target = VRW_FX_TARGET_COUNT;
static int grab_status_asked, grab_save_asked;
static uint64_t grab_status, grab_save;
/* stage_diag.c: 088B4A2C(menu) is about to ask for the status box */
void vrw_game_status_raster(uint32_t menu){ grab_status_raster = menu ? rd32(menu + 300u) : 0u; }
/* the frame so far, shrunk into target k (all of it), alpha 1; then the draws go on where they went */
static int grab_draw(unsigned k){
    unsigned src = VRW_FX_FROM_PICTURE;
    if (!vrw_fx_screen_source(&src) || vrw_fx_pass_room() < 2u) return 0;
    const int from_picture = src == VRW_FX_FROM_PICTURE;
    vrw_fx_alpha_one(1);
    const int ok = vrw_fx_begin(VRW_FX_TARGET0 + k, 0, NULL) && vrw_fx_source(src, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP)
                   && vrw_fx_quad(0, 0, 1, 1, 0, 0, 1, 1, pfx_white, &pfx_opaque);
    vrw_fx_alpha_one(0);
    vrw_fx_plain();
    if (from_picture) (void)vrw_fx_resume_picture(); else (void)vrw_fx_on_screen();
    return ok;
}
void vrw_game_pfx_grab(uint32_t obj, uint32_t dst, uint32_t w, uint32_t h, uint32_t stride){
    (void)obj;
    pfx_tick();
    if (grab_status_raster && w == 128u && h == 64u && dst == rd32(grab_status_raster + 4u)) {   /* the status box */
        if (!grab_status_asked) { grab_status_asked = 1; grab_status_target = vrw_fx_target_new(2u * w, 2u * h); }
        const int ok = grab_status_target < VRW_FX_TARGET_COUNT && grab_draw(grab_status_target)
                       && vrw_texture_show_target(grab_status_raster, VRW_FX_TARGET0 + grab_status_target, 0, 0, 2u * w, 2u * h);
        grab_status_raster = 0;
        if (ok) grab_status++; else PFX.grab_refused++;
        fprintf(stderr, "VRW GRAB status %s status=%llu save=%llu refused=%llu\n", ok ? "drawn" : "refused", (unsigned long long)grab_status, (unsigned long long)grab_save, (unsigned long long)PFX.grab_refused);
        return;
    }
    uint8_t *out = dst && w && h && w <= 256u && h <= 256u && stride >= 4u * w ? native(dst, (h - 1u) * stride + 4u * w) : NULL;
    if (!out) { PFX.grab_refused++; fprintf(stderr, "VRW GRAB refused dst=%08X %ux%u stride %u\n", (unsigned)dst, (unsigned)w, (unsigned)h, (unsigned)stride); return; }
    if (!grab_save_asked) { grab_save_asked = 1; grab_save_target = vrw_fx_target_new(w, h); }   /* the save's picture: one size (144 x 80) */
    const int ok = grab_save_target < VRW_FX_TARGET_COUNT && grab_draw(grab_save_target) && vrw_fx_target_read(VRW_FX_TARGET0 + grab_save_target, w, h, out, stride);
    if (ok) grab_save++; else PFX.grab_refused++;
    fprintf(stderr, "VRW GRAB save %s %ux%u status=%llu save=%llu refused=%llu\n", ok ? "drawn" : "refused", (unsigned)w, (unsigned)h, (unsigned long long)grab_status, (unsigned long long)grab_save, (unsigned long long)PFX.grab_refused);
}
