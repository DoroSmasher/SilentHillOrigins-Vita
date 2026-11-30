/* Bench stand: the F1 data recorder (SHO_BENCH_REC builds; adapters behind
 * bench/sho_bench_io.h bench_rec_*; file format bench/SHO_REC_FORMAT.md).
 *
 * Per recorded game frame it writes the scene as RenderWare holds it (the
 * input of a native scene renderer) and the renderer's ngu record stream of
 * the same frame (the output reference), into run/rec/<name>.shrec.
 *
 * Input, game thread, read-only:
 *  - every atomic drawn: the hook at the end of 0895A32C (hot_a_native.c: an
 *    object through its pipeline; every default render callback, 088E0B3C's
 *    saved one and the transparent list end there), after its draws were
 *    recorded: ids, LTM, pipeline kind (the pipeline's first node and its
 *    private table, nrw_walk.c), the resource entry's meshes (material,
 *    prim, vtype, count, vertex/index addresses), materials, textures (name),
 *    MatFX data, skin hierarchy matrices;
 *  - the pass structure: world_scene_native.c's scene pass 089655D0, group
 *    draw 08965B9C, plain world 08962B78 and sector geometry 089621B8 (the
 *    hooks), each with the engine's current camera, its render target, fog
 *    state and the camera's visible sector array; an atomic drawn under a
 *    camera no scene event announced opens a camera event of its own;
 *  - lights: the world's list (world +60) and the light lists of the visible
 *    sectors (sector +64), as 0896E3E0 walks them (nrw_light.c);
 *  - the player's torch (sho_bench_io.c bench_player_read).
 * Both hooks and ngu's frame tag (ngu_rec_note) exist only in SHO_BENCH_REC
 * builds and are NULL / unused unless a recording is armed.
 *
 * Output: the N2 capture in bench mode (ngx_frame_capture.inc,
 * bench/sho_rec_n2.h) captures the frames carrying this recording's tags into
 * two slots; this file writes a ready slot and frees it. The render thread
 * never writes a file, logs or waits; this side never waits for it either.
 *
 * All file writes happen here, on the game thread inside the bench's frame
 * hook (088DBFCC), in frames that are never part of a measured window. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <psprecomp/mem.h>
#include <psp2/io/stat.h>
#include "bench/sho_bench_io.h"
#include "bench/sho_rec_n2.h"
#include "bench/sho_rec_format.h"
#include "bench/sho_rec_io.h"
#include "bench/sho_rec_shadow.h"

/* the hooks (hot_a_native.c, world_scene_native.c) and ngu's tag (ngu.c) */
void (*sho_rec_object_hook)(uint32_t object, uint32_t pipeline, uint32_t node, uint32_t callback, uint32_t ok);
void (*sho_rec_scene_hook)(uint32_t event, uint32_t a, uint32_t b, uint32_t c, uint32_t ra);
void (*sho_rec_list_hook)(uint32_t sort_arg, uint32_t ra);   /* stage_diag.c: entry of 088E1034 (f1rec) */
void ngu_rec_note(uint32_t tag);
uint32_t ngu_publication_serial(void);

/* ---- guest addresses (evidence in bench/SHO_REC_FORMAT.md) ---------------------- */
#define G_ENGINE        0x08CF8634u   /* engine: +0 current camera, +4 world (world_scene_native.c WS_ENGINE) */
#define G_CAMERA_EXT    0x08CF8278u   /* camera plugin offset: sectors, capacity, count, world */
#define G_DRV_CAMERA    0x08D8D480u   /* the RW driver's camera (08980444 sets it) */
#define G_FOG_ON        0x08D8B430u   /* fog render state (0897E690) */
#define G_FOG_COLOUR    0x08D8B434u
#define G_RASTER_EXT    0x08D8CBC0u   /* raster plugin offset (n1_words.h N1_PLUGIN) */
#define G_LIGHT_STATE   0x08D856B0u   /* +0: light plugin offset (nrw_light.c NL_STATE) */
#define G_SKIN_ATOMIC   0x08CF8084u   /* atomic skin ext: RpHAnimHierarchy * (plugin 0x116, 08950E10 init) */
#define G_SKIN_GEO      0x08CF8088u   /* geometry skin ext: skin, +0 bone count */
#define G_MATFX_ATOMIC  0x08CF8008u   /* atomic MatFX ext: effects on (0894C1D0) */
#define G_MATFX_MAT     0x08CF7FF8u   /* material MatFX ext: data *, data +0x60 flags (0894C254) */
#define F_ALLINONE      0x0896E108u   /* the AllInOne node (hot_a_native.c) */
#define T_INSTANCE      0x089681D4u   /* default pipeline table T[0] / T[8] (nrw_walk.c) */
#define T_RENDER        0x0896B728u
#define T_SKIN_INSTANCE 0x08953D04u
#define T_SKIN_RENDER   0x08952790u
#define T_SKIN_MATFX    0x08951FFCu   /* skin pipeline type 2 (08951E44, 08951F50: MatFX effects) */
#define F_GAME_RENDER   0x088E0B3Cu   /* the game's atomic callback: material animation first (nrw_walk.c) */
/* f1rec (version 2; proof per field in bench/SHO_REC_FORMAT.md "Version 2") */
#define G_LIST_EXT      0x089F5440u   /* word: offset of the game's 0x30-byte atomic block (088E13A4) */
#define G_LIST_HEAD     0x089F5444u   /* the transparent list (088E0400 pushes, 088E1034 draws) */
#define G_SORT_ON       0x089F5420u   /* byte: 088E1034 sorts when set and its argument is */
#define G_GEOM_EXT      0x089F54A8u   /* word: geometry offset of the transparency word (088E3C14) */
#define G_MORPH_GEO     0x08CF7FD8u   /* geometry delta-morph data: +0 count, +4 targets, +8 applied (089487AC) */
#define G_MORPH_ATOMIC  0x08CF7FE0u   /* atomic: +0 weights *, +8 next render callback (089487AC) */
#define G_SECTOR_TABLE  0x08D7B110u   /* 7-word sector draw entries (08965960 marks, 08965D24 draws) */
#define G_SECTOR_COUNT  0x08CF829Cu
#define G_LAMPS         0x089EE8F4u   /* game lamp objects, +0xE8 next (08846984, 08847100) */
#define G_SCENE_HOLDER  0x089EF088u   /* +0xC scene, +0x21 flag (08846984) */
#define G_WS_FLAGS      0x08CF8298u   /* bit 1: lighting off path in 0896E3E0 */
#define G_LIGHT_SLOTS   0x08D856B4u   /* hardware light slots 0896A09C fills */
#define G_SMALL_CULL    0x08CF8608u   /* small-object threshold (08974364) */
#define G_ORIGIN        0x08D8B580u   /* view origin the lamp code subtracts (08846B74) */

/* ---- capacities per frame ----------------------------------------------------------- */
#define R_PASSES   32u      /* f1d7: tour max 8 (was 128; caps x2 sets = 7.4 MB of F1's 20 MB arena) */
#define R_ATOMICS  512u     /* f1d7: tour max 44 */
#define R_MESHES   1024u    /* f1d7: tour max 112 */
#define R_BONES    4096u
#define R_LIGHTS   256u
#define R_SECTORS  256u     /* f1d7: tour max 8 */
#define R_TEXTURES 512u     /* f1d7: tour max 94 */
#define R_MATFX    256u     /* f1d7: tour max 26 */
#define R_KNOWN    8192u    /* textures already written in this file */
#define R_FRAMES   64u      /* per view */
#define R_SECTOR_PASS 1024u
#define R_TIES     1024u    /* f1d7: tour max 89 */
#define R_ALIGHTS  2048u    /* f1d7: tour max 242 */
#define R_ANIMS    512u     /* f1d7: tour max 57 */
#define R_LISTS    256u     /* f1d7: tour max 18 */
#define R_SMESHES  2048u    /* f1d7: tour max 318 */
#define R_SECTOR_MESHES 1024u   /* one sector's resource entry (f1rec had 64: the street sectors have 98..318) */
#define R_LAMPS    16u
#define R_TORCH    1024u    /* f1d7: tour max 144 */
#define R_WLIST    256u     /* f1d7: tour max 54 */
#define A_TIES     16u      /* per atomic */
#define A_LIGHTS   32u
#define A_ANIMS    16u
#define R_WAIT_FRAMES 45u   /* output wait after the last recorded frame */
#define R_DRAIN_FRAMES 300u /* a slot still being filled: at most this many more */
#define SLOT_WRITING 3u     /* rec1: a slot the writer thread is writing: neither the renderer nor slots_poll takes it */

static struct {
    int open, capturing, waiting, failed;
    int shadow;                                       /* E5b: collecting for the F1 shadow mode (no file, no N2) */
    uint64_t shadow_us; uint32_t shadow_calls;        /* game-thread time in the hooks this frame */
    char name[64];
    uint32_t session, view, views;
    uint32_t tag, tag_lo, tag_hi, frames, done;       /* this view */
    uint64_t got;                                     /* outputs received, bit per frame of the view */
    unsigned wait, drain;
    /* the frame being recorded */
    shrec_pass *pass; uint32_t np; int cur;
    shrec_atomic *atom; uint32_t na;
    shrec_mesh *mesh; uint32_t nm;
    float (*bone)[16]; uint32_t nb;
    shrec_light *light; uint32_t nl;
    shrec_sector *sector; uint32_t ns;
    shrec_texture *tex; uint32_t nt;
    shrec_matfx *fx; uint32_t nfx;
    uint32_t trunc;
    /* version 2 */
    shrec_atomic2 *atom2; shrec_tie *tie; uint32_t ntie; shrec_alight *alight; uint32_t nal;
    shrec_anim *anim; uint32_t nan; shrec_list *list; uint32_t nlist, list_calls; shrec_globals *glob;
    shrec_sector2 *sec2; shrec_smesh *smesh; uint32_t nsm; shrec_matfx2 *fx2; shrec_lamp *lamp; uint32_t nlamp;
    shrec_torch *torch; uint32_t ntorch; shrec_wlist *wlist; uint32_t nwl; uint32_t trunc2;
    shrec_spvs *spvs;   /* one per SECTOR row (2026-11-12b) */
    unsigned v2_ties, v2_alights, v2_anims, v2_lists, v2_smeshes, v2_lamps, v2_torch, v2_morph;
    /* the file */
    uint32_t *known; uint32_t nknown;
    uint64_t bytes;
    /* inventory */
    unsigned frames_total, outputs, missing, missed0;
    unsigned atomics, meshes, skinned, passes, lights, sectors, textures, prelit, lit, matfx, uvanim, game_cb, no_entry, truncated;
    unsigned pipe[5];
    uint32_t nvt, vt[SHO_REC_INV], nfmt, fmt[SHO_REC_INV];
    uint32_t onvt, ovt[SHO_REC_INV], onbl, obl[SHO_REC_INV], otexfmt;
    unsigned out_records, out_draws, out_targets, out_2d, out_smap, out_probes, out_overflow;
    uint64_t n2_bytes, blob_bytes; unsigned blobs;
} R;
static uint32_t rec_next_tag, rec_next_session;

/* ---- guest reads --------------------------------------------------------------------- */
static const uint8_t *rd(uint32_t a, uint32_t n){
    if (a < PSP_RAM_BASE || (uint64_t)a + n > (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return (const uint8_t *)psp_mem_read_ptr(a, n);
}
static uint32_t w32(uint32_t a){ const uint8_t *p = rd(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static uint32_t u16at(uint32_t a){ const uint8_t *p = rd(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
static uint32_t u8at(uint32_t a){ const uint8_t *p = rd(a, 1); return p ? *p : 0u; }
static float f32(uint32_t a){ const uint32_t v = w32(a); float f; memcpy(&f, &v, 4); return f; }
static int copy(uint32_t a, void *dst, uint32_t n){
    const uint8_t *p = rd(a, n);
    if (p) memcpy(dst, p, n); else memset(dst, 0, n);
    return p != NULL;
}

/* ---- file -------------------------------------------------------------------------------- */
/* rec1: chunks go to the write ring (sho_rec_io.c); the writer thread on CPU2
 * writes the file. A chunk the ring could not take in RIO_WAIT_US is lost and
 * the file is marked failed (the reader would see a hole). */
static void put(uint32_t kind, uint32_t tag, const void *a, uint32_t na, const void *b, uint32_t nb){
    if (!R.open || R.failed) return;
    const uint32_t n = rio_chunk(RIO_F1, kind, tag, a, na, b, nb);
    if (!n) { R.failed = 1; char line[160]; snprintf(line, sizeof line, "BENCH REC write_failed file=%s reason=ring", R.name); bench_log_line(line); return; }
    R.bytes += n;
}
/* The F1 frame tag being captured now (0 none): the .shsim TICK rows carry it. */
uint32_t sho_rec_f1_tag(void){ return R.capturing ? R.tag : 0u; }

/* ---- scene: passes, sectors, lights, textures ------------------------------------ */
static uint32_t raster_root(uint32_t r){
    for (unsigned k = 0; k < 8u && r; k++) { const uint32_t p = w32(r); if (!p || p == r) break; r = p; }
    return r;
}
static int light_add(uint32_t address, uint32_t source, uint32_t sector){
    if (!address) return 0;
    for (uint32_t i = 0; i < R.nl; i++) if (R.light[i].address == address) return 0;
    if (R.nl >= R_LIGHTS) { R.trunc |= SHREC_TRUNC_LIGHT; return 0; }
    shrec_light *l = &R.light[R.nl++]; memset(l, 0, sizeof *l);
    l->address = address; l->source = source; l->sector = sector;
    copy(address, l->raw, SHREC_LIGHT_RAW);
    l->subtype = l->raw[1]; l->flags = l->raw[2];
    memcpy(&l->frame, l->raw + 4, 4); memcpy(&l->radius, l->raw + 20, 4); memcpy(l->colour, l->raw + 24, 16); memcpy(&l->cone, l->raw + 40, 4);
    if (l->frame) { copy(l->frame + 0x80u, l->pos, 12); copy(l->frame + 0x70u, l->at, 12); }
    const uint32_t ext = w32(G_LIGHT_STATE);
    if (ext) { float pl[4]; copy(address + ext, pl, 16); l->exponent = pl[0]; memcpy(l->att, pl + 1, 12); }
    return 1;
}
/* ---- version 2: world light list, globals, sector meshes ---------------------------- */
/* the world's light list (world +0x3C, link at light +0x34), as 08969EE8 walks it */
static void wlist_add(uint32_t pass, uint32_t world){
    if (!world) return;
    const uint32_t head = world + 0x3Cu;
    uint32_t link = w32(head);
    for (unsigned guard = 0; link && link != head && guard < 64u; guard++, link = w32(link)) {
        if (R.nwl >= R_WLIST) { R.trunc2 |= SHREC_T2_WLIST; return; }
        const uint32_t l = link - 0x34u;
        shrec_wlist *w = &R.wlist[R.nwl++]; w->pass = pass; w->light = l; w->subtype = u8at(l + 1u); w->flags = u8at(l + 2u);
        light_add(l, 1u, 0u);
    }
}
static void globals_fill(shrec_globals *g, uint32_t pass, uint32_t camera){
    memset(g, 0, sizeof *g);
    g->pass = pass;
    g->b904 = w32(0x089EE904u); g->lamp_size = (int32_t)w32(0x089EE908u); g->b90c = w32(0x089EE90Cu); g->mirror = w32(0x089EE914u);
    g->lamp_list = w32(G_LAMPS); g->lamp_tex = w32(0x089EE900u); g->torch_bright = u8at(0x089EE8E8u);
    g->scene_holder = w32(G_SCENE_HOLDER);
    if (g->scene_holder) {
        g->holder_b21 = u8at(g->scene_holder + 0x21u); g->scene = w32(g->scene_holder + 0xCu);
        if (g->scene) { g->scene_b0 = w32(g->scene + 0xB0u); g->scene_b4 = w32(g->scene + 0xB4u); }
    }
    g->sort_on = u8at(G_SORT_ON); g->list_offset = w32(G_LIST_EXT); g->geom_offset = w32(G_GEOM_EXT);
    g->small_cull = f32(G_SMALL_CULL); g->light_slots = w32(G_LIGHT_SLOTS); g->ws_flags = w32(G_WS_FLAGS);
    copy(G_ORIGIN, g->origin, 12);
    if (camera) { g->camera_frame = w32(camera + 4u); if (g->camera_frame) copy(g->camera_frame + 0x10u, g->camera_modelling, 64); }
}
static void texture_add(uint32_t texture);
/* a sector's resource entry (sector +0x34; same layout as geometry +88: +30 u16
 * count, +32 meshes of 32 bytes; 08967E48 walks it), once per sector and frame */
static void sector2_fill(shrec_sector2 *x, uint32_t sector){
    memset(x, 0, sizeof *x);
    x->num_vertices = u16at(sector + 0x84u);
    x->res_entry = w32(sector + 0x34u);
    for (uint32_t i = 0; i + 1u < R.ns; i++)
        if (R.sector[i].sector == sector) { x->mesh_first = R.sec2[i].mesh_first; x->mesh_count = R.sec2[i].mesh_count; return; }
    x->mesh_first = R.nsm;
    const uint8_t *e = rd(x->res_entry, 32);
    const uint32_t count = e ? (uint32_t)(e[30] | e[31] << 8) : 0u;
    const uint8_t *ms = count && count <= R_SECTOR_MESHES ? rd(x->res_entry + 32u, 32u * count) : NULL;
    if (count > R_SECTOR_MESHES) R.trunc2 |= SHREC_T2_SMESH;
    for (uint32_t i = 0; ms && i < count; i++) {
        if (R.nsm >= R_SMESHES) { R.trunc2 |= SHREC_T2_SMESH; break; }
        shrec_smesh *m = &R.smesh[R.nsm++]; memset(m, 0, sizeof *m);
        const uint8_t *q = ms + 32u * i;
        m->sector = sector; m->index = i;
        memcpy(&m->material, q + 4, 4); memcpy(&m->prim, q + 12, 4); memcpy(&m->vtype, q + 16, 4); memcpy(&m->count, q + 20, 4);
        memcpy(&m->indices, q + 24, 4); memcpy(&m->vertices, q + 28, 4);
        if (m->material) { m->texture = w32(m->material); m->rgba = w32(m->material + 4u); m->raster = m->texture ? w32(m->texture) : 0u; texture_add(m->texture); }
        x->mesh_count++;
    }
}
static void pass_sectors(shrec_pass *p, uint32_t camera){
    p->sector_first = R.ns;
    if (!camera) return;
    const uint32_t ext = camera + w32(G_CAMERA_EXT), base = w32(ext);
    uint32_t count = w32(ext + 8u);
    if (count > R_SECTOR_PASS) { count = R_SECTOR_PASS; R.trunc |= SHREC_TRUNC_SECTOR; }
    for (uint32_t i = 0; i < count; i++) {
        if (R.ns >= R_SECTORS) { R.trunc |= SHREC_TRUNC_SECTOR; break; }
        const uint32_t sector = w32(base + 4u * i);
        shrec_sector *s = &R.sector[R.ns++]; memset(s, 0, sizeof *s);
        s->pass = p->index; s->sector = sector;
        { shrec_spvs *v = &R.spvs[R.ns - 1u]; memset(v, 0, sizeof *v); v->pvs_index = -1; v->view_index = -1; }
        sector2_fill(&R.sec2[R.ns - 1u], sector);
        /* the sector's light ties: head at +64, nodes {next, prev, light} (0896E3E0) */
        const uint32_t head = sector + 64u;
        uint32_t n = w32(head);
        for (unsigned guard = 0; n && n != head && guard < 256u; guard++, n = w32(n)) { s->lights++; light_add(w32(n + 8u), 2u, sector); }
        p->sector_count++;
    }
}
static int pass_open(uint32_t event, uint32_t a, uint32_t b, uint32_t c, uint32_t ra){
    if (R.np >= R_PASSES) { R.trunc |= SHREC_TRUNC_PASS; return R.cur; }
    shrec_pass *p = &R.pass[R.np]; memset(p, 0, sizeof *p);
    p->index = R.np; p->event = event; p->a = a; p->b = b; p->c = c; p->ra = ra;
    const uint32_t cam = w32(w32(G_ENGINE));
    p->camera = cam; p->driver_camera = w32(G_DRV_CAMERA);
    p->fog_on = w32(G_FOG_ON); p->fog_colour = w32(G_FOG_COLOUR);
    p->atomic_first = R.na;
    if (cam) {
        copy(cam, p->camera_raw, SHREC_CAMERA_RAW);
        copy(w32(cam + 4u) + 0x50u, p->camera_ltm, 64);
        p->fb_raster = w32(cam + 0x60u); p->z_raster = w32(cam + 0x64u);
        p->fog_plane = f32(cam + 0x88u); p->far_plane = f32(cam + 0x84u);
        const uint32_t fb = p->fb_raster;
        if (fb) {
            p->fb_w = w32(fb + 12u); p->fb_h = w32(fb + 16u);
            p->fb_offset = u16at(fb + 28u) | u16at(fb + 30u) << 16;
            p->fb_format = u8at(fb + 35u);
            const uint32_t root = raster_root(fb), ext = w32(G_RASTER_EXT);
            p->fb_tbp = ext ? w32(root + ext + 4u) : 0u;
        }
    }
    if (event == SHREC_EV_SCENE || event == SHREC_EV_PLAIN) pass_sectors(p, cam);
    else p->sector_first = R.ns;
    globals_fill(&R.glob[R.np], R.np, cam);
    wlist_add(R.np, w32(w32(G_ENGINE) + 4u));
    R.cur = (int)R.np++;
    return R.cur;
}
/* anim1: a row per texture *content*, not per address pair. The game frees and
 * reuses texture/raster objects (weapon swaps, zone loads), so the same
 * (texture, raster) pair can name another texture later in the same file
 * (agent f1: 377 stale rows, "M1911" for the Magnum). The key is the pair plus
 * a hash of the name, the dictionary and the raster's size and first level
 * address; a changed object gets a new row from the frame it changed in
 * (shrec.py keeps every row and resolves a mesh by its frame tag). */
static uint32_t texture_key(uint32_t texture, uint32_t raster){
    uint8_t name[32]; copy(texture + 16u, name, 32);
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 32u && name[i]; i++) h = (h ^ name[i]) * 16777619u;
    const uint32_t more[4] = { w32(texture + 4u), raster ? w32(raster + 12u) : 0u, raster ? w32(raster + 16u) : 0u, raster ? w32(raster + 8u) : 0u };
    for (unsigned i = 0; i < 4u; i++) h = (h ^ more[i]) * 16777619u;
    return h ^ raster;
}
static void texture_add(uint32_t texture){
    if (!texture) return;
    const uint32_t raster = w32(texture), key = texture_key(texture, raster);
    for (uint32_t i = 0; i < R.nknown; i++) if (R.known[2u * i] == texture && R.known[2u * i + 1u] == key) return;
    if (R.nt >= R_TEXTURES || R.nknown >= R_KNOWN) { R.trunc |= SHREC_TRUNC_TEXTURE; return; }
    R.known[2u * R.nknown] = texture; R.known[2u * R.nknown + 1u] = key; R.nknown++;
    shrec_texture *t = &R.tex[R.nt++]; memset(t, 0, sizeof *t);
    t->texture = texture; t->raster = raster; t->dictionary = w32(texture + 4u); t->filter_addressing = w32(texture + 80u);
    copy(texture + 16u, t->name, 32); copy(texture + 48u, t->mask, 32);
    t->name[31] = t->mask[31] = 0;
    t->first_tag = R.tag;
    if (!raster) return;
    t->width = w32(raster + 12u); t->height = w32(raster + 16u); t->depth = w32(raster + 20u); t->stride = w32(raster + 24u);
    t->type_bytes = w32(raster + 32u); t->palette = w32(raster + 8u);
    /* 08967398 as n1_raster_fields (n1_words.h): levels, size words, addresses, CLUT, format */
    const uint32_t ext = raster + w32(G_RASTER_EXT), s1 = (t->type_bytes >> 24 & 0xFFu) << 8;
    unsigned levels = 1;
    if (s1 & 0x8000u) { const uint32_t k = w32(raster + 12u); levels = k == 0x200u ? 6 : k == 0x100u ? 5 : k == 0x80u ? 4 : k == 0x40u ? 3 : k == 0x20u ? 2 : 1; }
    t->levels = levels;
    for (unsigned l = 0; l < levels; l++) { t->size[l] = w32(ext + 8u * l); t->tbp[l] = w32(ext + 8u * l + 4u); }
    const uint32_t clut = s1 & 0x6000u;
    if (clut) { const uint32_t a0 = ((uint32_t)((int32_t)clut >> 13)) & 0xFFFFu; t->clut_blocks = (a0 | ((a0 & 1u) << 5)) & 0x22u; t->clut_addr = w32(raster + 8u); }
    t->format = w32(ext + 80u); t->swizzle = w32(ext + 84u);
    sho_rec_inv_add(R.fmt, &R.nfmt, t->format);
}
static uint32_t matfx_add(uint32_t data){
    for (uint32_t i = 0; i < R.nfx; i++) if (R.fx[i].data == data) return i;
    if (R.nfx >= R_MATFX) return 0xFFFFFFFFu;
    shrec_matfx *x = &R.fx[R.nfx]; x->mesh = R.nm; x->data = data; copy(data, x->raw, SHREC_MATFX_RAW);
    /* version 2: two 0x30-byte effect slots, type at +0x20 (0894C910); env texture +4
     * (0894C678), dual texture +0 (0894C7EC), uv transform matrices +0/+4 (0894C8AC) */
    shrec_matfx2 *y = &R.fx2[R.nfx]; memset(y, 0, sizeof *y);
    for (unsigned u = 0; u < 2u; u++) {
        const uint8_t *slot = x->raw + 0x30u * u; uint32_t w0, w1;
        memcpy(&y->type[u], slot + 0x20, 4); memcpy(&w0, slot, 4); memcpy(&w1, slot + 4, 4);
        if (y->type[u] == 2u) y->texture[u] = w1;
        else if (y->type[u] == 4u) y->texture[u] = w0;
        else if (y->type[u] == 5u) {
            y->uv_base = w0; y->uv_dual = w1;
            if (w0) copy(w0, y->base, 64);
            if (w1) copy(w1, y->dual, 64);
        }
        if (y->texture[u]) { y->raster[u] = w32(y->texture[u]); texture_add(y->texture[u]); }
    }
    return R.nfx++;
}
static void mesh_add(shrec_atomic *a, uint32_t index, uint32_t material, const uint8_t *m){
    if (R.nm >= R_MESHES) { R.trunc |= SHREC_TRUNC_MESH; return; }
    shrec_mesh *s = &R.mesh[R.nm]; memset(s, 0, sizeof *s);
    s->atomic = a->index; s->index = index; s->material = material; s->matfx_row = 0xFFFFFFFFu;
    if (m) { memcpy(&s->prim, m + 12, 4); memcpy(&s->vtype, m + 16, 4); memcpy(&s->count, m + 20, 4); memcpy(&s->indices, m + 24, 4); memcpy(&s->vertices, m + 28, 4); }
    if (material) {
        uint8_t mat[24]; copy(material, mat, sizeof mat);
        memcpy(&s->texture, mat, 4); memcpy(&s->rgba, mat + 4, 4);
        memcpy(&s->ambient, mat + 12, 4); memcpy(&s->specular, mat + 16, 4); memcpy(&s->diffuse, mat + 20, 4);
        s->raster = s->texture ? w32(s->texture) : 0u;
        texture_add(s->texture);
        const uint32_t ext = w32(G_MATFX_MAT);
        s->matfx_data = ext ? w32(material + ext) : 0u;
        if (s->matfx_data) {
            s->matfx_effects = w32(s->matfx_data + 0x60u);
            s->matfx_row = matfx_add(s->matfx_data);
            if (s->matfx_effects == 5u || s->matfx_effects == 6u) a->kind |= SHREC_A_UVANIM;   /* rpMATFXEFFECT(DUAL)UVTRANSFORM */
        }
    }
    if (m) sho_rec_inv_add(R.vt, &R.nvt, s->vtype);
    R.nm++; a->mesh_count++;
}
/* the skin hierarchy (RpHAnimHierarchy: +0 flags, +4 nodes, +8 matrices, +16
 * node info {id, index, flags, frame}; flags & 2: the nodes' frames hold the
 * matrices), as native_intro_game.c pose() reads it */
static void bones_add(shrec_atomic *a){
    const uint32_t ext = w32(G_SKIN_ATOMIC), gext = w32(G_SKIN_GEO);
    const uint32_t skin = gext ? w32(a->geometry + gext) : 0u;
    a->skin_bones = skin ? w32(skin) : 0u;
    const uint32_t h = ext ? w32(a->object + ext) : 0u;
    a->bone_first = R.nb;
    if (!h) return;
    a->hierarchy_flags = w32(h);
    uint32_t count = w32(h + 4u);
    if (count > 128u) count = 128u;
    const uint32_t matrices = w32(h + 8u), nodes = w32(h + 16u);
    for (uint32_t i = 0; i < count; i++) {
        if (R.nb >= R_BONES) { R.trunc |= SHREC_TRUNC_BONES; break; }
        const uint32_t at = (a->hierarchy_flags & 2u) ? w32(nodes + 16u * i + 12u) + 0x50u : matrices + 64u * i;
        copy(at, R.bone[R.nb++], 64);
        a->bone_count++;
    }
}
static uint32_t pipe_kind(uint32_t node, uint32_t callback, uint32_t *t0, uint32_t *t8){
    *t0 = *t8 = 0;
    if (callback != F_ALLINONE) return SHREC_PIPE_OTHER;
    const uint32_t t = w32(node + 0x14u);
    *t0 = w32(t); *t8 = w32(t + 32u);
    if (*t0 == T_INSTANCE && *t8 == T_RENDER) return SHREC_PIPE_DEFAULT;
    if (*t0 == T_SKIN_INSTANCE && *t8 == T_SKIN_RENDER) return SHREC_PIPE_SKIN;
    if (*t8 == T_SKIN_MATFX) return SHREC_PIPE_SKIN_MATFX;
    return SHREC_PIPE_ALLINONE;
}
/* ---- version 2: per atomic ---------------------------------------------------------------- */
static void anim_row(shrec_atomic2 *x, uint32_t list, uint32_t index, uint32_t anim, uint32_t target){
    if (x->anim_count >= A_ANIMS) { x->flags |= SHREC_A2_ANIMS_CUT; return; }
    if (R.nan >= R_ANIMS) { R.trunc2 |= SHREC_T2_ANIM; return; }
    shrec_anim *a = &R.anim[R.nan++]; memset(a, 0, sizeof *a);
    a->atomic = x->atomic; a->list = list; a->index = index; a->anim = anim; a->target = target;
    a->apply = w32(anim + 0x3Cu); a->kind = w32(anim + 0x2Cu);
    if (target) copy(target, a->target_raw, SHREC_ANIM_RAW);
    x->anim_count++;
}
/* 088DFA74 (and its port hot_c_native.c hc_material_anim): the block at list +0x14;
 * +4 material animations (list = word +20 when +56 is set, else the word at +24 + 4 * (+52):
 * the per-set lists are inline in the block, words 6..), records +44; +0 single ones (list =
 * word +8, else the word at +12 + 4 * (+48), words 3..), kind anim +0x2C 1/2, targets +36 / +40.
 * The hook runs after the callback, so the targets hold the result. (f1rec read +24 / +12 as
 * pointers to arrays: wrong anim rows whenever +56 was 0, fixed 2026-11-12b.) */
static void anims_add(shrec_atomic2 *x){
    const uint32_t b = x->anim_block;
    x->anim_first = R.nan;
    const uint8_t *p = b ? rd(b, 60u) : NULL;
    if (!p) return;
    uint32_t w[15]; memcpy(w, p, 60);
    const int fixed = w[14] != 0;
    const uint32_t mat_list = fixed ? w[5] : (6u + w[13] < 15u ? w[6u + w[13]] : w32(b + 24u + 4u * w[13]));
    const uint32_t single_list = fixed ? w[2] : (3u + w[12] < 15u ? w[3u + w[12]] : w32(b + 12u + 4u * w[12]));
    for (uint32_t i = 0; i < w[1] && i < 64u; i++) {
        const uint32_t lst = mat_list;
        const uint32_t an = w32(lst + 4u * i);
        if (!an || an == 0xFFFFFFB4u) continue;
        anim_row(x, 0u, i, an, w32(w[11] + 4u * i));
    }
    for (uint32_t i = 0; i < w[0] && i < 64u; i++) {
        const uint32_t lst = single_list;
        const uint32_t an = w32(lst + 4u * i);
        if (!an) continue;
        const int32_t kind = (int32_t)w32(an + 0x2Cu);
        if (kind <= 0 || kind >= 3) continue;
        anim_row(x, 1u, i, an, w32(w[9] + 4u * i));
        if (kind == 2) anim_row(x, 2u, i, an, w32(w[10] + 4u * i));
    }
}
static void alight_add(shrec_atomic2 *x, uint32_t light, uint32_t source, uint32_t sector){
    if (!light) return;
    for (uint32_t i = x->alight_first; i < R.nal; i++) if (R.alight[i].light == light) return;
    if (x->alight_count >= A_LIGHTS) { x->flags |= SHREC_A2_LIGHTS_CUT; return; }
    if (R.nal >= R_ALIGHTS) { R.trunc2 |= SHREC_T2_ALIGHT; return; }
    shrec_alight *l = &R.alight[R.nal++]; l->atomic = x->atomic; l->light = light; l->source = source; l->sector = sector;
    x->alight_count++;
    light_add(light, source, sector);
}
static void atomic2_fill(const shrec_atomic *a){
    shrec_atomic2 *x = &R.atom2[a->index]; memset(x, 0, sizeof *x);
    x->atomic = a->index;
    x->list_offset = w32(G_LIST_EXT);
    if (x->list_offset) { copy(a->object + x->list_offset, x->list, SHREC_LIST_BLOCK); memcpy(&x->anim_block, x->list + 0x14, 4); }
    x->geom_offset = w32(G_GEOM_EXT);
    if (x->geom_offset && a->geometry) x->geom_word = w32(a->geometry + x->geom_offset);
    x->light_mask = a->raw[0x62];
    /* ties: atomic +100 ring of {next, prev, sector} (0896E3E0) */
    x->tie_first = R.ntie;
    const uint32_t head = a->object + 100u;
    uint32_t n = w32(head);
    for (unsigned guard = 0; n && n != head && guard < 256u; guard++, n = w32(n)) {
        if (x->tie_count >= A_TIES) { x->flags |= SHREC_A2_TIES_CUT; break; }
        if (R.ntie >= R_TIES) { R.trunc2 |= SHREC_T2_TIE; break; }
        R.tie[R.ntie].atomic = a->index; R.tie[R.ntie].sector = w32(n + 8u); R.ntie++; x->tie_count++;
    }
    /* lights 0896E3E0 picks from, for a lit geometry: the world list (08969EE8, mask
     * light +2) and the lights tied to the atomic's sectors (sector +0x40 ring) */
    x->alight_first = R.nal;
    if (a->geometry_flags & 0x20u) {
        x->flags |= SHREC_A2_LIT;
        const uint32_t world = w32(w32(G_ENGINE) + 4u);
        if (world) {
            const uint32_t wh = world + 0x3Cu; uint32_t l = w32(wh);
            for (unsigned guard = 0; l && l != wh && guard < 64u; guard++, l = w32(l)) alight_add(x, l - 0x34u, 1u, 0u);
        }
        for (uint32_t t = x->tie_first; t < x->tie_first + x->tie_count; t++) {
            const uint32_t sh = R.tie[t].sector + 0x40u; uint32_t q = w32(sh);
            for (unsigned guard = 0; q && q != sh && guard < 256u; guard++, q = w32(q)) alight_add(x, w32(q + 8u), 2u, R.tie[t].sector);
        }
    }
    anims_add(x);
    /* delta morph (089487AC): geometry + *08CF7FD8 -> {count, targets, applied}, atomic + *08CF7FE0 -> {weights, ., callback} */
    const uint32_t mg = w32(G_MORPH_GEO), ma = w32(G_MORPH_ATOMIC);
    if (mg && ma && a->geometry) {
        x->morph_data = w32(a->geometry + mg);
        x->morph_weights = w32(a->object + ma); x->morph_callback = w32(a->object + ma + 8u);
        if (x->morph_data && x->morph_weights) {
            x->morph_targets = w32(x->morph_data);
            uint32_t k = x->morph_targets;
            if (k > SHREC_MORPH_MAX) { k = SHREC_MORPH_MAX; x->flags |= SHREC_A2_MORPH_CUT; }
            copy(x->morph_weights, x->morph, 4u * k);
            R.v2_morph++;
        }
    }
}
/* the transparent list as 088E1034 is about to draw it (stage_diag.c, before its sort) */
static void rec_list_body(uint32_t sort_arg, uint32_t ra){
    (void)ra;
    if (!R.capturing) return;
    const uint32_t off = w32(G_LIST_EXT), call = R.list_calls++;
    uint32_t at = w32(G_LIST_HEAD), order = 0;
    for (; at && order < 4096u; order++) {
        if (R.nlist >= R_LISTS) { R.trunc2 |= SHREC_T2_LIST; break; }
        shrec_list *l = &R.list[R.nlist++]; memset(l, 0, sizeof *l);
        l->call = call; l->order = order; l->pass = R.cur >= 0 ? (uint32_t)R.cur : 0xFFFFFFFFu; l->sort_arg = sort_arg & 0xFFu;
        l->sort_on = u8at(G_SORT_ON); l->atomic = at; l->callback = w32(at + 0x48u);
        copy(at + off, l->block, SHREC_LIST_BLOCK);
        uint32_t next; memcpy(&next, l->block + 0x20, 4);
        at = next;
    }
}
/* the torch section (08846B74 -> 08965D24 then 08965B9C(8,7,0)): at that group
 * walk the sector table holds the lamp's marks (08965960: bit 30 = not seen) */
static void torch_add(uint32_t pass){
    uint32_t count = w32(G_SECTOR_COUNT);
    if (count > 4096u) count = 4096u;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t e[7]; if (!copy(G_SECTOR_TABLE + 28u * i, e, sizeof e)) break;
        if (e[2] & 0x40000000u) continue;
        if (R.ntorch >= R_TORCH) { R.trunc2 |= SHREC_T2_TORCH; return; }
        shrec_torch *t = &R.torch[R.ntorch++];
        t->pass = pass; t->entry = i; t->state = e[0]; t->w1 = e[1]; t->word2 = e[2]; t->vtype = e[3]; t->count = e[4]; t->indices = e[5]; t->vertices = e[6];
    }
}
static void lamps_add(void){
    uint32_t at = w32(G_LAMPS);
    for (uint32_t i = 0; at && i < 64u; i++, at = w32(at + 0xE8u)) {
        if (R.nlamp >= R_LAMPS) { R.trunc2 |= SHREC_T2_LAMP; return; }
        shrec_lamp *l = &R.lamp[R.nlamp++]; memset(l, 0, sizeof *l);
        l->address = at; l->index = i; copy(at, l->raw, SHREC_LAMP_RAW);
        l->active = l->raw[0xEE]; memcpy(&l->m108, l->raw + 0x108, 4); memcpy(&l->m10c, l->raw + 0x10C, 4);
        if (l->m108) copy(l->m108, l->matrix108, 64);
        if (l->m10c) copy(l->m10c, l->matrix10c, 64);
    }
}
/* ---- the hooks (game thread, inside the game's render) ----------------------------- */
static void rec_object_body(uint32_t object, uint32_t pipeline, uint32_t node, uint32_t callback, uint32_t ok){
    if (!R.capturing) return;
    ngu_rec_note(R.tag);
    if (R.na >= R_ATOMICS) { R.trunc |= SHREC_TRUNC_ATOMIC; return; }
    const uint32_t cam = w32(w32(G_ENGINE));
    if (R.cur < 0 || R.pass[R.cur].camera != cam) pass_open(SHREC_EV_CAMERA, cam, 0, 0, 0);
    shrec_atomic *a = &R.atom[R.na]; memset(a, 0, sizeof *a);
    a->index = R.na; a->pass = R.cur >= 0 ? (uint32_t)R.cur : 0xFFFFFFFFu;
    a->object = object; a->pipeline = pipeline; a->node_callback = callback;
    copy(object, a->raw, SHREC_ATOMIC_RAW);
    memcpy(&a->frame, a->raw + 4, 4); memcpy(&a->geometry, a->raw + 24, 4); memcpy(&a->clump, a->raw + 60, 4); memcpy(&a->render_callback, a->raw + 72, 4);
    a->object_flags = a->raw[2]; a->groups = a->raw[0x63];
    memcpy(a->sphere, a->raw + 0x2C, 16);
    if (a->frame) copy(a->frame + 0x50u, a->ltm, 64);
    a->kind = pipe_kind(node, callback, &a->t0, &a->t8);
    a->geometry_flags = w32(a->geometry + 8u); a->res_entry = w32(a->geometry + 88u); a->header = w32(a->geometry + 84u);
    if (a->geometry_flags & 0x08u) a->kind |= SHREC_A_PRELIT;   /* rpGEOMETRYPRELIT */
    if (a->geometry_flags & 0x20u) a->kind |= SHREC_A_LIT;      /* rpGEOMETRYLIGHT (0896E3E0 tests it) */
    const uint32_t fx = w32(G_MATFX_ATOMIC);
    a->matfx_on = fx ? w32(object + fx) : 0u;
    if (a->matfx_on) a->kind |= SHREC_A_MATFX;
    if (a->render_callback == F_GAME_RENDER) a->kind |= SHREC_A_GAME_CALLBACK;
    if (!ok) a->kind |= SHREC_A_FAILED;
    a->mesh_first = R.nm;
    /* the resource entry: +30 u16 mesh count, +32 meshes of 32 bytes (nrw_walk.c) */
    const uint8_t *e = rd(a->res_entry, 32);
    const uint32_t count = e ? (uint32_t)(e[30] | e[31] << 8) : 0u;
    const uint8_t *ms = count && count <= 64u ? rd(a->res_entry + 32u, 32u * count) : NULL;
    if (ms) {
        for (uint32_t i = 0; i < count; i++) { uint32_t mat; memcpy(&mat, ms + 32u * i + 4u, 4); mesh_add(a, i, mat, ms + 32u * i); }
    } else {   /* no entry yet: the geometry's materials (+32 list, +36 count) */
        a->kind |= SHREC_A_NO_ENTRY;
        const uint32_t list = w32(a->geometry + 32u), n = w32(a->geometry + 36u);
        for (uint32_t i = 0; list && i < n && i < 64u; i++) mesh_add(a, i, w32(list + 4u * i), NULL);
    }
    const uint32_t pk = a->kind & 0xFFu;
    if (pk == SHREC_PIPE_SKIN || pk == SHREC_PIPE_SKIN_MATFX) bones_add(a);
    else a->bone_first = R.nb;
    atomic2_fill(a);
    R.na++;
    if (R.cur >= 0) R.pass[R.cur].atomic_count++;
}
/* RpPVS state at a 089621B8 call (0894EAF0: world plugin of *08D8D400 at *08D8D404, +0x14 on;
 * 0894EF40: bit *(sector + *08D8D408) of the map *(*08D8D430 + 0xC); 0894EE04 set *08D8D430
 * to the view sector's PVS data, whose +0 is its own index; 0894EEC8 kept the position at
 * 08D8D424..42C). Reads only. */
#define G_PVS_WORLD   0x08D8D400u
#define G_PVS_WOFF    0x08D8D404u
#define G_PVS_SOFF    0x08D8D408u
#define G_PVS_POS     0x08D8D424u
#define G_PVS_VIEW    0x08D8D430u
static void spvs_fill(shrec_spvs *v, uint32_t sector){
    const uint32_t world = w32(G_PVS_WORLD), view = w32(G_PVS_VIEW);
    v->pvs_on = world ? w32(world + w32(G_PVS_WOFF) + 0x14u) : 0u;
    v->pvs_index = sector && w32(G_PVS_SOFF) ? (int32_t)w32(sector + w32(G_PVS_SOFF)) : -1;
    v->view_index = view ? (int32_t)w32(view) : -1;
    v->seen = 0;
    if (view && v->pvs_index >= 0) { const uint32_t map = w32(view + 0xCu); const uint8_t *q = map ? rd(map + ((uint32_t)v->pvs_index >> 3), 1) : NULL; v->seen = q ? (*q >> (v->pvs_index & 7)) & 1u : 0u; }
    for (unsigned k = 0; k < 3; k++) v->view_pos[k] = f32(G_PVS_POS + 4u * k);
}
static void rec_scene_body(uint32_t event, uint32_t a, uint32_t b, uint32_t c, uint32_t ra){
    if (!R.capturing) return;
    ngu_rec_note(R.tag);
    if (event == 4u || event == 5u) {   /* sector geometry of the current pass: 4 before 089621B8, 5 after it (b = drew) */
        if (R.cur >= 0) {
            const shrec_pass *p = &R.pass[R.cur];
            for (uint32_t i = p->sector_first; i < p->sector_first + p->sector_count && i < R.ns; i++)
                if (R.sector[i].sector == a) {
                    if (event == 4u) { R.sector[i].geometry_drawn = 1; spvs_fill(&R.spvs[i], a); }
                    else R.spvs[i].result = b ? SHREC_SPVS_DREW : SHREC_SPVS_SKIPPED;
                    return;
                }
        }
        return;
    }
    const int p = pass_open(event, a, b, c, ra);
    if (event == SHREC_EV_GROUPS && b == 7u && p >= 0) torch_add((uint32_t)p);
}

/* the hooks as installed: the shadow mode times them (PERF F1 collect_ms) */
static void rec_list(uint32_t sort_arg, uint32_t ra){
    if (!R.shadow) { rec_list_body(sort_arg, ra); return; }
    const uint64_t t0 = bench_now_us(); rec_list_body(sort_arg, ra); R.shadow_us += bench_now_us() - t0; R.shadow_calls++;
}
static void rec_object(uint32_t object, uint32_t pipeline, uint32_t node, uint32_t callback, uint32_t ok){
    if (!R.shadow) { rec_object_body(object, pipeline, node, callback, ok); return; }
    const uint64_t t0 = bench_now_us(); rec_object_body(object, pipeline, node, callback, ok); R.shadow_us += bench_now_us() - t0; R.shadow_calls++;
}
static void rec_scene(uint32_t event, uint32_t a, uint32_t b, uint32_t c, uint32_t ra){
    if (!R.shadow) { rec_scene_body(event, a, b, c, ra); return; }
    const uint64_t t0 = bench_now_us(); rec_scene_body(event, a, b, c, ra); R.shadow_us += bench_now_us() - t0; R.shadow_calls++;
}

/* ---- frames ------------------------------------------------------------------------------- */
static void frame_reset(void){
    R.np = R.na = R.nm = R.nb = R.nl = R.ns = R.nt = R.nfx = 0; R.cur = -1; R.trunc = 0;
    if (R.shadow) { R.nknown = 0; R.shadow_us = 0; R.shadow_calls = 0; }   /* E5b: texture rows per frame (no file remembers them) */
    R.ntie = R.nal = R.nan = R.nlist = R.list_calls = R.nsm = R.nlamp = R.ntorch = R.nwl = 0; R.trunc2 = 0;
}
/* the frame's end: frame-level rows (world lights, lamps) and the FRAME row */
static void frame_close(shrec_frame *f){
    /* frame-level: the world's lights (world +60, link at light +52) */
    const uint32_t engine = w32(G_ENGINE), world = w32(engine + 4u);
    if (world) {
        const uint32_t head = world + 60u;
        uint32_t link = w32(head);
        for (unsigned guard = 0; link && link != head && guard < 256u; guard++, link = w32(link)) light_add(link - 52u, 1u, 0u);
    }
    lamps_add();
    memset(f, 0, sizeof *f);
    f->tag = R.tag; f->view = R.view; f->index = R.done; f->ngu_serial = ngu_publication_serial();
    f->passes = R.np; f->atomics = R.na; f->meshes = R.nm; f->bones = R.nb; f->lights = R.nl; f->sectors = R.ns; f->textures = R.nt; f->matfx = R.nfx;
    f->truncated = R.trunc; f->engine_camera = w32(engine); f->engine_world = world;
    bench_player p; bench_player_read(&p);
    f->torch_on = (uint32_t)p.torch_on; f->player_valid = (uint32_t)p.valid;
    f->player[0] = p.x; f->player[1] = p.y; f->player[2] = p.z; f->player[3] = p.fx; f->player[4] = p.fz;
}
static void frame_write(void){
    shrec_frame fr; frame_close(&fr);
    put(SHREC_FRAME, R.tag, &fr, sizeof fr, NULL, 0);
    if (R.np) put(SHREC_PASS, R.tag, R.pass, R.np * (uint32_t)sizeof *R.pass, NULL, 0);
    if (R.na) put(SHREC_ATOMIC, R.tag, R.atom, R.na * (uint32_t)sizeof *R.atom, NULL, 0);
    if (R.nm) put(SHREC_MESH, R.tag, R.mesh, R.nm * (uint32_t)sizeof *R.mesh, NULL, 0);
    if (R.nb) put(SHREC_BONES, R.tag, R.bone, R.nb * 64u, NULL, 0);
    if (R.nl) put(SHREC_LIGHT, R.tag, R.light, R.nl * (uint32_t)sizeof *R.light, NULL, 0);
    if (R.ns) put(SHREC_SECTOR, R.tag, R.sector, R.ns * (uint32_t)sizeof *R.sector, NULL, 0);
    if (R.nt) put(SHREC_TEXTURE, R.tag, R.tex, R.nt * (uint32_t)sizeof *R.tex, NULL, 0);
    if (R.nfx) put(SHREC_MATFX, R.tag, R.fx, R.nfx * (uint32_t)sizeof *R.fx, NULL, 0);
    /* version 2 */
    shrec_frame2 f2; memset(&f2, 0, sizeof f2);
    f2.tag = R.tag; f2.atomics2 = R.na; f2.ties = R.ntie; f2.alights = R.nal; f2.anims = R.nan; f2.lists = R.nlist; f2.globals = R.np;
    f2.sectors2 = R.ns; f2.smeshes = R.nsm; f2.matfx2 = R.nfx; f2.lamps = R.nlamp; f2.torch = R.ntorch; f2.wlist = R.nwl;
    f2.truncated2 = R.trunc2; f2.list_calls = R.list_calls; f2.spvs = R.ns;
    put(SHREC_FRAME2, R.tag, &f2, sizeof f2, NULL, 0);
    if (R.na) put(SHREC_ATOMIC2, R.tag, R.atom2, R.na * (uint32_t)sizeof *R.atom2, NULL, 0);
    if (R.ntie) put(SHREC_TIE, R.tag, R.tie, R.ntie * (uint32_t)sizeof *R.tie, NULL, 0);
    if (R.nal) put(SHREC_ALIGHT, R.tag, R.alight, R.nal * (uint32_t)sizeof *R.alight, NULL, 0);
    if (R.nan) put(SHREC_ANIM, R.tag, R.anim, R.nan * (uint32_t)sizeof *R.anim, NULL, 0);
    if (R.nlist) put(SHREC_LIST, R.tag, R.list, R.nlist * (uint32_t)sizeof *R.list, NULL, 0);
    if (R.np) put(SHREC_GLOBALS, R.tag, R.glob, R.np * (uint32_t)sizeof *R.glob, NULL, 0);
    if (R.ns) put(SHREC_SECTOR2, R.tag, R.sec2, R.ns * (uint32_t)sizeof *R.sec2, NULL, 0);
    if (R.nsm) put(SHREC_SMESH, R.tag, R.smesh, R.nsm * (uint32_t)sizeof *R.smesh, NULL, 0);
    if (R.nfx) put(SHREC_MATFX2, R.tag, R.fx2, R.nfx * (uint32_t)sizeof *R.fx2, NULL, 0);
    if (R.nlamp) put(SHREC_LAMP, R.tag, R.lamp, R.nlamp * (uint32_t)sizeof *R.lamp, NULL, 0);
    if (R.ntorch) put(SHREC_TORCH, R.tag, R.torch, R.ntorch * (uint32_t)sizeof *R.torch, NULL, 0);
    if (R.nwl) put(SHREC_WLIST, R.tag, R.wlist, R.nwl * (uint32_t)sizeof *R.wlist, NULL, 0);
    if (R.ns) put(SHREC_SPVS, R.tag, R.spvs, R.ns * (uint32_t)sizeof *R.spvs, NULL, 0);
    R.v2_ties += R.ntie; R.v2_alights += R.nal; R.v2_anims += R.nan; R.v2_lists += R.nlist; R.v2_smeshes += R.nsm; R.v2_lamps += R.nlamp; R.v2_torch += R.ntorch;
    if (R.trunc2) R.truncated++;
    /* inventory */
    R.frames_total++; R.atomics += R.na; R.meshes += R.nm; R.passes += R.np; R.lights += R.nl; R.sectors += R.ns; R.textures += R.nt;
    R.truncated += R.trunc != 0;
    for (uint32_t i = 0; i < R.na; i++) {
        const uint32_t k = R.atom[i].kind;
        R.pipe[(k & 0xFFu) < 5u ? (k & 0xFFu) : 0u]++;
        R.skinned += (k & 0xFFu) == SHREC_PIPE_SKIN || (k & 0xFFu) == SHREC_PIPE_SKIN_MATFX;
        R.prelit += (k & SHREC_A_PRELIT) != 0; R.lit += (k & SHREC_A_LIT) != 0; R.matfx += (k & SHREC_A_MATFX) != 0;
        R.uvanim += (k & SHREC_A_UVANIM) != 0; R.game_cb += (k & SHREC_A_GAME_CALLBACK) != 0; R.no_entry += (k & SHREC_A_NO_ENTRY) != 0;
    }
}
/* A ready output slot: written when it belongs to this file's session. Never
 * dropped while the session is open (a later slot may use its blobs). */
static void slots_poll(void){
    for (;;) {
        sho_rec_n2_slot *best = NULL;
        for (unsigned i = 0; i < SHO_REC_N2_SLOTS; i++) {
            sho_rec_n2_slot *s = &sho_rec_n2_slot_v[i];
            if (atomic_load_explicit(&s->state, memory_order_acquire) != SHO_REC_N2_READY) continue;
            if (!best || s->seq < best->seq) best = s;
        }
        if (!best) return;
        if (R.open && best->session == R.session) {
            const shrec_output o = { best->tag, best->frame, best->seq, best->used, best->records, best->draws, best->overflow, best->blobs_new, best->blob_bytes,
                                     atomic_load_explicit(&sho_rec_n2_missed, memory_order_relaxed) - R.missed0 };
            /* rec1: the chunk head and the row through the ring, the slot's bytes
             * straight from the slot by the writer, which frees the slot after */
            const uint32_t pad = (4u - (best->used & 3u)) & 3u;
            const shrec_chunk c = { SHREC_OUTPUT, (uint32_t)sizeof o + best->used + pad, best->tag };
            static const uint8_t zero[4];
            if (!R.failed && rio_write(RIO_F1, &c, sizeof c, &o, sizeof o)) {
                atomic_store_explicit(&best->state, SLOT_WRITING, memory_order_release);
                if (!rio_write_external(RIO_F1, best->bytes, best->used, &best->state, SHO_REC_N2_FREE) || (pad && !rio_write(RIO_F1, zero, pad, NULL, 0))) R.failed = 1;
                R.bytes += sizeof c + c.bytes;
            } else {
                R.failed = 1;
                atomic_store_explicit(&best->state, SHO_REC_N2_FREE, memory_order_release);
            }
            if (best->tag >= R.tag_lo && best->tag <= R.tag_hi && best->tag - R.tag_lo < 64u) R.got |= 1ull << (best->tag - R.tag_lo);
            R.outputs++; R.n2_bytes += best->used; R.blobs += best->blobs_new; R.blob_bytes += best->blob_bytes;
            R.out_records += best->records; R.out_draws += best->draws; R.out_targets += best->targets; R.out_2d += best->through_draws;
            R.out_smap += best->smap_draws; R.out_probes += best->probes; R.out_overflow += best->overflow; R.otexfmt |= best->texfmt_mask;
            for (uint32_t i = 0; i < best->nvtype && i < SHO_REC_INV; i++) sho_rec_inv_add(R.ovt, &R.onvt, best->vtype[i]);
            for (uint32_t i = 0; i < best->nblend && i < SHO_REC_INV; i++) sho_rec_inv_add(R.obl, &R.onbl, best->blend[i]);
            continue;   /* the writer frees it */
        }
        atomic_store_explicit(&best->state, SHO_REC_N2_FREE, memory_order_release);
    }
}
static int slots_busy(void){
    for (unsigned i = 0; i < SHO_REC_N2_SLOTS; i++) {
        const sho_rec_n2_slot *s = &sho_rec_n2_slot_v[i];
        const uint32_t st = atomic_load_explicit(&s->state, memory_order_acquire);
        if (st != SHO_REC_N2_FREE && s->session == R.session) return 1;
    }
    return 0;
}
static void hooks(int on){
    sho_rec_object_hook = on ? rec_object : NULL;
    sho_rec_scene_hook = on ? rec_scene : NULL;
    sho_rec_list_hook = on ? rec_list : NULL;
    R.capturing = on;
}

/* ---- the executor's calls (bench/sho_bench_io.h) --------------------------------------- */
/* rec1: the session tables and the two output slots come from the recorders'
 * memory block outside the heap (sho_rec_io.c), made once and kept for the run
 * (bench7d/bench9d: these MBs in the heap left no memory for the movies). */
#define REC_BUFS 23u
static const size_t rec_sizes[REC_BUFS] = { R_PASSES * sizeof(shrec_pass), R_ATOMICS * sizeof(shrec_atomic), R_MESHES * sizeof(shrec_mesh), R_BONES * 64u,
                                     R_LIGHTS * sizeof(shrec_light), R_SECTORS * sizeof(shrec_sector), R_TEXTURES * sizeof(shrec_texture),
                                     R_MATFX * sizeof(shrec_matfx), R_KNOWN * 8u,
                                     /* version 2 */
                                     R_ATOMICS * sizeof(shrec_atomic2), R_TIES * sizeof(shrec_tie), R_ALIGHTS * sizeof(shrec_alight),
                                     R_ANIMS * sizeof(shrec_anim), R_LISTS * sizeof(shrec_list), R_PASSES * sizeof(shrec_globals),
                                     R_SECTORS * sizeof(shrec_sector2), R_SMESHES * sizeof(shrec_smesh), R_MATFX * sizeof(shrec_matfx2),
                                     R_LAMPS * sizeof(shrec_lamp), R_TORCH * sizeof(shrec_torch), R_WLIST * sizeof(shrec_wlist), 16u,
                                     R_SECTORS * sizeof(shrec_spvs) };
uint32_t sho_rec_f1_need(void){
    size_t n = SHO_REC_N2_SLOTS * (size_t)SHO_REC_N2_CAP + 16u * 16u;
    for (unsigned i = 0; i < REC_BUFS; i++) n += rec_sizes[i];
    return (uint32_t)n;
}
int bench_rec_memory(void);   /* sho_rec_sim.c: the block (F1 + F2-F4 tables) */
static void *rec_alloc(void **p, size_t n){ if (!*p) *p = rio_alloc((uint32_t)n); return *p; }
static void *rec_keep[REC_BUFS];
static int rec_oom;   /* the last session_open failed for memory: bench_rec_begin returns -2 */
static int session_open(const char *file){
    char dir[256], path[320];
    snprintf(dir, sizeof dir, "%s/rec", bench_out_dir());
    sceIoMkdir(dir, 0777);
    snprintf(path, sizeof path, "%s/%s.shrec", dir, file);
    memset(&R, 0, sizeof R);
    snprintf(R.name, sizeof R.name, "%s", file);
    void **bufs = rec_keep; rec_oom = 0;
    int ok = bench_rec_memory() == 1;
    for (unsigned i = 0; ok && i < REC_BUFS; i++) ok &= rec_alloc(&bufs[i], rec_sizes[i]) != NULL;
    for (unsigned i = 0; ok && i < SHO_REC_N2_SLOTS; i++) {   /* the output slots: once, kept for the run */
        sho_rec_n2_slot *s = &sho_rec_n2_slot_v[i];
        if (!s->bytes && atomic_load_explicit(&s->state, memory_order_acquire) == SHO_REC_N2_FREE) {
            s->bytes = rio_alloc(SHO_REC_N2_CAP); s->cap = s->bytes ? SHO_REC_N2_CAP : 0u;
        }
        ok &= s->bytes != NULL;
    }
    if (!ok) {
        char line[400]; snprintf(line, sizeof line, "BENCH REC open_failed file=%s memory=%d", path, ok); bench_log_line(line);
        memset(&R, 0, sizeof R); rec_oom = 1; return 0;
    }
    rio_open(RIO_F1, path);
    { char line[400]; snprintf(line, sizeof line, "BENCH REC open file=%s", path); bench_log_line(line); }
    R.pass = bufs[0]; R.atom = bufs[1]; R.mesh = bufs[2]; R.bone = bufs[3]; R.light = bufs[4]; R.sector = bufs[5]; R.tex = bufs[6]; R.fx = bufs[7]; R.known = bufs[8];
    R.atom2 = bufs[9]; R.tie = bufs[10]; R.alight = bufs[11]; R.anim = bufs[12]; R.list = bufs[13]; R.glob = bufs[14];
    R.sec2 = bufs[15]; R.smesh = bufs[16]; R.fx2 = bufs[17]; R.lamp = bufs[18]; R.torch = bufs[19]; R.wlist = bufs[20]; R.spvs = bufs[22];
    R.open = 1; R.session = ++rec_next_session; R.cur = -1;
    R.missed0 = atomic_load_explicit(&sho_rec_n2_missed, memory_order_relaxed);
    shrec_header h; memset(&h, 0, sizeof h);
    h.magic = SHREC_MAGIC; h.version = SHREC_VERSION; h.header_bytes = sizeof h; h.endian = 0x01020304u;
    snprintf(h.name, sizeof h.name, "%s", file);
    if (!rio_write(RIO_F1, &h, sizeof h, NULL, 0)) R.failed = 1;
    R.bytes = sizeof h;
    shrec_session s; memset(&s, 0, sizeof s);
    s.session = R.session; s.ngu_serial = ngu_publication_serial();
    snprintf(s.build, sizeof s.build, "%s", "SHO_BENCH_REC");
    put(SHREC_SESSION, 0, &s, sizeof s, NULL, 0);
    return 1;
}
int bench_rec_begin(const char *file, const char *view, unsigned frames){
    if (!file || !*file || !frames || frames > R_FRAMES) return 0;
    if (R.open && (R.capturing || R.waiting)) return 0;
    if (R.open && strcmp(R.name, file)) { char tmp[8]; bench_rec_end(tmp, sizeof tmp); }
    if (!R.open && !session_open(file)) return rec_oom ? -2 : 0;
    if (R.failed) return 0;
    slots_poll();
    shrec_view v; memset(&v, 0, sizeof v);
    v.view = R.view = R.views++; v.frames = frames;
    snprintf(v.label, sizeof v.label, "%s", view ? view : "");
    bench_player p; bench_player_read(&p);
    v.player[0] = p.x; v.player[1] = p.y; v.player[2] = p.z; v.player[3] = p.fx; v.player[4] = p.fz;
    v.player_valid = (uint32_t)p.valid; v.torch_on = (uint32_t)p.torch_on;
    put(SHREC_VIEW, 0, &v, sizeof v, NULL, 0);
    R.frames = frames; R.done = 0; R.got = 0; R.wait = R.drain = 0;
    R.tag_lo = rec_next_tag + 1u; R.tag_hi = R.tag_lo + frames - 1u; rec_next_tag = R.tag_hi;
    R.tag = R.tag_lo;
    frame_reset();
    sho_rec_n2_arm(R.session, R.tag_lo, R.tag_hi);
    R.waiting = 1;
    hooks(1);
    return 1;
}
int bench_rec_frame(void){
    if (!R.open || !R.waiting) return R.failed ? -1 : 1;
    if (R.capturing) {   /* the frame that just ended had this tag */
        frame_write();
        R.done++;
        if (R.done < R.frames) { R.tag++; frame_reset(); }
        else hooks(0);
    }
    slots_poll();
    if (R.failed) { hooks(0); sho_rec_n2_arm(R.session, 0, 0); R.waiting = 0; return -1; }
    if (R.capturing) return 0;
    const uint64_t all = R.frames >= 64u ? ~0ull : (1ull << R.frames) - 1u;
    if ((R.got & all) != all && ++R.wait < R_WAIT_FRAMES) return 0;
    sho_rec_n2_arm(R.session, 0, 0);   /* no new captures; one being filled still comes */
    if (slots_busy() && ++R.drain < R_DRAIN_FRAMES) return 0;
    for (uint32_t i = 0; i < R.frames; i++) if (!(R.got >> i & 1u)) {
        const shrec_missing m = { R.tag_lo + i, 1u };
        put(SHREC_MISSING, R.tag_lo + i, &m, sizeof m, NULL, 0);
        R.missing++;
    }
    if (rio_failed(RIO_F1)) R.failed = 1;
    R.waiting = 0;
    return R.failed ? -1 : 1;
}
static void hexlist(char *out, size_t n, const uint32_t *v, uint32_t count){
    size_t o = 0; out[0] = 0;
    for (uint32_t i = 0; i < count && o + 12 < n; i++) o += (size_t)snprintf(out + o, n - o, "%s%X", i ? "," : "", (unsigned)v[i]);
    if (!count) snprintf(out, n, "-");
}
void bench_rec_end(char *line, int n){
    if (line && n > 0) line[0] = 0;
    if (!R.open) return;
    hooks(0);
    sho_rec_n2_arm(R.session, 0, 0);
    slots_poll();
    char vt[400], fmt[200], ovt[400], obl[400];
    hexlist(vt, sizeof vt, R.vt, R.nvt); hexlist(fmt, sizeof fmt, R.fmt, R.nfmt); hexlist(ovt, sizeof ovt, R.ovt, R.onvt);
    {   size_t o = 0; obl[0] = 0;
        for (uint32_t i = 0; i < R.onbl && o + 16 < sizeof obl; i++)
            o += R.obl[i] == 0xFFFFFFFFu ? (size_t)snprintf(obl + o, sizeof obl - o, "%soff", i ? "," : "")
                                         : (size_t)snprintf(obl + o, sizeof obl - o, "%s%u:%u:%u", i ? "," : "", (unsigned)(R.obl[i] >> 16), (unsigned)(R.obl[i] >> 8 & 0xFF), (unsigned)(R.obl[i] & 0xFF));
        if (!R.onbl) snprintf(obl, sizeof obl, "-"); }
    char text[2048];
    const unsigned fr = R.frames_total ? R.frames_total : 1u;
    int t = snprintf(text, sizeof text,
             "file=%s.shrec views=%u frames=%u outputs=%u missing=%u atomics=%u per_frame=%u meshes=%u skinned=%u "
             "pipelines=default:%u,skin:%u,skin_matfx:%u,allinone:%u,other:%u prelit=%u lit=%u matfx=%u uvanim=%u game_cb=%u no_entry=%u "
             "passes=%u per_frame=%u sectors=%u lights=%u textures=%u vtypes=%s texfmt=%s out_records=%u out_draws=%u out_vtypes=%s "
             "blends=%s out_texfmt=%X targets=%u out_2d=%u smap=%u probes=%u n2_bytes=%llu blobs=%u blob_bytes=%llu overflow=%u truncated=%u "
             "v2 ties=%u alights=%u anims=%u list=%u smeshes=%u lamps=%u torch=%u morph=%u",
             R.name, R.views, R.frames_total, R.outputs, R.missing, R.atomics, R.atomics / fr, R.meshes, R.skinned,
             R.pipe[SHREC_PIPE_DEFAULT], R.pipe[SHREC_PIPE_SKIN], R.pipe[SHREC_PIPE_SKIN_MATFX], R.pipe[SHREC_PIPE_ALLINONE], R.pipe[SHREC_PIPE_OTHER],
             R.prelit, R.lit, R.matfx, R.uvanim, R.game_cb, R.no_entry, R.passes, R.passes / fr, R.sectors, R.lights, R.textures,
             vt, fmt, R.out_records, R.out_draws, ovt, obl, (unsigned)R.otexfmt, R.out_targets, R.out_2d, R.out_smap, R.out_probes,
             (unsigned long long)R.n2_bytes, R.blobs, (unsigned long long)R.blob_bytes, R.out_overflow, R.truncated,
             R.v2_ties, R.v2_alights, R.v2_anims, R.v2_lists, R.v2_smeshes, R.v2_lamps, R.v2_torch, R.v2_morph);
    if (t < 0) t = 0;
    if ((size_t)t >= sizeof text) t = (int)sizeof text - 1;
    const shrec_end e = { R.views, R.frames_total, R.outputs, R.missing, (uint32_t)t };
    put(SHREC_END, 0, &e, sizeof e, text, (uint32_t)t);
    rio_close(RIO_F1);
    if (rio_failed(RIO_F1)) R.failed = 1;
    if (line && n > 0) snprintf(line, (size_t)n, "%s bytes=%llu failed=%d", text, (unsigned long long)R.bytes, R.failed);
    memset(&R, 0, sizeof R);   /* the tables stay allocated (rec_keep) for the next file */
}

/* ---- E5b: the collectors for the F1 shadow mode (bench/sho_rec_shadow.h) ------------------ */
uint32_t sho_rec_shadow_set_bytes(void){
    size_t n = 0;
    for (unsigned i = 0; i < REC_BUFS; i++) n += (rec_sizes[i] + 15u) & ~(size_t)15u;
    return (uint32_t)n;
}
int sho_rec_shadow_begin(void *set){
    if (R.open || R.capturing || !set) return 0;   /* a recording session owns the hooks */
    uint8_t *b = (uint8_t *)set; void *bufs[REC_BUFS];
    for (unsigned i = 0; i < REC_BUFS; i++) { bufs[i] = b; b += (rec_sizes[i] + 15u) & ~(size_t)15u; }
    memset(&R, 0, sizeof R);
    R.pass = bufs[0]; R.atom = bufs[1]; R.mesh = bufs[2]; R.bone = bufs[3]; R.light = bufs[4]; R.sector = bufs[5]; R.tex = bufs[6]; R.fx = bufs[7]; R.known = bufs[8];
    R.atom2 = bufs[9]; R.tie = bufs[10]; R.alight = bufs[11]; R.anim = bufs[12]; R.list = bufs[13]; R.glob = bufs[14];
    R.sec2 = bufs[15]; R.smesh = bufs[16]; R.fx2 = bufs[17]; R.lamp = bufs[18]; R.torch = bufs[19]; R.wlist = bufs[20]; R.spvs = bufs[22];
    R.shadow = 1; R.cur = -1; R.tag = 0;
    frame_reset();
    hooks(1);
    return 1;
}
int sho_rec_shadow_end(sho_rec_shadow_view *v){
    if (!R.shadow || !R.capturing) return 0;
    hooks(0);
    const uint64_t t0 = bench_now_us();
    frame_close(&v->frame);
    R.shadow_us += bench_now_us() - t0;
    v->pass = R.pass; v->npass = R.np; v->atomic = R.atom; v->natomic = R.na; v->mesh = R.mesh; v->nmesh = R.nm;
    v->bones = (const float (*)[16])R.bone; v->nbones = R.nb; v->light = R.light; v->nlight = R.nl; v->sector = R.sector; v->nsector = R.ns;
    v->texture = R.tex; v->ntexture = R.nt; v->matfx = R.fx; v->nmatfx = R.nfx;
    v->atomic2 = R.atom2; v->alight = R.alight; v->nalight = R.nal; v->globals = R.glob; v->sector2 = R.sec2; v->smesh = R.smesh; v->nsmesh = R.nsm;
    v->matfx2 = R.fx2; v->spvs = R.spvs; v->list = R.list; v->nlist = R.nlist;
    v->truncated = R.trunc; v->truncated2 = R.trunc2; v->collect_us = R.shadow_us; v->hook_calls = R.shadow_calls;
    R.shadow = 0;
    return 1;
}
