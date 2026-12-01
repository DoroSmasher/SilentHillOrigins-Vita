/* Claude 293 (D13): the game's flashlight as data for the native renderer.
 * Written on CPU0 when the game reaches a marker (prepare_flash293.py); one
 * tagged GE NOP (arg 0xC1kkss: kind k, ring slot s) carries it through the
 * command stream to the front, which copies the slot into a LIGHT record. */
#ifndef SHO_FLASH293_H
#define SHO_FLASH293_H
#include <stdint.h>
enum {SHO_FLASH293_BEGIN=1,SHO_FLASH293_END=2,SHO_FLASH293_SHADOW_BEGIN=3,SHO_FLASH293_SHADOW_END=4,SHO_FLASH293_FOG=5,SHO_FLASH293_SPRITES=6};
#define SHO_FLASH293_TAG 0xC1u
typedef struct {
 uint32_t kind,slot,active,variant;
 /* lamp matrix *(light+0x10C), PSP column-major 4x4: [8..10] beam axis,
  * [12..14] lamp; the GE origin floor(camera) at 08D8B580; cone +0x114 */
 float lamp[16],origin[3],cone;
 /* Fable L1: the lamp lights' colour (08846B74: white, 0x202020 while the torch flag 089EE8E8 is clear) */
 float colour;
 /* SHO_FLASH293_FOG (fog1): the outdoor scene 08880008 as it starts. Zone
  * colour +E0..E2, white fog 089EE90D, the first cloud field of 089EEC48:
  * wind offset +84/+88, layer height +58, brightness +5C, particles +50,
  * floor *(+38)+44 (game world, not GE). field 0: no cloud layer. */
 uint32_t field,white,composite,particles;
 float fog_rgb[3],wind[2],floor_y,height,brightness;
 /* SHO_FLASH293_SPRITES (fab42): one cloud field's sprites as 0886432C
  * would draw them, in sprite buffer spr_buf (generation spr_gen). */
 uint32_t spr_buf,spr_n,spr_gen;
} sho_flash293_light;
/* fab42: a cloud sprite, GE-space corners (0886432C's two GU_SPRITES
 * vertices: a with uv 0,0, b with uv 1,1) and its grey 0..255. */
typedef struct { float a[3],b[3]; uint32_t grey; } sho_fogspr;
#define SHO_FOGSPR_MAX 2048u
/* 1 when sprite buffer `buf` still holds generation `gen`. */
int sho_flash293_sprites(unsigned buf,unsigned gen,const sho_fogspr **out);
/* 0886432C's sprites for field f, natively, into a buffer and a LIGHT record. */
void sho_flash293_fog_sprites(uint32_t f);
/* s1b: the same from a host array (cloud_native.c): count particles of x, y, z, unused. */
void sho_flash293_fog_sprites_from(uint32_t f,const float *xyzw,uint32_t count);
/* 1: 0886432C hands its sprites to the native mask (ngx sets it at boot). */
extern uint32_t sho_flash293_fog_sprites_on;
/* s1c: 1 when the outdoor scene's fog marker is in this frame and the game draws into the mask now. */
int sho_flash293_fog_frame(void);
/* 1 when the slot still holds the marker `kind`. */
int sho_flash293_slot(unsigned slot,unsigned kind,sho_flash293_light *out);
#endif
