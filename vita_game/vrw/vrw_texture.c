/* The Vita RenderWare driver: rasters, textures, images, texture files. Rules: VRW_RULES_RU.md.
 *
 * A texture's texels live once, in the backend's fast memory (CDRAM), as a linear texture in its
 * RenderWare pixel format (P4/P8 with an RGBA8888 palette, 8888, 888, 565, 4444, 1555; red in
 * the low bits), described for the backend by vrwb_texture_init. Sizes are the raster's own (no
 * rounding). The row stride is the Vita's rule: a multiple of 4 bytes (linear strided textures:
 * stride & 3 == 0, 4..131072, sides up to 4096). The game sees texels only while it holds a
 * lock, in a buffer of its own memory that the boundary allocates, in this same layout.
 *
 * Texture files are read here (vrw_texfile_*): the file's header gives, per level, the
 * level's width and height, the row width its texels were stored with and their offset,
 * and whether they are stored in 16-byte x 8-row blocks. The texels are decoded by that
 * header, once, into the linear Vita layout. Nothing is guessed.
 *
 * A texture's storage is released 3 shown frames after its destroy. Draws (vrw_draw.c) keep
 * the GPU at most 2 frames behind the game (a fence per frame buffer), so no frame that can
 * still read the storage is in flight then. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_driver.h"
#include "vrw_internal.h"
#include "vrw_cpu.h"

enum { LOCK_WRITE = 1, LOCK_READ = 2, LOCK_NOFETCH = 4, LOCK_RAW = 8 };                 /* RwRasterLockMode */
enum { PRIV_READ = 2, PRIV_WRITE = 4, PRIV_RAW = 0x20 };                                 /* RwRaster privateFlags */
enum { F_AUTOMIP = 0x10, F_PAL8 = 0x20, F_PAL4 = 0x40, F_MIPMAP = 0x80 };               /* RwRaster cFormat bits */
enum { T_NORMAL = 0, T_ZBUFFER = 1, T_CAMERA = 2, T_TEXTURE = 4, T_CAMERATEXTURE = 5 };  /* RwRasterType */
enum { DONTALLOCATE = 0x80 };                                                            /* RwRaster cFlags */

/* ---- CDRAM: one pool, first fit, 256-byte units; frees wait 3 shown frames ---- */
#define POOL_BYTES (38u << 20)   /* vrw195: 48 -> 32 MB (peak use over 62 logs 22 MB) so the mesh pool fits in CDRAM too; vrw231: 25 MB crashed Town (B40); vrw232: 32 again;
                                  * 0.2.x: 38 MB, the PS2 pack's textures share it (auto-run tour: Town Central 23 MB + the next zone refused at 32, the game's texdict loader crashed) */
/* the spill pool: main memory the GPU reads, made at the first CDRAM refusal; a texture that does not fit
 * in CDRAM goes there instead of failing (a failed texture crashes the game's texture dictionary loader).
 * One offset space: CDRAM [0, POOL_BYTES), then a 256-byte gap that is never free (so no span joins the
 * two), then the spill pool. PP(off) is the byte at an offset; a texture never crosses the gap. */
#define SPILL_BYTES (16u << 20)
#define SPILL_AT (POOL_BYTES + 256u)
#define SPANS 8192u
static uint8_t *pool, *spill; static int pool_failed, spill_failed;
static uint64_t spill_textures;
static uint64_t pt_peak, tr_peak, created_bytes;   /* 0.2.1 (tour points): the pool's peak since the point began; since the last point was written (the change of location and its load in it); the bytes of textures made */
static inline uint8_t *PP(uint32_t off){ return off < POOL_BYTES ? pool + off : spill + (off - SPILL_AT); }
typedef struct { uint32_t off, size; } span;
static span free_spans[SPANS]; static unsigned nfree;
static struct { uint32_t off, size; uint64_t frame; } later[SPANS]; static unsigned nlater;
static uint64_t pool_used, pool_peak, pool_fail, pool_lost, later_overflow;

static int pool_init(void){
    if (pool || pool_failed) return pool != NULL;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_textures", POOL_BYTES, VRWB_MEM_FAST | VRWB_MEM_GPU_RW) || !m.base) {   /* the backend logs why */
        fprintf(stderr, "VRW TEXTURE pool failed\n");
        pool_failed = 1; return 0;
    }
    pool = m.base; free_spans[0] = (span){ 0, POOL_BYTES }; nfree = 1;
    fprintf(stderr, "VRW TEXTURE pool CDRAM %u MB\n", POOL_BYTES >> 20);
    return 1;
}
static void pool_put(uint32_t off, uint32_t size){
    unsigned i = 0; while (i < nfree && free_spans[i].off < off) i++;
    if (i > 0 && free_spans[i - 1].off + free_spans[i - 1].size == off) {
        free_spans[i - 1].size += size;
        if (i < nfree && free_spans[i - 1].off + free_spans[i - 1].size == free_spans[i].off) {
            free_spans[i - 1].size += free_spans[i].size; memmove(free_spans + i, free_spans + i + 1, (nfree - i - 1) * sizeof *free_spans); nfree--;
        }
    } else if (i < nfree && off + size == free_spans[i].off) { free_spans[i].off = off; free_spans[i].size += size; }
    else if (nfree < SPANS) { memmove(free_spans + i + 1, free_spans + i, (nfree - i) * sizeof *free_spans); free_spans[i] = (span){ off, size }; nfree++; }
    else { pool_lost += size; return; }   /* no room to record the span: counted as lost, still "used" */
    pool_used -= size;
}
static void pool_reclaim(void){
    const uint64_t now = vrw_frames_shown(); unsigned j = 0;
    for (unsigned i = 0; i < nlater; i++) { if (later[i].frame + 3u <= now) pool_put(later[i].off, later[i].size); else later[j++] = later[i]; }
    nlater = j;
}
static int64_t pool_get(uint32_t bytes){
    if (!pool_init()) return -1;
    pool_reclaim();
    bytes = (bytes + 255u) & ~255u;
    for (unsigned i = 0; i < nfree; i++) if (free_spans[i].size >= bytes) {
        const uint32_t off = free_spans[i].off;
        free_spans[i].off += bytes; free_spans[i].size -= bytes;
        if (!free_spans[i].size) { memmove(free_spans + i, free_spans + i + 1, (nfree - i - 1) * sizeof *free_spans); nfree--; }
        pool_used += bytes; if (pool_used > pool_peak) pool_peak = pool_used; if (pool_used > pt_peak) pt_peak = pool_used; if (pool_used > tr_peak) tr_peak = pool_used;
        if (off >= SPILL_AT) spill_textures++;
        return off;
    }
    /* CDRAM is full: the spill pool, made now, once */
    if (!spill && !spill_failed) {
        vrwb_mem m;
        if (vrwb_mem_alloc(&m, "vrw_textures_ram", SPILL_BYTES, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED) && m.base) {
            spill = m.base; pool_used += SPILL_BYTES; pool_put(SPILL_AT, SPILL_BYTES);   /* pool_put counts it as freed: net 0 */
            fprintf(stderr, "VRW TEXPOOL spill RAM %u MB made: CDRAM full at used_mb=%.2f asked=%u frame=%llu\n",
                    SPILL_BYTES >> 20, pool_used / 1048576.0, (unsigned)bytes, (unsigned long long)vrw_frames_shown());
            return pool_get(bytes);
        }
        spill_failed = 1;
        fprintf(stderr, "VRW TEXPOOL spill RAM failed\n");
    }
    pool_fail++;
    if (pool_fail <= 20u || pool_fail % 100u == 0u) {   /* vrw232 (diagnostic, B40): each refusal at once (the 300-frame report misses a load) */
        uint64_t later_b = 0; for (unsigned i = 0; i < nlater; i++) later_b += later[i].size;
        uint32_t big = 0; for (unsigned i = 0; i < nfree; i++) if (free_spans[i].size > big) big = free_spans[i].size;
        fprintf(stderr, "VRW TEXPOOL refused n=%llu bytes=%u used_mb=%.2f waiting_release_mb=%.2f (%u spans) largest_free_kb=%u free_spans=%u frame=%llu\n",
                (unsigned long long)pool_fail, (unsigned)bytes, pool_used / 1048576.0, later_b / 1048576.0, nlater, (unsigned)(big >> 10), nfree, (unsigned long long)vrw_frames_shown());
    }
    return -1;
}
static void pool_release(uint32_t off, uint32_t bytes){
    bytes = (bytes + 255u) & ~255u;
    if (nlater < SPANS) later[nlater++] = (typeof(later[0])){ off, bytes, vrw_frames_shown() };
    else { later_overflow++; pool_put(off, bytes); }   /* counted: released without the frame wait */
}

/* ---- textures, filed under the raster's id ---- */
typedef struct {
    vrw_id id, parent;                 /* parent != 0: a subraster */
    int32_t tex_off, pal_off;          /* pool offsets, -1 none */
    uint32_t tex_bytes, pal_bytes, w, h, stride, levels;
    uint8_t format, type, gxm_ok;
    uint8_t locked, lock_level, lock_write, lock_nofetch, image_newer, transparent;
    uint8_t veg;                       /* vrw95: our own vegetation replaces this texture's draws (vrw_veg.c), 0 = none */
    uint16_t own;                      /* vrw105, PS2 pack: 1 + the texture name's number in the pack's index (vrw_own.c), 0 = none */
    uint32_t lock_bytes;
    uint64_t drawn;                    /* 1 + the shown-frame count when a draw last used it, 0 = never */
    uint32_t sw_off, sw_bytes;         /* vrw22: the draw copy (32-bit, swizzled) in the pool; sw_bytes 0 = none */
    vrwb_texdesc tex;
} texture;
#define NT 16384u
static texture T[NT];
/* split (vrw_internal.h): the table, the pool and the shown targets are read by both producers (the builder draws) and
 * written by the game thread (and by the builder making vrw_veg.c's / vrw_own.c's textures once): one lock */
static int tex_lock;
static void td_cancel(vrw_id r);   /* split: a deferred destroy of this id dropped (vrw_raster_destroy) */
static struct { uint64_t created, recreated, textures, camtex, nostore, subs, sub_locks, destroyed, refused, fails, locks, unlocks, lock_nostore, pal_locks,
                gxm_fail, multi_level, automip_skipped, pal4, pal8, by_fmt[8], images_set, images_got, image_fail, rgb, pix, lum8,
                files, file_fail, file_level_mismatch, file_out_of_range, file_swizzled, file_linear, file_tail, no_op[16],
                image_into_lock, lock_held_bytes, lock_held_peak, file_bytes_peak, events, jpegs, jpeg_fail, jpeg_why[5], write_in_use, linear_pot, linear_strided,
                swizzled, swizzle_fail; } C;
/* diagnostic (vrw16): texels or a palette rewritten while draws of the last frames may still
 * read them (the draws keep the texture's memory, not a copy) */
static void written(const texture *e){ if (e && e->drawn && e->drawn + 3u > vrw_frames_shown()) C.write_in_use++; }
/* diagnostic (vrw6b): one line per image operation, large lock and large texture file, the first EVENTS of them */
#define EVENTS 400u
static void event(const char *what, vrw_id r, const vrw_image *img, uint32_t a, uint32_t b, int result){
    if (C.events >= EVENTS) return;
    C.events++;
    fprintf(stderr, "VRW EVENT %s raster=%08X img=%ux%u/%u stride=%u a=%u b=%u result=%d held=%llu\n", what, (unsigned)r,
            img ? img->w : 0u, img ? img->h : 0u, img ? img->depth : 0u, img ? img->stride : 0u, a, b, result, (unsigned long long)C.lock_held_bytes);
}

static unsigned slot_of(vrw_id id){ return (id >> 4) * 2654435761u >> 18 & (NT - 1u); }
static texture *find(vrw_id id){
    if (id < 2u) return NULL;   /* 0 = empty slot, 1 = removed slot */
    for (unsigned i = slot_of(id), n = 0; n < NT; i = (i + 1u) & (NT - 1u), n++) {
        if (T[i].id == id) return &T[i];
        if (!T[i].id) return NULL;
    }
    return NULL;
}
static void release_storage(texture *e){
    if (!e->parent) {
        if (e->tex_off >= 0) pool_release((uint32_t)e->tex_off, e->tex_bytes);
        if (e->pal_off >= 0) pool_release((uint32_t)e->pal_off, e->pal_bytes);
        if (e->sw_bytes) pool_release(e->sw_off, e->sw_bytes);
    }
    e->tex_off = e->pal_off = -1; e->tex_bytes = e->pal_bytes = 0; e->gxm_ok = 0; e->sw_bytes = 0;
}
static texture *add(vrw_id id){
    texture *e = find(id);
    if (e) { C.recreated++; release_storage(e); const vrw_id keep = e->id; memset(e, 0, sizeof *e); e->id = keep; e->tex_off = e->pal_off = -1; return e; }
    for (unsigned i = slot_of(id), n = 0; n < NT; i = (i + 1u) & (NT - 1u), n++)
        if (T[i].id < 2u) { memset(&T[i], 0, sizeof T[i]); T[i].id = id; T[i].tex_off = T[i].pal_off = -1; return &T[i]; }
    return NULL;
}
static void drop(texture *e){ release_storage(e); memset(e, 0, sizeof *e); e->id = 1u; }
static texture *storage_of(texture *e){ return e && e->parent ? find(e->parent) : e; }

static uint32_t log2u(uint32_t v){ uint32_t n = 0; while (v > 1u) { v >>= 1; n++; } return n; }
static uint32_t rd_le32(const uint8_t *p){ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* bytes of the texels of one row, by the RenderWare pixel format */
static uint32_t texel_row(uint8_t fmt, uint32_t w){
    if (fmt & F_PAL4) return (w + 1u) / 2u;
    if (fmt & F_PAL8) return w;
    switch (fmt & 0xFu) { case 5: return w * 4u; case 6: return w * 3u; case 1: case 2: case 3: return w * 2u; default: return 0u; }
}
/* the Vita's row stride (GXM linear strided: a multiple of 4 bytes, at least 4) */
static uint32_t vita_row(uint8_t fmt, uint32_t w){ const uint32_t b = texel_row(fmt, w); return b ? (b + 3u) & ~3u : 0u; }
static uint32_t lw(const texture *e, uint32_t l){ const uint32_t v = e->w >> l; return v ? v : 1u; }
static uint32_t lh(const texture *e, uint32_t l){ const uint32_t v = e->h >> l; return v ? v : 1u; }
static uint32_t vita_level_bytes(const texture *e, uint32_t l){ return vita_row(e->format, lw(e, l)) * lh(e, l); }
static uint32_t vita_level_off(const texture *e, uint32_t l){ uint32_t o = 0; for (uint32_t k = 0; k < l; k++) o += vita_level_bytes(e, k); return o; }

static uint8_t tex_format(uint8_t fmt){
    if (fmt & F_PAL4) return VRW_TEX_P4;
    if (fmt & F_PAL8) return VRW_TEX_P8;
    switch (fmt & 0xFu) {
    case 1: return VRW_TEX_RGBA5551;
    case 2: return VRW_TEX_RGB565;
    case 3: return VRW_TEX_RGBA4444;
    case 6: return VRW_TEX_RGB888;
    default: return VRW_TEX_RGBA8888;
    }
}
/* whether a texture has transparent texels (RenderWare: a raster with alpha makes its meshes
 * blend): a palette with an entry below 255 alpha, or a texel below full alpha in 8888 / 4444 /
 * 1555. Worked out again after every change of the texels or the palette. */
static int transparent_of(const texture *e){
    if (e->tex_off < 0) return 0;
    if (e->pal_off >= 0) { const uint8_t *p = PP(e->pal_off); for (uint32_t i = 3; i < e->pal_bytes; i += 4u) if (p[i] < 255u) return 1; return 0; }
    const uint8_t f = e->format & 0xFu;
    if (f != 5u && f != 3u && f != 1u) return 0;
    for (uint32_t y = 0; y < e->h; y++) {
        const uint8_t *row = PP(e->tex_off + y * e->stride);
        for (uint32_t x = 0; x < e->w; x++) {
            if (f == 5u) { if (row[4u * x + 3u] < 255u) return 1; }
            else { uint16_t v; memcpy(&v, row + 2u * x, 2); if (f == 3u ? (v >> 12) < 15u : !(v >> 15)) return 1; }
        }
    }
    return 0;
}
/* vrw22: the draw copy. A texture of 2^n sides the backend samples faster from its own layout
 * (the Vita: 32-bit RGBA, the palette's colours, swizzled; vrwb_texture_copy_bytes says which and
 * how big) is drawn from a copy of its level 0 in this pool. The raster's own texels stay as they
 * were, in the game's layout, for its locks; the copy is made again from them after every change
 * of the texels or the palette. A copy that cannot be made leaves the plain description. */
static int draw_copy(texture *e, const vrwb_image *img){
    const int p4 = (e->format & F_PAL4) != 0, p8 = (e->format & F_PAL8) != 0;
    if ((p4 || p8) && (e->pal_off < 0 || e->pal_bytes < (p8 ? 1024u : 64u))) return 0;   /* the backend reads 16 / 256 entries */
    const uint32_t bytes = vrwb_texture_copy_bytes(img);
    if (!bytes) return 0;
    if (e->sw_bytes != bytes) {
        if (e->sw_bytes) { pool_release(e->sw_off, e->sw_bytes); e->sw_bytes = 0; }
        const int64_t off = pool_get(bytes);
        if (off < 0) { C.swizzle_fail++; return 0; }
        e->sw_off = (uint32_t)off; e->sw_bytes = bytes;
    }
    if (!vrwb_texture_copy(PP(e->sw_off), img, &e->tex)) { C.gxm_fail++; pool_release(e->sw_off, e->sw_bytes); e->sw_bytes = 0; return 0; }
    C.swizzled++;
    return 1;
}
/* level 0 only: the textures have no mip chain (no mipmapped texture seen yet: multi_level) */
static int gxm_texture(texture *e){
    e->gxm_ok = 0;
    e->transparent = (uint8_t)transparent_of(e);
    if (e->tex_off < 0) return 0;
    /* sizes 2^n (width at least 8) with rows exactly ours: the draw copy, else the texels as they
     * are (counted apart from other sizes) */
    const int pot = e->w >= 8u && !(e->w & (e->w - 1u)) && e->h && !(e->h & (e->h - 1u)) && e->stride == vita_row(e->format, e->w);
    const vrwb_image img = { .texels = PP(e->tex_off), .palette = e->pal_off >= 0 ? PP(e->pal_off) : NULL,
                             .w = e->w, .h = e->h, .stride = e->stride, .format = tex_format(e->format) };
    if (pot && draw_copy(e, &img)) { e->gxm_ok = 1; return 1; }   /* vrw22: the draw copy (no palette: its colours are in it) */
    if (!vrwb_texture_init(&e->tex, &img)) { C.gxm_fail++; return 0; }
    if (pot) C.linear_pot++; else C.linear_strided++;
    e->gxm_ok = 1;
    return 1;
}

/* RwRasterCreate: type, flags, format and depth from the create flags (RenderWare: type =
 * flags & 7, cFlags = flags & 0xF8, cFormat = flags >> 8; the depth follows the format) */
static int set_format(vrw_raster_fields *f, uint32_t flags){
    const uint8_t hi = (uint8_t)(flags >> 8);
    const uint32_t pix = flags & 0xF00u;
    f->type = flags & 7u; f->flags = (uint8_t)(flags & 0xF8u);
    switch (f->type) {
    case T_ZBUFFER: f->depth = 32u; f->format = (flags & 0xFF00u) ? hi : 9u; return 1;   /* our depth buffer: 32-bit (rwRASTERFORMAT32); its storage is the render target's */
    case T_NORMAL: case T_CAMERA: if (f->depth && f->depth != 32u) return 0; f->depth = 32u; f->format = (flags & 0xFF00u) ? hi : 5u; return 1;   /* our display: 8888 */
    case T_CAMERATEXTURE: f->depth = 32u; f->format = 5u; return 1;   /* our camera textures: 8888 */
    case T_TEXTURE:
        f->format = pix ? hi : (uint8_t)(hi | 5u);   /* the default pixel format (also a palette's): 8888 */
        if (flags & 0x4000u) f->depth = 4u;
        else if (flags & 0x2000u) f->depth = 8u;
        else if (!pix || pix == 0x500u) f->depth = 32u;
        else if (pix == 0x600u) f->depth = 24u;
        else if (pix == 0x100u || pix == 0x200u || pix == 0x300u) f->depth = 16u;
        else return 0;
        return 1;
    default: return 0;
    }
}

static int vrw_raster_create_cpu_(vrw_id r, vrw_raster_fields *f, uint32_t create_flags);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_raster_create(vrw_id r, vrw_raster_fields *f, uint32_t create_flags){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); td_cancel(r); const int r_ = vrw_raster_create_cpu_(r, f, create_flags); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); return r_; }
static int vrw_raster_create_cpu_(vrw_id r, vrw_raster_fields *f, uint32_t create_flags){ vrw_tick(0);
    C.created++;
    if (!set_format(f, create_flags)) { C.refused++; return 0; }
    texture *e = add(r);
    if (!e) { C.fails++; return 0; }
    e->format = f->format; e->type = f->type; e->w = f->w; e->h = f->h;
    if (!f->w || !f->h || f->type <= T_CAMERA) {   /* nothing to store: camera, Z, normal and empty rasters */
        if (!f->w || !f->h) { f->flags = DONTALLOCATE; f->stride = 0; } else f->flags |= DONTALLOCATE;
        e->stride = f->stride; C.nostore++;
        return 1;
    }
    if (f->w > 4096u || f->h > 4096u) { C.refused++; drop(e); return 0; }   /* the Vita's texture limit */
    if (f->type == T_CAMERATEXTURE) e->format = (uint8_t)((f->format & 0xF0u) | 5u);
    e->levels = (e->format & F_MIPMAP) && f->type == T_TEXTURE ? log2u(f->w > f->h ? f->w : f->h) + 1u : 1u;
    if (e->levels > 1u) C.multi_level++;
    e->stride = vita_row(e->format, f->w);
    if (!e->stride) { C.refused++; drop(e); return 0; }
    f->stride = e->stride;
    if (f->flags & DONTALLOCATE) return 1;
    uint32_t total = 0; for (uint32_t l = 0; l < e->levels; l++) total += vita_level_bytes(e, l);
    const int64_t o = pool_get(total);
    if (o < 0) { C.fails++; drop(e); return 0; }
    e->tex_off = (int32_t)o; e->tex_bytes = total; memset(PP(o), 0, total);
    if (e->format & (F_PAL4 | F_PAL8)) {
        e->pal_bytes = e->format & F_PAL4 ? 16u * 4u : 256u * 4u;   /* RwRGBA entries */
        const int64_t p = pool_get(e->pal_bytes);
        if (p < 0) { C.fails++; drop(e); return 0; }
        e->pal_off = (int32_t)p; memset(PP(p), 0, e->pal_bytes);
    }
    if (!gxm_texture(e)) { drop(e); return 0; }   /* a raster GXM cannot sample is not created */
    created_bytes += total + e->pal_bytes;
    if (e->format & F_PAL4) C.pal4++; else if (e->format & F_PAL8) C.pal8++;
    if (f->type == T_CAMERATEXTURE) C.camtex++; else { C.textures++; C.by_fmt[e->format & 7u]++; }
    return 1;
}

/* rasters that show a rectangle of an effect target (vrw_texture_show_target) */
enum { SHOWN_MAX = 16 };   /* vrw52: 8 item pictures, the foot shadows, room to spare */
static struct { vrw_id r; uint8_t k; uint16_t x, y, w, h; } SHOWN[SHOWN_MAX];
static struct { uint64_t bound, refused, not_made, drawn; } SH;
static int shown_find(vrw_id r){ for (int i = 0; i < SHOWN_MAX; i++) if (r && SHOWN[i].r == r) return i; return -1; }
static void vrw_raster_destroy_cpu_(vrw_id r);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
/* split: a raster destroyed while a frame the builder has not finished may still name it (the game thread's current frame
 * has marks, or an earlier frame is not handed over yet): destroyed once every frame up to the current one is handed
 * over (vrw_texture_split_tick, the game thread's next frames); created again meanwhile under the same id: the game's
 * again, the destroy dropped (the new raster replaces the old as any re-create does, vrw_raster_create's add) */
#define TD_MAX 256u
static struct { vrw_id r; uint32_t seq; } TD[TD_MAX]; static unsigned ntd;
static uint64_t td_deferred, td_full, td_done, td_cancelled;
static void td_cancel(vrw_id r){ for (unsigned i = 0; i < ntd; i++) if (TD[i].r == r) { TD[i] = TD[--ntd]; td_cancelled++; return; } }
void vrw_texture_split_tick(void){
    if (!ntd) return;
    const uint32_t hs = vrw_draw_split_hand_seq();
    for (unsigned i = 0; i < ntd;) {
        if ((int32_t)(hs - TD[i].seq) > 0) {
            const vrw_id r = TD[i].r; TD[i] = TD[--ntd];
            const int tl_ = vrw_lock_take(&tex_lock); vrw_raster_destroy_cpu_(r); vrw_lock_give(&tex_lock, tl_);
            td_done++;
        } else i++;
    }
}
void vrw_raster_destroy(vrw_id r){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE);
    if (__atomic_load_n(&vrw_sp_used, __ATOMIC_RELAXED) && !vrw_sp_here() && vrw_draw_split_need()) {
        td_cancel(r);
        if (ntd < TD_MAX) { TD[ntd].r = r; TD[ntd].seq = vrw_draw_split_rec_seq(); ntd++; td_deferred++; VRW_CPU_T1(VRW_CPU_TEXTURE); return; }
        td_full++;   /* no room: destroyed now (counted) */
    }
    const int tl_ = vrw_lock_take(&tex_lock); vrw_raster_destroy_cpu_(r); vrw_lock_give(&tex_lock, tl_);
    VRW_CPU_T1(VRW_CPU_TEXTURE);
}
static void vrw_raster_destroy_cpu_(vrw_id r){ vrw_tick(1);
    { const int si = shown_find(r); if (si >= 0) SHOWN[si].r = 0; }   /* no longer shows an effect target */
    texture *e = find(r);
    if (!e) return;
    C.destroyed++; drop(e);
}

static int vrw_raster_sub_cpu_(vrw_id sub, vrw_id parent);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_raster_sub(vrw_id sub, vrw_id parent){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = vrw_raster_sub_cpu_(sub, parent); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); return r_; }
static int vrw_raster_sub_cpu_(vrw_id sub, vrw_id parent){ vrw_tick(2);
    texture *e = add(sub);
    if (!e) { C.fails++; return 0; }
    e->parent = parent; C.subs++;
    return 1;
}

uint32_t vrw_raster_levels(vrw_id r){ VQ_SYNC(); vrw_tick(3); const texture *e = storage_of(find(r)); return e && e->levels ? e->levels : 1u; }

/* RwRasterLock. The buffer holds the levels from the locked one to the last, in the Vita
 * layout (a RAW lock is the same: the raw layout of these textures is this one). A lock of a
 * subraster (a rectangle of its parent) is not provided and counted. */
static int vrw_raster_lock_cpu_(vrw_id r, uint32_t flags, vrw_lock_info *out);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_raster_lock(vrw_id r, uint32_t flags, vrw_lock_info *out){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = vrw_raster_lock_cpu_(r, flags, out); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); return r_; }
static int vrw_raster_lock_cpu_(vrw_id r, uint32_t flags, vrw_lock_info *out){ vrw_tick(4);
    C.locks++;
    memset(out, 0, sizeof *out);
    texture *own = find(r);
    if (own && own->parent) { C.sub_locks++; return 0; }
    texture *e = own;
    if (!e || e->tex_off < 0 || e->locked) { C.lock_nostore++; return 0; }
    const uint32_t want = (flags >> 8) & 0xFFu, level = want < e->levels ? want : 0u;
    uint32_t bytes = 0;
    for (uint32_t k = level; k < e->levels; k++) bytes += vita_level_bytes(e, k);
    e->locked = 1; e->lock_level = (uint8_t)level; e->lock_write = (flags & LOCK_WRITE) != 0; e->lock_nofetch = (flags & LOCK_NOFETCH) != 0;
    e->lock_bytes = bytes; e->image_newer = 0;
    C.lock_held_bytes += bytes + (e->pal_off >= 0 ? e->pal_bytes : 0u);
    if (C.lock_held_bytes > C.lock_held_peak) C.lock_held_peak = C.lock_held_bytes;
    if (bytes >= 65536u) event("lock", r, NULL, bytes, flags, 1);
    out->bytes = bytes; out->w = lw(e, level); out->h = lh(e, level); out->stride = vita_row(e->format, out->w);
    out->priv = (flags & LOCK_READ ? PRIV_READ : 0u) | (flags & LOCK_WRITE ? PRIV_WRITE : 0u) | (flags & LOCK_RAW ? PRIV_RAW : 0u);
    out->palette_bytes = e->pal_off >= 0 ? e->pal_bytes : 0u;
    return 1;
}
uint32_t vrw_raster_locked_bytes(vrw_id r){ VQ_SYNC(); const texture *e = find(r); return e && e->locked ? e->lock_bytes : 0u; }

void vrw_raster_lock_fill(vrw_id r, void *texels, void *palette){ VQ_SYNC();
    texture *e = find(r);
    if (!e || !e->locked) return;
    if (texels && !e->lock_nofetch) memcpy(texels, PP(e->tex_off + vita_level_off(e, e->lock_level)), e->lock_bytes);
    if (palette && e->pal_off >= 0) memcpy(palette, PP(e->pal_off), e->pal_bytes);
}

static int vrw_raster_unlock_cpu_(vrw_id r, const void *texels, const void *palette, vrw_raster_fields *restore, uint32_t *priv_clear);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_raster_unlock(vrw_id r, const void *texels, const void *palette, vrw_raster_fields *restore, uint32_t *priv_clear){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = vrw_raster_unlock_cpu_(r, texels, palette, restore, priv_clear); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); return r_; }
static int vrw_raster_unlock_cpu_(vrw_id r, const void *texels, const void *palette, vrw_raster_fields *restore, uint32_t *priv_clear){ vrw_tick(5);
    C.unlocks++;
    *priv_clear = PRIV_READ | PRIV_WRITE | PRIV_RAW;
    memset(restore, 0, sizeof *restore);
    texture *e = find(r);
    if (!e || e->parent) return 0;
    restore->w = e->w; restore->h = e->h; restore->stride = e->stride;
    if (!e->locked) return 1;
    C.lock_held_bytes -= e->lock_bytes + (e->pal_off >= 0 ? e->pal_bytes : 0u);
    if (e->lock_bytes >= 65536u) event("unlock", r, NULL, e->lock_bytes, e->lock_write, e->image_newer);
    if (e->image_newer) { texels = NULL; palette = NULL; }   /* RasterSetImage while locked: the image is newer than the lock buffer */
    if (e->lock_write && texels) {
        written(e);
        memcpy(PP(e->tex_off + vita_level_off(e, e->lock_level)), texels, e->lock_bytes);
        if (palette && e->pal_off >= 0) memcpy(PP(e->pal_off), palette, e->pal_bytes);
        if ((e->format & F_AUTOMIP) && e->levels > 1u) C.automip_skipped++;   /* counted: no mipmapped texture seen so far */
        gxm_texture(e);
    }
    e->locked = 0; e->lock_write = 0; e->lock_bytes = 0; e->image_newer = 0;
    return 1;
}

uint32_t vrw_raster_palette_bytes(vrw_id r){ VQ_SYNC(); texture *e = storage_of(find(r)); return e && e->pal_off >= 0 ? e->pal_bytes : 0u; }
static void vrw_raster_palette_fill_cpu_(vrw_id r, void *palette);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
void vrw_raster_palette_fill(vrw_id r, void *palette){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); vrw_raster_palette_fill_cpu_(r, palette); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); }
static void vrw_raster_palette_fill_cpu_(vrw_id r, void *palette){ vrw_tick(6); texture *e = storage_of(find(r)); C.pal_locks++; if (e && e->pal_off >= 0 && palette) memcpy(palette, PP(e->pal_off), e->pal_bytes); }
static void vrw_raster_palette_store_cpu_(vrw_id r, const void *palette);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
void vrw_raster_palette_store(vrw_id r, const void *palette){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); vrw_raster_palette_store_cpu_(r, palette); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); }
static void vrw_raster_palette_store_cpu_(vrw_id r, const void *palette){ vrw_tick(7);
    texture *e = storage_of(find(r));
    if (e && e->pal_off >= 0 && palette) { written(e); memcpy(PP(e->pal_off), palette, e->pal_bytes); gxm_texture(e); }
}

/* ---- pixels: RenderWare formats, red in the low bits (the layout of these textures) ---- */
static uint8_t x5(uint32_t v){ return (uint8_t)(v << 3 | v >> 2); }
static uint8_t x6(uint32_t v){ return (uint8_t)(v << 2 | v >> 4); }
static uint8_t x4(uint32_t v){ return (uint8_t)(v << 4 | v); }
int vrw_rgb_to_pixel(uint32_t *pixel, const uint8_t c[4], uint32_t format){ VQ_SYNC(); vrw_tick(8);
    C.rgb++;
    const uint32_t r = c[0], g = c[1], b = c[2], a = c[3];
    switch (format & 0xF00u) {
    case 0x000: case 0x500: *pixel = r | g << 8 | b << 16 | a << 24; return 1;              /* 8888 (also the default) */
    case 0x100: *pixel = (a >= 0x80u ? 0x8000u : 0u) | (b >> 3) << 10 | (g >> 3) << 5 | r >> 3; return 1;   /* 1555 */
    case 0x200: *pixel = (b >> 3) << 11 | (g >> 2) << 5 | r >> 3; return 1;                /* 565 */
    case 0x300: *pixel = (a >> 4) << 12 | (b >> 4) << 8 | (g >> 4) << 4 | r >> 4; return 1;   /* 4444 */
    case 0x400: C.lum8++; *pixel = (r * 77u + g * 150u + b * 29u) >> 8; return 1;         /* LUM8 */
    case 0x600: *pixel = r | g << 8 | b << 16; return 1;                                    /* 888 */
    case 0xA00: *pixel = (b >> 3) << 10 | (g >> 3) << 5 | r >> 3; return 1;                /* 555 */
    default: return 0;
    }
}
static int decode_pixel(uint8_t c[4], uint32_t v, uint32_t format){
    switch (format & 0xF00u) {
    case 0x000: case 0x500: c[0] = v; c[1] = v >> 8; c[2] = v >> 16; c[3] = v >> 24; return 1;
    case 0x100: c[0] = x5(v & 31u); c[1] = x5(v >> 5 & 31u); c[2] = x5(v >> 10 & 31u); c[3] = v & 0x8000u ? 255 : 0; return 1;
    case 0x200: c[0] = x5(v & 31u); c[1] = x6(v >> 5 & 63u); c[2] = x5(v >> 11 & 31u); c[3] = 255; return 1;
    case 0x300: c[0] = x4(v & 15u); c[1] = x4(v >> 4 & 15u); c[2] = x4(v >> 8 & 15u); c[3] = x4(v >> 12 & 15u); return 1;
    case 0x400: c[0] = c[1] = c[2] = (uint8_t)v; c[3] = 255; return 1;
    case 0x600: c[0] = v; c[1] = v >> 8; c[2] = v >> 16; c[3] = 255; return 1;
    case 0xA00: c[0] = x5(v & 31u); c[1] = x5(v >> 5 & 31u); c[2] = x5(v >> 10 & 31u); c[3] = 255; return 1;
    default: return 0;
    }
}
int vrw_pixel_to_rgb(uint8_t c[4], const uint8_t p[4], uint32_t format){ VQ_SYNC(); vrw_tick(9);
    C.pix++;
    if (format & 0x6000u) { memcpy(c, p, 4); return 1; }   /* a palette's entry is an RwRGBA */
    return decode_pixel(c, rd_le32(p), format);
}
static uint32_t pixel_bytes(uint8_t fmt){ switch (fmt & 0xFu) { case 5: return 4u; case 6: return 3u; case 1: case 2: case 3: return 2u; default: return 0u; } }
static uint32_t read_pixel(const uint8_t *p, uint32_t n){ uint32_t v = 0; for (uint32_t i = 0; i < n; i++) v |= (uint32_t)p[i] << (8u * i); return v; }

/* ---- images (RwImage: 32-bit RwRGBA texels, or 8/4-bit indices with an RwRGBA palette) ---- */
int vrw_image_find_raster_format(vrw_raster_fields *f, const vrw_image *img, uint32_t flags){ VQ_SYNC(); vrw_tick(10);
    event("find", 0, img, flags, 0, 1);
    f->w = img->w; f->h = img->h; f->depth = 0;
    if ((flags & 7u) != T_TEXTURE) return set_format(f, flags);
    uint32_t pick;   /* the image's own format: nothing is lost */
    if (img->depth == 32u) pick = 0x0500u; else if (img->depth == 8u) pick = 0x2500u; else if (img->depth == 4u) pick = 0x4500u; else { C.image_fail++; return 0; }
    if (!set_format(f, T_TEXTURE | (flags & 0xF8u) | pick | (flags & 0x9000u))) return 0;
    return 1;
}
static uint8_t index_at(const vrw_image *img, uint32_t x, uint32_t y){
    const uint8_t *row = img->pixels + y * img->stride;
    return img->depth == 8u ? row[x] : (uint8_t)(x & 1u ? row[x >> 1] >> 4 : row[x >> 1] & 15u);
}
static int vrw_raster_set_image_cpu_(vrw_id r, const vrw_image *img);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_raster_set_image(vrw_id r, const vrw_image *img){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_TEXTURE); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = vrw_raster_set_image_cpu_(r, img); vrw_lock_give(&tex_lock, tl_); VRW_CPU_T1(VRW_CPU_TEXTURE); return r_; }
static int vrw_raster_set_image_cpu_(vrw_id r, const vrw_image *img){ vrw_tick(11);
    texture *e = find(r);
    if (!e || e->parent || e->tex_off < 0 || !img->pixels || img->w < e->w || img->h < e->h) { C.image_fail++; event("set_fail", r, img, e ? e->w : 0u, e ? e->h : 0u, 0); return 0; }
    event("set", r, img, e->w, e->h, e->format);
    if (e->locked) { e->image_newer = 1; C.image_into_lock++; }
    written(e);
    uint8_t *dst = PP(e->tex_off);
    const int pal_raster = (e->format & (F_PAL4 | F_PAL8)) != 0, pal_image = img->depth == 4u || img->depth == 8u;
    if (pal_raster) {
        if (!pal_image || (img->depth == 4u) != ((e->format & F_PAL4) != 0) || !img->palette) { C.image_fail++; return 0; }   /* no colour quantisation */
        for (uint32_t y = 0; y < e->h; y++) memcpy(dst + y * e->stride, img->pixels + y * img->stride, texel_row(e->format, e->w));
        memcpy(PP(e->pal_off), img->palette, e->pal_bytes);
    } else {
        const uint32_t n = pixel_bytes(e->format), fmt = (uint32_t)(e->format & 0xFu) << 8;
        if (!n || (pal_image && !img->palette) || (!pal_image && img->depth != 32u)) { C.image_fail++; return 0; }
        for (uint32_t y = 0; y < e->h; y++) for (uint32_t x = 0; x < e->w; x++) {
            const uint8_t *c = pal_image ? img->palette + 4u * index_at(img, x, y) : img->pixels + y * img->stride + 4u * x;
            uint32_t v = 0; vrw_rgb_to_pixel(&v, c, fmt);
            for (uint32_t i = 0; i < n; i++) dst[y * e->stride + x * n + i] = (uint8_t)(v >> (8u * i));
        }
    }
    C.images_set++;
    gxm_texture(e);
    return 1;
}
int vrw_image_get_raster(vrw_image *img, vrw_id r){ VQ_SYNC(); vrw_tick(12);
    texture *e = storage_of(find(r));
    if (!e || e->tex_off < 0 || !img->pixels || img->w < e->w || img->h < e->h) { C.image_fail++; event("get_fail", r, img, e ? e->w : 0u, e ? e->h : 0u, 0); return 0; }
    event("get", r, img, e->w, e->h, e->format);
    const uint8_t *src = PP(e->tex_off);
    const int pal_raster = (e->format & (F_PAL4 | F_PAL8)) != 0;
    if (pal_raster && (img->depth == 8u || img->depth == 4u) && (img->depth == 4u) == ((e->format & F_PAL4) != 0) && img->palette) {
        for (uint32_t y = 0; y < e->h; y++) memcpy(img->pixels + y * img->stride, src + y * e->stride, texel_row(e->format, e->w));
        memcpy(img->palette, PP(e->pal_off), e->pal_bytes);
    } else if (img->depth == 32u) {
        const uint32_t n = pixel_bytes(e->format), fmt = (uint32_t)(e->format & 0xFu) << 8;
        for (uint32_t y = 0; y < e->h; y++) for (uint32_t x = 0; x < e->w; x++) {
            uint8_t *c = img->pixels + y * img->stride + 4u * x;
            if (pal_raster) {
                const uint8_t *row = src + y * e->stride;
                const uint32_t i = e->format & F_PAL8 ? row[x] : (x & 1u ? row[x >> 1] >> 4 : row[x >> 1] & 15u);
                memcpy(c, PP(e->pal_off + 4u * i), 4);
            } else if (!decode_pixel(c, read_pixel(src + y * e->stride + x * n, n), fmt)) { C.image_fail++; return 0; }
        }
    } else { C.image_fail++; return 0; }
    C.images_got++;
    return 1;
}

/* ---- texture files ----
 * Struct chunk: 100 header bytes, 72 bytes (+4 the texture's filtering/addressing, +8 and
 * +40 its name and mask name), the palette (16 or 256 RwRGBA), then the texels.
 * Header: +0 create flags, +4 width (16 bits), +6 height (16 bits), +8 depth, +10 raster
 * type (added to the create flags); +12: up to 10 levels of {packed: width bits 0-9, height
 * bits 10-19, stored row width in pixels bits 20-29; byte offset of the level's texels};
 * +96 bit 0: the texels are stored in blocks of 16 bytes x 8 rows. */
int vrw_texfile_header(const uint8_t *hdr, uint32_t chunk_bytes, uint32_t version, vrw_texfile *out){ VQ_SYNC(); vrw_tick(13);
    memset(out, 0, sizeof *out);
    if (version < 0x35000u || version > 0x37002u) { C.file_fail++; return 0; }   /* the RenderWare versions these files come in */
    out->create_flags = rd_le32(hdr) | hdr[10];
    out->w = (uint32_t)hdr[4] | (uint32_t)hdr[5] << 8; out->h = (uint32_t)hdr[6] | (uint32_t)hdr[7] << 8; out->depth = hdr[8];
    out->palette_bytes = out->create_flags & 0x4000u ? 16u * 4u : out->create_flags & 0x2000u ? 256u * 4u : 0u;
    const uint32_t fixed = VRW_TEXFILE_HEADER + VRW_TEXFILE_EXTRA + out->palette_bytes;
    if (chunk_bytes < fixed) { C.file_fail++; return 0; }
    out->data_bytes = chunk_bytes - fixed;
    out->filter_addressing = rd_le32(hdr + VRW_TEXFILE_HEADER + 4) & 0xFFFFu;
    if (out->palette_bytes + out->data_bytes > C.file_bytes_peak) C.file_bytes_peak = out->palette_bytes + out->data_bytes;
    if (out->data_bytes >= 131072u) event("file", 0, NULL, out->w | out->h << 16, out->data_bytes, (int)out->depth);
    return 1;
}
static int texfile_load_(vrw_id r, const uint8_t *hdr, const uint8_t *palette, const uint8_t *texels, uint32_t texel_bytes);
int vrw_texfile_load(vrw_id r, const uint8_t *hdr, const uint8_t *palette, const uint8_t *texels, uint32_t texel_bytes){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = texfile_load_(r, hdr, palette, texels, texel_bytes); vrw_lock_give(&tex_lock, tl_); return r_; }
static int texfile_load_(vrw_id r, const uint8_t *hdr, const uint8_t *palette, const uint8_t *texels, uint32_t texel_bytes){
    texture *e = find(r);
    if (!e || e->parent || e->tex_off < 0 || e->levels > 10u) { C.file_fail++; return 0; }
    const int blocks = rd_le32(hdr + 96) & 1u;
    uint32_t end = 0;
    for (uint32_t k = 0; k < e->levels; k++) {
        const uint32_t a = rd_le32(hdr + 12 + 8 * k), off = rd_le32(hdr + 16 + 8 * k);
        const uint32_t fw = a & 0x3FFu, fh = a >> 10 & 0x3FFu, bufw = a >> 20 & 0x3FFu;
        if (fw != lw(e, k) || fh != lh(e, k) || bufw < fw) { C.file_level_mismatch++; return 0; }
        /* in a block-stored level every row takes whole 16-byte blocks, also when it is narrower
           (a 16-pixel 4-bit row is 8 bytes of texels in 16 bytes of file) */
        const uint32_t rowb = texel_row(e->format, bufw), drow = vita_row(e->format, fw), n = texel_row(e->format, fw);
        const uint32_t frow = blocks ? (rowb + 15u) & ~15u : rowb;
        const uint32_t rows = blocks ? (fh + 7u) & ~7u : fh;
        if (!frow || off > texel_bytes || frow * rows > texel_bytes - off) { C.file_out_of_range++; return 0; }
        uint8_t *dst = PP(e->tex_off + vita_level_off(e, k));
        const uint8_t *src = texels + off;
        if (blocks) {   /* blocks of 16 bytes x 8 rows, block rows in order */
            const uint32_t bpr = frow / 16u;
            for (uint32_t y = 0; y < fh; y++)
                for (uint32_t bx = 0, at = 0; at < n; bx++, at += 16u)
                    memcpy(dst + y * drow + at, src + (((y >> 3) * bpr + bx) * 8u + (y & 7u)) * 16u, n - at < 16u ? n - at : 16u);
        } else for (uint32_t y = 0; y < fh; y++) memcpy(dst + y * drow, src + y * frow, n);
        if (off + frow * rows > end) end = off + frow * rows;
    }
    if (palette && e->pal_off >= 0) memcpy(PP(e->pal_off), palette, e->pal_bytes);
    e->veg = (uint8_t)vrw_veg_kind_of_name((const char *)hdr + VRW_TEXFILE_HEADER + 8, 32u);   /* vrw95: the file's texture name */
    e->own = (uint16_t)vrw_own_kind_of_name((const char *)hdr + VRW_TEXFILE_HEADER + 8, 32u);   /* vrw105 */
    vrw_own_note_raster(r, e->own);   /* PS2 pack: the rigid meshes' quick test */
    if (blocks) C.file_swizzled++; else C.file_linear++;
    C.file_tail += texel_bytes - end;   /* texel bytes past the last level (expected 0) */
    C.files++;
    return gxm_texture(e);
}

/* ---- pictures of the game's screens: JPEG files decoded on the Vita into the texture ---- */
int vrw_jpeg_size(const uint8_t *file, uint32_t bytes, uint32_t *w, uint32_t *h){ VQ_SYNC(); vrw_tick(14);
    int iw = 0, ih = 0;
    if (!file || !bytes || !vrwb_jpeg_size(file, bytes, &iw, &ih) || iw <= 0 || ih <= 0 || iw > 4096 || ih > 4096) { C.jpeg_fail++; C.jpeg_why[0]++; event("jpeg_size_fail", 0, NULL, bytes, file && bytes >= 2u ? (uint32_t)file[0] | (uint32_t)file[1] << 8 : 0u, 0); return 0; }
    *w = (uint32_t)iw; *h = (uint32_t)ih;
    return 1;
}
static int raster_from_jpeg_(vrw_id r, const uint8_t *file, uint32_t bytes);
int vrw_raster_from_jpeg(vrw_id r, const uint8_t *file, uint32_t bytes){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = raster_from_jpeg_(r, file, bytes); vrw_lock_give(&tex_lock, tl_); return r_; }
static int raster_from_jpeg_(vrw_id r, const uint8_t *file, uint32_t bytes){
    texture *e = find(r);
    if (!e || e->parent || e->tex_off < 0 || e->locked || (e->format & (F_PAL4 | F_PAL8)) || pixel_bytes(e->format) != 4u) { C.jpeg_fail++; C.jpeg_why[1]++; event("jpeg_raster_fail", r, NULL, e ? e->format : 0u, e ? (uint32_t)e->tex_off : 0u, 0); return 0; }
    int w = 0, h = 0;
    uint8_t *rgba = vrwb_jpeg_decode(file, bytes, &w, &h);
    if (!rgba || (uint32_t)w != e->w || (uint32_t)h != e->h) { if (rgba) vrwb_jpeg_free(rgba); C.jpeg_fail++; C.jpeg_why[rgba ? 3 : 2]++; event(rgba ? "jpeg_dims_fail" : "jpeg_decode_fail", r, NULL, (uint32_t)w, (uint32_t)h, 0); return 0; }
    written(e);
    uint8_t *dst = PP(e->tex_off);
    for (uint32_t y = 0; y < e->h; y++) memcpy(dst + y * e->stride, rgba + (size_t)y * e->w * 4u, e->w * 4u);   /* RGBA: red in the low byte, as the 8888 texture */
    vrwb_jpeg_free(rgba);
    if (!gxm_texture(e)) { C.jpeg_fail++; C.jpeg_why[4]++; event("jpeg_gxm_fail", r, NULL, e->w, e->h, 0); return 0; }
    C.jpegs++;
    event("jpeg", r, NULL, e->w, e->h, 1);
    return 1;
}

int vrw_no_op(uint32_t which, int result){ VQ_SYNC(); vrw_tick(which == 7u ? 20u : which == 8u ? 21u : 15u); C.no_op[which & 15u]++; return result; }

/* for the draws (step 3): the texture of a raster as the backend samples it, NULL when it has no texels */
const vrwb_texdesc *vrw_texture_of(vrw_id r){ VQ_SYNC(); const texture *e = storage_of(find(r)); return e && e->gxm_ok ? &e->tex : NULL; }
void vrw_texture_describe(vrw_id r, char *out, unsigned size){ VQ_SYNC();
    texture *e = find(r); const texture *s = storage_of(e);
    if (!e) { snprintf(out, size, "unknown"); return; }
    snprintf(out, size, "type=%u w=%u h=%u format=%02X parent=%08X storage=%d gxm=%d", e->type, (unsigned)e->w, (unsigned)e->h, e->format, (unsigned)e->parent,
             s ? s->tex_off >= 0 : -1, s ? s->gxm_ok : -1);
}
static int show_target_(vrw_id r, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
int vrw_texture_show_target(vrw_id r, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = show_target_(r, target, x, y, w, h); vrw_lock_give(&tex_lock, tl_); return r_; }
static int show_target_(vrw_id r, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h){
    int i = shown_find(r);
    if (target == VRW_FX_SCREEN) { if (i >= 0) SHOWN[i].r = 0; return 1; }
    if (!r || target < VRW_FX_TARGET0 || target >= VRW_FX_TARGET0 + VRW_FX_TARGET_COUNT || !w || !h || x + w > 1024u || y + h > 1024u) { SH.refused++; return 0; }
    if (i < 0) for (int j = 0; j < SHOWN_MAX && i < 0; j++) if (!SHOWN[j].r) i = j;
    if (i < 0) { SH.refused++; return 0; }
    SHOWN[i].r = r; SHOWN[i].k = (uint8_t)(target - VRW_FX_TARGET0);
    SHOWN[i].x = (uint16_t)x; SHOWN[i].y = (uint16_t)y; SHOWN[i].w = (uint16_t)w; SHOWN[i].h = (uint16_t)h;
    SH.bound++;
    return 1;
}
/* (split: both producers draw: the table is read under the lock, the description copied out) */
static int for_draw_(vrw_id r, vrwb_texdesc *out, int *camera_texture, int *has_alpha);
int vrw_texture_for_draw(vrw_id r, vrwb_texdesc *out, int *camera_texture, int *has_alpha){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const int r_ = for_draw_(r, out, camera_texture, has_alpha); vrw_lock_give(&tex_lock, tl_); return r_; }
static int for_draw_(vrw_id r, vrwb_texdesc *out, int *camera_texture, int *has_alpha){
    const int si = shown_find(r);
    if (si >= 0) {
        if (!vrwb_fx_target_view(SHOWN[si].k, SHOWN[si].x, SHOWN[si].y, SHOWN[si].w, SHOWN[si].h, out)) { SH.not_made++; return 0; }
        SH.drawn++;
        *camera_texture = 0; *has_alpha = 1;
        return 1;
    }
    texture *e = storage_of(find(r));
    if (!e || !e->gxm_ok) return 0;
    e->drawn = vrw_frames_shown() + 1u;
    *out = e->tex;
    *camera_texture = e->type == T_CAMERATEXTURE;
    *has_alpha = e->transparent;   /* transparent texels (worked out at every texel / palette change) */
    return 1;
}

/* vrw95: the vegetation kind of a raster's texture (vrw_veg.c), 0 = none */
unsigned vrw_texture_veg(vrw_id r){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const texture *e = r ? storage_of(find(r)) : NULL; const unsigned v = e ? e->veg : 0u; vrw_lock_give(&tex_lock, tl_); return v; }
unsigned vrw_texture_own_kind(vrw_id r){ VQ_SYNC(); const int tl_ = vrw_lock_take(&tex_lock); const texture *e = r ? storage_of(find(r)) : NULL; const unsigned v = e ? e->own : 0u; vrw_lock_give(&tex_lock, tl_); return v; }
/* vrw95: a texture of our own (RGBA8, w x h, rows packed) under an id no game raster has; 1 = made */
int vrw_texture_own(vrw_id r, uint32_t w, uint32_t h, const uint8_t *rgba){ VQ_SYNC();
    vrw_raster_fields f; memset(&f, 0, sizeof f); f.w = w; f.h = h; f.depth = 32u;
    if (!vrw_raster_create(r, &f, (uint32_t)T_TEXTURE | 0x0500u)) return 0;
    vrw_lock_info li;
    if (!vrw_raster_lock(r, LOCK_WRITE, &li) || li.bytes != w * h * 4u) return 0;
    vrw_raster_fields back; uint32_t priv = 0;
    return vrw_raster_unlock(r, rgba, NULL, &back, &priv);
}
/* PS2 pack: a paletted texture of our own under an id no game raster has: depth 8 (w x h index bytes) or 4 (two a
 * byte, the first in the low nibble, as the PSP's PAL4), rows packed, a width the rows need no padding for; palette
 * RwRGBA, 256 or 16 entries (GXM P8 / P4, kept paletted); 1 = made */
int vrw_texture_own_pal(vrw_id r, uint32_t w, uint32_t h, uint32_t depth, const uint8_t *palette, const uint8_t *texels){ VQ_SYNC();
    if (depth != 4u && depth != 8u) return 0;
    vrw_raster_fields f; memset(&f, 0, sizeof f); f.w = w; f.h = h; f.depth = depth;
    if (!vrw_raster_create(r, &f, (uint32_t)T_TEXTURE | (depth == 8u ? 0x2500u : 0x4500u))) return 0;
    vrw_lock_info li;
    if (!vrw_raster_lock(r, LOCK_WRITE, &li)) { vrw_raster_destroy(r); return 0; }
    vrw_raster_fields back; uint32_t priv = 0;
    const uint32_t rowb = depth == 8u ? w : (w + 1u) / 2u;
    if (li.bytes != rowb * h || li.palette_bytes != (depth == 8u ? 1024u : 64u)) {   /* rows the Vita pads: not ours */
        (void)vrw_raster_unlock(r, NULL, NULL, &back, &priv); vrw_raster_destroy(r); return 0;
    }
    return vrw_raster_unlock(r, texels, palette, &back, &priv);
}
/* a texture as the driver holds it (diagnostics): 1 = known */
int vrw_texture_query(vrw_id r, vrw_texture_desc *d){ VQ_SYNC();
    memset(d, 0, sizeof *d);
    texture *e = storage_of(find(r));
    if (!e) return 0;
    d->w = e->w; d->h = e->h; d->format = e->format; d->ready = e->gxm_ok; d->transparent = e->transparent;
    d->palette_bytes = e->pal_bytes; d->palette_held = e->pal_off >= 0; d->draw_copy = e->sw_bytes != 0;
    return 1;
}
void vrw_texture_report(void){ VQ_SYNC();
    pool_reclaim();
    fprintf(stderr, "VRW TEXTURE created=%llu recreated=%llu textures=%llu camtex=%llu nostore=%llu subs=%llu sub_locks=%llu destroyed=%llu refused=%llu fails=%llu "
            "pool_fail=%llu pool_lost=%llu later_overflow=%llu cdram_used_mb=%.2f peak_mb=%.2f deferred=%u locks=%llu unlocks=%llu lock_nostore=%llu pal_locks=%llu "
            "multi_level=%llu automip_skipped=%llu gxm_fail=%llu pal4=%llu pal8=%llu fmt=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu\n",
            (unsigned long long)C.created, (unsigned long long)C.recreated, (unsigned long long)C.textures, (unsigned long long)C.camtex,
            (unsigned long long)C.nostore, (unsigned long long)C.subs, (unsigned long long)C.sub_locks, (unsigned long long)C.destroyed,
            (unsigned long long)C.refused, (unsigned long long)C.fails, (unsigned long long)pool_fail, (unsigned long long)pool_lost,
            (unsigned long long)later_overflow, pool_used / 1048576.0, pool_peak / 1048576.0, nlater, (unsigned long long)C.locks,
            (unsigned long long)C.unlocks, (unsigned long long)C.lock_nostore, (unsigned long long)C.pal_locks, (unsigned long long)C.multi_level,
            (unsigned long long)C.automip_skipped, (unsigned long long)C.gxm_fail, (unsigned long long)C.pal4, (unsigned long long)C.pal8,
            (unsigned long long)C.by_fmt[0], (unsigned long long)C.by_fmt[1], (unsigned long long)C.by_fmt[2], (unsigned long long)C.by_fmt[3],
            (unsigned long long)C.by_fmt[4], (unsigned long long)C.by_fmt[5], (unsigned long long)C.by_fmt[6], (unsigned long long)C.by_fmt[7]);
    if (spill) fprintf(stderr, "VRW TEXSPILL spill_mb=%u spill_textures=%llu (cdram_used_mb above counts both pools)\n",
                       SPILL_BYTES >> 20, (unsigned long long)spill_textures);
    fprintf(stderr, "VRW SHOWN bound=%llu refused=%llu not_made=%llu drawn=%llu\n",
            (unsigned long long)SH.bound, (unsigned long long)SH.refused, (unsigned long long)SH.not_made, (unsigned long long)SH.drawn);
    fprintf(stderr, "VRW FILES files=%llu fail=%llu level_mismatch=%llu out_of_range=%llu blocks=%llu linear=%llu tail_bytes=%llu images_set=%llu images_got=%llu "
            "image_fail=%llu rgb=%llu pix=%llu lum8=%llu no_op=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu image_into_lock=%llu lock_held=%llu lock_held_peak=%llu file_bytes_peak=%llu jpegs=%llu jpeg_fail=%llu\n",
            (unsigned long long)C.files, (unsigned long long)C.file_fail, (unsigned long long)C.file_level_mismatch, (unsigned long long)C.file_out_of_range,
            (unsigned long long)C.file_swizzled, (unsigned long long)C.file_linear, (unsigned long long)C.file_tail, (unsigned long long)C.images_set,
            (unsigned long long)C.images_got, (unsigned long long)C.image_fail, (unsigned long long)C.rgb, (unsigned long long)C.pix, (unsigned long long)C.lum8,
            (unsigned long long)C.no_op[0], (unsigned long long)C.no_op[1], (unsigned long long)C.no_op[2], (unsigned long long)C.no_op[3],
            (unsigned long long)C.no_op[4], (unsigned long long)C.no_op[5], (unsigned long long)C.no_op[6], (unsigned long long)C.no_op[7], (unsigned long long)C.no_op[8],
            (unsigned long long)C.image_into_lock, (unsigned long long)C.lock_held_bytes, (unsigned long long)C.lock_held_peak, (unsigned long long)C.file_bytes_peak,
            (unsigned long long)C.jpegs, (unsigned long long)C.jpeg_fail);
    if (td_deferred) fprintf(stderr, "VRW TEXSPLIT destroys_deferred=%llu done=%llu cancelled=%llu full=%llu waiting=%u\n", (unsigned long long)td_deferred,
                             (unsigned long long)td_done, (unsigned long long)td_cancelled, (unsigned long long)td_full, ntd);
    fprintf(stderr, "VRW TEXTURE2 swizzled=%llu swizzle_fail=%llu write_in_use=%llu linear_pot=%llu linear_strided=%llu\n",
            (unsigned long long)C.swizzled, (unsigned long long)C.swizzle_fail, (unsigned long long)C.write_in_use,
            (unsigned long long)C.linear_pot, (unsigned long long)C.linear_strided);
}

/* ---- diagnostic (vrw7c): driver entry counts per second, by the clock ---- */
static uint32_t ticks[22], ticks_seen[22]; static uint64_t tick_last;
void vrw_tick(unsigned which){ VQ_SYNC();
    if (which < 22u) ticks[which]++;
    const uint64_t now = vrwb_time_us();
    if (now - tick_last < 1000000u) return;
    tick_last = now;
    uint32_t d[22];
    for (unsigned k = 0; k < 22u; k++) { d[k] = ticks[k] - ticks_seen[k]; ticks_seen[k] = ticks[k]; }
    fprintf(stderr, "VRW CALLS t_ms=%llu create=%u destroy=%u sub=%u levels=%u lock=%u unlock=%u pal_fill=%u pal_store=%u rgb=%u pix=%u find=%u set_image=%u get_image=%u texfile=%u jpeg=%u no_op=%u cam_begin=%u cam_clear=%u cam_end=%u show=%u tex_size=%u tex_write=%u\n", (unsigned long long)(now / 1000u), d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9], d[10], d[11], d[12], d[13], d[14], d[15], d[16], d[17], d[18], d[19], d[20], d[21]);
}

/* 0.2.1 (diagnostic, auto-run tour): one row per tour point in run/points-texpool.csv and the point's 10 largest
 * textures in run/points-textop.txt (vrw_frame.c vrw_point_*). Source by id: the PS2 pack's (vrw_own.c OWN_TEX_BASE,
 * OWN_LEGACY_TEX), our vegetation's (vrw_veg.c), else the game's. end = 0 snapshots, end = 1 writes. */
static struct { uint64_t fail, created, bytes, refused, fails; } TP;
static const char *const fmt_name[8] = { "P4", "P8", "8888", "888", "565", "1555", "4444", "other" };
static unsigned fmt_class(uint8_t f){
    if (f & F_PAL4) return 0u;
    if (f & F_PAL8) return 1u;
    switch (f & 0xFu) { case 5: return 2u; case 6: return 3u; case 2: return 4u; case 1: return 5u; case 3: return 6u; default: return 7u; }
}
static unsigned src_of(vrw_id id){ return id >= 0xF0E00100u && id < 0xF0E12000u ? 1u : id >= 0xF0E00010u && id < 0xF0E00100u ? 2u : 0u; }   /* 0 game, 1 PS2, 2 vegetation */
void vrw_texture_point(FILE *csv, FILE *top, int end, const char *row){ VQ_SYNC();
    const int tl_ = vrw_lock_take(&tex_lock);
    if (!end) {
        pool_reclaim(); pt_peak = pool_used;
        TP.fail = pool_fail; TP.created = C.created; TP.bytes = created_bytes; TP.refused = C.refused; TP.fails = C.fails;
        vrw_lock_give(&tex_lock, tl_); return;
    }
    pool_reclaim();
    uint64_t n_src[3] = {0}, b_src[3] = {0}, b_fmt[8] = {0}, in_cdram = 0, in_ram = 0, ram_n = 0;
    struct { vrw_id id; uint32_t bytes, w, h; uint8_t fmt, src, ram; } tp[10]; unsigned ntp = 0;
    for (unsigned i = 0; i < NT; i++) {
        const texture *e = &T[i];
        if (e->id < 2u || e->parent || e->tex_off < 0) continue;
        const uint32_t b = e->tex_bytes + e->pal_bytes + e->sw_bytes; const unsigned sc = src_of(e->id), fc = fmt_class(e->format);
        const int ram = (uint32_t)e->tex_off >= POOL_BYTES;
        n_src[sc]++; b_src[sc] += b; b_fmt[fc] += b; if (ram) { in_ram += b; ram_n++; } else in_cdram += b;
        unsigned k = ntp < 10u ? ntp++ : 10u;
        if (k == 10u) { if (b <= tp[9].bytes) continue; k = 9u; }
        while (k && tp[k - 1u].bytes < b) { tp[k] = tp[k - 1u]; k--; }
        tp[k].id = e->id; tp[k].bytes = b; tp[k].w = e->w; tp[k].h = e->h; tp[k].fmt = (uint8_t)fc; tp[k].src = (uint8_t)sc; tp[k].ram = (uint8_t)ram;
    }
    uint32_t big = 0; for (unsigned i = 0; i < nfree; i++) if (free_spans[i].off < POOL_BYTES && free_spans[i].size > big) big = free_spans[i].size;
    if (csv) {
        fprintf(csv, "%s,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%llu,%llu,%.2f,%llu,%llu,%u,%llu,%.2f,%llu,%.2f,%llu,%.2f",
                row, pool_used / 1048576.0, pt_peak / 1048576.0, tr_peak / 1048576.0, in_cdram / 1048576.0, in_ram / 1048576.0, spill != NULL, (unsigned long long)ram_n,
                (unsigned long long)(pool_fail - TP.fail), big / 1048576.0, (unsigned long long)(C.created - TP.created), (unsigned long long)(C.refused - TP.refused + C.fails - TP.fails),
                (unsigned)(nfree), (unsigned long long)n_src[0], b_src[0] / 1048576.0, (unsigned long long)n_src[1], b_src[1] / 1048576.0, (unsigned long long)n_src[2], b_src[2] / 1048576.0);
        for (unsigned k = 0; k < 8u; k++) fprintf(csv, ",%.2f", b_fmt[k] / 1048576.0);
        fprintf(csv, ",%.2f\n", (created_bytes - TP.bytes) / 1048576.0);
    }
    if (top) {
        fprintf(top, "%s:", row);
        for (unsigned k = 0; k < ntp; k++) {
            const unsigned m = tp[k].src == 1u && tp[k].id >= 0xF0E10000u ? (unsigned)((tp[k].id - 0xF0E10000u) / 0x40u) : 0u;
            fprintf(top, " %s%s%s%u %ux%u %s %.0fkb%s", k ? "|" : "", tp[k].src == 1u ? "PS2" : tp[k].src == 2u ? "veg" : "game", tp[k].src == 1u ? "_model" : "_id",
                    tp[k].src == 1u ? m : (unsigned)tp[k].id, (unsigned)tp[k].w, (unsigned)tp[k].h, fmt_name[tp[k].fmt], tp[k].bytes / 1024.0, tp[k].ram ? " RAM" : "");
        }
        fprintf(top, "\n");
    }
    tr_peak = pool_used;   /* the next point's peak counts from here: its change of location and load included */
    vrw_lock_give(&tex_lock, tl_);
}
const char *vrw_texture_point_header(void){
    return "pool_used_mb,pool_peak_mb,peak_with_load_mb,in_cdram_mb,in_ram_mb,ram_pool_made,ram_textures,cdram_refusals,largest_free_cdram_mb,textures_made,textures_failed,"
           "free_spans,game_n,game_mb,ps2_n,ps2_mb,veg_n,veg_mb,P4_mb,P8_mb,8888_mb,888_mb,565_mb,1555_mb,4444_mb,other_mb,made_mb";
}
