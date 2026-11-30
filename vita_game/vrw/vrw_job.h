/* The frame the driver core describes and a platform backend draws: vertices, draws and their
 * state, in the driver's own neutral terms. No platform type or value appears here: a backend
 * (vrw_gxm/ for the Vita) translates these values to its GPU's.
 *
 * Shared by the core (vita_game/vrw/) and the backends. Plain C, no platform headers. */
#ifndef VRW_JOB_H
#define VRW_JOB_H
#include <stdint.h>

/* a backend's description of a texture as it samples it, filled by the backend
 * (vrwb_texture_init), opaque to the core, copied by value into each draw. 16 bytes: it sits in
 * every texture slot (16384) and every draw, so its size is memory (32 bytes cost 256 KB of
 * static memory, vrw25); a GPU texture handle with its sampler state fits */
typedef struct { uint32_t opaque[4]; } vrwb_texdesc;

/* primitives */
enum { VRW_PRIM_TRIANGLES, VRW_PRIM_TRIANGLE_STRIP, VRW_PRIM_TRIANGLE_FAN, VRW_PRIM_LINES };
/* comparisons (stencil) */
enum { VRW_CMP_NEVER, VRW_CMP_LESS, VRW_CMP_EQUAL, VRW_CMP_LESS_EQUAL, VRW_CMP_GREATER, VRW_CMP_NOT_EQUAL,
       VRW_CMP_GREATER_EQUAL, VRW_CMP_ALWAYS };
/* stencil operations */
enum { VRW_STENCIL_KEEP, VRW_STENCIL_ZERO, VRW_STENCIL_REPLACE, VRW_STENCIL_INCR_SAT, VRW_STENCIL_DECR_SAT,
       VRW_STENCIL_INVERT, VRW_STENCIL_INCR_WRAP, VRW_STENCIL_DECR_WRAP };
/* blend factors and equations */
enum { VRW_BLEND_ZERO, VRW_BLEND_ONE, VRW_BLEND_SRC_COLOUR, VRW_BLEND_ONE_MINUS_SRC_COLOUR, VRW_BLEND_SRC_ALPHA,
       VRW_BLEND_ONE_MINUS_SRC_ALPHA, VRW_BLEND_DST_COLOUR, VRW_BLEND_ONE_MINUS_DST_COLOUR, VRW_BLEND_DST_ALPHA,
       VRW_BLEND_ONE_MINUS_DST_ALPHA, VRW_BLEND_SRC_ALPHA_SATURATE };
enum { VRW_EQ_ADD, VRW_EQ_SUBTRACT, VRW_EQ_REVERSE_SUBTRACT, VRW_EQ_MIN, VRW_EQ_MAX };
/* colour write mask bits */
enum { VRW_MASK_R = 1, VRW_MASK_G = 2, VRW_MASK_B = 4, VRW_MASK_A = 8, VRW_MASK_ALL = 15 };
/* texture sampling: filter and addressing per axis */
enum { VRW_FILTER_NEAREST, VRW_FILTER_LINEAR };
enum { VRW_ADDR_WRAP, VRW_ADDR_MIRROR, VRW_ADDR_CLAMP, VRW_ADDR_BORDER };

/* a vertex as the GPU reads it: clip-space position (x, y, depth 0..1), texture u, v, colour */
typedef struct { float x, y, z, u, v; uint8_t rgba[4]; } vrw_vtx;
/* a skinned vertex: the same, then the weights of bones 0..7 */
typedef struct { float x, y, z, u, v; uint8_t rgba[4]; float w[8]; } vrw_svtx;
/* a mesh vertex (vrw_mesh.c's copies): position, texture u v, colour, normal; skinned: then
 * the weights of bones 0..7 */
typedef struct { float x, y, z, u, v; uint8_t rgba[4]; float n[3]; } vrw_mvtx;
typedef struct { float x, y, z, u, v; uint8_t rgba[4]; float n[3]; float w[8]; } vrw_msvtx;

/* the lights of a lit draw as the vertex program reads them: four lights of four float4
 * (position or -direction with w 1 / 0; colour with w = spot cosine cut or -2; k0 k1 k2
 * exponent; spot axis), then the ambient colour */
#define VRW_LSET_FLOATS 68u
#define VRW_U3D 28u
/* vrw32: a projected light as the vertex program reads it (11 float4): the texture matrix's
 * columns 0, 1, 2, 3 as rows (s t - q = dot(row, world position)); two lights of three float4
 * (position, colour, k0 k1 k2); then (scale, scale, scale, lights). The vertex program reads these
 * VRW_PROJ_VS_FLOATS. vrw55: then the shadow for the fragment program (3 float4, zero without one):
 * the light view's rectangle in the target's u, v (x, y, w, h); (depth_k, bias x depth_k, half a
 * texel along u, along v); (slope bias x depth_k, 0, 0, 0) */
#define VRW_PROJ_FLOATS 56u
#define VRW_PROJ_VS_FLOATS 44u
/* vrw52: a material-effect draw's parameters (3 float4): a transformed uv, rows 0, 1 (u' = dot(row0.xyz,
 * (u, v, 1)), v' = dot(row1.xyz, (u, v, 1))); an environment-map pass, rows 0, 1 (s = dot(row0, (n, 1)),
 * t = dot(row1, (n, 1)), n the unit model-space normal) and row 2 (coef, diffuse, 0, 0) */
#define VRW_MFX_FLOATS 12u
/* a spot light (vrw_spot_light) as the fragment program reads it (9 float4): (position, 1 / tan of the
 * half angle); (right, shadowed 0 / 1); (up, patterned 0 / 1); (axis, 0); (colour, 0); (k0, k1, k2, 0);
 * the shadow: (depth_k, bias x depth_k, half a texel along u, along v); its view's rectangle in the
 * shadow target's u, v (x, y, w, h); (slope bias x depth_k, far end along the axis, 0, 0). Then, for the
 * backend only: the cone's rectangle on the screen in clip x, y (x0, y0, x1, y1; x0 > x1: the whole screen) */
#define VRW_SPOT_FLOATS 40u
#define VRW_SPOT_FS_FLOATS 36u

/* one draw, in the game's order, with the state it was issued under (a clear is a draw too).
 * Every enumerated field holds a VRW_* value of this header. */
typedef struct {
    vrwb_texdesc tex;
    uint32_t first_vtx, first_idx, nidx;
    const void *vbuf; const uint16_t *ibuf;          /* 3D: the mesh copy (vrw_mesh.c); 2D: NULL, the frame buffer's */
    uint32_t u3d;                                    /* 3D: the frame's uniform slot */
    uint32_t skin;                                   /* skinned: 1 + the frame's bone slot, 0 = not skinned */
    uint32_t lit;                                    /* lit: 1 + the frame's light set slot, 0 = not lit (world and material in ulit[u3d]) */
    float at_ref;                                    /* alpha test reference, 0..255 */
    uint8_t prim;                                    /* VRW_PRIM_* */
    uint8_t st_func, st_fail, st_zfail, st_pass;     /* VRW_CMP_*, VRW_STENCIL_* */
    uint8_t lines, textured, at_on, at_lt, at_eq, at_gt, is3d;
    uint8_t wrap;                                    /* the shader repeats the texture (the backend's sampler could not): bit 0 along u, bit 1 along v */
    uint8_t cull;                                    /* 3D: 0 none, 1 clockwise triangles on screen, 2 counter-clockwise */
    uint8_t fog;                                     /* 3D: RenderWare's fog on (the fragment blends to the fog colour) */
    uint8_t blend_on, src, dst, eq;                  /* VRW_BLEND_*, VRW_EQ_* */
    uint8_t colour_mask;                             /* VRW_MASK_* bits */
    uint8_t ztest, zwrite;
    uint8_t clear;                                   /* a camera clear */
    uint8_t at_redundant;                            /* the alpha test changes no pixel (vrw_draw_3d): not run */
    uint8_t st_ref, st_mask, st_wmask;
    /* screen effects (vrw29): where the texture comes from (VRW_SRC_*: tex above, the frame's
     * picture, an effect target) and the effect program (VRW_FX_*, parameters job->fx[fx_slot]) */
    uint8_t tsrc, fx; uint16_t fx_slot;
    /* vrw32: a projected light's draw (vrw_light_project): 1 + its slot in job->proj, 0 = none */
    uint8_t proj;
    uint8_t world;   /* vrw33b: a 3D draw whose world matrix is in ulit[u3d] (lit or not) */
    uint8_t recv;    /* vrw36: it receives projected lights (vrw_mesh.receiver) */
    uint8_t env;     /* vrw52: a 3D draw that is an environment-map pass (its parameters in job->mfx[mfx - 1]) */
    /* vrw55: a light view's draw (vrw_light_view_begin): its clip rows and bones only, the distance
     * factor depth_k in u3d's colour slot (x); a projected light's draw with tsrc set samples that
     * target as its shadow (job->proj's shadow floats) */
    uint8_t caster;
    uint16_t mfx;    /* vrw52: 1 + its slot in job->mfx (a transformed uv, or env), 0 = none */
    uint8_t vis;     /* glare: 1 + the visibility counter the draw also counts into (job->vis), 0 = none */
    /* a spot light (vrw_spot_light): 1 + its slot in job->spot, 0 = none; its pattern is
     * job->spot_pattern[spot - 1], its shadow the target tsrc (VRW_SRC_TEXTURE: none). A lit draw (lit
     * set) is lit by it in the same draw (its light added to the draw's colour before the fog); an
     * unlit one (lit 0) is a receiver's draw again, adding its own texture x colour x the light */
    uint8_t spot;
    /* an unlit draw (lit 0, not skinned) a spot light lights in its own draw, as a lit one: its colour
     * as ever, plus its texture x material colour x the light, before its fog (one pass, no copy) */
    uint8_t spot_unlit;
    /* vrw79: a spot light's draw into its light map (the light alone: pattern x N.L x fading x shadow, no
     * texture colour, no fog; depth tested and written in the map's own depth) */
    uint8_t spot_lo;
    /* vrw114: a fog puff of the fog mask, faded where the scene (the last frame's depth, the backend's) is nearer than it:
     * u3d's fog colour slot holds (1 / the fade's length, the camera's near, its far, 1) */
    uint8_t fogsoft;
    /* vrw119d (diagnostic): 1 = our hemlock's draw (vrw_veg.c), 2 = a draw of the conifer cards it replaces
     * (In_road_Tree06x); kept by the spot light's copies */
    uint8_t veg;
    /* vrw128: casts no spot light shadow (the player's own model: the flashlight is in his hand; the game's shadow
     * map, 0884641C objects 0x18, has no player) */
    uint8_t nocast;
    /* vrw193: a skinned draw's weight slots in use: every vertex of the draw has weight 0 in slots wslots..7
     * (1..8); 0 = unknown (all 8 used). The backend may then sum only the first wslots bones (the same sum:
     * the dropped terms are 0 x a finite bone). Kept by every copy of the draw (its spot light passes). (Sits
     * in the struct's former tail padding: the size and every other field's offset are unchanged.) */
    uint8_t wslots;
} vrw_cmd;

/* glare: visibility counters. A draw with vis = 1 + k also counts its samples that pass its depth
 * and stencil tests into counter k of the frame's counter block (job->vis). The block is
 * VRW_VIS_PARTS parts of VRW_VIS_COUNTERS 32-bit words each (a GPU that counts in several units,
 * the Vita's four cores, writes unit p's counts into part p; a GPU with one unit uses part 0);
 * counter k counted a sample when its word in any part is non-zero. The core zeroes the block
 * before the frame and reads it once the frame's fence has passed. */
enum { VRW_VIS_COUNTERS = 32, VRW_VIS_PARTS = 4 };
#define VRW_VIS_STRIDE (VRW_VIS_COUNTERS * 4u)          /* bytes of one part */
#define VRW_VIS_BYTES (VRW_VIS_STRIDE * VRW_VIS_PARTS)   /* bytes of a frame's block */

/* targets of a pass: the screen, the frame's picture (the game's drawing before the effects, the
 * screen's size), effect targets 0..VRW_FX_TARGETS_MAX-1 (given out by the core: vrw_fx_target_new) */
enum { VRW_FX_TARGETS_MAX = 14 };   /* vrw48: 8 -> 10 (the item pictures took the last one); vrw50: 12 (the status box, the save picture); vrw52: 14 (the foot shadows, room to spare) */
/* passes a frame holds at most (the core records them, the backend schedules them) */
enum { VRW_MAX_PASSES = 16 };
enum { VRW_TARGET_SCREEN, VRW_TARGET_SCENE, VRW_TARGET_FX0, VRW_TARGETS = VRW_TARGET_FX0 + VRW_FX_TARGETS_MAX };
/* a draw's texture: its raster (vrw_cmd.tex), or a target drawn earlier in the frame */
enum { VRW_SRC_TEXTURE = 0, VRW_SRC_SCENE = VRW_TARGET_SCENE, VRW_SRC_FX0 = VRW_TARGET_FX0 };
/* effect programs: the colour of the texture (c) becomes
 *   LUT_RGB      lut[c.r].r, lut[c.g].g, lut[c.b].b, alpha c.a   (a curve per channel)
 *   LUT_CHANNEL  lut[dot(c.rgb, sel.rgb)]                         (one channel picks an entry)
 *   CONST        c (the vertex colour alone when untextured)
 *   NOISE        a level 0..1 computed from the texel the draw's u, v name (u, v x 256, whole texels; no texture
 *                read), as grey: (n, n, n, 1)   (vrw103)
 *   FOG_SLICE    (vrw110/112) colour = the vertex colour, alpha = saturate(dot(c.rgb, k.rgb)): the fog mask's slices
 *                up to this one summed (no x k; vrw110's (a1 - a0) / (1 - a0) over sel dropped in vrw112: vrw111 draws
 *                with sel 0 only)
 * then x vertex colour x k */
enum { VRW_FX_NONE, VRW_FX_LUT_RGB, VRW_FX_LUT_CHANNEL, VRW_FX_CONST, VRW_FX_NOISE, VRW_FX_FOG_SLICE, VRW_FX_KINDS };
/* the parameters of an effect draw, in GPU-readable memory (lut: 256 RGBA texels); a target
 * source is sampled with filter (VRW_FILTER_*) and addressing (VRW_ADDR_*) given here */
typedef struct { uint8_t lut[256][4]; float k[4], sel[4]; uint8_t filter, addr_u, addr_v, pad; } __attribute__((aligned(64))) vrw_fx_param;
/* a pass: the commands from first_cmd up to the next pass's (or the end) drawn into `target`,
 * cleared first to clear_rgba (R, G, B, A bytes from the low one) when `clear`; w, h: an effect
 * target's size in pixels (the screen's for the others); depth: an effect target with its own
 * depth and stencil (vrw_fx_target_new_depth), cleared to depth 1, stencil 0 when the pass starts;
 * rx, ry, rw, rh: a rectangle of an effect target the pass alone draws into (its viewport and
 * clip; the clear only there; the rest of the target kept), rw = 0: the whole target */
/* vrw127: early 1 or 2 = drawn before the frame's other passes, 2 (light views) first, then 1 (a spot light's shadow view,
 * made at the frame's end with all its casters, and its light map, which reads it) */
typedef struct { uint32_t first_cmd, clear_rgba; uint16_t w, h; uint8_t target, clear, depth, early; uint16_t rx, ry, rw, rh; } vrw_pass;

/* the frame the backend draws (written by the game thread before vrwb_present; read by the
 * backend's render thread until vrwb_present_wait returns) */
typedef struct {
    uint32_t clear_rgba, clear_flags;
    const vrw_cmd *cmds; uint32_t ncmds;
    const vrw_vtx *vtx; const uint16_t *idx;
    const float *u3d;                                /* VRW_U3D floats a 3D draw: clip rows 0-3, colour, fog (end, 1 / (end - start), 0, 0), fog colour */
    const float *bones;                              /* 96 floats a skinned draw: bones 0-7, three columns each */
    const float *ulit;                               /* 16 floats a 3D draw slot when lit: world columns 0-2, material (ka, kd, prelit, 0) */
    const float *lsets;                              /* VRW_LSET_FLOATS a light set */
    /* vrw29: the passes (none: the whole frame onto the screen, as before) and the effect
     * parameters. With passes, the commands before the first pass are the frame's picture, drawn
     * into VRW_TARGET_SCENE; when no pass draws the screen, the picture is copied onto it last. */
    const vrw_pass *passes; uint32_t npasses;
    const vrw_fx_param *fx;
    volatile uint32_t *fence; uint32_t fence_value;   /* set by the backend: the GPU is done with the frame */
    int buffer;                                       /* the frame buffer set the draws are in, -1 none */
    unsigned ab;                                      /* diagnostic: the A/B phase the frame was described in */
    /* vrw31: a held frame (vrw_fade_frame): 0 a frame of draws; 1 the frame held earlier shown
     * again times hold_k (grey, 0..1); 2 the same, the last shown frame held first */
    uint8_t hold; float hold_k;
    const float *proj;                                /* vrw32: VRW_PROJ_FLOATS a projected light */
    const float *mfx;                                 /* vrw52: VRW_MFX_FLOATS a material-effect draw */
    /* vrw50: a read-back: after the frame's passes, the top-left read_w x read_h pixels of target
     * read_target (VRW_TARGET_FX0 + k) are copied (RGBA, red in the low byte) into read_dst,
     * read_stride bytes a row, once the GPU has drawn them; read_dst NULL: none */
    uint8_t *read_dst; uint32_t read_stride; uint16_t read_w, read_h; uint8_t read_target;
    /* vrw51: a picture of this frame's screen (half size, 24-bit BMP) written to this file once the
     * GPU has drawn it; empty: none (the tour's points) */
    char shot_path[96];
    /* glare: the frame's visibility counter block (VRW_VIS_BYTES, zeroed by the core, in memory
     * the GPU writes and the CPU reads uncached), NULL = no draw of the frame counts */
    uint32_t *vis;
    const float *spot;                                /* VRW_SPOT_FLOATS a spot light */
    const vrwb_texdesc *spot_pattern;                 /* a spot light's pattern texture (its slot's "patterned" 0: unused) */
    uint8_t *depth_map;                               /* vrw115: after the picture, its depth drawn into this 64 x 40 map (4 bytes a texel,
                                                       * window depth (R + G / 255) / 255, row 0 the top; the core's memory, GPU_RW and
                                                       * uncached from vrwb_mem_alloc), NULL = none */
    uint8_t point_req;                                /* vrw134 (diagnostic): the tour point window: 1 = clear, 2 = print VRW POINTGPU (vrw_driver.h vrw_point_*) */
    uint16_t point_zone;                              /* vrw134: the point's zone, for that line */
    float point_cpu[15];                              /* vrw230: with point_req 2, the game thread's numbers (vrw_frame.c vrw_point_end) for run/points-cpu.csv */
    char point_label[40];                             /* vrw230: the point's name */
    uint8_t fx_release;                               /* vrw231 (B39): a location change: the backend frees its effect targets */
    uint8_t lbv_k;                                    /* vrw233: k + 1: the source VRW_SRC_FX0 + k reads only the rectangle 0, 0, lbv_w x lbv_h of target k (the small light map in the full one's corner) */
    uint16_t lbv_w, lbv_h;
    uint16_t fx_drop;                                 /* vrw233: effect targets (bits) the backend frees now (the small light map, no longer used in this zone) */
    /* vrw236: the loading screen's icon drawn over a held frame (vrw_fade_icon): icon_n vertices (a triangle list, clip
     * space), the first icon_main without blending, the rest added; icon_tex its texture; icon_clip the screen pixels x0, y0, x1, y1 */
    uint16_t icon_n, icon_main, icon_clip[4]; vrwb_texdesc icon_tex; vrw_vtx icon_v[144];
    uint8_t lbc_small, lbc_big;                       /* vrw233 (check): k + 1 of the small map drawn the old way and of the full one with it in its corner: compare */
    uint8_t lbh_small, lbh_big;                       /* vrw234 (check): k + 1 of the target with the full map at 480 x 272 (corner) and of the full one at 960 x 544: compare */
} vrw_job;

/* the frame being presented (vrw_frame.c) */
extern vrw_job vrw_current_job;

/* diagnostic A/B phases of VRW_AB_FRAMES shown frames each, in turn, decided on the render thread
 * (the game's frame is the same in every phase). vrw21, the two GPU fixes proven in one run:
 * 0 both fixes on; 1 the redundant alpha test run again (fix 1 off); 2 every lit vertex computes
 * all four lights (fix 2 off); 3 both off (= vrw20); 4 no 3D alpha test at all (not exact: the
 * bound of what the alpha test still costs). Every phase logs where the frame's time went
 * (VRW AB), the GPU's own time of a frame measured every 15th frame (drained before, waited for
 * after) and what the frames held (VRW AB2, VRW AB3). */
enum { VRW_AB_FRAMES = 300u, VRW_AB_PHASES = 1u };   /* vrw22: phases off (0: both fixes on), the counters kept */
/* vrw19b: the mesh time split: HASH the data's hash, FIND the copy looked up (or built), BUILD
 * the part of FIND that built copies, PREP matrices, lights and colour, DRAW3D vrw_draw_3d */
enum { VRW_AB_FENCE, VRW_AB_JOIN, VRW_AB_MESH, VRW_AB_CLAIM, VRW_AB_REPLAY, VRW_AB_END,
       VRW_AB_HASH, VRW_AB_FIND, VRW_AB_BUILD, VRW_AB_PREP, VRW_AB_DRAW3D,
       /* vrw20b: the GPU's time of the sampled frames and their number; what the frames held: 2D
        * draws, their screen area (bounding boxes, game pixels), clears, 3D draws, their indices,
        * those with the alpha test, those blended, the texels of the textures they sample (K) */
       VRW_AB_GPU, VRW_AB_GPUN, VRW_AB_D2, VRW_AB_AREA2, VRW_AB_CLEARS, VRW_AB_D3, VRW_AB_IDX3, VRW_AB_CUT3, VRW_AB_BLEND3, VRW_AB_TEXK, VRW_AB_PAL3, VRW_AB_WRAP3,
       /* vrw21: the 3D alpha-tested draws by state: the test dropped as redundant; else why kept:
        * depth written, a reference above 0, not "greater than", a blend that alpha 0 does not
        * leave unchanged, stencil written (a draw can count in several); lit draws' lights */
       VRW_AB_AT_RED, VRW_AB_AT_ZW, VRW_AB_AT_REF, VRW_AB_AT_FUNC, VRW_AB_AT_BLEND, VRW_AB_AT_STENCIL, VRW_AB_LIGHTS, VRW_AB_LITD,
       VRW_AB_SLOTS };
/* vrw192a (diagnostic): the display thread's own CPU work per flip, reported through vrw_ab_add with these slot
 * numbers (outside the A/B slots; vrw_frame.c keeps them apart and prints them in VRW FADE / VRW LOADEP): flips,
 * the overlay merge's microseconds and rows */
enum { VRW_PT_FLIPS = 0x100u, VRW_PT_MERGE_US, VRW_PT_MERGE_ROWS, VRW_PT_END };
/* diagnostics the backend reports into (vrw_frame.c; any thread) */
unsigned vrw_ab_phase(void);
void vrw_ab_add(unsigned slot, uint64_t us);
#endif
