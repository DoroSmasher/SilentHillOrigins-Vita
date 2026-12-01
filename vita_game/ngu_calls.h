/* Claude 310: the native GU entry points the libgu wrappers call (prepare_ngu.py). */
#ifndef SHO_NGU_CALLS_H
#define SHO_NGU_CALLS_H
#include <stdint.h>
enum {
    NGU_ALPHA_TEST, NGU_DEPTH_TEST, NGU_SCISSOR_TEST, NGU_STENCIL_TEST, NGU_BLEND,
    NGU_CULL_FACE, NGU_DITHER, NGU_FOG, NGU_CLIP_PLANES, NGU_TEXTURE_2D,
    NGU_LIGHTING, NGU_LIGHT0, NGU_LIGHT1, NGU_LIGHT2, NGU_LIGHT3,
    NGU_LINE_SMOOTH, NGU_PATCH_CULL_FACE, NGU_COLOR_TEST, NGU_COLOR_LOGIC_OP,
    NGU_FACE_NORMAL_REVERSE, NGU_PATCH_FACE, NGU_FRAGMENT_2X
};
void ngu_set_enable(int bit, int on);
void ngu_set_matrix(int type, uint32_t m, int relative);
/* Absolute / camera-relative affine writers; do not emit command words. */
void ngu_native_matrix43(int type, uint32_t matrix, int camera_relative);
void ngu_bone_matrix(int i, uint32_t m);
void ngu_viewport(int cx, int cy, int w, int h);
void ngu_offset(int x, int y);
void ngu_scissor(int x, int y, int w, int h);
void ngu_scissor_set(int x, int y, int w, int h);
void ngu_scissor_enable(int on);
void ngu_depth_range(int near_, int far_);
void ngu_draw_buffer(int psm, uint32_t fbp, uint32_t fbw);
void ngu_depth_buffer(uint32_t zbp, uint32_t zbw);
void ngu_blend_func(int op, int src, int dst);
void ngu_blend_fix(int dst, uint32_t c);
void ngu_alpha_func(int f, int ref, int mask);
void ngu_depth_func(int f);
void ngu_depth_mask(int off);
void ngu_stencil_func(int f, int ref, int mask);
void ngu_stencil_op(int fail, int zfail, int zpass);
void ngu_pixel_mask(uint32_t m);
void ngu_front_face(int f);
void ngu_shade_model(int m);
void ngu_fog(float near_, float far_, uint32_t colour);
void ngu_color_func(int f, uint32_t ref, uint32_t mask);
void ngu_light(int l, int type, int comps, uint32_t pos);
void ngu_light_att(int l, float a0, float a1, float a2);
void ngu_light_spot(int l, float exp_, float cutoff, uint32_t dir);
void ngu_light_color(int l, int which, uint32_t c);
void ngu_light_mode(int m);
void ngu_ambient(uint32_t abgr, int part);
void ngu_material(int which, uint32_t c);
void ngu_color_material(uint32_t m);
void ngu_specular(float p);
void ngu_tex_mode(int psm, int maxmips, int multiclut, int swizzle);
void ngu_tex_image(int level, int w, int h, uint32_t tbw, uint32_t tbp);
void ngu_tex_func(int tfx, int tcc);
void ngu_tex_double(int on);
void ngu_tex_env_color(uint32_t c);
void ngu_tex_filter(int min, int mag);
void ngu_tex_wrap(int u, int v);
void ngu_tex_level_mode(int mode, float bias);
void ngu_tex_scale(float u, float v);
void ngu_tex_offset(float u, float v);
void ngu_tex_map_mode(int mode, int a, int b);
void ngu_tex_proj_map_mode(int mode);
void ngu_clut_mode(int fmt, int shift, int mask, int start);
void ngu_clut_load(int blocks, uint32_t addr);
void ngu_draw_array(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices);
void ngu_clear_from_game(uint32_t flags);
void ngu_clear_sprites(int on);   /* P87: around sceGuClear's body */
void ngu_start(int cid, uint32_t list, int words);
/* Changes only when a new native frame is actually published. */
uint32_t ngu_publication_serial(void);
void ngu_temporary_memory(uint32_t address,uint32_t bytes);
void ngu_call_list(uint32_t list);
void ngu_finish(void);   /* sceGuFinish (089833E4), fmv2 */
void ngu_rw_mesh_header(uint32_t flags);
void ngu_rw_material(uint32_t mat, uint32_t flags);
void ngu_rw_mesh_end(void);
void ngu_rw_uv_transform(uint32_t m);
void ngu_rw_uv_transform_end(void);
void ngu_rw_matfx_header(uint32_t atomic, uint32_t flags);
void ngu_tex_words(const uint32_t *w, unsigned n);
void ngu_light_mark(unsigned kind, unsigned slot);
void ngu_copy_image_args(uint32_t psm, uint32_t sx, uint32_t sy, uint32_t w, uint32_t h, uint32_t srcw, uint32_t src,
                         uint32_t dx, uint32_t dy, uint32_t dstw, uint32_t dst);
/* REA 0898B2BC: native RAM RGBA -> surface transfer. Returns zero only for
 * the existing, unmigrated VRAM/readback/16-bit paths. */
int ngu_upload_rgba_image(uint32_t src,uint32_t srcw,uint32_t sx,uint32_t sy,
    uint32_t dst,uint32_t dstw,uint32_t dx,uint32_t dy,uint32_t w,uint32_t h,uint32_t mode);
/* bug56 (B6): around REA 088E910C, the screen grab into a RAM image (the
 * inventory's status box): its draw/clear records carry NGU_GRAB_MARK in
 * copy[0], its VRAM -> RAM transfer is an NGU_REC_COPY with NGU_COPY_TO_RAM
 * in copy[0] (ngx_ram_grab). */
void ngu_grab_scope(int on);
#define NGU_GRAB_MARK 0x47524142u
#define NGU_COPY_TO_RAM 0x100u
/* s1b: a particle batch of ptx_native.c (ptx_batch.h) at this point of the
 * frame: an NGU_REC_PTX record whose payload is the raster's texture
 * descriptor (the raster's words over the current CLUT mode), then `payload`
 * (sho_ptx_header + vertices). ngx draws it with its own pass (ngx_ptx.inc). */
/* s1c: before a cloud field's fog-mask sprites (cloud_native.c, see ngu.c). */
void ngu_cloud_mask_field(const uint32_t *tex_words, unsigned n);
int ngu_ptx_record(const uint32_t *tex_words, unsigned tex_count, const void *payload, uint32_t bytes);
/* SHADOW mode (ngu_check.c). */
void ngu_check_words(uint32_t fn, uint32_t from, uint32_t to);
void ngu_rw_words(uint32_t fn, uint32_t from, uint32_t to);
#endif
