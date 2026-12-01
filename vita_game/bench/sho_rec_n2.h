/* Bench stand, F1 data recorder: the renderer half of the output reference.
 *
 * The N2 capture (ngx_frame_capture.inc) in its bench mode (SHO_N2_BENCH,
 * build env SHO_BENCH_REC=1): it captures only the frames whose ngu frame tag
 * (ngu.c, set by the recorder while it records) lies in the armed range, into
 * one of two slots the recorder owns, and never writes a file or a log line
 * itself. The recorder (sho_bench_rec.c, game thread) writes a ready slot to
 * the recording file and frees it. Nobody waits for anybody: a frame that
 * finds no free slot is not captured (sho_rec_n2_missed).
 *
 * N2 v2 ("NGC2" version 2): the v1 chunks (record, draw, image) with every
 * state block, vertex/index payload and decoded image replaced by the id of a
 * content-addressed blob of the same session (one recording file); a blob is
 * written once, in the slot that first meets it (chunk kind 5). Format:
 * bench/SHO_REC_FORMAT.md.
 *
 * Shared by the renderer (ngx_frame_capture.inc), the recorder and its host
 * test; outside the vita_game top-level header glob, so build.py hashes it
 * into those objects' signatures itself. */
#ifndef SHO_REC_N2_H
#define SHO_REC_N2_H
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include "ngu.h"

#define SHO_REC_N2_MAGIC   0x3243474Eu   /* "NGC2", as N2 v1 */
#define SHO_REC_N2_VERSION 2u
#define SHO_REC_N2_HEAD    48u           /* 12 words, see sho_rec_n2_head */
#define SHO_REC_N2_CAP     (8u << 20)    /* per slot, as NGX_N2_CAP */
#define SHO_REC_N2_SLOTS   2u
enum { SHO_REC_N2_FREE = 0, SHO_REC_N2_FILLING = 1, SHO_REC_N2_READY = 2 };
enum { SHO_N2C_RECORD = 1, SHO_N2C_DRAW = 2, SHO_N2C_IMAGE = 3, SHO_N2C_BLOB = 5 };
/* blob types: the five ngu state blocks in NGU_BLK_* order, then payloads */
enum { SHO_BLOB_XFORM, SHO_BLOB_VIEW, SHO_BLOB_LIGHT, SHO_BLOB_TEX, SHO_BLOB_RASTER,
       SHO_BLOB_VERTICES, SHO_BLOB_INDICES, SHO_BLOB_PIXELS, SHO_BLOB_TYPES };
/* head words */
enum { SHO_N2H_MAGIC, SHO_N2H_VERSION, SHO_N2H_FRAME, SHO_N2H_USED, SHO_N2H_RECORDS, SHO_N2H_DRAWS,
       SHO_N2H_TAG, SHO_N2H_SESSION, SHO_N2H_SEQ, SHO_N2H_OVERFLOW, SHO_N2H_BLOBS, SHO_N2H_BLOB_BYTES };

#define SHO_REC_INV 48u   /* distinct values kept per slot for the inventory */
typedef struct {
    _Atomic uint32_t state;              /* SHO_REC_N2_*: FREE->FILLING->READY render thread, READY->FREE recorder */
    uint8_t *bytes; uint32_t cap;        /* set by the recorder once, while FREE and before it arms */
    /* filled by the renderer before READY */
    uint32_t tag, session, seq, frame, used, records, draws, overflow, blobs_new, blob_bytes;
    uint32_t nvtype, vtype[SHO_REC_INV];   /* distinct draw vtypes */
    uint32_t nblend, blend[SHO_REC_INV];   /* distinct op<<16|src<<8|dst of blended draws; 0xFFFFFFFF = blend off */
    uint32_t texfmt_mask;                  /* bit per GE texture format of textured draws */
    uint32_t targets, through_draws, smap_draws, probes;   /* frame buffer changes, 2D draws, shadow-map pass draws, glare probes */
} sho_rec_n2_slot;

/* ---- the renderer's side (ngx_frame_capture.inc, SHO_N2_BENCH) ---------------- */
extern sho_rec_n2_slot sho_rec_n2_slot_v[SHO_REC_N2_SLOTS];
extern _Atomic uint32_t sho_rec_n2_missed;   /* tagged frames that found no free slot */
/* Capture the frames whose tag is in [lo, hi] into blobs of `session`; lo 0 = off. */
void sho_rec_n2_arm(uint32_t session, uint32_t lo, uint32_t hi);

/* ---- the encoder (the renderer, and the host test) ------------------------------ */
typedef struct { uint8_t *bytes; uint32_t used, cap, overflow, record; } sho_rec_writer;
/* Chunk {kind, record, size} + payload, as N2 v1's ngx_n2_chunk; NULL when full. */
static inline uint8_t *sho_rec_chunk(sho_rec_writer *w, uint32_t kind, uint32_t size){
    if (!w->bytes) return NULL;
    const uint64_t total = 12ull + size;
    if (total > (uint64_t)w->cap - w->used) { w->overflow++; return NULL; }
    const uint32_t h[3] = { kind, w->record, size };
    uint8_t *p = w->bytes + w->used; memcpy(p, h, sizeof h);
    w->used += (uint32_t)total; return p + sizeof h;
}
/* 64-bit content hash (word-wise FNV-style multiply + fold), the reader checks it */
static inline uint64_t sho_rec_hash(const uint8_t *p, uint32_t n){
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    uint32_t i = 0;
    for (; i + 4u <= n; i += 4u) { uint32_t v; memcpy(&v, p + i, 4); h = (h ^ v) * 0x100000001B3ull; h ^= h >> 29; }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h ^ (h >> 32);
}
#define SHO_REC_BLOB_TABLE (1u << 15)
typedef struct { uint32_t hash_lo, hash_hi, id, key; } sho_rec_blob_entry;   /* key = bytes << 4 | type; id 0 = free */
typedef struct {
    uint32_t session, next_id, entries, seq;
    uint32_t new_blobs, new_bytes;       /* this slot */
    sho_rec_blob_entry e[SHO_REC_BLOB_TABLE];
} sho_rec_blob_store;
static inline void sho_rec_blob_reset(sho_rec_blob_store *s, uint32_t session){
    memset(s->e, 0, sizeof s->e); s->session = session; s->next_id = 0; s->entries = 0; s->seq = 0; s->new_blobs = s->new_bytes = 0;
}
/* The id of `n` bytes of `type` in this session: an existing blob with the
 * same content, or a new one written now (chunk kind 5: id, type, bytes, hash
 * lo, hash hi, data padded to 4). 0 = no data (p NULL / n 0) or no room. */
static inline uint32_t sho_rec_blob(sho_rec_writer *w, sho_rec_blob_store *s, uint32_t type, const void *p, uint32_t n){
    if (!p || !n || n >= (1u << 27)) return 0;
    const uint32_t start = w->used, padded = (n + 3u) & ~3u;
    uint8_t *c = sho_rec_chunk(w, SHO_N2C_BLOB, 20u + padded);
    if (!c) return 0;
    memcpy(c + 20, p, n); if (padded > n) memset(c + 20 + n, 0, padded - n);
    const uint64_t h = sho_rec_hash(c + 20, n);
    const uint32_t lo = (uint32_t)h, hi = (uint32_t)(h >> 32), key = n << 4 | type;
    uint32_t i = (lo ^ hi * 2654435761u) & (SHO_REC_BLOB_TABLE - 1u);
    for (uint32_t k = 0; k < 64u; k++, i = (i + 1u) & (SHO_REC_BLOB_TABLE - 1u)) {
        const sho_rec_blob_entry *e = &s->e[i];
        if (!e->id) break;
        if (e->hash_lo == lo && e->hash_hi == hi && e->key == key) { w->used = start; return e->id; }   /* known: drop the copy */
    }
    const uint32_t id = ++s->next_id;
    const uint32_t head[5] = { id, type, n, lo, hi };
    memcpy(c, head, sizeof head);
    s->new_blobs++; s->new_bytes += n;
    if (s->entries < SHO_REC_BLOB_TABLE / 4u * 3u) {   /* a full table only stops dedupe */
        i = (lo ^ hi * 2654435761u) & (SHO_REC_BLOB_TABLE - 1u);
        for (uint32_t k = 0; k < 64u; k++, i = (i + 1u) & (SHO_REC_BLOB_TABLE - 1u))
            if (!s->e[i].id) { s->e[i] = (sho_rec_blob_entry){ lo, hi, id, key }; s->entries++; break; }
    }
    return id;
}
/* inventory helpers */
static inline void sho_rec_inv_add(uint32_t *v, uint32_t *n, uint32_t x){
    for (uint32_t i = 0; i < *n; i++) if (v[i] == x) return;
    if (*n < SHO_REC_INV) v[(*n)++] = x;
}

/* ---- the v2 chunks (ngx_frame_capture.inc calls these at N2 v1's points) ------- */
static const uint32_t sho_rec_blk_bytes[NGU_BLKS] = { sizeof(ngu_xform), sizeof(ngu_view), sizeof(ngu_light_block), sizeof(ngu_texture), sizeof(ngu_raster) };
typedef struct { sho_rec_writer w; sho_rec_blob_store *store; sho_rec_n2_slot *slot; uint32_t last_fbp; } sho_rec_n2_frame;
/* Take a free slot for `tag` (FREE -> FILLING); 0 = none free (counted missed). */
static inline int sho_rec_n2_begin(sho_rec_n2_frame *F, sho_rec_n2_slot *slots, unsigned nslots, sho_rec_blob_store *store,
                                   uint32_t tag, uint32_t session, uint32_t frame, _Atomic uint32_t *missed){
    F->slot = NULL; F->w.bytes = NULL; F->store = store;
    for (unsigned i = 0; i < nslots && !F->slot; i++) {
        sho_rec_n2_slot *c = &slots[i];
        if (atomic_load_explicit(&c->state, memory_order_acquire) == SHO_REC_N2_FREE && c->bytes && c->cap > SHO_REC_N2_HEAD) F->slot = c;
    }
    if (!F->slot) { atomic_fetch_add_explicit(missed, 1, memory_order_relaxed); return 0; }
    sho_rec_n2_slot *s = F->slot;
    atomic_store_explicit(&s->state, SHO_REC_N2_FILLING, memory_order_relaxed);
    if (store->session != session || !store->session) sho_rec_blob_reset(store, session);
    store->new_blobs = store->new_bytes = 0;
    s->tag = tag; s->session = session; s->seq = ++store->seq; s->frame = frame; s->used = 0; s->records = s->draws = s->overflow = 0;
    s->nvtype = s->nblend = 0; s->texfmt_mask = 0; s->targets = s->through_draws = s->smap_draws = s->probes = 0;
    F->w = (sho_rec_writer){ s->bytes, SHO_REC_N2_HEAD, s->cap, 0, 0 };
    F->last_fbp = 0xFFFFFFFFu;
    return 1;
}
/* The head words, then READY for the recorder (FILLING -> READY). */
static inline void sho_rec_n2_end(sho_rec_n2_frame *F){
    sho_rec_n2_slot *s = F->slot;
    if (!s) return;
    s->used = F->w.used; s->overflow = F->w.overflow; s->blobs_new = F->store->new_blobs; s->blob_bytes = F->store->new_bytes;
    const uint32_t head[12] = { SHO_REC_N2_MAGIC, SHO_REC_N2_VERSION, s->frame, s->used, s->records, s->draws,
                                s->tag, s->session, s->seq, s->overflow, s->blobs_new, s->blob_bytes };
    memcpy(s->bytes, head, sizeof head);
    F->slot = NULL; F->w.bytes = NULL;
    atomic_store_explicit(&s->state, SHO_REC_N2_READY, memory_order_release);
}
static inline void sho_rec_n2_blocks(sho_rec_n2_frame *F, const ngu_record *r, uint32_t ids[NGU_BLKS]){
    for (unsigned i = 0; i < NGU_BLKS; i++) ids[i] = sho_rec_blob(&F->w, F->store, i, r->blk[i], sho_rec_blk_bytes[i]);
}
/* kind 1: v1's info[22] (kind, prim, count, vtype, vaddr, iaddr, copy[11], the 5 block sizes) + 5 block blobs */
static inline void sho_rec_n2_record(sho_rec_n2_frame *F, const ngu_record *r, unsigned index){
    F->w.record = index;
    if (!F->slot) return;
    uint32_t info[22] = { r->kind, r->prim, r->count, r->vtype, r->vaddr, r->iaddr };
    memcpy(info + 6, r->copy, sizeof r->copy); memcpy(info + 17, sho_rec_blk_bytes, sizeof sho_rec_blk_bytes);
    uint32_t ids[NGU_BLKS]; sho_rec_n2_blocks(F, r, ids);
    uint8_t *p = sho_rec_chunk(&F->w, SHO_N2C_RECORD, sizeof info + sizeof ids);
    if (!p) return;
    memcpy(p, info, sizeof info); memcpy(p + sizeof info, ids, sizeof ids);
    F->slot->records++;
    if (r->kind == NGU_REC_PROBE) F->slot->probes++;
}
/* kind 2: v1's info[18] (prim, n, verts, stride, off_w/t/c/n/p, textured, smap pass, beam, active,
 * shadow frame, smap drawn, vtype, vertex bytes, index bytes), u32 + the GXM texture descriptor,
 * u32 + the light view-projection, then 5 block blobs, the vertex blob, the index blob */
static inline void sho_rec_n2_draw(sho_rec_n2_frame *F, const ngu_record *r, const uint32_t info[18],
                                   const void *tex, uint32_t tex_bytes, const void *lvp, uint32_t lvp_bytes,
                                   const void *vp, const void *ix){
    sho_rec_n2_slot *s = F->slot;
    if (!s) return;
    const uint32_t vb = info[16], ib = info[17], textured = info[9];
    uint32_t ids[NGU_BLKS + 2]; sho_rec_n2_blocks(F, r, ids);
    ids[NGU_BLKS] = sho_rec_blob(&F->w, F->store, SHO_BLOB_VERTICES, vp, vb);
    ids[NGU_BLKS + 1] = sho_rec_blob(&F->w, F->store, SHO_BLOB_INDICES, ix, ib);
    uint8_t *p = sho_rec_chunk(&F->w, SHO_N2C_DRAW, 18u * 4u + 4u + tex_bytes + 4u + lvp_bytes + (uint32_t)sizeof ids);
    if (!p) return;
    memcpy(p, info, 18u * 4u); p += 18u * 4u;
    memcpy(p, &tex_bytes, 4); p += 4; if (textured && tex) memcpy(p, tex, tex_bytes); else memset(p, 0, tex_bytes); p += tex_bytes;
    memcpy(p, &lvp_bytes, 4); p += 4; if (lvp) memcpy(p, lvp, lvp_bytes); else memset(p, 0, lvp_bytes); p += lvp_bytes;
    memcpy(p, ids, sizeof ids);
    s->draws++;
    /* the inventory of what the executor drew */
    const ngu_raster *ra = r->blk[NGU_BLK_RASTER]; const ngu_texture *tx = r->blk[NGU_BLK_TEX];
    sho_rec_inv_add(s->vtype, &s->nvtype, r->vtype & 0xFFFFFFu);
    if (ra) {
        sho_rec_inv_add(s->blend, &s->nblend, (ra->enable >> NGU_BLEND & 1u) ?
            (uint32_t)(ra->blend_op & 0xFF) << 16 | (uint32_t)(ra->blend_src & 0xFF) << 8 | (uint32_t)(ra->blend_dst & 0xFF) : 0xFFFFFFFFu);
        if (ra->fbp != F->last_fbp) { s->targets++; F->last_fbp = ra->fbp; }
    }
    if (textured && tx) s->texfmt_mask |= 1u << (tx->format & 31);
    if (r->vtype >> 23 & 1u) s->through_draws++;
    if (info[10]) s->smap_draws++;
}
/* kind 3: v1's info[8] (texture address, format, w, h, stride, bytes, source, 0) + the pixel blob */
static inline void sho_rec_n2_image(sho_rec_n2_frame *F, const uint32_t info8[8], const void *pixels){
    if (!F->slot) return;
    uint32_t info[9]; memcpy(info, info8, 32);
    info[8] = sho_rec_blob(&F->w, F->store, SHO_BLOB_PIXELS, pixels, info8[5]);
    uint8_t *p = sho_rec_chunk(&F->w, SHO_N2C_IMAGE, sizeof info);
    if (p) memcpy(p, info, sizeof info);
}
#endif
