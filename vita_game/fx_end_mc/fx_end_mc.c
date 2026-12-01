/* FX-END (2026-11-20, round 2): effect end and release as Vita C (fx_end_mc.h).
 *
 * Call tree ported (REA pseudocode, sho-rea-decomp/seeded/functions; where Ghidra hid an
 * argument the generated MIPS was read, bringup/generated):
 *   08869E70 end loop: per done slot +0x4C(slot, +0x5C), then
 *   08869CB0 release(m, s): slots chained to s (+0x60) forgotten; +0x3C freed; particles
 *     088F1AF8(h, 3); type 3 (stage entry byte 0): fade object 0885F768 (+0x31 = 1, slot
 *     stays live) or 0885F6A8(o, 3); else bounds 0880B898(b, 3), world 08882374 >
 *     08964984, RpClumpDestroy 0895B704, type 2: free +0x38; live count -1; chained slot.
 *   RpClumpDestroy 0895B704: plugin destructors 08995A48 (clump registry 08CF8188),
 *     atomics 0895B3BC (registry 08CF8170, resource entry 089941AC > 08996524, geometry
 *     0895B2EC > 0895C604, frame link 0897C358, freelist), lights 0895A734 > 0895B830,
 *     0895D858, cameras 0895A778 > 0895B89C, 0897462C, frames 08976BB8 > 08976B70 >
 *     08976B1C (registry 08CF8738), clump freelist.
 *   Plugin destructors (every one the game registers on these five registries, REA
 *     registrations 0895B92C / 0895B8F8 / 0895D618 / 089745F8 / 08976FE0):
 *     clump 088E19C4, 08963F60 (identity); atomic 088E06D8 > 088DF590 (material
 *     animations), 08948158, 088F1FB4 > 088EEE28 > 088F1138 > 088F0FD0 > 088F0FAC,
 *     088EE9E0 (particle emitters), 08950704, 0894BD20, 08997BBC, 08963EA0 > 08963D88 >
 *     08963D08; light 0896A1EC, 0895A72C, 089584B8, 08964028 > 08963F68 > 08963CA4;
 *     camera 08963C4C > 08963954, 0895A704, 089584B8; frame 088E26FC, 089490D0 >
 *     0894999C (HAnim hierarchy), 089584B8 > 08958090 > 08957CEC (user data); default
 *     08995964 (identity, for the ones registered with none).
 *   Interpolator destroy 08945844 > 089454A0: the animation type's +0x30 with (anim, 0):
 *     0 or 088E5778 (compressed key cache release > 088E5578) for every scheme REA
 *     registers (089450E0 callers), except 0x1108 whose +0x30 is an uninitialised stack
 *     word (088E69B0): read at run time, see Boundary.
 *   Game heap free 089109DC / 08910A00 / 08910A90 (RwFree, engine +0x10C) > 08910934:
 *     small pool 08911350 (089112F0), medium pool 0891194C (08911630), newlib free
 *     089108BC > 088FD968 > 08906B8C (trim 08906E38, sbrk 089084A8 > 088F8C00).
 *     The interrupt lock 08907210 / 0890724C is left out: its counter returns to its value
 *     and no other code runs during the free (game thread, guest token held); the saved
 *     interrupt word 08D4CA84 is not written.
 *   RW freelist free (engine +0x11C) 089938A8 (> 08993874, RwFree of an empty block).
 * End callbacks (+0x4C): every function the game stores there (REA: 0886B134 copies
 *   cbs[3]; cbs tables built by 08861618, 088625A8, 08853190, 088CDDB8, 0880687C
 *   (characters' vtable +0xAC), 08806E24, 088200D4): 08861874, 088075A8 > 08806714,
 *   088075DC > 08806698, 08862038 > 08861E68, 08853FBC > 088518DC, 088CEF14 native;
 *   08820310 see Boundary. Recordings (172 *.shsim, 3002 FX_END): 08861874 1266,
 *   088075A8 914, 0 477, 08862038 220, 08853FBC 89, 08820310 1.
 *
 * Boundary (game code still called, single calls, counted):
 *   - 0895C17C geometry destroy, when the clone held the last reference of its geometry
 *     (clones share the effect model's geometry: 0895A390 > 0895B2EC adds a reference);
 *     the subtree is RenderWare geometry / material / texture / raster destruction
 *     (registries 08CF81B8 / 08CF81F0 / 08CF87A0 / 08CF8780 and the driver's raster
 *     destroy, engine +0x5C). sho_fxe_stats.geo_destroy_guest.
 *   - end callback 08820310: an enemy re-spawns its effect (088200D4 > the effect spawn
 *     0886B790 and the character vtable +0xAC): the spawn subsystem. stats.cb_guest.
 *   - an animation type's +0x30 that is neither 0 nor 088E5778 (only scheme 0x1108 can
 *     hold one). stats.anim_release_guest.
 * Host subsystems that own game objects get told, as when the game runs (vrw191b):
 *   - 08963D88 (atomic ties, from 08963EA0 and 08964838) goes through world_scene_native.c
 *     sho_ws_object_unlink when the host world scene is on: that scene routes 08963D88 /
 *     08963D08 / 08963DD8 / 08964C24 and keeps each atomic's ties in a host slot. Freeing
 *     the ties here left the slot naming freed ties; the next atomic at that address freed
 *     them again (double free into the tie freelist), a sector's tie list became a cycle and
 *     the world teardown 0896235C (teleport) walked it forever. stats.ws_unlinks / ties.
 *   - 088F1138 (particle set) tells ptx_native.c first (sho_ptx_set_forget, the observer
 *     its build routes on 088F1138). stats.ptx_forget.
 * Not reachable natively and checked once (sho_fxe_ready): RenderWare's RwFree and
 * freelist free are the functions above (set once in 08993D00 / 0897648C), every
 * destructor in the five registries is in the list above. Otherwise the native end is
 * off for the run and the caller keeps its old path (logged "FXEND OFF"). */
#include "fx_end_mc.h"
#if SHO_FIX_FXEND
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <stdio.h>

sho_fxe_stats_t sho_fxe_stats;
void svc_frame_dirty(uint32_t frame) __attribute__((weak));   /* services_mc: 08976C2C (weak: frame_dirty below without it) */

/* ---- game addresses ---------------------------------------------------------------- */
#define G_RW          0x08CF8634u   /* RenderWare engine instance */
#define G_POOL_SMALL  0x089F7A50u
#define G_POOL_MED    0x089F7A54u
#define G_STAT_SMALL  0x089F7A80u
#define G_STAT_MED    0x089F7A88u
#define G_REENT       0x089F5D54u   /* newlib _impure_ptr */
#define G_AV          0x089F5DE8u   /* malloc bins: bin i at G_AV + 8i (fd +8, bk +12) */
#define G_BINBLOCKS   0x089F5DECu
#define G_TOP         0x089F5DF0u   /* bin 1 = last remainder, its fd/bk at +8/+12 */
#define G_LASTREM     0x089F5DF0u
#define G_TRIM_THR    0x089F61F0u
#define G_TOP_PAD     0x089F61F4u
#define G_SBRK_BASE   0x089F61F8u
#define G_SBRKED      0x089F6204u
#define G_ERRNO_TMP   0x08D8CBC8u
#define G_BRK_CUR     0x08D4C700u
#define G_BRK_START   0x08D4C704u
#define G_BRK_END     0x08D4C708u
#define G_WORLD       0x089EF088u   /* the RpWorld effects are added to (08882374 arg) */
#define G_FADE_HOLD   0x089EECC4u   /* byte: type-3 fade objects are destroyed at once */
#define G_REGISTRY    0x089EE100u   /* owner registry, +8 list {+0 owner, +4 next} */
#define G_ATOMIC_GAME 0x089F5440u   /* offsets of plugin blocks (words) */
#define G_ATOMIC_PTX  0x089F56C0u
#define G_OFS_ATM_122 0x08CF7FE0u
#define G_OFS_ATM_116 0x08CF8084u
#define G_OFS_ATM_120 0x08CF8008u
#define G_OFS_WORLD_A 0x08CF827Cu   /* atomic: world block */
#define G_OFS_WORLD_C 0x08CF8280u   /* clump: world */
#define G_OFS_WORLD_L 0x08CF8284u   /* light: world */
#define G_OFS_WORLD_K 0x08CF8278u   /* camera: world block */
#define G_OFS_LIGHT   0x08CF81A4u   /* light: clump link */
#define G_OFS_CAMERA  0x08CF81A0u   /* camera: clump link */
#define G_OFS_HANIM   0x08D8D3D8u   /* frame: HAnim block; +4 its freelist (08D8D3DC) */
#define G_FL_HANIM    0x08D8D3DCu
#define G_E_TIES      0x08D7B09Cu   /* engine offsets of the freelists */
#define G_E_CLUMP     0x08D7AFA8u   /* +0 atomic, +4 clump */
#define G_E_LIGHT     0x08D7B008u
#define G_E_CAMERA    0x08D88BD0u
#define G_E_FRAME     0x08D88D28u
#define G_E_ARENA     0x08D8D470u
#define G_PTX_LIVE    0x089F56B4u
#define G_PTX_FREE    0x089F56A8u
#define G_PTX_COUNT   0x089F56ACu
#define G_KC_LIST     0x089F54B8u   /* compressed key cache (088E5778) */
#define G_KC_FREE     0x089F54BCu
#define G_KC_LIVE     0x089F54C0u
#define G_KC_BYTES    0x089F54C4u
#define G_KC_CLOCK    0x089F54C8u
#define REG_CLUMP     0x08CF8188u
#define REG_ATOMIC    0x08CF8170u
#define REG_LIGHT     0x08CF81D0u
#define REG_CAMERA    0x08CF85E8u
#define REG_FRAME     0x08CF8738u
#define FN_RWFREE     0x08910A90u
#define FN_FLFREE     0x089938A8u
#define FN_KEYCACHE   0x088E5778u
#define FN_GEO_DESTROY 0x0895C17Cu
#define CB_RESPAWN    0x08820310u

static inline uint32_t R(uint32_t a){ return psp_read32(a); }
static inline void W(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline uint8_t R8(uint32_t a){ return psp_read8(a); }
static inline void W8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline uint32_t engine(void){ return R(G_RW); }
/* a doubly linked {next +0, prev +4} entry at a out of its list */
static inline void unlink_np(uint32_t a){ const uint32_t next = R(a), prev = R(a + 4u); W(prev, next); W(next + 4u, prev); }

/* ======================================================================================
 * The game heap free
 * ====================================================================================== */
/* 088F8C00 sbrk on the heap set up at the first call (never 0 here: the memory freed
 * came from it); 089084A8 clears the errno word first */
static uint32_t heap_sbrk(int32_t incr){
    W(G_ERRNO_TMP, 0);
    if (!R(G_BRK_START)) return 0xFFFFFFFFu;
    const uint32_t cur = R(G_BRK_CUR), want = cur + (uint32_t)incr;
    if (R(G_BRK_START) <= want) {
        if (R(G_BRK_END) < want) return 0xFFFFFFFFu;
        W(G_BRK_CUR, want);
        return cur;
    }
    return 0xFFFFFFFFu;
}
/* 08906E38 malloc_trim: the top chunk handed back to sbrk in whole pages above pad */
static void heap_trim(uint32_t pad){
    const uint32_t top = R(G_TOP), top_size = R(top + 4u) & ~3u;
    const int32_t extra = (int32_t)(((top_size - pad + 0xFEFu) / 0x1000u - 1u) << 12);   /* divu, then a signed test */
    if (extra < 0x1000) return;
    if (heap_sbrk(0) != top + top_size) return;
    if (heap_sbrk(-extra) != 0xFFFFFFFFu) {
        W(top + 4u, (top_size - (uint32_t)extra) | 1u);
        W(G_SBRKED, R(G_SBRKED) - (uint32_t)extra);
        sho_fxe_stats.trims++;
        return;
    }
    const uint32_t now = heap_sbrk(0);
    if ((int32_t)(now - top) > 0xF) {
        W(G_SBRKED, now - R(G_SBRK_BASE));
        W(top + 4u, (now - top) | 1u);
    }
}
static unsigned heap_bin_index(uint32_t sz){
    const uint32_t t = sz >> 9;
    if (t == 0) return sz >> 3;
    if (t < 5) return (sz >> 6) + 0x38;
    if (t < 0x15) return t + 0x5B;
    if (t < 0x55) return (sz >> 12) + 0x6E;
    if (t < 0x155) return (sz >> 15) + 0x77;
    if (t < 0x555) return (sz >> 18) + 0x7C;
    return 0x7E;
}
static inline void chunk_unlink(uint32_t c){ const uint32_t fd = R(c + 8u), bk = R(c + 12u); W(fd + 12u, bk); W(bk + 8u, fd); }
/* 08906B8C _free_r: newlib (dlmalloc 2.6) chunk free with coalescing */
static void heap_dl_free(uint32_t mem){
    uint32_t p = mem - 8u;
    const uint32_t head = R(mem - 4u);
    uint32_t sz = head & ~1u;
    const uint32_t next = p + sz;
    uint32_t nextsz = R(next + 4u) & ~3u;
    const int prev_inuse = head & 1u;
    if (next == R(G_TOP)) {   /* into the top chunk */
        sz += nextsz;
        if (!prev_inuse) { const uint32_t prevsz = R(p); p -= prevsz; sz += prevsz; chunk_unlink(p); }
        W(p + 4u, sz | 1u);
        W(G_TOP, p);
        if (R(G_TRIM_THR) <= sz) heap_trim(R(G_TOP_PAD));
        return;
    }
    W(next + 4u, nextsz);   /* next's "previous in use" bit cleared */
    int islr = 0;
    if (!prev_inuse) {
        const uint32_t prevsz = R(p); p -= prevsz; sz += prevsz;
        if (R(p + 8u) == G_LASTREM) islr = 1; else chunk_unlink(p);
    }
    if (!(R(next + nextsz + 4u) & 1u)) {   /* next free: merged */
        sz += nextsz;
        if (!islr && R(next + 8u) == G_LASTREM) {   /* next was the last remainder: p takes its place */
            islr = 1;
            W(G_LASTREM + 8u, p); W(G_LASTREM + 12u, p);
            W(p + 12u, G_LASTREM); W(p + 8u, G_LASTREM);
        } else chunk_unlink(next);
    }
    W(p + 4u, sz | 1u);
    W(p + sz, sz);
    if (islr) return;
    if (sz < 0x200u) {
        const uint32_t idx = sz >> 3, bin = G_AV + idx * 8u, fd = R(bin + 8u);
        W(G_BINBLOCKS, R(G_BINBLOCKS) | 1u << ((idx >> 2) & 31u));
        W(p + 12u, bin); W(p + 8u, fd); W(bin + 8u, p); W(fd + 12u, p);
        return;
    }
    const uint32_t idx = heap_bin_index(sz), bin = G_AV + idx * 8u;
    uint32_t fd = R(bin + 8u), bk;
    if (fd == bin) {
        W(G_BINBLOCKS, R(G_BINBLOCKS) | 1u << ((idx >> 2) & 31u));
        bk = bin;
    } else {   /* sizes descend along fd: before the first one not larger */
        while (fd != bin && sz < (R(fd + 4u) & ~3u)) fd = R(fd + 8u);
        bk = R(fd + 12u);
    }
    W(p + 12u, bk); W(p + 8u, fd); W(bk + 8u, p); W(fd + 12u, p);
}
/* 08911350: the small pool (blocks <= 64 bytes in 512-byte pages); 1 = it was its block */
static int heap_small_free(uint32_t pool, uint32_t p){
    if (p < R(pool) || R(pool + 4u) <= p) return 0;
    const int32_t page = (int32_t)(p - R(pool)) >> 9;
    if (page < 0 || (int32_t)R(pool + 0x20u) <= page) return 0;
    const uint32_t bucket = R(R(pool + 12u) + (uint32_t)page * 8u + 4u);
    if (!bucket) return 0;
    W(p, R(bucket + 4u)); W(bucket + 4u, p);
    W(bucket + 0x18u, R(bucket + 0x18u) + 1u);
    W(bucket + 0x14u, R(bucket + 0x14u) - 1u);
    W(G_STAT_SMALL, R(G_STAT_SMALL) - R(bucket + 8u));
    return 1;
}
/* 0891194C: the medium pool (<= 1024 bytes, records hashed by 8 KiB of the arena) */
static int heap_medium_free(uint32_t pool, uint32_t p){
    if (p < R(pool) || R(pool + 4u) <= p) return 0;
    W(pool + 0x11Cu, R(pool + 0x11Cu) + 1u);
    const uint32_t head = R(pool + 16u) + ((p - R(pool)) >> 13) * 4u;
    uint32_t prev = 0;
    for (uint32_t rec = R(head); rec; prev = rec, rec = R(rec)) {
        if (R(rec + 8u) != p) continue;
        const uint32_t size = R(rec + 4u);
        if (prev) W(prev, R(rec)); else W(head, R(rec));
        const uint32_t cls = pool + ((uint32_t)((int32_t)size >> 4) + 6u) * 4u;
        W(p, R(cls)); W(cls, p);
        W(rec, R(pool + 12u)); W(pool + 12u, rec);
        W(G_STAT_MED, R(G_STAT_MED) - R(rec + 4u));
        return 1;
    }
    return 0;
}
void sho_fxe_heap_free(uint32_t p){
    if (!p) return;
    sho_fxe_stats.frees++;
    const uint32_t small = R(G_POOL_SMALL), medium = R(G_POOL_MED);
    if (small && heap_small_free(small, p)) { sho_fxe_stats.frees_small++; return; }
    if (medium && heap_medium_free(medium, p)) { sho_fxe_stats.frees_medium++; return; }
    sho_fxe_stats.frees_dl++;
    (void)G_REENT;   /* _free_r's reent: only for errno, which no step here sets */
    heap_dl_free(p);
}
#define rw_free sho_fxe_heap_free   /* engine +0x10C = 08910A90 (checked) */

/* 089938A8 RwFreeListFree: the entry's bit cleared; an empty block of a freelist with
 * flag 2 is unlinked and freed. Blocks {next +0, prev +4, bitmap +8}; fl +0 entry size,
 * +4 entries per block, +8 bitmap bytes, +0x10 block list, +0x18 flags. */
static void fl_free(uint32_t fl, uint32_t entry){
    sho_fxe_stats.fl_frees++;
    const uint32_t bytes = R(fl + 8u), list = fl + 0x10u;
    uint32_t blk = R(list);
    for (;; blk = R(blk)) {
        if (blk == list) return;
        const uint32_t lo = blk + bytes + 8u;
        if (lo <= entry && entry <= lo + R(fl + 4u) * R(fl)) break;
    }
    const uint32_t idx = (entry - (blk + bytes + 8u)) / R(fl), at = blk + 8u + (idx >> 3);
    W8(at, (uint8_t)(R8(at) & ~(0x80u >> (idx & 7u))));
    if (!(R(fl + 0x18u) & 2u)) return;
    for (uint32_t k = 0; k < bytes; k++) if (R8(blk + 8u + k)) return;
    const uint32_t next = R(blk), prev = R(blk + 4u);
    W(prev, next); W(next + 4u, prev);
    sho_fxe_stats.fl_blocks++;
    rw_free(blk);
}
static uint32_t eng_fl(uint32_t ofs_var, uint32_t plus){ const uint32_t e = engine(); return R(e + R(ofs_var) + plus); }

/* ======================================================================================
 * RenderWare objects
 * ====================================================================================== */
static void dtor_call(uint32_t fn, uint32_t object, uint32_t offset, uint32_t size);
/* 08995A48: the registry's destructors, last registered first */
static void registry_deinit(uint32_t reg, uint32_t object){
    for (uint32_t e = R(reg + 0x14u); e; e = R(e + 0x34u)) dtor_call(R(e + 0x24u), object, R(e), R(e + 4u));
}
/* 0897C358: an object (atomic, light, camera) off its frame's object list */
static void frame_object_unlink(uint32_t o){ if (R(o + 4u)) unlink_np(o + 8u); }

/* 088E5578(entry, 1): the cache list rebuilt (reversed), the entry's memory freed and
 * the entry to the free list. Called by 088E5778 only for heap-allocated entries. */
static void keycache_drop(uint32_t entry){
    uint32_t list = R(G_KC_LIST);
    W(G_KC_LIST, 0);
    while (list) {
        const uint32_t x = list;
        list = R(x);
        if (x == entry) {
            rw_free(R(x + 16u));   /* byte +0x14 set: RwFree (08911F1C is the other kind's) */
            W(x, R(G_KC_FREE)); W(G_KC_FREE, x);
        } else { W(x, R(G_KC_LIST)); W(G_KC_LIST, x); }
    }
    if (!R(G_KC_LIST)) W(G_KC_CLOCK, 0);
}
/* 088E5778(anim, 0): one reference of a compressed animation's key cache dropped */
static void keycache_release(uint32_t anim){
    const uint32_t refs = R(anim + 0x14u), n = R(refs) - 1u;
    W(refs, n);
    if (n) return;
    W(G_KC_LIVE, R(G_KC_LIVE) - 1u);
    W(G_KC_CLOCK, R(G_KC_CLOCK) + 1u);
    W(G_KC_BYTES, R(G_KC_BYTES) - R(anim + 4u) * R(R(anim) + 8u));
    uint32_t e = R(G_KC_LIST);
    for (unsigned guard = 0; R(e + 4u) != anim && guard < 100000u; guard++) e = R(e);
    W8(e + 8u, 0); W(e + 12u, R(G_KC_CLOCK)); W(anim + 16u, 0);
    if (R8(e + 0x14u)) keycache_drop(e);
}
/* 08945844 RtAnimInterpolatorDestroy: the animation type's release (+0x30)(anim, 0), free */
static void interp_destroy(uint32_t ip){
    sho_fxe_stats.interps++;
    const uint32_t anim = R(ip);
    if (anim) {
        const uint32_t fn = R(R(anim) + 0x30u);
        if (fn == FN_KEYCACHE) keycache_release(anim);
        else if (fn) { const uint32_t a[2] = { anim, 0 }; sho_fxe_stats.anim_release_guest++; psp_call_guest(fn, a, 2); }
    }
    rw_free(ip);
}
/* 0894999C RpHAnimHierarchyDestroy */
static void hanim_destroy(uint32_t h){
    const uint32_t parent = R(h + 20u), flags = R(h);
    if (!(flags & 1u)) { if (!(flags & 2u)) rw_free(R(h + 12u)); rw_free(R(h + 16u)); }
    W(h + 12u, 0); W(h + 8u, 0); W(h + 16u, 0);
    interp_destroy(R(h + 32u));
    fl_free(R(G_FL_HANIM), h);
    if (parent) W(parent + R(G_OFS_HANIM) + 4u, 0);
}
/* 08957CEC / 08958090: a user data array {count, entries of 16: +0 name, +4 type, +8 n, +12 data} */
static void userdata_entry(uint32_t e){
    if (R(e)) { rw_free(R(e)); W(e, 0); }
    uint32_t p = R(e + 12u);
    if (R(e + 4u) == 3u) for (int32_t i = 0; i < (int32_t)R(e + 8u); i++) if (R(p + 4u * (uint32_t)i)) rw_free(R(p + 4u * (uint32_t)i));
    p = R(e + 12u);
    if (p) { rw_free(p); W(e + 12u, 0); }
}
static void userdata_destroy(uint32_t u){
    if (R(u + 4u)) {
        for (int32_t i = 0; i < (int32_t)R(u); i++) userdata_entry(R(u + 4u) + 16u * (uint32_t)i);
        rw_free(R(u + 4u));
    }
    W(u + 4u, 0); W(u, 0);
}
/* 088DF590: the game's material animation block of an atomic */
static void matanim_destroy(uint32_t p){
    if (!p) return;
    const int32_t n1 = (int32_t)R(p + 4u), n0 = (int32_t)R(p);
    for (int32_t i = 0; i < n0; i++) {
        const uint32_t o = 4u * (uint32_t)i;
        if (R(R(p + 8u) + o)) { interp_destroy(R(R(p + 8u) + o)); W(R(p + 8u) + o, 0); }
        for (unsigned j = 0; j < 2; j++) if (R(R(p + 12u + 4u * j) + o)) { interp_destroy(R(R(p + 12u + 4u * j) + o)); W(R(p + 12u + 4u * j) + o, 0); }
    }
    for (int32_t i = 0; i < n1; i++) {
        const uint32_t o = 4u * (uint32_t)i;
        if (R(R(p + 20u) + o)) { interp_destroy(R(R(p + 20u) + o)); W(R(p + 20u) + o, 0); }
        for (unsigned j = 0; j < 2; j++) if (R(R(p + 24u + 4u * j) + o)) { interp_destroy(R(R(p + 24u + 4u * j) + o)); W(R(p + 24u + 4u * j) + o, 0); }
    }
    if (R(p + 36u)) { rw_free(R(p + 36u)); W(p + 36u, 0); }
    rw_free(p);
}
/* 088F1138: a particle store back to the pool (088F0FD0 > 088F0FAC per block), freed */
void sho_ptx_set_forget(uint32_t set) __attribute__((weak));   /* ptx_native.c: its observer of 088F1138 */
static void ptx_store_destroy(uint32_t x){
    if (sho_ptx_set_forget) { sho_ptx_set_forget(x); sho_fxe_stats.ptx_forget++; }
    W(x + 12u, 0); W(x + 8u, 0);
    for (uint32_t q; (q = R(x + 32u)) != 0;) {
        W(x + 32u, R(q));
        W(q, R(G_PTX_FREE)); W(G_PTX_FREE, q); W(G_PTX_COUNT, R(G_PTX_COUNT) - 1u);
    }
    W(x + 20u, 0);
    W(G_PTX_LIVE, R(G_PTX_LIVE) - 1u);
    rw_free(x);
}
/* 088EEE28: an emitter tree of an atomic */
static void emitter_destroy(uint32_t p, unsigned depth){
    if (depth > 256u) return;
    if (R(p + 16u)) emitter_destroy(R(p + 16u), depth + 1u);
    if (R(p + 20u)) emitter_destroy(R(p + 20u), depth + 1u);
    if (R(p)) { ptx_store_destroy(R(p)); W(p, 0); }
    if (R(p + 36u)) rw_free(R(p + 36u));   /* 088EE9E0 */
    W(p + 36u, 0); W(p + 16u, 0); W(p + 20u, 0);
    rw_free(p);
}
/* 08963D08 / 08963CA4: a world sector tie {owner link +0, sector link +12, +8, +20} */
static void tie_free_atomic(uint32_t tie){
    if (!R(tie + 8u) || !R(tie + 20u)) return;
    unlink_np(tie + 12u); unlink_np(tie);
    fl_free(eng_fl(G_E_TIES, 0), tie);
}
static void tie_free_light(uint32_t tie){
    unlink_np(tie + 12u); unlink_np(tie);
    fl_free(eng_fl(G_E_TIES, 4u), tie);
}
static void atomic_ties(uint32_t a){   /* 08963D88 */
    const uint32_t head = a + 100u;
    for (uint32_t l = R(head); l != head;) { const uint32_t tie = l - 12u; l = R(l); tie_free_atomic(tie); sho_fxe_stats.ties++; }
}
/* 08963D88 as the game runs it: with the host world scene on (world_scene_native.c routes
 * 08963D88 / 08963D08 / 08963DD8 / 08964C24) an atomic's ties are owned by its host slot,
 * so they go through it (vrw191b; freeing them here left the slot naming freed ties: double
 * free on the next placement at that address, cyclic sector list, hang in 0896235C). */
int sho_ws_object_unlink(uint32_t object) __attribute__((weak));
static void atomic_unlink(uint32_t a){
    if (sho_ws_object_unlink && sho_ws_object_unlink(a)) { sho_fxe_stats.ws_unlinks++; return; }
    atomic_ties(a);
}
static void light_ties(uint32_t l){   /* 08963F68 */
    const uint32_t head = l + 44u;
    for (uint32_t k = R(head); k != head;) { const uint32_t tie = k - 12u; k = R(k); tie_free_light(tie); }
}
/* the destructors of the five registries */
enum { D_IDENT = 1, D_KNOWN = 2 };
static int dtor_known(uint32_t fn){
    switch (fn) {
    case 0x08995964u: case 0x088E19C4u: case 0x08963F60u: case 0x08997BBCu: case 0x0896A1ECu: case 0x0895A72Cu: case 0x0895A704u: case 0x088E26FCu:
    case 0x088E06D8u: case 0x08948158u: case 0x088F1FB4u: case 0x08950704u: case 0x0894BD20u: case 0x08963EA0u:
    case 0x089584B8u: case 0x08964028u: case 0x08963C4Cu: case 0x089490D0u:
        return 1;
    }
    return 0;
}
static void dtor_call(uint32_t fn, uint32_t o, uint32_t offset, uint32_t size){
    (void)size;
    switch (fn) {
    case 0x08995964u: case 0x088E19C4u: case 0x08963F60u: case 0x08997BBCu: case 0x0896A1ECu: case 0x0895A72Cu: case 0x0895A704u: case 0x088E26FCu:
        return;   /* identity */
    case 0x088E06D8u: {   /* the game's atomic block: material animations */
        const uint32_t b = R(o + R(G_ATOMIC_GAME) + 0x14u);
        if (b) matanim_destroy(b);
        return;
    }
    case 0x08948158u: {
        const uint32_t e = o + R(G_OFS_ATM_122);
        if (R(e)) { rw_free(R(e)); W(e, 0); }
        if (R(e + 4u)) { rw_free(R(e + 4u)); W(e + 4u, 0); }
        W(e + 8u, 0);
        return;
    }
    case 0x088F1FB4u: {
        const uint32_t x = R(o + R(G_ATOMIC_PTX) + 4u);
        if (x) emitter_destroy(x, 0);
        return;
    }
    case 0x08950704u: if (R(o + R(G_OFS_ATM_116))) W(o + R(G_OFS_ATM_116), 0); return;
    case 0x0894BD20u: W(o + R(G_OFS_ATM_120), 0); return;
    case 0x08963EA0u: {
        const uint32_t ext = o + R(G_OFS_WORLD_A);
        atomic_unlink(o);
        W(o + 0x10u, R(ext + 4u));   /* the render callback the world block kept */
        return;
    }
    case 0x089584B8u: userdata_destroy(o + offset); return;
    case 0x08964028u: light_ties(o); return;
    case 0x08963C4Cu: {
        const uint32_t e = o + R(G_OFS_WORLD_K);
        if (R(e)) rw_free(R(e));   /* 08963954 */
        W(e, 0); W(e + 4u, 0); W(e + 8u, 0);
        W(o + 0x18u, R(e + 0x10u)); W(o + 0x1Cu, R(e + 0x14u)); W(o + 0x10u, R(e + 0x18u));
        return;
    }
    case 0x089490D0u: {   /* the frame's HAnim block */
        const uint32_t ext = o + R(G_OFS_HANIM), h = R(ext + 4u);
        if (h) {
            for (int32_t i = 0; i < (int32_t)R(h + 4u); i++) W(R(h + 16u) + 16u * (uint32_t)i + 12u, 0);
            if (R(h + 20u) == o) hanim_destroy(h);
            W(ext + 4u, 0);
        }
        W(ext, 0xFFFFFFFFu);
        return;
    }
    }
    sho_fxe_stats.unknown_dtor++;   /* sho_fxe_ready rules this out */
}

/* 08996524: a resource arena block back, merged with free neighbours */
static void arena_free(uint32_t b){
    const uint32_t h = b - 0x20u;
    W(b - 0x10u, 0);
    const uint32_t prev = R(b - 0x18u), next = R(b - 0x1Cu), arena = R(h);
    const uint32_t hint = R(arena + 4u);
    if (!hint || h < hint) W(arena + 4u, h);
    uint32_t cur = h;
    if (prev && !(R(prev + 16u) & 1u)) {
        W(prev + 4u, next);
        if (next) W(next + 8u, prev);
        W(prev + 12u, R(b - 0x14u) + R(prev + 12u) + 0x20u);
        cur = prev;
    }
    if (next && !(R(next + 16u) & 1u)) {
        const uint32_t after = R(next + 4u);
        W(cur + 4u, after);
        if (after) W(R(next + 4u) + 8u, cur);
        W(cur + 12u, R(next + 12u) + R(cur + 12u) + 0x20u);
    }
}
/* 089941AC RwResourcesFreeResEntry (the destroy notify is 0 for every entry: its only
 * allocator 08994400 is called with 0) */
static void resentry_destroy(uint32_t r){
    if (R(r + 20u)) sho_fxe_stats.unknown_dtor++;
    if (R(r + 16u)) W(R(r + 16u), 0);
    if (!R(r)) { rw_free(R(r - 4u)); return; }
    unlink_np(r);
    const uint32_t arena = engine() + R(G_E_ARENA);
    W(arena + 4u, R(arena + 4u) - R(r + 8u));
    arena_free(R(r - 4u));
}
/* 0895C604 RpGeometryDestroy: one reference less; the last one destroys (Boundary) */
static void geometry_release(uint32_t g){
    sho_fxe_stats.geo_release++;
    const int32_t rc = (int16_t)psp_read16(g + 14u) - 1;
    if (rc >= 1) { psp_write16(g + 14u, (uint16_t)rc); return; }
    if (R(g + 0x58u)) resentry_destroy(R(g + 0x58u));
    psp_write16(g + 14u, (uint16_t)((int16_t)psp_read16(g + 14u) - 1));
    const uint32_t a[1] = { g };
    sho_fxe_stats.geo_destroy_guest++;
    psp_call_guest(FN_GEO_DESTROY, a, 1);
}
/* 08976C2C RwFrameUpdateObjects */
static void frame_dirty(uint32_t f){
    if (svc_frame_dirty) { svc_frame_dirty(f); return; }
    const uint32_t root = R(f + 0xA0u);
    const uint8_t flags = R8(root + 3u);
    if (!(flags & 3u)) {
        const uint32_t head = engine() + 0xBCu, first = R(head);
        W(root + 8u, first); W(root + 12u, head); W(first + 4u, root + 8u); W(head, root + 8u);
    }
    W8(root + 3u, (uint8_t)(flags | 3u));
    W8(f + 3u, (uint8_t)(R8(f + 3u) | 0xCu));
}
/* 0895B3BC RpAtomicDestroy */
static void atomic_destroy(uint32_t a){
    sho_fxe_stats.atomics++;
    registry_deinit(REG_ATOMIC, a);
    if (R(a + 20u)) resentry_destroy(R(a + 20u));
    const uint32_t g = R(a + 24u);   /* 0895B2EC(a, 0, 0) */
    if (g) {
        geometry_release(g);
        W(a + 24u, 0);
        const uint32_t f = R(a + 4u);
        if (f && R(a + R(G_OFS_WORLD_A))) frame_dirty(f);
    }
    frame_object_unlink(a);
    fl_free(eng_fl(G_E_CLUMP, 0), a);
}
/* 08976BB8 RwFrameDestroyHierarchy: children first, each frame's plugins, dirty list, freelist */
static void frame_destroy_tree(uint32_t f, unsigned depth){
    if (!f || depth > 512u) return;
    for (uint32_t c = R(f + 0x98u); c;) { const uint32_t next = R(c + 0x9Cu); frame_destroy_tree(c, depth + 1u); c = next; }
    sho_fxe_stats.frames++;
    registry_deinit(REG_FRAME, f);
    if (R8(f + 3u) & 3u) unlink_np(f + 8u);
    fl_free(eng_fl(G_E_FRAME, 0), f);
}
/* 0895B704 RpClumpDestroy */
static void clump_destroy(uint32_t c){
    sho_fxe_stats.clumps++;
    registry_deinit(REG_CLUMP, c);
    for (uint32_t head = c + 8u, l = R(head); l != head;) { const uint32_t a = l - 64u; l = R(l); atomic_destroy(a); }
    for (uint32_t head = c + 16u, l = R(head); l != head;) {
        const uint32_t light = l - 4u - R(G_OFS_LIGHT);
        l = R(l);
        sho_fxe_stats.lights++;
        const uint32_t rec = light + R(G_OFS_LIGHT);   /* 0895B830 */
        unlink_np(rec + 4u); W(rec + 8u, 0); W(rec + 4u, 0); W(rec, 0);
        registry_deinit(REG_LIGHT, light);   /* 0895D858 */
        frame_object_unlink(light);
        fl_free(eng_fl(G_E_LIGHT, 0), light);
    }
    for (uint32_t head = c + 24u, l = R(head); l != head;) {
        const uint32_t cam = l - 4u - R(G_OFS_CAMERA);
        l = R(l);
        sho_fxe_stats.cameras++;
        const uint32_t rec = cam + R(G_OFS_CAMERA);   /* 0895B89C */
        unlink_np(rec + 4u); W(rec + 8u, 0); W(rec + 4u, 0); W(rec, 0);
        registry_deinit(REG_CAMERA, cam);   /* 0897462C */
        frame_object_unlink(cam);
        fl_free(eng_fl(G_E_CAMERA, 0), cam);
    }
    if (R(c + 4u)) frame_destroy_tree(R(c + 4u), 0);
    fl_free(eng_fl(G_E_CLUMP, 4u), c);
}
/* 08882374 > 08964984 RpWorldRemoveClump (only when the clump is in a world) */
static void world_remove_clump(uint32_t c){
    const uint32_t ext = c + R(G_OFS_WORLD_C), world = R(ext);
    if (!world) return;
    W(world + 0x24u, R(world + 0x24u) - 1u);
    uint32_t next = R(c + 0x20u);
    if (c + 0x20u == R(world + 0x28u)) { W(world + 0x28u, next); next = R(c + 0x20u); }
    W(R(c + 0x24u), next); W(next + 4u, R(c + 0x24u));
    for (uint32_t head = c + 8u, l = R(head); l != head;) {   /* 08964080 > 08964838 */
        const uint32_t a = l - 64u;
        l = R(l);
        const uint32_t ao = a + R(G_OFS_WORLD_A);
        if (R(ao) == world) { atomic_unlink(a); W(ao, 0); }
    }
    for (uint32_t head = c + 16u, l = R(head); l != head;) {   /* 08964100 > 08964BB4 */
        const uint32_t light = l - 4u - R(G_OFS_LIGHT);
        l = R(l);
        const uint32_t lo = light + R(G_OFS_WORLD_L);
        if (R(lo) == world) { W(lo, 0); light_ties(light); unlink_np(light + 0x34u); }
    }
    for (uint32_t head = c + 24u, l = R(head); l != head;) {   /* 08964180 > 089647A4 */
        const uint32_t cam = l - 4u - R(G_OFS_CAMERA);
        l = R(l);
        const uint32_t e = cam + R(G_OFS_WORLD_K);
        if (R(e + 12u) == world) { W(e + 12u, 0); W(e + 8u, 0); }
    }
    W(ext, 0);
}

/* ======================================================================================
 * The effect's own parts
 * ====================================================================================== */
static void bounds_destroy(uint32_t b){   /* 0880B898(b, 3) */
    for (uint32_t n; (n = R(b + 8u)) != 0;) { W(b + 8u, R(n)); sho_fxe_heap_free(R(n + 12u)); sho_fxe_heap_free(n); }
    sho_fxe_heap_free(b);
}
static void particles_destroy(uint32_t h){   /* 088F1AF8(h, 3) */
    rw_free(R(h + 8u));
    sho_fxe_heap_free(h);
}
static void fade_destroy(uint32_t o){   /* 0885F6A8(o, 3) */
    for (unsigned k = 0; k < 2; k++) {
        const uint32_t p = R(o + 0x1Cu + 4u * k);
        if (p) { sho_fxe_heap_free(R(p + 16u)); sho_fxe_heap_free(R(p)); sho_fxe_heap_free(p); }
    }
    const uint32_t clump = R(o + 0x24u);
    world_remove_clump(clump);
    clump_destroy(clump);
    const uint32_t x = R(o + 0x28u);
    if (x) { interp_destroy(R(x + 8u)); sho_fxe_heap_free(x); }   /* 0885F0E8(x, 3) */
    sho_fxe_heap_free(o);
}
/* 08869CB0 */
static void release(uint32_t m, uint32_t s, unsigned depth){
    if (!R(s) || depth > 96u) return;
    sho_fxe_stats.releases++;
    if (depth) sho_fxe_stats.chained++;
    for (uint32_t k = 0, t = m + 0x3C0Cu; k < 0x60u; k++, t += 0x6Cu) if (R(t) && R(t + 0x60u) == s) W(t + 0x60u, 0);
    if (R(s + 0x3Cu)) { sho_fxe_heap_free(R(s + 0x3Cu)); W(s + 0x3Cu, 0); }
    const uint32_t entry = R(s + 0x24u) + (uint32_t)R8(s + 0x28u) * 4u;
    if (R(s + 0x20u)) { particles_destroy(R(s + 0x20u)); W(s + 0x20u, 0); }
    const uint8_t type = R8(entry + 4u);
    if (type == 3u) {
        const uint32_t o = R(s + 0x38u);
        if (o) {
            if (!R8(G_FADE_HOLD) && !R8(o + 0x32u)) {   /* 0885F768: fades out, the slot stays */
                W8(o + 0x31u, 1);
                if (R(s + 0x60u)) release(m, R(s + 0x60u), depth + 1u);
                return;
            }
            fade_destroy(o);
            W(s + 0x38u, 0);
        }
        W(s, 0);
    } else {
        const uint32_t clone = R(s + 4u);
        if (R(s + 12u)) { bounds_destroy(R(s + 12u)); W(s + 12u, 0); }
        if (clone) { world_remove_clump(clone); clump_destroy(clone); }
        if (type == 2u) sho_fxe_heap_free(R(s + 0x38u));
        W(s, 0);
    }
    W(m + 0x6490u, R(m + 0x6490u) - 1u);
    if (R(s + 0x60u)) release(m, R(s + 0x60u), depth + 1u);
}
void sho_fxe_release(uint32_t manager, uint32_t slot){ release(manager, slot, 0); }

/* ---- end callbacks (+0x4C)(slot, user) ---------------------------------------------- */
static uint32_t owner_registered(uint32_t user){   /* 08807440 > 08806790 */
    const uint32_t reg = R(G_REGISTRY);
    for (uint32_t n = R(reg + 8u), guard = 0; n && guard < 65536u; n = R(n + 4u), guard++) if (R(n) == user) return user;
    return 0;
}
static void owner_list_remove(uint32_t owner, uint32_t list, uint32_t count_at, uint32_t slot){   /* 08806714 / 08806698 */
    const uint32_t count = R(owner + count_at);
    int32_t found = -1;
    for (uint32_t i = 0; i < count; i++) if (R(owner + list + 4u * i) == slot) { found = (int32_t)i; break; }
    if (found < 0) return;
    const int32_t last = (int32_t)count - 1;
    if (last > 0 && found < last) W(owner + list + 4u * (uint32_t)found, R(owner + list + 4u * (uint32_t)last));
    W(owner + count_at, (uint32_t)last);
}
void sho_fxe_end_callback(uint32_t slot){
    const uint32_t fn = R(slot + 0x4Cu), user = R(slot + 0x5Cu);
    if (!fn) return;
    sho_fxe_stats.callbacks++;
    switch (fn) {
    case 0x08861874u: W(user + 4u, 0); return;
    case 0x088075A8u: if (owner_registered(user)) owner_list_remove(user, 0x1DCu, 0x21Cu, slot); return;
    case 0x088075DCu: if (owner_registered(user)) owner_list_remove(user, 0x234u, 0x24Cu, slot); return;
    case 0x08862038u:
        if (R(user + 0x44u) == slot) { W8(user + 0x50u, 0); W(user + 0x4Cu, 0); W(user + 0x44u, 0); W(user + 0x48u, 0); }
        return;
    case 0x08853FBCu: if (user && R(user + 0xD8u) == slot) W(user + 0xD8u, 0); return;
    case 0x088CEF14u: W(user + 0x180u, 0); return;
    }
    /* 08820310 (the enemy's effect spawned again) or a function REA does not show */
    const uint32_t a[2] = { slot, user };
    sho_fxe_stats.cb_guest++;
    psp_call_guest(fn, a, 2);
}

/* ---- the one-time check ---------------------------------------------------------------- */
static int fxe_state;   /* 0 unchecked, 1 ok, -1 off */
int sho_fxe_ready(void){
    if (fxe_state) return fxe_state > 0;
    const uint32_t e = engine();
    int ok = e && R(e + 0x10Cu) == FN_RWFREE && R(e + 0x11Cu) == FN_FLFREE;
    static const uint32_t regs[5] = { REG_CLUMP, REG_ATOMIC, REG_LIGHT, REG_CAMERA, REG_FRAME };
    uint32_t bad = 0;
    for (unsigned k = 0; k < 5 && ok; k++)
        for (uint32_t x = R(regs[k] + 0x14u), guard = 0; x && guard < 64u; x = R(x + 0x34u), guard++)
            if (!dtor_known(R(x + 0x24u))) { ok = 0; bad = R(x + 0x24u); }
    if (!e) return 0;   /* RenderWare not up yet: ask again later */
    fxe_state = ok ? 1 : -1;
    fprintf(stderr, "FXEND %s rwfree=%08X flfree=%08X dtor=%08X\n", ok ? "ON" : "OFF", (unsigned)R(e + 0x10Cu), (unsigned)R(e + 0x11Cu), (unsigned)bad);
    return ok;
}
int sho_fxe_end(uint32_t manager, const uint32_t *done, unsigned n){
    if (!sho_fxe_ready()) return 0;
    for (unsigned k = 0; k < n; k++) {
        sho_fxe_end_callback(done[k]);
        release(manager, done[k], 0);
        sho_fxe_stats.ends++;
    }
    if (n && !(sho_fxe_stats.ends & 0xFFu) )
        fprintf(stderr, "PERF FXEND ends=%llu releases=%llu chained=%llu cbs=%llu frees=%llu small=%llu medium=%llu dl=%llu trims=%llu clumps=%llu atomics=%llu "
            "frames=%llu interps=%llu geo=%llu geo_guest=%llu anim_guest=%llu cb_guest=%llu unknown=%llu fl=%llu fl_blocks=%llu ws_unlinks=%llu ties=%llu ptx_forget=%llu\n",
            (unsigned long long)sho_fxe_stats.ends, (unsigned long long)sho_fxe_stats.releases, (unsigned long long)sho_fxe_stats.chained,
            (unsigned long long)sho_fxe_stats.callbacks, (unsigned long long)sho_fxe_stats.frees, (unsigned long long)sho_fxe_stats.frees_small,
            (unsigned long long)sho_fxe_stats.frees_medium, (unsigned long long)sho_fxe_stats.frees_dl, (unsigned long long)sho_fxe_stats.trims,
            (unsigned long long)sho_fxe_stats.clumps, (unsigned long long)sho_fxe_stats.atomics, (unsigned long long)sho_fxe_stats.frames,
            (unsigned long long)sho_fxe_stats.interps, (unsigned long long)sho_fxe_stats.geo_release, (unsigned long long)sho_fxe_stats.geo_destroy_guest,
            (unsigned long long)sho_fxe_stats.anim_release_guest, (unsigned long long)sho_fxe_stats.cb_guest, (unsigned long long)sho_fxe_stats.unknown_dtor,
            (unsigned long long)sho_fxe_stats.fl_frees, (unsigned long long)sho_fxe_stats.fl_blocks,
            (unsigned long long)sho_fxe_stats.ws_unlinks, (unsigned long long)sho_fxe_stats.ties, (unsigned long long)sho_fxe_stats.ptx_forget);
    return 1;
}
#else
int sho_fxe_end(uint32_t manager, const uint32_t *done, unsigned n){ (void)manager; (void)done; (void)n; return 0; }
int sho_fxe_ready(void){ return 0; }
#endif
