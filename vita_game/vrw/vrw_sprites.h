/* The Vita RenderWare driver: sprites in world space (vrw_sprites.c). Part of the driver's
 * interface (vrw_driver.h includes it); plain C values. */
#ifndef VRW_SPRITES_H
#define VRW_SPRITES_H
#include <stdint.h>
/* a sprite: two corners in world space. Drawn as the screen rectangle between their
 * projections by the current camera, at b's depth, texture (0, 0) at a and (1, 1) at b, one
 * colour (R, G, B, A bytes), with the current render states (raster, filter, addressing,
 * blend, z test / write, alpha test, stencil) into the current pass: an effect target while
 * a pass into one is open, else the camera's raster when it is the displayed one.
 * 1 = handled (drawn or counted) */
typedef struct { float a[3], b[3]; uint8_t rgba[4]; } vrw_sprite;
int vrw_sprites(const vrw_sprite *s, uint32_t n);
void vrw_sprites_report(void);
#endif
