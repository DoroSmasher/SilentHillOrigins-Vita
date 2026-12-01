/* Claude 310: the game's graphics library (its static copy of PSPSDK libgu,
 * 0898xxxx) as native Vita code.
 *
 * Each libgu call used to write one or two GE command words into the display
 * list at 08D8BA7C; the list was then interpreted (ge.c) and every draw
 * translated to GXM with its vertices transformed on the CPU. Here a libgu
 * call sets a field of a C state; sceGuDrawArray records the draw with
 * references to the state blocks in force. The render thread executes the
 * frame's records with GXM (ngx.c): the GPU reads vertices, indices and
 * textures straight from game memory and does transform, skinning, lighting
 * and fog in its shaders.
 *
 * State is split into blocks by how often the game changes it. A setter
 * edits the current block; the first draw after an edit copies the block
 * into the frame arena, so every record points at immutable blocks and the
 * executor sees exactly what was in force at that draw. */
#ifndef SHO_NGU_H
#define SHO_NGU_H
#include <stdint.h>

#include "ngu_calls.h"   /* the entry points and NGU_* enable bits */

/* A 4x3 matrix as libgu takes it: rows x, y, z, w(translation) of a
 * ScePspFMatrix4 with the fourth column dropped. */
typedef struct { float r[4][3]; } ngu_m43;
typedef struct { float r[4][4]; } ngu_m44;

typedef struct {                    /* changed per object */
    ngu_m43 world;
    ngu_m43 bone[8];
    uint32_t vtype_bones;           /* bones the last BoneMatrix calls set, as a mask */
} ngu_xform;

typedef struct {                    /* changed per camera or pass */
    ngu_m43 view;
    ngu_m44 proj;
    ngu_m43 texmtx;
    float vp_scale[2], vp_centre[2];   /* sceGuViewport */
    float off[2];                      /* sceGuOffset */
    int scissor[4];                    /* x0, y0, x1, y1 inclusive */
    float depth_range[2];              /* sceGuDepthRange: near, far (0..65535) */
    float min_z, max_z;
} ngu_view;

typedef struct {
    int type;                       /* 0 directional, 1 point, 2 spot */
    int comps;                      /* 0 ambient+diffuse, 1 diffuse+specular, 2 all, 3 powered diffuse */
    float pos[3], dir[3];
    float atten[3];                 /* constant, linear, quadratic */
    float spot_exp, spot_cutoff;
    uint32_t ambient, diffuse, specular;   /* 0xBBGGRR */
} ngu_lamp;

typedef struct {                    /* changed per material */
    uint32_t emissive, ambient, diffuse, specular;   /* 0xBBGGRR; ambient carries alpha in 24..31 */
    uint32_t update;                /* sceGuColorMaterial: vertex colour drives ambient 1, diffuse 2, specular 4 */
    float spec_pow;
    uint32_t light_ambient;         /* sceGuAmbient, ABGR */
    int light_mode;                 /* 0 single colour, 1 separate specular */
    ngu_lamp light[4];
} ngu_light_block;

typedef struct {                    /* changed per texture */
    uint32_t addr[8], bw[8];
    int w[8], h[8];                 /* sizes as log2 */
    int format, swizzle, levels, clut_multi;
    int func, alpha, dbl;           /* sceGuTexFunc: GU_TFX_*, GU_TCC_RGBA, doubling */
    uint32_t env;                   /* sceGuTexEnvColor */
    int min_filter, mag_filter, wrap_u, wrap_v;
    int lod_mode; float lod_bias;
    float uv_scale[2], uv_off[2];
    int map_mode, proj_mode, shade_ls[2];
    uint32_t clut_addr; int clut_blocks;
    int clut_format, clut_shift, clut_mask, clut_start;
} ngu_texture;

typedef struct {                    /* changed per draw state */
    uint32_t enable;                /* 1 << NGU_* */
    int blend_op, blend_src, blend_dst; uint32_t blend_fix_src, blend_fix_dst;
    int alpha_func, alpha_ref, alpha_mask;
    int depth_func, depth_write;
    int stencil_func, stencil_ref, stencil_mask;
    int stencil_fail, stencil_zfail, stencil_zpass;
    uint32_t pixel_mask;            /* sceGuPixelMask: bits NOT written */
    int color_func; uint32_t color_ref, color_mask;
    int logic_op;
    uint32_t fog_color; float fog_far, fog_dist;
    int front_face, shade_model;
    uint32_t fbp, fbw; int psm;     /* the target */
    uint32_t zbp, zbw;
} ngu_raster;

enum { NGU_BLK_XFORM, NGU_BLK_VIEW, NGU_BLK_LIGHT, NGU_BLK_TEX, NGU_BLK_RASTER, NGU_BLKS };

enum { NGU_REC_DRAW, NGU_REC_CLEAR, NGU_REC_COPY, NGU_REC_CALL, NGU_REC_LIGHT, NGU_REC_IMAGE, NGU_REC_PTX, NGU_REC_NATIVE, NGU_REC_PROBE };   /* PTX: s1b particle batch (ptx_batch.h); NATIVE: Fable s3b, a resident world model (world_draw.h), payload in vertex_data */
typedef struct {
    uint8_t kind, prim; uint16_t count;
    uint32_t vtype, vaddr, iaddr;   /* game addresses */
    const void *blk[NGU_BLKS];      /* the state in force (frame arena) */
    /* NGU_REC_CLEAR: flags, colour, depth, stencil in vtype/vaddr/iaddr/count;
     * NGU_REC_COPY: the CopyImage arguments in copy[];
     * NGU_REC_CALL: sceGuCallList of the list at vaddr (expanded before the executor sees it);
     * NGU_REC_LIGHT: a flashlight marker (flash293.h), kind in vtype, ring slot in vaddr
     * NGU_REC_PROBE: g2 light-glare visibility probe (ngx_glare.inc): slot in count, the
     *   draw buffer in vaddr, guest pixel x, y and the slot epoch in copy[0..2] */
    uint32_t copy[11];
    /* NGU_REC_IMAGE uses copy[] for its rectangle and vertex_data/bytes for
     * packed immutable RGBA rows, owned and relocated by the frame arena. */
    /* All vertices/indices belong to this immutable list/frame. Game RAM
     * may change after submission; addresses remain for resource identity. */
    const void *vertex_data, *index_data;
    uint32_t vertex_bytes, index_bytes;
    /* Immutable decoded RAM image selected when this draw was submitted.
     * Render-target textures remain GPU resources, resolved in draw order. */
    const void *texture_data;
    uint32_t texture_bytes;
    uint64_t texture_version;
    /* P4: nonzero when vertex_data is a shared cached copy (ngu_vcache_get):
     * the same version is the same bytes, in every frame. */
    uint64_t vertex_version;
} ngu_record;

#endif
