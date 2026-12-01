/* Fable s3b (2026-11-02): resident static world models drawn by the Vita.
 *
 * A static RenderWare atomic's meshes are imported once (world_draw_native.c)
 * into the subsystem's own vertex format in GPU-mapped memory, with their
 * textures kept as 8-bit palette textures. The game thread hands the renderer
 * one NGU_REC_NATIVE marker per object (ngu_native_world, ngu.c) carrying a
 * wd_draw; the render thread (ngx_world_draw.inc) draws the resident meshes
 * with its own shaders. No GE vertex format, no vtype, no game address is
 * read on the render thread. */
#ifndef SHO_WORLD_DRAW_H
#define SHO_WORLD_DRAW_H
#include <stdint.h>

typedef struct { float pos[3]; uint32_t colour; float uv[2]; } wd_vertex;   /* colour ABGR8888 (R in the low byte) */
enum { WD_TRIANGLES = 3, WD_STRIP = 4, WD_FAN = 5 };
typedef struct {
 const wd_vertex *vertices;      /* GPU-mapped */
 const uint16_t *indices;        /* GPU-mapped */
 unsigned index_count, vertex_count, prim;
 const void *texture;            /* SceGxmTexture (host struct, its data GPU-mapped), NULL: untextured */
 uint32_t sampler;               /* RenderWare filter/address word (material+80) */
 uint32_t has_colour;            /* the vertices carry colours */
} wd_mesh;
#define WD_MESHES 32
typedef struct {
 uint32_t resource,mesh_count;
 wd_mesh mesh[WD_MESHES];
} wd_model;
typedef struct {
 const wd_model *model;
 uint32_t prelit;                     /* geometry flag 8: the vertex colour drives the ambient material */
 uint32_t material[WD_MESHES];        /* per mesh RGBA as the game holds it now */
} wd_draw;

/* ngu.c: the marker, with the state blocks in force (target, view, the
 * model matrix the game uploaded). vaddr: the first mesh's vertex address,
 * the identity ngx's flashlight matching pairs passes by. */
int ngu_native_world(const wd_draw *draw, uint32_t vaddr);
#endif
