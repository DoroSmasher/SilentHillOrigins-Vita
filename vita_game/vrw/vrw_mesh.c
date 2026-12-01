/* The Vita RenderWare driver: models and world sectors (N2 step 4, part 1). Rules: VRW_RULES_RU.md.
 *
 * A mesh of a model or a world sector comes from the game's loaded geometry: its vertices
 * and indices in the layout the game's file stores them (a vertex format word: which
 * attributes, in which number format; attributes in a fixed order, each aligned to its own
 * size, the vertex to the largest). The first time a mesh is drawn, its vertices are turned
 * into the driver's vertex (position, texture u v, colour) and its indices into 16-bit
 * indices, in the driver's own GPU memory; later draws use that copy. A copy is found again
 * by the mesh's keys (the game's data addresses as names, never dereferenced) and checked
 * against a hash of its data (vertices and indices: see hash_of); a copy not drawn for 8 frames is freed
 * when room is needed. A copy whose data changed is replaced by a new one in other memory; the
 * old copy's memory waits 4 shown frames (draws of this frame and the GPU's frames in flight
 * still read it) before it is used again.
 *
 * Supported now (others are counted and not drawn): float positions, texture coordinates
 * float / u8 / u16, colours 8888 / 565 / 5551 / 4444, normals s8 / s16 / float (kept for
 * lighting: s8 / 127, s16 / 32767, the format's meaning),
 * no morph targets; triangle lists, strips and fans. A skinned mesh (bones given) keeps its
 * weights (u8: value / 128, u16: / 32768, float as is: the format's meaning), up to 8: the
 * vertex is moved by its bones on the GPU.
 *
 * Drawing: the frame's 3D camera (vrw_frame.c) gives the view and projection; the mesh's
 * world matrix (a model's frame) or none (a world sector). A draw is a command in the same
 * frame list as the 2D draws (vrw_draw.c), so the game's order is kept. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"

/* the vertex format word of the game's geometry files: fields and their number formats */
enum { TC_SHIFT = 0, COL_SHIFT = 2, NRM_SHIFT = 5, POS_SHIFT = 7, WT_SHIFT = 9, IDX_SHIFT = 11, WTC_SHIFT = 14, MORPH_SHIFT = 18 };
typedef struct { uint32_t stride, wt_off, tc_off, col_off, nrm_off, pos_off; uint8_t tc, col, nrm, pos, wt, idx, weights, ok; } layout;

static uint32_t align_to(uint32_t v, uint32_t a){ return a > 1u ? (v + a - 1u) & ~(a - 1u) : v; }
static layout layout_of(uint32_t vt){
    layout L; memset(&L, 0, sizeof L);
    L.tc = vt >> TC_SHIFT & 3u; L.col = vt >> COL_SHIFT & 7u; L.nrm = vt >> NRM_SHIFT & 3u; L.pos = vt >> POS_SHIFT & 3u;
    L.wt = vt >> WT_SHIFT & 3u; L.idx = vt >> IDX_SHIFT & 3u; L.weights = (uint8_t)((vt >> WTC_SHIFT & 7u) + 1u);
    uint32_t off = 0, big = 1;
    if (L.wt) { static const uint8_t s[4] = { 0, 1, 2, 4 }; off = align_to(off, s[L.wt]); L.wt_off = off; off += s[L.wt] * L.weights; if (s[L.wt] > big) big = s[L.wt]; }
    if (L.tc) { static const uint8_t s[4] = { 0, 1, 2, 4 }; off = align_to(off, s[L.tc]); L.tc_off = off; off += 2u * s[L.tc]; if (s[L.tc] > big) big = s[L.tc]; }
    if (L.col) { const uint32_t s = L.col == 7u ? 4u : 2u; if (L.col < 4u) return L; off = align_to(off, s); L.col_off = off; off += s; if (s > big) big = s; }
    if (L.nrm) { static const uint8_t s[4] = { 0, 1, 2, 4 }; off = align_to(off, s[L.nrm]); L.nrm_off = off; off += 3u * s[L.nrm]; if (s[L.nrm] > big) big = s[L.nrm]; }
    if (!L.pos) return L;
    { static const uint8_t s[4] = { 0, 1, 2, 4 }; off = align_to(off, s[L.pos]); L.pos_off = off; off += 3u * s[L.pos]; if (s[L.pos] > big) big = s[L.pos]; }
    L.stride = align_to(off, big);
    L.ok = L.pos == 3u && !(vt >> MORPH_SHIFT & 7u)   /* float positions, one morph target */
           && L.idx != 3u && !(vt >> 23 & 1u);          /* no reserved index format, not screen coordinates */
    return L;
}

uint32_t vrw_mesh_vertex_stride(uint32_t vtype){ return layout_of(vtype).stride; }
uint32_t vrw_mesh_index_bytes(uint32_t vtype){ const uint32_t i = vtype >> IDX_SHIFT & 3u; return i == 1u ? 1u : i == 2u ? 2u : 0u; }
uint32_t vrw_mesh_vertex_count(uint32_t vtype, const uint8_t *indices, uint32_t count){
    const uint32_t ib = vrw_mesh_index_bytes(vtype);
    if (!ib) return count;
    if (!indices) return 0;
    uint32_t top = 0;
    for (uint32_t k = 0; k < count; k++) { const uint32_t v = ib == 1u ? indices[k] : (uint32_t)indices[2u * k] | (uint32_t)indices[2u * k + 1u] << 8; if (v > top) top = v; }
    return count ? top + 1u : 0u;
}

/* ---- the driver's copies, in one GPU-readable pool (first fit, 256-byte units) ---- */
/* vrw22b: 24 MB (was 40): the most a run held was 12 MB (vrw15), usually 1-4 MB; vrw22 with 1 MB more
 * of its own memory had no room for 40 (VRW MESH pool failed: no model drawn at all) */
#define POOL_BYTES (12u << 20)   /* vrw196: 16 -> 12 MB (vrw195: the 512x512 flashlight shadow target found CDRAM full); vrw195: 24 -> 16 MB (peak live 5.4 MB over 62 logs, 12 MB in vrw15) to fit in CDRAM */
#define SPANS 4096u
#define ENTRIES 8192u
static uint8_t *pool; static int pool_failed;
static struct { uint32_t off, size; } spans[SPANS]; static unsigned nspans;
typedef struct {
    vrw_id key, index_key; uint32_t vtype, count, nverts, hash, off, bytes, nidx; uint64_t used;
    uint32_t built_serial;   /* vrw20: the changed-entry serial when the copy was made */
    uint8_t live, min_alpha, skinned;   /* skinned: 1 bones given, 2 an indexed skin (vrw32) */
    uint8_t wslots;          /* vrw193, bones given: the weight slots in use (1 + the last slot any vertex weighs non-zero; at least 1) */
    uint16_t ngroups;        /* vrw32, an indexed skin: its pieces (skin_group) after the indices */
    uint32_t vcopy;          /* vrw32, an indexed skin: the vertices of the copy (a vertex once per piece) */
    float bs[4];             /* A3: the copy's bounding sphere in model space (centre, radius); radius < 0: none (skinned) */
} entry;
/* vrw32: a piece of an indexed skin's copy: triangles (a list) whose vertices use at most 8
 * bones; the copy's weight k belongs to the palette's bone[k] */
#define SKIN_GROUPS 128u
typedef struct { uint32_t first, count; uint16_t bone[8]; uint8_t nb; } skin_group;
static entry E[ENTRIES];
static struct { uint64_t mesh_matrix, matfx, skinned, refused_skin, draws, meshes, built, reused, refused_format, refused_prim, refused_pool, refused_table, evicted, bad_data, no_camera,
                off_target, overflow, verts, built_bytes, replaced, retire_full, lost_spans, lost_bytes, hashed_bytes, skipped, bad_bones, no_texture, many_bones, lit_no_lights,
                notified, missed, verified,
                skin_ix, skin_ix_draws, skin_ix_groups, skin_ix_built, skin_ix_clipped, skin_ix_bad, skin_ix_big,
                uv_draws, env_draws, env_no_frame; } C;
/* diagnostic (vrw18): draws blended only because of the material colour's alpha (vertices and
 * texture opaque), by that alpha value; unlit and lit counted apart */
static uint32_t mat_alpha[2][256];
/* the memory of replaced copies, free again once the frame that last drew them is done */
#define RETIRE 4096u
static struct { uint32_t off, size; uint64_t frame; } retired[RETIRE]; static unsigned nretired;

static int pool_init(void){
    if (pool || pool_failed) return pool != NULL;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_meshes", POOL_BYTES, VRWB_MEM_GPU_READ) || !m.base) {   /* the backend logs why */
        fprintf(stderr, "VRW MESH pool failed\n");
        pool_failed = 1; return 0;
    }
    pool = m.base; spans[0].off = 0; spans[0].size = POOL_BYTES; nspans = 1;
    fprintf(stderr, "VRW MESH pool %u MB\n", POOL_BYTES >> 20);
    return 1;
}
static void pool_put(uint32_t off, uint32_t size){
    unsigned i = 0; while (i < nspans && spans[i].off < off) i++;
    if (i > 0 && spans[i - 1].off + spans[i - 1].size == off) {
        spans[i - 1].size += size;
        if (i < nspans && spans[i - 1].off + spans[i - 1].size == spans[i].off) { spans[i - 1].size += spans[i].size; memmove(spans + i, spans + i + 1, (nspans - i - 1) * sizeof *spans); nspans--; }
    } else if (i < nspans && off + size == spans[i].off) { spans[i].off = off; spans[i].size += size; }
    else if (nspans < SPANS) { memmove(spans + i + 1, spans + i, (nspans - i) * sizeof *spans); spans[i].off = off; spans[i].size = size; nspans++; }
    else { C.lost_spans++; C.lost_bytes += size; }   /* no room to note the span: counted, not usable again */
}
static void retire_sweep(void){
    const uint64_t now = vrw_frames_shown(); unsigned j = 0;
    for (unsigned i = 0; i < nretired; i++) { if (retired[i].frame + 4u <= now) pool_put(retired[i].off, retired[i].size); else retired[j++] = retired[i]; }
    nretired = j;
}
static int retire(uint32_t off, uint32_t size){
    if (nretired >= RETIRE) retire_sweep();
    if (nretired >= RETIRE) { C.retire_full++; return 0; }
    retired[nretired].off = off; retired[nretired].size = size; retired[nretired].frame = vrw_frames_shown(); nretired++;
    return 1;
}
static uint32_t mpk_used, mpk_peak;   /* vrw232 (diagnostic): the mesh pool in use (all spans not free), the most since the last report */
void vrw_mesh_pool_peak(uint32_t out[3]){ out[0] = mpk_used; out[1] = mpk_peak; out[2] = POOL_BYTES; mpk_peak = mpk_used; }
static int64_t pool_take(uint32_t bytes){
    bytes = (bytes + 255u) & ~255u;
    for (unsigned i = 0; i < nspans; i++) if (spans[i].size >= bytes) {
        const uint32_t off = spans[i].off;
        spans[i].off += bytes; spans[i].size -= bytes;
        if (!spans[i].size) { memmove(spans + i, spans + i + 1, (nspans - i - 1) * sizeof *spans); nspans--; }
        { uint32_t fr = 0; for (unsigned j = 0; j < nspans; j++) fr += spans[j].size; mpk_used = POOL_BYTES - fr; if (mpk_used > mpk_peak) mpk_peak = mpk_used; }   /* vrw232 */
        return off;
    }
    return -1;
}
/* room: copies not drawn for 8 frames go (the GPU is at most 2 frames behind) */
static void evict_old(void){
    const uint64_t now = vrw_frames_shown();
    for (unsigned k = 0; k < ENTRIES; k++) if (E[k].live && E[k].used + 8u <= now) { pool_put(E[k].off, (E[k].bytes + 255u) & ~255u); E[k].live = 0; C.evicted++; }
}

/* a hash of the data: all bytes up to 1 KB; a larger array by its first and last 256 bytes and
 * 32 pieces of 16 bytes spread evenly over the rest (vrw16 hashed every byte: 0.74 MB a frame
 * cost ~8 ms on the game thread, for 3481 changed copies in a whole session). A change that
 * touches none of these bytes is not seen: the exact answer is the game telling the driver it
 * rebuilt the mesh (planned boundary, not yet). */
static uint32_t hash_range(uint32_t h, const uint8_t *p, uint32_t n){
    uint32_t k = 0;
    C.hashed_bytes += n;
    for (; k + 4u <= n; k += 4u) { uint32_t w; memcpy(&w, p + k, 4); h = (h ^ w) * 0x9E3779B1u; h ^= h >> 15; }
    for (; k < n; k++) h = (h ^ p[k]) * 16777619u;
    return h;
}
static uint32_t hash_of(const uint8_t *p, uint32_t n){
    uint32_t h = 2166136261u ^ n;
    if (n <= 1024u) return hash_range(h, p, n);
    h = hash_range(h, p, 256u);
    h = hash_range(h, p + n - 256u, 256u);
    const uint32_t span = n - 512u - 16u;
    for (uint32_t i = 0; i < 32u; i++) h = hash_range(h, p + 256u + (uint32_t)((uint64_t)span * i / 31u), 16u);
    return h;
}
static uint32_t hash_mesh(const vrw_mesh *m, const layout *L){
    return hash_of(m->vertices, m->nverts * L->stride) ^ (m->indices ? hash_of(m->indices, m->count * vrw_mesh_index_bytes(m->vtype)) * 31u : 0u);
}
/* vrw20: the entries RenderWare rewrote lately, each with the serial of its last report; a copy
 * made before that serial is stale. The game draws an entry in the same pipeline step that
 * builds or refreshes it, so a report older than 4 frames has been seen and its slot is free. */
enum { DIRTY = 64u };
/* split: prev = the entry's report before its last one (the builder, drawing a frame whose snapshot was taken before the
 * last report, compares with the newest report it may know of: dirty_serial's cap) */
static struct { vrw_id entry; uint32_t serial, prev; uint64_t frame; } dirty[DIRTY];
static uint32_t dirty_now, dirty_live;
/* split (vrw_internal.h): the copies, the dirty reports, vrw_own.c's and vrw_veg.c's state are both producers': one lock */
static int mesh_lock;
static uint64_t dirty_notes, dirty_full;
/* vrw72: a filter of the entries dirty[] holds (one bit of 1024 each, by a hash): an entry whose bit
 * is clear has no slot, so a draw skips the 64-slot scan (slots are never emptied: once a report came,
 * every draw scanned them all). Remade when a slot gets another entry; a set bit may be another's. */
#define DIRTY_BITS 1024u
static uint32_t dirty_filter[DIRTY_BITS / 32u];
static unsigned dirty_bit(vrw_id entry){ return (entry * 2654435761u) >> 22; }   /* 0..1023 */
static void dirty_filter_make(void){
    memset(dirty_filter, 0, sizeof dirty_filter);
    for (unsigned i = 0; i < DIRTY; i++) if (dirty[i].serial) { const unsigned k = dirty_bit(dirty[i].entry); dirty_filter[k >> 5] |= 1u << (k & 31u); }
}
static void entry_changed(vrw_id entry);
void vrw_mesh_entry_changed(vrw_id entry){ VQ_SYNC(); const int tl_ = vrw_lock_take(&mesh_lock); entry_changed(entry); vrw_lock_give(&mesh_lock, tl_); }
static void entry_changed(vrw_id entry){
    const uint64_t now = vrw_frames_shown();
    unsigned free_slot = DIRTY, oldest = 0;
    dirty_notes++;
    for (unsigned i = 0; i < DIRTY; i++) {
        if (dirty[i].entry == entry && dirty[i].serial) { dirty[i].prev = dirty[i].serial; dirty[i].serial = ++dirty_now; dirty[i].frame = now; return; }
        if (!dirty[i].serial || dirty[i].frame + 4u <= now) { if (free_slot == DIRTY) free_slot = i; }
        else if (dirty[i].frame < dirty[oldest].frame) oldest = i;
    }
    if (free_slot == DIRTY) { free_slot = oldest; dirty_full++; }   /* reports of 64 entries within 4 frames: the oldest goes */
    if (!dirty[free_slot].serial) dirty_live++;
    dirty[free_slot].entry = entry; dirty[free_slot].serial = ++dirty_now; dirty[free_slot].prev = 0; dirty[free_slot].frame = now;
    dirty_filter_make();   /* vrw72: the slot may have held another entry */
}
/* the entry's newest report at or below cap (split: the builder's frame's; the game thread: all, ~0). A report newer than
 * the frame being drawn is the data of a later frame: the builder keeps the copy it has (that frame's own draws rebuild) */
static uint32_t dirty_serial(vrw_id entry, uint32_t cap){
    if (!dirty_live || !entry) return 0;
    { const unsigned k = dirty_bit(entry); if (!(dirty_filter[k >> 5] >> (k & 31u) & 1u)) return 0; }   /* vrw72: no slot holds it */
    for (unsigned i = 0; i < DIRTY; i++) if (dirty[i].serial && dirty[i].entry == entry)
        return dirty[i].serial <= cap ? dirty[i].serial : dirty[i].prev <= cap ? dirty[i].prev : 0u;
    return 0;
}
static unsigned slot_of(vrw_id key, vrw_id ikey, uint32_t vtype, uint32_t count){ return ((key >> 4) * 2654435761u ^ (ikey >> 4) * 40503u ^ vtype ^ count * 97u) & (ENTRIES - 1u); }

static uint8_t x5(uint32_t v){ return (uint8_t)(v << 3 | v >> 2); }
static uint8_t x6(uint32_t v){ return (uint8_t)(v << 2 | v >> 4); }
static uint8_t x4(uint32_t v){ return (uint8_t)(v << 4 | v); }
static float rdf(const uint8_t *p){ float f; memcpy(&f, p, 4); return f; }

static uint8_t convert(const layout *L, const uint8_t *v, vrw_mvtx *o0);
/* the copy of a mesh: vertices in the driver's layout, then 16-bit indices */
static entry *build(const vrw_mesh *m, const layout *L, entry *e, uint32_t hash){
    const uint32_t ib = vrw_mesh_index_bytes(m->vtype), skin = m->nbones != 0u;
    const uint32_t vsize = skin ? (uint32_t)sizeof(vrw_msvtx) : (uint32_t)sizeof(vrw_mvtx);
    const uint32_t vbytes = m->nverts * vsize, ibytes = m->count * 2u, bytes = vbytes + ibytes;
    int64_t off = pool_take(bytes);
    if (off < 0) { retire_sweep(); evict_old(); off = pool_take(bytes); }
    if (off < 0) { C.refused_pool++; return NULL; }
    uint8_t min_alpha = 255;
    unsigned wslots = 1;   /* vrw193 */
    for (uint32_t k = 0; k < m->nverts; k++) {
        const uint8_t *v = m->vertices + k * L->stride;
        vrw_mvtx *o0 = (vrw_mvtx *)(pool + off + k * vsize);   /* this vertex in either layout (same leading fields) */
        if (skin) {
            vrw_msvtx *sv = (vrw_msvtx *)o0;
            for (unsigned j = 0; j < 8u; j++) {
                float w = 0.0f;
                if (j < L->weights) {
                    if (L->wt == 1u) w = v[L->wt_off + j] / 128.0f;
                    else if (L->wt == 2u) { uint16_t q; memcpy(&q, v + L->wt_off + 2u * j, 2); w = q / 32768.0f; }
                    else if (L->wt == 3u) w = rdf(v + L->wt_off + 4u * j);
                }
                sv->w[j] = w;
                if (!(w == 0.0f) && j + 1u > wslots) wslots = j + 1u;   /* (a NaN weight counts as used) */
            }
        }
        const uint8_t a = convert(L, v, o0);
        if (a < min_alpha) min_alpha = a;
    }
    uint16_t *ix = (uint16_t *)(pool + off + vbytes);
    for (uint32_t k = 0; k < m->count; k++)
        ix[k] = !ib ? (uint16_t)k : ib == 1u ? m->indices[k] : (uint16_t)(m->indices[2u * k] | m->indices[2u * k + 1u] << 8);
    e->key = m->key; e->index_key = m->index_key; e->vtype = m->vtype; e->count = m->count; e->nverts = m->nverts; e->hash = hash;
    e->off = (uint32_t)off; e->bytes = bytes; e->nidx = m->count; e->live = 1; e->min_alpha = min_alpha; e->skinned = (uint8_t)skin; e->ngroups = 0; e->wslots = (uint8_t)wslots;
    {   /* A3: the bounding sphere (the box's centre, the farthest vertex) for the spot light's cut; a skin moves its vertices: none */
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f }, r2 = 0.0f;
        for (uint32_t k = 0; k < m->nverts; k++) {
            const vrw_mvtx *q = (const vrw_mvtx *)(const void *)(pool + off + k * vsize);
            const float x[3] = { q->x, q->y, q->z };
            for (unsigned j = 0; j < 3u; j++) { if (x[j] < lo[j]) lo[j] = x[j]; if (x[j] > hi[j]) hi[j] = x[j]; }
        }
        for (unsigned j = 0; j < 3u; j++) e->bs[j] = 0.5f * (lo[j] + hi[j]);
        for (uint32_t k = 0; k < m->nverts; k++) {
            const vrw_mvtx *q = (const vrw_mvtx *)(const void *)(pool + off + k * vsize);
            const float dx = q->x - e->bs[0], dy = q->y - e->bs[1], dz = q->z - e->bs[2], d2 = dx * dx + dy * dy + dz * dz;
            if (!(d2 <= r2)) r2 = d2;   /* (a NaN vertex makes r2 NaN: no sphere below) */
        }
        e->bs[3] = __builtin_sqrtf(r2) * 1.001f + 0.001f;
        int ok = !skin && m->nverts && e->bs[3] < 1e15f;
        for (unsigned j = 0; j < 3u; j++) if (!(e->bs[j] > -1e15f && e->bs[j] < 1e15f)) ok = 0;
        if (!ok) e->bs[3] = -1.0f;
    }
    C.built++; C.built_bytes += bytes;
    return e;
}
/* one vertex of the game's layout in the driver's (position, texture coordinates, normal,
 * colour); its alpha */
static uint8_t convert(const layout *L, const uint8_t *v, vrw_mvtx *o0){
    {
        o0->x = rdf(v + L->pos_off); o0->y = rdf(v + L->pos_off + 4u); o0->z = rdf(v + L->pos_off + 8u);
        switch (L->tc) {
        case 1: o0->u = v[L->tc_off] / 128.0f; o0->v = v[L->tc_off + 1u] / 128.0f; break;
        case 2: { uint16_t a, b; memcpy(&a, v + L->tc_off, 2); memcpy(&b, v + L->tc_off + 2u, 2); o0->u = a / 32768.0f; o0->v = b / 32768.0f; break; }
        case 3: o0->u = rdf(v + L->tc_off); o0->v = rdf(v + L->tc_off + 4u); break;
        default: o0->u = o0->v = 0.0f; break;
        }
        switch (L->nrm) {
        case 1: o0->n[0] = (int8_t)v[L->nrm_off] / 127.0f; o0->n[1] = (int8_t)v[L->nrm_off + 1u] / 127.0f; o0->n[2] = (int8_t)v[L->nrm_off + 2u] / 127.0f; break;
        case 2: for (unsigned j = 0; j < 3u; j++) { int16_t q; memcpy(&q, v + L->nrm_off + 2u * j, 2); o0->n[j] = q / 32767.0f; } break;
        case 3: o0->n[0] = rdf(v + L->nrm_off); o0->n[1] = rdf(v + L->nrm_off + 4u); o0->n[2] = rdf(v + L->nrm_off + 8u); break;
        default: o0->n[0] = o0->n[1] = o0->n[2] = 0.0f; break;
        }
        uint8_t *c = o0->rgba;
        if (L->col == 7u) memcpy(c, v + L->col_off, 4);
        else if (L->col >= 4u) {
            uint16_t p; memcpy(&p, v + L->col_off, 2);
            if (L->col == 4u) { c[0] = x5(p & 31u); c[1] = x6(p >> 5 & 63u); c[2] = x5(p >> 11 & 31u); c[3] = 255; }
            else if (L->col == 5u) { c[0] = x5(p & 31u); c[1] = x5(p >> 5 & 31u); c[2] = x5(p >> 10 & 31u); c[3] = p >> 15 ? 255 : 0; }
            else { c[0] = x4(p & 15u); c[1] = x4(p >> 4 & 15u); c[2] = x4(p >> 8 & 15u); c[3] = x4(p >> 12 & 15u); }
        } else memset(c, 255, 4);
        return c[3];
    }
}

/* vrw32: the bones of vertex k of an indexed skin (at most 4, weight > 0); their count, 0 = a
 * bone number outside the palette */
static unsigned skin_bones(const vrw_skin_source *s, uint32_t k, uint16_t b[4], float w[4]){
    const uint8_t *v = s->vertices + (size_t)k * s->stride;
    unsigned n = 0;
    for (unsigned j = 0; j < s->influences; j++) {
        const float wj = s->has_wt ? v[s->wt + j] / 255.0f : (j == 0 ? 1.0f : 0.0f);
        if (wj <= 0.0f) continue;
        if (v[s->idx + j] >= s->palette_n) return 0;
        b[n] = v[s->idx + j]; w[n] = wj; n++;
    }
    if (!n) { if (v[s->idx] >= s->palette_n) return 0; b[0] = v[s->idx]; w[0] = 1.0f; n = 1; }   /* no weight: its first bone */
    return n;
}
/* vrw32: the copy of a mesh with an indexed skin. Its triangles (a list: strips and fans
 * unrolled, the strip's odd triangles turned back to its winding, degenerate ones left out) go
 * in the game's order into pieces whose vertices use at most 8 bones together; a vertex is
 * copied into every piece that uses it, its weights in the slots of its bones there. A
 * triangle that alone needs more than 8 bones keeps the 8 it weighs most (counted). The copy:
 * vertices, indices (a list), the pieces (skin_group). Two passes over the same steps: the
 * first counts (the copy's size), the second writes into the pool. */
#define SKIN_IX_VERTS 16384u
static uint32_t skin_remap[SKIN_IX_VERTS];   /* the piece's number in the high 16 bits, its vertex in the low */
static skin_group skin_g[SKIN_GROUPS];
/* triangle t of the mesh (its vertex numbers); 0 = degenerate */
static int skin_tri(const vrw_mesh *m, uint32_t ib, uint32_t t, uint16_t v[3]){
    uint32_t k[3];
    if (m->prim == 3u) { k[0] = 3u * t; k[1] = 3u * t + 1u; k[2] = 3u * t + 2u; }
    else if (m->prim == 4u) { k[0] = t; k[1] = t + 1u; k[2] = t + 2u; if (t & 1u) { const uint32_t x = k[0]; k[0] = k[1]; k[1] = x; } }
    else { k[0] = 0; k[1] = t + 1u; k[2] = t + 2u; }
    for (unsigned j = 0; j < 3u; j++)
        v[j] = !ib ? (uint16_t)k[j] : ib == 1u ? m->indices[k[j]] : (uint16_t)(m->indices[2u * k[j]] | m->indices[2u * k[j] + 1u] << 8);
    return v[0] != v[1] && v[1] != v[2] && v[0] != v[2];
}
/* one pass; vo / io NULL: count only. 0 = refused (counted by the caller's pass 1) */
static int skin_pass(const vrw_mesh *m, const layout *L, vrw_msvtx *vo, uint16_t *io, uint32_t *pv, uint32_t *pi, uint32_t *pg, unsigned *why){
    const vrw_skin_source *s = m->skin;
    const uint32_t ib = vrw_mesh_index_bytes(m->vtype);
    const uint32_t ntri = m->prim == 3u ? m->count / 3u : m->count >= 3u ? m->count - 2u : 0u;
    uint32_t ngroups = 0, nvo = 0, nio = 0, gen = 0;
    memset(skin_remap, 0, sizeof skin_remap);
    uint16_t set[8]; unsigned nset = 0;
    for (uint32_t t = 0; t < ntri; t++) {
        uint16_t v[3];
        if (!skin_tri(m, ib, t, v)) continue;
        if (v[0] >= m->nverts || v[1] >= m->nverts || v[2] >= m->nverts) { *why = 1; return 0; }
        /* this triangle's bones, by the weight they carry in it */
        uint16_t tb[12]; float tw[12]; unsigned ntb = 0;
        for (unsigned j = 0; j < 3u; j++) {
            uint16_t b[4]; float w[4];
            const unsigned n = skin_bones(s, v[j], b, w);
            if (!n) { *why = 1; return 0; }
            for (unsigned q = 0; q < n; q++) {
                unsigned i = 0; while (i < ntb && tb[i] != b[q]) i++;
                if (i == ntb) { tb[ntb] = b[q]; tw[ntb] = 0.0f; ntb++; }
                tw[i] += w[q];
            }
        }
        if (ntb > 8u) {   /* keep the 8 heaviest */
            for (unsigned i = 0; i < ntb; i++) for (unsigned j = i + 1u; j < ntb; j++)
                if (tw[j] > tw[i]) { const float x = tw[i]; tw[i] = tw[j]; tw[j] = x; const uint16_t y = tb[i]; tb[i] = tb[j]; tb[j] = y; }
            ntb = 8u; if (!vo) C.skin_ix_clipped++;
        }
        unsigned extra = 0;
        for (unsigned i = 0; i < ntb; i++) { unsigned q = 0; while (q < nset && set[q] != tb[i]) q++; if (q == nset) extra++; }
        if (!ngroups || nset + extra > 8u) {   /* a new piece */
            if (ngroups == SKIN_GROUPS) { *why = 2; return 0; }
            if (ngroups) { skin_g[ngroups - 1u].count = nio - skin_g[ngroups - 1u].first; skin_g[ngroups - 1u].nb = (uint8_t)nset; memcpy(skin_g[ngroups - 1u].bone, set, sizeof set); }
            skin_g[ngroups].first = nio; ngroups++; nset = 0; gen++;
        }
        for (unsigned i = 0; i < ntb; i++) { unsigned q = 0; while (q < nset && set[q] != tb[i]) q++; if (q == nset) set[nset++] = tb[i]; }
        for (unsigned j = 0; j < 3u; j++) {
            const uint16_t k = v[j];
            if ((skin_remap[k] >> 16) != gen) {
                if (nvo >= 65535u) { *why = 2; return 0; }
                if (vo) {
                    vrw_msvtx *o = &vo[nvo];
                    (void)convert(L, m->vertices + (size_t)k * L->stride, (vrw_mvtx *)o);
                    const uint8_t *sv = s->vertices + (size_t)k * s->stride;
                    o->x = rdf(sv + s->pos); o->y = rdf(sv + s->pos + 4u); o->z = rdf(sv + s->pos + 8u);
                    if (s->has_nrm) for (unsigned c = 0; c < 3u; c++) o->n[c] = (int8_t)sv[s->nrm + c] / 127.0f;
                    for (unsigned i = 0; i < 8u; i++) o->w[i] = 0.0f;
                    uint16_t b[4]; float w[4];
                    const unsigned n = skin_bones(s, k, b, w);
                    for (unsigned q = 0; q < n; q++) for (unsigned i = 0; i < nset; i++) if (set[i] == b[q]) { o->w[i] += w[q]; break; }   /* a clipped bone: its weight dropped */
                }
                skin_remap[k] = gen << 16 | nvo++;
            }
            if (io) io[nio] = (uint16_t)(skin_remap[k] & 0xFFFFu);
            nio++;
        }
    }
    if (!ngroups || !nio) { *why = 1; return 0; }
    skin_g[ngroups - 1u].count = nio - skin_g[ngroups - 1u].first; skin_g[ngroups - 1u].nb = (uint8_t)nset; memcpy(skin_g[ngroups - 1u].bone, set, sizeof set);
    *pv = nvo; *pi = nio; *pg = ngroups;
    return 1;
}
static entry *build_indexed(const vrw_mesh *m, const layout *L, entry *e, uint32_t hash){
    if (m->nverts > SKIN_IX_VERTS) { C.skin_ix_big++; return NULL; }
    uint32_t nvo = 0, nio = 0, ng = 0; unsigned why = 0;
    if (!skin_pass(m, L, NULL, NULL, &nvo, &nio, &ng, &why)) { if (why == 2) C.skin_ix_big++; else C.skin_ix_bad++; return NULL; }
    const uint32_t vbytes = nvo * (uint32_t)sizeof(vrw_msvtx), ibytes = (nio * 2u + 3u) & ~3u, gbytes = ng * (uint32_t)sizeof(skin_group);
    const uint32_t bytes = vbytes + ibytes + gbytes;
    int64_t off = pool_take(bytes);
    if (off < 0) { retire_sweep(); evict_old(); off = pool_take(bytes); }
    if (off < 0) { C.refused_pool++; return NULL; }
    vrw_msvtx *vo = (vrw_msvtx *)(pool + off);
    if (!skin_pass(m, L, vo, (uint16_t *)(pool + off + vbytes), &nvo, &nio, &ng, &why)) { pool_put((uint32_t)off, (bytes + 255u) & ~255u); C.skin_ix_bad++; return NULL; }
    memcpy(pool + off + vbytes + ibytes, skin_g, gbytes);
    uint8_t min_alpha = 255;
    for (uint32_t i = 0; i < nvo; i++) if (vo[i].rgba[3] < min_alpha) min_alpha = vo[i].rgba[3];
    e->key = m->key; e->index_key = m->index_key; e->vtype = m->vtype; e->count = m->count; e->nverts = m->nverts; e->hash = hash;
    e->off = (uint32_t)off; e->bytes = bytes; e->nidx = nio; e->live = 1; e->min_alpha = min_alpha; e->skinned = 2u; e->ngroups = (uint16_t)ng; e->vcopy = nvo; e->bs[3] = -1.0f;   /* A3: a skin: no sphere */
    C.built++; C.built_bytes += bytes; C.skin_ix_built++;
    return e;
}

static int mesh_draw_(const vrw_mesh *m, const float *world, const int sp);
static unsigned mesh_veg_mark0, mesh_veg_mark1;   /* vrw119d: set by mesh_draw for vegetation: 1 our hemlock, 2 the cards (split: per producer) */
/* vrw52: a material effect's parameters (vrw_job.h VRW_MFX_FLOATS). A transformed uv: its two rows.
 * An environment-map pass (vrw_driver.h vrw_env_pass): M = the 3 x 3 of world x inverse(frame), row
 * vectors; s = 0.5 - 0.5 (n M).x = dot((-0.5 M[0][0], -0.5 M[1][0], -0.5 M[2][0], 0.5), (n, 1)), t
 * likewise with column 1; then (coef, diffuse). 0 = no frame known, or it cannot be inverted. */
static int mfx_of(const vrw_mesh *m, const float *world, float out[VRW_MFX_FLOATS]){
    memset(out, 0, VRW_MFX_FLOATS * sizeof *out);
    if (!m->env) {
        out[0] = m->uv[0]; out[1] = m->uv[1]; out[2] = m->uv[2];
        out[4] = m->uv[3]; out[5] = m->uv[4]; out[6] = m->uv[5];
        return 1;
    }
    const float *f = m->env->frame ? m->env->frame : vrw_camera_ltm();
    if (!f) return 0;
    /* the inverse of the frame's 3 x 3 (rows right, up, at): adjugate / determinant */
    const float a = f[0], b = f[1], c = f[2], d = f[4], e = f[5], g = f[6], h = f[8], i = f[9], k = f[10];
    const float c0 = e * k - g * i, c1 = g * h - d * k, c2 = d * i - e * h, det = a * c0 + b * c1 + c * c2;
    if (!(det > 1e-12f || det < -1e-12f)) return 0;
    const float r = 1.0f / det;
    const float inv[9] = { c0 * r, (c * i - b * k) * r, (b * g - c * e) * r,
                           c1 * r, (a * k - c * h) * r, (c * d - a * g) * r,
                           c2 * r, (b * h - a * i) * r, (a * e - b * d) * r };
    float M[9];
    for (unsigned row = 0; row < 3u; row++) for (unsigned col = 0; col < 3u; col++) {
        const float w0 = world ? world[4u * row] : (row == 0u ? 1.0f : 0.0f), w1 = world ? world[4u * row + 1u] : (row == 1u ? 1.0f : 0.0f),
                    w2 = world ? world[4u * row + 2u] : (row == 2u ? 1.0f : 0.0f);
        M[3u * row + col] = w0 * inv[col] + w1 * inv[3u + col] + w2 * inv[6u + col];
    }
    for (unsigned row = 0; row < 3u; row++) { out[row] = -0.5f * M[3u * row]; out[4u + row] = -0.5f * M[3u * row + 1u]; }
    out[3] = 0.5f; out[7] = 0.5f;
    out[8] = m->env->coef; out[9] = m->env->diffuse;
    return 1;
}

/* diagnostic (vrw19): the driver's time for the game's meshes */
static void vq_put_mesh(const vrw_mesh *m, const float *world);   /* vrw171 */
static int mesh_run(const vrw_mesh *m, const float *world);
/* vrw215 (diagnostic): the game thread's slow vrw_mesh_draw calls, each one timed (VRW MESHSLOW, per VRW CPU window) */
typedef struct { uint32_t us, count, nverts, nbones, palette_n, morph_n; vrw_id key, entry, raster; uint8_t skin, matfx, uv, env, queued; uintptr_t ra; } ms1_row;
static struct { uint32_t calls, over1, over2; uint64_t us; ms1_row top[6]; } MS1;
static void ms1_put(const vrw_mesh *m, uint32_t us, int queued, uintptr_t ra){
    MS1.calls++; MS1.us += us; if (us >= 1000u) MS1.over1++; if (us >= 2000u) MS1.over2++;
    unsigned at = 6u;
    for (unsigned i = 0; i < 6u; i++) if (us > MS1.top[i].us) { at = i; break; }
    if (at >= 6u) return;
    memmove(&MS1.top[at + 1u], &MS1.top[at], (5u - at) * sizeof MS1.top[0]);
    ms1_row *r = &MS1.top[at];
    r->us = us; r->count = m->count; r->nverts = m->nverts; r->nbones = m->nbones; r->palette_n = m->palette_n; r->morph_n = m->morph_n;
    r->key = m->key; r->entry = m->entry; r->raster = m->raster; r->skin = m->skin != NULL; r->matfx = m->matfx; r->uv = m->uv_on; r->env = m->env != NULL;
    r->queued = (uint8_t)queued; r->ra = ra;
}
void vrw_mesh_slow_report(void){
    fprintf(stderr, "VRW MESHSLOW calls=%u ms=%.2f over1ms=%u over2ms=%u (game thread, every call timed; ra = caller - vrw_mesh_draw)\n",
            MS1.calls, MS1.us / 1000.0, MS1.over1, MS1.over2);
    for (unsigned i = 0; i < 6u && MS1.top[i].us; i++) {
        const ms1_row *r = &MS1.top[i];
        fprintf(stderr, "VRW MESHSLOW top=%u us=%u key=%08X entry=%08X raster=%08X count=%u verts=%u bones=%u palette=%u morph=%u skin=%u matfx=%u uv=%u env=%u queued=%u ra=%+ld\n",
                i, r->us, (unsigned)r->key, (unsigned)r->entry, (unsigned)r->raster, r->count, r->nverts, r->nbones, r->palette_n, r->morph_n,
                r->skin, r->matfx, r->uv, r->env, r->queued, (long)((intptr_t)r->ra - (intptr_t)(uintptr_t)vrw_mesh_draw));
    }
    memset(&MS1, 0, sizeof MS1);
}
int vrw_mesh_draw(const vrw_mesh *m, const float *world){
    VRW_CPU_T0(VRW_CPU_MESH);
    int r_ = 1;
    const uint64_t ms1_t0 = rec_ ? 0u : vrwb_time_us(); int ms1_q = 0;   /* vrw215 */
    if (!rec_ && vq_take()) { vq_put_mesh(m, world); ms1_q = 1; }   /* vrw171: the recorder draws it; the callers do not read the answer (split: never the builder's) */
    else r_ = mesh_run(m, world);   /* vrw119d: this mesh's draws marked when vegetation (mesh_run) */
    if (!rec_) ms1_put(m, (uint32_t)(vrwb_time_us() - ms1_t0), ms1_q, (uintptr_t)__builtin_return_address(0));
    VRW_CPU_T1(VRW_CPU_MESH); return r_;
}   /* vrw70: timed again (vrw_cpu.h) */
/* vrw91: the depth-only draws' limit (vrw_driver.h vrw_depth_limit) */
static struct { uint64_t tested, cut, kept, no_sphere, dz_draws, dz_verts, sectors_skipped; } DL;
/* the limit itself: the game thread's (DS0) and the builder's (DS1, a mark's capture); vrw_internal.h vrw_depth_state */
static vrw_depth_state DS0 = { .dirty_cap = ~0u }, DS1 = { .dirty_cap = ~0u };
static inline vrw_depth_state *ds(void){ return vrw_sp_here() ? &DS1 : &DS0; }
void vrw_depth_capture(vrw_depth_state *out){
    *out = DS0;
    const int tl_ = vrw_lock_take(&mesh_lock); out->dirty_cap = dirty_now; vrw_lock_give(&mesh_lock, tl_);   /* the reports so far */
}
void vrw_depth_use(const vrw_depth_state *in){ DS1 = *in; }
/* vrw94: depth-only draws of world sectors (no world matrix: their vertices are in world space) left out */
void vrw_depth_objects_only(int on){ VQ_SYNC(); ds()->objects_only = on != 0; }
void vrw_depth_limit(const float eye[3], float far){ VQ_SYNC();
    vrw_depth_state *const d = ds();
    if (!eye || !(far > 0.0f)) { d->far = 0.0f; return; }
    d->eye[0] = eye[0]; d->eye[1] = eye[1]; d->eye[2] = eye[2]; d->far = far;
}
/* 1 = the copy's sphere, moved by the world matrix, lies wholly beyond the limit */
static int depth_beyond(const vrw_depth_state *dl, const float bs[4], const float *world){
    float c[3] = { bs[0], bs[1], bs[2] }, s = 1.0f;
    if (world) {   /* row vectors: p x world; the radius by the longest axis */
        for (unsigned j = 0; j < 3u; j++) c[j] = bs[0] * world[j] + bs[1] * world[4u + j] + bs[2] * world[8u + j] + world[12u + j];
        for (unsigned r = 0; r < 3u; r++) {
            const float l = world[4u * r] * world[4u * r] + world[4u * r + 1u] * world[4u * r + 1u] + world[4u * r + 2u] * world[4u * r + 2u];
            if (l > s * s) s = __builtin_sqrtf(l);
        }
    }
    const float dx = c[0] - dl->eye[0], dy = c[1] - dl->eye[1], dz = c[2] - dl->eye[2], reach = dl->far + bs[3] * s;
    return dx * dx + dy * dy + dz * dz > reach * reach;
}
/* split: the copies and their tables are shared by both producers: their part runs under mesh_lock (taken only once a
 * mark was made, vrw_internal.h), and so do vrw_own.c and vrw_veg.c (their own state is single-producer) */
static int mesh_draw_(const vrw_mesh *m, const float *world, const int sp){
    const vrw_depth_state *const dl = sp ? &DS1 : &DS0;
    C.meshes++;
    if (dl->objects_only && !world && vrw_object_blend_kind() == VRW_OBJ_BLEND_DEPTH_ONLY) { DL.sectors_skipped++; return 1; }   /* vrw94 */
    if (!m || !m->vertices || !m->count || !m->nverts) { C.bad_data++; return 0; }
    /* vrw72: the layout of the last format word (a frame uses a few; split: per producer) */
    static layout last_L[2]; static uint32_t last_vt[2]; static int last_ok[2];
    if (!last_ok[sp] || last_vt[sp] != m->vtype) { last_L[sp] = layout_of(m->vtype); last_vt[sp] = m->vtype; last_ok[sp] = 1; }
    const layout L = last_L[sp];
    if (!L.ok || !L.stride) { C.refused_format++; return 0; }
    if (m->bad_bones) { C.bad_bones++; return 0; }
    if (m->nbones > 8u) { C.many_bones++; return 0; }
    if (m->nbones && (!L.wt || L.weights > m->nbones)) { C.refused_skin++; return 0; }   /* every weight needs its bone */
    const vrw_skin_source *sk = m->skin;
    if (sk) {   /* vrw32: an indexed skin */
        C.skin_ix++;
        if (m->nbones || !sk->vertices || !sk->palette || !sk->palette_n || sk->palette_n > 256u || sk->nverts < m->nverts
            || sk->influences < 1u || sk->influences > 4u) { C.skin_ix_bad++; return 0; }
    }
    const uint8_t kind = sk ? 2u : m->nbones ? 1u : 0u;
    if (m->prim != 3u && m->prim != 4u && m->prim != 5u) { C.refused_prim++; return 0; }   /* triangles, strip, fan */
    if (m->nverts > 64000u || (vrw_mesh_index_bytes(m->vtype) && !m->indices)) { C.bad_data++; return 0; }
    const float *vp = vrw_view_projection();
    if (!vp) { C.no_camera++; return 0; }
    uint32_t tw = 0, th = 0;
    if (!vrw_draw_target(&tw, &th)) { C.off_target++; return 0; }
    if (m->raster && (m->env || m->uv_on) && vrw_own_replaced(m->key)) return 1;   /* PS2 pack: a material pass of a mesh drawn as ours */
    /* vrw105, PS2 pack: a model of ours replaces this one (vrw_own.c): a skinned mesh (its palette, or the indexed
     * skin's: the bosses' CPU skin), or a rigid one whose raster may have a model's name */
    if (m->raster && ((m->nbones && m->palette) || (sk && sk->palette) || (!m->nbones && !sk && vrw_own_rigid_maybe(m->raster)))) {
        const unsigned own = vrw_texture_own_kind(m->raster);
        if (own) {
            const int tl_ = vrw_lock_take(&mesh_lock);
            const int r = vrw_own_mesh(m, world, own);
            vrw_lock_give(&mesh_lock, tl_);
            if (r >= 0) return r;
        }
    }
    const int tl_ = vrw_lock_take(&mesh_lock);   /* split: until the copy's fields are read (ec below) */
    if (!pool_init()) { vrw_lock_give(&mesh_lock, tl_); return 0; }

    const uint64_t now = vrw_frames_shown();   /* vrw72: read once (no frame is shown during a draw) */
    if (nretired && retired[0].frame + 4u <= now) retire_sweep();
    /* the 16 slots after the keys' slot: the copy of these keys (all 16 looked at), else the first free slot */
    entry *e = NULL, *hole = NULL;
    const unsigned s0 = slot_of(m->key, m->index_key, m->vtype, m->count);
    for (int pass = 0; pass < 2 && !e; pass++) {
        hole = NULL;
        for (unsigned s = s0, n = 0; n < 16u; s = (s + 1u) & (ENTRIES - 1u), n++) {
            entry *q = &E[s];
            if (!q->live) { if (!hole) hole = q; continue; }
            if (q->key == m->key && q->index_key == m->index_key && q->vtype == m->vtype && q->count == m->count && q->skinned == kind) { e = q; break; }
        }
        if (e || hole) break;
        evict_old();   /* the slots are full: copies not drawn lately go */
    }
    const uint32_t cap = dl->dirty_cap, serial_now = cap < dirty_now ? cap : dirty_now;   /* split: the reports this frame knows */
    /* vrw20: is the copy still the data? Stale when RenderWare rewrote its entry after the copy
     * was made (vrw_mesh_entry_changed) or the vertex count differs; and a check of every copy in
     * turn (one slot in 64 a frame) by the data's hash: a change no report covered is counted as
     * missed (VRW MESH2) and the copy rebuilt. vrw16-19 hashed every mesh every frame: 4.5 ms a
     * frame at the truck (vrw19b). */
    if (e) {
        int stale = e->nverts != m->nverts;
        const uint32_t dser = stale ? 0u : dirty_serial(m->entry, cap);
        if (dser && e->built_serial < dser) { stale = 1; C.notified++; }
        if (!stale && ((unsigned)(e - E) & 63u) == (unsigned)(now & 63u)) {
            C.verified++;
            if (hash_mesh(m, &L) != e->hash) { stale = 1; C.missed++; }
        }
        if (stale) {   /* the same addresses hold other data now: a new copy, the old memory waits */
            if (!retire(e->off, (e->bytes + 255u) & ~255u)) { vrw_lock_give(&mesh_lock, tl_); return 0; }
            e->live = 0; C.replaced++;
            hole = e; e = NULL;
        }
    }
    if (e) C.reused++;
    else {
        if (!hole) { C.refused_table++; vrw_lock_give(&mesh_lock, tl_); return 0; }
        if (!(e = sk ? build_indexed(m, &L, hole, hash_mesh(m, &L)) : build(m, &L, hole, hash_mesh(m, &L)))) { vrw_lock_give(&mesh_lock, tl_); return 0; }
        e->built_serial = serial_now;
    }
    e->used = now;
    /* split: the copy's fields as of now: the other producer may replace this slot's copy once the lock is given (the
     * memory of this one stays 4 shown frames, retire; a copy just used is not evicted for 8) */
    entry ec = *e;
    e = &ec;
    vrw_lock_give(&mesh_lock, tl_);
    /* vrw52: the draw's material effect, from the world matrix as given (the mesh matrix not in it) */
    float fx[VRW_MFX_FLOATS];
    const int has_fx = m->env || m->uv_on;
    if (has_fx && !mfx_of(m, world, fx)) { C.env_no_frame++; return 0; }
    float mvp[16], mw[16];
    if (m->mesh_matrix) {   /* the mesh matrix first: model = mesh x world (row vectors, affine) */
        static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        const float *a = m->mesh_matrix, *b = world ? world : id;
        for (unsigned r = 0; r < 4u; r++) for (unsigned c = 0; c < 3u; c++)
            mw[4u * r + c] = a[4u * r] * b[c] + a[4u * r + 1u] * b[4u + c] + a[4u * r + 2u] * b[8u + c] + (r == 3u ? b[12u + c] : 0.0f);
        for (unsigned r = 0; r < 4u; r++) mw[4u * r + 3u] = r == 3u ? 1.0f : 0.0f;
        world = mw; C.mesh_matrix++;
    }
    if (m->matfx) C.matfx++;
    if (m->raster && kind == 0u && !has_fx) {   /* vrw95: a texture our own vegetation replaces (vrw_veg.c) */
        const unsigned veg = vrw_texture_veg(m->raster);
        if (veg) {
            const int tv_ = vrw_lock_take(&mesh_lock);
            const int r = vrw_veg_mesh(m, m->key, (const vrw_mvtx *)(const void *)(pool + e->off), e->nverts, world, veg);
            vrw_lock_give(&mesh_lock, tv_);
            *(sp ? &mesh_veg_mark1 : &mesh_veg_mark0) = r >= 0 ? 1u : 2u;   /* vrw119d */
            if (r >= 0) return r;
        }
    }
    if (vrw_object_blend_kind() == VRW_OBJ_BLEND_DEPTH_ONLY) { DL.dz_draws++; DL.dz_verts += e->nverts; }   /* vrw93d */
    if (dl->far > 0.0f && vrw_object_blend_kind() == VRW_OBJ_BLEND_DEPTH_ONLY) {   /* vrw91 */
        DL.tested++;
        if (e->skinned || m->nbones || !(e->bs[3] >= 0.0f)) DL.no_sphere++;
        else if (depth_beyond(dl, e->bs, world)) { DL.cut++; return 1; }
        else DL.kept++;
    }
    if (world) {   /* row vectors: clip = v * world * view * projection */
        for (unsigned r = 0; r < 4u; r++) for (unsigned c = 0; c < 4u; c++)
            mvp[4u * r + c] = world[4u * r] * vp[c] + world[4u * r + 1u] * vp[4u + c] + world[4u * r + 2u] * vp[8u + c] + (r == 3u ? 1.0f : 0.0f) * vp[12u + c];
    } else memcpy(mvp, vp, sizeof mvp);
    const void *verts = pool + e->off;
    const uint16_t *idx = (const uint16_t *)(pool + e->off + e->nverts * (e->skinned ? (uint32_t)sizeof(vrw_msvtx) : (uint32_t)sizeof(vrw_mvtx)));
    /* lighting: the geometry is lit and its object's lights are given (vrw_lights_set) */
    const int lighted = m->lit && vrw_lights_for(m->light_owner);
    vrw_draw_lit lit = { world, m->ka, m->kd, m->prelit ? 1.0f : 0.0f, (uint8_t)(lighted != 0), m->receiver,
                         has_fx ? fx : NULL, (uint8_t)(m->env != NULL), e->skinned || m->nbones ? NULL : e->bs, m->nocaster };   /* vrw33b: given unlit too (its world matrix); vrw52 its effect */
    if (m->env) C.env_draws++; else if (m->uv_on) C.uv_draws++;
    if (m->lit && !lighted) C.lit_no_lights++;
    /* the colour the draw multiplies by: unlit, the material colour; lit, the tint of the
     * material's factors (the material colour when modulate, else white) */
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const uint8_t *colour = lighted && !m->modulate ? white : m->colour;
    if (e->min_alpha == 255u && colour[3] < 255u) mat_alpha[lighted ? 1 : 0][colour[3]]++;
    const uint32_t prim = m->prim == 4u ? VRW_PRIM_TRIANGLE_STRIP : m->prim == 5u ? VRW_PRIM_TRIANGLE_FAN : VRW_PRIM_TRIANGLES;
    const int translucent = e->min_alpha < 255u || colour[3] < 255u;
    if (e->skinned == 2u) {   /* vrw32: an indexed skin, piece by piece, each with its 8 bones */
        const uint32_t vbytes = e->vcopy * (uint32_t)sizeof(vrw_msvtx), ibytes = (e->nidx * 2u + 3u) & ~3u;
        const uint16_t *ix = (const uint16_t *)(pool + e->off + vbytes);
        const skin_group *g = (const skin_group *)(pool + e->off + vbytes + ibytes);
        int drawn = 0;
        for (unsigned p = 0; p < e->ngroups; p++) {
            const float *bones[8];
            for (unsigned k = 0; k < 8u; k++) bones[k] = k < g[p].nb ? sk->palette + 16u * g[p].bone[k] : NULL;
            const uint32_t from = vrw_draw_ncmds();   /* vrw193: a piece's vertices weigh only its nb bones' slots (skin_pass) */
            const int r = vrw_draw_3d(verts, ix + g[p].first, g[p].count, VRW_PRIM_TRIANGLES, mvp, colour, m->raster, m->filter_addressing, translucent,
                                      bones, g[p].nb, &lit);
            if (r > 0) vrw_draw_mark_wslots(from, g[p].nb ? g[p].nb : 1u);
            if (r < 0) { C.no_texture++; return drawn; }
            if (!r) { C.overflow++; return drawn; }
            drawn = 1; C.skin_ix_groups++;
        }
        C.draws++; C.verts += e->nverts; C.skinned++; C.skin_ix_draws++;
        return drawn;
    }
    const uint32_t wfrom = vrw_draw_ncmds();   /* vrw193 */
    const int r = vrw_draw_3d(verts, idx, e->nidx, prim, mvp, colour, m->raster, m->filter_addressing, translucent,
                              m->nbones ? m->bones : NULL, m->nbones, &lit);
    if (r > 0 && m->nbones && e->skinned == 1u) vrw_draw_mark_wslots(wfrom, e->wslots);
    if (r < 0) { C.no_texture++; return 0; }
    if (!r) { C.overflow++; return 0; }
    C.draws++; C.verts += e->nverts; if (m->nbones) C.skinned++;
    return 1;
}

void vrw_mesh_skipped(uint32_t n){ VQ_SYNC(); __atomic_add_fetch(&C.skipped, (uint64_t)n, __ATOMIC_RELAXED); }   /* (split: both producers) */

static void alpha_report(void){
    for (unsigned l = 0; l < 2u; l++) {
        char line[512]; unsigned n = 0, shown = 0; uint64_t total = 0;
        for (unsigned a = 0; a < 255u; a++) total += mat_alpha[l][a];
        n += (unsigned)snprintf(line + n, sizeof line - n, "VRW MATALPHA %s total=%llu", l ? "lit" : "unlit", (unsigned long long)total);
        for (unsigned a = 0; a < 255u && shown < 24u && n < sizeof line - 16u; a++)
            if (mat_alpha[l][a]) { n += (unsigned)snprintf(line + n, sizeof line - n, " %u:%u", a, (unsigned)mat_alpha[l][a]); shown++; }
        fprintf(stderr, "%s\n", line);
    }
}
void vrw_mesh_report(void){ VQ_SYNC();
    alpha_report();
    vrw_veg_report();   /* vrw95 */
    vrw_own_report();   /* vrw105 */
    fprintf(stderr, "VRW DEPTHCUT far=%.1f tested=%llu cut=%llu kept=%llu no_sphere=%llu sectors_skipped=%llu depth_only_meshes=%llu depth_only_verts=%llu all_meshes=%llu all_verts=%llu\n", (double)DS0.far,   /* vrw91, vrw93d, vrw94 */
            (unsigned long long)DL.tested, (unsigned long long)DL.cut, (unsigned long long)DL.kept, (unsigned long long)DL.no_sphere, (unsigned long long)DL.sectors_skipped,
            (unsigned long long)DL.dz_draws, (unsigned long long)DL.dz_verts, (unsigned long long)C.draws, (unsigned long long)C.verts);
    unsigned live = 0; uint64_t bytes = 0;
    for (unsigned k = 0; k < ENTRIES; k++) if (E[k].live) { live++; bytes += E[k].bytes; }
    fprintf(stderr, "VRW MESH mesh_matrix=%llu matfx=%llu skinned=%llu refused_skin=%llu meshes=%llu draws=%llu verts=%llu built=%llu reused=%llu live=%u live_mb=%.2f built_mb=%.2f evicted=%llu refused_format=%llu "
            "refused_prim=%llu refused_pool=%llu refused_table=%llu bad_data=%llu no_camera=%llu off_target=%llu overflow=%llu\n",
            (unsigned long long)C.mesh_matrix, (unsigned long long)C.matfx, (unsigned long long)C.skinned, (unsigned long long)C.refused_skin, (unsigned long long)C.meshes, (unsigned long long)C.draws, (unsigned long long)C.verts, (unsigned long long)C.built, (unsigned long long)C.reused,
            live, bytes / 1048576.0, C.built_bytes / 1048576.0, (unsigned long long)C.evicted, (unsigned long long)C.refused_format,
            (unsigned long long)C.refused_prim, (unsigned long long)C.refused_pool, (unsigned long long)C.refused_table, (unsigned long long)C.bad_data,
            (unsigned long long)C.no_camera, (unsigned long long)C.off_target, (unsigned long long)C.overflow);
    fprintf(stderr, "VRW MESH2 replaced=%llu retired=%u retire_full=%llu lost_spans=%llu lost_kb=%llu hashed_mb=%.1f skipped=%llu bad_bones=%llu many_bones=%llu no_texture=%llu lit_no_lights=%llu"
            " entry_reports=%llu dirty_full=%llu notified=%llu verified=%llu missed=%llu\n",
            (unsigned long long)C.replaced, nretired, (unsigned long long)C.retire_full, (unsigned long long)C.lost_spans, (unsigned long long)(C.lost_bytes >> 10),
            C.hashed_bytes / 1048576.0, (unsigned long long)C.skipped, (unsigned long long)C.bad_bones, (unsigned long long)C.many_bones, (unsigned long long)C.no_texture, (unsigned long long)C.lit_no_lights,
            (unsigned long long)dirty_notes, (unsigned long long)dirty_full, (unsigned long long)C.notified, (unsigned long long)C.verified, (unsigned long long)C.missed);
    fprintf(stderr, "VRW MATFX2 uv_draws=%llu env_draws=%llu env_no_frame=%llu\n",
            (unsigned long long)C.uv_draws, (unsigned long long)C.env_draws, (unsigned long long)C.env_no_frame);
    fprintf(stderr, "VRW SKINIX meshes=%llu draws=%llu pieces=%llu built=%llu clipped=%llu bad=%llu too_big=%llu\n",
            (unsigned long long)C.skin_ix, (unsigned long long)C.skin_ix_draws, (unsigned long long)C.skin_ix_groups, (unsigned long long)C.skin_ix_built,
            (unsigned long long)C.skin_ix_clipped, (unsigned long long)C.skin_ix_bad, (unsigned long long)C.skin_ix_big);
}

/* ---- vrw171: the driver queue ----
 * The game thread spent ~3.6 ms a frame in this driver (vrw170d at the theatre street: 322 meshes x ~9.4 us, 418 state
 * changes), all on CPU0 while CPU1 and CPU2 stood two thirds idle. Now vrw_mesh_draw, vrw_state_set and vrw_lights_set
 * write a record into a ring and return; the recorder thread (CPU1 + CPU2, the render worker's priority) runs them in the
 * same order through the same code (mesh_draw, the states' and lights' setters), so the commands come out as before.
 * A record holds copies of what the game may change before the recorder gets to it: the mesh's fields, its world and
 * mesh matrices, its bones, the skin's palette and its description, the environment frame, the morph weights (the game
 * reuses its skin matrix buffer for the next model). The meshes' vertices and indices stay pointers (the instanced
 * geometry; the cache checks them as before). Every other entry of the driver first waits for the ring to empty (VQ_SYNC,
 * vrw_internal.h); the frame's show is one of them. The answers the game needs at once: vrw_state_set's from the same
 * tests (vrw_state_valid); vrw_mesh_draw's result is not read by its callers.
 * Off: the debug menu DRIVER QUEUE, the bench's "vq off" (all as vrw170d). VRW QUEUE: what was queued, the waits by the
 * entry that caused them, the recorder's time. */
#define VQ_CAP (1u << 20)
static uint8_t VQ[VQ_CAP] __attribute__((aligned(16)));
/* vrw172: the game thread's and the recorder's words on their own cache lines (vrw171d: a queued state change cost 2 us) */
static uint32_t vq_w __attribute__((aligned(64)));   /* bytes written: the game thread */
static uint32_t vq_r __attribute__((aligned(64)));   /* bytes done: the recorder */
static int vq_sleep __attribute__((aligned(64)));
volatile int vq_live;                      /* the game thread: records handed and not yet waited for */
uintptr_t vq_rlo, vq_rhi;                  /* the recorder's stack */
static uintptr_t vq_glo, vq_ghi;           /* the owner's stack: the one thread whose calls are queued now (a guest thread) */
static int vq_state;                       /* 0 not tried, 1 on, -1 refused */
static int vq_rready;
enum { VQ_PAD, VQ_MESH, VQ_STATE, VQ_LIGHTS, VQ_EQ };
typedef struct { uint16_t kind, flags; uint32_t size; } vq_hdr;
typedef struct { vrw_mesh m; float world[16], mm[16], bones[8][16], envf[16]; vrw_skin_source skin; vrw_env_pass env; } vq_mesh;
typedef struct { vrw_id owner; uint32_t has; vrw_lights in; } vq_lights;
static struct { uint64_t meshes, states, lights, eqs, bytes, syncs, waits, wait_us, signals, full, full_us, frames, owners; } VQS __attribute__((aligned(64)));   /* the game thread's */
static struct { uint64_t rec_us, rec_runs, sleeps; } VQR __attribute__((aligned(64)));   /* the recorder's */
#define VQ_WHO 12u
static struct { const char *who; uint64_t n, waits, us; } VQW[VQ_WHO];
static volatile unsigned vq_off_bits = 1u;   /* vrw_queue_off: who turned the queue off (1 the debug menu, 2 the bench); vrw173: off from the start (vrw171d/172d: no gain) */
void vrw_queue_off(unsigned who, int off){ if (off) vq_off_bits |= who; else vq_off_bits &= ~who; }
static int vq_on_game(void){ const uintptr_t sp = (uintptr_t)__builtin_frame_address(0); return sp >= vq_glo && sp < vq_ghi; }
static int mesh_run(const vrw_mesh *m, const float *world){   /* vrw_mesh_draw without its timer (the recorder's) */
    const int sp = vrw_sp_here();
    unsigned *const mark = sp ? &mesh_veg_mark1 : &mesh_veg_mark0;
    const uint32_t from = vrw_draw_ncmds(); *mark = 0u;
    const int r_ = mesh_draw_(m, world, sp);
    if (*mark) vrw_draw_mark_veg(from, *mark);
    return r_;
}
static void vq_exec(const vq_hdr *h){
    const uint8_t *p = (const uint8_t *)(const void *)(h + 1);
    if (h->kind == VQ_STATE) { uint32_t v[2]; memcpy(v, p, sizeof v); (void)vrw_state_apply(v[0], v[1]); }
    else if (h->kind == VQ_EQ) { uint32_t v; memcpy(&v, p, sizeof v); (void)vrw_blend_equation_apply(v); }
    else if (h->kind == VQ_LIGHTS) { const vq_lights *l = (const vq_lights *)(const void *)p; vrw_lights_apply(l->owner, l->has ? &l->in : NULL); }
    else if (h->kind == VQ_MESH) { const vq_mesh *q = (const vq_mesh *)(const void *)p; (void)mesh_run(&q->m, h->flags & 1u ? q->world : NULL); }
}
static void vq_recorder(void){
    uintptr_t lo = 0, hi = 0;
    if (vrwb_thread_stack(&lo, &hi)) { vq_rlo = lo; vq_rhi = hi; }
    __atomic_store_n(&vq_rready, lo ? 1 : -1, __ATOMIC_RELEASE);
    uint32_t r = 0;
    for (;;) {
        uint32_t w = __atomic_load_n(&vq_w, __ATOMIC_ACQUIRE);
        if (r != w) {
            const uint64_t t0 = vrwb_time_us();
            while (r != w) {
                const vq_hdr *h = (const vq_hdr *)(const void *)(VQ + (r & (VQ_CAP - 1u)));
                if (h->kind != VQ_PAD) vq_exec(h);
                r += h->size;
                __atomic_store_n(&vq_r, r, __ATOMIC_RELEASE);
                w = __atomic_load_n(&vq_w, __ATOMIC_ACQUIRE);
            }
            VQR.rec_us += vrwb_time_us() - t0; VQR.rec_runs++;
            continue;
        }
        {   /* the next record usually comes within tens of microseconds: a short look before sleeping */
            const uint64_t t0 = vrwb_time_us(); int got = 0;
            while (vrwb_time_us() - t0 < 40u) if (__atomic_load_n(&vq_w, __ATOMIC_ACQUIRE) != r) { got = 1; break; }
            if (got) continue;
        }
        __atomic_store_n(&vq_sleep, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&vq_w, __ATOMIC_SEQ_CST) != r) { __atomic_store_n(&vq_sleep, 0, __ATOMIC_SEQ_CST); continue; }
        VQR.sleeps++;
        vrwb_worker_wait();   /* a signal left from a race wakes it once for nothing: it looks again */
        __atomic_store_n(&vq_sleep, 0, __ATOMIC_SEQ_CST);
    }
}
/* after the write position is published: the recorder asleep? (one barrier, then a plain read; the exchange only when it is) */
static void vq_wake(void){
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (__atomic_load_n(&vq_sleep, __ATOMIC_RELAXED) && __atomic_exchange_n(&vq_sleep, 0, __ATOMIC_SEQ_CST)) { vrwb_worker_wake(); VQS.signals++; }
}
static void vq_who(const char *who, int waited, uint64_t us){
    for (unsigned i = 0; i < VQ_WHO; i++) {
        if (VQW[i].who && VQW[i].who != who) continue;
        VQW[i].who = who; VQW[i].n++; VQW[i].waits += waited ? 1u : 0u; VQW[i].us += us;
        return;
    }
}
static void vq_drain(const char *who){
    const uint32_t w = vq_w;
    int waited = 0; uint64_t us = 0;
    if (__atomic_load_n(&vq_r, __ATOMIC_ACQUIRE) != w) {
        const uint64_t t0 = vrwb_time_us();
        vq_wake();
        while (__atomic_load_n(&vq_r, __ATOMIC_ACQUIRE) != w) { }
        us = vrwb_time_us() - t0; waited = 1; VQS.waits++; VQS.wait_us += us;
    }
    VQS.syncs++; vq_who(who, waited, us);
    vq_live = 0;
    vq_states_stale();   /* vrw172: the caller may change S now */
}
/* any thread but the backend's own (the guest threads take turns; the one calling now may not be the owner) */
void vq_sync_(const char *who){ if (!vrwb_backend_thread() && !vrw_sp_here()) vq_drain(who); }   /* (split: the builder never drains the game thread's queue; the two are not meant to run together) */
int vq_take(void){
    const int want = vq_off_bits == 0u;
    if (!vq_state && want) {
        uintptr_t lo = 0, hi = 0;
        if (!vrwb_thread_stack(&lo, &hi)) vq_state = -1;
        else {
            vq_state = vrwb_worker_start("vrw_queue", vq_recorder) ? 1 : -1;
            const uint64_t t0 = vrwb_time_us();
            while (vq_state > 0 && !__atomic_load_n(&vq_rready, __ATOMIC_ACQUIRE) && vrwb_time_us() - t0 < 500000u) vrwb_sleep_us(100u);
            if (__atomic_load_n(&vq_rready, __ATOMIC_ACQUIRE) <= 0) vq_state = -1;   /* the recorder's stack unknown: no queue */
        }
        fprintf(stderr, "VRW QUEUE start state=%d game_stack=%08X..%08X recorder_stack=%08X..%08X\n", vq_state, (unsigned)vq_glo, (unsigned)vq_ghi, (unsigned)vq_rlo, (unsigned)vq_rhi);
    }
    if (vq_state <= 0 || vrwb_backend_thread()) return 0;
    if (!want) { if (vq_live) vq_drain("vq_off"); return 0; }
    if (!vq_on_game()) {   /* another guest thread draws now: the owner's records done first, then it owns the queue */
        if (vq_live) vq_drain("vq_owner");
        uintptr_t lo = 0, hi = 0;
        if (!vrwb_thread_stack(&lo, &hi)) return 0;
        vq_glo = lo; vq_ghi = hi; VQS.owners++;
    }
    return 1;
}
/* room for `size` bytes at the write position, a pad record first when they do not fit before the ring's end */
static uint8_t *vq_room(uint32_t size){
    uint32_t pos = vq_w & (VQ_CAP - 1u);
    const uint32_t need = pos + size > VQ_CAP ? VQ_CAP - pos + size : size;
    if (VQ_CAP - (vq_w - __atomic_load_n(&vq_r, __ATOMIC_ACQUIRE)) < need) {
        const uint64_t t0 = vrwb_time_us();
        vq_wake();
        while (VQ_CAP - (vq_w - __atomic_load_n(&vq_r, __ATOMIC_ACQUIRE)) < need) { }
        VQS.full++; VQS.full_us += vrwb_time_us() - t0;
    }
    if (pos + size > VQ_CAP) {
        vq_hdr *pad = (vq_hdr *)(void *)(VQ + pos); pad->kind = VQ_PAD; pad->flags = 0; pad->size = VQ_CAP - pos;
        __atomic_store_n(&vq_w, vq_w + (VQ_CAP - pos), __ATOMIC_RELEASE);
        pos = 0;
    }
    return VQ + pos;
}
static void vq_publish(uint32_t size){
    __atomic_store_n(&vq_w, vq_w + size, __ATOMIC_RELEASE);
    vq_live = 1; VQS.bytes += size;
    vq_wake();
}
void vq_put_eq(unsigned value){
    const uint32_t size = (uint32_t)((sizeof(vq_hdr) + 4u + 15u) & ~15u);
    vq_states_fresh();
    vq_hdr *h = (vq_hdr *)(void *)vq_room(size); h->kind = VQ_EQ; h->flags = 0; h->size = size;
    const uint32_t v = value; memcpy(h + 1, &v, sizeof v);
    VQS.eqs++; vq_publish(size);
}
void vq_put_state(uint32_t state, uint32_t value){
    vq_states_fresh();   /* vrw172: the first record after a wait: the copy from S (the queue is empty) */
    const uint32_t size = (uint32_t)((sizeof(vq_hdr) + 8u + 15u) & ~15u);
    vq_hdr *h = (vq_hdr *)(void *)vq_room(size); h->kind = VQ_STATE; h->flags = 0; h->size = size;
    const uint32_t v[2] = { state, value }; memcpy(h + 1, v, sizeof v);
    VQS.states++; vq_publish(size);
}
void vq_put_lights(vrw_id owner, const vrw_lights *in){
    vq_states_fresh();
    const uint32_t size = (uint32_t)((sizeof(vq_hdr) + sizeof(vq_lights) + 15u) & ~15u);
    vq_hdr *h = (vq_hdr *)(void *)vq_room(size); h->kind = VQ_LIGHTS; h->flags = 0; h->size = size;
    vq_lights *l = (vq_lights *)(void *)(h + 1); l->owner = owner; l->has = in != NULL; if (in) l->in = *in;
    VQS.lights++; vq_publish(size);
}
static void vq_put_mesh(const vrw_mesh *m, const float *world){
    vq_states_fresh();
    const vrw_skin_source *sk = m->skin;
    const uint32_t pal_n = m->palette ? m->palette_n : 0u, skp_n = sk && sk->palette && sk->palette != m->palette ? sk->palette_n : 0u;
    const uint32_t morph_n = m->morph ? m->morph_n : 0u;
    const uint32_t extra = (pal_n + skp_n) * 64u + morph_n * 4u;
    const uint32_t size = (uint32_t)((sizeof(vq_hdr) + sizeof(vq_mesh) + extra + 15u) & ~15u);
    if (size > VQ_CAP / 4u) { vq_drain("vq_big_mesh"); (void)mesh_run(m, world); return; }   /* never in practice: counted as a wait */
    vq_hdr *h = (vq_hdr *)(void *)vq_room(size); h->kind = VQ_MESH; h->flags = world ? 1u : 0u; h->size = size;
    vq_mesh *q = (vq_mesh *)(void *)(h + 1);
    float *more = (float *)(void *)(q + 1);
    q->m = *m;
    if (world) memcpy(q->world, world, 64u);
    if (m->mesh_matrix) { memcpy(q->mm, m->mesh_matrix, 64u); q->m.mesh_matrix = q->mm; }
    for (unsigned i = 0; i < 8u; i++) if (m->bones[i]) { memcpy(q->bones[i], m->bones[i], 64u); q->m.bones[i] = q->bones[i]; }
    if (pal_n) { memcpy(more, m->palette, pal_n * 64u); q->m.palette = more; more += pal_n * 16u; }
    if (sk) {
        q->skin = *sk;
        if (sk->palette) { if (sk->palette == m->palette) q->skin.palette = q->m.palette; else { memcpy(more, sk->palette, skp_n * 64u); q->skin.palette = more; more += skp_n * 16u; } }
        q->m.skin = &q->skin;
    }
    if (m->env) {
        q->env = *m->env;
        if (m->env->frame) { memcpy(q->envf, m->env->frame, 64u); q->env.frame = q->envf; }
        q->m.env = &q->env;
    }
    if (morph_n) { memcpy(more, m->morph, morph_n * 4u); q->m.morph = more; }
    VQS.meshes++; vq_publish(size);
}
void vq_report(void){
    const double f = VQS.frames ? (double)VQS.frames : 1.0;
    char who[400]; size_t n = 0; who[0] = 0;
    for (unsigned i = 0; i < VQ_WHO && VQW[i].who; i++)
        n += (size_t)snprintf(who + n, sizeof who - n, "%s%s=%.1f/%.1f/%.3f", i ? "," : "", VQW[i].who, (double)VQW[i].n / f, (double)VQW[i].waits / f, (double)VQW[i].us / f / 1000.0);
    fprintf(stderr, "VRW QUEUE on=%d frames=%llu meshes=%.1f states=%.1f lights=%.1f eqs=%.1f kb=%.1f syncs=%.1f waits=%.1f wait_ms=%.3f full=%llu full_ms=%.3f signals=%.1f sleeps=%.1f "
            "rec_ms=%.3f rec_runs=%.1f owner_changes=%llu who(calls/waits/ms a frame)=%s\n",
            vq_state > 0 && vq_off_bits == 0u, (unsigned long long)VQS.frames,
            (double)VQS.meshes / f, (double)VQS.states / f, (double)VQS.lights / f, (double)VQS.eqs / f, (double)VQS.bytes / f / 1024.0, (double)VQS.syncs / f, (double)VQS.waits / f,
            (double)VQS.wait_us / f / 1000.0, (unsigned long long)VQS.full, (double)VQS.full_us / f / 1000.0, (double)VQS.signals / f, (double)VQR.sleeps / f,
            (double)VQR.rec_us / f / 1000.0, (double)VQR.rec_runs / f, (unsigned long long)VQS.owners, who);
    memset(&VQS, 0, sizeof VQS); memset(VQW, 0, sizeof VQW); VQR.rec_us = VQR.rec_runs = VQR.sleeps = 0u;
}
void vq_frame(void){ VQS.frames++; }
