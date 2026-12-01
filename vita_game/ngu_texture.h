/* Immutable CPU images at the native draw boundary. No command decoding. */
#ifndef SHO_NGU_TEXTURE_H
#define SHO_NGU_TEXTURE_H
#include <psprecomp/render.h>
/* The shared reference decoder has mutable scratch state. Serialize its
 * producer use and the remaining synthetic RAM CopyImage consumer use. */
size_t ngu_decode_texture_image(const psp_tex_state *,const psp_clut_state *,
                               uint32_t *,size_t,int *,int *,size_t *);
#endif
