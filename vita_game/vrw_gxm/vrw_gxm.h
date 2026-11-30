/* The Vita GXM backend of the RenderWare driver: what its files share (vita_game/vrw_gxm/ only).
 * Vita code only: the SDK, libc, the reviewed vrwp_* platform functions and the core's
 * vrw_job.h. Nothing here touches the game, its memory, the PSP's GE or MIPS state. */
#ifndef VRW_GXM_H
#define VRW_GXM_H
#include <stdint.h>
#include <psp2/gxm.h>
#include "vrw_job.h"

/* vrwb_texdesc on the Vita: the SceGxmTexture (four control words, 16 bytes) in opaque[0..3];
 * nothing else */
_Static_assert(sizeof(SceGxmTexture) <= sizeof(vrwb_texdesc), "SceGxmTexture does not fit vrwb_texdesc");
_Static_assert(_Alignof(SceGxmTexture) <= _Alignof(vrwb_texdesc), "vrwb_texdesc is not aligned for SceGxmTexture");
static inline SceGxmTexture *vrw_gxm_tex(vrwb_texdesc *d){ return (SceGxmTexture *)(void *)d->opaque; }
static inline const SceGxmTexture *vrw_gxm_ctex(const vrwb_texdesc *d){ return (const SceGxmTexture *)(const void *)d->opaque; }

/* vrw_gxm_render.c: draws vrw_current_job (on the platform's render thread) */
void vrw_gxm_render_frame(void);
#endif
