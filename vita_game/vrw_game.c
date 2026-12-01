/* The boundary between the game (recompiled MIPS: its RenderWare objects live in PSP memory)
 * and the Vita RenderWare driver (vita_game/vrw/). Hash-pinned (vrw_pinned.sha256):
 * any change fails the build until the new hash is approved.
 *
 * What this file does:
 *  - reads the fields of the game's RenderWare objects (RwRaster, RwCamera, RwImage,
 *    RwTexture) into the driver's C values, calls the driver, writes back what it returned;
 *  - gives the game the buffers a raster lock hands out, in the game's memory;
 *  - reads a texture file through RenderWare's stream functions and creates the raster
 *    and texture with RenderWare's own functions (the driver decodes the file);
 *  - makes the raster of a screen picture (a JPEG file: the inventory background, the tips)
 *    in place of the game's 088B7BB4 / 088B7C8C: takes the file's bytes, creates the raster
 *    with RwRasterCreate at the picture's size, the driver decodes the file into it;
 *  - a movie frame (08887F40, through menu_movie_native.c): reads the frame's address from the
 *    game's request (+20; 480 x 272, 512 pixels a row, 4 bytes a pixel, as the game's own copy
 *    of it says) and hands the pixels to the driver, read only;
 *  - models and world sectors (N2 step 4, 0896B728 the render callback of the atomic and
 *    sector pipelines): reads the mesh records of the geometry's resource block and hands the
 *    vertices and indices to the driver (native pointers, read only), with the material's
 *    texture raster, filter/addressing word and colour, and a model's world matrix (its
 *    frame's LTM); at a camera's begin it reads the camera's projection, view window, offset,
 *    near/far and its frame's LTM;
 *  - skinned models (089534A8, the skinned render callback): the same mesh records, and per mesh
 *    the bone matrices its weights use, from the palette the game's skin code computed for
 *    this model this frame (RpSkin: per mesh a run list of bones in the geometry's skin data,
 *    the palette at *08CF808C, the skin data at geometry + *08CF8088), read only;
 *  - material-effects models (0894DF94 static, 08952074 skinned: the MatFX pipelines' render
 *    callbacks): the same records, and the effects (vrw52, vrw_game_matfx.inc). For the static
 *    callbacks the resource's mesh matrix (after the mesh records and 16 bytes: record word
 *    0x12, an RwMatrix; applied unless its identity flag 0x20000 is set) goes with each mesh;
 *  - render states and Im2D (N2 step 3): passes the state numbers and values, reads the
 *    game's Im2D vertex and index arrays (native pointers, read only) and the screen z range
 *    the RenderWare device declares (its fields +8 near, +0C far; the device at 08CF89C0).
 *
 * The decisions this file makes (the audit's list; everything else is the driver's):
 *  - buffer ownership: lock buffers are the boundary's (freed on unlock / destroy); on
 *    destroy, a "don't allocate" raster's pixel and palette fields are the game's, not freed;
 *    the extra palette at raster extension +0x64 is freed only when it does not lie in PSP
 *    video memory (address bit 0x04000000), RenderWare's malloc never returns such memory;
 *  - a palette locked on its own (LockPalette) is reused by a texel lock, and a palette
 *    unlock while the texels are locked waits for the texel unlock;
 *  - the root raster is the raster's parent field (RenderWare: the root points at itself);
 *  - a screen picture's file is read whole (at most 8 MB) into a buffer of the Vita's own
 *    memory; a picture that does not decode is no raster (0), no fallback;
 *  - failure paths: undo what was done, return FALSE;
 *  - Im2D: a vertex array of more than 65536 vertices or an index array of more than 196608
 *    indices is not read (the driver's frame buffers hold no more), the call returns TRUE.
 *
 * Game code this file calls (the complete list, by address):
 *  RenderWare memory: malloc *(*08D8D484), free *(*08D8D484 + 4)
 *  the game's raster-destroy hook 088DE90C (removes the raster from the game's raster table;
 *    the PSP driver called it first in destroy)
 *  RenderWare engine: 08990CD8 RwStreamFindChunk, 08994A18 RwStreamRead,
 *    08978EC0 RwRasterCreate, 08978CF8 RwRasterDestroy, 0897AC4C RwTextureCreate,
 *    0897AD2C RwTextureSetName, 0897ADE8 RwTextureSetMaskName, 08994D2C RwStreamClose
 *  the transparent list (vrw_game_blend.inc): 088E0A20 (draws one list atomic: its default
 *    render callback, then marks it drawn), called by vrw_game_list_add / vrw_game_list_fade
 *  the game's resources: 08913584 (the package by name), 08912BE0 (a resource by name: its
 *    bytes at +18, their size at +1C), 089141BC (open a file of the game's archive as a stream)
 *
 * RwRaster: +0 parent, +4 pixels, +8 palette, +0C width, +10 height, +14 depth, +18 stride,
 * +20 type, +21 flags, +22 private flags, +23 format, +24..+30 original pixels/width/height/
 * stride; raster + *08D8CBC0 + 0x64: an extra palette the PSP driver's reader allocated.
 * RwDevice (08CF89C0): +8 near screen z, +0C far screen z (floats).
 * RwCamera: +4 frame, +14 projection, +60 raster, +68 view window, +78 view offset, +80 near,
 * +84 far. RwFrame: +50 LTM (16 floats). RpAtomic: +4 frame. RwTexture: +0 raster, +50
 * filter/addressing. RpMaterial: +0 texture, +4 colour. Resource block (RwResEntry): +1E mesh
 * count, +20 meshes of 32 bytes: +4 material, +0C primitive, +10 vertex format, +14 count,
 * +18 indices, +1C vertices. RwImage: +4 width, +8 height, +0C depth, +10 stride, +14 pixels,
 * +18 palette. RwTexture: +0 raster, +50 filtering/addressing (low 16 bits). */
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include "vrw/vrw_driver.h"

#if SHO_VRW
enum { R_PARENT = 0x00, R_PIXELS = 0x04, R_PALETTE = 0x08, R_W = 0x0C, R_H = 0x10, R_DEPTH = 0x14, R_STRIDE = 0x18,
       R_TYPE = 0x20, R_FLAGS = 0x21, R_PRIV = 0x22, R_FORMAT = 0x23, R_OPIXELS = 0x24, R_OW = 0x28, R_OH = 0x2C, R_OSTRIDE = 0x30,
       CAM_RASTER = 0x60, EXT_PALETTE2 = 0x64, IMG_W = 4, IMG_H = 8, IMG_DEPTH = 0x0C, IMG_STRIDE = 0x10, IMG_PIXELS = 0x14, IMG_PALETTE = 0x18,
       TEX_RASTER = 0, TEX_FILTER = 0x50 };

static uint32_t rd32(uint32_t a){ return psp_read32(a & PSP_ADDR_MASK); }
static void wr32(uint32_t a, uint32_t v){ psp_write32(a & PSP_ADDR_MASK, v); }
static uint8_t rd8(uint32_t a){ const uint8_t *p = psp_mem_ptr(a & PSP_ADDR_MASK, 1); return p ? *p : 0u; }
static void wr8(uint32_t a, uint8_t v){ uint8_t *p = psp_mem_ptr(a & PSP_ADDR_MASK, 1); if (p) { *p = v; psp_mem_mark_write(a & PSP_ADDR_MASK, 1); } }
static void *native(uint32_t a, uint32_t bytes){ return a && bytes ? psp_mem_ptr(a & PSP_ADDR_MASK, bytes) : NULL; }
static void wrote(uint32_t a, uint32_t bytes){ if (a && bytes) psp_mem_mark_write(a & PSP_ADDR_MASK, bytes); }
static uint32_t call(uint32_t fn, const uint32_t *a, int n){ return psp_call_guest(fn, a, n); }
static uint32_t rw_malloc(uint32_t bytes){ const uint32_t t = rd32(0x08D8D484u), a[2] = { bytes, 0x30411u }; return t && bytes ? call(rd32(t), a, 2) : 0u; }
static void rw_free(uint32_t p){ const uint32_t t = rd32(0x08D8D484u), a[1] = { p }; if (t && p) call(rd32(t + 4u), a, 1); }
static uint32_t root_of(uint32_t r){ const uint32_t p = r ? rd32(r + R_PARENT) : 0u; return p ? p : r; }
static void target_of(uint32_t cam, vrw_target *t, const vrw_target **out){
    const uint32_t root = root_of(rd32(cam + CAM_RASTER));
    *out = NULL;
    if (!root) return;
    t->raster = root; t->w = rd32(root + R_W); t->h = rd32(root + R_H); t->type = rd8(root + R_TYPE);
    *out = t;
}
static void write_fields(uint32_t r, const vrw_raster_fields *f){
    wr32(r + R_W, f->w); wr32(r + R_H, f->h); wr32(r + R_DEPTH, f->depth); wr32(r + R_STRIDE, f->stride);
    wr8(r + R_TYPE, f->type); wr8(r + R_FLAGS, f->flags); wr8(r + R_FORMAT, f->format);
}
static void set_priv(uint32_t r, uint32_t bits, int on){
    const uint32_t parent = root_of(r);
    wr8(r + R_PRIV, (uint8_t)(on ? rd8(r + R_PRIV) | bits : rd8(r + R_PRIV) & ~bits));
    if (parent != r) wr8(parent + R_PRIV, (uint8_t)(on ? rd8(parent + R_PRIV) | bits : rd8(parent + R_PRIV) & ~bits));
}
static int image_of(uint32_t img, vrw_image *i){
    i->w = rd32(img + IMG_W); i->h = rd32(img + IMG_H); i->depth = rd32(img + IMG_DEPTH); i->stride = rd32(img + IMG_STRIDE);
    i->pixels = native(rd32(img + IMG_PIXELS), i->stride * i->h);
    i->palette = i->depth <= 8u && i->depth ? native(rd32(img + IMG_PALETTE), 4u << i->depth) : NULL;
    return i->pixels != NULL;
}

/* ---- the frame ---- */
static float rdf(uint32_t a){ const uint32_t v = rd32(a); float f; memcpy(&f, &v, 4); return f; }
/* vrw106/vrw108: an interpolator's animation (+0; its +4 frame count, +0C duration) and time (+4) */
static void anim_of(vrw_anim_at *o, uint32_t ip){
    const uint32_t an = ip ? rd32(ip) : 0u;
    if (an) { o->frames = rd32(an + 4u); o->duration = rdf(an + 0x0Cu); o->time = rdf(ip + 4u); }
}
static void ltm_of(uint32_t frame, float *m){ for (unsigned k = 0; k < 16u; k++) m[k] = rdf(frame + 0x50u + 4u * k); }
int vrw_game_camera_begin(uint32_t cam){
    vrw_target t; const vrw_target *tp = NULL;
    if (cam) {
        target_of(cam, &t, &tp);
        vrw_camera_info ci; memset(&ci, 0, sizeof ci);
        const uint32_t frame = rd32(cam + 4u);
        if (frame) {
            ci.projection = rd32(cam + 0x14u); ltm_of(frame, ci.ltm);
            ci.window[0] = rdf(cam + 0x68u); ci.window[1] = rdf(cam + 0x6Cu); ci.offset[0] = rdf(cam + 0x78u); ci.offset[1] = rdf(cam + 0x7Cu);
            ci.near_z = rdf(cam + 0x80u); ci.far_z = rdf(cam + 0x84u); ci.fog_z = rdf(cam + 0x88u);
        }
        vrw_camera_view(frame ? &ci : NULL);
    }
    const int begun = vrw_camera_begin(cam, tp);
    return begun;
}
int vrw_game_camera_clear(uint32_t cam, uint32_t rgba, uint32_t mode){ vrw_target t; const vrw_target *tp = NULL; if (cam) target_of(cam, &t, &tp); return vrw_camera_clear(cam, tp, native(rgba, 4), mode); }
int vrw_game_camera_end(void){ return vrw_camera_end(); }
int vrw_game_show_raster(uint32_t raster, uint32_t flags){ vrw_show_flags(flags); return vrw_show_raster(root_of(raster)); }   /* vrw129d: the flip flags (B36) */

/* ---- rasters ---- */
int vrw_game_raster_create(uint32_t r, uint32_t flags){
    vrw_raster_fields f; memset(&f, 0, sizeof f);
    f.w = rd32(r + R_W); f.h = rd32(r + R_H); f.depth = rd32(r + R_DEPTH);
    wr32(r + R_PIXELS, 0); wr32(r + R_PALETTE, 0); wr32(r + rd32(0x08D8CBC0u) + EXT_PALETTE2, 0);
    if (!vrw_raster_create(r, &f, flags)) return 0;
    write_fields(r, &f);
    wr32(r + R_OPIXELS, 0); wr32(r + R_OW, f.w); wr32(r + R_OH, f.h); wr32(r + R_OSTRIDE, f.stride);
    return 1;
}
int vrw_game_raster_destroy(uint32_t r){
    const uint32_t a[1] = { r };
    call(0x088DE90Cu, a, 1);
    const uint32_t ext = r + rd32(0x08D8CBC0u) + EXT_PALETTE2, extra = rd32(ext);
    if (!(rd8(r + R_FLAGS) & 0x80u)) {
        rw_free(rd32(r + R_PIXELS)); rw_free(rd32(r + R_PALETTE));
        if (extra && !(extra & 0x04000000u)) rw_free(extra);
        wr32(r + R_PIXELS, 0); wr32(r + R_PALETTE, 0); wr32(ext, 0);
    }
    vrw_raster_destroy(r);
    return 1;
}
int vrw_game_raster_sub(uint32_t sub, uint32_t parent){
    wr8(sub + R_FORMAT, rd8(parent + R_FORMAT)); wr32(sub + R_STRIDE, rd32(parent + R_STRIDE));
    wr32(sub + R_DEPTH, rd32(parent + R_DEPTH)); wr8(sub + R_TYPE, rd8(parent + R_TYPE));
    wr32(sub + R_PIXELS, 0); wr32(sub + R_PALETTE, 0);
    return vrw_raster_sub(sub, root_of(parent));
}
int vrw_game_raster_lock(uint32_t out, uint32_t r, uint32_t flags){
    vrw_lock_info li;
    if (!vrw_raster_lock(r, flags, &li)) { wr32(out, 0); return 0; }
    const uint32_t held = rd32(r + R_PALETTE);   /* a palette locked on its own: reused */
    const uint32_t s = rw_malloc(li.bytes), sp = li.palette_bytes ? (held ? held : rw_malloc(li.palette_bytes)) : 0u;
    void *p = native(s, li.bytes), *pp = native(sp, li.palette_bytes);
    if (!p || (li.palette_bytes && !pp)) {
        vrw_raster_fields rf; uint32_t clear;
        vrw_raster_unlock(r, NULL, NULL, &rf, &clear);
        rw_free(s); if (sp != held) rw_free(sp);
        wr32(out, 0); return 0;
    }
    vrw_raster_lock_fill(r, p, held ? NULL : pp);
    wrote(s, li.bytes); if (!held) wrote(sp, li.palette_bytes);
    wr32(r + R_W, li.w); wr32(r + R_H, li.h); wr32(r + R_STRIDE, li.stride); wr32(r + R_PIXELS, s);
    if (sp) wr32(r + R_PALETTE, sp);
    set_priv(r, li.priv, 1);
    wr32(out, s);
    return 1;
}
int vrw_game_raster_unlock(uint32_t r){
    vrw_raster_fields rf; uint32_t clear = 0;
    const uint32_t s = rd32(r + R_PIXELS), sp = rd32(r + R_PALETTE), bytes = vrw_raster_locked_bytes(r), pal_bytes = vrw_raster_palette_bytes(r);
    vrw_raster_unlock(r, native(s, bytes), native(sp, pal_bytes), &rf, &clear);
    if (bytes) { rw_free(s); rw_free(sp); wr32(r + R_PIXELS, 0); wr32(r + R_PALETTE, 0); }
    if (rf.w) { wr32(r + R_W, rf.w); wr32(r + R_H, rf.h); wr32(r + R_STRIDE, rf.stride); }
    set_priv(r, clear, 0);
    return 1;
}
int vrw_game_raster_lock_palette(uint32_t out, uint32_t r){
    const uint32_t bytes = vrw_raster_palette_bytes(r), held = rd32(r + R_PALETTE), sp = bytes ? (held ? held : rw_malloc(bytes)) : 0u;
    void *pp = native(sp, bytes);
    if (!pp) { if (sp != held) rw_free(sp); wr32(out, 0); return 0; }
    if (!held) { vrw_raster_palette_fill(r, pp); wrote(sp, bytes); }
    wr32(r + R_PALETTE, sp); wr32(out, sp);
    return 1;
}
int vrw_game_raster_unlock_palette(uint32_t r){
    if (rd32(r + R_PIXELS)) return 1;
    const uint32_t bytes = vrw_raster_palette_bytes(r), sp = rd32(r + R_PALETTE);
    if (!sp) return 1;
    vrw_raster_palette_store(r, native(sp, bytes));
    rw_free(sp); wr32(r + R_PALETTE, 0);
    return 1;
}
int vrw_game_raster_levels(uint32_t out, uint32_t r){ wr32(out, vrw_raster_levels(r)); return 1; }
int vrw_game_texture_set_raster(uint32_t tex, uint32_t r){ wr32(tex + TEX_RASTER, r); return 1; }

/* ---- images and pixels ---- */
int vrw_game_image_find_raster_format(uint32_t r, uint32_t img, uint32_t flags){
    vrw_image i; vrw_raster_fields f; memset(&f, 0, sizeof f);
    image_of(img, &i);
    if (!vrw_image_find_raster_format(&f, &i, flags)) return 0;
    write_fields(r, &f);
    return 1;
}
int vrw_game_raster_set_image(uint32_t r, uint32_t img){ vrw_image i; return image_of(img, &i) && vrw_raster_set_image(r, &i); }
int vrw_game_image_get_raster(uint32_t img, uint32_t r){
    vrw_image i;
    if (!image_of(img, &i) || !vrw_image_get_raster(&i, r)) return 0;
    wrote(rd32(img + IMG_PIXELS), i.stride * i.h); if (i.palette) wrote(rd32(img + IMG_PALETTE), 4u << i.depth);
    return 1;
}
int vrw_game_rgb_to_pixel(uint32_t out, uint32_t rgba, uint32_t format){
    uint32_t v = 0; const uint8_t *c = native(rgba, 4);
    if (!c || !vrw_rgb_to_pixel(&v, c, format)) return 0;
    wr32(out, v); return 1;
}
int vrw_game_pixel_to_rgb(uint32_t out, uint32_t pixel, uint32_t format){
    uint8_t *c = native(out, 4); const uint8_t *p = native(pixel, 4);
    if (!c || !p || !vrw_pixel_to_rgb(c, p, format)) return 0;
    wrote(out, 4); return 1;
}

/* ---- texture files: RwTextureStreamReadNative(stream, RwTexture **out) ---- */
int vrw_game_texture_read(uint32_t stream, uint32_t out){
    const uint32_t meta = VRW_TEXFILE_HEADER + VRW_TEXFILE_EXTRA;
    const uint32_t buf = rw_malloc(8u + meta);   /* chunk size, version, header, extra */
    uint8_t *b = native(buf, 8u + meta);
    if (!b) { rw_free(buf); return 0; }
    int ok = 0; uint32_t raster = 0, data = 0, tex = 0;
    vrw_texfile tf;
    { const uint32_t a[4] = { stream, 1u, buf, buf + 4u }; if (!call(0x08990CD8u, a, 4)) goto done; }   /* the struct chunk */
    { const uint32_t a[3] = { stream, buf + 8u, meta }; if (call(0x08994A18u, a, 3) != meta) goto done; }
    if (!vrw_texfile_header(b + 8, rd32(buf), rd32(buf + 4u), &tf)) goto done;
    { const uint32_t a[4] = { tf.w, tf.h, tf.depth, tf.create_flags }; raster = call(0x08978EC0u, a, 4); }
    if (!raster) goto done;
    data = rw_malloc(tf.palette_bytes + tf.data_bytes);
    const uint8_t *d = native(data, tf.palette_bytes + tf.data_bytes);
    if (!d) goto done;
    { const uint32_t a[3] = { stream, data, tf.palette_bytes + tf.data_bytes }; if (call(0x08994A18u, a, 3) != tf.palette_bytes + tf.data_bytes) goto done; }
    if (!vrw_texfile_load(raster, b + 8, tf.palette_bytes ? d : NULL, d + tf.palette_bytes, tf.data_bytes)) goto done;
    { const uint32_t a[1] = { raster }; tex = call(0x0897AC4Cu, a, 1); }
    if (!tex) goto done;
    wr32(tex + TEX_FILTER, (rd32(tex + TEX_FILTER) & 0xFFFF0000u) | tf.filter_addressing);
    { const uint32_t a[2] = { tex, buf + 8u + VRW_TEXFILE_HEADER + 8u }; call(0x0897AD2Cu, a, 2); }
    { const uint32_t a[2] = { tex, buf + 8u + VRW_TEXFILE_HEADER + 40u }; call(0x0897ADE8u, a, 2); }
    wr32(out, tex);
    ok = 1;
done:
    if (!ok && raster && !tex) { const uint32_t a[1] = { raster }; call(0x08978CF8u, a, 1); }
    rw_free(data); rw_free(buf);
    return ok;
}

/* ---- screen pictures (JPEG files) ---- */
static uint32_t picture_raster(const uint8_t *file, uint32_t bytes){
    uint32_t w = 0, h = 0;
    if (!vrw_jpeg_size(file, bytes, &w, &h)) return 0;
    const uint32_t a[4] = { w, h, 32u, 0x504u };   /* a texture, 8888 */
    const uint32_t r = call(0x08978EC0u, a, 4);
    if (!r) return 0;
    if (!vrw_raster_from_jpeg(r, file, bytes)) { const uint32_t d[1] = { r }; call(0x08978CF8u, d, 1); return 0; }
    return r;
}
/* 088B7BB4(package, name): the picture of a resource the game holds (the inventory background).
 * The package name goes to 08913584 as the game's code passes it (a0 unchanged: checked in the
 * disassembly; the decompiler's listing drops it). */
int vrw_game_picture_resource(uint32_t package, uint32_t name){
    const uint32_t p[1] = { package };
    const uint32_t list = call(0x08913584u, p, 1);
    if (!list) return 0;
    const uint32_t a[2] = { list, name };
    const uint32_t res = call(0x08912BE0u, a, 2);
    if (!res) return 0;
    const uint32_t bytes = rd32(res + 0x1Cu);
    if (bytes > (8u << 20)) return 0;
    return (int)picture_raster(native(rd32(res + 0x18u), bytes), bytes);
}
/* 088B7C8C(path): the picture of a file of the game's archive (the tips) */
int vrw_game_picture_file(uint32_t path){
    const uint32_t o[3] = { path, 0u, 1u };
    const uint32_t st = call(0x089141BCu, o, 3);
    if (!st) return 0;
    const uint32_t piece = 0x1000u, buf = rw_malloc(piece);
    uint8_t *file = NULL; uint32_t n = 0, cap = 0; int ok = buf != 0;
    while (ok) {
        const uint32_t a[3] = { st, buf, piece };
        const uint32_t got = call(0x08994A18u, a, 3);
        const uint8_t *p = native(buf, got);
        if (!got) break;
        if (!p || got > piece || n + got > (8u << 20)) { ok = 0; break; }
        if (n + got > cap) { cap = cap ? cap * 2u : 0x10000u; uint8_t *g = realloc(file, cap); if (!g) { ok = 0; break; } file = g; }
        memcpy(file + n, p, got); n += got;
        if (got < piece) break;
    }
    rw_free(buf);
    { const uint32_t c[2] = { st, 0u }; call(0x08994D2Cu, c, 2); }
    const uint32_t r = ok && n ? picture_raster(file, n) : 0u;
    free(file);
    return (int)r;
}

/* ---- models and world sectors (N2 step 4): 0896B728(resource, object, type, flags), type 1 = an atomic ---- */
static const vrw_skin_source *skv_find(uint32_t res);   /* vrw32, vrw_game_skin.inc */
static uint32_t skv_plain(uint32_t res);
/* vrw51: which MatFX effects the game's materials ask for. RpMatFX: the
 * material's data at material + *08CF7FF8, its effect at +0x60 (0 none, 1 bump, 2 environment map,
 * 3 bump + environment, 4 dual pass, 5 UV transform, 6 dual UV transform: 0894DF94's dispatch).
 * Counted per mesh, printed every 300 shown frames. Read only. vrw52: returns the data (0 = none)
 * for the effects' draws (vrw_game_matfx.inc). */
static uint64_t matfx_kind[8], matfx_no_data;
static uint32_t matfx_count(uint32_t mat){
    const uint32_t d = mat ? rd32(mat + rd32(0x08CF7FF8u)) : 0u;
    if (!d) { matfx_no_data++; return 0u; }
    matfx_kind[rd32(d + 0x60u) & 7u]++;
    return d;
}
/* vrw52: a mesh of a MatFX model drawn with its effect; the object's environment-map passes after
 * its meshes (vrw_game_matfx.inc) */
static void matfx_mesh(const vrw_mesh *me, const float *w, uint32_t fx, uint32_t flags, int skinned);
static void matfx_env_flush(void);
/* prints the counts since the last flush and clears them (a tour point: tour_diag.c; `tag` why) */
void vrw_game_matfx_flush(const char *tag){
    fprintf(stderr, "VRW MATFX %s none=%llu bump=%llu env=%llu bump_env=%llu dual=%llu uv=%llu dual_uv=%llu other=%llu no_data=%llu\n", tag ? tag : "-",
            (unsigned long long)matfx_kind[0], (unsigned long long)matfx_kind[1], (unsigned long long)matfx_kind[2], (unsigned long long)matfx_kind[3],
            (unsigned long long)matfx_kind[4], (unsigned long long)matfx_kind[5], (unsigned long long)matfx_kind[6], (unsigned long long)matfx_kind[7],
            (unsigned long long)matfx_no_data);
    memset(matfx_kind, 0, sizeof matfx_kind); matfx_no_data = 0;
}
static void matfx_report(void){
    static uint64_t at;
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f == at) return;
    at = f;
    fprintf(stderr, "VRW MATFX frames300 none=%llu bump=%llu env=%llu bump_env=%llu dual=%llu uv=%llu dual_uv=%llu other=%llu no_data=%llu\n",
            (unsigned long long)matfx_kind[0], (unsigned long long)matfx_kind[1], (unsigned long long)matfx_kind[2], (unsigned long long)matfx_kind[3],
            (unsigned long long)matfx_kind[4], (unsigned long long)matfx_kind[5], (unsigned long long)matfx_kind[6], (unsigned long long)matfx_kind[7],
            (unsigned long long)matfx_no_data);
}
/* spot step: the render mode's "no dynamic lights" bit, except in the room's picture
 * (0x69), which the driver now lights itself (vrw_game_spot.inc) */
static int vrw_mode_unlit(uint32_t mode);
/* vrw159 (diagnostic): profiler marks inside meshes() (fnprof pseudo functions EF0000xx through the
 * driver's vrw_section_hook): 0x10 + k plain / sector, 0x20 + k skinned; k 1 the setup before the meshes, 2 a mesh's setup,
 * 3 its draw (with the MatFX effect), 4 the environment passes after the meshes. NULL hook: nothing. */
extern void (*vrw_section_hook)(unsigned id, int on);
#define VG_SEC(id, on) do { if (vrw_section_hook) vrw_section_hook((id), (on)); } while (0)
/* vrw167: A: the driver's target asked before a mesh is prepared. The same test the driver
 * makes first for every mesh (vrw_mesh.c mesh_draw: vrw_draw_target, C.off_target); a draw into a buffer the driver
 * does not draw (the street's fog mask, 08880008 0898B390(0x15), while FOG_DEPTH_PASS is 0) was prepared in full and
 * then refused: 181 of 376 meshes a frame at the theatre street (vrw166d). The bench's "meshcut off" restores the old way. */
int vrw_draw_target(uint32_t *w, uint32_t *h);   /* vrw/vrw_internal.h */
extern volatile int sho_bench_meshcut_off __attribute__((weak));
uint64_t vrw_game_early_off;
static int meshes(uint32_t res, uint32_t object, uint32_t type, uint32_t flags, int skinned, int matfx){
    const unsigned S = skinned ? 0x20u : 0x10u;
    if (!(&sho_bench_meshcut_off && sho_bench_meshcut_off)) { uint32_t tw = 0, th = 0; if (!vrw_draw_target(&tw, &th)) { vrw_game_early_off++; return 0; } }
    float world[16]; const float *w = NULL;
    if (type == 1u) { const uint32_t frame = rd32(object + 4u); if (!frame) return 0; ltm_of(frame, world); w = world; }
    uint32_t skin = 0, palette = 0, runs = 0, pairs = 0;
    /* vrw32: a skin the game's CPU branch noted this frame (08952FFC): its vertices without the
     * skin's part for every mesh, the skin by vertex; no bone runs */
    const vrw_skin_source *ix = type == 1u ? skv_find(res) : NULL;   /* drawn by 0896B728 (08952790 picks it for this branch) */
    const uint32_t ix_plain = ix ? skv_plain(res) : 0u;
    if (ix && !ix_plain) ix = NULL;
    if (skinned && !ix) {
        const uint32_t geometry = rd32(object + 0x18u);
        skin = geometry ? rd32(geometry + rd32(0x08CF8088u)) : 0u; palette = rd32(0x08CF808Cu);
        if (!skin || !palette) return 0;
        pairs = rd32(skin + 0x40u); runs = rd32(skin + 0x44u);
        if (!pairs || !runs) return 0;
    }
    /* vrw106: the animation the atomic's skeleton plays, for our own models' fingers
     * (vrw_own.c): the hierarchy (the skin's atomic plugin, offset 08CF8084), its interpolator +0x20: +0 the
     * animation (+4 frame count, +0C duration), +4 the time. Read only. */
    /* vrw108: when the skeleton is the player's (the player 08D8BF54, its skeleton
     * +0xE0): its second, upper body layer (on: +0x255; its skeleton +0xE4) and the cross-fades 08804700
     * blends: the whole body's +0x184 / +0x180 (the second one's weight) while +0x174 != -1, between the
     * interpolators at (+0x150)+0x28 and (+0x154)+0x28; the upper body's +0x18C / +0x188 while +0x17C != -1,
     * between the interpolators +0x160 and +0x164. Read only. */
    VG_SEC(S + 1u, 1);
    vrw_anim_at anim[2][3]; float anim_blend[2] = { 0.0f, 0.0f }; uint8_t anim_upper = 0;
    memset(anim, 0, sizeof anim);
    if (skinned && !ix) {
        const uint32_t h = rd32(object + rd32(0x08CF8084u));
        anim_of(&anim[0][0], h ? rd32(h + 0x20u) : 0u);
        const uint32_t pl = h ? rd32(0x08D8BF54u) : 0u;
        if (pl && rd32(pl + 0xE0u) == h) {
            const float r0 = rdf(pl + 0x184u), n0 = rdf(pl + 0x180u);
            if (r0 > 0.0f && n0 > 0.0f && rd32(pl + 0x174u) != 0xFFFFFFFFu) {
                const uint32_t a = rd32(pl + 0x150u), b = rd32(pl + 0x154u);
                anim_of(&anim[0][1], a ? rd32(a + 0x28u) : 0u); anim_of(&anim[0][2], b ? rd32(b + 0x28u) : 0u);
                anim_blend[0] = r0 / n0;
            }
            const uint32_t h2 = rd32(pl + 0xE4u);
            if (h2 && rd8(pl + 0x255u)) {
                anim_upper = 1;
                anim_of(&anim[1][0], rd32(h2 + 0x20u));
                const float r1 = rdf(pl + 0x18Cu), n1 = rdf(pl + 0x188u);
                if (r1 > 0.0f && n1 > 0.0f && rd32(pl + 0x17Cu) != 0xFFFFFFFFu) {
                    anim_of(&anim[1][1], rd32(pl + 0x160u)); anim_of(&anim[1][2], rd32(pl + 0x164u));
                    anim_blend[1] = r1 / n1;
                }
            }
        }
    }
    /* the geometry's flags: textured (0x04, or 0x80 a second set of coordinates), the material's
     * colour modulates the vertices (0x40) */
    /* vrw57: the game's render mode 08CF8298, set by 089655D0 for its world
     * draw and cleared after it: 0x2 no texture (0894D6C0) and no MatFX effects (0894DF94), 0x1 no
     * dynamic lights (0896F254). The room function draws the picture with 0x69 (textured, unlit)
     * and its light map with 0x82 (untextured): both were drawn textured and lit, the picture came
     * out as paint x light x paint x light (the dark rooms of the alternate world) */
    const uint32_t mode = rd32(0x08CF8298u);
    const int unlit = vrw_mode_unlit(mode);   /* spot step: the room's picture lit (vrw_game_spot.inc) */
    if (mode & 2u) matfx = 0;
    const int textured = (flags & 0x84u) != 0 && !(mode & 2u), modulate = (flags & 0x40u) != 0;
    const uint8_t *cnt = native(res + 0x1Eu, 2u);
    const uint32_t n = cnt ? (uint32_t)cnt[0] | (uint32_t)cnt[1] << 8 : 0u;
    /* vrw61: 1024 meshes, not 256 (the motel's street sectors have ~340-380:
     * their rest was skipped); the first few larger counts logged */
    if (n > 256u) { static unsigned big; if (big < 16u) { big++; fprintf(stderr, "VRW BIGMESH res=%08X type=%u n=%u mode=%08X\n", (unsigned)res, type, n, mode); } }
    if (n > 1024u) vrw_mesh_skipped(n - 1024u);
    /* vrw257 (B37): the player's own atomics (his skeleton: the player 08D8BF54 +0xE0, as vrw108)
     * and his weapon cast no flashlight shadow, as our own model of him (vrw128). The weapon's clump is the player's
     * +0x1608 (vrw256 log: every rigid model drawn ~1 m from him was held there, changing with the weapon; his own clump
     * is +0xBC / +0x1394); an atomic's clump at +0x3C (RpClumpAddAtomic 0895B7AC). Read only. */
    int player_part = 0;
    if (type == 1u) {
        const uint32_t pl_ = rd32(0x08D8BF54u);
        if (pl_) {
            const uint32_t h_ = rd32(object + rd32(0x08CF8084u)), weapon_ = rd32(pl_ + 0x1608u);
            player_part = (h_ && h_ == rd32(pl_ + 0xE0u)) || (weapon_ && rd32(object + 0x3Cu) == weapon_);
        }
    }
    const float *mesh_matrix = NULL;
    if (!skinned) {   /* the skin palette already holds it */
        const uint32_t mm = rd32(res + 0x20u + 32u * n + 0x48u);
        if (mm && !(rd32(mm + 0x0Cu) & 0x20000u)) mesh_matrix = native(mm, 64u);
    }
    VG_SEC(S + 1u, 0);
    for (uint32_t i = 0; i < n && i < 1024u; i++) {
        const uint32_t m = res + 0x20u + 32u * i;
        vrw_mesh me; memset(&me, 0, sizeof me);
        const uint32_t mat = rd32(m + 4u), idx = rd32(m + 0x18u), vtx = ix ? ix_plain : rd32(m + 0x1Cu);
        me.prim = rd32(m + 0x0Cu); me.vtype = rd32(m + 0x10u); me.count = rd32(m + 0x14u);
        if (!vtx || !me.count || me.count > 0x40000u) { vrw_mesh_skipped(1u); continue; }
        const uint32_t ib = vrw_mesh_index_bytes(me.vtype);
        me.indices = ib && idx ? native(idx, me.count * ib) : NULL;
        me.nverts = vrw_mesh_vertex_count(me.vtype, me.indices, me.count);
        const uint32_t stride = vrw_mesh_vertex_stride(me.vtype);
        if (!stride || !me.nverts || me.nverts > 65536u) { vrw_mesh_skipped(1u); continue; }
        VG_SEC(S + 2u, 1);
        me.vertices = native(vtx, me.nverts * stride);
        me.key = vtx; me.index_key = idx; me.entry = res;
        memset(me.colour, 255, 4);
        me.lit = unlit ? 0u : type == 1u ? (flags & 0x20u) != 0 : 1u; me.prelit = (flags & 0x08u) != 0; me.modulate = (uint8_t)modulate; me.light_owner = object; me.ka = me.kd = 1.0f;
        if (mat) {
            me.ka = rdf(mat + 0x0Cu); me.kd = rdf(mat + 0x14u);   /* the material's surface factors: ambient, (specular), diffuse */
            const uint32_t tex = textured ? rd32(mat) : 0u;
            me.raster = tex ? rd32(tex) : 0u; me.filter_addressing = tex ? rd32(tex + 0x50u) & 0xFFFFu : 0u;
            const uint8_t *c = native(mat + 4u, 4u);   /* the driver applies it as the game does (vrw_driver.h) */
            if (c) memcpy(me.colour, c, 4);
        }
        if (skinned && !ix) {   /* this mesh's bones: its runs (first bone, count) in order; the whole list is counted */
            const uint8_t *pr = native(pairs + 2u * i, 2u);
            if (!pr) me.bad_bones = 1;
            for (uint32_t r = 0; pr && r < pr[1]; r++) {
                const uint8_t *run = native(runs + 2u * ((pr[0] & 0x7Fu) + r), 2u);
                if (!run) { me.bad_bones = 1; break; }
                for (uint32_t k = 0; k < run[1]; k++, me.nbones++) {
                    if (me.nbones >= 8u) continue;
                    if (!(me.bones[me.nbones] = native(palette + 64u * (run[0] + k), 64u))) me.bad_bones = 1;
                }
            }
            if (!me.nbones) me.bad_bones = 1;
        }
        const uint32_t fx = matfx ? matfx_count(mat) : 0u;   /* vrw51 */
        if (matfx) matfx_report();
        me.mesh_matrix = mesh_matrix; me.matfx = (uint8_t)matfx;
        me.skin = ix;
        if (skinned && !ix) {   /* vrw105: the whole palette the bones above are in, for our own models (vrw_own.c) */
            const uint32_t nb = rd32(skin);
            if (nb && nb <= 64u && (me.palette = (const float *)(const void *)native(palette, 64u * nb)) != NULL) me.palette_n = nb;
            memcpy(me.anim, anim, sizeof anim); memcpy(me.anim_blend, anim_blend, sizeof anim_blend); me.anim_upper = anim_upper;   /* vrw106/108 */
            /* vrw109: the face's morph weights (RW DMorph): the plugin's atomic offset
             * 08CF7FE0 -> the weights (float array, what 089487AC blends by), the geometry's (+0x18) offset
             * 08CF7FD8 -> its data, +0 the target count. Read only. */
            const uint32_t dm_a = rd32(0x08CF7FE0u), dm_g = rd32(0x08CF7FD8u), dm_geo = rd32(object + 0x18u);
            const uint32_t dm_w = dm_a ? rd32(object + dm_a) : 0u, dm_d = dm_geo && dm_g ? rd32(dm_geo + dm_g) : 0u, dm_n = dm_d ? rd32(dm_d) : 0u;
            if (dm_w && dm_n && dm_n <= 8u && (me.morph = (const float *)(const void *)native(dm_w, 4u * dm_n)) != NULL) me.morph_n = dm_n;
        }
        /* vrw36: receives the flashlight's cookie as the game decides (08846B74 draws again the lamp's
         * world geometry, 08965D24, and the atomics of render list 3, 08965B9C(8, ..): an atomic's list
         * mask is the high byte of its u16 +0x62, 08965438): world sectors always, an atomic with bit 3 */
        { const uint8_t *lm = type == 1u ? native(object + 0x63u, 1u) : NULL; me.receiver = type != 1u || (lm && (lm[0] & 0x08u));
          me.nocaster = (uint8_t)player_part; }   /* vrw257 */
        VG_SEC(S + 2u, 0); VG_SEC(S + 3u, 1);
        if (matfx) matfx_mesh(&me, w, fx, flags, skinned); else vrw_mesh_draw(&me, w);   /* vrw52 */
        VG_SEC(S + 3u, 0);
    }
    if (matfx) { VG_SEC(S + 4u, 1); matfx_env_flush(); VG_SEC(S + 4u, 0); }   /* vrw52: after all the meshes, as 0894DF94 / 08952074 */
    return 0;
}
/* vrw24: the instancing 089681D4 / 089554F8 (prepare_vrw.py AFTER) reports the
 * entry it wrote, also when it reused the old entry of the same size (no 08994400 then: vrw20-23
 * drew such models from stale copies, boss animations).
 * vrw20: a resource entry's data rewritten by RenderWare. 08994400 (the
 * entry allocator, prepare_vrw.py AFTER) gives a new entry, its data written by the instancing
 * right after; 0896C14C (the atomic pipeline's refresh, prepare_atomic_refresh.py) reports the
 * entry right after each call that wrote it (the reinstance callback, the morph interpolation;
 * vrw27: the boundary no longer predicts which of them will run). Read only; the driver
 * rebuilds its copies of that entry's meshes when they are next drawn. */
int vrw_game_res_new(uint32_t entry){ if (entry) vrw_mesh_entry_changed(entry); return 0; }
int vrw_game_res_changed(uint32_t entry){ if (entry) vrw_mesh_entry_changed(entry); return 0; }
/* vrw23: 089837A8 sceGuDrawBufferList(psm, fbp, width), after the game's own
 * code: whether the game now draws into the screen. The screen is the buffer 0898B390(0) selects,
 * [08D8BA44] + [08D8BA60] (or [08D8BA60] alone, what sceGuStart 089831CC sets); the fog mask
 * (0x170000, 0898B390(0x15)) and the other effect buffers are not. Read only. */
static void room_buffer(uint32_t fbp, int on_screen);   /* F2: vrw_game_room.inc */
static void preview_buffer(int on_screen);   /* vrw48: vrw_game_preview.inc */
int vrw_game_draw_buffer(uint32_t fbp){
    const uint32_t base = rd32(0x08D8BA60u), screen = rd32(0x08D8BA44u) + base;
    const int on_screen = ((fbp ^ screen) & 0x00FFFFFFu) == 0u || ((fbp ^ base) & 0x00FFFFFFu) == 0u;
    vrw_draw_buffer(on_screen);
    room_buffer(fbp, on_screen);   /* F2: the room's light map takes the draws into 0x170000 */
    preview_buffer(on_screen);     /* vrw48: an item picture takes the draws into its rectangle */
    return 0;
}
/* the type is a byte (1 = an atomic, else a world sector); flags are the geometry's flags */
int vrw_game_mesh_render(uint32_t res, uint32_t object, uint32_t type, uint32_t flags){ return meshes(res, object, type & 0xFFu, flags, 0, 0); }
/* 0894DF94 / 08952074 (resource, object, type, flags): MatFX static / skinned */
int vrw_game_matfx_render(uint32_t res, uint32_t object, uint32_t type, uint32_t flags){ return meshes(res, object, type & 0xFFu, flags, 0, 1); }
/* vrw162 (diagnostic): the effects bench's "hide on" (sho_bench.c): the monsters not drawn */
extern volatile int sho_bench_hide __attribute__((weak));
int vrw_game_matfx_skin_render(uint32_t res, uint32_t object, uint32_t type, uint32_t flags){ (void)type; if (&sho_bench_hide && sho_bench_hide) return 1; return meshes(res, object, 1u, flags, 1, 1); }
/* 089534A8(resource, atomic, type, flags): a skinned model */
int vrw_game_skin_render(uint32_t res, uint32_t object, uint32_t type, uint32_t flags){ (void)type; return meshes(res, object, 1u, flags, 1, 0); }

/* ---- lights (vrw17): 0896E3E0(atomic) gathers the lights of a model before its meshes are
 * drawn (the atomic pipeline's lighting callback; the native atomic walk hot_a_native.c calls
 * it). Read only: the game's code marks each light it took (light +0x3C) with a counter (engine
 * +10) so that a light tied to two sectors counts once; here a local list does that, nothing is
 * written. Lights (RpLight): +1 type (1 directional, 2 ambient, 0x80 point, 0x81 spot, 0x82
 * soft spot), +2 flags, +4 frame, +0x14 radius, +0x18 colour (4 floats), +0x28 minus cosine of
 * the cone, +0x34 the world's list link; the light plugin at light + *08D856B0: exponent, k0,
 * k1, k2 (k1, k2 per radius, per radius squared). ---- */
#define VRW_ENGINE 0x08CF8634u                 /* +4 the current world */
#define VRW_NO_LIGHTING 0x08CF8298u            /* bit 0: no lighting */
static void light_of(uint32_t l, uint8_t type, vrw_lights *out){
    if (out->count >= VRW_LIGHTS) return;
    vrw_light *o = &out->light[out->count];
    memset(o, 0, sizeof *o);
    const uint32_t frame = rd32(l + 4u);
    if (frame) { for (unsigned i = 0; i < 3u; i++) { o->pos[i] = rdf(frame + 0x80u + 4u * i); o->at[i] = rdf(frame + 0x70u + 4u * i); } }
    for (unsigned i = 0; i < 3u; i++) o->colour[i] = rdf(l + 0x18u + 4u * i);
    if (type == 1u) o->kind = VRW_LIGHT_DIRECTIONAL;
    else {
        const float radius = rdf(l + 0x14u), k = radius != 0.0f ? 1.0f / radius : 0.0f;
        const uint32_t plugin = l + rd32(0x08D856B0u);
        o->att[0] = rdf(plugin + 4u); o->att[1] = rdf(plugin + 8u) * k; o->att[2] = rdf(plugin + 12u) * k * k;
        o->kind = type == 0x80u ? VRW_LIGHT_POINT : VRW_LIGHT_SPOT;
        if (o->kind == VRW_LIGHT_SPOT) { o->cos_cut = -rdf(l + 0x28u); o->exponent = type == 0x82u ? rdf(plugin) : 0.0f; }
    }
    out->count++;
}
/* the world's lights whose flags meet the mask: directional ones take a slot, ambient ones sum */
static void world_lights(uint32_t world, uint32_t mask, vrw_lights *out){
    const uint32_t head = world + 0x3Cu;
    uint32_t n = rd32(head);
    for (unsigned guard = 0; n && n != head && guard < 256u; guard++, n = rd32(n)) {
        const uint32_t l = n - 0x34u;
        const uint8_t *tf = native(l + 1u, 2u);
        if (!tf || !(tf[1] & mask)) continue;
        if (tf[0] == 1u) { out->any = 1; light_of(l, 1u, out); }
        else if (tf[0] == 2u) { out->any = 1; for (unsigned i = 0; i < 3u; i++) out->ambient[i] += rdf(l + 0x18u + 4u * i); }
    }
    for (unsigned i = 0; i < 3u; i++) if (!(out->ambient[i] < 1.0f)) out->ambient[i] = 1.0f;
}
/* the atomic's world sphere: its model sphere (+0x1C centre, +0x28 radius) through its frame
 * (the radius times the longest axis) */
static void world_sphere(uint32_t atomic, float s[4]){
    float m[16]; const uint32_t frame = rd32(atomic + 4u);
    const float c[3] = { rdf(atomic + 0x1Cu), rdf(atomic + 0x20u), rdf(atomic + 0x24u) }, r = rdf(atomic + 0x28u);
    if (!frame) { s[0] = c[0]; s[1] = c[1]; s[2] = c[2]; s[3] = r; return; }
    ltm_of(frame, m);
    for (unsigned j = 0; j < 3u; j++) s[j] = c[0] * m[j] + c[1] * m[4u + j] + c[2] * m[8u + j] + m[12u + j];
    float big = 0.0f;
    for (unsigned a = 0; a < 3u; a++) { const float l2 = m[4u * a] * m[4u * a] + m[4u * a + 1u] * m[4u * a + 1u] + m[4u * a + 2u] * m[4u * a + 2u]; if (l2 > big) big = l2; }
    s[3] = r * sqrtf(big);
}
int vrw_game_atomic_lights(uint32_t atomic){
    vrw_lights L; memset(&L, 0, sizeof L);
    const uint32_t engine = rd32(VRW_ENGINE), world = engine ? rd32(engine + 4u) : 0u, geometry = rd32(atomic + 0x18u);
    if (vrw_mode_unlit(rd32(VRW_NO_LIGHTING)) || !world || !geometry || !(rd32(geometry + 8u) & 0x20u)) { vrw_lights_set(atomic, NULL); return 0; }
    const uint8_t *mk = native(atomic + 0x62u, 1u);
    const uint32_t mask = mk ? mk[0] : 0u;
    world_lights(world, mask, &L);
    /* the lights of the sectors the atomic is tied to (atomic +100 ties: +8 the sector; sector
     * +0x40 its lights: +8 the light), each once, when their sphere reaches the atomic's */
    float sp[4]; world_sphere(atomic, sp);
    uint32_t seen[64]; unsigned nseen = 0;
    const uint32_t ties = atomic + 100u;
    uint32_t t = rd32(ties);
    for (unsigned g1 = 0; t && t != ties && g1 < 64u; g1++, t = rd32(t)) {
        const uint32_t sector = rd32(t + 8u), sl = sector + 0x40u;
        if (!sector) continue;
        uint32_t n = rd32(sl);
        for (unsigned g2 = 0; n && n != sl && g2 < 256u; g2++, n = rd32(n)) {
            const uint32_t l = rd32(n + 8u);
            const uint8_t *tf = native(l + 1u, 2u);
            if (!l || !tf || !(tf[1] & mask)) continue;
            int dup = 0;
            for (unsigned q = 0; q < nseen && !dup; q++) dup = seen[q] == l;
            if (dup) continue;
            if (nseen < 64u) seen[nseen++] = l;
            const uint32_t frame = rd32(l + 4u);
            const float lx = frame ? rdf(frame + 0x80u) : 0.0f, ly = frame ? rdf(frame + 0x84u) : 0.0f, lz = frame ? rdf(frame + 0x88u) : 0.0f;
            const float dx = sp[0] - lx, dy = sp[1] - ly, dz = sp[2] - lz, reach = sp[3] + rdf(l + 0x14u);
            if (!(dx * dx + dy * dy + dz * dz < reach * reach)) continue;
            L.any = 1;
            if (tf[0] == 2u) { for (unsigned i = 0; i < 3u; i++) { L.ambient[i] += rdf(l + 0x18u + 4u * i); if (!(L.ambient[i] < 1.0f)) L.ambient[i] = 1.0f; } }
            else if (rdf(l + 0x14u) != 0.0f || tf[0] == 1u) light_of(l, tf[0], &L);
        }
    }
    vrw_lights_set(atomic, &L);
    return 0;
}
/* 0896F254(sector): the lights of a world sector before its meshes are drawn: the world's lights
 * of the world flag (2), the sector's own lights (+0x40, +8 the light) with that flag, no range
 * test; lit when the world's flags have 0x20. Read only, as above. */
int vrw_game_sector_lights(uint32_t sector){
    vrw_lights L; memset(&L, 0, sizeof L);
    const uint32_t engine = rd32(VRW_ENGINE), world = engine ? rd32(engine + 4u) : 0u;
    if (vrw_mode_unlit(rd32(VRW_NO_LIGHTING)) || !world || !sector || !(rd32(world + 8u) & 0x20u)) { vrw_lights_set(sector, NULL); return 0; }
    world_lights(world, 2u, &L);
    const uint32_t sl = sector + 0x40u;
    uint32_t n = rd32(sl);
    for (unsigned g = 0; n && n != sl && g < 256u; g++, n = rd32(n)) {
        const uint32_t l = rd32(n + 8u);
        const uint8_t *tf = l ? native(l + 1u, 2u) : NULL;
        if (!tf || !(tf[1] & 2u)) continue;
        L.any = 1;
        if (tf[0] == 2u) { for (unsigned i = 0; i < 3u; i++) { L.ambient[i] += rdf(l + 0x18u + 4u * i); if (!(L.ambient[i] < 1.0f)) L.ambient[i] = 1.0f; } }
        else if (rdf(l + 0x14u) != 0.0f || tf[0] == 1u) light_of(l, tf[0], &L);
    }
    vrw_lights_set(sector, &L);
    return 0;
}

/* ---- render states and Im2D (N2 step 3) ---- */
int vrw_game_state_set(uint32_t state, uint32_t value){ return vrw_state_set(state, value); }
/* RenderStateGet writes its answer into the game's out word: the one write of the state calls
 * (VRW_RULES_RU.md), only into a word that is in memory */
int vrw_game_state_get(uint32_t state, uint32_t out){
    uint32_t v = 0;
    if (!native(out, 4u) || !vrw_state_get(state, &v)) return 0;
    wr32(out, v); return 1;
}
/* 0897F17C, the PSP RenderWare driver's own settings (mode, value): 1-3 mip settings (the
 * driver's textures have one level: nothing to do), 4 the blend equation in the PSP driver's
 * numbering (0 add, 1 subtract, 2 reverse subtract, 3 min, 4 max, 5 abs). Translated here into
 * the driver's equations; abs has none: refused (vrw_blend_equation counts it). */
int vrw_game_blend_mode(uint32_t mode, uint32_t value){
    static const unsigned eq[5] = { VRW_BLEND_EQ_ADD, VRW_BLEND_EQ_SUBTRACT, VRW_BLEND_EQ_REVERSE_SUBTRACT, VRW_BLEND_EQ_MIN, VRW_BLEND_EQ_MAX };
    if (mode >= 1u && mode <= 3u) return 1;
    if (mode != 4u) return 0;
    return vrw_blend_equation(value < 5u ? eq[value] : VRW_BLEND_EQS);
}
static int im2d(uint32_t prim, uint32_t verts, uint32_t n, const uint16_t *index, uint32_t ni){
    static float zn, zf; static int z_read;
    if (!z_read) { const uint32_t a = rd32(0x08CF89C8u), b = rd32(0x08CF89C8u + 4u); memcpy(&zn, &a, 4); memcpy(&zf, &b, 4); z_read = 1; }
    if (n > 65536u || ni > 196608u) return 1;
    return vrw_im2d(prim, native(verts, n * (uint32_t)sizeof(vrw_im2d_vertex)), n, index, ni, zn, zf);
}
/* Im2DRenderLine(verts, n, i1, i2), Im2DRenderTriangle(verts, n, i1, i2, i3) */
int vrw_game_im2d_line(uint32_t verts, uint32_t n, uint32_t i1, uint32_t i2){ if ((i1 | i2) > 0xFFFFu) return 1; const uint16_t ix[2] = { (uint16_t)i1, (uint16_t)i2 }; return im2d(1u, verts, n, ix, 2u); }
int vrw_game_im2d_triangle(uint32_t verts, uint32_t n, uint32_t i1, uint32_t i2, uint32_t i3){ if ((i1 | i2 | i3) > 0xFFFFu) return 1; const uint16_t ix[3] = { (uint16_t)i1, (uint16_t)i2, (uint16_t)i3 }; return im2d(3u, verts, n, ix, 3u); }
/* Im2DRenderPrimitive(prim, verts, n), Im2DRenderIndexedPrimitive(prim, verts, n, indices, ni) */
int vrw_game_im2d_primitive(uint32_t prim, uint32_t verts, uint32_t n){ return im2d(prim, verts, n, NULL, 0u); }
int vrw_game_im2d_indexed(uint32_t prim, uint32_t verts, uint32_t n, uint32_t indices, uint32_t ni){
    const uint16_t *ix = native(indices, ni * 2u);
    return ix ? im2d(prim, verts, n, ix, ni) : 1;
}

/* ---- the movie frame: 08887F40(request) puts request+20 on the screen, 480 x 272 of 512 a row ---- */
int vrw_game_movie_frame(uint32_t request){
    if (!native(request, 0x24u)) return 0;
    const uint32_t frame = rd32(request + 0x20u);
    return vrw_screen_picture(native(frame, 512u * 272u * 4u), 480u, 272u, 512u * 4u);
}

/* ---- driver functions with nothing to do on the Vita, or not provided ---- */
int vrw_game_raster_clear(void){ return vrw_no_op(0, 1); }
int vrw_game_raster_clear_rect(void){ return vrw_no_op(1, 1); }
int vrw_game_raster_render(void){ return vrw_no_op(2, 1); }
int vrw_game_raster_render_scaled(void){ return vrw_no_op(3, 1); }
int vrw_game_raster_render_fast(void){ return vrw_no_op(4, 1); }
int vrw_game_set_raster_context(void){ return vrw_no_op(5, 1); }
int vrw_game_hint(void){ return vrw_no_op(6, 1); }
int vrw_game_texture_size(void){ return vrw_no_op(7, 0); }
int vrw_game_texture_write(void){ return vrw_no_op(8, 0); }
/* step 1 D1: RenderWare Im3D (RwIm3DTransform / RenderIndexedPrimitive / RenderPrimitive / End) */
#include "vrw_game_im3d.inc"
/* step 1 blend: the transparent list's renderers 5 (additive) and 6 (fade) */
#include "vrw_game_blend.inc"
/* step 1 fog: the street's cloud fields, fog mask and composite */
#include "vrw_game_fog.inc"
/* step 1 postfx: the frame's screen effects (the module 088E7740..088EA824) */
#include "vrw_game_postfx.inc"
/* vrw31: the room-load fade (the loading-screen thread's 088F469C / 088F4460) */
#include "vrw_game_load.inc"
/* vrw32: the indexed skin (the game's CPU skin branch 08952FFC: the bosses) */
#include "vrw_game_skin.inc"
/* the room function (0887FC84): when it runs (vrw_game_spot.inc lights its picture) */
#include "vrw_game_room.inc"
#include "vrw_game_spot.inc"   /* spot step: the game's lamps through the driver's spot light */
/* the map screen's picture (0889B0D8) */
#include "vrw_game_map.inc"
/* vrw48: the inventory's item pictures (088F50E0) */
#include "vrw_game_preview.inc"
/* the characters' foot shadows (0886C814 / 088EB674 through shadow_native.c, the quad 0886CB40) */
#include "vrw_game_shadow.inc"
/* vrw52: the MatFX effects (0894DF94 / 08952074: environment map, dual pass, UV transforms) */
#include "vrw_game_matfx.inc"
/* the room mirror (08849058 its stencil mask, 088460B8 its lamp glint) */
#include "vrw_game_mirror.inc"
/* glare: the lamps' glare visibility (088EBF08 / 088EC0E0) */
#include "vrw_game_glare.inc"
#endif
