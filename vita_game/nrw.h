/* NRW: the native render walk. Frozen cross-package contract (WP0, 2026-11-07).
 *
 * The object-render part of the game's frame
 * record (one atomic at 0896E108 = one "unit") runs as native C that writes
 * ordinary NGU_REC_DRAW records, field-equivalent to what the libgu setters +
 * ngu_draw_array would have written, without the GU-setter bridge. No GE list
 * is built or read anywhere in this contract; vertex payloads stay in the PSP
 * vertex layout because that is the data format ngx's shaders read.
 *
 * Packages and who owns what (conflict rule: this header and ngu.c are WP0's,
 * every other package edits only its own files):
 *   WP0  this header; ngu.c entries (ngu_emit_draw, ngu_state_snapshot/apply,
 *        ngu_list_mark/since, ngu_gates, ngu_image_resolve/peek, ngu_vcache_peek,
 *        ngu_version_next, ngu_payload_retire, ngu_frame_hook); nrw_emit.c
 *        (unit lifecycle, side stream, exits, weak stubs); nrw_compare.c
 *        (switch file, comparator, reports, blacklist, old-entry counters).
 *   WP1  nrw_texture.c: nrw_material_read/bind, nrw_mesh_begin/end.
 *   WP2  nrw_static.c, nrw_light.c: nrw_lights_gather/apply,
 *        nrw_static_render, nrw_static_meshes.
 *   WP3  nrw_skin.c: nrw_skin_bones, nrw_skin_render.
 *   WP4  nrw_walk.c + seams: nrw_walk_classify/prepare/atomic/frame.
 * WP1-4 functions have weak stubs in nrw_emit.c that return NRW_FALLBACK, so
 * any subset links and every missing piece means "the guest runs". A host test
 * that links its own strong definition next to nrw_emit.c on Windows/COFF
 * compiles nrw_emit.c with -DNRW_NO_STUBS.
 *
 * Rules every native unit follows (enforced by tests/nrw_lint.py on
 * vita_game/nrw_*.c and by the compare harness at run time):
 *  R1 No guest memory writes, no psp_cpu writes, no guest calls (psp_dispatch,
 *     psp_func_*), no ngu_calls.h setters, no BATCH_ONLY_INC includes. Guest
 *     reads only through psp_mem_read_ptr (const). Effects the guest subtree
 *     would leave in guest memory or in psp_cpu are *declared* with
 *     nrw_exit_guest / nrw_exit_cpu; WP4 commits them in live mode
 *     (nrw_unit_commit), the comparator checks them in compare mode.
 *  R2 Everything that can make a unit fall back is decided before its first
 *     nrw_emit: after a record is emitted the unit must complete (there is no
 *     undo of a record). Validate every draw with ngu_emit_check first.
 *  R3 GU state lives in the unit's working copy u->s (an exact copy of ngu's
 *     five current blocks at nrw_unit_open). Edit it only with NRW_PUT /
 *     NRW_PUTN / nrw_set_enable, which also leave the touch marks the libgu
 *     setters would have left (ngu.c NGU_PUT: marked whether or not the value
 *     changed). Inherit what the replaced subtree does not set; never invent a
 *     framebuffer (RASTER fbp/zbp stay as inherited).
 *  R4 Records land where the guest would have drawn: nrw_emit is called at the
 *     guest's call point, never ngu_start. An object is native in every pass
 *     of a frame or in none: nrw_plan is stable within a frame.
 *  R5 vaddr/iaddr are the guest mesh addresses (identity for flashlight
 *     pairing, the W1 alpha memo, smoke); vaddr 0 = dropped. vertex_version 0
 *     means an arena copy; nonzero means an immutable shared copy, and the
 *     version comes from ngu_version_next (one namespace with the vertex
 *     cache). A shared host payload must outlive every record pointing at it:
 *     free it only through ngu_payload_retire (the grave) or never.
 *  R6 Batch-cursor records (rw189 FLAGS 0x20/0x40/0x80/0x100), MatFX env, morph,
 *     UV animation, sw-clip formats, prebuilt GE lists (resource+32), FLAGS
 *     0x396, non-default pipelines/tables/callbacks, unsupported vtypes and more
 *     than 8 bones fall back (decided in WP4's classify, before side effects).
 *  R7 Mode 0 (no ux0:data/sho_native/nrw.txt) is bit-identical to the build
 *     without NRW: a seam costs one load and a predictable branch
 *     (nrw_mode()), nothing else runs.
 *  R8 Threads: none. Everything here runs on the game's recording thread
 *     (CPU0) and is not reentrant: one unit is open at a time.
 *
 * Changing this header is a wide rebuild (every native-/bridge- object hashes
 * every .h of vita_game): it is frozen at NRW_ABI 1. Reserved words are for
 * additions that must not change any layout; a user must zero them. */
#ifndef SHO_NRW_H
#define SHO_NRW_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ngu.h"

#define NRW_ABI 1u

/* ---- status, modes, kinds, plans --------------------------------------- */
enum { NRW_FALLBACK = 0, NRW_DONE = 1 };   /* every WP function's result */
/* ux0:data/sho_native/nrw.txt, read once: "<mode> [<feature mask>]" (mask in
 * decimal or 0x hex, default all). No file or anything unreadable: 0. */
enum { NRW_MODE_OFF = 0, NRW_MODE_LIVE = 1, NRW_MODE_COMPARE = 2, NRW_MODE_LIVE_COMPARE = 3 };
/* Unit kinds = feature mask bits. A unit's kind is the OR of what it uses
 * (a lit static atomic is NRW_K_STATIC|NRW_K_LIGHTS); it runs native only
 * when every bit is enabled. */
enum { NRW_K_STATIC = 1u, NRW_K_LIGHTS = 2u, NRW_K_SKINNED = 4u, NRW_K_SECTORS = 8u, NRW_K_MATFX = 16u, NRW_K_ALL = 31u };
/* What WP4 does with one unit this frame (nrw_plan). */
enum { NRW_PLAN_GUEST = 0, NRW_PLAN_LIVE = 1, NRW_PLAN_COMPARE = 2 };
/* Comparator classes. EXACT: bytes equal. FLOAT: 4-byte floats, equal bits
 * or |a-b| <= 1e-4 * max(1,|a|,|b|) (NaN equals only the same bits).
 * COLOUR8: bytes, each within +-1. */
enum { NRW_C_EXACT = 0, NRW_C_FLOAT = 1, NRW_C_COLOUR8 = 2 };

/* ---- GU state as one struct ---------------------------------------------- */
/* ngu's five current blocks side by side (ngu.c's ngu_state_all is this
 * type). A touch mask has the same layout: per byte the bits a state write
 * set (0xFF for a field, single bits for enable flags). */
typedef struct { ngu_xform x; ngu_view v; ngu_light_block l; ngu_texture t; ngu_raster r; } nrw_state;
#define NRW_BLK_ALL ((1u << NGU_BLKS) - 1u)

/* ---- ngu entries (ngu.c, WP0) -------------------------------------------- */
/* A draw a native unit emits. */
enum { NRW_SRC_GUEST = 0, NRW_SRC_HOST = 1 };
typedef struct {
    uint8_t prim;            /* GU primitive 0..7 */
    uint8_t vsrc, isrc;      /* NRW_SRC_*: vertices / indices. GUEST vertices require GUEST indices */
    uint8_t reserved0;
    uint16_t count;          /* > 0 */
    uint16_t reserved1;
    uint32_t vtype;          /* as sceGuDrawArray (low 24 bits used); index format 3 is rejected */
    uint32_t vaddr, iaddr;   /* guest identities, always the guest mesh addresses (R5); vaddr != 0 */
    /* NRW_SRC_HOST vertices: the PSP-layout bytes, a whole number of vertices
     * (vertex_bytes % stride == 0) covering every referenced vertex (count, or
     * max index + 1). The record gets exactly the referenced bytes, as the
     * guest's draw would. vertex_version 0: copied into the list arena now;
     * nonzero (from ngu_version_next): shared, immutable, owner keeps it
     * alive (R5). NRW_SRC_GUEST: vertices/vertex_bytes/vertex_version unused,
     * ngu resolves vaddr exactly as ngu_draw_array does (vertex cache,
     * particle producers, in-list sharing). */
    const void *vertices; uint32_t vertex_bytes; uint64_t vertex_version;
    /* NRW_SRC_HOST indices: index_bytes == count * (1 or 2); always copied. */
    const void *indices; uint32_t index_bytes;
    uint32_t mesh, material, raster;   /* diagnostics only (mismatch lines, dumps) */
    uint32_t reserved[4];
} nrw_draw;
enum { NGU_EMIT_FAIL = 0, NGU_EMIT_OK = 1, NGU_EMIT_GATED = 2 };
/* Validation shared by the live and side paths: 1 when d can be recorded.
 * Outputs (any may be NULL): the index bytes to copy (host pointer, NULL when
 * not indexed), the record's vertex_bytes and index_bytes. Reads guest memory
 * only (GUEST sources); no state, no stats. */
int ngu_emit_check(const nrw_draw *d, const void **indices, uint32_t *vertex_bytes, uint32_t *index_bytes);
/* Live: record d with the block contents of s (not ngu's current blocks; those
 * stay as they are until ngu_state_apply). `dirty` has bit 1<<NGU_BLK_* for
 * every block that may differ from the previous emit's; a clean block reuses
 * the previous emit's frozen copy. Otherwise a block equal to the previous
 * emit's or to ngu's current block shares that frozen copy, else it is copied
 * into the arena. Same gates as ngu_draw_array (sceGuClear's sprites, the fog
 * mask redraw scope, the grab scope mark in copy[0]); a gated draw records
 * nothing and returns NGU_EMIT_GATED. Texture capture, ngu_stats and the
 * payload rules are the draw's. NGU_EMIT_FAIL: invalid (see ngu_emit_check;
 * nothing recorded) or out of memory (a count-0 record, list overflow: the
 * frame is not published, as with a failed ngu_draw_array). */
int ngu_emit_draw(const nrw_draw *d, const nrw_state *s, uint32_t dirty);
/* ngu's current blocks into *s. touch (sizeof(nrw_state) bytes, may be NULL)
 * gets the recording list's touch marks and *touch_live (may be NULL) 1 when
 * marks are being recorded now (a list is open and not finished). Read only. */
void ngu_state_snapshot(nrw_state *s, uint8_t *touch, int *touch_live);
/* The exit state of a unit: ngu's current blocks become s (a block that
 * changes loses its frozen copy, exactly as a setter edit), and touch (may be
 * NULL) is ORed into the recording list's marks when marks are being recorded,
 * with the list's per-block touched ranges grown to cover them. */
void ngu_state_apply(const nrw_state *s, const uint8_t *touch);
/* Where the recording list is now. ngu_list_since: the records added to the
 * same list since the mark, or NULL (*n = 0) when the list changed (ngu_start
 * in between, or no list at the mark). Read only. */
typedef struct { const void *list; uint32_t base, n, epoch; } ngu_mark;
ngu_mark ngu_list_mark(void);
const ngu_record *ngu_list_since(const ngu_mark *m, uint32_t *n);
/* The draw gates now. mask_open: inside the fog mask redraw scope the next
 * draw is still kept (its first one per publication); every later one is not. */
typedef struct { uint8_t in_clear, mask_scope, grab_on, mask_open; uint32_t reserved; } ngu_gate;
void ngu_gates(ngu_gate *g);
/* The decoded RAM image of a texture state. resolve = what a draw's texture
 * capture does (lookup, generation checks, decode, the P41 palette reach, the
 * per-frame texel budget and its stand-ins, LRU), with vtype's through-mode bit
 * deciding about stand-ins: returns 0 on failure, 1 otherwise; out->data is
 * NULL when the state has no RAM texture (texturing off, VRAM, unsupported).
 * peek = the cache entry a resolve would start from, without any side effect
 * (no decode, no stats, no LRU, no generation check): returns 1 when the state
 * names a RAM texture (out->version 0 if not cached), 0 when it names none. */
typedef struct { const void *data; uint32_t bytes; uint64_t version; } ngu_image_ref;
int ngu_image_resolve(const ngu_texture *t, const ngu_raster *r, uint32_t vtype, ngu_image_ref *out);
int ngu_image_peek(const ngu_texture *t, const ngu_raster *r, uint32_t vtype, ngu_image_ref *out);
/* The vertex cache's shared copy of `bytes` at vaddr and its version, or NULL;
 * no side effect, no generation check (the bytes may be stale: compare). */
const void *ngu_vcache_peek(uint32_t vaddr, uint32_t bytes, uint64_t *version);
/* A new vertex payload version: the vertex cache's own counter, so native and
 * cached versions never coincide. Never 0. */
uint64_t ngu_version_next(void);
/* Free a malloc'd shared payload once no list and no held or waiting frame
 * points at it (ngu's grave; swept at each direct list start). */
void ngu_payload_retire(void *p);
/* Called after each published frame when set (nrw_compare.c sets it in modes
 * 1-3; NULL in mode 0). */
extern void (*ngu_frame_hook)(void);

/* ---- units (nrw_emit.c, WP0) --------------------------------------------- */
typedef struct {
    uint32_t atomic, resource, mesh, material, raster;   /* guest addresses for reports */
    uint32_t reserved[3];
} nrw_ids;
/* Declared effects (R1). Guest writes commit in order (a later write over the
 * same bytes wins); cpu writes are byte ranges of psp_cpu_state
 * (offsetof(psp_cpu_state, v[5]), ...). cls: the comparator class. */
#define NRW_EXIT_WRITES 128u
#define NRW_EXIT_CPU 32u
#define NRW_EXIT_BYTES 8192u
typedef struct { uint32_t addr, bytes, off, cls; } nrw_exit_item;
typedef struct {
    uint32_t nw, nc, used, overflow;
    nrw_exit_item w[NRW_EXIT_WRITES];   /* addr = guest address */
    nrw_exit_item c[NRW_EXIT_CPU];      /* addr = byte offset in psp_cpu_state */
    uint8_t data[NRW_EXIT_BYTES];
} nrw_exit;
typedef struct nrw_side nrw_side;   /* private to nrw_emit.c */
typedef struct {
    uint32_t abi;                       /* NRW_ABI */
    uint32_t kind;                      /* NRW_K_* */
    int plan;                           /* NRW_PLAN_LIVE or NRW_PLAN_COMPARE */
    nrw_ids ids;
    nrw_state s;                        /* working state (R3) */
    uint8_t touch[sizeof(nrw_state)];   /* marks this unit left (R3) */
    uint32_t dirty;                     /* blocks edited since the last emit */
    uint32_t emitted, gated, failed;    /* nrw_emit results */
    nrw_exit exit;
    nrw_side *side;                     /* compare: the side stream; live: NULL */
    uint32_t reserved[16];
} nrw_unit;
/* Open a unit: u->s = ngu's current blocks, no marks, all blocks dirty, no
 * exits. NRW_PLAN_COMPARE records into the side stream (own arena; ngu's
 * lists, current blocks, caches and stats are not touched); use nrw_cmp_open
 * for that, which also snapshots for the mutation check. */
void nrw_unit_open(nrw_unit *u, uint32_t kind, const nrw_ids *ids, int plan);
/* Emit one draw with the unit's working state: NGU_EMIT_* (R2: check first). */
int nrw_emit(nrw_unit *u, const nrw_draw *d);
/* Declare an effect (R1); 0 when the exit buffer is full (u->exit.overflow
 * set: a unit that sees it before its first emit falls back, after it the
 * unit is counted failed). */
int nrw_exit_guest(nrw_unit *u, uint32_t addr, const void *src, uint32_t bytes, int cls);
int nrw_exit_cpu(nrw_unit *u, uint32_t offset, const void *src, uint32_t bytes, int cls);
/* Live only: ngu_state_apply(u->s, u->touch), then the declared guest writes
 * (psp_mem_write_block, stamped) and cpu writes, in order. 0 in compare. */
int nrw_unit_commit(nrw_unit *u);
/* Compare: the side stream's records and per-record meta
 * (mesh, material, raster, flags: NRW_META_TEXTURE = the state named a RAM
 * texture). A unit is ~14 KB: keep it static, never on the stack. */
typedef uint32_t nrw_meta[4];
#define NRW_META_TEXTURE 1u
const ngu_record *nrw_side_records(const nrw_unit *u, uint32_t *n);
const nrw_meta *nrw_side_meta(const nrw_unit *u);   /* one per side record, or NULL */
uint32_t nrw_side_overflow(const nrw_unit *u);      /* nonzero: the side stream lost something */
/* Working-state edits (R3). `field` is an lvalue inside u->s, b its block. */
static inline void nrw_touch_bytes(nrw_unit *u, const void *field, unsigned n){
    memset(u->touch + ((const uint8_t *)field - (const uint8_t *)&u->s), 0xFF, n);
}
#define NRW_PUT(u, b, field, value) do { const __typeof__(field) nrw_v_ = (value); nrw_touch_bytes((u), &(field), sizeof nrw_v_); \
    if (memcmp(&(field), &nrw_v_, sizeof nrw_v_)) { (u)->dirty |= 1u << (b); (field) = nrw_v_; } } while (0)
#define NRW_PUTN(u, b, dst, src, n) do { nrw_touch_bytes((u), (dst), (n)); \
    if (memcmp((dst), (src), (n))) { (u)->dirty |= 1u << (b); memcpy((dst), (src), (n)); } } while (0)
/* ngu_set_enable: only this bit is marked. */
static inline void nrw_set_enable(nrw_unit *u, int bit, int on){
    const uint32_t v = on ? u->s.r.enable | 1u << bit : u->s.r.enable & ~(1u << bit);
    if (v != u->s.r.enable) { u->dirty |= 1u << NGU_BLK_RASTER; u->s.r.enable = v; }
    u->touch[((const uint8_t *)&u->s.r.enable - (const uint8_t *)&u->s) + (bit >> 3)] |= (uint8_t)(1u << (bit & 7));
}

/* ---- switch, plan, compare (nrw_compare.c, WP0) -------------------------- */
extern int nrw_mode_v;               /* -1 until nrw.txt was read */
int nrw_config_load(void);           /* reads nrw.txt once; returns the mode */
static inline int nrw_mode(void){ const int m = nrw_mode_v; return __builtin_expect(m >= 0, 1) ? m : nrw_config_load(); }
uint32_t nrw_features(void);         /* the enabled kinds now */
void nrw_config_set(int mode, uint32_t mask);   /* tests and the debug menu */
/* NRW_PLAN_* for a unit of this kind and resource. Stable within a frame
 * (mode 3: every 32nd published frame is a compare frame); a kind disabled by
 * a mutation or a blacklisted resource is GUEST from then on. */
int nrw_plan(uint32_t kind, uint32_t resource);
/* Compare one unit, WP4's sequence: idempotent prepare (guest), then
 *   nrw_cmp_open(u,...)        snapshot serial, psp_cpu, ngu state and list;
 *                              opens u in compare plan (0: do not compare)
 *   status = native(u)         records into the side stream
 *   nrw_cmp_native_done(u,st)  mutation check (NRW CMP MUTATION: the kind is
 *                              disabled); 0: nothing to compare (mutation,
 *                              fallback, side overflow)
 *   guest subtree runs and is shown
 *   nrw_cmp_close(u)           records, exit blocks, touch marks, declared
 *                              guest and cpu exits; mismatches are reported,
 *                              dumped, and the resource is blacklisted.
 * nrw_cmp_native_done is called whenever nrw_cmp_open returned 1; the guest
 * runs in every case. nrw_cmp_close returns the mismatch count. */
int nrw_cmp_open(nrw_unit *u, uint32_t kind, const nrw_ids *ids);
int nrw_cmp_native_done(nrw_unit *u, int status);
int nrw_cmp_close(nrw_unit *u);
int nrw_blacklisted(uint32_t resource);
void nrw_blacklist_add(uint32_t resource);
/* Comparator primitives (also for the packages' host tests). nrw_cmp_bytes:
 * 1 equal under the class. nrw_cmp_records: compares native[0..nn) with
 * guest[0..gn), reports each mismatch (first per kind and field, rate
 * limited), returns the mismatch count; meta may be NULL. */
int nrw_cmp_bytes(int cls, const void *native, const void *guest, unsigned bytes);
unsigned nrw_cmp_records(uint32_t kind, const ngu_record *native, uint32_t nn, const ngu_record *guest, uint32_t gn,
                         const nrw_ids *ids, const nrw_meta *meta);
/* Two states field by field (what: "exit" in the harness). */
unsigned nrw_cmp_state(uint32_t kind, const char *what, const nrw_state *native, const nrw_state *guest, const nrw_ids *ids);
/* The block field tables: name, class, offset and size in nrw_state. */
typedef struct { const char *name; uint16_t off, bytes; uint8_t blk, cls; } nrw_field;
const nrw_field *nrw_fields(unsigned *n);
typedef struct {
    uint64_t units, equal, mismatched, records, mutations, fallbacks, abandoned, overflow;
    uint64_t tex_new, vbytes, vmemo, lines, dumps, blacklisted, frames, reports;
} nrw_cmp_stats;
const nrw_cmp_stats *nrw_cmp_counters(void);
void nrw_cmp_report(void);                         /* PERF NRW_CMP + PERF NRW_OLD now */
void nrw_cmp_set_sink(void (*sink)(const char *line));   /* default: stderr */
void nrw_cmp_set_dump_dir(const char *dir);        /* default ux0:data/sho_native */
void nrw_frame(void);                              /* ngu_frame_hook: frame count, 10 s reports */
/* PERF NRW_OLD: how often the entries NRW replaces still run (WP4 seams put
 * NRW_OLD_HIT(id) on each; ~0 in mode 1 proves the walk took over). */
enum {
    NRW_OLD_0896E108, NRW_OLD_0896B728, NRW_OLD_0896BCC8, NRW_OLD_RW189_BATCHES, NRW_OLD_08952790,
    NRW_OLD_089534A8, NRW_OLD_0896E3E0, NRW_OLD_0896C14C, NRW_OLD_RW_MATERIAL, NRW_OLD_RW_MESH_HEADER,
    NRW_OLD_DRAW_ARRAY, NRW_OLD_WORLD_SCENE, NRW_OLD_WORLD_DRAW, NRW_OLD_MATFX, NRW_OLD_SPARE0,
    NRW_OLD_SPARE1, NRW_OLD_SPARE2, NRW_OLD_SPARE3, NRW_OLD_SPARE4, NRW_OLD_SPARE5, NRW_OLD_N
};
extern uint32_t nrw_old_hits[NRW_OLD_N];
#define NRW_OLD_HIT(id) do { if (__builtin_expect(nrw_mode_v > 0, 0)) nrw_old_hits[(id)]++; } while (0)

/* ---- WP1 material + texture (nrw_texture.c) ------------------------------ */
enum {
    NRW_MAT_TEXTURED = 1u,     /* binds a raster (mesh flags & 0x84 and a texture with a raster) */
    NRW_MAT_ALTERNATE = 2u,    /* FLAGS & 2 chose the texture extension's alternate raster */
    NRW_MAT_TINT = 4u,         /* mesh flags 0x40: lit colours tinted by the material colour */
    NRW_MAT_UNSUPPORTED = 0x80000000u   /* reading found something WP1 does not do: fall back */
};
typedef struct {
    uint32_t addr;                      /* RpMaterial */
    uint32_t rgba;                      /* +4 */
    float ambient, specular, diffuse;   /* +12, +16, +20 */
    uint32_t texture, raster;           /* RwTexture, the raster drawn (alternate resolved), or 0 */
    uint32_t flags;                     /* NRW_MAT_* */
    /* sampler (089675C0 as n1_sampler_fields): wrap, filter word (>>24 set:
     * no filter word), the bits rw189 keeps for STATE+12.. */
    uint32_t wrap_u, wrap_v, filter, sampler_bits;
    /* raster (08967398 as n1_raster_fields): per level size word and address */
    uint32_t levels, clut_on, size[8], tbp[8], clut_addr, clut_blocks, format, swizzle;
    uint32_t reserved[8];
} nrw_material;
/* Pure: material at `material` as the mesh loop (0896BCC8 / 089534A8) would
 * bind it under mesh flags and the rw FLAGS word (08CF8298). NRW_FALLBACK
 * when anything is outside WP1 (out->flags has NRW_MAT_UNSUPPORTED). */
int nrw_material_read(uint32_t material, uint32_t mesh_flags, uint32_t rw_flags, nrw_material *out);
/* The light set a unit's meshes see (WP2 fills it, WP1 reads lit and the
 * world ambient as they will be after the lights, not from guest memory). */
typedef struct {
    uint32_t atomic;
    uint32_t lit;                       /* 08D8B4C0 as the mesh code reads it after the lights */
    uint32_t any;                       /* 0896E3E0's result: a light or the ambient matched */
    uint32_t used, count;               /* light state 08D856B0: used mask, directional slots */
    uint32_t slot_on;                   /* GE lights 0..3 enabled after the lights */
    ngu_lamp lamp[4];                   /* what the lights leave in LIGHT.light[] */
    float ambient[4]; uint32_t ambient_rgba, ambient_on;   /* 08D8D3E0.. after the sum */
    float world_ambient[4];             /* 08D8D3F0.., as ngu_rw_material reads it */
    uint32_t lights[16]; uint32_t nlights;   /* guest lights applied (their stamps) */
    uint32_t reserved[16];
} nrw_lightset;
/* Bind m for the next draws: the working LIGHT/TEX/RASTER edits of
 * ngu_rw_material + ngu_tex_sampler + ngu_tex_raster + the texture enable of
 * 0898255C/08982578 (cached at STATE+192), and the declared exits of the
 * raster LRU (088DE724) and the prelit reset (08969D50). ls may be NULL for
 * an unlit unit. */
int nrw_material_bind(nrw_unit *u, const nrw_material *m, uint32_t mesh_flags, const nrw_lightset *ls);
/* Mesh batch start (ngu_rw_mesh_header, the vertex-colour state its callees
 * read) and end (089676A0 + the STATE words rw189 writes after the loop from
 * the last material; last may be NULL). */
int nrw_mesh_begin(nrw_unit *u, uint32_t mesh_flags, const nrw_lightset *ls);
int nrw_mesh_end(nrw_unit *u, const nrw_material *last, uint32_t mesh_flags, const nrw_lightset *ls);

/* ---- WP4 unit description (filled by nrw_walk_classify) ------------------ */
typedef struct {
    uint32_t node, object, atomic, geometry, header, res_entry, frame, pipeline;
    uint32_t geometry_flags;            /* geometry +8 */
    uint32_t table[9];                  /* AllInOne private table node+0x14: instance .. render */
    uint32_t kind;                      /* NRW_K_* */
    uint32_t resource;                  /* blacklist key (the geometry header) */
    float ltm[16];                      /* the atomic's LTM rows (right, up, at, pos) */
    uint32_t ltm_keep;                  /* LTM flags & 0x20000: no matrix push */
    uint32_t reserved[16];
} nrw_unit_info;
/* The static mesh-batch loop's inputs (sho_render_static_mesh_batches). */
typedef struct { uint32_t base, count, clip_mode, camera, flags, tail, matrix, reserved[5]; } nrw_mesh_batch;

/* ---- WP2 static atomics + lights (nrw_static.c, nrw_light.c) ------------- */
/* Pure: hot_atomic_lights (0896E3E0) re-implemented: which lights reach the
 * atomic, slots, lamp parameters, the ambient sum and its packing. */
int nrw_lights_gather(const nrw_unit_info *info, nrw_lightset *out);
/* The lights' working LIGHT + enable edits and declared exits (stamps,
 * counters, GS cache, ambient block, VFPU leftovers). */
int nrw_lights_apply(nrw_unit *u, const nrw_lightset *ls);
/* T[8] 0896B728 for a static atomic: world matrix, classification, the mesh
 * batches through WP1 and nrw_emit. */
int nrw_static_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls);
/* One mesh batch loop (0896BCC8 / rw189 render_static_mesh_batches). */
int nrw_static_meshes(nrw_unit *u, const nrw_mesh_batch *b, const nrw_lightset *ls);

/* ---- WP3 skinned (nrw_skin.c) -------------------------------------------- */
typedef struct { uint32_t count, mask; ngu_m43 m[8]; uint32_t reserved[4]; } nrw_bones;
/* Pure: the bone matrices batch `batch` of a skinned atomic uploads (math as
 * skin_a4.inc, which stays untouched); NRW_FALLBACK for more than 8. */
int nrw_skin_bones(const nrw_unit_info *info, unsigned batch, nrw_bones *out);
/* T[8] 08952790 -> 089534A8 for a skinned atomic: bones into u->s.x, the
 * meshes through WP1 and nrw_emit. */
int nrw_skin_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls);

/* ---- WP4 walk driver (nrw_walk.c) ---------------------------------------- */
/* Before any side effect: may this unit run native, and its description. */
int nrw_walk_classify(uint32_t node, uint32_t object, nrw_unit_info *out);
/* Idempotent guest-side prepare (LTM sync, first-time instance, A4 pack);
 * may call guest code; runs before nrw_unit_open / nrw_cmp_open. */
int nrw_walk_prepare(nrw_unit_info *info);
/* The 0896E108 seam: NRW_DONE when the unit ran native (live) and *result is
 * the node's result; NRW_FALLBACK: the caller runs the guest node. */
int nrw_walk_atomic(uint32_t node, uint32_t object, uint32_t *result);
/* Once per frame from WP4's frame seam. */
void nrw_walk_frame(void);
#endif
