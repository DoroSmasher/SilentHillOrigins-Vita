/* The Vita RenderWare driver (vrw): its interface to the game boundary.
 *
 * Rules: VRW_RULES_RU.md. This library is built without the PSP runtime's headers, and
 * check_vrw_pure.py fails the build on any MIPS / GE / PSP memory / HLE use in it. It sees
 * plain C values and native pointers only. A game object is named by a vrw_id: a key the
 * driver files things under, never dereferenced (the driver has no way to).
 *
 * The boundary (vrw_game.c, hash-pinned) reads the RenderWare objects, calls these
 * functions, and writes back what they return. Every decision is made here. */
#ifndef VRW_DRIVER_H
#define VRW_DRIVER_H
#include <stdint.h>

typedef uint32_t vrw_id;

/* RenderWare raster fields the driver decides (RwRaster cType, cFlags, cFormat, depth,
 * width, height, stride). The boundary fills w, h and depth from the raster before create;
 * the driver returns all of them. */
typedef struct { uint32_t w, h, depth, stride; uint8_t type, flags, format; } vrw_raster_fields;

/* RwRasterCreate's driver part: 0 = refused */
int vrw_raster_create(vrw_id r, vrw_raster_fields *f, uint32_t create_flags);
void vrw_raster_destroy(vrw_id r);
/* a subraster: shares its parent's texels */
int vrw_raster_sub(vrw_id sub, vrw_id parent);

/* RwRasterLock: the game gets a buffer of `bytes` in its own memory (the boundary
 * allocates it with RenderWare's memory functions), in the driver's texel layout (also for
 * a RAW lock). `w, h, stride` describe the locked level as the game must see it; `priv` are
 * the RwRaster private lock flags to set on the raster and its parent. */
typedef struct { uint32_t bytes, w, h, stride, priv, palette_bytes; } vrw_lock_info;
int vrw_raster_lock(vrw_id r, uint32_t lock_flags, vrw_lock_info *out);   /* 0 = nothing to lock */
void vrw_raster_lock_fill(vrw_id r, void *texels, void *palette);         /* the current texels for the game */
uint32_t vrw_raster_locked_bytes(vrw_id r);                                /* the size of the locked buffer, 0 = not locked */
/* RwRasterUnlock: the texels (and palette) the game wrote; returns the fields to restore
 * and the private lock flags to clear on the raster and its parent */
int vrw_raster_unlock(vrw_id r, const void *texels, const void *palette, vrw_raster_fields *restore, uint32_t *priv_clear);
/* RwRasterLockPalette / UnlockPalette (palette alone) */
uint32_t vrw_raster_palette_bytes(vrw_id r);
void vrw_raster_palette_fill(vrw_id r, void *palette);
void vrw_raster_palette_store(vrw_id r, const void *palette);

/* RwRasterGetNumLevels */
uint32_t vrw_raster_levels(vrw_id r);
/* RwImage as the driver sees it: its fields and native pointers to its texels / palette */
typedef struct { uint32_t w, h, depth, stride; uint8_t *pixels; uint8_t *palette; } vrw_image;
/* vrw108: an animation a skeleton plays: its frame (key) count, its duration and the time in it */
typedef struct { uint32_t frames; float duration, time; } vrw_anim_at;
/* RwImageFindRasterFormat: the raster fields (w, h, depth, type, flags, format) for an image */
int vrw_image_find_raster_format(vrw_raster_fields *f, const vrw_image *img, uint32_t create_flags);
/* RwRasterSetFromImage / RwImageSetFromRaster: texels between an image and a raster */
int vrw_raster_set_image(vrw_id r, const vrw_image *img);
int vrw_image_get_raster(vrw_image *img, vrw_id r);
/* RwRGBAToPixel / RwRGBASetFromPixel for a raster format */
int vrw_rgb_to_pixel(uint32_t *pixel, const uint8_t rgba[4], uint32_t format);
int vrw_pixel_to_rgb(uint8_t rgba[4], const uint8_t pixel[4], uint32_t format);

/* RwTextureStreamReadNative, the driver's part: the texture file's header (struct chunk:
 * 100 bytes, then 72 bytes of addressing and names) says how to create the raster and how
 * many palette and texel bytes follow; then the texels are decoded by that header. */
typedef struct { uint32_t create_flags, w, h, depth, palette_bytes, data_bytes, filter_addressing; } vrw_texfile;
enum { VRW_TEXFILE_HEADER = 100, VRW_TEXFILE_EXTRA = 72 };
int vrw_texfile_header(const uint8_t *hdr, uint32_t chunk_bytes, uint32_t version, vrw_texfile *out);
int vrw_texfile_load(vrw_id r, const uint8_t *hdr, const uint8_t *palette, const uint8_t *texels, uint32_t texel_bytes);
/* driver functions with nothing to do on the Vita (RasterClear, ClearRect, Render,
 * RenderScaled, RenderFast, SetRasterContext, Hint: TRUE) or not provided (writing texture
 * files: NativeTextureGetSize / Write: FALSE); counted by id */
int vrw_no_op(uint32_t which, int result);

/* the frame. A target is a camera's root raster (its id and fields); NULL = no raster.
 * The displayed target is the raster RwRasterShowRaster shows. */
typedef struct { vrw_id raster; uint32_t w, h; uint8_t type; } vrw_target;
int vrw_camera_begin(vrw_id camera, const vrw_target *t);
int vrw_camera_clear(vrw_id camera, const vrw_target *t, const uint8_t rgba[4], uint32_t mode);
int vrw_camera_end(void);
int vrw_show_raster(vrw_id raster);
/* vrw129d (diagnostic, B36): the next vrw_show_raster's flags as the game gave them (RenderWare's: 1 = wait for the
 * vertical blank); counted by kind and by loading / not loading (VRW SHOWFLAGS, VRW LOADEP); nothing changes */
void vrw_show_flags(uint32_t flags);
/* vrw134 (diagnostic): the automatic run's measuring window of a point: begin clears, end prints VRW POINT (the frame
 * split: the game's code, the driver on the game thread, the show with its wait, the render worker, the GPU by scene
 * and target, the cost of timing it) */
void vrw_point_begin(void);
void vrw_point_end(const char *label, unsigned zone);
/* vrw231 (B39): the game entered another location: the driver lets go of what it made for the last one (the effect
 * targets, made again at their next use). Game thread. */
void vrw_level_changed(void);
/* vrw233: the small light map in the full one's corner where the game asks for both (default on; 0 the old way) */
void vrw_spot_lb_corner(int on);
/* vrw234: the full light map drawn at the game's 480 x 272 (in the full target's corner) instead of 960 x 544 (default 0) */
void vrw_spot_lb_half(int on);
/* the game's GE draw buffer is the screen (1) or another buffer (0: the fog mask, effect buffers):
 * while it is not, nothing the game draws goes to the screen (vrw23). A camera's begin starts on
 * the screen. */
void vrw_draw_buffer(int on_screen);
/* a frame presented outside RenderWare (sceDisplaySetFrameBuf: loading screens) */
void vrw_old_present(void);
/* a held frame (vrw31: the game's fade while a room loads): the last frame shown is kept (first:
 * keep it now) and shown again with its colour times k (0..1). vrw32: recorded only; the next
 * frame presented outside RenderWare (vrw_old_present) shows it instead of an empty frame, so
 * each frame of the loading screen is shown once. May come from another thread than the game's.
 * 1 = recorded */
int vrw_fade_frame(float k, int first);
/* vrw236: the loading screen's icon over the next held frame (vrw_fade_frame): n vertices, a triangle list, x, y in the
 * screen's pixels (960 x 544), u, v 0..1 of the texture, colour R, G, B, A bytes; the first n_main drawn without blending,
 * the rest added (ONE / ONE); the texture of `raster` (bilinear); all clipped to the rectangle clip[0..3] = x0, y0, x1, y1.
 * n 0: none. From the loading thread, as vrw_fade_frame. 1 = recorded, 0 = not (no texture: counted) */
typedef struct { float x, y, u, v; uint8_t rgba[4]; } vrw_icon_vertex;
int vrw_fade_icon(const vrw_icon_vertex *v, uint32_t n, uint32_t n_main, vrw_id raster, const uint16_t clip[4]);

uint64_t vrw_frames_shown(void);

/* render states (RwRenderStateSet / Get: RenderWare's state numbers and values) */
int vrw_state_set(uint32_t state, uint32_t value);
int vrw_state_get(uint32_t state, uint32_t *value);
/* vrw95: a test switch: 1 = no distance fog in any draw (the render states keep their values) */
void vrw_fog_off(int off);
/* vrw105: our own model `which` (0 = Travis) from its file's bytes (travis.bin; copied; 1 = ready), and how it is
 * drawn: 0 ours, 1 the game's, 2 A/B in 300-frame phases (vrw_own.c) */
int vrw_own_model(unsigned which, const uint8_t *file, uint32_t bytes);
void vrw_own_mode(int mode);
void vrw_own_other_mode(int mode);   /* cam11: 1 = the game's models for all but Travis and his weapons */
/* PS2 pack (vrw_own.c, 2026-11-30): ps2pack.bin's index (its first bytes, as many as its header says; copied; 1 =
 * taken); the next model a draw asked for (its place in the file; -1 = none; once a frame, the game thread); that
 * model's bytes (copied; NULL = could not be read; 1 = ready) */
int vrw_own_pack_index(const uint8_t *index, uint32_t bytes);
int vrw_own_next_load(uint32_t *offset, uint32_t *bytes);
int vrw_own_model_load(unsigned model, const uint8_t *file, uint32_t bytes);
/* blending beyond RenderWare's render states: the blend equation and an object's own blend
 * (vrw_blend.h, vrw_blend.c) */
#include "vrw_blend.h"
/* RwIm2DVertex as the game fills it: u, v (0..1 of the texture), colour (R, G, B, A bytes),
 * screen x, y (pixels of the camera's raster), screen z (between the device's near and far) */
typedef struct { float u, v; uint8_t rgba[4]; float x, y, z; } vrw_im2d_vertex;
/* Im2D: RenderWare primitive type (1 line list, 2 polyline, 3 triangle list, 4 strip, 5 fan,
 * 6 points), the vertices, and indices into them (NULL: the vertices in order). near / far:
 * the screen z range the device declares to the game. */
int vrw_im2d(uint32_t prim, const vrw_im2d_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, float near_z, float far_z);
/* a picture the game puts on the screen as it is (a movie frame): R, G, B, A bytes, w x h at
 * the screen's top left, in the game's order with the draws; at most 512 x 512 */
int vrw_screen_picture(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t stride_bytes);
/* hd1: a larger twin of a screen picture (vrw_draw.c): the hook copies it into dst and gives its size; NULL = none */
#define VRW_HD_W 960u
#define VRW_HD_H 544u
extern int (*vrw_picture_hd)(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t stride_bytes, const uint8_t **texels,
                             uint32_t *ow, uint32_t *oh);
void vrw_picture_hd_counts(uint32_t *drawn, uint32_t *missed);

/* screen effects (vrw29). A frame may draw passes after the game's picture: the first
 * vrw_fx_begin of a frame ends the picture (everything drawn so far goes into the picture
 * target, the screen's size) and starts a pass into `target` (VRW_FX_SCREEN, or effect target
 * 0..3, made with vrw_fx_target first). Im2D draws go into the current pass, in the pixels of its
 * target (an effect target's size, else the camera raster's as always). vrw_fx_source picks what
 * the next Im2D draws sample instead of their raster: VRW_FX_FROM_PICTURE or an effect target
 * (u, v 0..1 over all of it, filter and addressing as given); vrw_fx_program the effect program
 * of the next draws (vrw_job.h VRW_FX_*: lut = 256 RGBA entries or NULL, k = the colour factor,
 * channel 0..2 for LUT_CHANNEL); vrw_fx_plain: back to ordinary draws. Without vrw_fx_begin a
 * frame is drawn as before. A frame whose passes never draw the screen gets the picture copied
 * onto it. 1 = done, 0 = refused (counted). */
/* Effect targets are given out by the driver: vrw_fx_target_new makes one of w x h pixels for the
 * caller (ask once, keep the number k; the target is then VRW_FX_TARGET0 + k for vrw_fx_begin and
 * vrw_fx_source). VRW_FX_TARGET_COUNT = refused (no target left, or a bad size; counted). The last
 * of the backend's targets is kept for its own self-test, so VRW_FX_TARGET_COUNT - 1 are given out. */
enum { VRW_FX_SCREEN = 0, VRW_FX_FROM_PICTURE = 1, VRW_FX_TARGET0 = 2, VRW_FX_TARGET_COUNT = 14 };
unsigned vrw_fx_target_new(uint32_t w, uint32_t h);
/* F2: the same with a depth and stencil buffer of its own. A pass into it takes the game's
 * draws as the picture does (3D draws depth tested, Im3D, the camera's clears, projected lights):
 * the scene drawn again into a smaller image (a light map). Its depth and stencil start at 1 / 0. */
unsigned vrw_fx_target_new_depth(uint32_t w, uint32_t h);
int vrw_fx_begin(unsigned target, int clear, const uint8_t rgba[4]);
/* the same into the rectangle x, y, w x h of an effect target only: the pass's draws are placed in
 * it (clip space -1..1 over the rectangle), clipped to it, the clear only there; the rest of the
 * target keeps what earlier frames drew (several pictures in one target) */
int vrw_fx_begin_region(unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, int clear, const uint8_t rgba[4]);
/* a raster drawn as a texture shows the rectangle x, y, w x h of an effect target (what a pass into
 * it drew; u, v 0..1 over the rectangle) in place of its own texels (target VRW_FX_TARGET0 + k);
 * target VRW_FX_SCREEN: its own texels again. Undone when the raster is destroyed. 1 = done, 0 = refused (counted). */
/* the top-left w x h pixels of an effect target (RGBA, red in the low byte) copied into dst,
 * stride bytes a row, once the GPU has drawn this frame (the render thread copies them after the
 * frame's passes: dst must stay valid until then). One a frame. 1 = done, 0 = refused (counted). */
/* a picture of this frame's screen (half size, 24-bit BMP) written to `path` once the GPU has
 * drawn it (the render thread waits for the GPU then: a test run's points only). 1 = asked. */
int vrw_screen_shot(const char *path);
int vrw_fx_target_read(unsigned target, uint32_t w, uint32_t h, uint8_t *dst, uint32_t stride);
int vrw_texture_show_target(vrw_id raster, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
/* a texture as the driver holds it (diagnostics): size, the driver's format (VRW_TEX_*), whether its texels
 * are on the GPU (ready), have transparent texels, its palette's bytes and whether the palette is held, and
 * whether it is drawn from a 32-bit swizzled copy. 1 = known */
typedef struct { uint32_t w, h, palette_bytes; uint8_t format, ready, transparent, palette_held, draw_copy; } vrw_texture_desc;
int vrw_texture_query(vrw_id raster, vrw_texture_desc *d);
/* vrw70 (diagnostic): the driver's time on the game thread, by slot (VRW CPU); the game side adds its own (fog) */
enum { VRW_CPU_MESH, VRW_CPU_IM3D, VRW_CPU_IM2D, VRW_CPU_STATE, VRW_CPU_LIGHTS, VRW_CPU_SPOT, VRW_CPU_FX, VRW_CPU_TEXTURE, VRW_CPU_SHOW, VRW_CPU_FOG, VRW_CPU_N };
void vrw_cpu_add(unsigned slot, uint64_t us);
uint64_t vrw_cpu_now(void);
/* vrw71: the view-projection of the next 3D draws (row vectors: clip = (x, y, z, 1) x vp); 0 = no camera */
int vrw_view_projection_copy(float out[16]);
int vrw_fx_source(unsigned source, unsigned filter, unsigned addr_u, unsigned addr_v);
int vrw_fx_program(unsigned kind, const uint8_t lut[256][4], const float k[4], unsigned channel);
void vrw_fx_plain(void);
/* after a pass into an effect target: the next draws go into the frame's picture again, its
 * colour, depth and stencil as its earlier passes left them (only after another pass; 1 = done) */
int vrw_fx_resume_picture(void);
/* passes this frame can still take (a pass into a target and the picture again after it: 2) */
unsigned vrw_fx_pass_room(void);
/* sprites in world space (vrw_sprites.h) */
#include "vrw_sprites.h"

/* the 3D camera of a CameraBeginUpdate (RwCamera fields): projection (1 perspective,
 * 2 parallel), its frame's world matrix (RwMatrix as 16 floats: right, up, at, position rows),
 * view window, view offset, near and far planes */
/* fog_z: the camera's fog plane, where RenderWare's fog starts (it is full at far_z) */
typedef struct { uint32_t projection; float ltm[16], window[2], offset[2], near_z, far_z, fog_z; } vrw_camera_info;
void vrw_camera_view(const vrw_camera_info *c);

/* a mesh of a model or a world sector as the game's loaded geometry holds it: the vertex
 * format word of the file, the primitive (3 triangles, 4 strip, 5 fan), the number of indices
 * (or vertices when the format has no indices), the vertices and indices (native pointers,
 * read only) with keys that name them (the game's addresses, never dereferenced), and its
 * material: texture raster (0 = the geometry is not textured), the texture's filter/addressing
 * word, the material's colour, modulate = the geometry's "material colour" flag. The game's
 * colours (its material setup 089671D0): unlit, vertex colour x material colour; lit, material
 * ambient x ambient light + vertex colour (prelit) + the lights x material diffuse, the two
 * material factors tinted by the material colour when modulate. */
typedef struct {
    vrw_id key, index_key, raster;
    uint32_t vtype, prim, count, nverts, filter_addressing;
    const uint8_t *vertices, *indices;
    uint8_t colour[4];
    /* a skinned mesh: the bone matrices its vertex weights refer to, in weight order (RwMatrix,
     * 16 floats each, the model's space); nbones is the mesh's whole bone list (the driver
     * refuses more than 8, only the first 8 are given); 0 = not skinned */
    uint32_t nbones;
    const float *bones[8];
    /* the resource's mesh matrix (RwMatrix) applied before the world matrix, NULL = identity;
     * matfx: drawn by a material-effects pipeline (counted; its passes: uv_on / env below) */
    const float *mesh_matrix;
    uint8_t matfx;
    /* skinned: 1 = a bone list the boundary could not read whole (a matrix not in memory, no
     * bones): refused, not drawn in the bind pose */
    uint8_t bad_bones;
    /* lighting (RenderWare): lit = the geometry is lit (its flag) and the lights given with
     * vrw_lights_set for this object (light_owner) light it; prelit = its vertex colours are
     * the base colour; ka / kd = the material's ambient and diffuse factors */
    uint8_t lit, prelit, modulate;
    vrw_id light_owner;
    float ka, kd;
    /* the resource entry the mesh's data is in (the game's instanced copy of the geometry) */
    vrw_id entry;
    /* vrw32: an indexed skin (NULL = none; nbones is 0 with it): each vertex names its own bones
     * (vrw_skin_source); the mesh's vertices give the rest (texture coordinates, colours) */
    const struct vrw_skin_source *skin;
    /* vrw36: the mesh receives projected lights (vrw_light_project): the boundary says which, as the
     * game decides it */
    uint8_t receiver;
    /* vrw252 (B37): the mesh casts no spot light (flashlight) shadow: the player's own atomics and his weapon (vrw257)
     * (as vrw128 does for our own model of him: the lamp is in his hand). 0 = casts */
    uint8_t nocaster;
    /* vrw52: material effects (RenderWare MatFX), one draw of the mesh each; the boundary draws a
     * mesh again for a second pass (another raster, the render states of that pass in force).
     * uv_on: the texture coordinates are transformed, u' = u uv[0] + v uv[1] + uv[2],
     * v' = u uv[3] + v uv[4] + uv[5]. env: this draw is an environment-map pass (vrw_env_pass);
     * its texture coordinates come from the normals, uv_on is not used with it. */
    uint8_t uv_on;
    float uv[6];
    const struct vrw_env_pass *env;
    /* vrw105: a skinned mesh's whole bone palette (palette_n matrices, RwMatrix, 16 floats each, the
     * model's space; bones[] are some of them), NULL = not given: our own models move by it (vrw_own.c) */
    const float *palette;
    uint32_t palette_n;
    /* vrw106/vrw108: the animations the skinned mesh's skeleton plays, for our own models' bones the game's
     * skeleton has not (vrw_own.c). anim[layer][k]: layer 0 the whole body, 1 the upper body (on when
     * anim_upper); k 0 the animation playing, 1 and 2 the two a cross-fade blends (anim_blend[layer] = the
     * second one's weight, 0 = no cross-fade). frames 0 = none known. */
    vrw_anim_at anim[2][3];
    float anim_blend[2];
    uint8_t anim_upper;
    /* vrw109: a morphing mesh's (the face's) target weights this frame, morph_n of them, NULL = none:
     * our own models' faces follow them (vrw_own.c) */
    const float *morph;
    uint32_t morph_n;
} vrw_mesh;
/* vrw52: an environment-map pass of a mesh (MatFX environment map). Texture coordinates from the
 * vertex normal n in the model's space (a skinned mesh's: moved by its bones), made unit length:
 *   s = 0.5 - 0.5 (n M).x, t = 0.5 - 0.5 (n M).y   (row vector n),
 * M = the 3 x 3 part of world x inverse(frame), world = the matrix given to vrw_mesh_draw (the
 * mesh matrix not in it; NULL: identity), frame = the environment's frame matrix (RwMatrix, 16
 * floats; NULL = the current camera's frame matrix, vrw_camera_view's ltm). Colour (grey):
 * coef + diffuse x the light of the object's lights at the vertex (as in lighting: N.L, fading,
 * spot cone; none when the mesh is not lit), clamped to 1; alpha 1. The texture: the mesh's
 * raster and filter_addressing; blend, depth, alpha test and fog: the render states in force. */
typedef struct vrw_env_pass { const float *frame; float coef, diffuse; } vrw_env_pass;
/* an indexed skin: vertex k (k = the mesh's vertex number, below nverts) at vertices + k x
 * stride: its position (float x3) at pos, its normal (s8 x3, / 127) at nrm when has_nrm, its
 * bones' numbers (u8 x influences, 1..4) at idx and their weights (u8 x influences, / 255;
 * none when !has_wt: one bone, weight 1) at wt. The bones: palette_n matrices (RwMatrix,
 * 16 floats each, the model's space) at palette. Moved by its bones on the GPU; the driver
 * draws such a mesh in pieces of at most 8 bones. */
typedef struct vrw_skin_source {
    const uint8_t *vertices;
    const float *palette;
    uint32_t stride, nverts, palette_n;
    uint8_t pos, nrm, has_nrm, idx, wt, has_wt, influences;
} vrw_skin_source;
/* the lights of one object (RenderWare: directional / point / spot lights in the world's and
 * the sectors' lists that reach it, and the ambient lights summed). Colours 0..1. A light
 * shines along `at` (its frame's at vector); point and spot lights fade as 1 / (k0 + k1 d +
 * k2 d^2); a spot light lights only where the angle to `at` has a cosine >= cos_cut, softened
 * by cos^exponent. */
typedef struct {
    uint8_t kind;                      /* VRW_LIGHT_* */
    float colour[3], pos[3], at[3], att[3], cos_cut, exponent;
} vrw_light;
enum { VRW_LIGHT_DIRECTIONAL = 1, VRW_LIGHT_POINT = 2, VRW_LIGHT_SPOT = 3, VRW_LIGHTS = 4 };
typedef struct {
    uint32_t count;                    /* lights in light[] (at most VRW_LIGHTS) */
    vrw_light light[VRW_LIGHTS];
    float ambient[3];
    uint8_t any;                       /* a light of the object's lists is on (RenderWare lights the geometry) */
} vrw_lights;
/* the lights of the object `owner` (an atomic), used by its meshes drawn next; NULL = none */
void vrw_lights_set(vrw_id owner, const vrw_lights *lights);
/* RenderWare (re)wrote the data of the resource entry `entry` (new, re-instanced or morphed):
 * the driver's copies of its meshes are rebuilt when next drawn */
void vrw_mesh_entry_changed(vrw_id entry);
/* meshes the boundary could not hand over (fields out of range, more meshes than it reads):
 * counted by the driver */
void vrw_mesh_skipped(uint32_t n);
/* the format's helpers for the boundary: bytes a vertex, bytes an index (0: no indices), and
 * the number of vertices the indices use */
uint32_t vrw_mesh_vertex_stride(uint32_t vtype);
uint32_t vrw_mesh_index_bytes(uint32_t vtype);
uint32_t vrw_mesh_vertex_count(uint32_t vtype, const uint8_t *indices, uint32_t count);
/* draw a mesh: world = the model's world matrix (16 floats, RwMatrix), NULL = a world sector */
int vrw_mesh_draw(const vrw_mesh *m, const float *world);

/* a projected light (vrw32): the opaque 3D draws of receivers (vrw_mesh.receiver) of the current picture pass so far (since the
 * frame's picture began or was last resumed; blending off, depth written) drawn once more,
 * adding (ONE + ONE, colour only) the light of up to two point lights (diffuse: N.L, fading
 * 1 / (k0 + k1 d + k2 d^2), colour 0..1 each, clamped to 1 together) times a texture projected
 * from world space ((s, t, -, q) = world position x tex_from_world, row vectors as RwMatrix;
 * sampled at s / q, t / q, linear, clamped; nothing where q <= 0) times scale. Depth tested
 * against the draws' own depth (same vertices, same transform), not written; the stencil test of
 * the render states in force (RenderWare's stencil states). Returns the draws added (0: none or
 * refused, counted). */
typedef struct {
    vrw_id raster;
    float tex_from_world[16];
    float scale;
    uint32_t nlights;
    struct { float pos[3], colour[3], att[3]; } light[2];
    /* vrw55: the light's shadow, from a light view drawn earlier this frame (vrw_light_view_begin)
     * whose view_proj agrees with tex_from_world (a world point at s / q, t / q of the texture lies
     * at that point of the view's rectangle, u to the right, v down; its clip w is q).
     * shadow_target: that view's effect target (VRW_FX_TARGET0 + k), 0 = no shadow; shadow_rect:
     * its rectangle x, y, w, h in the target's pixels; shadow_depth_k: the view's depth_k. A
     * fragment is lit where (q - shadow_bias[0] - shadow_bias[1] x q x tan b) x depth_k is not
     * beyond the distance the view kept there (q and shadow_bias[0] in the distance's units,
     * shadow_bias[1] a fraction of q; b the angle between the surface's normal and the direction to
     * the first light, its cosine at least 0.2; no normal: 0), in each of the 2 x 2 texels around
     * s / q, t / q (the light times the share of them that pass); farther than the view's range
     * counts as its far end.
     * A shadow that does not fit the target is refused (counted) and the light drawn unshadowed. */
    unsigned shadow_target;
    uint32_t shadow_rect[4];
    float shadow_depth_k, shadow_bias[2];
} vrw_projected_light;
uint32_t vrw_light_project(const vrw_projected_light *p);
/* vrw55: a light's view of the scene (lamp shadows). Opens a pass into the rectangle x, y, w x h
 * of an effect target made with vrw_fx_target_new_depth, cleared to the farthest distance and
 * depth 1. Until vrw_light_view_end every 3D draw (meshes, Im3D) goes into it with view_proj (16
 * floats, row vectors as RwMatrix: world -> clip, x and y -1..1 over the rectangle with y up, z
 * -1..1 near..far, w = the distance along the light's axis) in place of the camera's, whatever
 * camera and draw buffer the game has: no texture, blend, alpha test, fog or culling; depth tested
 * and written (the nearest kept); its colour is w x depth_k (clamped to 0..1) in 16 bits, R the
 * high byte, G the low byte (B 0, A 1). 2D draws, sprites, clears and projected lights are not
 * drawn into it (counted). 1 = open. */
int vrw_light_view_begin(unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const float view_proj[16], float depth_k);
/* closes the light view: the next draws go into the frame's picture again (vrw_fx_resume_picture).
 * A frame's end closes it too (counted). 1 = it was open */
int vrw_light_view_end(void);
/* vrw91: a limit for the depth-only draws (vrw_object_blend DEPTH_ONLY): a mesh whose bounding
 * sphere lies wholly farther than `far` from `eye` (world space) is not drawn, counted (VRW DEPTHCUT).
 * The fog mask's depth pass sets it: nothing beyond the farthest puff can hide a puff. far <= 0: off. */
void vrw_depth_limit(const float eye[3], float far);
/* vrw94: 1 = the depth-only draws of world sectors (meshes drawn without a world matrix) are left out,
 * only objects (vehicles, props, characters) write depth; counted (VRW DEPTHCUT sectors_skipped) */
void vrw_depth_objects_only(int on);
/* A spot light (a flashlight, a lamp), lit per pixel. It lights the receivers (vrw_mesh.receiver: opaque,
 * depth written, with a world matrix) the frame's picture holds so far: a lit one in its own draw (its
 * texture x colour (the material's) x the light added before its fog), any other drawn again adding the
 * same (ONE + ONE, depth equal, nothing written but colour; only in the cone's rectangle on the screen). The light at a point p of a surface with normal n:
 *   colour x pattern(s, t) x max(n . l, 0) / (k0 + k1 d + k2 d^2) x lit-share
 * d the distance from the light, l the direction to it, (s, t) = ((p - pos) . right, (p - pos) . up) /
 * ((p - pos) . at x tan_half): -1..1 across the cone (the pattern's texture spans it, up at its top;
 * no pattern: a round spot fading at its edge); nothing behind the light or outside the cone.
 * shadow: the light's view of the opaque draws of the picture so far (cut-outs and lines left out)
 * is drawn first, near_z..far_z along the axis (the driver's own shadow target, 2 x 2 views of 256 x
 * 256 a frame; a further shadowed light is drawn unshadowed, counted); lit-share = the share of the
 * 2 x 2 texels around (s, t) whose surface is not nearer the light than p (with bias[0] in distance
 * units and bias[1] shadow-map texels x the slope, vrw81). Fog: the light added fades as the draw's fog does.
 * right, up, at: unit vectors, at right angles. Returns the receivers drawn again. */
typedef struct {
    float pos[3], right[3], up[3], at[3];
    float tan_half;
    float colour[3];
    float att[3];
    vrw_id pattern;                 /* a raster (as vrw_mesh.raster), 0 = none */
    int shadow;
    float near_z, far_z, bias[2];
    int map_full;                   /* vrw126: the light map at the picture's size (960 x 544); 0: 512 x 320 */
} vrw_spot;
uint32_t vrw_spot_light(const vrw_spot *s);
/* the current camera's eye in world space (a perspective camera): 1 = known */
int vrw_camera_eye(float eye[3]);

/* Im3D (step 1 D1, vrw_im3d.c): RenderWare's immediate-mode 3D. A transform hands over n
 * vertices: position (3 floats), u v (2 floats, NULL = 0 0), colour (R, G, B, A bytes, NULL =
 * opaque white), each `stride` bytes from one vertex to the next (native pointers, read during
 * the call only), in the space of `world` (RwMatrix, 16 floats; NULL = world space). Renders
 * draw primitives from them (RenderWare primitive 1 line list, 2 polyline, 3 triangle list,
 * 4 strip, 5 fan, 6 points; indices into the transform's vertices, NULL = in order) with the
 * render states in force and the current camera, in the game's order with the other draws;
 * end closes the transform. Results as RenderWare's: transform 1, render 0 = no transform
 * open, end 0 = none was open. vrw_im3d_refused: calls the boundary did not hand over (counted). */
typedef struct { const float *pos; const float *uv; const uint8_t *rgba; uint32_t stride; } vrw_im3d_vertices;
int vrw_im3d_transform(const vrw_im3d_vertices *v, uint32_t n, const float *world);
int vrw_im3d_render(uint32_t prim, const uint16_t *index, uint32_t ni);
int vrw_im3d_end(void);
void vrw_im3d_refused(uint32_t n);
/* vrw97: quads written straight into this frame's Im3D memory (no copy, no index list). reserve: room
 * for n quads (4 vertices each; NULL = none: more than 4096 in a frame, or no memory); the caller writes
 * the positions and the colour's R G B of the vertices it uses (any thread, before the draw); u v of a
 * quad's corners 0..3 are (0,0) (1,0) (1,1) (0,1), alpha 255, set by the driver. draw: the first m quads
 * from q (triangles 0 1 2, 0 2 3), world space, with the render states in force (as an Im3D render). */
typedef struct { float x, y, z, u, v; uint8_t rgba[4]; float n[3]; } vrw_quad_vtx;
vrw_quad_vtx *vrw_im3d_quads_reserve(uint32_t n);
/* vrw171: the driver queue (vrw_mesh.c) off while any caller wants it off: who 1 the debug menu, 2 the bench */
void vrw_queue_off(unsigned who, int off);
int vrw_im3d_quads_draw(const vrw_quad_vtx *q, uint32_t m);
/* vrw114: the last 3D draw (a fog mask's puffs) fades out where the scene is nearer than it, over `length` (world units),
 * the scene's depth being the last frame's picture's (the backend keeps it); 1 = marked */
int vrw_draw_last_fogsoft(float length);
/* vrw115: this frame's picture depth is made into the small depth map after it (for the next frames); the map
 * (w x h texels of 4 bytes, window depth (R + G / 255) / 255, row 0 the top, uncached), NULL = none
 * yet; the perspective camera's near and far planes (0 = none) */
void vrw_depth_map_request(void);
const uint8_t *vrw_depth_map(uint32_t *w, uint32_t *h);
int vrw_camera_planes(float *n, float *f);
void vrw_im3d_report(void);

/* glare (vrw_im3d.c, vrw_draw.c): visibility tests. vrw_vis_test_im3d: the last Im3D render of
 * this frame (since the last transform; it drew, with the render states it was drawn with) also
 * counts its samples that pass its depth and stencil tests into test k (0..VRW_VIS_TESTS - 1).
 * The draw itself is unchanged. 1 = marked; 0 = refused (no such draw: none since the transform,
 * it was not drawn, it was marked already; k out of range; counted).
 * The answer comes once the GPU has drawn that frame (two or three shown frames later; nothing
 * waits for it): vrw_vis_result gives test k's latest answer, 1 = a sample passed, 0 = none,
 * and *frame = the vrw_frames_shown() value at the time of the test it answers (0 = no answer
 * yet). A test of a frame whose drawing was lost is never answered (counted). */
enum { VRW_VIS_TESTS = 32 };
int vrw_vis_test_im3d(unsigned k);
int vrw_vis_result(unsigned k, uint64_t *frame);
/* the counts of the tests since the start, for the boundary's log line: marked, refused, frames
 * with tests, frames answered, frames lost (no fence), answers "a sample passed" */
typedef struct { uint64_t marked, refused, frames, answered, lost, seen; } vrw_vis_counts;
void vrw_vis_counts_get(vrw_vis_counts *out);

/* pictures of the game's screens (JPEG files): the size of the picture, then the picture
 * decoded straight into a raster created at that size with 8888 texels */
int vrw_jpeg_size(const uint8_t *file, uint32_t bytes, uint32_t *w, uint32_t *h);
int vrw_raster_from_jpeg(vrw_id r, const uint8_t *file, uint32_t bytes);

/* core split stage 1: the second producer (split/scene_packet.h, the driver section, says how they are used) */
unsigned vrw_split_mark(void);
void vrw_split_begin(uint32_t frame, unsigned mark);
void vrw_split_end(void);
void vrw_split_close(uint32_t frame);
void vrw_split_frame_done(uint32_t frame);
void vrw_split_handover(int builder);

/* FXGPU stage 1 (vrw_fxkeys.c): one GPU-readable block (CDRAM preferred) for packed effect
 * animation data; the first call's size is allocated once; NULL = refused (final) */
void *vrw_fx_keys_block(uint32_t bytes, uint32_t *given);

/* screen effects, part 2 (postfx): effect images, effect draws, the frame so far as a source */
#include "vrw_fx2.h"
#endif
