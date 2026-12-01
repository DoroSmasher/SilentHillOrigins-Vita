/* Core split P3 (2026-11-20): the world sectors of a scene pass.
 *
 * Today each visible sector with polygons of a scene pass runs, on the game thread, the guest chain
 *   089621B8 world->+0x68  ->  0894EAF0 RpPVS  ->  0894EF40 the PVS bit  ->  089625BC RW default  ->
 *   0898C3C0 RxPipelineExecute  ->  0896F36C the sector node  (08962A80 the owning world;
 *   T[7] 0896F254 = vrw_game_sector_lights, T[8] 0896B728 = vrw_game_mesh_render -> meshes() -> vrw_mesh_draw)
 * (world.md section 1). Here it is two halves:
 *
 *   CPU0 (sw_snapshot_*, inside world_scene_native.c's walks): what the chain decides and the writes the game needs.
 *     - the PVS answer (0894EAF0/0894EF40): the sector's bit in the view sector's map; hidden = no geometry and no
 *       objects (world_scene_native.c:511 skips them on keep == 0);
 *     - 0896F36C's entry test: no entry, or its serial differs from the mesh header's (world flag 0x1000000 off):
 *       the guest chain runs for that sector (089941AC + the instancer T[0] 089681D4: world.md W12, rare);
 *     - the resource arena LRU touch of the entry (world.md W11: without it 08994400 evicts the sectors' entries
 *       first and 089941AC zeroes sector+0x34);
 *     - the lights (0896F254 as vrw_game_sector_lights, vrw_game.c:643) and the materials' values, as of now;
 *     - one sp_sector in the packet pointing at the sector's resident copy.
 *   CPU1 (sw_draw_pass): per sector vrw_lights_set + per mesh vrw_mesh_draw, filled as meshes() fills them
 *     (vrw_game.c:454-510 for a sector: type 0xFF, no world matrix, receiver, no MatFX), from the packet and the
 *     resident copies only.
 *
 * Resident copies (sw_copy): per sector, its entry's mesh records, vertices, indices and mesh matrix copied into host
 * memory on CPU0 the first time the sector is drawn with a live entry, per world (zone) in a map. A copy is
 * immutable once made; when the entry changes (new address, serial, mesh count, the per-frame check finds other
 * bytes) a new copy is made and the old one retires: it is freed when the packet two opens later is opened, so no
 * packet CPU1 may still draw points at it (scene_packet.h:21 ring of two). The driver keys its own GPU copies by the
 * guest addresses (me.key / index_key / entry, vrw_mesh.c:512), exactly as meshes() gives them, so the guest path
 * (the passes that fall back) and this one share them.
 *
 * Passes taken: the main scene passes 089655D0 with flags 0x68 (street, 08880008 at 0888006C), 0x28 (0887FC08 at
 * 0887FC34) and, since round 2, the room's picture 0x69 (0887FC84 at 0887FD00: INTROROAD and the indoor zones; lit
 * while the room function runs, sw_room), and the plain world render 08962B78 if the integrator hooks it (it does not:
 * its objects are drawn inline). Not taken (counted, guest as today): the room's light map 0x82 (skipped under the
 * driver before it gets here, flash293.c), the fog mask 0x83 (skipped natively, world_scene_native.c:481; its walk
 * by sho_vrw_maskwalk_skip), the lamp views 0x32B / 0x38 (0884641C: 08846984 does nothing under the driver,
 * vrw_game_spot.inc header), a nested pass, any other kind. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#include "../vrw/vrw_driver.h"
#include "scene_world.h"
#include "sp_time.h"   /* vrw210: SPT_VERIFY */

#if SHO_VRW

/* ---- the game's addresses (world.md section 2) ---- */
#define SW_ENGINE        0x08CF8634u   /* engine: +0 camera, +4 world */
#define SW_FLAGS         0x08CF8298u   /* the pass's render mode, read by meshes() (vrw_game.c:438) */
#define SW_PVS_WORLD     0x08D8D400u   /* the world RpPVS serves */
#define SW_PVS_WORLD_EXT 0x08D8D404u   /* its world plugin offset: +0x14 on, +0x28 the saved sector callback */
#define SW_PVS_SECTOR_EXT 0x08D8D408u  /* sector plugin offset: +0 the sector's bit index */
#define SW_PVS_VIEW      0x08D8D430u   /* the view sector's PVS data: +0xC its visibility map */
#define SW_PIPES_EXT     0x08D8D468u   /* engine offset of the pipeline table: +0x40 the sectors' default */
#define SW_ARENA_EXT     0x08D8D470u   /* engine offset of the resource arena: +0x24 the "touched" list anchor */
#define SW_LIGHT_EXT     0x08D856B0u   /* light plugin offset: exponent, k0, k1, k2 */
#define SW_FN_PVS        0x0894EAF0u
extern int sho_cam3p_free(void) __attribute__((weak));   /* pvs73: frame_mc/cam3p.inc, 1 while the free camera is shown */
#define SW_FN_DEFAULT    0x089625BCu
#define SW_FN_NODE       0x0896F36Cu
#define SW_FN_LIGHTS     0x0896F254u
#define SW_FN_MESHES     0x0896B728u

/* ---- limits ---- */
#define SW_WORLDS     4u
#define SW_MATS       8192u           /* material values a packet holds (one per drawn mesh) */
#define SW_LIGHTSETS  512u            /* distinct sector light sets a packet holds */
#define SW_NO_LIGHTS  0xFFFFu
#define SW_BUDGET     (24u << 20)     /* host bytes of resident copies (vertices + indices); a street zone's drawn
                                       * sectors are a few MB (world.md: ~200 meshes a picture) */
#define SW_IDLE_SEQ   8u              /* a copy not drawn for this many packets may go when the budget is full */
#define SW_REPORT     600u

/* ---- guest memory, CPU0 only (the project's psp_mem_ptr; NULL-safe: a bad pointer gives 0, never a fault) ---- */
static const void *gspan(uint32_t a, uint32_t n){ return a && n ? psp_mem_ptr(a & PSP_ADDR_MASK, n) : NULL; }
static uint32_t g32(uint32_t a){ const uint32_t *p = gspan(a, 4u); return p ? *p : 0u; }
static uint16_t g16(uint32_t a){ const uint16_t *p = gspan(a, 2u); return p ? *p : 0u; }
static float gf(uint32_t a){ const float *p = gspan(a, 4u); return p ? *p : 0.0f; }
static void gw32(uint32_t a, uint32_t v){
    uint32_t *p = a ? psp_mem_ptr(a & PSP_ADDR_MASK, 4u) : NULL;
    if (p) { *p = v; psp_mem_mark_write(a & PSP_ADDR_MASK, 4u); }
}

/* ---- resident copies ---- */
typedef struct {
    uint32_t key, ikey, mat;           /* the guest vertex / index addresses (driver cache keys) and material */
    uint32_t prim, vtype, count, nverts, vbytes, ibytes;
    const uint8_t *vtx, *idx;          /* host copies (idx NULL: the format has no indices) */
} sw_mesh;
struct sw_copy {
    uint32_t sector, res, header;      /* identity of what was copied: sector, its entry, its mesh header */
    uint16_t serial, nall;             /* entry +0x1C serial, +0x1E mesh count as copied */
    uint32_t nmesh, skipped;           /* meshes kept; meshes meshes() would have skipped (vrw_mesh_skipped) */
    const float *mesh_matrix;          /* NULL or mm */
    float mm[16];
    sw_mesh *mesh;
    uint8_t *data;
    uint32_t bytes, used_seq, retire_seq;
    uint8_t stale;
    struct sw_copy *next;              /* the retired list */
};
typedef struct sw_copy sw_copy;
typedef struct {
    uint32_t world, root, used_seq, verify_at;
    uint32_t *key; sw_copy **val; unsigned cap, count;   /* sector -> copy, open addressing, key 0 = free */
} sw_world;
static sw_world SW[SW_WORLDS];
static sw_copy *sw_retired;
static uint32_t sw_seq, sw_bytes, sw_copies;

/* ---- per-packet tables: found by the packet's address (the ring's two packets are fixed objects) ---- */
typedef struct { uint32_t raster, filter; float ka, kd; uint8_t colour[4]; } sw_mat;
typedef struct { const sp_frame *owner; uint32_t frame, seq, nmat, nlight; sw_mat *mat; vrw_lights *light; } sw_ext;
static sw_ext SX[2];

/* ---- statistics ---- */
enum { SWF_KIND, SWF_ROOM, SWF_NESTED, SWF_NO_WORLD, SWF_CALLBACK, SWF_PVS_WORLD, SWF_PVS_MAP, SWF_PIPELINE, SWF_RING,
       SWF_ZONE, SWF_NOT_OPEN, SWF_OWN_PIPE, SWF_PVS_INDEX, SWF_NO_ENTRY, SWF_SERIAL, SWF_BUILD, SWF_BUDGET,
       SWF_SECTORS_FULL, SWF_MATS_FULL, SWF_LIGHTS_FULL, SWF_N };
static const char *const sw_why_name[SWF_N] = { "kind", "room_light_map", "nested", "no_world", "callback", "pvs_world", "pvs_map",
    "pipeline", "ring", "zone", "not_open", "own_pipe", "pvs_index", "no_entry", "serial", "build", "budget",
    "sectors_full", "mats_full", "lights_full" };
static struct {
    uint64_t passes, plain, sectors, meshes, hidden, empty, touched, built, rebuilt, retired, freed, verified, missed,
             evicted, frames, why[SWF_N];
} S;   /* CPU0's */
static struct { volatile uint32_t passes, sectors, meshes, off_target, no_ext; } S1;   /* CPU1's, only grows */
static uint32_t s1_last[5];

/* ---- the sector map of a world ---- */
static unsigned sw_hash(uint32_t k, unsigned cap){ k ^= k >> 15; k *= 0x2c1b3c6du; k ^= k >> 12; return k & (cap - 1u); }
static void sw_put(sw_world *W, uint32_t k, sw_copy *v);
static int sw_grow(sw_world *W){
    const unsigned old = W->cap; uint32_t *ok = W->key; sw_copy **ov = W->val;
    const unsigned cap = old ? old * 2u : 512u;
    uint32_t *nk = calloc(cap, sizeof *nk); sw_copy **nv = calloc(cap, sizeof *nv);
    if (!nk || !nv) { free(nk); free(nv); return 0; }
    W->key = nk; W->val = nv; W->cap = cap; W->count = 0;
    for (unsigned i = 0; i < old; i++) if (ok[i]) sw_put(W, ok[i], ov[i]);
    free(ok); free(ov);
    return 1;
}
static void sw_put(sw_world *W, uint32_t k, sw_copy *v){
    unsigned i = sw_hash(k, W->cap);
    while (W->key[i] && W->key[i] != k) i = (i + 1u) & (W->cap - 1u);
    if (!W->key[i]) { W->key[i] = k; W->count++; }
    W->val[i] = v;
}
static sw_copy *sw_get(const sw_world *W, uint32_t k){
    if (!W->cap) return NULL;
    for (unsigned i = sw_hash(k, W->cap); W->key[i]; i = (i + 1u) & (W->cap - 1u)) if (W->key[i] == k) return W->val[i];
    return NULL;
}
static void sw_del(sw_world *W, uint32_t k){
    if (!W->cap) return;
    unsigned i = sw_hash(k, W->cap);
    while (W->key[i] && W->key[i] != k) i = (i + 1u) & (W->cap - 1u);
    if (!W->key[i]) return;
    W->key[i] = 0; W->val[i] = NULL; W->count--;
    for (unsigned j = (i + 1u) & (W->cap - 1u); W->key[j]; j = (j + 1u) & (W->cap - 1u)) {   /* backward shift */
        const uint32_t k2 = W->key[j]; sw_copy *v2 = W->val[j];
        W->key[j] = 0; W->val[j] = NULL; W->count--; sw_put(W, k2, v2);
    }
}

/* ---- copy lifetime: retire now, free when no packet can point at it ---- */
static void sw_retire(sw_copy *c){
    c->retire_seq = sw_seq; c->next = sw_retired; sw_retired = c; S.retired++;
}
static void sw_free_copy(sw_copy *c){
    sw_bytes -= c->bytes; sw_copies--; S.freed++;
    free(c->data); free(c->mesh); free(c);
}
/* A copy retired while packet `seq` T was filled may be in that packet and in any packet filled before it. It is
 * freed when every packet is either the one being opened now (sp_open handed it back drawn, scene_cpu1.c sp_reclaim),
 * filled after T (it cannot point at a retired copy), or drawn / free (state 4 / 0, scene_cpu1.c header). This does
 * not depend on the order CPU1 draws the two packets in. */
static int sw_packet_done_after(const sp_frame *opening, uint32_t tag){
    for (unsigned i = 0; i < 2u; i++) {
        const sp_frame *o = SX[i].owner;
        if (!o || o == opening || SX[i].seq > tag) continue;
        const uint32_t st = __atomic_load_n(&o->state, __ATOMIC_ACQUIRE);
        if (st != 0u && st != 4u) return 0;
    }
    return 1;
}
static void sw_collect(const sp_frame *opening){
    sw_copy **pp = &sw_retired;
    while (*pp) {
        sw_copy *c = *pp;
        if (c->retire_seq < sw_seq && sw_packet_done_after(opening, c->retire_seq)) { *pp = c->next; sw_free_copy(c); }
        else pp = &c->next;
    }
}
static void sw_world_clear(sw_world *W){
    for (unsigned i = 0; i < W->cap; i++) if (W->key[i] && W->val[i]) sw_retire(W->val[i]);
    free(W->key); free(W->val);
    memset(W, 0, sizeof *W);
}

/* ---- zones: one resident world per live guest world, rebuilt when its split tree changes (the same identity
 * world_scene_native.c:212 uses: address + root +0x1C) ---- */
int sw_zone_load(uint32_t world){
    if (!world) return -1;
    const uint32_t root = g32(world + 0x1Cu);
    int slot = -1;
    for (unsigned w = 0; w < SW_WORLDS; w++) if (SW[w].world == world) {
        if (SW[w].root == root) { SW[w].used_seq = sw_seq; return (int)w; }
        sw_world_clear(&SW[w]); slot = (int)w; break;
    }
    if (slot < 0) for (unsigned w = 0; w < SW_WORLDS && slot < 0; w++) if (!SW[w].world) slot = (int)w;
    if (slot < 0) {   /* all four in use: the one drawn longest ago goes (its copies retire, nothing is lost) */
        unsigned old = 0;
        for (unsigned w = 1; w < SW_WORLDS; w++) if (SW[w].used_seq < SW[old].used_seq) old = w;
        sw_world_clear(&SW[old]); slot = (int)old;
    }
    sw_world *W = &SW[slot];
    W->world = world; W->root = root; W->used_seq = sw_seq;
    if (!sw_grow(W)) { memset(W, 0, sizeof *W); return -1; }
    return slot;
}
void sw_zone_drop(uint32_t world){
    for (unsigned w = 0; w < SW_WORLDS; w++) if (SW[w].world == world) sw_world_clear(&SW[w]);
}

/* the budget: copies of worlds' sectors not drawn for SW_IDLE_SEQ packets retire */
static void sw_evict_idle(void){
    for (unsigned w = 0; w < SW_WORLDS; w++) {
        sw_world *W = &SW[w];
        for (unsigned i = 0; i < W->cap; ) {
            sw_copy *c = W->key[i] ? W->val[i] : NULL;
            if (c && c->used_seq + SW_IDLE_SEQ < sw_seq) { sw_retire(c); sw_del(W, W->key[i]); S.evicted++; continue; }   /* the shift may move another key into i */
            i++;
        }
    }
}

/* ---- building a copy: the entry's meshes as meshes() reads them (vrw_game.c:442-466), copied ---- */
static size_t sw_align(size_t n){ return (n + 15u) & ~(size_t)15u; }
static sw_copy *sw_build(uint32_t sector, uint32_t res, uint32_t header, unsigned *why){
    const uint16_t nall = g16(res + 0x1Eu);
    const uint32_t n = nall > 1024u ? 1024u : nall;   /* meshes() reads at most 1024 (vrw61, vrw_game.c:447) */
    sw_copy *c = calloc(1, sizeof *c);
    sw_mesh *mesh = calloc(n ? n : 1u, sizeof *mesh);
    if (!c || !mesh) { free(c); free(mesh); *why = SWF_BUILD; return NULL; }
    c->skipped = nall - n;
    size_t bytes = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t *rec = gspan(res + 0x20u + 32u * i, 32u);   /* +4 material, +0C prim, +10 vtype, +14 count, +18 idx, +1C vtx */
        if (!rec) { free(c); free(mesh); *why = SWF_BUILD; return NULL; }
        sw_mesh *m = &mesh[c->nmesh];
        memset(m, 0, sizeof *m);
        m->mat = rec[1]; m->prim = rec[3]; m->vtype = rec[4]; m->count = rec[5]; m->ikey = rec[6]; m->key = rec[7];
        if (!m->key || !m->count || m->count > 0x40000u) { c->skipped++; continue; }
        const uint32_t ib = vrw_mesh_index_bytes(m->vtype);
        const uint8_t *gi = ib && m->ikey ? gspan(m->ikey, m->count * ib) : NULL;
        m->nverts = vrw_mesh_vertex_count(m->vtype, gi, m->count);
        const uint32_t stride = vrw_mesh_vertex_stride(m->vtype);
        if (!stride || !m->nverts || m->nverts > 65536u) { c->skipped++; continue; }
        m->vbytes = m->nverts * stride; m->ibytes = gi ? m->count * ib : 0u;
        /* meshes() hands a NULL vertex pointer on to the driver (counted there as bad data, nothing drawn): here the
         * mesh is not copied and counted with the skipped ones */
        if (!gspan(m->key, m->vbytes)) { c->skipped++; continue; }
        bytes += sw_align(m->vbytes) + sw_align(m->ibytes);
        c->nmesh++;
    }
    if (sw_bytes + bytes > SW_BUDGET) sw_evict_idle();
    if (sw_bytes + bytes > SW_BUDGET) { free(c); free(mesh); *why = SWF_BUDGET; return NULL; }
    uint8_t *data = bytes ? malloc(bytes) : NULL;
    if (bytes && !data) { free(c); free(mesh); *why = SWF_BUDGET; return NULL; }
    size_t at = 0;
    for (uint32_t i = 0; i < c->nmesh; i++) {
        sw_mesh *m = &mesh[i];
        memcpy(data + at, gspan(m->key, m->vbytes), m->vbytes); m->vtx = data + at; at += sw_align(m->vbytes);
        if (m->ibytes) { memcpy(data + at, gspan(m->ikey, m->ibytes), m->ibytes); m->idx = data + at; at += sw_align(m->ibytes); }
    }
    /* the resource's mesh matrix after the records (record word 0x12 of the full count; applied unless its identity
     * flag 0x20000 is set: vrw_game.c:448-452) */
    const uint32_t mm = g32(res + 0x20u + 32u * nall + 0x48u);
    const float *gm = mm && !(g32(mm + 0x0Cu) & 0x20000u) ? gspan(mm, 64u) : NULL;
    if (gm) { memcpy(c->mm, gm, sizeof c->mm); c->mesh_matrix = c->mm; }
    c->sector = sector; c->res = res; c->header = header; c->serial = g16(res + 0x1Cu); c->nall = nall;
    c->mesh = mesh; c->data = data; c->bytes = (uint32_t)bytes; c->used_seq = sw_seq;
    sw_bytes += c->bytes; sw_copies++; S.built++;
    return c;
}
/* one copy a packet is compared with the guest's bytes (the driver does the same for its copies, vrw_mesh.c:524):
 * a change no serial showed makes the copy stale; it is rebuilt the next time it is drawn */
/* vrw210: at most SW_VERIFY_BYTES of guest bytes a packet. The old check compared one whole copy (every mesh's vertices
 * and indices, ~115 KB on average at TO_TH: 6 copies, 693 KB) each packet; now the same comparison goes on where it stopped,
 * mesh by mesh, byte range by byte range, over the next packets. The cursor names the copy by its world, slot and pointer
 * and restarts when that slot no longer holds it (retired, rebuilt or stale). */
#ifndef SW_VERIFY_BYTES
#define SW_VERIFY_BYTES 8192u
#endif
static struct { const sw_world *w; unsigned slot; const sw_copy *c; uint32_t mesh, off; int ix; } SV;   /* ix: 0 vertices, 1 indices */
static void sw_verify_one(void){
    sw_world *W = NULL;
    for (unsigned w = 0; w < SW_WORLDS; w++) if (SW[w].world && (!W || SW[w].used_seq > W->used_seq)) W = &SW[w];
    if (!W || !W->cap) return;
    sw_copy *c = NULL;
    if (SV.w == W && SV.slot < W->cap && W->key[SV.slot] && W->val[SV.slot] == SV.c && !SV.c->stale) c = W->val[SV.slot];
    if (!c) {   /* the next copy in slot order, from the start */
        for (unsigned n = 0; n < W->cap && !c; n++) {
            const unsigned i = (W->verify_at + n) & (W->cap - 1u);
            sw_copy *q = W->key[i] ? W->val[i] : NULL;
            if (!q || q->stale) continue;
            W->verify_at = i + 1u;
            if (g32(q->sector + 0x34u) != q->res || g16(q->res + 0x1Cu) != q->serial) return;   /* rebuilt at its next draw anyway */
            c = q; SV.w = W; SV.slot = i; SV.c = q; SV.mesh = 0; SV.off = 0; SV.ix = 0;
        }
        if (!c) return;
    } else if (g32(c->sector + 0x34u) != c->res || g16(c->res + 0x1Cu) != c->serial) { SV.c = NULL; return; }
    uint32_t budget = SW_VERIFY_BYTES;
    while (budget && SV.mesh < c->nmesh) {
        const sw_mesh *m = &c->mesh[SV.mesh];
        const uint32_t total = SV.ix ? m->ibytes : m->vbytes;
        if (SV.off >= total) {   /* this range is done: the indices next, or the next mesh */
            if (!SV.ix && m->ibytes) SV.ix = 1; else { SV.ix = 0; SV.mesh++; }
            SV.off = 0;
            continue;
        }
        const uint32_t n = total - SV.off < budget ? total - SV.off : budget;
        const uint32_t key = SV.ix ? m->ikey : m->key;
        const uint8_t *host = (const uint8_t *)(SV.ix ? m->idx : m->vtx);
        const void *g = gspan(key + SV.off, n);
        if (!g || memcmp(g, host + SV.off, n)) { c->stale = 1; S.missed++; SV.c = NULL; return; }
        SV.off += n; budget -= n;
    }
    if (SV.mesh >= c->nmesh) { S.verified++; SV.c = NULL; }   /* the whole copy compared equal */
}

/* ---- per-packet tables ---- */
static sw_ext *sw_ext_of(const sp_frame *f, int create){
    for (unsigned i = 0; i < 2u; i++) if (SX[i].owner == f) return &SX[i];
    if (!create) return NULL;
    for (unsigned i = 0; i < 2u; i++) if (!SX[i].owner) {
        sw_ext *x = &SX[i];
        x->mat = malloc(SW_MATS * sizeof *x->mat); x->light = malloc(SW_LIGHTSETS * sizeof *x->light);
        if (!x->mat || !x->light) { free(x->mat); free(x->light); x->mat = NULL; x->light = NULL; return NULL; }
        x->owner = f;
        return x;
    }
    return NULL;   /* a third packet object: not the ring scene_packet.h describes */
}

static void C_reset(void);
static void sw_report(void){
    const uint32_t now[5] = { S1.passes, S1.sectors, S1.meshes, S1.off_target, S1.no_ext };
    char why[512]; size_t at = 0; why[0] = 0;
    for (unsigned r = 0; r < SWF_N; r++) if (S.why[r] && at < sizeof why) {
        const int k = snprintf(why + at, sizeof why - at, " %s=%llu", sw_why_name[r], (unsigned long long)S.why[r]);
        if (k > 0) at += (size_t)k;
    }
    fprintf(stderr, "SPLIT WORLD frames=%llu passes=%llu plain=%llu sectors=%llu meshes=%llu hidden=%llu empty=%llu touched=%llu"
            " copies=%u kb=%u built=%llu rebuilt=%llu retired=%llu freed=%llu evicted=%llu verified=%llu missed=%llu"
            " cpu1_passes=%u cpu1_sectors=%u cpu1_meshes=%u cpu1_off_target=%u cpu1_no_ext=%u fallback:%s\n",
            (unsigned long long)S.frames, (unsigned long long)S.passes, (unsigned long long)S.plain, (unsigned long long)S.sectors,
            (unsigned long long)S.meshes, (unsigned long long)S.hidden, (unsigned long long)S.empty, (unsigned long long)S.touched,
            (unsigned)sw_copies, (unsigned)(sw_bytes >> 10), (unsigned long long)S.built, (unsigned long long)S.rebuilt, (unsigned long long)S.retired,
            (unsigned long long)S.freed, (unsigned long long)S.evicted, (unsigned long long)S.verified, (unsigned long long)S.missed,
            (unsigned)(now[0] - s1_last[0]), (unsigned)(now[1] - s1_last[1]), (unsigned)(now[2] - s1_last[2]),
            (unsigned)(now[3] - s1_last[3]), (unsigned)(now[4] - s1_last[4]),
            at ? why : " none");
    memcpy(s1_last, now, sizeof now);
    memset(&S, 0, sizeof S);
}

void sw_frame_open(sp_frame *f){
    sw_ext *x = sw_ext_of(f, 1);
    if (!x) { S.why[SWF_RING]++; return; }
    sw_seq++;
    C_reset();   /* a pass left open (a path without sw_snapshot_pass_end) must not turn every later pass into "nested" */
    x->frame = f->frame; x->seq = sw_seq; x->nmat = 0; x->nlight = 0;
    sw_collect(f);
    { const uint64_t t = spt_now(); sw_verify_one(); SPT_ADD(SPT_VERIFY, t); }
    if (++S.frames >= SW_REPORT) sw_report();
}

/* ---- CPU0: the pass ---- */
/* room_on of vrw_game_room.inc (static in the pinned vrw_game.c): the room function 0887FC84 runs. The integrator
 * calls sw_room(1) / sw_room(0) where stage_diag.c:178 calls vrw_game_room(1) / (0). */
static int sw_room_on;
void sw_room(int on){ sw_room_on = on != 0; }
static struct {
    int active;
    sp_frame *f; sp_pass *p; sw_ext *x;
    int wi, plain, room;
    uint32_t engine, world_flags, owner_flags, pvs_on, map, sector_ext;
} C;
static void C_reset(void){ if (C.active) S.why[SWF_NOT_OPEN]++; C.active = 0; }
static int sw_fail(unsigned why){ S.why[why]++; return 0; }

int sw_snapshot_pass(sp_frame *f, sp_pass *p, uint32_t world, uint32_t site, int plain){
    /* told by the flags: in the generated code each of 0x28 / 0x68 / 0x69 / 0x82 / 0x83 / 0x32B / 0x38 has one
                   * call site (0887FC34 / 0888006C / 0887FD00 / 0887FDF0 / 08880128 / 08846708 / 08846720) */
    if (C.active) return sw_fail(SWF_NESTED);   /* an object callback of 08962B78 began a pass: its sectors would break the outer pass's run */
    if (!f || !p) return sw_fail(SWF_NOT_OPEN);
    const uint32_t mode = g32(SW_FLAGS);
    /* round 2: the room's picture 0x69 (0887FC84 at 0887FD00, ra 0887FD08) is taken. What differs from the street's
     * pass is only the lighting: vrw_mode_unlit (vrw_game_spot.inc:31) lights a 0x69 pass while the room function
     * runs (room_on, set by stage_diag.c:178 around 0887FC84) and leaves any other mode with bit 0 unlit. This file
     * has its own copy of room_on (sw_room, called next to vrw_game_room); the call site alone also says it, as the
     * only 0x69 caller is inside 0887FC84. The room's light map 0x82 (0887FDF0) never runs under the driver
     * (flash293.c sho_flash293_skip returns 1 for every listed site but 0887FE34): if it ever comes, it falls back. */
    const int room = sw_room_on || site == 0x0887FD08u;
    if (!plain) { const uint32_t k = mode & 0xFFFFu; if (k != 0x68u && k != 0x28u && k != 0x69u) return sw_fail(k == 0x82u ? SWF_ROOM : SWF_KIND); }
    const uint32_t engine = g32(SW_ENGINE), cur = engine ? g32(engine + 4u) : 0u;
    if (!cur || !world) return sw_fail(SWF_NO_WORLD);
    /* 089621B8 calls the current world's sector callback (+0x68): RW's default 089625BC, or RpPVS's 0894EAF0 over it
     * (sho_f1_shadow.c:826-839 made the same test) */
    const uint32_t cb = g32(cur + 0x68u);
    uint32_t pvs_on = 0, map = 0, sector_ext = 0;
    if (cb == SW_FN_PVS) {
        const uint32_t pw = g32(SW_PVS_WORLD), pd = pw + g32(SW_PVS_WORLD_EXT);
        if (pw != cur) return sw_fail(SWF_PVS_WORLD);
        if (g32(pd + 0x28u) != SW_FN_DEFAULT) return sw_fail(SWF_CALLBACK);
        /* pvs73: RpPVS is the visibility the game's own cameras were placed for; our free camera looks
         * where they never did (073 SA_2_Mezzanine: 3309-4022 of ~4800 sectors hidden per 600 frames, a black room
         * part). While the free camera is shown every sector in the frustum is drawn; with Classic the game's PVS. */
        pvs_on = g32(pd + 0x14u) != 0u && !(sho_cam3p_free && sho_cam3p_free());
        if (pvs_on) {   /* 0894EF40: the map of the view sector 0894EEC8 chose at the camera's begin (world.md W15) */
            const uint32_t view = g32(SW_PVS_VIEW);
            map = view ? g32(view + 0x0Cu) : 0u; sector_ext = g32(SW_PVS_SECTOR_EXT);
            if (!map) return sw_fail(SWF_PVS_MAP);
        }
    } else if (cb != SW_FN_DEFAULT) return sw_fail(SWF_CALLBACK);
    /* 089625BC: the world's sector pipeline (+0x6C) or the engine's default; 0898C3C0 runs its first node's body; it
     * must be the sector node 0896F36C with the lights 0896F254 and the plain mesh renderer 0896B728 (a MatFX
     * renderer 0894DF94 is not this path: world.md risk 9) */
    uint32_t pipe = g32(cur + 0x6Cu);
    if (!pipe) pipe = g32(engine + g32(SW_PIPES_EXT) + 0x40u);
    const uint32_t node = pipe ? g32(pipe + 8u) : 0u, def = node ? g32(node) : 0u, t = node ? g32(node + 0x14u) : 0u;
    if (!def || g32(def + 4u) != SW_FN_NODE || !t || g32(t + 28u) != SW_FN_LIGHTS || g32(t + 32u) != SW_FN_MESHES) return sw_fail(SWF_PIPELINE);
    const int wi = sw_zone_load(world);
    if (wi < 0) return sw_fail(SWF_ZONE);
    sw_ext *x = sw_ext_of(f, 1);
    if (!x) return sw_fail(SWF_RING);
    if (!x->seq || x->frame != f->frame) sw_frame_open(f);   /* the integrator's sw_frame_open missed: open here */
    C.active = 1; C.f = f; C.p = p; C.x = x; C.wi = wi; C.plain = plain; C.room = room;
    C.engine = engine; C.world_flags = g32(cur + 8u); C.owner_flags = g32(world + 8u);
    C.pvs_on = pvs_on; C.map = map; C.sector_ext = sector_ext;
    p->world = world; p->world_copy = (uint32_t)wi; p->first_sector = f->nsectors; p->nsectors = 0;
    S.passes++; if (plain) S.plain++;
    return 1;
}
void sw_snapshot_pass_end(sp_frame *f, sp_pass *p){
    if (C.active && C.f == f && C.p == p) C.active = 0;
}

/* 0896F254 as vrw_game_sector_lights reads it (vrw_game.c:561-590, 643-660): the world's lights with flag 2, then the
 * sector's own (+0x40 ring, +8 the light) with flag 2, no range test. Read only (the game's version counted marks in
 * engine +0xA; the driver's version already does not, world.md W13). */
static void sw_light_of(uint32_t l, uint8_t type, vrw_lights *out){
    if (out->count >= VRW_LIGHTS) return;
    vrw_light *o = &out->light[out->count];
    memset(o, 0, sizeof *o);
    const uint32_t frame = g32(l + 4u);
    if (frame) for (unsigned i = 0; i < 3u; i++) { o->pos[i] = gf(frame + 0x80u + 4u * i); o->at[i] = gf(frame + 0x70u + 4u * i); }
    for (unsigned i = 0; i < 3u; i++) o->colour[i] = gf(l + 0x18u + 4u * i);
    if (type == 1u) o->kind = VRW_LIGHT_DIRECTIONAL;
    else {
        const float radius = gf(l + 0x14u), k = radius != 0.0f ? 1.0f / radius : 0.0f;
        const uint32_t plugin = l + g32(SW_LIGHT_EXT);
        o->att[0] = gf(plugin + 4u); o->att[1] = gf(plugin + 8u) * k; o->att[2] = gf(plugin + 12u) * k * k;
        o->kind = type == 0x80u ? VRW_LIGHT_POINT : VRW_LIGHT_SPOT;
        if (o->kind == VRW_LIGHT_SPOT) { o->cos_cut = -gf(l + 0x28u); o->exponent = type == 0x82u ? gf(plugin) : 0.0f; }
    }
    out->count++;
}
static void sw_add_ambient(uint32_t l, vrw_lights *L, int clamp_each){
    for (unsigned i = 0; i < 3u; i++) { L->ambient[i] += gf(l + 0x18u + 4u * i); if (clamp_each && !(L->ambient[i] < 1.0f)) L->ambient[i] = 1.0f; }
}
static void sw_sector_lights(uint32_t world, uint32_t sector, vrw_lights *L){
    memset(L, 0, sizeof *L);
    const uint32_t head = world + 0x3Cu;
    uint32_t n = g32(head);
    for (unsigned guard = 0; n && n != head && guard < 256u; guard++, n = g32(n)) {
        const uint32_t l = n - 0x34u;
        const uint8_t *tf = gspan(l + 1u, 2u);
        if (!tf || !(tf[1] & 2u)) continue;
        if (tf[0] == 1u) { L->any = 1; sw_light_of(l, 1u, L); }
        else if (tf[0] == 2u) { L->any = 1; sw_add_ambient(l, L, 0); }
    }
    for (unsigned i = 0; i < 3u; i++) if (!(L->ambient[i] < 1.0f)) L->ambient[i] = 1.0f;
    const uint32_t sl = sector + 0x40u;
    n = g32(sl);
    for (unsigned g = 0; n && n != sl && g < 256u; g++, n = g32(n)) {
        const uint32_t l = g32(n + 8u);
        const uint8_t *tf = l ? gspan(l + 1u, 2u) : NULL;
        if (!tf || !(tf[1] & 2u)) continue;
        L->any = 1;
        if (tf[0] == 2u) sw_add_ambient(l, L, 1);
        else if (gf(l + 0x14u) != 0.0f || tf[0] == 1u) sw_light_of(l, tf[0], L);
    }
}

/* 0896F36C's touch of a live entry: to the head of the arena's "touched" list (engine + *08D8D470 + 0x24 holds the
 * list's anchor), so that 08994400 evicts it last (world.md W11; the MIPS at 0896F418-0896F494: an entry whose next
 * link is 0 is on no list and stays so; the anchor's first entry is read after the unlink) */
static void sw_lru_touch(uint32_t engine, uint32_t res){
    const uint32_t next = g32(res);
    if (!next) return;
    const uint32_t prev = g32(res + 4u);
    gw32(prev, next); gw32(next + 4u, prev);
    const uint32_t anchor = g32(engine + g32(SW_ARENA_EXT) + 0x24u), first = g32(anchor);
    gw32(res, first); gw32(res + 4u, anchor); gw32(first + 4u, res); gw32(anchor, res);
    S.touched++;
}

static int sw_sector_fail(unsigned why){ S.why[why]++; return -1; }
int sw_snapshot_sector(sp_frame *f, sp_pass *p, uint32_t sector){
    if (!C.active || C.f != f || C.p != p) return sw_sector_fail(SWF_NOT_OPEN);
    if (g32(sector + 0x7Cu)) return sw_sector_fail(SWF_OWN_PIPE);   /* 089625BC: the sector's own pipeline */
    if (C.pvs_on) {   /* 0894EAF0 / 0894EF40: hidden = 0, the statistics words pvs+0xC/+0x10 are not kept (world.md W6) */
        const int32_t idx = (int32_t)g32(sector + C.sector_ext);
        const uint8_t *q = idx >= 0 ? gspan(C.map + (uint32_t)(idx >> 3), 1u) : NULL;
        if (!q) return sw_sector_fail(SWF_PVS_INDEX);
        if (!(*q >> (idx & 7) & 1u)) { S.hidden++; return 0; }
    }
    /* 0896F36C: no vertices or no meshes: nothing drawn, the sector counts as drawn (MIPS 0896F394-0896F3D8) */
    const uint32_t header = g32(sector + 0x78u);
    if (!g16(sector + 0x82u) || !header || !g16(header + 4u)) { S.empty++; return 1; }
    const uint32_t res = g32(sector + 0x34u);
    if (!res) return sw_sector_fail(SWF_NO_ENTRY);   /* the instancer T[0] makes it: the guest chain */
    const uint16_t serial = g16(res + 0x1Cu);
    if (!(C.owner_flags & 0x1000000u) && serial != g16(header + 6u)) return sw_sector_fail(SWF_SERIAL);   /* 089941AC + reinstance */
    sw_world *W = &SW[C.wi];
    sw_copy *c = sw_get(W, sector);
    if (c && (c->stale || c->res != res || c->serial != serial || c->header != header || c->nall != g16(res + 0x1Eu))) {
        sw_retire(c); sw_del(W, sector); c = NULL; S.rebuilt++;
    }
    sp_frame *const F = f; sw_ext *const x = C.x;
    if (F->nsectors >= SP_SECTORS) return sw_sector_fail(SWF_SECTORS_FULL);
    if (!c) {
        unsigned why = SWF_BUILD;
        if (W->count * 4u + 4u > W->cap * 3u && !sw_grow(W)) return sw_sector_fail(SWF_BUILD);
        if (!(c = sw_build(sector, res, header, &why))) return sw_sector_fail(why);
        sw_put(W, sector, c);
    }
    c->used_seq = sw_seq; W->used_seq = sw_seq;
    if (x->nmat + c->nmesh > SW_MATS) return sw_sector_fail(SWF_MATS_FULL);
    /* the pass's mode and the world's flags, as T[8] got them (MIPS 0896F508-0896F524: the current world's +8) */
    const uint32_t mode = g32(SW_FLAGS), wf = C.world_flags;
    const int unlit = (mode & 1u) && !(C.room && (mode & 0xFFu) == 0x69u);   /* vrw_mode_unlit, vrw_game_spot.inc:31 */
    uint16_t light = SW_NO_LIGHTS;
    if (!unlit && (wf & 0x20u)) {   /* vrw_game_sector_lights: none when unlit or the world is not lit */
        vrw_lights L;
        sw_sector_lights(g32(C.engine + 4u), sector, &L);
        if (x->nlight && !memcmp(&x->light[x->nlight - 1u], &L, sizeof L)) light = (uint16_t)(x->nlight - 1u);
        else if (x->nlight < SW_LIGHTSETS) { memcpy(&x->light[x->nlight], &L, sizeof L); light = (uint16_t)x->nlight++; }
        else return sw_sector_fail(SWF_LIGHTS_FULL);
    }
    const int textured = (wf & 0x84u) != 0 && !(mode & 2u);
    /* the materials as of now (colour and texture may change by script: world.md risk 5) */
    sw_mat *mv = &x->mat[x->nmat];
    for (uint32_t k = 0; k < c->nmesh; k++) {
        const uint32_t mat = c->mesh[k].mat;
        sw_mat *v = &mv[k];
        v->ka = v->kd = 1.0f; v->raster = 0; v->filter = 0; memset(v->colour, 255, 4);
        if (!mat) continue;
        v->ka = gf(mat + 0x0Cu); v->kd = gf(mat + 0x14u);
        const uint32_t tex = textured ? g32(mat) : 0u;
        v->raster = tex ? g32(tex) : 0u; v->filter = tex ? g32(tex + 0x50u) & 0xFFFFu : 0u;
        const uint8_t *col = gspan(mat + 4u, 4u);
        if (col) memcpy(v->colour, col, 4);
    }
    sw_lru_touch(C.engine, res);
    sp_sector *s = &F->sector[F->nsectors++];
    s->sector = sector; s->copy = c; s->mode = mode; s->first_mat = x->nmat; s->light = light;
    s->textured = (uint8_t)textured; s->modulate = (wf & 0x40u) != 0; s->prelit = (wf & 0x08u) != 0; s->lit = (uint8_t)!unlit;
    x->nmat += c->nmesh; p->nsectors++;
    S.sectors++; S.meshes += c->nmesh;
    return 1;
}

/* ---- CPU1: the pass from the packet ---- */
int vrw_draw_target(uint32_t *w, uint32_t *h);   /* vrw/vrw_internal.h:65 */
extern volatile int sho_bench_meshcut_off __attribute__((weak));
unsigned sw_draw_pass(const sp_frame *f, const sp_pass *p){
    if (!p->nsectors) return 0;
    const sw_ext *x = sw_ext_of(f, 0);
    if (!x) { S1.no_ext++; return 0; }
    S1.passes++;
    /* vrw167: a pass into a buffer the driver does not draw is refused before any mesh is prepared (vrw_game.c:381);
     * the target is the mark's, as captured */
    if (!(&sho_bench_meshcut_off && sho_bench_meshcut_off)) { uint32_t tw = 0, th = 0; if (!vrw_draw_target(&tw, &th)) { S1.off_target++; return 0; } }
    unsigned drawn = 0;
    for (uint32_t i = 0; i < p->nsectors; i++) {
        const sp_sector *s = &f->sector[p->first_sector + i];
        const sw_copy *c = s->copy;
        vrw_lights_set(s->sector, s->light == SW_NO_LIGHTS ? NULL : &x->light[s->light]);   /* T[7] before T[8] */
        if (c->skipped) vrw_mesh_skipped(c->skipped);
        const sw_mat *mv = &x->mat[s->first_mat];
        for (uint32_t k = 0; k < c->nmesh; k++) {
            const sw_mesh *m = &c->mesh[k];
            vrw_mesh me; memset(&me, 0, sizeof me);
            me.key = m->key; me.index_key = m->ikey; me.entry = c->res;
            me.prim = m->prim; me.vtype = m->vtype; me.count = m->count; me.nverts = m->nverts;
            me.vertices = m->vtx; me.indices = m->idx;
            me.raster = mv[k].raster; me.filter_addressing = mv[k].filter; memcpy(me.colour, mv[k].colour, 4);
            me.ka = mv[k].ka; me.kd = mv[k].kd;
            me.lit = s->lit; me.prelit = s->prelit; me.modulate = s->modulate; me.light_owner = s->sector;
            me.mesh_matrix = c->mesh_matrix;
            me.receiver = 1;   /* world sectors always receive the projected lights (vrw_game.c:508) */
            vrw_mesh_draw(&me, NULL);
            drawn++;
        }
        S1.sectors++;
    }
    S1.meshes += drawn;
    return drawn;
}

#else   /* no Vita RenderWare driver: the guest path everywhere (world.md risk 6: the 0x20 records need 0896B728) */
void     sw_frame_open(sp_frame *f){ (void)f; }
int      sw_zone_load(uint32_t world){ (void)world; return -1; }
void     sw_zone_drop(uint32_t world){ (void)world; }
void     sw_room(int on){ (void)on; }
int      sw_snapshot_pass(sp_frame *f, sp_pass *p, uint32_t world, uint32_t site, int plain){ (void)f; (void)p; (void)world; (void)site; (void)plain; return 0; }
int      sw_snapshot_sector(sp_frame *f, sp_pass *p, uint32_t sector){ (void)f; (void)p; (void)sector; return -1; }
void     sw_snapshot_pass_end(sp_frame *f, sp_pass *p){ (void)f; (void)p; }
unsigned sw_draw_pass(const sp_frame *f, const sp_pass *p){ (void)f; (void)p; return 0; }
#endif
