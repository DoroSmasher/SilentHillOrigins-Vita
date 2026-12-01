/* s1b: one particle batch (one ParticleSet's quads) as the particle subsystem
 * (ptx_native.c, game thread) hands it to its GXM pass (ngx_ptx.inc, render
 * thread) through an NGU_REC_PTX record placed where the game drew the set.
 * The record's frozen view/raster blocks give the camera, the target with
 * its depth buffer and the scene's fog; nothing else of the game's GU state
 * is used. Layout in the record payload (vertex_data): ngu_texture (the
 * raster's texture descriptor, ngu_ptx_record fills it), sho_ptx_header,
 * then quads * 4 vertices.
 *
 * vrw52 (SHO_VRW=1, the Vita RenderWare driver): no ngu record. The set's quads
 * go to the boundary's vrw_game_ptx_draw (vrw_game_im3d.inc) as the game's
 * 088F2838 drew them: RenderWare Im3D (a triangle list, 4 vertices and 6
 * indices a quad) with its render states. Positions are then world space (the
 * driver's camera transforms them); no GE texture words are made. */
#ifndef SHO_PTX_BATCH_H
#define SHO_PTX_BATCH_H
#include <stdint.h>
typedef struct { float x, y, z, u, v; uint32_t colour; } sho_ptx_vertex;   /* GE space (world - camera origin; SHO_VRW: world), colour R, G, B, A bytes */
typedef struct {
    uint32_t raster;    /* RenderWare raster (resident texture key); 0: untextured */
    uint32_t mode;      /* 0 alpha blend, 1 additive, 2 subtractive (the death smoke), 3 ONE/ONE (cloud sprites) */
    uint32_t quads;     /* at most 1024 */
    uint32_t pad;
} sho_ptx_header;
_Static_assert(sizeof(sho_ptx_vertex) == 24, "ptx vertex");
#if SHO_VRW
/* vrw52: one set's quads (world space) drawn by the driver's Im3D. raster: the
 * material's RenderWare raster (0: untextured); mode 0 alpha, 1 additive,
 * 2 subtractive; quads at most 256. 1 = handed to the driver, 0 = refused. */
int vrw_game_ptx_draw(uint32_t raster, uint32_t mode, const sho_ptx_vertex *v, uint32_t quads);
#endif
#endif
