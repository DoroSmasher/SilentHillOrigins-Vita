/* vrw_gxm/: a copy of vrw/vrw_platform.h for the Vita backend only (vrw/vrw_platform.h stays
 * while vrw_present.inc includes it). What the driver uses from the Vita platform layer (renderer.c, vrw_present.inc).
 * Reviewed list: check_vrw_pure.py allows these vrwp_* symbols and nothing else outside
 * the Vita SDK and libc. None of them touches the game's memory, GE or MIPS state. */
#ifndef VRW_GXM_PLATFORM_H
#define VRW_GXM_PLATFORM_H
#include <stdint.h>
#include <psp2/gxm.h>

SceGxmContext *vrwp_context(void);
SceGxmShaderPatcher *vrwp_patcher(void);
/* compile a Cg program at run time (the renderer's shader compiler) */
SceGxmProgram *vrwp_compile(const char *name, const char *source, int fragment);
/* present a frame: input, then `render` on the render thread; returns at once (the game goes
 * on with the next frame while the render thread issues this one) */
void vrwp_present(void (*render)(void));
/* wait until the render thread has issued the frame given to vrwp_present, then put it on the
 * screen with the debug overlay; nothing to do when no frame is pending */
void vrwp_present_wait(void);
/* vrw185 (split, the builder hands frames over): vrwp_present in two halves: the game thread's show side (vrwp_present_wait,
 * then the game's input), and the publish (any thread, no guest memory) once the frame before was shown (vrwp_shown) */
void vrwp_show_side(void);
void vrwp_publish(void (*render)(void));
int vrwp_shown(void);
/* on the render thread: the colour buffer of the frame being presented (960x544, pitch in
 * pixels), the notification its last scene must signal, NULL = no slot */
uint32_t *vrwp_target(unsigned *pitch, SceGxmNotification **done);
/* on the render thread, after the frame's scenes are issued */
void vrwp_target_done(void);
/* the Vita's JPEG decoder (stb_image with NEON, ui_jpeg.c): size of a JPEG file; its pixels as
 * RGBA, 4 bytes a pixel, NULL on failure, freed with vrwp_jpeg_free */
int vrwp_jpeg_size(const uint8_t *file, uint32_t bytes, int *w, int *h);
uint8_t *vrwp_jpeg_decode(const uint8_t *file, uint32_t bytes, int *w, int *h);
void vrwp_jpeg_free(uint8_t *pixels);
/* vrw31 (vrw_gxm_vita.c): the pixels of the frame shown last (its slot), NULL none; *pitch in pixels */
const uint32_t *vrwg_last_shown(unsigned *pitch);
#endif
