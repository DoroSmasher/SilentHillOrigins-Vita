/* Screen effects, part 2 (postfx, step 1): what a frame's effects need besides vrw29's passes,
 * targets and programs (vrw_driver.h). Included by vrw_driver.h; implemented by vrw_fx2.c (and
 * vrw_fx_alpha_one in vrw_draw.c). Plain values only: the driver names nothing of the game.
 *
 *  - effect images: small textures the caller computes (RGBA bytes, 2^n sides, 8..512), kept by
 *    the driver for the run; an effect draw may sample one instead of a raster;
 *  - effect draws: triangles in the current pass with their own blend (factors and equation as
 *    given, the game's render states neither used nor changed), positions 0..1 of the pass's
 *    target (top left 0, 0), u, v 0..1 of what they sample: the effect source and program of
 *    vrw_fx_source / vrw_fx_program, or an image, or nothing (the vertex colour);
 *  - the frame so far as a source: vrw_fx_snapshot ends what was drawn so far for the screen into
 *    something the next draws can sample (the frame's picture, or one of two effect targets the
 *    driver made with vrw_fx_snapshot_targets) and starts a screen pass with it copied, so that an
 *    effect that reads the screen reads it as all earlier effects left it;
 *  - vrw_fx_on_screen: the next draws go to the screen (a screen pass started with a snapshot when
 *    the last pass drew into an effect target);
 *  - vrw_fx_alpha_one: a picture or effect target sampled with alpha 1 (its colour only). */
#ifndef VRW_FX2_H
#define VRW_FX2_H
#include <stdint.h>

/* blend factors and equations of an effect draw (the order of vrw_job.h's, checked in vrw_fx2.c) */
enum { VRW_FXB_ZERO, VRW_FXB_ONE, VRW_FXB_SRC_COLOUR, VRW_FXB_ONE_MINUS_SRC_COLOUR, VRW_FXB_SRC_ALPHA,
       VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_FXB_DST_COLOUR, VRW_FXB_ONE_MINUS_DST_COLOUR, VRW_FXB_DST_ALPHA,
       VRW_FXB_ONE_MINUS_DST_ALPHA };
enum { VRW_FXE_ADD, VRW_FXE_SUBTRACT, VRW_FXE_REVERSE_SUBTRACT };
/* sampling (vrw_fx_source, effect images) and programs (vrw_fx_program), as vrw_job.h numbers them */
enum { VRW_FXS_NEAREST = 0, VRW_FXS_LINEAR = 1 };
enum { VRW_FXS_WRAP = 0, VRW_FXS_MIRROR = 1, VRW_FXS_CLAMP = 2 };
enum { VRW_FXP_LUT_RGB = 1, VRW_FXP_LUT_CHANNEL = 2, VRW_FXP_CONST = 3, VRW_FXP_NOISE = 4, VRW_FXP_FOG_SLICE = 5 };   /* NOISE, FOG_SLICE: vrw_job.h; FOG_SLICE: channel = the slice 0..2, 3 = all three as one */
enum { VRW_FX_IMAGES = 8 };

typedef struct { float x, y, u, v; uint8_t rgba[4]; } vrw_fx_vertex;
typedef struct {
    uint8_t blend, src, dst, eq;      /* blend 0: the colour is written as it is */
    uint8_t image;                    /* 0 none; k + 1: effect image k (when the effect source is not a target) */
    uint8_t filter, addr_u, addr_v;   /* the image's sampling (VRW_FXS_*) */
    uint8_t rgb_only;                 /* 1: red, green and blue written, the target's alpha kept */
    uint8_t ztest;                    /* vrw110: 1 = depth tested at depth z (0 near .. 1 far, the 3D draws' depth): drawn where the picture is that far or
                                       * farther; vrw111: 2 = where it is nearer; never written */
    float z;
} vrw_fx_draw_state;

/* effect image k (0..VRW_FX_IMAGES-1): w x h RGBA bytes, rows of w; once (1 = kept, 0 = refused) */
int vrw_fx_image(unsigned k, const uint8_t *rgba, uint32_t w, uint32_t h);
/* an effect image the caller writes in place and may write again (the map's pictures): k as above,
 * format VRW_FXI_*, 2^n sides 8..512. lock: the texels to write
 * (row-major, rows of the format's bytes: P4 two texels a byte, the low nibble first) and, for P4 /
 * P8, *palette: its 16 / 256 RGBA entries; the first lock makes the image, later ones must ask the
 * same format and size (NULL = refused). unlock: the image is sampled as written (1 = done). A
 * frame still drawing may see the new texels: write only when the picture changed. */
enum { VRW_FXI_RGBA8888 = 0, VRW_FXI_P4 = 1, VRW_FXI_P8 = 2 };
uint8_t *vrw_fx_image_lock(unsigned k, unsigned format, uint32_t w, uint32_t h, uint8_t **palette);
int vrw_fx_image_unlock(unsigned k);
/* vrw103: effect image k as 1 byte a texel: w x h indices (row-major) into a 256-entry RGBA palette, kept by
 * the backend in its faster order; square 2^n sides 8..512; once (1 = kept, 0 = refused) */
int vrw_fx_image_p8(unsigned k, const uint8_t *index, const uint8_t palette[256][4], uint32_t w, uint32_t h);
/* an effect draw: n vertices (at most 64), ni indices into them (a triangle list, at most 192) */
int vrw_fx_draw(const vrw_fx_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, const vrw_fx_draw_state *s);
/* a rectangle: x0, y0 - x1, y1 of the target, sampling u0, v0 - u1, v1, one colour */
int vrw_fx_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const uint8_t rgba[4], const vrw_fx_draw_state *s);
/* the two effect targets the frame so far goes into when an effect reads it after another one
 * did: asked for here (vrw_fx_target_new) at w x h, the picture's size; once (1 = ready) */
int vrw_fx_snapshot_targets(uint32_t w, uint32_t h);
/* the frame so far as a source (*source: VRW_FX_FROM_PICTURE or a snapshot target, for
 * vrw_fx_source), a screen pass started with it copied; 1 = done, 0 = refused (counted) */
int vrw_fx_snapshot(unsigned *source);
/* the frame so far as a source for passes into effect targets: the picture while no screen pass
 * started (nothing changes), else a snapshot */
int vrw_fx_screen_source(unsigned *source);
int vrw_fx_on_screen(void);
void vrw_fx_alpha_one(int on);
#endif
